// SPDX-License-Identifier: GPL-2.0
/*
 * Opt-in cold-launch page hints for the existing 64-bit Android iorapd.
 * Observe requests only. Never open paths, read ahead or walk remote VMAs.
 */
#include <linux/cred.h>
#include <linux/ctype.h>
#include <linux/fs.h>
#include <linux/jiffies.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/proc_fs.h>
#include <linux/seq_file.h>
#include <linux/sizes.h>
#include <linux/slab.h>
#include <linux/threads.h>
#include <linux/uaccess.h>
#include <trace/hooks/mm.h>

struct launch_key {
	u32 uid;
	u32 tid;
	char package[256];
};

/* All five ioctl numbers encode the key size, even for the larger replies. */
#define LB_COLLECT	_IOWR('L', 1, struct launch_key)
#define LB_CLEAR	_IOWR('L', 3, struct launch_key)
#define LB_STOP		_IOWR('L', 5, struct launch_key)
#define LB_SIZE		_IOWR('L', 7, struct launch_key)
#define LB_INFO		_IOWR('L', 8, struct launch_key)
#define LB_PAGES	(SZ_64M / PAGE_SIZE)
#define LB_BUDGET	(SZ_1M / PAGE_SIZE)
#define LB_SYSTEM_UID	1000

struct launch_file {
	s64 sec;
	s64 nsec;
	u64 ino;
	u64 pages;
	char path[256];
	u32 words;
	u32 reserved;
	u64 bitmap[LB_PAGES / 64];
};

struct launch_reply {
	struct launch_key key;
	u64 result;
	u64 capacity;
	struct launch_file apk;
};

static_assert(sizeof(struct launch_key) == 264);
static_assert(offsetof(struct launch_reply, result) == 264);
static_assert(offsetof(struct launch_reply, capacity) == 272);
static_assert(offsetof(struct launch_reply, apk) == 280);
static_assert(offsetof(struct launch_file, path) == 32);
static_assert(offsetof(struct launch_file, words) == 288);
static_assert(offsetof(struct launch_file, bitmap) == 296);
static_assert(sizeof(struct launch_reply) == 2624);

struct launch_profile {
	struct launch_key key;
	struct launch_file apk;
	unsigned long expires;
};

static DEFINE_SPINLOCK(launch_lock);
static struct launch_profile profiles[8];
static struct launch_profile trials[ARRAY_SIZE(profiles)];
static struct launch_profile learning;
static u32 extra_tid[2];
static unsigned int learned;
static unsigned int victim;
static unsigned int trial_victim;
static bool enabled;
static bool ready;
static struct {
	u64 starts;
	u64 pages;
	u64 staged;
	u64 saved;
	u64 cleared;
	u64 expired;
	u64 misses;
	u64 pressure;
	u64 delivered;
} stats;

static bool same_app(const struct launch_key *a, const struct launch_key *b)
{
	return a->uid == b->uid && !strcmp(a->package, b->package);
}

static struct launch_profile *lookup_app(struct launch_profile *table,
					 const struct launch_key *key)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(profiles); i++)
		if (same_app(&table[i].key, key))
			return &table[i];
	return NULL;
}

static struct launch_profile *select_slot(struct launch_profile *table,
					  unsigned int *cursor)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(profiles); i++)
		if (!table[i].key.uid || time_after_eq(jiffies, table[i].expires))
			return &table[i];
	return &table[(*cursor)++ % ARRAY_SIZE(profiles)];
}

static bool same_apk(const struct launch_file *a, const struct launch_file *b)
{
	return a->ino == b->ino && a->sec == b->sec && a->nsec == b->nsec &&
	       a->pages == b->pages && !strcmp(a->path, b->path);
}

/*
 * Cancellation and completion both send LB_STOP. Never replace a live
 * profile for the same APK. Publish only pages seen in two windows.
 * An unconfirmed window cannot evict a confirmed profile.
 */
static void finish_learning(struct launch_profile *p, struct launch_profile *trial)
{
	struct launch_file *apk = &learning.apk;
	unsigned int i;

	if (p) {
		if (time_before(jiffies, p->expires) && same_apk(&p->apk, apk))
			return;
		memset(p, 0, sizeof(*p));
	}

	if (trial && time_before(jiffies, trial->expires) && same_apk(&trial->apk, apk)) {
		for (i = 0; i < ARRAY_SIZE(apk->bitmap); i++)
			if (apk->bitmap[i] & trial->apk.bitmap[i])
				break;
		if (i < ARRAY_SIZE(apk->bitmap)) {
			for (i = 0; i < ARRAY_SIZE(apk->bitmap); i++)
				apk->bitmap[i] &= trial->apk.bitmap[i];
			if (!p)
				p = select_slot(profiles, &victim);
			*p = learning;
			p->expires = jiffies + 30 * 60 * HZ;
			memset(trial, 0, sizeof(*trial));
			stats.saved++;
			return;
		}
	}

	if (!trial)
		trial = select_slot(trials, &trial_victim);
	*trial = learning;
	trial->expires = jiffies + 30 * 60 * HZ;
	stats.staged++;
}

static void reset_learning(void)
{
	WRITE_ONCE(learning.key.uid, 0);
	memset(extra_tid, 0, sizeof(extra_tid));
	learned = 0;
}

static void expire_learning(void)
{
	if (learning.key.uid && time_after_eq(jiffies, learning.expires)) {
		reset_learning();
		stats.expired++;
	}
}

/* Restrict the daemon's input to the reported package's installed base APK. */
static bool launch_path(const char *path, const char *package)
{
	const char *dir, *end;
	size_t len = strlen(package);

	if (strncmp(path, "/data/app/", 10))
		return false;
	dir = path + 10;
	if (!strncmp(dir, "~~", 2)) {
		dir = strchr(dir, '/');
		if (!dir)
			return false;
		dir++;
	}
	if (strncmp(dir, package, len) || dir[len] != '-')
		return false;
	end = strchr(dir + len + 1, '/');
	return end && end > dir + len + 1 && !strcmp(end, "/base.apk");
}

static void launch_observe(struct file *file, pgoff_t index, unsigned long count)
{
	struct launch_file *apk = &learning.apk;
	struct inode *inode = file_inode(file);
	u32 uid = __kuid_val(current_uid());
	char buf[256], *path;
	loff_t size;
	u32 tid;

	if (uid < 10000 || uid != READ_ONCE(learning.key.uid) ||
	    index >= LB_PAGES || !S_ISREG(inode->i_mode) ||
	    (inode->i_mode & 0022) ||
	    (__kuid_val(inode->i_uid) != LB_SYSTEM_UID &&
	     !uid_eq(inode->i_uid, GLOBAL_ROOT_UID)) ||
	    READ_ONCE(file->f_path.dentry->d_name.len) != sizeof("base.apk") - 1)
		return;

	path = d_absolute_path(&file->f_path, buf, sizeof(buf));
	if (IS_ERR(path))
		return;
	size = i_size_read(inode);
	if (size <= 0)
		return;

	tid = task_pid_nr(current);
	spin_lock(&launch_lock);
	expire_learning();
	if (uid != learning.key.uid || learned >= LB_BUDGET ||
	    (learning.key.tid != task_tgid_nr(current) && learning.key.tid != tid &&
	     tid != extra_tid[0] && tid != extra_tid[1]) ||
	    !launch_path(path, learning.key.package))
		goto out;

	if (!learned) {
		apk->sec = inode->i_mtime.tv_sec;
		apk->nsec = inode->i_mtime.tv_nsec;
		apk->ino = inode->i_ino;
		apk->pages = DIV_ROUND_UP_ULL(min_t(u64, size, SZ_64M), PAGE_SIZE);
		apk->words = ARRAY_SIZE(apk->bitmap);
		strscpy(apk->path, path, sizeof(apk->path));
	} else if (apk->ino != inode->i_ino || apk->sec != inode->i_mtime.tv_sec ||
		   apk->nsec != inode->i_mtime.tv_nsec || strcmp(apk->path, path)) {
		goto out;
	}

	/* Bound lock hold time even for large buffered reads. */
	count = min_t(unsigned long, count, 32);
	while (count-- && index < apk->pages && learned < LB_BUDGET) {
		u64 bit = BIT_ULL(index % 64);
		u64 *word = &apk->bitmap[index / 64];

		/* The client redirects offset zero to the second page. */
		if (index && !(*word & bit)) {
			*word |= bit;
			learned++;
			stats.pages++;
		}
		index++;
	}
out:
	spin_unlock(&launch_lock);
}

static void launch_fault(void *data, struct vm_fault *vmf, struct page **page,
			 bool *retry)
{
	launch_observe(vmf->vma->vm_file, vmf->pgoff, 1);
}

static void launch_read(void *data, struct file *file, loff_t pos, size_t size)
{
	if (pos >= 0 && size)
		launch_observe(file, pos >> PAGE_SHIFT,
			       DIV_ROUND_UP(offset_in_page(pos) + min_t(size_t, size, SZ_128K),
					    PAGE_SIZE));
}

static void launch_control(unsigned int cmd, const struct launch_key *key)
{
	struct launch_profile *p = lookup_app(profiles, key);
	struct launch_profile *trial = lookup_app(trials, key);
	bool active = same_app(&learning.key, key);

	if (cmd == LB_CLEAR) {
		if (p)
			memset(p, 0, sizeof(*p));
		if (trial)
			memset(trial, 0, sizeof(*trial));
		if (active)
			reset_learning();
		stats.cleared++;
	} else if (cmd == LB_STOP) {
		if (!active)
			return;
		if (learned)
			finish_learning(p, trial);
		reset_learning();
	} else if (active) {
		/* Render and dex thread notifications must not restart the window. */
		if (key->tid != learning.key.tid && key->tid != extra_tid[0])
			extra_tid[!!extra_tid[0]] = key->tid;
	} else {
		reset_learning();
		memset(&learning.apk, 0, sizeof(learning.apk));
		strscpy(learning.key.package, key->package, sizeof(learning.key.package));
		learning.key.tid = key->tid;
		learning.expires = jiffies + 3 * HZ;
		WRITE_ONCE(learning.key.uid, key->uid);
		stats.starts++;
	}
}

static int launch_query(unsigned int cmd, const struct launch_key *key,
			struct launch_reply __user *arg)
{
	struct launch_file *copy = NULL;
	struct launch_profile *p;
	u64 capacity, result = 0;
	bool low;
	int ret = 0;

	if (cmd == LB_INFO) {
		if (get_user(capacity, &arg->capacity))
			return -EFAULT;
		if (capacity < sizeof(*arg))
			return -ENOSPC;
		copy = kmalloc(sizeof(*copy), GFP_KERNEL);
		if (!copy)
			return -ENOMEM;
	}

	low = si_mem_available() < (SZ_256M >> PAGE_SHIFT);
	spin_lock(&launch_lock);
	expire_learning();
	p = lookup_app(profiles, key);
	if (!enabled) {
		ret = -ENODEV;
	} else if (low) {
		stats.pressure++;
	} else if (!p || time_after_eq(jiffies, p->expires)) {
		stats.misses++;
	} else if (copy) {
		*copy = p->apk;
		result = 1;
	} else {
		result = sizeof(*arg);
	}
	spin_unlock(&launch_lock);

	/* Recheck the key on INFO. CLEAR may have run since SIZE. */
	if (!ret && copy && result && copy_to_user(&arg->apk, copy, sizeof(*copy)))
		ret = -EFAULT;
	if (!ret && put_user(result, &arg->result))
		ret = -EFAULT;
	if (!ret && copy && result) {
		spin_lock(&launch_lock);
		stats.delivered++;
		spin_unlock(&launch_lock);
	}
	kfree(copy);
	return ret;
}

static bool launch_client(void)
{
	return uid_eq(current_euid(), GLOBAL_ROOT_UID) ||
	       __kuid_val(current_euid()) == LB_SYSTEM_UID;
}

static int launch_open(struct inode *inode, struct file *file)
{
	return launch_client() ? nonseekable_open(inode, file) : -EACCES;
}

static long launch_ioctl(struct file *file, unsigned int cmd, unsigned long data)
{
	struct launch_reply __user *arg = (void __user *)data;
	struct launch_key key;
	unsigned int i;

	if (!launch_client())
		return -EACCES;
	if (cmd != LB_COLLECT && cmd != LB_CLEAR && cmd != LB_STOP &&
	    cmd != LB_SIZE && cmd != LB_INFO)
		return -ENOTTY;
	if (copy_from_user(&key, &arg->key, sizeof(key)))
		return -EFAULT;
	if (key.uid < 10000 || key.uid > 19999 || !key.package[0] ||
	    !memchr(key.package, '\0', sizeof(key.package)))
		return -EINVAL;
	for (i = 0; key.package[i]; i++)
		if (!isalnum(key.package[i]) && key.package[i] != '.' && key.package[i] != '_')
			return -EINVAL;
	if (cmd == LB_SIZE || cmd == LB_INFO)
		return launch_query(cmd, &key, arg);
	if (cmd == LB_COLLECT && (!key.tid || key.tid > PID_MAX_LIMIT))
		return -EINVAL;

	spin_lock(&launch_lock);
	if (!enabled) {
		spin_unlock(&launch_lock);
		return -ENODEV;
	}
	expire_learning();
	launch_control(cmd, &key);
	spin_unlock(&launch_lock);
	return 0;
}

static const struct file_operations launch_ops = {
	.owner = THIS_MODULE,
	.open = launch_open,
	.unlocked_ioctl = launch_ioctl,
	.llseek = no_llseek,
};

static struct miscdevice launch_device = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "iorap_dev",
	.fops = &launch_ops,
	.mode = 0600,
};

static int __maybe_unused launch_show(struct seq_file *m, void *unused)
{
	spin_lock(&launch_lock);
	expire_learning();
	seq_printf(m, "enabled %u busy %u starts %llu pages %llu saved %llu cleared %llu expired %llu misses %llu pressure %llu delivered %llu staged %llu\n",
		   enabled, !!learning.key.uid, stats.starts, stats.pages, stats.saved,
		   stats.cleared, stats.expired, stats.misses, stats.pressure, stats.delivered,
		   stats.staged);
	spin_unlock(&launch_lock);
	return 0;
}

static void launch_unregister(void)
{
	unregister_trace_android_vh_filemap_read(launch_read, NULL);
	unregister_trace_android_vh_filemap_fault_get_page(launch_fault, NULL);
	tracepoint_synchronize_unregister();
}

static int launch_enable(void)
{
	int ret;

	ret = register_trace_android_vh_filemap_fault_get_page(launch_fault, NULL);
	if (ret)
		return ret;
	ret = register_trace_android_vh_filemap_read(launch_read, NULL);
	if (ret) {
		unregister_trace_android_vh_filemap_fault_get_page(launch_fault, NULL);
		tracepoint_synchronize_unregister();
		return ret;
	}

	/* This tree leaves the assigned minor intact on deregistration. */
	launch_device.minor = MISC_DYNAMIC_MINOR;
	ret = misc_register(&launch_device);
	if (ret) {
		launch_unregister();
		return ret;
	}
	spin_lock(&launch_lock);
	enabled = true;
	spin_unlock(&launch_lock);
	return 0;
}

static int launch_set(const char *val, const struct kernel_param *kp)
{
	bool on;
	int ret = kstrtobool(val, &on);

	if (ret || on == enabled)
		return ret;
	if (!ready) {
		/* Boot parameters are parsed before the misc class exists. */
		enabled = on;
		return 0;
	}
	if (on)
		return launch_enable();

	spin_lock(&launch_lock);
	enabled = false;
	reset_learning();
	spin_unlock(&launch_lock);
	misc_deregister(&launch_device);
	launch_unregister();
	spin_lock(&launch_lock);
	memset(&learning, 0, sizeof(learning));
	memset(profiles, 0, sizeof(profiles));
	memset(trials, 0, sizeof(trials));
	spin_unlock(&launch_lock);
	return 0;
}

static const struct kernel_param_ops launch_param = {
	.set = launch_set,
	.get = param_get_bool,
};
module_param_cb(enabled, &launch_param, &enabled, 0600);
MODULE_PARM_DESC(enabled, "Provide bounded APK page hints to Android iorapd");

static int __init launch_init(void)
{
	ready = true;
	if (IS_ENABLED(CONFIG_PROC_FS) &&
	    !proc_create_single("yudi_iorap", 0400, NULL, launch_show))
		pr_warn("Could not create /proc/yudi_iorap\n");
	if (!enabled)
		return 0;

	enabled = false;
	return launch_enable();
}
late_initcall(launch_init);
