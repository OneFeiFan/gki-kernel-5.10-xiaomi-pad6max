/* drivers/misc/uid_sys_stats.c
 *
 * Copyright (C) 2014 - 2015 Google, Inc.
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

#include <linux/atomic.h>
#include <linux/err.h>
#include <linux/hashtable.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/list.h>
#include <linux/mm.h>
#include <linux/mutex.h>
#include <linux/proc_fs.h>
#include <linux/profile.h>
#include <linux/rtmutex.h>
#include <linux/sched/cputime.h>
#include <linux/sched/stat.h>
#include <linux/seq_file.h>
#include <linux/sort.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#define UID_HASH_BITS	10
#define UID_HASH_NUMS	(1 << UID_HASH_BITS)
DECLARE_HASHTABLE(hash_table, UID_HASH_BITS);
/*
 * Proc operations take proc_lock before uid_lock. Only proc operations
 * remove entries. An exit only needs uid_lock and may insert at the head.
 * This lets readers drop uid_lock during the task walk without losing
 * their current entry, deletion boundary or foreground/background state.
 */
/* Take before bucket locks. Range removal must exclude stale snapshots. */
static DEFINE_MUTEX(uid_discovery_lock);
static struct mutex proc_lock[UID_HASH_NUMS];
static struct rt_mutex uid_lock[UID_HASH_NUMS];

#define for_each_bkt(bkt) \
	for (bkt = 0; bkt < HASH_SIZE(hash_table); bkt++)

/* iterate over all uid_entrys hashing to the same bkt */
#define for_each_uid_entry(uid_entry, bkt) \
	hlist_for_each_entry(uid_entry, &hash_table[bkt], hash)

#define for_each_uid_entry_safe(uid_entry, tmp, bkt) \
	hlist_for_each_entry_safe(uid_entry, tmp,\
			&hash_table[bkt], hash)

static struct proc_dir_entry *cpu_parent;
static struct proc_dir_entry *io_parent;
static struct proc_dir_entry *proc_parent;

struct io_stats {
	u64 read_bytes;
	u64 write_bytes;
	u64 rchar;
	u64 wchar;
	u64 fsync;
};

#define UID_STATE_FOREGROUND	0
#define UID_STATE_BACKGROUND	1
#define UID_STATE_TOTAL_LAST	2
#define UID_STATE_DEAD_TASKS	3
#define UID_STATE_SIZE		4

struct uid_entry {
	uid_t uid;
	u64 exit_seq;
	u64 utime;
	u64 stime;
	int state;
	struct io_stats io[UID_STATE_SIZE];
	struct hlist_node hash;
};

static void init_hash_table_and_lock(void)
{
	int i;

	hash_init(hash_table);
	for (i = 0; i < UID_HASH_NUMS; i++) {
		mutex_init(&proc_lock[i]);
		rt_mutex_init(&uid_lock[i]);
	}
}

static inline int uid_to_bkt(uid_t uid)
{
	return hash_min(uid, HASH_BITS(hash_table));
}

static inline void lock_uid(uid_t uid)
{
	rt_mutex_lock(&uid_lock[uid_to_bkt(uid)]);
}

static inline void unlock_uid(uid_t uid)
{
	rt_mutex_unlock(&uid_lock[uid_to_bkt(uid)]);
}

static void lock_proc_bucket(u32 bkt)
{
	mutex_lock(&proc_lock[bkt]);
	rt_mutex_lock(&uid_lock[bkt]);
}

static void unlock_proc_bucket(u32 bkt)
{
	rt_mutex_unlock(&uid_lock[bkt]);
	mutex_unlock(&proc_lock[bkt]);
}

static u64 compute_write_bytes(struct task_io_accounting *ioac)
{
	u64 written = READ_ONCE(ioac->write_bytes);
	u64 cancelled = READ_ONCE(ioac->cancelled_write_bytes);

	return written > cancelled ? written - cancelled : 0;
}

static void compute_io_bucket_stats(struct io_stats *io_bucket,
					struct io_stats *io_curr,
					struct io_stats *io_last,
					struct io_stats *io_dead)
{
	/* tasks could switch to another uid group, but its io_last in the
	 * previous uid group could still be positive.
	 * therefore before each update, do an overflow check first
	 */
	int64_t delta;

	delta = io_curr->read_bytes + io_dead->read_bytes -
		io_last->read_bytes;
	io_bucket->read_bytes += delta > 0 ? delta : 0;
	delta = io_curr->write_bytes + io_dead->write_bytes -
		io_last->write_bytes;
	io_bucket->write_bytes += delta > 0 ? delta : 0;
	delta = io_curr->rchar + io_dead->rchar - io_last->rchar;
	io_bucket->rchar += delta > 0 ? delta : 0;
	delta = io_curr->wchar + io_dead->wchar - io_last->wchar;
	io_bucket->wchar += delta > 0 ? delta : 0;
	delta = io_curr->fsync + io_dead->fsync - io_last->fsync;
	io_bucket->fsync += delta > 0 ? delta : 0;

	io_last->read_bytes = io_curr->read_bytes;
	io_last->write_bytes = io_curr->write_bytes;
	io_last->rchar = io_curr->rchar;
	io_last->wchar = io_curr->wchar;
	io_last->fsync = io_curr->fsync;

	memset(io_dead, 0, sizeof(struct io_stats));
}

static struct uid_entry *find_uid_entry(uid_t uid)
{
	struct uid_entry *uid_entry;
	u32 bkt = uid_to_bkt(uid);

	for_each_uid_entry(uid_entry, bkt) {
		if (uid_entry->uid == uid)
			return uid_entry;
	}
	return NULL;
}

static struct uid_entry *find_or_register_uid(uid_t uid)
{
	struct uid_entry *uid_entry;

	uid_entry = find_uid_entry(uid);
	if (uid_entry)
		return uid_entry;

	uid_entry = kzalloc(sizeof(struct uid_entry), GFP_ATOMIC);
	if (!uid_entry)
		return NULL;

	uid_entry->uid = uid;
	hash_add(hash_table, &uid_entry->hash, uid);

	return uid_entry;
}

static void add_task_io(struct io_stats *io, struct task_struct *task)
{
	io->read_bytes += READ_ONCE(task->ioac.read_bytes);
	io->write_bytes += compute_write_bytes(&task->ioac);
	io->rchar += READ_ONCE(task->ioac.rchar);
	io->wchar += READ_ONCE(task->ioac.wchar);
	io->fsync += READ_ONCE(task->ioac.syscfs);
}

/* The proc tables have one global key space, including on container hosts. */
static uid_t stats_uid(struct task_struct *task)
{
	return from_kuid_munged(&init_user_ns, task_uid(task));
}

static int compare_uid(const void *a, const void *b)
{
	uid_t x = *(const uid_t *)a;
	uid_t y = *(const uid_t *)b;

	return (x > y) - (x < y);
}

/* A live UID need not have had an exit or an Android state notification. */
static int discover_live_uids(void)
{
	struct task_struct *p, *t;
	size_t capacity, count, i;
	uid_t *uids;
	int ret = 0;

	mutex_lock(&uid_discovery_lock);
	capacity = max(READ_ONCE(nr_threads), 1) * 2U + 32U;
	uids = kvmalloc_array(capacity, sizeof(*uids), GFP_KERNEL);
	if (!uids) {
		ret = -ENOMEM;
		goto out;
	}

	/* Snapshot keys only. Allocation and bucket locking can sleep. */
	count = 0;
	rcu_read_lock();
	for_each_process_thread(p, t) {
		if (task_uid_accounted(t))
			continue;
		if (count == capacity) {
			ret = -EAGAIN;
			goto unlock;
		}
		uids[count++] = stats_uid(t);
	}
unlock:
	rcu_read_unlock();
	if (ret)
		goto free;

	sort(uids, count, sizeof(*uids), compare_uid, NULL);
	for (i = 0; i < count; i++) {
		if (i && uids[i] == uids[i - 1])
			continue;
		lock_uid(uids[i]);
		if (!find_or_register_uid(uids[i]))
			ret = -ENOMEM;
		unlock_uid(uids[i]);
		if (ret)
			break;
	}
free:
	kvfree(uids);
out:
	mutex_unlock(&uid_discovery_lock);
	return ret;
}

struct uid_sample {
	u64 utime;
	u64 stime;
	struct io_stats io;
};

/* Called with both locks held. Never take a sleeping lock under RCU. */
static void sample_live_tasks(struct uid_entry *entry, struct uid_sample *sample,
			      bool cpu)
{
	struct task_struct *p, *t;
	u64 utime, stime;
	u64 seq = entry->exit_seq;
	uid_t uid = entry->uid;
	bool retry = false;

	/*
	 * An exit between our live test and the totals snapshot could otherwise
	 * be counted twice or missed entirely. Discard a racing sample, then
	 * keep the PI lock for just this UID's second walk to bound retries.
	 */
	unlock_uid(uid);
again:
	memset(sample, 0, sizeof(*sample));
	rcu_read_lock();
	for_each_process_thread(p, t) {
		if (stats_uid(t) != uid || task_uid_accounted(t))
			continue;
		if (cpu) {
			task_cputime_adjusted(t, &utime, &stime);
			sample->utime += utime;
			sample->stime += stime;
		} else {
			add_task_io(&sample->io, t);
		}
	}
	rcu_read_unlock();

	if (!retry) {
		lock_uid(uid);
		if (seq != entry->exit_seq) {
			retry = true;
			goto again;
		}
	}
}

static int uid_cputime_show(struct seq_file *m, void *v)
{
	struct uid_entry *uid_entry = NULL;
	u32 bkt;
	int ret;

	ret = discover_live_uids();
	if (ret)
		return ret;

	for_each_bkt(bkt) {
		lock_proc_bucket(bkt);
		for_each_uid_entry(uid_entry, bkt) {
			struct uid_sample sample;

			sample_live_tasks(uid_entry, &sample, true);
			seq_printf(m, "%d: %llu %llu\n", uid_entry->uid,
				   ktime_to_us(uid_entry->utime + sample.utime),
				   ktime_to_us(uid_entry->stime + sample.stime));
		}
		unlock_proc_bucket(bkt);
	}

	return 0;
}

static int uid_cputime_open(struct inode *inode, struct file *file)
{
	return single_open(file, uid_cputime_show, PDE_DATA(inode));
}

static const struct proc_ops uid_cputime_fops = {
	.proc_open	= uid_cputime_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

static int uid_remove_open(struct inode *inode, struct file *file)
{
	return single_open(file, NULL, NULL);
}

static ssize_t uid_remove_write(struct file *file,
			const char __user *buffer, size_t count, loff_t *ppos)
{
	char uids[128];
	char *start_uid, *end_uid = NULL;
	uid_t first, last;
	unsigned int i, buckets;
	bool all;

	if (count >= sizeof(uids))
		return -EINVAL;
	if (copy_from_user(uids, buffer, count))
		return -EFAULT;

	uids[count] = '\0';
	end_uid = uids;
	start_uid = strsep(&end_uid, "-");
	if (!end_uid || kstrtouint(start_uid, 10, &first) ||
	    kstrtouint(end_uid, 10, &last) || last < first)
		return -EINVAL;

	/* A full range can be one larger than UINT_MAX. Visit each bucket
	 * once for wide ranges, without iterating through absent UIDs.
	 */
	all = last - first >= UID_HASH_NUMS - 1;
	buckets = all ? UID_HASH_NUMS : last - first + 1;
	mutex_lock(&uid_discovery_lock);
	for (i = 0; i < buckets; i++) {
		struct uid_entry *entry;
		struct hlist_node *tmp;
		u32 bkt = all ? i : uid_to_bkt(first + i);

		lock_proc_bucket(bkt);
		for_each_uid_entry_safe(entry, tmp, bkt) {
			if (all ? (entry->uid >= first && entry->uid <= last) :
			    entry->uid == first + i) {
				hash_del(&entry->hash);
				kfree(entry);
			}
		}
		unlock_proc_bucket(bkt);
	}
	mutex_unlock(&uid_discovery_lock);

	return count;
}

static const struct proc_ops uid_remove_fops = {
	.proc_open	= uid_remove_open,
	.proc_release	= single_release,
	.proc_write	= uid_remove_write,
};

static void update_io_stats_uid(struct uid_entry *uid_entry)
{
	struct uid_sample sample;

	sample_live_tasks(uid_entry, &sample, false);
	compute_io_bucket_stats(&uid_entry->io[uid_entry->state], &sample.io,
				&uid_entry->io[UID_STATE_TOTAL_LAST],
				&uid_entry->io[UID_STATE_DEAD_TASKS]);
}

static int uid_io_show(struct seq_file *m, void *v)
{
	struct uid_entry *uid_entry = NULL;
	u32 bkt;
	int ret;

	ret = discover_live_uids();
	if (ret)
		return ret;

	for_each_bkt(bkt) {
		lock_proc_bucket(bkt);
		for_each_uid_entry(uid_entry, bkt) {

			update_io_stats_uid(uid_entry);

			seq_printf(m, "%d %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu\n",
				uid_entry->uid,
				uid_entry->io[UID_STATE_FOREGROUND].rchar,
				uid_entry->io[UID_STATE_FOREGROUND].wchar,
				uid_entry->io[UID_STATE_FOREGROUND].read_bytes,
				uid_entry->io[UID_STATE_FOREGROUND].write_bytes,
				uid_entry->io[UID_STATE_BACKGROUND].rchar,
				uid_entry->io[UID_STATE_BACKGROUND].wchar,
				uid_entry->io[UID_STATE_BACKGROUND].read_bytes,
				uid_entry->io[UID_STATE_BACKGROUND].write_bytes,
				uid_entry->io[UID_STATE_FOREGROUND].fsync,
				uid_entry->io[UID_STATE_BACKGROUND].fsync);
		}
		unlock_proc_bucket(bkt);
	}

	return 0;
}

static int uid_io_open(struct inode *inode, struct file *file)
{
	return single_open(file, uid_io_show, PDE_DATA(inode));
}

static const struct proc_ops uid_io_fops = {
	.proc_open	= uid_io_open,
	.proc_read	= seq_read,
	.proc_lseek	= seq_lseek,
	.proc_release	= single_release,
};

static int uid_procstat_open(struct inode *inode, struct file *file)
{
	return single_open(file, NULL, NULL);
}

static ssize_t uid_procstat_write(struct file *file,
			const char __user *buffer, size_t count, loff_t *ppos)
{
	struct uid_entry *uid_entry;
	uid_t uid;
	int argc, state;
	char input[128];

	if (count >= sizeof(input))
		return -EINVAL;

	if (copy_from_user(input, buffer, count))
		return -EFAULT;

	input[count] = '\0';

	argc = sscanf(input, "%u %d", &uid, &state);
	if (argc != 2)
		return -EINVAL;

	if (state != UID_STATE_BACKGROUND && state != UID_STATE_FOREGROUND)
		return -EINVAL;

	lock_proc_bucket(uid_to_bkt(uid));
	uid_entry = find_or_register_uid(uid);
	if (!uid_entry) {
		unlock_proc_bucket(uid_to_bkt(uid));
		return -EINVAL;
	}

	if (uid_entry->state == state) {
		unlock_proc_bucket(uid_to_bkt(uid));
		return count;
	}

	update_io_stats_uid(uid_entry);
	uid_entry->state = state;
	unlock_proc_bucket(uid_to_bkt(uid));

	return count;
}

static const struct proc_ops uid_procstat_fops = {
	.proc_open	= uid_procstat_open,
	.proc_release	= single_release,
	.proc_write	= uid_procstat_write,
};

/*
 * PROFILE_TASK_EXIT is a blocking notifier and runs before PF_EXITING.
 * Publish the totals, task marker and sequence as a single transaction.
 * No deferred work can cross a UID removal or a procstat state switch.
 */
static int process_notifier(struct notifier_block *self,
			    unsigned long cmd, void *v)
{
	struct task_struct *task = v;
	struct uid_entry *entry;
	u64 utime, stime;
	uid_t uid;

	if (!task)
		return NOTIFY_OK;

	uid = stats_uid(task);
	lock_uid(uid);
	if (task_uid_accounted(task))
		goto out;

	entry = find_or_register_uid(uid);
	if (!entry) {
		pr_err_ratelimited("%s: failed to register uid %u\n", __func__, uid);
		goto out;
	}

	task_cputime_adjusted(task, &utime, &stime);
	entry->utime += utime;
	entry->stime += stime;
	add_task_io(&entry->io[UID_STATE_DEAD_TASKS], task);
	task_set_uid_accounted(task);
	entry->exit_seq++;
out:
	unlock_uid(uid);
	return NOTIFY_OK;
}

static struct notifier_block process_notifier_block = {
	.notifier_call	= process_notifier,
};

static int __init proc_uid_sys_stats_init(void)
{
	init_hash_table_and_lock();

	cpu_parent = proc_mkdir("uid_cputime", NULL);
	if (!cpu_parent) {
		pr_err("%s: failed to create uid_cputime proc entry\n",
			__func__);
		goto err;
	}

	proc_create_data("remove_uid_range", 0222, cpu_parent,
		&uid_remove_fops, NULL);
	proc_create_data("show_uid_stat", 0444, cpu_parent,
		&uid_cputime_fops, NULL);

	io_parent = proc_mkdir("uid_io", NULL);
	if (!io_parent) {
		pr_err("%s: failed to create uid_io proc entry\n",
			__func__);
		goto err;
	}

	proc_create_data("stats", 0444, io_parent,
		&uid_io_fops, NULL);

	proc_parent = proc_mkdir("uid_procstat", NULL);
	if (!proc_parent) {
		pr_err("%s: failed to create uid_procstat proc entry\n",
			__func__);
		goto err;
	}

	proc_create_data("set", 0222, proc_parent,
		&uid_procstat_fops, NULL);

	profile_event_register(PROFILE_TASK_EXIT, &process_notifier_block);

	return 0;

err:
	remove_proc_subtree("uid_cputime", NULL);
	remove_proc_subtree("uid_io", NULL);
	remove_proc_subtree("uid_procstat", NULL);
	return -ENOMEM;
}

early_initcall(proc_uid_sys_stats_init);
