/* Only observe delayed work on two independent handles. No input is injected. */
#include <stddef.h>
#include <assert.h>
#include <stdio.h>
struct input_handle { int id; };
struct delayed_work { int pending; };
#define container_of(ptr,type,member) ((type *)((char *)(ptr) - offsetof(type, member)))
#define queue_delayed_work(wq,work,delay) ((work)->pending=(delay))
#define cancel_delayed_work(work) ((work)->pending=0)
#define msecs_to_jiffies(n) (n)
/* FUNCTIONS */

int main(void)
{
    struct pwrkey_sync_handle a = {0}, b = {0};
    pwrkey_sync_input_event(&a.input, EV_KEY, KEY_VOLUMEUP, 1);
    assert(!a.sync.pending);
    pwrkey_sync_input_event(&a.input, EV_KEY, KEY_VOLUMEUP, 0);
    pwrkey_sync_input_event(&a.input, EV_KEY, KEY_POWER, 1);
    assert(a.sync.pending == CONFIG_INPUT_PWRKEY_SYNC_DELAY);
    pwrkey_sync_input_event(&a.input, EV_KEY, KEY_VOLUMEUP, 1);
    pwrkey_sync_input_event(&a.input, EV_KEY, KEY_VOLUMEUP, 0);
    pwrkey_sync_input_event(&b.input, EV_KEY, KEY_POWER, 1);
    assert(b.sync.pending == CONFIG_INPUT_PWRKEY_SYNC_DELAY);
    pwrkey_sync_input_event(&b.input, EV_KEY, KEY_POWER, 0);
    assert(!b.sync.pending && a.sync.pending == CONFIG_INPUT_PWRKEY_SYNC_DELAY);
    pwrkey_sync_input_event(&a.input, EV_KEY, KEY_POWER, 0);
    assert(!a.sync.pending);
    puts("power and volume events on two handles OK");
}
