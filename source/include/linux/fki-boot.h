/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_FKI_BOOT_H
#define _LINUX_FKI_BOOT_H

#include <linux/init.h>

#ifdef CONFIG_FKI
void __init fki_reserve_mapped_carve(void);
#else
static inline void fki_reserve_mapped_carve(void) { }
#endif

#endif
