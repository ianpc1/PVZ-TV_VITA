/* vita/source/vita_so_util.c -- ARM32 Android .so loader for PS Vita (kubridge).
 * Implements the full so_util.h interface used by pvz_touch_nx and android32.
 */
#include <elf.h>
#include <kubridge.h>
#include <malloc.h>
#include <psp2/kernel/sysmem.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "code_flush.h"
#include "error.h"
#include "gl_layer.h"
#include "imports.h"
#include "so_util.h"
#include "util.h"

#ifndef SCE_KERNEL_MEMBLOCK_TYPE_USER_RX
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RX 0x0C20D050
#endif

#ifndef R_ARM_ABS32
#define R_ARM_ABS32     2
#define R_ARM_REL32     3
#define R_ARM_GLOB_DAT  21
#define R_ARM_JUMP_SLOT 22
#define R_ARM_RELATIVE  23
#endif

int g_so_trace_ctors = 0;

static so_module *so_list = NULL;

/* Track SceUID per loaded module (small static table, avoids changing so_module layout). */
#define MAX_MODS 16
static struct {
  so_module *mod;
  SceUID uid;
} g_uids[MAX_MODS];

static void set_uid(so_module *m, SceUID uid) {
  for (int i = 0; i < MAX_MODS; i++) {
    if (!g_uids[i].mod || g_uids[i].mod == m) {
      g_uids[i].mod = m;
      g_uids[i].uid = uid;
      return;
    }
  }
}

static SceUID get_uid(so_module *m) {
  for (int i = 0; i < MAX_MODS; i++)
    if (g_uids[i].mod == m)
      return g_uids[i].uid;
  return -1;
}

static uint32_t fnv1a(const char *s) {
  uint32_t h = 2166136261u;
  while (*s) {
    h ^= (uint8_t)*s++;
    h *= 16777619u;
  }
  return h;
}

static void build_hash(so_module *mod) {
  if (!mod->syms || !mod->dynstrtab || mod->num_syms <= 0)
    return;
  uint32_t cap = 64;
  while (cap < (uint32_t)mod->num_syms * 2u)
    cap <<= 1;
  mod->hidx = calloc(cap, sizeof(uint32_t));
  if (!mod->hidx)
    return;
  mod->hmask = cap - 1;
  for (int i = 0; i < mod->num_syms; i++) {
    if (mod->syms[i].st_shndx == SHN_UNDEF || !mod->syms[i].st_name)
      continue;
    const char *name = mod->dynstrtab + mod->syms[i].st_name;
    uint32_t slot = fnv1a(name) & mod->hmask;
    while (mod->hidx[slot])
      slot = (slot + 1) & mod->hmask;
    mod->hidx[slot] = (uint32_t)(i + 1);
  }
}

static int find_def(so_module *mod, const char *name) {
  if (!mod->syms || !mod->dynstrtab || !mod->hidx)
    return -1;
  uint32_t slot = fnv1a(name) & mod->hmask;
  while (mod->hidx[slot]) {
    int idx = (int)mod->hidx[slot] - 1;
    if (!strcmp(mod->dynstrtab + mod->syms[idx].st_name, name))
      return idx;
    slot = (slot + 1) & mod->hmask;
  }
  return -1;
}

so_module *so_first(void) { return so_list; }

so_module *so_find_module_by_name(const char *name) {
  if (!name) return NULL;
  const char *base = strrchr(name, '/') ? strrchr(name, '/') + 1 : name;
  for (so_module *m = so_list; m; m = m->next)
    if (m->base_name && !strcmp(m->base_name, base))
      return m;
  return NULL;
}

so_module *so_find_module_by_addr(const void *addr) {
  uintptr_t a = (uintptr_t)addr;
  for (so_module *m = so_list; m; m = m->next) {
    uintptr_t lo = (uintptr_t)m->load_virtbase;
    if (lo && a >= lo && a < lo + m->load_size)
      return m;
  }
  return NULL;
}

const Elf32_Phdr *so_segment_of(so_module *mod, uintptr_t addr) {
  if (!mod || !mod->load_virtbase) return NULL;
  uintptr_t base = (uintptr_t)mod->load_virtbase;
  if (addr < base) return NULL;
  uintptr_t off = addr - base;
  for (int i = 0; i < mod->phnum; i++) {
    const Elf32_Phdr *p = &mod->phdr[i];
    if (p->p_type == PT_LOAD && off >= p->p_vaddr && off < p->p_vaddr + p->p_memsz)
      return p;
  }
  return NULL;
}

DynLibFunction *so_find_import(DynLibFunction *funcs, int n, const char *name) {
  for (int i = 0; i < n; i++)
    if (!strcmp(funcs[i].symbol, name))
      return &funcs[i];
  return NULL;
}

void so_flush_caches(so_module *mod) {
  if (mod && mod->load_virtbase && mod->load_size)
    kuKernelFlushCaches(mod->load_virtbase, mod->load_size);
}

int so_patch_code(void *dst, const void *src, size_t len) {
  if (!dst || !src || !len) return -1;
  kuKernelCpuUnrestrictedMemcpy(dst, src, len);
  kuKernelFlushCaches(dst, len);
  return 0;
}

void hook_arm(uintptr_t addr, uintptr_t dst) {
  uint32_t stub[2] = {0xE51FF004u, (uint32_t)dst};
  so_patch_code((void *)addr, stub, sizeof stub);
}

Result so_alias_map(void *dst, uintptr_t src, size_t len) {
  (void)dst; (void)src; (void)len;
  return 0;
}
Result so_alias_unmap(void *dst, uintptr_t src, size_t len) {
  (void)dst; (void)src; (void)len;
  return 0;
}

int so_load(so_module *mod, const char *filename, void *base, size_t max_size) {
  (void)base;
  memset(mod, 0, sizeof *mod);
  snprintf(mod->name, sizeof mod->name, "%s", filename);
  const char *slash = strrchr(mod->name, '/');
  mod->base_name = slash ? slash + 1 : mod->name;

  FILE *f = fopen(filename, "rb");
  if (!f) return -1;
  fseek(f, 0, SEEK_END);
  long sz = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (sz < (long)sizeof(Elf32_Ehdr)) { fclose(f); return -1; }

  mod->so_base = malloc((size_t)sz);
  if (!mod->so_base) { fclose(f); return -2; }
  if (fread(mod->so_base, 1, (size_t)sz, f) != (size_t)sz) {
    free(mod->so_base); mod->so_base = NULL; fclose(f); return -1;
  }
  fclose(f);
  mod->so_size = (size_t)sz;

  mod->elf_hdr = (Elf32_Ehdr *)mod->so_base;
  if (memcmp(mod->elf_hdr->e_ident, ELFMAG, SELFMAG) != 0 ||
      mod->elf_hdr->e_ident[EI_CLASS] != ELFCLASS32 ||
      mod->elf_hdr->e_machine != EM_ARM) {
    free(mod->so_base); mod->so_base = NULL; return -1;
  }

  mod->prog_hdr = (Elf32_Phdr *)((uintptr_t)mod->so_base + mod->elf_hdr->e_phoff);
  mod->sec_hdr  = (Elf32_Shdr *)((uintptr_t)mod->so_base + mod->elf_hdr->e_shoff);
  mod->shstrtab = (char *)((uintptr_t)mod->so_base + mod->sec_hdr[mod->elf_hdr->e_shstrndx].sh_offset);

  if (mod->elf_hdr->e_phnum > SO_MAX_SEGMENTS * 2) {
    free(mod->so_base); mod->so_base = NULL; return -4;
  }
  mod->phnum = mod->elf_hdr->e_phnum;
  memcpy(mod->phdr, mod->prog_hdr, (size_t)mod->phnum * sizeof(Elf32_Phdr));

  uintptr_t max_end = 0;
  for (int i = 0; i < mod->phnum; i++) {
    if (mod->phdr[i].p_type == PT_LOAD) {
      uintptr_t end = mod->phdr[i].p_vaddr + mod->phdr[i].p_memsz;
      if (end > max_end) max_end = end;
    }
  }
  mod->load_size = ALIGN_MEM(max_end, 0x1000);
  if (max_size && mod->load_size > max_size) {
    free(mod->so_base); mod->so_base = NULL; return -3;
  }

  /* Allocate staging buffer (freed on finalize/map_writable) + executable kubridge block */
  mod->load_base = memalign(0x1000, mod->load_size);
  if (!mod->load_base) { free(mod->so_base); mod->so_base = NULL; return -2; }
  memset(mod->load_base, 0, mod->load_size);

  SceKernelAllocMemBlockKernelOpt opt;
  memset(&opt, 0, sizeof opt);
  opt.size = sizeof opt;
  SceUID uid = kuKernelAllocMemBlock(mod->base_name, SCE_KERNEL_MEMBLOCK_TYPE_USER_RX,
                                     mod->load_size, &opt);
  if (uid < 0) {
    debugPrintf("[so] kuKernelAllocMemBlock(%s, %u) failed: 0x%08x\n",
                mod->base_name, (unsigned)mod->load_size, uid);
    free(mod->load_base); mod->load_base = NULL;
    free(mod->so_base); mod->so_base = NULL;
    return -2;
  }
  sceKernelGetMemBlockBase(uid, &mod->load_virtbase);
  set_uid(mod, uid);

  for (int i = 0; i < mod->phnum; i++) {
    const Elf32_Phdr *ph = &mod->phdr[i];
    if (ph->p_type == PT_LOAD && ph->p_filesz > 0) {
      memcpy((uint8_t *)mod->load_base + ph->p_vaddr,
             (uint8_t *)mod->so_base + ph->p_offset, ph->p_filesz);
    }
  }

  for (int i = 0; i < mod->elf_hdr->e_shnum; i++) {
    const char *sh = mod->shstrtab + mod->sec_hdr[i].sh_name;
    if (!strcmp(sh, ".dynsym")) {
      mod->syms = (Elf32_Sym *)((uintptr_t)mod->load_base + mod->sec_hdr[i].sh_addr);
      mod->num_syms = (int)(mod->sec_hdr[i].sh_size / sizeof(Elf32_Sym));
    } else if (!strcmp(sh, ".dynstr")) {
      mod->dynstrtab = (char *)((uintptr_t)mod->load_base + mod->sec_hdr[i].sh_addr);
    }
  }
  build_hash(mod);
  mod->state = SO_STAGED;

  /* Append to so_list in load order */
  so_module **tail = &so_list;
  while (*tail) tail = &(*tail)->next;
  *tail = mod;
  return 0;
}

static uintptr_t so_lookup_export(so_module *mod, const char *name) {
  int i = find_def(mod, name);
  if (i < 0 || ELF32_ST_BIND(mod->syms[i].st_info) == STB_LOCAL)
    return 0;
  return (uintptr_t)mod->load_virtbase + mod->syms[i].st_value;
}

__attribute__((weak)) void *port_import_interpose(const char *sym, void *real) {
  (void)sym;
  return real;
}

static uintptr_t so_resolve_symbol(so_module *mod, const DynLibFunction *funcs, int num_funcs,
                                   const char *name) {
  if (funcs && funcs != dcr_imports)
    for (int k = 0; k < num_funcs; k++)
      if (!strcmp(name, funcs[k].symbol))
        return funcs[k].func;
  const DynLibFunction *e = rt_import_find(mod->base_name, name);
  if (e && e->func)
    return e->func;
  for (so_module *m = so_list; m; m = m->next) {
    if (m == mod) continue;
    uintptr_t a = so_lookup_export(m, name);
    if (a)
      return (uintptr_t)port_import_interpose(name, (void *)a);
  }
  if ((name[0] == 'g' && name[1] == 'l' && name[2] >= 'A' && name[2] <= 'Z') ||
      (name[0] == 'e' && name[1] == 'g' && name[2] == 'l' && name[3] >= 'A' && name[3] <= 'Z'))
    return dcr_gl_lookup(name);
  return 0;
}

static int apply_rel(so_module *mod, Elf32_Rel *rels, int n, int resolve,
                     const DynLibFunction *funcs, int num_funcs, int taint) {
  const uintptr_t bias = (uintptr_t)mod->load_virtbase;
  int missing = 0;
  for (int j = 0; j < n; j++) {
    uint32_t *ptr = (uint32_t *)((uintptr_t)mod->load_base + rels[j].r_offset);
    const int type = ELF32_R_TYPE(rels[j].r_info);
    const int symidx = ELF32_R_SYM(rels[j].r_info);
    Elf32_Sym *sym = &mod->syms[symidx];

    if (resolve && (type == R_ARM_RELATIVE || sym->st_shndx != SHN_UNDEF))
      continue;

    switch (type) {
    case R_ARM_RELATIVE:
      *ptr += bias;
      break;
    case R_ARM_ABS32:
      if (sym->st_shndx != SHN_UNDEF) {
        *ptr = bias + sym->st_value + *ptr;
      } else if (resolve) {
        const char *name = mod->dynstrtab + sym->st_name;
        uintptr_t s = so_resolve_symbol(mod, funcs, num_funcs, name);
        if (s) {
          *ptr = s + *ptr;
        } else if (ELF32_ST_BIND(sym->st_info) == STB_WEAK) {
          *ptr = 0;
        } else {
          missing++;
          debugPrintf("%s: unresolved import: %s\n", mod->base_name, name);
          if (taint) *ptr = rels[j].r_offset;
        }
      }
      break;
    case R_ARM_GLOB_DAT:
    case R_ARM_JUMP_SLOT:
      if (sym->st_shndx != SHN_UNDEF) {
        *ptr = bias + sym->st_value;
      } else if (resolve) {
        const char *name = mod->dynstrtab + sym->st_name;
        uintptr_t s = so_resolve_symbol(mod, funcs, num_funcs, name);
        if (s) {
          *ptr = s;
        } else if (ELF32_ST_BIND(sym->st_info) == STB_WEAK) {
          *ptr = 0;
        } else {
          missing++;
          debugPrintf("%s: unresolved import: %s\n", mod->base_name, name);
          if (taint) *ptr = rels[j].r_offset;
        }
      }
      break;
    default:
      if (!resolve)
        debugPrintf("[so] unhandled ARM reloc %d in %s\n", type, mod->base_name);
      break;
    }
  }
  return missing;
}

int so_relocate(so_module *mod) {
  for (int i = 0; i < mod->elf_hdr->e_shnum; i++) {
    const char *sh = mod->shstrtab + mod->sec_hdr[i].sh_name;
    if (!strcmp(sh, ".rel.dyn") || !strcmp(sh, ".rel.plt")) {
      Elf32_Rel *rels = (Elf32_Rel *)((uintptr_t)mod->load_base + mod->sec_hdr[i].sh_addr);
      int n = (int)(mod->sec_hdr[i].sh_size / sizeof(Elf32_Rel));
      apply_rel(mod, rels, n, 0, NULL, 0, 0);
    }
  }
  return 0;
}

int so_resolve(so_module *mod, const DynLibFunction *funcs, int num_funcs, int taint) {
  int missing = 0;
  for (int i = 0; i < mod->elf_hdr->e_shnum; i++) {
    const char *sh = mod->shstrtab + mod->sec_hdr[i].sh_name;
    if (!strcmp(sh, ".rel.dyn") || !strcmp(sh, ".rel.plt")) {
      Elf32_Rel *rels = (Elf32_Rel *)((uintptr_t)mod->load_base + mod->sec_hdr[i].sh_addr);
      int n = (int)(mod->sec_hdr[i].sh_size / sizeof(Elf32_Rel));
      missing += apply_rel(mod, rels, n, 1, funcs, num_funcs, taint);
    }
  }
  return missing;
}

extern void dcr_kuser_cmpxchg(void);
extern void dcr_kuser_memory_barrier(void);

int so_fix_kuser_helpers(so_module *m) {
  uint8_t *img = m->state == SO_STAGED   ? (uint8_t *)m->load_base
               : m->state == SO_WRITABLE ? (uint8_t *)m->load_virtbase : NULL;
  if (!img) return -1;
  int cmpxchg = 0, barrier = 0;
  for (int i = 0; i < m->phnum; i++) {
    const Elf32_Phdr *ph = &m->phdr[i];
    if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_X)) continue;
    uint32_t *w = (uint32_t *)((uintptr_t)(img + ph->p_vaddr + 3) & ~3u);
    size_t nw = ph->p_filesz / 4;
    for (size_t k = 0; k < nw; k++) {
      if (w[k] == 0xffff0fc0u) {
        w[k] = (uint32_t)(uintptr_t)dcr_kuser_cmpxchg;
        cmpxchg++;
      } else if (w[k] == 0xffff0fa0u) {
        w[k] = (uint32_t)(uintptr_t)dcr_kuser_memory_barrier;
        barrier++;
      }
    }
  }
  if (cmpxchg || barrier)
    debugPrintf("[so] %s: kuser -> kuser.S (%d cmpxchg, %d barrier)\n",
                m->base_name, cmpxchg, barrier);
  return cmpxchg + barrier;
}

static void syms_go_live(so_module *mod) {
  if (mod->syms_live) return;
  const uintptr_t delta = (uintptr_t)mod->load_virtbase - (uintptr_t)mod->load_base;
  if (mod->syms) mod->syms = (Elf32_Sym *)((uintptr_t)mod->syms + delta);
  if (mod->dynstrtab) mod->dynstrtab = (char *)((uintptr_t)mod->dynstrtab + delta);
  mod->syms_live = 1;
}

static void stage_to_virt(so_module *mod) {
  if (!mod->load_base) return;
  kuKernelCpuUnrestrictedMemcpy(mod->load_virtbase, mod->load_base, mod->load_size);
  syms_go_live(mod);
  free(mod->load_base);
  mod->load_base = NULL;
}

int so_map_writable(so_module *mod) {
  stage_to_virt(mod);
  int rc = kuKernelMemProtect(mod->load_virtbase, mod->load_size,
                              KU_KERNEL_PROT_READ | KU_KERNEL_PROT_WRITE);
  if (rc < 0)
    debugPrintf("[so] %s: kuKernelMemProtect(RW) rc=0x%08x\n", mod->base_name, rc);
  mod->state = SO_WRITABLE;
  return 0;
}

void so_finalize(so_module *mod) {
  if (mod->state == SO_SEALED) return;
  if (mod->state == SO_STAGED)
    stage_to_virt(mod);

  /* Set per-segment protections (RX for code, RW for data) */
  for (int i = 0; i < mod->phnum; i++) {
    const Elf32_Phdr *ph = &mod->phdr[i];
    if (ph->p_type != PT_LOAD || !ph->p_memsz) continue;
    uintptr_t start = ((uintptr_t)mod->load_virtbase + ph->p_vaddr) & ~0xFFFu;
    uintptr_t end   = ALIGN_MEM((uintptr_t)mod->load_virtbase + ph->p_vaddr + ph->p_memsz, 0x1000);
    SceUInt32 prot = (ph->p_flags & PF_X)
                         ? (KU_KERNEL_PROT_READ | KU_KERNEL_PROT_EXEC)
                         : (KU_KERNEL_PROT_READ | KU_KERNEL_PROT_WRITE);
    int rc = kuKernelMemProtect((void *)start, end - start, prot);
    if (rc < 0)
      debugPrintf("[so] %s: kuKernelMemProtect(%p, 0x%x, 0x%x) rc=0x%08x\n",
                  mod->base_name, (void *)start, (unsigned)(end - start), (unsigned)prot, rc);
  }
  kuKernelFlushCaches(mod->load_virtbase, mod->load_size);
  mod->state = SO_SEALED;
}

void so_execute_init_array(so_module *mod) {
  if (!mod || mod->inited) return;
  mod->inited = 1;
  if (!mod->elf_hdr || !mod->sec_hdr) return;
  for (int i = 0; i < mod->elf_hdr->e_shnum; i++) {
    const char *sh = mod->shstrtab + mod->sec_hdr[i].sh_name;
    if (!strcmp(sh, ".init_array")) {
      uintptr_t *arr = (uintptr_t *)((uintptr_t)mod->load_virtbase + mod->sec_hdr[i].sh_addr);
      int n = (int)(mod->sec_hdr[i].sh_size / sizeof(uintptr_t));
      for (int k = 0; k < n; k++) {
        uintptr_t fn = arr[k];
        if (!fn || fn == (uintptr_t)-1) continue;
        if (g_so_trace_ctors)
          debugPrintf("[so] %s ctor[%d/%d] -> 0x%08x\n", mod->base_name, k, n, (unsigned)fn);
        ((void (*)(void))fn)();
      }
    }
  }
  /* ELF file image (so_base) is no longer needed once .init_array has run;
   * freeing it returns ~11 MB to the CPU heap before asset loading begins. */
  so_free_temp(mod);
}

void so_free_temp(so_module *mod) {
  if (mod->so_base) {
    debugPrintf("[so] %s: freed %u KB temp ELF buffer\n",
                mod->base_name, (unsigned)(mod->so_size >> 10));
    free(mod->so_base);
    mod->so_base = NULL;
    mod->so_size = 0;
    mod->elf_hdr = NULL;
    mod->prog_hdr = NULL;
    mod->sec_hdr = NULL;
    mod->shstrtab = NULL;
  }
}

int so_unload(so_module *mod) {
  SceUID uid = get_uid(mod);
  if (uid >= 0) sceKernelFreeMemBlock(uid);
  so_free_temp(mod);
  free(mod->hidx); mod->hidx = NULL;
  return 0;
}

uintptr_t so_try_find_addr_rx(so_module *mod, const char *symbol) {
  if (!mod || !symbol) return 0;
  int i = find_def(mod, symbol);
  return i >= 0 ? (uintptr_t)mod->load_virtbase + mod->syms[i].st_value : 0;
}

uintptr_t so_find_addr_rx(so_module *mod, const char *symbol) {
  uintptr_t a = so_try_find_addr_rx(mod, symbol);
  if (!a) fatal_error("so_find_addr_rx: missing %s in %s", symbol, mod->base_name);
  return a;
}

void *so_resolve_external(const char *name) {
  if (!name) return NULL;
  for (so_module *m = so_list; m; m = m->next) {
    uintptr_t a = so_lookup_export(m, name);
    if (a) return (void *)a;
  }
  return NULL;
}

struct dl_phdr_info_compat {
  uint32_t dlpi_addr;
  const char *dlpi_name;
  const Elf32_Phdr *dlpi_phdr;
  uint16_t dlpi_phnum;
};

int so_dl_iterate_phdr(int (*cb)(void *info, size_t size, void *data), void *data) {
  for (so_module *m = so_list; m; m = m->next) {
    struct dl_phdr_info_compat info = {
      .dlpi_addr = (uint32_t)(uintptr_t)m->load_virtbase,
      .dlpi_name = m->name,
      .dlpi_phdr = m->phdr,
      .dlpi_phnum = (uint16_t)m->phnum,
    };
    int r = cb(&info, sizeof info, data);
    if (r) return r;
  }
  return 0;
}

int so_dump_maps(char *buf, size_t cap) {
  size_t off = 0;
  for (so_module *m = so_list; m; m = m->next) {
    uintptr_t lo = (uintptr_t)m->load_virtbase;
    int n = snprintf(buf + off, cap > off ? cap - off : 0, "%08x-%08x r-xp 00000000 00:00 0 %s\n",
                     (unsigned)lo, (unsigned)(lo + m->load_size), m->name);
    if (n > 0) off += (size_t)n;
  }
  return (int)off;
}
