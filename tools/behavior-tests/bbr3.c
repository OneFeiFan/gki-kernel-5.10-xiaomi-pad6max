/* Allocation part of bbr3_init() through publication of private state. */
#include <assert.h>
#include <stdlib.h>

struct bbr3 { int marker; };
struct sock { const int *icsk_ca_ops; struct bbr3 *state; };
static int tcp_reno, tcp_bbr3, fail_alloc;
#define tcp_sk(sk) NULL
#define inet_csk(sk) (sk)
#define inet_csk_ca(sk) (&(sk)->state)
#define IS_BUILTIN(option) ((option) == 1)
#define unlikely(x) (x)
#define kzalloc(size, flags) (fail_alloc ? NULL : calloc(1, size))
/* FUNCTIONS */

int main(void)
{
    struct sock sk = { .icsk_ca_ops = &tcp_bbr3 };
    fail_alloc = 1;
    bbr3_init(&sk);
    assert(sk.icsk_ca_ops == &tcp_reno && !sk.state);
    fail_alloc = 0;
    sk.icsk_ca_ops = &tcp_bbr3;
    bbr3_init(&sk);
    assert(sk.icsk_ca_ops == &tcp_bbr3 && sk.state && !sk.state->marker);
    free(sk.state);
}
