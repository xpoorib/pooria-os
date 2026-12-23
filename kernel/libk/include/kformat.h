/* Internal printf engine shared by stdio.c (klibk). */
#ifndef KLIBK_KFORMAT_H
#define KLIBK_KFORMAT_H

#include <stdarg.h>
#include <stddef.h>

typedef void (*kfmt_emit_fn)(void *ctx, char c);

/* Format like vsnprintf but through an emit callback so the same engine
 * backs snprintf (buffer sink), fprintf/printf (FILE sink) and the
 * kernel logger.  Returns the number of characters emitted. */
int kformat(kfmt_emit_fn emit, void *ctx, const char *fmt, va_list ap);

#endif
