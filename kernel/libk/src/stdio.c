/* Freestanding stdio subset ("klibk").
 *
 * Streams: stdin reads the kernel console input queue (blocking via
 * kplat_idle_wait between polls); stdout/stderr write the console;
 * tmpfile() files are growable in-memory buffers (used by the vendored
 * JSON writer).  fopen() of host paths returns NULL/ENOSYS by design:
 * POORIA OS files live in the kernel ramfs behind the `Files` natives.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include "kformat.h"
#include "kplatform.h"

int errno;

struct FILE _klibk_stdin_obj = {0};
struct FILE _klibk_stdout_obj = {1};
struct FILE _klibk_stderr_obj = {1};

static FILE *check_init(void) {
  /* static zero-init gives kind 0 for stdin; mark stdout/stderr kinds
   * and pushback slots lazily so no constructor order is needed. */
  return NULL;
}

static int mem_putc(FILE *f, int c) {
  if (f->mem_pos >= f->mem_len) {
    /* append (growth kept simple: json_dump only appends then rewinds) */
    size_t need = f->mem_pos + 1;
    if (need > f->mem_cap) {
      size_t ncap = f->mem_cap ? f->mem_cap : 128;
      while (ncap < need) ncap *= 2;
      unsigned char *nm = (unsigned char *)realloc(f->mem, ncap);
      if (!nm) { f->err_flag = 1; return EOF; }
      f->mem = nm;
      f->mem_cap = ncap;
    }
    f->mem[f->mem_pos] = (unsigned char)c;
    f->mem_len = f->mem_pos + 1;
  } else {
    f->mem[f->mem_pos] = (unsigned char)c;
  }
  f->mem_pos++;
  return (unsigned char)c;
}

static int file_putc_raw(FILE *f, int c) {
  if (!f) return EOF;
  if (f->kind == 2) return mem_putc(f, c);
  if (f->kind == 1) {
    char ch = (char)c;
    kplat_console_write(&ch, 1);
    return (unsigned char)c;
  }
  return EOF; /* stdin is not writable */
}

static void sink_emit(void *ctx, char c) {
  (void)file_putc_raw((FILE *)ctx, (unsigned char)c);
}

int fputc(int c, FILE *stream) { return file_putc_raw(stream, c); }
int putchar(int c) { return file_putc_raw(stdout, c); }

int fgetc(FILE *stream) {
  if (!stream) return EOF;
  if (stream->ungetc_ch >= 0) {
    int c = stream->ungetc_ch;
    stream->ungetc_ch = -1;
    return c;
  }
  if (stream->kind == 2) {
    if (stream->mem_pos >= stream->mem_len) { stream->eof_flag = 1; return EOF; }
    return stream->mem[stream->mem_pos++];
  }
  if (stream->kind != 0) return EOF;
  for (;;) {
    int c = kplat_input_getc();
    if (c >= 0) return c & 0xff;
    if (c == -2) { stream->eof_flag = 1; return EOF; }
    kplat_idle_wait();
  }
}

int getchar(void) { return fgetc(stdin); }

int ungetc(int c, FILE *stream) {
  if (c == EOF || !stream) return EOF;
  stream->ungetc_ch = c & 0xff;
  stream->eof_flag = 0;
  return c;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream) {
  if (size == 0 || nmemb == 0) return 0;
  const unsigned char *p = (const unsigned char *)ptr;
  size_t total = size * nmemb;
  if (stream && stream->kind == 1) {
    kplat_console_write((const char *)p, total);
    return nmemb;
  }
  size_t done = 0;
  while (done < total) {
    if (file_putc_raw(stream, p[done]) == EOF) break;
    done++;
  }
  return done / size;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream) {
  if (size == 0 || nmemb == 0) return 0;
  unsigned char *p = (unsigned char *)ptr;
  size_t total = size * nmemb;
  size_t done = 0;
  while (done < total) {
    int c = fgetc(stream);
    if (c == EOF) break;
    p[done++] = (unsigned char)c;
  }
  return done / size;
}

int fputs(const char *s, FILE *stream) {
  if (!s) return EOF;
  size_t n = strlen(s);
  (void)fwrite(s, 1, n, stream);
  return 0;
}

int puts(const char *s) {
  int r = fputs(s ? s : "", stdout);
  if (r == EOF) return EOF;
  fputc('\n', stdout);
  return 0;
}

char *fgets(char *s, int n, FILE *stream) {
  if (n <= 0) return NULL;
  int i = 0;
  while (i < n - 1) {
    int c = fgetc(stream);
    if (c == EOF) break;
    s[i++] = (char)c;
    if (c == '\n') break;
  }
  if (i == 0 && feof(stream)) return NULL;
  s[i] = 0;
  return s;
}

int fprintf(FILE *stream, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vfprintf(stream, fmt, ap);
  va_end(ap);
  return r;
}

int vfprintf(FILE *stream, const char *fmt, va_list ap) {
  return kformat(sink_emit, stream, fmt, ap);
}

int printf(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = kformat(sink_emit, stdout, fmt, ap);
  va_end(ap);
  return r;
}

/* ---- buffer sink for snprintf family ----------------------------------- */

typedef struct {
  char *buf;
  size_t cap;
  size_t len;
} BufSink;

static void buf_emit(void *ctx, char c) {
  BufSink *b = (BufSink *)ctx;
  if (b->buf && b->len + 1 < b->cap) b->buf[b->len] = c;
  b->len++;
}

int vsnprintf(char *str, size_t size, const char *fmt, va_list ap) {
  BufSink b;
  b.buf = str; b.cap = size; b.len = 0;
  int r = kformat(buf_emit, &b, fmt, ap);
  if (str && size > 0) {
    size_t end = b.len < size - 1 ? b.len : size - 1;
    str[end] = 0;
  }
  return r;
}

int snprintf(char *str, size_t size, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsnprintf(str, size, fmt, ap);
  va_end(ap);
  return r;
}

int vsprintf(char *str, const char *fmt, va_list ap) {
  return vsnprintf(str, (size_t)-1, fmt, ap);
}

int sprintf(char *str, const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  int r = vsprintf(str, fmt, ap);
  va_end(ap);
  return r;
}

int fflush(FILE *stream) {
  (void)stream;
  return 0; /* console writes are unbuffered by design */
}

int fclose(FILE *stream) {
  if (!stream) return EOF;
  if (stream->kind == 2) {
    free(stream->mem);
    free(stream);
  }
  return 0;
}

int feof(FILE *stream) { return stream ? stream->eof_flag : 1; }
int ferror(FILE *stream) { return stream ? stream->err_flag : 1; }
void clearerr(FILE *stream) {
  if (stream) { stream->eof_flag = 0; stream->err_flag = 0; }
}

long ftell(FILE *stream) {
  if (!stream || stream->kind != 2) return -1L;
  return (long)stream->mem_pos;
}

int fseek(FILE *stream, long offset, int whence) {
  if (!stream || stream->kind != 2) return -1;
  long base = (whence == SEEK_SET) ? 0
           : (whence == SEEK_CUR) ? (long)stream->mem_pos
           : (long)stream->mem_len;
  long target = base + offset;
  if (target < 0) target = 0;
  if (target > (long)stream->mem_len) target = (long)stream->mem_len;
  stream->mem_pos = (size_t)target;
  stream->eof_flag = 0;
  return 0;
}

void rewind(FILE *stream) {
  if (stream && stream->kind == 2) stream->mem_pos = 0;
  clearerr(stream);
}

FILE *tmpfile(void) {
  FILE *f = (FILE *)calloc(1, sizeof(FILE));
  if (!f) return NULL;
  f->kind = 2;
  f->ungetc_ch = -1;
  return f;
}

FILE *fopen(const char *pathname, const char *mode) {
  (void)pathname; (void)mode;
  /* Host-path stdio files are not part of the POORIA OS ABI; the ramfs
   * natives (read_file/write_file/...) are the file API. */
  errno = ENOSYS;
  return NULL;
}

int fileno(FILE *stream) {
  if (!stream) return -1;
  return stream->kind == 0 ? 0 : 1;
}

void perror(const char *s) {
  if (s && *s) { fputs(s, stderr); fputs(": ", stderr); }
  fputs(strerror(errno), stderr);
  fputc('\n', stderr);
}

/* stream objects need pushback sentinel initialisation; static zero
 * gives ungetc_ch==0 (a valid NUL byte) which would corrupt the first
 * fgetc, so lazily fix it: any stream whose kind==0/1 and that has
 * never been written through fgets paths still passes through here via
 * fgetc's check -- instead we normalise in fgetc callers by treating
 * the objects specially below at first use in stdio_init_once. */
static int stdio_ready = 0;
void klibk_stdio_init(void) {
  if (stdio_ready) return;
  stdio_ready = 1;
  _klibk_stdin_obj.kind = 0;
  _klibk_stdin_obj.ungetc_ch = -1;
  _klibk_stdout_obj.kind = 1;
  _klibk_stdout_obj.ungetc_ch = -1;
  _klibk_stderr_obj.kind = 1;
  _klibk_stderr_obj.ungetc_ch = -1;
}
