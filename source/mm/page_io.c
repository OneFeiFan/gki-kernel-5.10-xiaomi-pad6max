// SPDX-License-Identifier: GPL-2.0
/*
 *  linux/mm/page_io.c
 *
 *  Copyright (C) 1991, 1992, 1993, 1994  Linus Torvalds
 *
 *  Swap reorganised 29.12.95, 
 *  Asynchronous swapping added 30.12.95. Stephen Tweedie
 *  Removed race in async swapping. 14.4.1996. Bruno Haible
 *  Add swap of shared pages through the page cache. 20.2.1998. Stephen Tweedie
 *  Always use brw_page, life becomes simpler. 12 May 1998 Eric Biederman
 */

#include <linux/mm.h>
#include <linux/moduleparam.h>
#include <linux/kernel_stat.h>
#include <linux/gfp.h>
#include <linux/pagemap.h>
#include <linux/swap.h>
#include <linux/bio.h>
#include <linux/swapops.h>
#include <linux/buffer_head.h>
#include <linux/writeback.h>
#include <linux/frontswap.h>
#include <linux/blkdev.h>
#include <linux/psi.h>
#include <linux/uio.h>
#include <linux/sched/task.h>
#include <linux/kcompressd.h>
#include <trace/hooks/mm.h>

static struct bio *get_swap_bio(gfp_t gfp_flags,
				struct page *page, bio_end_io_t end_io)
{
	struct bio *bio;

	bio = bio_alloc(gfp_flags, 1);
	if (bio) {
		struct block_device *bdev;

		bio->bi_iter.bi_sector = map_swap_page(page, &bdev);
		bio_set_dev(bio, bdev);
		bio->bi_iter.bi_sector <<= PAGE_SHIFT - 9;
		bio->bi_end_io = end_io;

		bio_add_page(bio, page, thp_size(page), 0);
	}
	return bio;
}

void end_swap_bio_write(struct bio *bio)
{
	struct page *page = bio_first_page_all(bio);

	if (bio->bi_status) {
		SetPageError(page);
		/*
		 * We failed to write the page out to swap-space.
		 * Re-dirty the page in order to avoid it being reclaimed.
		 * Also print a dire warning that things will go BAD (tm)
		 * very quickly.
		 *
		 * Also clear PG_reclaim to avoid rotate_reclaimable_page()
		 */
		set_page_dirty(page);
		pr_alert_ratelimited("Write-error on swap-device (%u:%u:%llu)\n",
				     MAJOR(bio_dev(bio)), MINOR(bio_dev(bio)),
				     (unsigned long long)bio->bi_iter.bi_sector);
		ClearPageReclaim(page);
	}
	end_page_writeback(page);
	bio_put(bio);
}

static void end_swap_bio_read(struct bio *bio)
{
	struct page *page = bio_first_page_all(bio);
	struct task_struct *waiter = bio->bi_private;

	if (bio->bi_status) {
		SetPageError(page);
		ClearPageUptodate(page);
		pr_alert_ratelimited("Read-error on swap-device (%u:%u:%llu)\n",
				     MAJOR(bio_dev(bio)), MINOR(bio_dev(bio)),
				     (unsigned long long)bio->bi_iter.bi_sector);
		goto out;
	}

	SetPageUptodate(page);
out:
	unlock_page(page);
	WRITE_ONCE(bio->bi_private, NULL);
	bio_put(bio);
	if (waiter) {
		blk_wake_io_task(waiter);
		put_task_struct(waiter);
	}
}

int generic_swapfile_activate(struct swap_info_struct *sis,
				struct file *swap_file,
				sector_t *span)
{
	struct address_space *mapping = swap_file->f_mapping;
	struct inode *inode = mapping->host;
	unsigned blocks_per_page;
	unsigned long page_no;
	unsigned blkbits;
	sector_t probe_block;
	sector_t last_block;
	sector_t lowest_block = -1;
	sector_t highest_block = 0;
	int nr_extents = 0;
	int ret;

	blkbits = inode->i_blkbits;
	blocks_per_page = PAGE_SIZE >> blkbits;

	/*
	 * Map all the blocks into the extent tree.  This code doesn't try
	 * to be very smart.
	 */
	probe_block = 0;
	page_no = 0;
	last_block = i_size_read(inode) >> blkbits;
	while ((probe_block + blocks_per_page) <= last_block &&
			page_no < sis->max) {
		unsigned block_in_page;
		sector_t first_block;

		cond_resched();

		first_block = probe_block;
		ret = bmap(inode, &first_block);
		if (ret || !first_block)
			goto bad_bmap;

		/*
		 * It must be PAGE_SIZE aligned on-disk
		 */
		if (first_block & (blocks_per_page - 1)) {
			probe_block++;
			goto reprobe;
		}

		for (block_in_page = 1; block_in_page < blocks_per_page;
					block_in_page++) {
			sector_t block;

			block = probe_block + block_in_page;
			ret = bmap(inode, &block);
			if (ret || !block)
				goto bad_bmap;

			if (block != first_block + block_in_page) {
				/* Discontiguity */
				probe_block++;
				goto reprobe;
			}
		}

		first_block >>= (PAGE_SHIFT - blkbits);
		if (page_no) {	/* exclude the header page */
			if (first_block < lowest_block)
				lowest_block = first_block;
			if (first_block > highest_block)
				highest_block = first_block;
		}

		/*
		 * We found a PAGE_SIZE-length, PAGE_SIZE-aligned run of blocks
		 */
		ret = add_swap_extent(sis, page_no, 1, first_block);
		if (ret < 0)
			goto out;
		nr_extents += ret;
		page_no++;
		probe_block += blocks_per_page;
reprobe:
		continue;
	}
	ret = nr_extents;
	*span = 1 + highest_block - lowest_block;
	if (page_no == 0)
		page_no = 1;	/* force Empty message */
	sis->max = page_no;
	sis->pages = page_no - 1;
	sis->highest_bit = page_no - 1;
out:
	return ret;
bad_bmap:
	pr_err("swapon: swapfile has holes\n");
	ret = -EINVAL;
	goto out;
}

static bool swap_sched_async_compress(struct page *page)
{
	struct kcompress_t *kc = &kcompress_data[numa_node_id()];
	bool queued = false;

	if (!current_is_kswapd() || !PageAnon(page) ||
	    !data_race(page_swap_info(page)->flags & SWP_SYNCHRONOUS_IO))
		return false;

	/*
	 * The producer can drop its isolation reference before the worker
	 * has finished accounting a synchronous write that unlocks the page.
	 */
	get_page(page);
	/* Multiple kswapd producers share a single consumer per node. */
	spin_lock(&kc->producer_lock);
	if (kc->accepting && kfifo_avail(&kc->kcompress_fifo) >= sizeof(page))
		queued = kfifo_in(&kc->kcompress_fifo, &page, sizeof(page)) == sizeof(page);
	spin_unlock(&kc->producer_lock);
	if (queued)
		wake_up_interruptible(&kc->kcompressd_wait);
	else
		put_page(page);
	return queued;
}

/*
 * We may have stale swap cache pages in memory: notice
 * them here and get rid of the unnecessary final write.
 */
int swap_writepage(struct page *page, struct writeback_control *wbc)
{
	int ret = 0;

	if (try_to_free_swap(page)) {
		unlock_page(page);
		goto out;
	}
	/*
	 * Arch code may have to preserve more data than just the page
	 * contents, e.g. memory tags.
	 */
	ret = arch_prepare_to_swap(page);
	if (ret) {
		set_page_dirty(page);
		unlock_page(page);
		goto out;
	}
	if (frontswap_store(page) == 0) {
		set_page_writeback(page);
		unlock_page(page);
		end_page_writeback(page);
		goto out;
	}

	/*
	 * Compression within zswap and zram might block rmap, unmap
	 * of both file and anon pages, try to do compression async
	 * if possible
	 */
	if (swap_sched_async_compress(page))
		return 0;

	ret = __swap_writepage(page, wbc, end_swap_bio_write);
out:
	return ret;
}

int kcompressd(void *p)
{
	pg_data_t *pgdat = (pg_data_t *)p;
	struct kcompress_t *kc = &kcompress_data[pgdat->node_id];
	struct page *page;
	struct writeback_control wbc = {
		.sync_mode = WB_SYNC_NONE,
		.nr_to_write = SWAP_CLUSTER_MAX,
		.range_start = 0,
		.range_end = LLONG_MAX,
		.for_reclaim = 1,
	};

	/*
	 * Tell the memory management that we're a "memory allocator",
	 * and that if we need more memory we should get access to it
	 * regardless (see "__alloc_pages()"). "kswapd" should
	 * never get caught in the normal page freeing logic.
	 *
	 * (Kswapd normally doesn't need memory anyway, but sometimes
	 * you need a small amount of memory in order to be able to
	 * page out something else, and this flag essentially protects
	 * us from recursively trying to free more memory as we're
	 * trying to free the first piece of memory in the first place).
	 */
	current->flags |= PF_MEMALLOC | PF_KSWAPD;

	/* Do not transfer ownership until this thread can drain the FIFO. */
	spin_lock(&kc->producer_lock);
	kc->accepting = true;
	spin_unlock(&kc->producer_lock);
	for (;;) {
		bool stopping;

		wait_event_interruptible(kc->kcompressd_wait,
				kthread_should_stop() || !kfifo_is_empty(&kc->kcompress_fifo));
		stopping = kthread_should_stop();
		if (stopping) {
			spin_lock(&kc->producer_lock);
			kc->accepting = false;
			spin_unlock(&kc->producer_lock);
		}
		while (kfifo_out(&kc->kcompress_fifo, &page, sizeof(page)) == sizeof(page)) {
			__swap_writepage(page, &wbc, end_swap_bio_write);
			put_page(page);
		}
		if (stopping)
			break;
	}
	current->flags &= ~(PF_MEMALLOC | PF_KSWAPD);

	return 0;
}

static inline void count_swpout_vm_event(struct page *page)
{
#ifdef CONFIG_TRANSPARENT_HUGEPAGE
	if (unlikely(PageTransHuge(page)))
		count_vm_event(THP_SWPOUT);
#endif
	count_vm_events(PSWPOUT, thp_nr_pages(page));
}

#if defined(CONFIG_MEMCG) && defined(CONFIG_BLK_CGROUP)
static void bio_associate_blkg_from_page(struct bio *bio, struct page *page)
{
	struct cgroup_subsys_state *css;

	if (!page->mem_cgroup)
		return;

	rcu_read_lock();
	css = cgroup_e_css(page->mem_cgroup->css.cgroup, &io_cgrp_subsys);
	bio_associate_blkg_from_css(bio, css);
	rcu_read_unlock();
}
#else
#define bio_associate_blkg_from_page(bio, page)		do { } while (0)
#endif /* CONFIG_MEMCG && CONFIG_BLK_CGROUP */

#if defined(CONFIG_ZRAM) && defined(CONFIG_ZRAM_WRITEBACK)
static unsigned int zram_bio __read_mostly;

struct zram_bio_counts {
	atomic64_t backed, source, sync, filtered, eligible;
	atomic64_t plug, nested, blkg;
	atomic64_t offline, full, ready;
};

static struct zram_bio_counts zram_counts;

static int zram_bio_set(const char *val, const struct kernel_param *kp)
{
	unsigned int mode;
	int ret;

	ret = kstrtouint(val, 0, &mode);
	if (ret)
		return ret;
	if (mode > 1)
		return -EINVAL;
	WRITE_ONCE(zram_bio, mode);
	return 0;
}

static const struct kernel_param_ops zram_bio_ops = {
	.set = zram_bio_set,
	.get = param_get_uint,
};
module_param_cb(zram_bio, &zram_bio_ops, &zram_bio, 0600);
MODULE_PARM_DESC(zram_bio, "Observe swap writes to writeback ZRAM (0 off, 1 count)");

static int zram_bio_stats_get(char *buf, const struct kernel_param *kp)
{
	const struct zram_bio_counts *c = &zram_counts;
	int n;

	n = scnprintf(buf, PAGE_SIZE, "enabled %u\n", READ_ONCE(zram_bio));
	n += scnprintf(buf + n, PAGE_SIZE - n,
		       "backed %lld source %lld sync %lld filtered %lld eligible %lld",
		       atomic64_read(&c->backed), atomic64_read(&c->source),
		       atomic64_read(&c->sync), atomic64_read(&c->filtered),
		       atomic64_read(&c->eligible));
	n += scnprintf(buf + n, PAGE_SIZE - n,
		       " plug %lld nested %lld blkg %lld offline %lld full %lld ready %lld\n",
		       atomic64_read(&c->plug), atomic64_read(&c->nested),
		       atomic64_read(&c->blkg), atomic64_read(&c->offline),
		       atomic64_read(&c->full), atomic64_read(&c->ready));
	return n;
}

/* Boot parameters can reach .set even for a read-only sysfs attribute. */
static int zram_bio_stats_set(const char *val, const struct kernel_param *kp)
{
	return -EPERM;
}

static const struct kernel_param_ops zram_bio_stats_ops = {
	.set = zram_bio_stats_set,
	.get = zram_bio_stats_get,
};
module_param_cb(zram_bio_stats, &zram_bio_stats_ops, NULL, 0400);

/* PF_KSWAPD alone also matches the Kcompressd consumer. */
static bool zram_bio_kswapd(pg_data_t *pgdat)
{
	int i;

	if (!current_is_kswapd())
		return false;
	if (current == READ_ONCE(pgdat->kswapd))
		return true;
	for (i = 0; i < MAX_KSWAPD_THREADS; i++)
		if (current == READ_ONCE(pgdat->mkswapd[i]))
			return true;
	return false;
}

/*
 * Observe the completed BIO setup while the caller still holds the page
 * lock. Do not transfer ownership or move submission out of its task.
 */
static void observe_zram_bio(struct page *page, struct swap_info_struct *sis,
			     struct writeback_control *wbc, struct bio *bio)
{
	const unsigned long required = SWP_BLKDEV | SWP_VALID | SWP_WRITEOK;
	struct zram_bio_counts *c = &zram_counts;
	struct kcompress_t *kc;
	atomic64_t *state;
	unsigned long flags;
	int nid;

	if (likely(!READ_ONCE(zram_bio)) || !zram_is_wb_disk(bio->bi_disk))
		return;

	atomic64_inc(&c->backed);
	flags = READ_ONCE(sis->flags);
	if ((flags & SWP_SYNCHRONOUS_IO) || wbc->sync_mode != WB_SYNC_NONE ||
	    wbc->for_sync || (bio->bi_opf & REQ_SYNC)) {
		atomic64_inc(&c->sync);
		return;
	}
	nid = numa_node_id();
	if (!wbc->for_reclaim || !zram_bio_kswapd(NODE_DATA(nid))) {
		atomic64_inc(&c->source);
		return;
	}
	if ((flags & (required | SWP_FS_OPS)) != required ||
	    bio->bi_opf != (REQ_OP_WRITE | REQ_SWAP) || !PageAnon(page) ||
	    !PageSwapCache(page) || !PageLocked(page) || PageWriteback(page) ||
	    PageCompound(page)) {
		atomic64_inc(&c->filtered);
		return;
	}

	atomic64_inc(&c->eligible);
	if (current->plug)
		atomic64_inc(&c->plug);
	if (current->bio_list)
		atomic64_inc(&c->nested);
#ifdef CONFIG_BLK_CGROUP
	if (bio->bi_blkg)
		atomic64_inc(&c->blkg);
#endif

	/* Match the existing page producer. This snapshot reserves no slot. */
	kc = &kcompress_data[nid];
	spin_lock(&kc->producer_lock);
	if (!kc->accepting)
		state = &c->offline;
	else if (kfifo_avail(&kc->kcompress_fifo) < sizeof(page))
		state = &c->full;
	else
		state = &c->ready;
	spin_unlock(&kc->producer_lock);
	atomic64_inc(state);
}
#else
static inline void observe_zram_bio(struct page *page, struct swap_info_struct *sis,
				    struct writeback_control *wbc, struct bio *bio)
{
}
#endif

int __swap_writepage(struct page *page, struct writeback_control *wbc,
		bio_end_io_t end_write_func)
{
	struct bio *bio;
	int ret;
	struct swap_info_struct *sis = page_swap_info(page);
	bool skip = false;

	VM_BUG_ON_PAGE(!PageSwapCache(page), page);
	if (data_race(sis->flags & SWP_FS_OPS)) {
		struct kiocb kiocb;
		struct file *swap_file = sis->swap_file;
		struct address_space *mapping = swap_file->f_mapping;
		struct bio_vec bv = {
			.bv_page = page,
			.bv_len  = PAGE_SIZE,
			.bv_offset = 0
		};
		struct iov_iter from;

		iov_iter_bvec(&from, ITER_SOURCE, &bv, 1, PAGE_SIZE);
		init_sync_kiocb(&kiocb, swap_file);
		kiocb.ki_pos = page_file_offset(page);

		set_page_writeback(page);
		unlock_page(page);
		ret = mapping->a_ops->direct_IO(&kiocb, &from);
		if (ret == PAGE_SIZE) {
			trace_android_vh_count_pswpout(sis);
			count_vm_event(PSWPOUT);
			ret = 0;
		} else {
			/*
			 * In the case of swap-over-nfs, this can be a
			 * temporary failure if the system has limited
			 * memory for allocating transmit buffers.
			 * Mark the page dirty and avoid
			 * rotate_reclaimable_page but rate-limit the
			 * messages but do not flag PageError like
			 * the normal direct-to-bio case as it could
			 * be temporary.
			 */
			set_page_dirty(page);
			ClearPageReclaim(page);
			pr_err_ratelimited("Write error on dio swapfile (%llu)\n",
					   page_file_offset(page));
		}
		end_page_writeback(page);
		return ret;
	}

	ret = bdev_write_page(sis->bdev, swap_page_sector(page), page, wbc);
	if (!ret) {
		trace_android_vh_count_swpout_vm_event(sis, page, &skip);
		if (!skip)
			count_swpout_vm_event(page);
		return 0;
	}

	bio = get_swap_bio(GFP_NOIO, page, end_write_func);
	if (bio == NULL) {
		set_page_dirty(page);
		unlock_page(page);
		return -ENOMEM;
	}
	bio->bi_opf = REQ_OP_WRITE | REQ_SWAP | wbc_to_write_flags(wbc);
	bio_associate_blkg_from_page(bio, page);
	observe_zram_bio(page, sis, wbc, bio);
	trace_android_vh_count_swpout_vm_event(sis, page, &skip);
	if (!skip)
		count_swpout_vm_event(page);
	set_page_writeback(page);
	unlock_page(page);
	submit_bio(bio);

	return 0;
}

int swap_readpage(struct page *page, bool synchronous)
{
	struct bio *bio;
	int ret = 0;
	struct swap_info_struct *sis = page_swap_info(page);
	blk_qc_t qc;
	struct gendisk *disk;
	unsigned long pflags;

	VM_BUG_ON_PAGE(!PageSwapCache(page) && !synchronous, page);
	VM_BUG_ON_PAGE(!PageLocked(page), page);
	VM_BUG_ON_PAGE(PageUptodate(page), page);

	/*
	 * Count submission time as memory stall. When the device is congested,
	 * or the submitting cgroup IO-throttled, submission can be a
	 * significant part of overall IO time.
	 */
	psi_memstall_enter(&pflags);

	if (frontswap_load(page) == 0) {
		SetPageUptodate(page);
		unlock_page(page);
		goto out;
	}

	if (data_race(sis->flags & SWP_FS_OPS)) {
		struct file *swap_file = sis->swap_file;
		struct address_space *mapping = swap_file->f_mapping;

		ret = mapping->a_ops->readpage(swap_file, page);
		if (!ret) {
			trace_android_vh_count_pswpin(sis);
			count_vm_event(PSWPIN);
		}
		goto out;
	}

	if (sis->flags & SWP_SYNCHRONOUS_IO) {
		ret = bdev_read_page(sis->bdev, swap_page_sector(page), page);
		if (!ret) {
			trace_android_vh_count_pswpin(sis);
			count_vm_event(PSWPIN);
			goto out;
		}
	}

	ret = 0;
	bio = get_swap_bio(GFP_KERNEL, page, end_swap_bio_read);
	if (bio == NULL) {
		unlock_page(page);
		ret = -ENOMEM;
		goto out;
	}
	disk = bio->bi_disk;
	/*
	 * Keep this task valid during swap readpage because the oom killer may
	 * attempt to access it in the page fault retry time check.
	 */
	bio_set_op_attrs(bio, REQ_OP_READ, 0);
	if (synchronous) {
		bio->bi_opf |= REQ_HIPRI;
		get_task_struct(current);
		bio->bi_private = current;
	}
	trace_android_vh_count_pswpin(sis);
	count_vm_event(PSWPIN);
	bio_get(bio);
	qc = submit_bio(bio);
	while (synchronous) {
		set_current_state(TASK_UNINTERRUPTIBLE);
		if (!READ_ONCE(bio->bi_private))
			break;

		if (!blk_poll(disk->queue, qc, true))
			blk_io_schedule();
	}
	__set_current_state(TASK_RUNNING);
	bio_put(bio);

out:
	psi_memstall_leave(&pflags);
	return ret;
}

int swap_set_page_dirty(struct page *page)
{
	struct swap_info_struct *sis = page_swap_info(page);

	if (data_race(sis->flags & SWP_FS_OPS)) {
		struct address_space *mapping = sis->swap_file->f_mapping;

		VM_BUG_ON_PAGE(!PageSwapCache(page), page);
		return mapping->a_ops->set_page_dirty(page);
	} else {
		return __set_page_dirty_no_writeback(page);
	}
}
