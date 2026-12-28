/* ramfs: flat-namespace in-RAM filesystem.
 *
 * Paths are normalised to absolute form ("/a/b").  Entries are files
 * (heap-owned byte content) or directories (recorded by name; there
 * is no enforced tree -- creating /a/b without /a is allowed, and a
 * directory appears in its parent's listing when created or when a
 * file under it exists).  Limits are deliberately small and logged:
 * 64 entries, 256 KiB per file.
 */
#include "ramfs.h"
#include "log.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define MAX_ENTRIES 64
#define MAX_FILE_BYTES (256u * 1024u)
#define PATH_MAX_LEN 128

typedef struct {
  int used;
  int is_dir;
  char path[PATH_MAX_LEN];
  char *data;
  size_t len;
  uint32_t mtime_ms;
} Entry;

static Entry entries[MAX_ENTRIES];
static uint32_t fake_clock_ms;

void ramfs_normalize(const char *path, char *out, size_t outsz) {
  /* Lexical normalisation into a component stack. */
  char comps[16][PATH_MAX_LEN];
  int ncomp = 0;
  const char *p = path ? path : "/";
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char *start = p;
    while (*p && *p != '/') p++;
    size_t len = (size_t)(p - start);
    if (len == 1 && start[0] == '.') continue;
    if (len == 2 && start[0] == '.' && start[1] == '.') {
      if (ncomp > 0) ncomp--;
      continue;
    }
    if (ncomp < 16) {
      if (len >= PATH_MAX_LEN) len = PATH_MAX_LEN - 1;
      memcpy(comps[ncomp], start, len);
      comps[ncomp][len] = 0;
      ncomp++;
    }
  }
  size_t pos = 0;
  if (outsz == 0) return;
  if (ncomp == 0) {
    if (outsz > 1) { out[0] = '/'; out[1] = 0; }
    else out[0] = 0;
    return;
  }
  for (int i = 0; i < ncomp; i++) {
    if (pos + 1 >= outsz) break;
    out[pos++] = '/';
    for (size_t j = 0; comps[i][j] && pos + 1 < outsz; j++) out[pos++] = comps[i][j];
  }
  out[pos] = 0;
}

static int find_entry(const char *norm_path) {
  for (int i = 0; i < MAX_ENTRIES; i++)
    if (entries[i].used && strcmp(entries[i].path, norm_path) == 0) return i;
  return -1;
}

static int alloc_slot(void) {
  for (int i = 0; i < MAX_ENTRIES; i++)
    if (!entries[i].used) return i;
  return -1;
}

static uint32_t tick(void) { return ++fake_clock_ms * 1000u; }

void ramfs_init(void) {
  memset(entries, 0, sizeof entries);
  fake_clock_ms = 0;
  /* root directory always exists */
  int s = alloc_slot();
  entries[s].used = 1;
  entries[s].is_dir = 1;
  strcpy(entries[s].path, "/");
  entries[s].mtime_ms = tick();
}

static int ensure_parent_dirs(const char *norm_path) {
  /* create implicit parent directory entries for /a/b/c */
  char buf[PATH_MAX_LEN];
  strncpy(buf, norm_path, sizeof buf - 1);
  buf[sizeof buf - 1] = 0;
  for (char *p = buf + 1; *p; p++) {
    if (*p == '/') {
      *p = 0;
      if (find_entry(buf) < 0 && strcmp(buf, "/") != 0) {
        int s = alloc_slot();
        if (s < 0) return -1;
        entries[s].used = 1;
        entries[s].is_dir = 1;
        strncpy(entries[s].path, buf, PATH_MAX_LEN - 1);
        entries[s].mtime_ms = tick();
      }
      *p = '/';
    }
  }
  return 0;
}

int ramfs_write_file(const char *path, const char *data, size_t len, int append) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  if (strcmp(norm, "/") == 0) return RAMFS_EISDIR;
  if (len > MAX_FILE_BYTES) return RAMFS_ENOSPC;
  int idx = find_entry(norm);
  if (idx >= 0 && entries[idx].is_dir) return RAMFS_EISDIR;
  if (idx < 0) {
    if (ensure_parent_dirs(norm) != 0) return RAMFS_ENOSPC;
    idx = alloc_slot();
    if (idx < 0) return RAMFS_ENOSPC;
    entries[idx].used = 1;
    entries[idx].is_dir = 0;
    strncpy(entries[idx].path, norm, PATH_MAX_LEN - 1);
    entries[idx].data = NULL;
    entries[idx].len = 0;
  }
  Entry *e = &entries[idx];
  size_t new_len = append ? e->len + len : len;
  if (new_len > MAX_FILE_BYTES) return RAMFS_ENOSPC;
  char *nd = (char *)realloc(e->data, new_len ? new_len : 1);
  if (!nd) return RAMFS_ENOSPC;
  e->data = nd;
  if (append) memcpy(e->data + e->len, data, len);
  else if (len) memcpy(e->data, data, len);
  e->len = new_len;
  e->mtime_ms = tick();
  return RAMFS_OK;
}

int ramfs_read_file(const char *path, char **out, size_t *out_len) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  int idx = find_entry(norm);
  if (idx < 0) return RAMFS_ENOENT;
  if (entries[idx].is_dir) return RAMFS_EISDIR;
  char *copy = (char *)malloc(entries[idx].len + 1);
  if (!copy) return RAMFS_ENOSPC;
  if (entries[idx].len) memcpy(copy, entries[idx].data, entries[idx].len);
  copy[entries[idx].len] = 0;
  *out = copy;
  *out_len = entries[idx].len;
  return RAMFS_OK;
}

int ramfs_exists(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  return find_entry(norm) >= 0;
}

int ramfs_is_file(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  int idx = find_entry(norm);
  return idx >= 0 && !entries[idx].is_dir;
}

int ramfs_is_dir(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  if (strcmp(norm, "/") == 0) return 1;
  int idx = find_entry(norm);
  return idx >= 0 && entries[idx].is_dir;
}

int ramfs_mkdir(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  if (find_entry(norm) >= 0) return RAMFS_EEXIST;
  if (ensure_parent_dirs(norm) != 0) return RAMFS_ENOSPC;
  int s = alloc_slot();
  if (s < 0) return RAMFS_ENOSPC;
  entries[s].used = 1;
  entries[s].is_dir = 1;
  strncpy(entries[s].path, norm, PATH_MAX_LEN - 1);
  entries[s].mtime_ms = tick();
  return RAMFS_OK;
}

int ramfs_remove(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  int idx = find_entry(norm);
  if (idx < 0) return RAMFS_ENOENT;
  if (entries[idx].is_dir) return RAMFS_EISDIR;
  free(entries[idx].data);
  memset(&entries[idx], 0, sizeof entries[idx]);
  return RAMFS_OK;
}

int ramfs_rmdir(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  int idx = find_entry(norm);
  if (idx < 0) return RAMFS_ENOENT;
  if (!entries[idx].is_dir) return RAMFS_EINVAL;
  /* refuse non-empty (other than the root convention) */
  size_t plen = strlen(norm);
  for (int i = 0; i < MAX_ENTRIES; i++) {
    if (!entries[i].used || i == idx) continue;
    if (strncmp(entries[i].path, norm, plen) == 0 && entries[i].path[plen] == '/')
      return -39; /* ENOTEMPTY */
  }
  memset(&entries[idx], 0, sizeof entries[idx]);
  return RAMFS_OK;
}

long ramfs_file_size(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  int idx = find_entry(norm);
  if (idx < 0 || entries[idx].is_dir) return -1;
  return (long)entries[idx].len;
}

static int name_cmp(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

int ramfs_list(const char *path, char ***names_out, int *count_out) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  if (!ramfs_is_dir(norm)) return RAMFS_ENOENT;
  size_t plen = strlen(norm);
  char **names = NULL;
  int count = 0, cap = 0;
  for (int i = 0; i < MAX_ENTRIES; i++) {
    if (!entries[i].used) continue;
    const char *ep = entries[i].path;
    const char *rest = NULL;
    if (strcmp(norm, "/") == 0) {
      if (ep[0] == '/' && ep[1]) rest = ep + 1;
    } else if (strncmp(ep, norm, plen) == 0 && ep[plen] == '/') {
      rest = ep + plen + 1;
    }
    if (!rest || !*rest) continue;
    /* immediate children only */
    const char *slash = strchr(rest, '/');
    size_t nlen = slash ? (size_t)(slash - rest) : strlen(rest);
    if (nlen == 0) continue;
    char *name = (char *)malloc(nlen + 1);
    if (!name) continue;
    memcpy(name, rest, nlen);
    name[nlen] = 0;
    int dup = 0;
    for (int j = 0; j < count; j++)
      if (strcmp(names[j], name) == 0) dup = 1;
    if (dup) { free(name); continue; }
    if (count == cap) {
      cap = cap ? cap * 2 : 8;
      names = (char **)realloc(names, sizeof(char *) * (size_t)cap);
      if (!names) { free(name); break; }
    }
    names[count++] = name;
  }
  /* insertion sort: names are few; avoid depending on qsort here */
  for (int i = 1; i < count; i++) {
    char *key = names[i];
    int j = i - 1;
    while (j >= 0 && name_cmp(&names[j], &key) > 0) { names[j + 1] = names[j]; j--; }
    names[j + 1] = key;
  }
  *names_out = names;
  *count_out = count;
  return RAMFS_OK;
}

void ramfs_free_names(char **names, int count) {
  for (int i = 0; i < count; i++) free(names[i]);
  free(names);
}

void ramfs_seed_demo_files(const char *hello_por_source) {
  ramfs_write_file("/README.txt",
      "POORIA OS ramfs (in-memory, non-persistent).\n"
      "Files written by POORIA programs live here until reboot.\n", 
      strlen("POORIA OS ramfs (in-memory, non-persistent).\n"
             "Files written by POORIA programs live here until reboot.\n"), 0);
  if (hello_por_source && *hello_por_source) {
    ramfs_write_file("/hello.pooria", hello_por_source, strlen(hello_por_source), 0);
  }
}

unsigned ramfs_mtime_ms(const char *path) {
  char norm[PATH_MAX_LEN];
  ramfs_normalize(path, norm, sizeof norm);
  int idx = find_entry(norm);
  return idx >= 0 ? entries[idx].mtime_ms : 0;
}
