/* Filesystem abstraction v0: an in-RAM filesystem behind a small
 * vfs-shaped API.  There is no block device in this milestone (the
 * ATA driver is roadmap work), so files live in heap memory and do
 * not persist across reboots -- see docs/KERNEL.md.  The kernel
 * natives for Files.* map onto this API, so the same POORIA program
 * behaves the same bare-metal and hosted (paths resolve here instead
 * of the host filesystem). */
#ifndef POORIA_RAMFS_H
#define POORIA_RAMFS_H

#include <stddef.h>

#define RAMFS_OK 0
#define RAMFS_ENOENT (-2)
#define RAMFS_EISDIR (-21)
#define RAMFS_EEXIST (-17)
#define RAMFS_ENOSPC (-28)
#define RAMFS_EINVAL (-22)

void ramfs_init(void);
/* Seed well-known files (boot banner text + the embedded program
 * source) so Files.listdir("/") is interesting from the first boot. */
void ramfs_seed_demo_files(const char *hello_por_source);

int ramfs_write_file(const char *path, const char *data, size_t len, int append);
int ramfs_read_file(const char *path, char **out, size_t *out_len); /* malloc'd */
int ramfs_exists(const char *path);
int ramfs_is_file(const char *path);
int ramfs_is_dir(const char *path);
int ramfs_mkdir(const char *path);
int ramfs_remove(const char *path);
int ramfs_rmdir(const char *path);
/* Names (basenames) of entries directly under `path`, sorted.
 * Returns a malloc'd array of malloc'd strings, or NULL on error. */
int ramfs_list(const char *path, char ***names_out, int *count_out);
void ramfs_free_names(char **names, int count);
long ramfs_file_size(const char *path); /* -1 when not a file */
/* Synthetic modification stamp (monotonic fake-clock ms, see ramfs.c). */
unsigned ramfs_mtime_ms(const char *path);

/* Normalise a path: absolute, "." removed, ".." applied lexically,
 * duplicate slashes collapsed.  Writes into out (NUL-terminated). */
void ramfs_normalize(const char *path, char *out, size_t outsz);

#endif
