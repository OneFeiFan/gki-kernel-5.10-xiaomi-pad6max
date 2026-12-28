// SPDX-License-Identifier: GPL-2.0-only
/*
 * Foreign kernel interface, version 0: see include/linux/fki.h.
 *
 * In-tree form for the android12-5.10 GKI kernel (Xiaomi Pad 6 Max, yudi),
 * ported from xnulinux's out-of-tree fki-ko/fki_mod.c:
 *  - kernel symbols are referenced directly instead of through kallsyms and a
 *    kprobe, so every indirect call goes through a Clang CFI jump table entry
 *    of the right type (CONFIG_CFI_CLANG);
 *  - the kernel-fault and die() hooks are called from arch/arm64 instead of
 *    kprobes on __do_kernel_fault and die (fki_kernel_fault, fki_kernel_die);
 *  - the top foreign window also works with 39-bit, 3-level kernel page tables
 *    (VA_BITS=39): TTBR1's root table is the L1 table, and the window is kept
 *    out of vmalloc from boot (fki_window_reserve);
 *  - 5.10 signatures: cma_alloc/cma_release, free_contig_range, no INIT_CSD.
 *
 * Exports are plain EXPORT_SYMBOL on purpose: this file defines a narrow,
 * stable, semantic interface of its own, and nothing behind it is
 * re-exported.
 */
#include <linux/fki.h>
#include <linux/fki-boot.h>
#include <linux/memblock.h>
#include "fki_internal.h"
#include <linux/firmware.h>
#include <linux/gfp.h>
#include <linux/irqflags.h>
#include <linux/mm.h>
#include <linux/io.h>
#include <linux/efi.h>
#include <linux/ioport.h>
#include <linux/module.h>
#include <linux/preempt.h>
#include <linux/printk.h>
#include <linux/random.h>
#include <linux/slab.h>
#include <linux/timekeeping.h>
#include <linux/sched.h>
#include <linux/cpumask.h>
#include <linux/vmalloc.h>
#include <asm/arch_timer.h>
#include <asm/fixmap.h>
#include <asm/memory.h>
#include <asm/neon.h>
#include <asm/pgtable.h>
#include <asm/sysreg.h>
#include <asm/tlbflush.h>
#include <asm/barrier.h>
#include <linux/cma.h>
#include <linux/dma-map-ops.h>
#include <asm/sections.h>
#include <asm/memory.h>
#include <asm/pgtable.h>
#include <asm/cpufeature.h>
#include <asm/set_memory.h>
#include <linux/hrtimer.h>
#include <linux/kthread.h>
#include <linux/smp.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/sched.h>
#include <linux/fs.h>
#include <asm/stacktrace.h>
#include <linux/netdevice.h>
#include <linux/etherdevice.h>
#include <linux/skbuff.h>

int fki_version(void)
{
	return FKI_VERSION;
}
EXPORT_SYMBOL(fki_version);

void fki_log(const char *s, unsigned long len)
{
	pr_info("fki: %.*s\n", (int)len, s);
}
EXPORT_SYMBOL(fki_log);
/* what an operator must see even with the console quiet (an XNU panic, a CPU gone silent): KERN_ALERT */
void fki_log_alert(const char *s, unsigned long len)
{
	pr_alert("fki: %.*s\n", (int)len, s);
}
EXPORT_SYMBOL(fki_log_alert);


/*
 * In-tree: the kernel's own functions and variables, referenced directly. The pointers stay so the code below reads as
 * upstream's; their types match the 5.10 prototypes exactly, because Clang CFI checks the type of every indirect call.
 */
typedef int (*set_memory_fn)(unsigned long addr, int numpages);
typedef struct page *(*alloc_contig_fn)(unsigned long nr_pages, gfp_t gfp, int nid, nodemask_t *nodemask);
typedef void (*free_contig_fn)(unsigned long pfn, unsigned int nr_pages);
static alloc_contig_fn p_alloc_contig;
static free_contig_fn p_free_contig;
static struct cma **p_cma_area;	/* the default CMA area (cma= on the command line), if any */
static struct page *(*p_cma_alloc)(struct cma *, size_t, unsigned int, gfp_t);
static bool (*p_cma_release)(struct cma *, const struct page *, unsigned int);
static set_memory_fn p_set_memory_x, p_set_memory_nx;
static unsigned long p_stext, p_end;
static u64 *p_kimage_voffset;
static int (*p_efi_mem_type)(unsigned long);	/* the firmware's memory map: is the carve-out RAM at all */

static int fki_resolve(void)
{
	if (p_set_memory_x)
		return 0;
	p_alloc_contig = alloc_contig_pages;
	p_free_contig = free_contig_range;
#ifdef CONFIG_DMA_CMA
	p_cma_area = &dma_contiguous_default_area;
#endif
#ifdef CONFIG_CMA
	p_cma_alloc = cma_alloc;
	p_cma_release = cma_release;
#endif
	p_set_memory_nx = set_memory_nx;
	p_stext = (unsigned long)_stext;
	p_end = (unsigned long)_end;
	p_kimage_voffset = &kimage_voffset;
#ifdef CONFIG_EFI
	p_efi_mem_type = efi_mem_type;
#endif
	p_set_memory_x = set_memory_x;
	return 0;
}

int fki_region_alloc(unsigned long size, struct fki_region *r)
{
	unsigned long n = PAGE_ALIGN(size) >> PAGE_SHIFT;
	void *va;
	int err;

	/* vmap() memory is never executable on current kernels; vmalloc + set_memory_x is (out-of-tree form). */
	err = fki_resolve();
	if (err)
		return err;
	va = vzalloc(n << PAGE_SHIFT);
	if (!va)
		return -ENOMEM;
	err = p_set_memory_x((unsigned long)va, n);
	if (err) {
		vfree(va);
		return err;
	}
	r->va = va;
	r->pa = page_to_phys(vmalloc_to_page(va));
	r->size = n << PAGE_SHIFT;
	r->handle = NULL;
	return 0;
}
EXPORT_SYMBOL(fki_region_alloc);

void fki_region_free(struct fki_region *r)
{
	p_set_memory_nx((unsigned long)r->va, r->size >> PAGE_SHIFT);
	vfree(r->va);
}
EXPORT_SYMBOL(fki_region_free);

int fki_blob_get(const char *name, const void **data, unsigned long *size, void **handle)
{
	const struct firmware *fw;
	int err = request_firmware(&fw, name, NULL);

	if (err)
		return err;
	*data = fw->data;
	*size = fw->size;
	*handle = (void *)fw;
	return 0;
}
EXPORT_SYMBOL(fki_blob_get);

void fki_blob_put(void *handle)
{
	release_firmware(handle);
}
EXPORT_SYMBOL(fki_blob_put);

#define FKI_SCTLR_EN (SCTLR_ELx_ENIA | SCTLR_ELx_ENIB | SCTLR_ELx_ENDA | SCTLR_ELx_ENDB)


static __always_inline void keys_read(struct fki_pac_keys *k)
{
	k->ia[0] = read_sysreg_s(SYS_APIAKEYLO_EL1); k->ia[1] = read_sysreg_s(SYS_APIAKEYHI_EL1);
	k->ib[0] = read_sysreg_s(SYS_APIBKEYLO_EL1); k->ib[1] = read_sysreg_s(SYS_APIBKEYHI_EL1);
	k->da[0] = read_sysreg_s(SYS_APDAKEYLO_EL1); k->da[1] = read_sysreg_s(SYS_APDAKEYHI_EL1);
	k->db[0] = read_sysreg_s(SYS_APDBKEYLO_EL1); k->db[1] = read_sysreg_s(SYS_APDBKEYHI_EL1);
	k->ga[0] = read_sysreg_s(SYS_APGAKEYLO_EL1); k->ga[1] = read_sysreg_s(SYS_APGAKEYHI_EL1);
	k->sctlr_en = read_sysreg(sctlr_el1) & FKI_SCTLR_EN;
}

static __always_inline void keys_write(const struct fki_pac_keys *k)
{
	write_sysreg_s(k->ia[0], SYS_APIAKEYLO_EL1); write_sysreg_s(k->ia[1], SYS_APIAKEYHI_EL1);
	write_sysreg_s(k->ib[0], SYS_APIBKEYLO_EL1); write_sysreg_s(k->ib[1], SYS_APIBKEYHI_EL1);
	write_sysreg_s(k->da[0], SYS_APDAKEYLO_EL1); write_sysreg_s(k->da[1], SYS_APDAKEYHI_EL1);
	write_sysreg_s(k->db[0], SYS_APDBKEYLO_EL1); write_sysreg_s(k->db[1], SYS_APDBKEYHI_EL1);
	write_sysreg_s(k->ga[0], SYS_APGAKEYLO_EL1); write_sysreg_s(k->ga[1], SYS_APGAKEYHI_EL1);
	sysreg_clear_set(sctlr_el1, FKI_SCTLR_EN, k->sctlr_en & FKI_SCTLR_EN);
	isb();
}

/*
 * The foreign kernel uses the FP/SIMD registers (its user threads' state, its own SIMD code) without Linux knowing.
 * Linux skips reloading a task's FP/SIMD state when it believes this CPU's registers still hold it, so a task that ran
 * here before would come back with the foreign kernel's register contents (random user-space crashes on the hosted
 * kernel's CPU). Before the foreign kernel runs (on entry, and each time it resumes after Linux ran), save the current
 * task's state and make Linux forget whose state the registers hold: an empty kernel-mode NEON section does both.
 * Nothing of the foreign kernel's needs keeping across that: its kernel code does not keep FP/SIMD values across calls
 * into the host, and it saves its user threads' registers on each exception.
 */
static void fki_fpsimd_forget(void)
{
	/* 5.10: kernel_neon_begin() takes no state; it saves the task's state and flushes this CPU's ownership the same */
	kernel_neon_begin();
	kernel_neon_end();
}

__attribute__((target("branch-protection=none"))) unsigned long fki_enter(const struct fki_pac_keys *foreign, struct fki_pac_keys *saved)
{
	unsigned long flags;

	fki_fpsimd_forget();
	preempt_disable();
	local_irq_save(flags);
	keys_read(saved);
	keys_write(foreign);
	return flags;
}
EXPORT_SYMBOL(fki_enter);

__attribute__((target("branch-protection=none"))) void fki_leave(unsigned long cookie, const struct fki_pac_keys *saved)
{
	keys_write(saved);
	local_irq_restore(cookie);
	preempt_enable();
}
EXPORT_SYMBOL(fki_leave);

__attribute__((target("branch-protection=none"))) void fki_pac_swap(const struct fki_pac_keys *load, struct fki_pac_keys *save)
{
	keys_read(save);
	keys_write(load);
}
EXPORT_SYMBOL(fki_pac_swap);

fki_u64 fki_counter_frequency(void)
{
	return arch_timer_get_cntfrq();
}
EXPORT_SYMBOL(fki_counter_frequency);

fki_u64 fki_counter(void)
{
	return __arch_counter_get_cntvct();
}
EXPORT_SYMBOL(fki_counter);

void fki_random(void *buf, unsigned long len)
{
	get_random_bytes(buf, len);
}
EXPORT_SYMBOL(fki_random);

int fki_bind_cpu(int cpu)
{
	if (cpu < 0 || cpu >= nr_cpu_ids || !cpu_online(cpu))
		return -EINVAL;
	return set_cpus_allowed_ptr(current, cpumask_of(cpu));
}
EXPORT_SYMBOL(fki_bind_cpu);

void *fki_thread_start(int (*fn)(void *), void *arg, int cpu, const char *name)
{
	struct task_struct *t;

	if (cpu < 0 || cpu >= nr_cpu_ids || !cpu_online(cpu))
		return NULL;
	t = kthread_create(fn, arg, "%s", name);
	if (IS_ERR(t))
		return NULL;
	kthread_bind(t, cpu);
	get_task_struct(t);
	wake_up_process(t);
	return t;
}
EXPORT_SYMBOL(fki_thread_start);

void fki_thread_stop(void *thread)
{
	if (thread) {
		kthread_stop(thread);
		put_task_struct(thread);
	}
}
EXPORT_SYMBOL(fki_thread_stop);

int fki_thread_should_stop(void)
{
	return kthread_should_stop();
}
EXPORT_SYMBOL(fki_thread_should_stop);

void fki_thread_wait(const volatile unsigned long *flag)
{
	for (;;) {
		set_current_state(TASK_INTERRUPTIBLE);
		if (READ_ONCE(*flag) || kthread_should_stop())
			break;
		schedule();
	}
	__set_current_state(TASK_RUNNING);
}
EXPORT_SYMBOL(fki_thread_wait);

void fki_thread_wake(void *thread)
{
	if (thread)
		wake_up_process(thread);
}
EXPORT_SYMBOL(fki_thread_wake);

void fki_msleep(unsigned int ms)
{
	msleep(ms);
}
EXPORT_SYMBOL(fki_msleep);

/*
 * Foreign kernel faults. arch/arm64/mm/fault.c calls fki_kernel_fault() first thing in __do_kernel_fault(addr, esr,
 * regs), where Linux's abort path goes for a kernel address it has no mapping for. When the handler resolves the
 * fault, __do_kernel_fault returns at once, and the exception returns to retry the access (or to wherever the handler
 * pointed regs->pc). Same contract as upstream's kprobe on __do_kernel_fault, without the probe.
 */
static unsigned long fki_fault_lo, fki_fault_hi;
static int (*fki_fault_handler)(unsigned long far, unsigned long esr, void *regs);

bool fki_kernel_fault(unsigned long far, unsigned int esr, struct pt_regs *regs)
{
	int (*h)(unsigned long, unsigned long, void *) = READ_ONCE(fki_fault_handler);

	if (!h || user_mode(regs))
		return false;
	if ((far < fki_fault_lo || far >= fki_fault_hi) &&
	    (instruction_pointer(regs) < fki_fault_lo || instruction_pointer(regs) >= fki_fault_hi))
		return false;
	return h(far, esr, regs) == 0;
}

/*
 * Other kernel-mode exceptions the foreign kernel takes (an FPAC authentication failure, an undefined instruction, a
 * BTI fault) end in die(str, regs, err): arch/arm64/kernel/traps.c offers them to the same handler (far 0, the ESR in
 * err) before Linux oopses.
 */
bool fki_kernel_die(struct pt_regs *regs, int err)
{
	int (*h)(unsigned long, unsigned long, void *) = READ_ONCE(fki_fault_handler);

	if (!h || !regs || user_mode(regs))
		return false;
	if (instruction_pointer(regs) < fki_fault_lo || instruction_pointer(regs) >= fki_fault_hi)
		return false;
	return h(0, (unsigned int)err, regs) == 0;
}

unsigned long fki_regs_pc(void *regs) { return instruction_pointer((struct pt_regs *)regs); }
EXPORT_SYMBOL(fki_regs_pc);
unsigned long fki_regs_lr(void *regs) { return ((struct pt_regs *)regs)->regs[30]; }
EXPORT_SYMBOL(fki_regs_lr);
unsigned long fki_regs_pstate(void *regs) { return ((struct pt_regs *)regs)->pstate; }
EXPORT_SYMBOL(fki_regs_pstate);
void fki_regs_set_pc(void *regs, unsigned long pc) { instruction_pointer_set((struct pt_regs *)regs, pc); }
EXPORT_SYMBOL(fki_regs_set_pc);
void fki_regs_set_reg(void *regs, unsigned int n, unsigned long v) { if (n < 31) ((struct pt_regs *)regs)->regs[n] = v; }
EXPORT_SYMBOL(fki_regs_set_reg);
unsigned long fki_regs_reg(void *regs, unsigned int n) { return n < 31 ? ((struct pt_regs *)regs)->regs[n] : 0; }
EXPORT_SYMBOL(fki_regs_reg);

int fki_fault_register(unsigned long lo, unsigned long hi, int (*handler)(unsigned long far, unsigned long esr, void *regs))
{
	if (READ_ONCE(fki_fault_handler))
		return -EBUSY;
	fki_fault_lo = lo;
	fki_fault_hi = hi;
	smp_wmb();	/* the range before the handler that makes it live */
	WRITE_ONCE(fki_fault_handler, handler);
	return 0;
}
EXPORT_SYMBOL(fki_fault_register);

void fki_fault_unregister(void)
{
	WRITE_ONCE(fki_fault_handler, NULL);
	synchronize_rcu();	/* a fault or die() hook still running the old handler has returned */
}
EXPORT_SYMBOL(fki_fault_unregister);

fki_u64 fki_phys_peek(fki_u64 pa)
{
	if (!pfn_valid(PHYS_PFN(pa)))
		return ~0ULL;
	return READ_ONCE(*(u64 *)phys_to_virt(pa & ~7ULL));
}
EXPORT_SYMBOL(fki_phys_peek);

/* ---- contiguous memory and the top foreign window ---- */

/*
 * The foreign kernel's DRAM, one physically contiguous block of GBs, from the first that works of:
 *  - carve_base/carve_mb: RAM the host kernel does not manage at all (its command line limits it with mem=, the rest is
 *    left for us), mapped here with memremap. Nothing of Linux's ever lands in it: the block is always there.
 *  - reserve_mb: taken from the CMA area when fki loads early in the host's boot. A single page pinned in the area
 *    (a file system's buffer-head page of the block device, allocated movable during the boot) can already be there
 *    and split the area, so this is best effort.
 *  - a CMA or alloc_contig_pages allocation at the time of the call.
 */
static unsigned long carve_base, carve_mb, reserve_mb;
module_param(carve_base, ulong, 0444);
module_param(carve_mb, ulong, 0444);
module_param(reserve_mb, ulong, 0444);
static struct page *resv_pg;
static unsigned long resv_cnt;
static bool resv_used, carve_used;

/*
 * An optional carve-out inside the firmware's RAM map. Keep it mapped so
 * Linux builds struct pages, and reserve it before the buddy allocator or CMA
 * can allocate from it. A request must survive the memory cap and fit wholly
 * in one mapped RAM region, with no prior firmware or kernel reservation.
 */
static phys_addr_t mapped_carve_base __ro_after_init;
static unsigned long mapped_carve_size __ro_after_init;
module_param(mapped_carve_size, ulong, 0444);
static phys_addr_t requested_carve_base __initdata;
static phys_addr_t requested_carve_size __initdata;

static int __init fki_parse_mapped_carve(char *value)
{
	char *end;
	u64 size, base;

	if (!value)
		return -EINVAL;
	size = memparse(value, &end);
	if (end == value || *end != '@')
		return -EINVAL;
	value = end + 1;
	base = memparse(value, &end);
	if (end == value || *end || !size || !IS_ALIGNED(base | size, SZ_2M) ||
	    size > PHYS_ADDR_MAX - base)
		return -EINVAL;

	requested_carve_base = base;
	requested_carve_size = size;
	return 0;
}
early_param("fki_mapped_carve", fki_parse_mapped_carve);

void __init fki_reserve_mapped_carve(void)
{
	phys_addr_t base = requested_carve_base, size = requested_carve_size;

	if (!size)
		return;
	if (!memblock_is_region_memory(base, size) ||
	    !memblock_is_map_memory(base) ||
	    memblock_is_region_reserved(base, size) ||
	    memblock_reserve(base, size)) {
		pr_err("fki: cannot reserve mapped carve at %pa size %pa\n", &base, &size);
		return;
	}
	mapped_carve_base = base;
	mapped_carve_size = size;
	pr_info("fki: reserved mapped carve at %pa size %pa\n", &base, &size);
}

static void fki_reserve(void)
{
	unsigned long cnt = ALIGN(reserve_mb << 20, SZ_2M) >> PAGE_SHIFT;

	if (carve_mb)
		pr_info("fki: %lu MiB at %#lx for the foreign kernel's DRAM (%s)\n",
			carve_mb, carve_base, mapped_carve_size ? "reserved mapped RAM" : "outside the host's memory");
	if (!reserve_mb || fki_resolve() || !p_cma_area || !*p_cma_area || !p_cma_alloc)
		return;
	resv_pg = p_cma_alloc(*p_cma_area, cnt, get_order(SZ_2M), GFP_KERNEL | __GFP_NOWARN);
	if (resv_pg)
		resv_cnt = cnt;
	pr_info("fki: %lu MiB for the foreign kernel's DRAM %s\n", reserve_mb, resv_pg ? "reserved" : "NOT reserved (CMA)");
}

static int fki_carve_check(unsigned long base, unsigned long len)
{
	unsigned long end = base + len;

	if (end < base) {
		pr_err("fki: carve-out [%#lx, %#lx) overflows physical address space\n", base, end);
		return -EINVAL;
	}
	/* RAM in the firmware's map, every 2 MiB of it: a carve-out past the end of the VM's memory (carve_base from a
	 * bigger VM) would map addresses with nothing behind them */
	if (p_efi_mem_type && p_efi_mem_type(base) >= 0) {	/* < 0: no EFI memory map (not an EFI boot) */
		unsigned long a;

		for (a = base; a < end; a += SZ_2M) {
			int t = p_efi_mem_type(a);

			/* free RAM once Linux runs: loader and boot-services code and data, conventional memory */
			if (t != EFI_LOADER_CODE && t != EFI_LOADER_DATA && t != EFI_BOOT_SERVICES_CODE &&
			    t != EFI_BOOT_SERVICES_DATA && t != EFI_CONVENTIONAL_MEMORY) {
				pr_err("fki: carve-out [%#lx, %#lx) is not all RAM (EFI type %d at %#lx); refusing to map (check carve_base, carve_mb and the VM's memory size)\n",
				       base, end, t, a);
				return -EINVAL;
			}
		}
	}
	if (p_stext && p_end && p_kimage_voffset) {
		unsigned long k_start = p_stext - *p_kimage_voffset;
		unsigned long k_end = p_end - *p_kimage_voffset;

		if (base < k_end && k_start < end) {
			pr_err("fki: carve-out [%#lx, %#lx) overlaps Linux kernel image [%#lx, %#lx); refusing to map (boot with nokaslr or adjust carve_base)\n",
			       base, end, k_start, k_end);
			return -EBUSY;
		}
	}
	if (mapped_carve_size && mapped_carve_base == carve_base &&
	    (mapped_carve_size >> 20) == carve_mb && len && base >= mapped_carve_base &&
	    base - mapped_carve_base < mapped_carve_size &&
	    len <= mapped_carve_size - (base - mapped_carve_base))
		return 0;

	if (region_intersects(base, len, IORESOURCE_SYSTEM_RAM, IORES_DESC_NONE) != REGION_DISJOINT) {
		pr_err("fki: carve-out [%#lx, %#lx) overlaps IORESOURCE_SYSTEM_RAM; refusing to map (check mem= and carve_base)\n",
		       base, end);
		return -EBUSY;
	}
	if (region_intersects(base, len, IORESOURCE_MEM, IORES_DESC_NONE) != REGION_DISJOINT) {
		pr_err("fki: carve-out [%#lx, %#lx) overlaps busy/reserved IORESOURCE_MEM; refusing to map (check /proc/iomem and carve_base)\n",
		       base, end);
		return -EBUSY;
	}
	return 0;
}

int fki_carve_params(unsigned long *base, unsigned long *mb)
{
	if (!carve_mb)
		return 0;
	*base = carve_base;
	*mb = carve_mb;
	return 1;
}

int fki_carve_validate(unsigned long base, unsigned long len)
{
	return fki_carve_check(base, len);
}

int fki_contig_alloc(unsigned long size, struct fki_region *r)
{
	unsigned long n = 1;
	unsigned long carve_avail = carve_mb > fki_carve_shm_mb() ?
				    (carve_mb - fki_carve_shm_mb()) << 20 : 0;
	struct page *pg;
	int err = fki_resolve();

	if (err)
		return err;
	if (carve_mb && !carve_used && ALIGN(size, SZ_2M) <= carve_avail && !(carve_base & (SZ_2M - 1))) {
		unsigned long clen = ALIGN(size, SZ_2M);
		void *va;

		err = fki_carve_check(carve_base, clen);
		if (err)
			return err;
		va = memremap(carve_base, clen, MEMREMAP_WB);
		if (va) {
			carve_used = true;
			r->va = va;
			r->size = clen;
			memset(r->va, 0, r->size);
			r->pa = carve_base;
			r->handle = (void *)4UL;	/* bit 2: the carve-out */
			return 0;
		}
		pr_warn("fki: carve-out at %#lx not mappable\n", carve_base);
	}
	if (resv_pg && !resv_used && ALIGN(size, SZ_2M) >> PAGE_SHIFT <= resv_cnt) {
		resv_used = true;
		r->va = page_address(resv_pg);
		r->size = ALIGN(size, SZ_2M);
		memset(r->va, 0, r->size);
		r->pa = page_to_phys(resv_pg);
		r->handle = (void *)((unsigned long)resv_pg | 2);	/* bit 1: the reservation, kept when freed */
		return 0;
	}
	/*
	 * Large blocks (a hosted kernel's DRAM, GBs) come from the CMA area when there is one: a long-running host
	 * fragments its memory with unmovable pages and alloc_contig_pages then fails. CMA blocks are 2 MiB aligned
	 * and sized to 2 MiB; a CMA block's handle has bit 0 set.
	 */
	if (size >= (64UL << 20) && p_cma_area && *p_cma_area && p_cma_alloc && p_cma_release) {
		unsigned long cnt = ALIGN(size, SZ_2M) >> PAGE_SHIFT;
		pg = p_cma_alloc(*p_cma_area, cnt, get_order(SZ_2M), GFP_KERNEL | __GFP_NOWARN);
		if (pg) {
			r->va = page_address(pg);
			memset(r->va, 0, cnt << PAGE_SHIFT);
			r->pa = page_to_phys(pg);
			r->size = cnt << PAGE_SHIFT;
			r->handle = (void *)((unsigned long)pg | 1);
			return 0;
		}
	}
	if (!p_alloc_contig)
		return -ENOENT;
	while ((n << PAGE_SHIFT) < size)
		n <<= 1;
	pg = p_alloc_contig(n, GFP_KERNEL | __GFP_NOWARN, numa_node_id(), NULL);
	if (!pg)
		return -ENOMEM;
	r->va = page_address(pg);
	memset(r->va, 0, n << PAGE_SHIFT);
	r->pa = page_to_phys(pg);
	r->size = n << PAGE_SHIFT;
	r->handle = pg;
	return 0;
}
EXPORT_SYMBOL(fki_contig_alloc);

void fki_contig_free(struct fki_region *r)
{
	if ((unsigned long)r->handle == 4) {
		memunmap(r->va);
		carve_used = false;
		return;
	}
	if ((unsigned long)r->handle & 2) {
		resv_used = false;	/* back to the reservation, for the next run */
		return;
	}
	if ((unsigned long)r->handle & 1) {
		p_cma_release(*p_cma_area, (struct page *)((unsigned long)r->handle & ~1UL), r->size >> PAGE_SHIFT);
		return;
	}
	if (p_free_contig)
		p_free_contig(page_to_pfn((struct page *)r->handle), r->size >> PAGE_SHIFT);
}
EXPORT_SYMBOL(fki_contig_free);

#include "fki_fill.h"

#if CONFIG_PGTABLE_LEVELS == 3
/*
 * With 39-bit kernel VAs the foreign window [FKI_WINDOW_LO, FKI_WINDOW_HI) (L1 entries 384-495, XNU's
 * VM_MIN/MAX_KERNEL_ADDRESS) lies inside Linux's vmalloc range. Reserve it while the range is still empty, so no vmalloc,
 * vmap or ioremap ever installs an L1 entry there that the foreign kernel would overwrite.
 */
static struct vm_struct *fki_window_area;
static bool fki_window_reserved;
static bool fki_window_early_reserved;

/*
 * This must outlive init memory: vmap_init_free_space() keeps va->vm pointing
 * at it for the lifetime of the kernel. Do not mark it __initdata.
 */
static struct vm_struct fki_window_vm;

/*
 * Called from setup_arch(), before vmalloc_init(). Registering the window in
 * vmlist here keeps vmap_init_free_space() from ever putting a free vmap area
 * inside it; otherwise an early vmap allocation can fragment the 112 GiB range
 * and fki_window_reserve() fails at core_initcall.
 */
void __init fki_window_reserve_early(void)
{
	if (fki_window_early_reserved)
		return;
	fki_window_vm.addr = (void *)FKI_WINDOW_LO;
	fki_window_vm.size = FKI_WINDOW_HI - FKI_WINDOW_LO;
	fki_window_vm.flags = VM_NO_GUARD;
	vm_area_add_early(&fki_window_vm);
	fki_window_early_reserved = true;
}

static int __init fki_window_reserve(void)
{
	u64 *l1 = (u64 *)phys_to_virt(read_sysreg(ttbr1_el1) & GENMASK_ULL(47, 12));
	unsigned long i;

	if (arm64_kernel_unmapped_at_el0()) {
		pr_err("fki: kernel page table isolation is on; the foreign window is not supported\n");
		return 0;
	}
	if (fki_window_early_reserved) {
		fki_window_area = &fki_window_vm;
	} else {
		fki_window_area = __get_vm_area_caller(FKI_WINDOW_HI - FKI_WINDOW_LO, VM_NO_GUARD, FKI_WINDOW_LO, FKI_WINDOW_HI,
						       __builtin_return_address(0));
		if (!fki_window_area || (unsigned long)fki_window_area->addr != FKI_WINDOW_LO) {
			pr_err("fki: could not reserve the foreign window [%#lx, %#lx)\n", FKI_WINDOW_LO, FKI_WINDOW_HI);
			return 0;
		}
	}
	for (i = (FKI_WINDOW_LO >> 30) & 511; i <= (((FKI_WINDOW_HI - 1) >> 30) & 511); i++) {
		if (READ_ONCE(l1[i])) {
			pr_err("fki: L1 entry %lu of the foreign window is already in use\n", i);
			return 0;
		}
	}
	fki_window_reserved = true;
	pr_info("fki: foreign window [%#lx, %#lx) reserved (39-bit VA, %s)\n", FKI_WINDOW_LO, FKI_WINDOW_HI,
		fki_window_early_reserved ? "early" : "vmalloc");
	return 0;
}
core_initcall(fki_window_reserve);
#else
void __init fki_window_reserve_early(void)
{
}
#endif

int fki_window_l1(unsigned long va, unsigned long long **l1_va, fki_u64 *l1_pa)
{
	u64 ttbr1 = read_sysreg(ttbr1_el1) & GENMASK_ULL(47, 1);
#if CONFIG_PGTABLE_LEVELS == 3
	/*
	 * 39-bit VA, 4 KiB pages: TTBR1 walks start at level 1, so its root table is the L1 table of the top 512 GiB,
	 * the same table L0[511] points at in a 48-bit layout (the window's entries keep their indices). The window must
	 * not be Linux's: fki_window_reserve() kept vmalloc out of it since boot.
	 */
	if (!fki_window_reserved || va < FKI_WINDOW_LO || va >= FKI_WINDOW_HI)
		return -ENOENT;
	*l1_pa = ttbr1 & ~0xfffULL;
	/*
	 * The active TTBR1 root is swapper_pg_dir. Its linear alias is
	 * read-only, and so is its image mapping: mark_rodata_ro() covers
	 * everything from __start_rodata up to __init_begin, which includes
	 * swapper_pg_dir. The kernel edits its own page tables through a
	 * fixmap; use FKI's own slot so the pointer returned to
	 * fki_window_set() stays writable.
	 */
	*l1_va = (unsigned long long *)set_fixmap_offset(FIX_FKI_L1, *l1_pa);
	return 0;
#else
	u64 *l0 = phys_to_virt(ttbr1 & ~0xfffULL);
	u64 e = READ_ONCE(l0[(va >> 39) & 511]);

	if ((e & 3) != 3)
		return -ENOENT;
	*l1_pa = e & GENMASK_ULL(47, 12);
	*l1_va = (unsigned long long *)set_fixmap_offset(FIX_FKI_L1, *l1_pa);
	return 0;
#endif
}
EXPORT_SYMBOL(fki_window_l1);

void fki_window_set(unsigned long long *slot, fki_u64 desc)
{
	WRITE_ONCE(*slot, desc);
	dsb(ishst);
	__tlbi(vmalle1is);
	dsb(ish);
	isb();
}
EXPORT_SYMBOL(fki_window_set);

/*
 * Letting Linux run (IRQs on, maybe a reschedule) from inside fki_enter() happens on whatever stack the foreign kernel
 * is on. Linux's exception entry takes a stack whose bit THREAD_SHIFT is set at sp for an overflow and panics, so
 * from a stack that is not this task's, the work runs on a stack of our own laid out like Linux's (the lower half of a
 * 2 * THREAD_SIZE aligned block, which the linear map gives an order-aligned page block).
 */
static void *fki_alt_stack[NR_CPUS];	/* allocated at load: an order-3 atomic allocation can fail once memory is fragmented */
#define FKI_ALT_STACK_ORDER get_order(2 * THREAD_SIZE)

asm(
"	.pushsection .text\n"
"	.type	fki_run_on_stack, %function\n"
"fki_run_on_stack:\n"
"	hint	#34\n"
"	stp	x29, x30, [sp, #-16]!\n"
"	mov	x29, sp\n"
"	mov	x9, sp\n"
"	mov	sp, x2\n"
"	stp	x9, xzr, [sp, #-16]!\n"
"	mov	x9, x0\n"
"	mov	x0, x1\n"
"	blr	x9\n"
"	ldp	x9, xzr, [sp], #16\n"
"	mov	sp, x9\n"
"	ldp	x29, x30, [sp], #16\n"
"	ret\n"
"	.size	fki_run_on_stack, . - fki_run_on_stack\n"
"	.popsection\n");
void fki_run_on_stack(void (*fn)(void *), void *arg, void *top);	/* x0 = fn, x1 = arg, x2 = stack top */

static void fki_linux_runs_body(void (*fn)(void *), void *arg);

/*
 * Linux runs with SError (PSTATE.A) unmasked; the foreign kernel keeps D, A, I and F masked and asserts so in its
 * idle loop. Give it back exactly the exception mask it called with.
 */
struct fki_runs {
	void (*fn)(void *);
	void *arg;
};

/* fn runs with interrupts on and turns them off again; then, before the foreign kernel resumes, fki_fpsimd_forget */
static void fki_runs_then_forget(void *p)
{
	struct fki_runs *r = p;

	r->fn(r->arg);
	local_irq_enable();
	fki_fpsimd_forget();
	local_irq_disable();
}

static void fki_linux_runs(void (*fn)(void *), void *arg)
{
	unsigned long daif = read_sysreg(daif);
	struct fki_runs r = { fn, arg };

	fki_linux_runs_body(fki_runs_then_forget, &r);
	write_sysreg(daif, daif);
}

void fki_linux_runs_ext(void (*fn)(void *), void *arg)
{
	fki_linux_runs(fn, arg);
}

static void fki_linux_runs_body(void (*fn)(void *), void *arg)
{
	unsigned long sp = current_stack_pointer;
	int cpu = smp_processor_id();

	if (on_task_stack(current, sp, NULL)) {	/* 5.10: (tsk, sp, info), not (tsk, sp, size) */
		fn(arg);
		return;
	}
	fki_run_on_stack(fn, arg, (char *)fki_alt_stack[cpu] + THREAD_SIZE);
}

struct fki_idle_args { fki_u64 ns; const volatile unsigned int *wake; };

static struct task_struct *fki_idle_task[NR_CPUS];	/* the task sleeping in fki_idle_until on each CPU, for wakeups */

static void fki_idle_body(void *p)
{
	struct fki_idle_args *a = p;
	ktime_t t = ns_to_ktime(a->ns);

	local_irq_enable();
	preempt_enable();
	set_current_state(TASK_UNINTERRUPTIBLE);
	WRITE_ONCE(fki_idle_task[smp_processor_id()], current);
	smp_mb();	/* pairs with fki_kick_cpu: it sees this task, or this sees the word it set first */
	if (!a->wake || !READ_ONCE(*a->wake))
		schedule_hrtimeout_range(&t, 50000, HRTIMER_MODE_REL);
	__set_current_state(TASK_RUNNING);
	WRITE_ONCE(fki_idle_task[smp_processor_id()], NULL);
	preempt_disable();
	local_irq_disable();
}

static void fki_yield_body(void *p)
{
	local_irq_enable();
	preempt_enable();
	cond_resched();
	preempt_disable();
	local_irq_disable();
}

void fki_idle_until(fki_u64 counter_deadline, fki_u64 max_ns, const volatile unsigned int *wake)
{
	u64 now = __arch_counter_get_cntvct(), freq = arch_timer_get_cntfrq(), ns;
	struct fki_idle_args a;

	if (counter_deadline <= now) {
		/* already due: still let Linux take its interrupts and reschedule (an idle loop that never sleeps starves it) */
		fki_linux_runs(fki_yield_body, NULL);
		return;
	}
	ns = div64_u64((counter_deadline - now) * 1000000ULL, freq) * 1000ULL;
	if (ns > max_ns)
		ns = max_ns;
	a.ns = ns;
	a.wake = wake;
	fki_linux_runs(fki_idle_body, &a);
}
EXPORT_SYMBOL(fki_idle_until);

void fki_yield(void)
{
	fki_linux_runs(fki_yield_body, NULL);
}
EXPORT_SYMBOL(fki_yield);

/*
 * Make the foreign kernel on a CPU look at what another CPU left for it: wake it if it sleeps in fki_idle_until,
 * otherwise interrupt that CPU (its user code runs with interrupts on; its kernel looks where it enables its own).
 * Callable with interrupts off.
 */
/*
 * One csd per target CPU, shared by every sender: smp_call_function_single_async's -EBUSY check is not atomic, so two
 * CPUs kicking the same one at once would both queue the same csd, and the doubly linked llist entry loops the target
 * forever in its IPI handler with interrupts off (three or more hosted CPUs: two can kick a third). A sender claims the
 * target's csd first; the target's handler releases it (an async csd is unlocked before its function runs).
 */
static atomic_t fki_kick_claimed[NR_CPUS];
static void fki_kick_fn(void *unused) { atomic_set_release(&fki_kick_claimed[smp_processor_id()], 0); }
static DEFINE_PER_CPU(call_single_data_t, fki_kick_csd);

void fki_kick_cpu(int cpu)
{
	struct task_struct *t;

	if (cpu < 0 || cpu >= nr_cpu_ids)
		return;
	smp_mb();	/* the caller's pending word before the idle task: pairs with fki_idle_body */
	t = READ_ONCE(fki_idle_task[cpu]);
	if (t)
		wake_up_process(t);
	else if (cpu != smp_processor_id() && atomic_cmpxchg_acquire(&fki_kick_claimed[cpu], 0, 1) == 0) {
		/* irq_work_queue_on is not exported; an IPI already on its way (claimed) is just as good */
		if (smp_call_function_single_async(cpu, per_cpu_ptr(&fki_kick_csd, cpu)))
			atomic_set_release(&fki_kick_claimed[cpu], 0);
	}
}
EXPORT_SYMBOL(fki_kick_cpu);

static void fki_read_mpidr(void *p) { *(u64 *)p = read_cpuid_mpidr(); }

int fki_cpu_mpidr(int cpu, fki_u64 *mpidr)
{
	u64 v = 0;
	int err;

	if (cpu < 0 || cpu >= nr_cpu_ids || !cpu_online(cpu))
		return -EINVAL;
	err = smp_call_function_single(cpu, fki_read_mpidr, &v, 1);
	*mpidr = v;
	return err;
}
EXPORT_SYMBOL(fki_cpu_mpidr);

int fki_num_cpus(void)
{
	return num_online_cpus();
}
EXPORT_SYMBOL(fki_num_cpus);

void fki_realtime(fki_u64 *sec, fki_u64 *nsec)
{
	struct timespec64 ts;

	ktime_get_real_ts64(&ts);
	*sec = ts.tv_sec;
	*nsec = ts.tv_nsec;
}
EXPORT_SYMBOL(fki_realtime);

/*
 * A virtual Ethernet link to the foreign kernel: the Linux netdev "xnu0". What Linux transmits on xnu0 is queued for
 * the foreign kernel (fki_net_recv); what the foreign kernel sends (fki_net_send) arrives on xnu0 as received frames.
 */
#define FKI_NET_QLEN 1024
static struct net_device *fki_netdev;
static struct sk_buff_head fki_net_rxq;	/* Linux -> foreign */

static netdev_tx_t fki_net_xmit(struct sk_buff *skb, struct net_device *dev)
{
	struct task_struct *t;

	if (skb_queue_len(&fki_net_rxq) >= FKI_NET_QLEN) {
		dev->stats.tx_dropped++;
		dev_kfree_skb_any(skb);
		return NETDEV_TX_OK;
	}
	dev->stats.tx_packets++;
	dev->stats.tx_bytes += skb->len;
	skb_queue_tail(&fki_net_rxq, skb);
	t = READ_ONCE(fki_idle_task[0]);
	if (t)
		wake_up_process(t);	/* the foreign kernel's first CPU is idle: let it see the frame now */
	return NETDEV_TX_OK;
}

static int fki_net_up(struct net_device *dev) { netif_start_queue(dev); return 0; }
static int fki_net_down(struct net_device *dev) { netif_stop_queue(dev); return 0; }

static const struct net_device_ops fki_net_ops = {
	.ndo_open = fki_net_up,
	.ndo_stop = fki_net_down,
	.ndo_start_xmit = fki_net_xmit,
	.ndo_set_mac_address = eth_mac_addr,
	.ndo_validate_addr = eth_validate_addr,
};

struct fki_net_io { const void *in; void *out; unsigned long len; long result; };

static void fki_net_send_body(void *p)
{
	struct fki_net_io *io = p;
	struct sk_buff *skb;

	io->result = -ENODEV;
	if (!fki_netdev || io->len < ETH_HLEN || io->len > ETH_FRAME_LEN + 4)
		return;
	skb = netdev_alloc_skb(fki_netdev, io->len + NET_IP_ALIGN);
	if (!skb) {
		fki_netdev->stats.rx_dropped++;
		io->result = -ENOMEM;
		return;
	}
	skb_reserve(skb, NET_IP_ALIGN);
	skb_put_data(skb, io->in, io->len);
	skb->protocol = eth_type_trans(skb, fki_netdev);
	fki_netdev->stats.rx_packets++;
	fki_netdev->stats.rx_bytes += io->len;
	local_irq_enable();	/* netif_rx re-enables bottom halves, which must not happen with interrupts off */
	netif_rx(skb);
	local_irq_disable();
	io->result = io->len;
}

/* The foreign kernel sends one Ethernet frame (header included, no FCS) out of its link: it arrives on xnu0. */
long fki_net_send(const void *frame, unsigned long len)
{
	struct fki_net_io io = { .in = frame, .len = len };

	fki_linux_runs(fki_net_send_body, &io);
	return io.result;
}
EXPORT_SYMBOL(fki_net_send);

static void fki_net_recv_body(void *p)
{
	struct fki_net_io *io = p;
	struct sk_buff *skb = skb_dequeue(&fki_net_rxq);

	io->result = 0;
	if (!skb)
		return;
	if (skb->len > io->len) {
		io->result = -EMSGSIZE;
	} else if (skb_copy_bits(skb, 0, io->out, skb->len) == 0) {
		io->result = skb->len;
	} else {
		io->result = -EIO;
	}
	dev_consume_skb_any(skb);
}

/* The next frame Linux sent on xnu0 into buf (at most len bytes): its length, 0 when none is waiting. */
long fki_net_recv(void *buf, unsigned long len)
{
	struct fki_net_io io = { .out = buf, .len = len };

	fki_linux_runs(fki_net_recv_body, &io);
	return io.result;
}
EXPORT_SYMBOL(fki_net_recv);

/* Frames waiting for the foreign kernel. */
long fki_net_pending(void)
{
	return skb_queue_len(&fki_net_rxq);
}
EXPORT_SYMBOL(fki_net_pending);

static void fki_free_alt_stacks(void)
{
	int cpu;

	for_each_possible_cpu(cpu) {
		if (fki_alt_stack[cpu])
			free_pages((unsigned long)fki_alt_stack[cpu], FKI_ALT_STACK_ORDER);
		fki_alt_stack[cpu] = NULL;
	}
}

static int __init fki_init(void)
{
	struct net_device *dev;
	int err, cpu;

	for_each_possible_cpu(cpu) {
		struct page *pg = alloc_pages(GFP_KERNEL, FKI_ALT_STACK_ORDER);

		if (!pg) {
			fki_free_alt_stacks();
			return -ENOMEM;
		}
		fki_alt_stack[cpu] = page_address(pg);
		per_cpu_ptr(&fki_kick_csd, cpu)->func = fki_kick_fn;	/* 5.10: no INIT_CSD */
		per_cpu_ptr(&fki_kick_csd, cpu)->info = NULL;
	}
	skb_queue_head_init(&fki_net_rxq);
	fki_reserve();
	err = fki_carve_shm_init();
	if (err)
		pr_warn("fki: carve shm init failed (%d)\n", err);
	err = fki_hostcall_init();
	if (err)
		pr_warn("fki: no /dev/xnu-hostcall (%d)\n", err);
	dev = alloc_etherdev(0);
	if (!dev)
		return 0;	/* no link; the rest of fki still works */
	strscpy(dev->name, "xnu0", IFNAMSIZ);
	dev->netdev_ops = &fki_net_ops;
	eth_hw_addr_random(dev);
	dev->min_mtu = 68;
	dev->max_mtu = ETH_DATA_LEN;
	err = register_netdev(dev);
	if (err) {
		free_netdev(dev);
		pr_warn("fki: no xnu0 link (%d)\n", err);
		return 0;
	}
	fki_netdev = dev;
	return 0;
}

static void __exit fki_exit(void)
{
	fki_hostcall_exit();
	if (resv_pg && !resv_used)
		p_cma_release(*p_cma_area, resv_pg, resv_cnt);
	if (fki_netdev) {
		unregister_netdev(fki_netdev);
		free_netdev(fki_netdev);
		fki_netdev = NULL;
	}
	skb_queue_purge(&fki_net_rxq);
	fki_free_alt_stacks();
}
module_init(fki_init);
module_exit(fki_exit);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Foreign kernel interface v0 (in-tree form, android12-5.10)");

void *fki_file_open(const char *path, int writable, fki_u64 *size)
{
	struct file *f = filp_open(path, (writable ? O_RDWR : O_RDONLY) | O_LARGEFILE, 0);

	if (IS_ERR(f))
		return NULL;
	if (size)	/* the mapping's host: a block device's own size (a device node's inode says 0) */
		*size = i_size_read(f->f_mapping->host);
	return f;
}
EXPORT_SYMBOL(fki_file_open);

#define FKI_FILE_CHUNK (256UL << 10)

static long fki_file_rw_body(void *file, int write, void *buf, unsigned long len, fki_u64 off);
struct fki_file_args { void *file; int write; void *buf; unsigned long len; fki_u64 off; long ret; };
static void fki_file_rw_thunk(void *p)
{
	struct fki_file_args *a = p;
	a->ret = fki_file_rw_body(a->file, a->write, a->buf, a->len, a->off);
}

long fki_file_rw(void *file, int write, void *buf, unsigned long len, fki_u64 off)
{
	struct fki_file_args a = { file, write, buf, len, off, -EIO };

	if (!file)
		return -EBADF;
	fki_linux_runs(fki_file_rw_thunk, &a);
	return a.ret;
}
EXPORT_SYMBOL(fki_file_rw);

static long fki_file_rw_body(void *file, int write, void *buf, unsigned long len, fki_u64 off)
{
	struct file *f = file;
	unsigned long done = 0;
	long ret = 0;
	void *bounce;

	local_irq_enable();
	preempt_enable();
	bounce = kvmalloc(min(len, FKI_FILE_CHUNK), GFP_KERNEL);
	if (!bounce)
		ret = -ENOMEM;
	while (bounce && done < len) {
		unsigned long n = min(len - done, FKI_FILE_CHUNK);
		loff_t pos = off + done;
		ssize_t r;

		if (write) {
			preempt_disable(); local_irq_disable();
			memcpy(bounce, (char *)buf + done, n);
			local_irq_enable(); preempt_enable();
			r = kernel_write(f, bounce, n, &pos);
		} else {
			r = kernel_read(f, bounce, n, &pos);
			if (r > 0) {
				preempt_disable(); local_irq_disable();
				memcpy((char *)buf + done, bounce, r);
				local_irq_enable(); preempt_enable();
			}
		}
		if (r < 0) {
			ret = r;
			break;
		}
		done += r;
		if ((unsigned long)r < n)
			break;
	}
	kvfree(bounce);
	preempt_disable();
	local_irq_disable();
	return ret < 0 && !done ? ret : (long)done;
}



/* Copy arguments off the foreign stack before allowing Linux to schedule. */
static void fki_file_sync_thunk(void *p)
{
	struct fki_file_args *a = p;
	struct file *file = a->file;
	long result;

	local_irq_enable();
	preempt_enable();
	result = vfs_fsync(file, 0);
	preempt_disable();
	local_irq_disable();
	a->ret = result;
}

long fki_file_sync(void *file)
{
	struct fki_file_args args = { .file = file, .ret = -EIO };

	if (!file)
		return -EBADF;
	fki_linux_runs(fki_file_sync_thunk, &args);
	return args.ret;
}
EXPORT_SYMBOL(fki_file_sync);

long fki_file_pwrite(void *file, const void *buf, unsigned long len, fki_u64 off)
{
	loff_t pos = off;

	if (!file)
		return -EBADF;
	return kernel_write(file, buf, len, &pos);
}
EXPORT_SYMBOL(fki_file_pwrite);

void fki_file_close(void *file)
{
	if (file)
		filp_close(file, NULL);
}
EXPORT_SYMBOL(fki_file_close);
