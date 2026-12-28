/* The same symbols in address order and raw lexical order. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define KSYM_NAME_LEN 128
#define min(a,b) ((a)<(b)?(a):(b))
#define get_symbol_offset(n) (n)
#define kallsyms_sym_address(n) (100UL+(n))
#define module_kallsyms_lookup_name(s) (999UL)
static const char *const names[] = {"a$z","a$Tag$t","a","a.b","a","a$Tag","aa","z","b$42"};
static const unsigned int kallsyms_num_syms = sizeof(names)/sizeof(names[0]);
static const unsigned int kallsyms_seqs_of_names[] = {2,4,5,1,0,3,6,8,7};
static void kallsyms_expand_symbol(unsigned int seq, char *buf, size_t len)
{
    assert(seq < kallsyms_num_syms && strlen(names[seq]) < len);
    strcpy(buf, names[seq]);
}
/* FUNCTIONS */
int main(void)
{
    assert(kallsyms_lookup_name("a") == 100);
    assert(kallsyms_lookup_name("a$Tag") == 101);
    assert(kallsyms_lookup_name("a$Tag$t") == 101);
    assert(kallsyms_lookup_name("a.b") == 103);
    assert(kallsyms_lookup_name("aa") == 106);
    assert(kallsyms_lookup_name("b") == 108);
    assert(kallsyms_lookup_name("z") == 107);
    assert(kallsyms_lookup_name("zz") == 999);
    assert(kallsyms_lookup_name("") == 999);
    puts("raw order, duplicate names, ThinLTO aliases and module fallback OK");
}
