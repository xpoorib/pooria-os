/* Freestanding <stdio.h> subset for POORIA OS ("klibk").
 *
 * FILE is an opaque-ish handle: the three standard streams are backed
 * by the kernel console (stdin = keyboard/serial input queue,
 * stdout/stderr = VGA+serial).  tmpfile() returns an in-memory file,
 * which is what the vendored JSON writer (json.c) needs.  fopen() of
 * host paths is deliberately unsupported and returns NULL: files in
 * POORIA OS go through the kernel ramfs natives, not stdio.
 */
#ifndef KLIBK_STDIO_H
#define KLIBK_STDIO_H

#include <stddef.h>
#include <stdarg.h>

#define EOF (-1)
#define BUFSIZ 1024
#define FILENAME_MAX 256
#define L_tmpnam 256

#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

struct FILE {
  int kind; /* 0=stdin 1=console-out (stdout/stderr) 2=memory (tmpfile) */
  int is_input;
  int eof_flag;
  int err_flag;
  int ungetc_ch; /* -1 = none, else pushed-back byte */
  unsigned char *mem;
  size_t mem_len, mem_cap, mem_pos;
};
typedef struct FILE FILE;

extern struct FILE _klibk_stdin_obj;
extern struct FILE _klibk_stdout_obj;
extern struct FILE _klibk_stderr_obj;
#define stdin (&_klibk_stdin_obj)
#define stdout (&_klibk_stdout_obj)
#define stderr (&_klibk_stderr_obj)

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);
size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
int fputc(int c, FILE *stream);
int fgetc(FILE *stream);
int putchar(int c);
int getchar(void);
int fputs(const char *s, FILE *stream);
int puts(const char *s);
char *fgets(char *s, int n, FILE *stream);
int ungetc(int c, FILE *stream);

int fprintf(FILE *stream, const char *fmt, ...);
int printf(const char *fmt, ...);
int sprintf(char *str, const char *fmt, ...);
int snprintf(char *str, size_t size, const char *fmt, ...);
int vsnprintf(char *str, size_t size, const char *fmt, va_list ap);
int vsprintf(char *str, const char *fmt, va_list ap);
int vfprintf(FILE *stream, const char *fmt, va_list ap);

int fflush(FILE *stream);
int fclose(FILE *stream);
int feof(FILE *stream);
int ferror(FILE *stream);
void clearerr(FILE *stream);
long ftell(FILE *stream);
int fseek(FILE *stream, long offset, int whence);
void rewind(FILE *stream);
FILE *tmpfile(void);
FILE *fopen(const char *pathname, const char *mode);
int fileno(FILE *stream);
void perror(const char *s);
/* One-time sentinel fixup for the static stream objects (klibk). */
void klibk_stdio_init(void);

#endif
