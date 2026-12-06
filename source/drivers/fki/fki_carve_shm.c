// SPDX-License-Identifier: GPL-2.0-only
/*
 * fki carve shared memory device: 16 KiB-granular blocks out of the top of the
 * carve-out, the RAM outside the host kernel's memory that the hosted kernel's
 * DRAM comes from.
 *
 * The hosted kernel's Venus shared memory (command and reply rings, CS pools)
 * is plain CPU memory shared between the host renderer and the guest: it needs
 * no struct page, no GPU import and no physical contiguity, only 16 KiB
 * granularity so the guest can map it with its own page size.  Allocating it
 * here keeps it out of the host's CMA pools and out of Linux's memory entirely.
 *
 * /dev/fki-carve, one allocation per open file:
 *   ioctl(FKI_SHM_ALLOC, struct fki_shm_alloc *)  allocate, get its physical address
 *   mmap()                                        the whole allocation, PFNMAP
 * The hostcall XLATE (follow_pfnmap) resolves the mmapped pages to physical
 * addresses without a struct page.
 */
#include <linux/fs.h>
#include <linux/ioctl.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

#include "fki_internal.h"

#define FKI_SHM_ALIGN		16384UL
#define FKI_SHM_SHIFT		14
#define FKI_SHM_DEFAULT_MB	384
#define FKI_SHM_MAX_MB		2048

/* MiB reserved out of the top of the carve-out for this device (0: no
 * device).  fki.carve_shm_mb= on the kernel command line; the value read here
 * is clamped to [0, FKI_SHM_MAX_MB] and must leave room for the guest below.
 */
static unsigned long carve_shm_mb = FKI_SHM_DEFAULT_MB;
module_param(carve_shm_mb, ulong, 0444);
MODULE_PARM_DESC(carve_shm_mb, "MiB at the top of the carve-out for /dev/fki-carve (default 384, max 2048; 0 disables)");

struct fki_shm_alloc {
	__u64 size;
	__u64 pa;
	__u64 size_out;
};

#define FKI_SHM_ALLOC		_IOWR('X', 2, struct fki_shm_alloc)

struct fki_shm_file {
	unsigned long first;	/* first block */
	unsigned long blocks;
};

static unsigned long fki_shm_base;
static unsigned long fki_shm_mb;
static unsigned long fki_shm_nblocks;
static unsigned long *fki_shm_bits;
static DEFINE_MUTEX(fki_shm_lock);

/* MB reserved out of the top of the carve for this device (0: no device).
 * fki_contig_alloc keeps the guest's DRAM below it.
 */
unsigned long fki_carve_shm_mb(void)
{
	return READ_ONCE(fki_shm_mb);
}

static unsigned long fki_shm_find_run(unsigned long n)
{
	unsigned long i, run = 0;

	for (i = 0; i < fki_shm_nblocks; i++) {
		if (test_bit(i, fki_shm_bits)) {
			run = 0;
			continue;
		}
		if (++run == n)
			return i - n + 1;
	}
	return ULONG_MAX;
}

static int fki_shm_open(struct inode *inode, struct file *file)
{
	/* misc_open() stores the miscdevice in private_data before calling
	 * this open; clear it so ioctl/release start with no allocation. */
	file->private_data = NULL;
	return 0;
}

static int fki_shm_release(struct inode *inode, struct file *file)
{
	struct fki_shm_file *c = file->private_data;
	unsigned long i;

	if (!c)
		return 0;
	mutex_lock(&fki_shm_lock);
	for (i = 0; i < c->blocks; i++)
		clear_bit(c->first + i, fki_shm_bits);
	mutex_unlock(&fki_shm_lock);
	kfree(c);
	file->private_data = NULL;
	return 0;
}

static long fki_shm_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct fki_shm_alloc a;
	struct fki_shm_file *c;
	unsigned long n, first;

	if (cmd != FKI_SHM_ALLOC)
		return -ENOTTY;
	if (file->private_data)
		return -EBUSY;
	if (copy_from_user(&a, (void __user *)arg, sizeof(a)))
		return -EFAULT;
	if (!a.size || a.size > (fki_shm_mb << 20))
		return -EINVAL;
	n = DIV_ROUND_UP(a.size, FKI_SHM_ALIGN);

	mutex_lock(&fki_shm_lock);
	first = fki_shm_find_run(n);
	if (first != ULONG_MAX)
		for (n = 0; n < DIV_ROUND_UP(a.size, FKI_SHM_ALIGN); n++)
			set_bit(first + n, fki_shm_bits);
	mutex_unlock(&fki_shm_lock);
	if (first == ULONG_MAX)
		return -ENOMEM;

	c = kzalloc(sizeof(*c), GFP_KERNEL);
	if (!c) {
		mutex_lock(&fki_shm_lock);
		for (n = 0; n < DIV_ROUND_UP(a.size, FKI_SHM_ALIGN); n++)
			clear_bit(first + n, fki_shm_bits);
		mutex_unlock(&fki_shm_lock);
		return -ENOMEM;
	}
	c->first = first;
	c->blocks = DIV_ROUND_UP(a.size, FKI_SHM_ALIGN);
	file->private_data = c;

	a.pa = fki_shm_base + (first << FKI_SHM_SHIFT);
	a.size_out = c->blocks << FKI_SHM_SHIFT;
	if (copy_to_user((void __user *)arg, &a, sizeof(a))) {
		fki_shm_release(NULL, file);
		return -EFAULT;
	}
	return 0;
}

static int fki_shm_mmap(struct file *file, struct vm_area_struct *vma)
{
	struct fki_shm_file *c = file->private_data;
	unsigned long len = vma->vm_end - vma->vm_start;
	unsigned long pa;

	if (!c)
		return -EINVAL;
	if (vma->vm_pgoff)
		return -EINVAL;
	if (len > (c->blocks << FKI_SHM_SHIFT))
		return -EINVAL;
	pa = fki_shm_base + (c->first << FKI_SHM_SHIFT);
	/* Normal cacheable memory: the guest maps the same physical pages with
	 * its own (cached) attributes and both sides write them.
	 */
	vma->vm_page_prot = PAGE_SHARED;
	return remap_pfn_range(vma, vma->vm_start, pa >> PAGE_SHIFT, len,
			       vma->vm_page_prot);
}

static const struct file_operations fki_shm_fops = {
	.owner = THIS_MODULE,
	.open = fki_shm_open,
	.release = fki_shm_release,
	.unlocked_ioctl = fki_shm_ioctl,
	.mmap = fki_shm_mmap,
	.llseek = noop_llseek,
};

static struct miscdevice fki_shm_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "fki-carve",
	.fops = &fki_shm_fops,
	.mode = 0666,
};

int __init fki_carve_shm_init(void)
{
	unsigned long base, mb;
	unsigned long shm_mb = carve_shm_mb;

	if (!fki_carve_params(&base, &mb))
		return 0;
	if (shm_mb > FKI_SHM_MAX_MB) {
		pr_warn("fki: carve shm: %lu MiB exceeds the %d MiB maximum, clamped\n",
			shm_mb, FKI_SHM_MAX_MB);
		shm_mb = FKI_SHM_MAX_MB;
	}
	if (!shm_mb)
		return 0;
	if (shm_mb >= mb) {
		pr_warn("fki: carve shm: %lu MiB does not fit in the %lu MiB carve-out, no /dev/fki-carve\n",
			shm_mb, mb);
		return 0;
	}
	if (fki_carve_validate(base + ((mb - shm_mb) << 20), shm_mb << 20)) {
		pr_warn("fki: carve shm: tail %lu MiB not all RAM, no /dev/fki-carve\n",
			shm_mb);
		return 0;
	}
	fki_shm_base = base + ((mb - shm_mb) << 20);
	fki_shm_nblocks = (shm_mb << 20) >> FKI_SHM_SHIFT;
	fki_shm_bits = kcalloc(BITS_TO_LONGS(fki_shm_nblocks), sizeof(long),
			       GFP_KERNEL);
	if (!fki_shm_bits)
		return -ENOMEM;
	WRITE_ONCE(fki_shm_mb, shm_mb);
	if (misc_register(&fki_shm_dev)) {
		pr_warn("fki: carve shm: no /dev/fki-carve\n");
		WRITE_ONCE(fki_shm_mb, 0);
		return 0;
	}
	pr_info("fki: carve shm: %lu MiB at %#lx for /dev/fki-carve (guest DRAM limited to %lu MiB)\n",
		shm_mb, fki_shm_base, mb - shm_mb);
	return 0;
}
