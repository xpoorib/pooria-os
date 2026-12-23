/* Freestanding <errno.h> subset ("klibk"). */
#ifndef KLIBK_ERRNO_H
#define KLIBK_ERRNO_H

extern int errno;

#define EPERM 1
#define ENOENT 2
#define EIO 5
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EINVAL 22
#define ENOSPC 28
#define EPIPE 32
#define ENOSYS 38
#define ENOTEMPTY 39

#endif
