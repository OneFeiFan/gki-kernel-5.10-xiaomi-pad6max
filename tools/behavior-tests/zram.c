/* Single-threaded, ordinary control-flow checks. No live block IO.
 * The mock checks page IDs, flags and accounting without page contents. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <stdint.h>
#include <sys/types.h>
typedef uint32_t u32;
typedef uint64_t u64;
static int locked, missing_vec, bios;
#define min(a,b) ((a)<(b)?(a):(b))
#define mutex_lock_interruptible(m) (assert(!locked),locked=1,0)
#define mutex_unlock(m) do { assert(locked); locked=0; } while (0)
#define bio_uninit(b) (--bios)
typedef long long ktime_t;
#define BIT(i) (1UL<<(i))
#define PAGE_SHIFT 12
#define PAGE_SIZE (1UL<<PAGE_SHIFT)
struct page {int id;};
/* HEADER */
struct zram {
    ktime_t first_time, last_time;
    u64 avg_size;
    unsigned long disksize, nr_pages, bd_wb_limit, mfz_disk_quota;
    int wb_limit_enable,mfz_enable,backing_dev;
    struct page *writeback_pages;
    unsigned char bitmap[256];
    struct zram_wb_read *wb_reads[64];
    struct zram_table_entry table[96];
    struct {long bd_count, mf_bd_count,bd_writes,mf_bd_writes, pages_stored,
        lowratio_pages, huge_pages, mfz_compr_data_size, same_pages, compr_data_size;} stats;
};
struct device {struct zram *z;};
struct device_attribute {int dummy;};
#define dev_to_zram(d) ((d)->z)
#define atomic64_read(p) (*(p))
#define atomic64_inc(p) (++*(p))
#define atomic64_dec(p) (--*(p))
#define atomic64_sub(v,p) (*(p)-=(v))
static int unexpected(int cond) { assert(!cond); return cond; }
#define WARN_ON_ONCE(e) unexpected(!!(e))
#define update_wb_pages_max(z,m)
static ktime_t now_ns = 1;
#define ktime_get_boottime() now_ns
#define ktime_to_ms(t) ((t)/1000000)
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x,v) ((x)=(v))
#define atomic64_set(p,v) (*(p)=(v))
#define mul_u64_u64_div_u64(a,b,c) ((u64)((__uint128_t)(a)*(b)/(c)))
#define zs_free(p,h)
#define up_read(p)
#define down_read(p)
static int pins_locked;
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
#define spin_lock_irqsave(p,f) do { assert(!pins_locked); pins_locked=1; } while (0)
#define spin_unlock_irqrestore(p,f) do { assert(pins_locked); pins_locked=0; } while (0)
#define spin_lock(p)
#define spin_unlock(p)
#define signal_pending(p) 0
#define sigismember(p,s) 0
#define zram_slot_lock(z,i) assert((i)<96)
#define zram_slot_unlock(z,i)
/* Kernel sysfs_streq accepts an optional final newline on input. */
static bool sysfs_streq(const char *s, const char *literal)
{
    size_t n = strlen(literal);

    return !strncmp(s, literal, n) && (!s[n] || (s[n] == '\n' && !s[n + 1]));
}
#define kstrndup(s,n,f) strndup(s,n)
#define kfree free
#define kstrtoul(s,b,p) ((*(p)=strtoul(s,NULL,b)),0)
#define kstrtouint(s,b,p) kstrtoul(s,b,p)
#define kstrtol(s,b,p) kstrtoul(s,b,p)
#define pr_info(...)
static int test_and_set_bit(int i,unsigned char *p){int old=p[i];p[i]=1;return old;}
static int test_and_clear_bit(int i,unsigned char *p){int old=p[i];p[i]=0;return old;}
static int find_next_zero_bit(unsigned char *p,int n,int i){while(i<n&&p[i])i++;return i;}
struct bio_vec {struct page *bv_page;unsigned long bv_len,bv_offset;};
struct bio {struct {unsigned long bi_sector;} bi_iter; int bi_opf,n;};
#define REQ_OP_WRITE 1
#define REQ_SYNC 2
#define bio_init(b,v,nr) (bios++,(b)->n=0)
#define bio_set_dev(b,d)
#define bio_add_page(b,p,l,o) (missing_vec ? 0 : ((b)->n++, (l)))
static int write_err, read_err, discard, submitted, nsubmit;
static struct zram model;
static void zram_free_page(struct zram *,size_t);
static int submit_bio_wait(struct bio *bio){
    assert(locked);
    nsubmit++;submitted+=bio->n;
    if(discard)zram_free_page(&model,0); /* discarded after selection */
    return write_err;
}
static int zram_bvec_read(struct zram *z,struct bio_vec *v,int i,int off,struct bio *b){
    v->bv_page->id=i;return read_err;
}
/* FUNCTIONS */
static void run(const char *name,int count,const char *request,int budget,int bad_write,int bad_read,int mf,int drop,int protect,int issued,int expected){
    struct page pages[MAX_WRITEBACK_SIZE]={0};
    model=(struct zram){.backing_dev=1,.disksize=count*PAGE_SIZE,.nr_pages=256,
        .writeback_pages=pages,.mfz_enable=1,.mfz_disk_quota=8,
        .wb_limit_enable=budget>=0,.bd_wb_limit=budget<0?0:budget};
    struct device device={&model};
    write_err=bad_write;read_err=bad_read;discard=drop;submitted=nsubmit=0;
    for(int i=0;i<count;i++){
        zram_set_handle(&model,i,100+i);zram_set_obj_size(&model,i,2048);
        zram_set_flag(&model,i,ZRAM_COMPRESS_LOW);
        model.stats.lowratio_pages++;model.stats.pages_stored++;
        model.stats.compr_data_size+=2048;
        if(mf){zram_set_flag(&model,i,ZRAM_WRITEBACK_UNLIMITED);model.stats.mfz_compr_data_size+=2048;}
        if(protect)zram_set_flag(&model,i,ZRAM_WRITEBACK_PROTECTED);
    }
    assert(idle_store(&device,NULL,"all",3)==3);
    missing_vec = !strcmp(name,"short_bio");
    ssize_t rc=writeback_store(&device,NULL,request,strlen(request));
    assert(!locked && !bios && submitted==issued);
    assert(rc==(expected ? expected : (ssize_t)strlen(request)));
    if(budget>=0) assert(model.bd_wb_limit==budget-issued);
    long committed=(drop||bad_write)?0:issued;
    assert(model.stats.bd_count==committed && model.stats.mf_bd_count==(mf?committed:0));
    assert(model.stats.bd_writes==(bad_write?0:issued));
    assert(model.stats.pages_stored==count-drop);
    for(int i=0;i<count;i++) assert(!zram_test_flag(&model,i,ZRAM_UNDER_WB));
    printf("%s %d %d %d %ld %ld %ld %ld %zd/%zu\n",name,count,nsubmit,submitted,
        model.stats.bd_writes,model.stats.bd_count,model.stats.mf_bd_count,
        model.stats.pages_stored,rc,strlen(request));
    if(mf && committed){
        zram_free_page(&model,0);
        assert(!model.stats.bd_count && !model.stats.mf_bd_count);
    }
}
static void readers(void)
{
    /* Entries 1 and 65 share a bucket but never share ownership. */
    struct zram_wb_read first, second, other;
    model = (struct zram){.nr_pages=256};
    model.bitmap[1] = model.bitmap[65] = 1;
    model.stats.bd_count = 2;
    pin_wb_read(&model, &first, 1);
    pin_wb_read(&model, &second, 1);
    pin_wb_read(&model, &other, 65);
    put_wb_block(&model, 1, NULL);
    assert(model.bitmap[1] && model.stats.bd_count == 2);
    put_wb_block(&model, 1, &second);
    assert(model.bitmap[1] && model.stats.bd_count == 2);
    put_wb_block(&model, 1, &first);
    assert(!model.bitmap[1] && model.bitmap[65] && model.stats.bd_count == 1);
    put_wb_block(&model, 65, &other);
    assert(model.bitmap[65] && model.stats.bd_count == 1);
    put_wb_block(&model, 65, NULL);
    assert(!model.bitmap[65] && !model.stats.bd_count && !pins_locked);
    assert(!model.wb_reads[1]);
}

enum slot {
    IDLE_ONLY, HUGE_ONLY, PROTECTED, TOO_YOUNG, NOT_LOW,
    BOTH, FROZEN, EXTRA, SLOT_COUNT
};

static void select_slots(const char *request, int budget, bool backing,
                         unsigned long quota, int error, unsigned long expected)
{
    struct page pages[MAX_WRITEBACK_SIZE] = {0};
    struct device dev = {&model};
    int issued = 0;

    model = (struct zram){
        .backing_dev = backing, .disksize = SLOT_COUNT * PAGE_SIZE,
        .nr_pages = 256, .writeback_pages = pages, .wb_limit_enable = 1,
        .bd_wb_limit = budget, .mfz_enable = 1, .mfz_disk_quota = quota,
    };
    write_err = read_err = discard = missing_vec = submitted = nsubmit = 0;
    for (int i = 0; i < SLOT_COUNT; i++) {
        size_t size = i == IDLE_ONLY ? PAGE_SIZE / 2 : PAGE_SIZE;

        zram_set_handle(&model, i, 100 + i);
        zram_set_obj_size(&model, i, size);
        model.stats.pages_stored++;
        model.stats.compr_data_size += size;
        if (i != IDLE_ONLY) {
            zram_set_flag(&model, i, ZRAM_HUGE);
            model.stats.huge_pages++;
        }
        if (i != NOT_LOW) {
            zram_set_flag(&model, i, ZRAM_COMPRESS_LOW);
            model.stats.lowratio_pages++;
        }
        if (i != HUGE_ONLY) {
            zram_set_flag(&model, i, ZRAM_IDLE);
            zram_set_idle_count(&model, i, i == TOO_YOUNG ? 0 : 1);
        }
    }
    zram_set_flag(&model, PROTECTED, ZRAM_WRITEBACK_PROTECTED);
    model.table[FROZEN].ac_time = 77;
    zram_set_flag(&model, FROZEN, ZRAM_WRITEBACK_UNLIMITED);
    model.stats.mfz_compr_data_size = PAGE_SIZE;

    ssize_t rc = writeback_store(&dev, NULL, request, strlen(request));
    assert(rc == (error ? error : (ssize_t)strlen(request)));
    for (int i = 0; i < SLOT_COUNT; i++) {
        assert(!zram_test_flag(&model, i, ZRAM_UNDER_WB));
        assert(zram_test_flag(&model, i, ZRAM_WB) == !!(expected & BIT(i)));
        if (expected & BIT(i)) {
            assert(pages[issued].id == i);
            issued++;
        }
    }
    assert(!locked && !bios && !pins_locked);
    assert(submitted == issued && nsubmit == !!issued);
    assert(model.bd_wb_limit == (u64)(budget - issued));
    assert(model.stats.bd_count == issued && model.stats.bd_writes == issued);
    assert(model.stats.pages_stored == SLOT_COUNT);
    assert(model.stats.mf_bd_count == !!(expected & BIT(FROZEN)));
    if (expected & BIT(FROZEN)) {
        struct zram_wb_read rd;
        unsigned long entry = zram_get_element(&model, FROZEN);

        assert(zram_test_flag(&model, FROZEN, ZRAM_WRITEBACK_UNLIMITED));
        pin_wb_read(&model, &rd, entry);
        assert(model.table[FROZEN].ac_time == 77);
        model.table[FROZEN].ac_time = 123;
        zram_free_page(&model, FROZEN);
        assert(!model.table[FROZEN].ac_time);
        assert(!model.stats.mf_bd_count && model.bitmap[entry]);
        assert(model.stats.bd_count == issued);
        put_wb_block(&model, entry, &rd);
        assert(!model.bitmap[entry] && model.stats.bd_count == issued - 1);
        assert(!pins_locked);
    }
}

static void writeback_modes(void)
{
    unsigned long both = BIT(BOTH) | BIT(FROZEN) | BIT(EXTRA);

    select_slots("huge_idle", 8, true, 0, 0, both);
    select_slots("huge_idle\n", 2, true, 0, 0, BIT(BOTH) | BIT(FROZEN));
    select_slots("huge_idle", 8, true, 256, 0, BIT(FROZEN));
    select_slots("huge_idle", 0, true, 0, -EIO, 0);
    select_slots("huge_idle", 8, false, 0, -ENODEV, 0);
    select_slots("huge_idle 1", 8, true, 0, -EINVAL, 0);
    select_slots("incompressible", 8, true, 0, -EINVAL, 0);
    select_slots("idle", 8, true, 0, 0, both | BIT(IDLE_ONLY));
    select_slots("idle 1 1 1", 8, true, 0, 0, BIT(FROZEN));
    select_slots("huge", 8, true, 0, 0, both | BIT(HUGE_ONLY) | BIT(TOO_YOUNG));
    select_slots("page_index=1", 8, true, 0, 0, BIT(HUGE_ONLY));
}

int main(void){
    struct zram samples = {0};
    samples.stats.pages_stored = 1 << 20;
    average_size(&samples);
    now_ns += 10000000000000LL;
    average_size(&samples);
    assert((samples.avg_size >> ZRAM_AVG_SHIFT) == 1 << 20);
    samples.stats.pages_stored = 0;
    now_ns += 10000000000000LL;
    average_size(&samples);
    assert((samples.avg_size >> ZRAM_AVG_SHIFT) == 1 << 19);
    now_ns -= 1;
    average_size(&samples);
    assert(samples.last_time == now_ns + 1 && !pins_locked);
    writeback_modes();
    readers();
    printf("case eligible_input bios issued writes bd_count mf_bd_count stored ret/input_len\n");
    run("control",1,"idle 1 0",-1,0,0,0,0,0,1,0);
    run("protected",2,"idle 2 0",-1,0,0,0,0,1,0,0);
    run("request_1",32,"idle 1 0",-1,0,0,0,0,0,1,0);
    run("request_33",64,"idle 33 0",-1,0,0,0,0,0,33,0);
    run("budget_0",64,"idle",0,0,0,0,0,0,0,-EIO);
    run("budget_1",64,"idle",1,0,0,0,0,0,1,0);
    run("budget_32",64,"idle",32,0,0,0,0,0,32,0);
    run("io_error",1,"idle 1 0",-1,-EIO,0,0,0,0,1,-EIO);
    run("read_error",1,"idle 1 0",-1,0,-EIO,0,0,0,0,-EIO);
    run("freeze_control",1,"idle 1 0 1",-1,0,0,1,0,0,1,0);
    run("freeze_discard",1,"idle 1 0 1",-1,0,0,1,1,0,1,0);
    run("freeze_io_error",1,"idle 1 0 1",-1,-EIO,0,1,0,0,1,-EIO);
    run("short_bio",1,"idle 1 0 1",1,0,0,1,0,0,0,-EIO);
    run("combined",64,"idle 33 0",31,0,0,0,0,0,31,0);
    run("discard_budget",1,"idle 1 0 1",1,0,0,1,1,0,1,0);
    run("failed_budget",1,"idle 1 0 1",1,-EIO,0,1,0,0,1,-EIO);
    run("first_batch_error",64,"idle 33 0",33,-EIO,0,0,0,0,32,-EIO);
    run("bad_index",1,"page_index=1",-1,0,0,0,0,0,0,-EINVAL);
}
