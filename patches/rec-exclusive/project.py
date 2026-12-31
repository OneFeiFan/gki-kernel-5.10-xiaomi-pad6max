#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Apply only to a new, pinned prepare-build.sh export. Never edit source/."""
from pathlib import Path
import sys, subprocess

here = Path(__file__).resolve().parent
repo = here.parents[1]
root = Path(sys.argv[1]).resolve(strict=True)
amount = int(sys.argv[2])
if amount not in (0, 8192, 8448, 8704, 8960, 9216, 9472, 9728, 9984, 10240, 12608):
    raise ValueError('unsupported exclusive size')
tree = '509b5da331751eb8011e78de4034c5aadc310d9b'
if (root.name != 'src' or root.is_relative_to(repo) or (root.parent/'out').exists()
        or (root/'source-tree').read_text().strip() != tree):
    raise ValueError('need a fresh pinned FKI export')
def edit(name, *pairs):
    p = root / 'common' / name
    original = subprocess.check_output(['git', '-C', str(repo), 'show', tree+':'+name])
    if p.resolve() != p or p.stat().st_nlink != 1 or original != p.read_bytes():
        raise ValueError('modified input '+name)
    text = original.decode()
    for before, after in pairs:
        if isinstance(before, tuple):
            # Remove a whole block in this pinned export, up to (but not
            # including) the next declaration or statement.
            start, end = before
            if text.count(start) != 1 or text.count(end) != 1:
                raise ValueError('unexpected block '+start)
            before = text[text.index(start):text.index(end, text.index(start))]
        if text.count(before) != 1:
            raise ValueError('unexpected anchor '+before)
        text = text.replace(before, after)
    p.write_text(text)

compact = amount == 12608
declarations = '''#ifdef CONFIG_FKI
void __init fki_fox_identify(void);
void __init fki_fox_snapshot(void);
void __init fki_fox_reserve(void);'''
if compact:
    declarations += '\nbool __init fki_fox_vfs(void);'
edit('include/linux/fki-boot.h', (('#ifdef CONFIG_FKI', '\n\n#endif'), declarations+'\n#endif'))
edit('arch/arm64/kernel/setup.c', ('#include <linux/of_fdt.h>', '''#include <linux/of_fdt.h>
#include <linux/fki-boot.h>'''), ('\tarm64_memblock_init();', '''#ifdef CONFIG_FKI
	fki_fox_identify();
#endif
	arm64_memblock_init();'''))
decl = ('#include <linux/of_fdt.h>', '''#include <linux/of_fdt.h>
#include <linux/fki-boot.h>''')
snapshot = ('\tmemblock_dump_all();', '''#ifdef CONFIG_FKI
	fki_fox_snapshot();
#endif
	memblock_dump_all();''')
def before(line):
    return ('\t'+line, '#ifdef CONFIG_FKI\n\tfki_fox_reserve();\n#endif\n\t'+line)
if compact:
    # Decide before VFS hash sizing. No hash changes if reservation fails.
    edit('arch/arm64/mm/init.c', decl, snapshot)
    edit('init/main.c', ('#include <linux/init.h>',
                        '#include <linux/init.h>\n#include <linux/fki-boot.h>'),
         before('vfs_caches_init_early();'))
    for path, table, param, shift in [('fs/dcache.c','dentry','dhash',19),
                                      ('fs/inode.c','inode','ihash',18)]:
        line='\t'+table+'_hashtable =\n\t\talloc_large_system_hash('
        # Respect explicit cmdline counts. These are Linux's usual 4 GiB
        # defaults, enough for the host after the guest has been deducted.
        hook=(f'#ifdef CONFIG_FKI\n\tif (!{param}_entries && fki_fox_vfs())\n'
              f'\t\t{param}_entries = 1UL << {shift};\n#endif\n')
        anchor='\tif (hashdist)\n\t\treturn;\n\n'+line
        edit(path, ('#include <linux/mm.h>', '#include <linux/mm.h>\n#include <linux/fki-boot.h>'),
             (anchor, anchor[:-len(line)]+hook+line))
else:
    edit('arch/arm64/mm/init.c', decl, snapshot, before('memblock_free_all();'))
edit('include/linux/fki.h', ('void fki_contig_free(struct fki_region *r);', '''void fki_contig_free(struct fki_region *r);
int fki_fox_claim(unsigned long size, struct fki_region *r);'''))
edit('android/abi_gki_aarch64_fki', ('  fki_contig_free\n','  fki_contig_free\n  fki_fox_claim\n'))
# Only this profile owns an early pool. Keep the ordinary kernel source,
# Android CMA and the FKI allocation ABI intact. Do not build the old
# Venus carve device, fixed carve mapping or FKI CMA preallocation.
edit('drivers/of/fdt.c', ('#include <linux/fki-boot.h>\n', ''),
     ('\tfki_reserve_mapped_carve();\n', ''))
edit('drivers/fki/Makefile', (' fki_carve_shm.o', ''))
edit('drivers/fki/fki_internal.h',
     (('int fki_carve_shm_init(void);', 'int fki_hostcall_init(void);'), ''))
edit('drivers/fki/fki_main.c',
     ('#include <linux/efi.h>\n#include <linux/ioport.h>\n', ''),
     (('static unsigned long p_stext, p_end;', 'static int fki_resolve(void)'), '\n'),
     (('\tp_stext = (unsigned long)_stext;', '\tp_set_memory_x = set_memory_x;'), ''),
     (('/*\n * The foreign kernel\'s DRAM, one physically contiguous block',
       'int fki_contig_alloc(unsigned long size, struct fki_region *r)'),
      '#include "fki_fox.h"\n\n'),
     ('\tunsigned long carve_avail = carve_mb > fki_carve_shm_mb() ?\n\t\t\t\t    (carve_mb - fki_carve_shm_mb()) << 20 : 0;\n', ''),
     (('\tif (carve_mb && !carve_used', '\t/*\n\t * Large blocks (a hosted kernel'),
      '\tif (exclusive_mb)\n\t\treturn -EBUSY;\n'),
     (('\tif ((unsigned long)r->handle == 4) {', '\tif ((unsigned long)r->handle & 1) {'),
      '''	if (r->handle == &fox_claimed) {
		fki_fox_release(r);
		return;
	}
'''),
     (('\tfki_reserve();', '\terr = fki_hostcall_init();'), ''),
     (('\tif (resv_pg && !resv_used)', '\tif (fki_netdev) {'), ''))
edit('drivers/fki/fki_fill.h', ('|| carve_mb || reserve_mb)', '|| exclusive_mb)'))
with (root/'common/drivers/fki/fki_fox.h').open('x') as f:
    code = (here/'fki_fox.h.in').read_text().replace('@MIB@',str(amount))
    if len(sys.argv) > 3:
        # Another recovery image than the one the template names.
        import runpy
        code = runpy.run_path(str(here/'fox.py'))['apply'](code, sys.argv[3])
    if compact:
        code = code.replace('#define FOX_HOST_MIB 5632UL','#define FOX_HOST_MIB 1744UL')
        code = code.replace('5504UL * SZ_1M','1680UL * SZ_1M')
        code = code.replace('before_buddy_kib=', 'before_vfs_kib=')
        code = code.replace('5.375 GiB immediately and 5.5 GiB', '1680 MiB immediately and 1744 MiB')
        code += '''
bool __init fki_fox_vfs(void)
{
	return exclusive_mb == FOX_TARGET_MIB;
}
'''
    f.write(code)
print('FKI_FOX_PROJECT target_mib='+str(amount))
