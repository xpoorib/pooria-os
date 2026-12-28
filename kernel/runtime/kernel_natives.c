/* POORIA OS kernel natives.
 *
 * This is the freestanding counterpart of the hosted natives.c: the
 * VM (vendored, unmodified) resolves every native by name through
 * native_find(), so this file defines the kernel's table.  Groups:
 *   prelude (print/input/...)   pure computation (math/strings/json)
 *   collections                 kernel time (PIT ticks)
 *   files over ramfs            Binary natives (separate file)
 *   environment/locks over ramfs tables
 *
 * Deliberately ABSENT (calling them raises the VM's "unknown native"
 * fault, exactly as a missing symbol does on the host build):
 *   tcp_*, http_request -- no network stack in this milestone.
 * Semantics and observable error messages mirror the hosted natives;
 * known intentional deviations (now_ms is uptime, mtimes are
 * synthetic, lock contention never waits) are listed in
 * docs/FREESTANDING_AUDIT.md.
 */
#include "vm.h"
#include "natives_internal.h"
#include "json.h"
#include "ramfs.h"
#include "kplatform.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>

static int arg_is(Value *args, int argc, int i, ObjKind k) {
  return argc > i && is_obj(args[i], k);
}
static void bad_arg(VM *vm, const char *fn, int i, const char *want) {
  vm_raise_msg(vm, "fault", "%s: argument %d must be %s", fn, i + 1, want);
}

/* ---- prelude ------------------------------------------------------------ */

static Value n_print(VM *vm, Value *args, int argc) {
  (void)argc;
  Buf b;
  buf_init(&b);
  value_to_text(vm, args[0], &b);
  fwrite(b.data ? b.data : "", 1, b.len, vm->out);
  fputc('\n', vm->out);
  fflush(vm->out);
  buf_free(&b);
  return val_nil();
}

static Value n_input(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "input", 0, "Text"); return val_nil(); }
  Str *prompt = (Str *)args[0].o;
  fwrite(prompt->bytes, 1, (size_t)prompt->len, vm->out);
  fflush(vm->out);
  Buf b;
  buf_init(&b);
  int c;
  int got = 0;
  while ((c = fgetc(vm->in)) != EOF) {
    got = 1;
    if (c == '\n') break;
    buf_putc(&b, (char)c);
  }
  if (!got && b.len == 0) {
    buf_free(&b);
    vm_raise_msg(vm, "io", "end of input");
    return val_nil();
  }
  if (b.len > 0 && b.data[b.len - 1] == '\r') b.len--, b.data[b.len] = 0;
  Str *s = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(s);
}

static Value n_len(VM *vm, Value *args, int argc) {
  (void)argc;
  Value v = args[0];
  if (is_obj(v, OBJ_STR)) return val_int(str_char_count((Str *)v.o));
  if (is_obj(v, OBJ_LIST)) return val_int(((List *)v.o)->len);
  if (is_obj(v, OBJ_MAP)) return val_int(((Map *)v.o)->len);
  bad_arg(vm, "len", 0, "Text, List or Map");
  return val_nil();
}

static Value n_type_of(VM *vm, Value *args, int argc) {
  (void)argc;
  return val_obj(str_new(vm, vm_type_name(vm, args[0]),
                         (int)strlen(vm_type_name(vm, args[0]))));
}

static Value n_to_text(VM *vm, Value *args, int argc) {
  (void)argc;
  Buf b;
  buf_init(&b);
  value_to_text(vm, args[0], &b);
  Str *s = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(s);
}

static Value n_to_int(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "to_int", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  char *end = NULL;
  long long v = strtoll(s->bytes, &end, 10);
  if (end == s->bytes || *end != 0) {
    vm_raise_msg(vm, "fault", "to_int: cannot parse \"%s\" as Int", s->bytes);
    return val_nil();
  }
  return val_int((int64_t)v);
}

static Value n_to_num(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "to_num", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  char *end = NULL;
  double v = strtod(s->bytes, &end);
  if (end == s->bytes || *end != 0) {
    vm_raise_msg(vm, "fault", "to_num: cannot parse \"%s\" as Num", s->bytes);
    return val_nil();
  }
  return val_num(v);
}

static Value n_assert(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_BOOL) {
    bad_arg(vm, "assert", 1, "Bool"); /* indices mirror hosted natives */
    return val_nil();
  }
  if (args[1].tag != VAL_OBJ || args[1].o->kind != OBJ_STR) {
    bad_arg(vm, "assert", 2, "Text");
    return val_nil();
  }
  if (!args[0].b) {
    Str *m = (Str *)args[1].o;
    vm_raise_msg(vm, "assertion", "assertion failed: %s", m->bytes);
    return val_nil();
  }
  return val_nil();
}

/* ---- expect_* (Conversion) ------------------------------------------------ */

static Value n_expect_int(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag == VAL_INT) return args[0];
  vm_raise_msg(vm, "fault", "expected Int, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}
static Value n_expect_num(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag == VAL_NUM) return args[0];
  if (args[0].tag == VAL_INT) return val_num((double)args[0].i);
  vm_raise_msg(vm, "fault", "expected Num, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}
static Value n_expect_text(VM *vm, Value *args, int argc) {
  (void)argc;
  if (arg_is(args, argc, 0, OBJ_STR)) return args[0];
  vm_raise_msg(vm, "fault", "expected Text, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}
static Value n_expect_bool(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag == VAL_BOOL) return args[0];
  vm_raise_msg(vm, "fault", "expected Bool, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}
static Value n_expect_list(VM *vm, Value *args, int argc) {
  (void)argc;
  if (arg_is(args, argc, 0, OBJ_LIST)) return args[0];
  vm_raise_msg(vm, "fault", "expected List, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}
static Value n_expect_map(VM *vm, Value *args, int argc) {
  (void)argc;
  if (arg_is(args, argc, 0, OBJ_MAP)) return args[0];
  vm_raise_msg(vm, "fault", "expected Map, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}
static Value n_expect_func(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag == VAL_OBJ &&
      (args[0].o->kind == OBJ_CLOSURE || args[0].o->kind == OBJ_NATIVE))
    return args[0];
  vm_raise_msg(vm, "fault", "expected Func, got %s", vm_type_name(vm, args[0]));
  return val_nil();
}

/* ---- math ------------------------------------------------------------------- */

#define MATH1(fn_name, c_fn) \
  static Value fn_name(VM *vm, Value *args, int argc) { \
    (void)vm; (void)argc; \
    if (args[0].tag != VAL_NUM) { bad_arg(vm, #c_fn, 0, "Num"); return val_nil(); } \
    return val_num(c_fn(args[0].n)); \
  }

MATH1(n_sqrt, sqrt)
MATH1(n_sin, sin)
MATH1(n_cos, cos)
MATH1(n_tan, tan)
MATH1(n_exp, exp)

static Value n_log(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM) { bad_arg(vm, "log", 0, "Num"); return val_nil(); }
  if (args[0].n <= 0) { vm_raise_msg(vm, "fault", "log: domain error"); return val_nil(); }
  return val_num(log(args[0].n));
}

static Value n_pow(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM || args[1].tag != VAL_NUM) {
    vm_raise_msg(vm, "fault", "pow: arguments must be Num");
    return val_nil();
  }
  return val_num(pow(args[0].n, args[1].n));
}

static Value n_atan2(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM || args[1].tag != VAL_NUM) {
    vm_raise_msg(vm, "fault", "atan2: arguments must be Num");
    return val_nil();
  }
  return val_num(atan2(args[0].n, args[1].n));
}

static Value n_abs_num(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM) { bad_arg(vm, "abs", 0, "Num"); return val_nil(); }
  return val_num(fabs(args[0].n));
}

static Value n_abs_int(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "iabs", 0, "Int"); return val_nil(); }
  if (args[0].i == INT64_MIN) { vm_raise_msg(vm, "fault", "iabs: integer overflow"); return val_nil(); }
  return val_int(args[0].i < 0 ? -args[0].i : args[0].i);
}

#define MATH_INT_FN(fnname, cfn, label) \
  static Value fnname(VM *vm, Value *args, int argc) { \
    (void)argc; \
    if (args[0].tag != VAL_NUM) { bad_arg(vm, label, 0, "Num"); return val_nil(); } \
    double f = cfn(args[0].n); \
    if (f < -9.2e18 || f > 9.2e18) { vm_raise_msg(vm, "fault", label ": out of Int range"); return val_nil(); } \
    if (isnan(f)) { vm_raise_msg(vm, "fault", label ": out of Int range"); return val_nil(); } \
    return val_int((int64_t)f); \
  }

MATH_INT_FN(n_floor, floor, "floor")
MATH_INT_FN(n_ceil, ceil, "ceil")
MATH_INT_FN(n_round, round, "round")
MATH_INT_FN(n_trunc, trunc, "trunc")

static Value n_min_num(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM || args[1].tag != VAL_NUM) {
    vm_raise_msg(vm, "fault", "min: arguments must be Num");
    return val_nil();
  }
  return val_num(args[0].n < args[1].n ? args[0].n : args[1].n);
}
static Value n_max_num(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM || args[1].tag != VAL_NUM) {
    vm_raise_msg(vm, "fault", "max: arguments must be Num");
    return val_nil();
  }
  return val_num(args[0].n > args[1].n ? args[0].n : args[1].n);
}

/* ---- strings ------------------------------------------------------------------ */

static Value n_str_length(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "str_length", 0, "Text"); return val_nil(); }
  return val_int(str_char_count((Str *)args[0].o));
}

static Value n_str_slice(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "str_slice", 0, "Text"); return val_nil(); }
  if (args[1].tag != VAL_INT || args[2].tag != VAL_INT) {
    bad_arg(vm, "str_slice", 1, "Int");
    return val_nil();
  }
  Str *s = (Str *)args[0].o;
  int count = str_char_count(s);
  int64_t from = args[1].i, to = args[2].i;
  if (from < 0) from = 0;
  if (to > count) to = count;
  if (to < from) to = from;
  int b0 = str_byte_index(s, (int)from);
  int b1 = str_byte_index(s, (int)to);
  return val_obj(str_new(vm, s->bytes + b0, b1 - b0));
}

static Value n_str_find(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "str_find", 0, "Text"); return val_nil();
  }
  Str *h = (Str *)args[0].o, *n = (Str *)args[1].o;
  if (n->len == 0) return val_int(0);
  for (int i = 0; i + n->len <= h->len; i++) {
    if (memcmp(h->bytes + i, n->bytes, (size_t)n->len) == 0) {
      int cp = 0;
      for (int j = 0; j < i; j++)
        if (((unsigned char)h->bytes[j] & 0xC0) != 0x80) cp++;
      return val_int(cp);
    }
  }
  return val_int(-1);
}

static Value n_str_replace(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR) ||
      !arg_is(args, argc, 2, OBJ_STR)) {
    bad_arg(vm, "str_replace", 0, "Text"); return val_nil();
  }
  Str *s = (Str *)args[0].o, *from = (Str *)args[1].o, *to = (Str *)args[2].o;
  Buf b;
  buf_init(&b);
  if (from->len == 0) {
    buf_write(&b, s->bytes, (size_t)s->len);
  } else {
    int i = 0;
    while (i < s->len) {
      if (i + from->len <= s->len && memcmp(s->bytes + i, from->bytes, (size_t)from->len) == 0) {
        buf_write(&b, to->bytes, (size_t)to->len);
        i += from->len;
      } else {
        buf_putc(&b, s->bytes[i]);
        i++;
      }
    }
  }
  Str *out = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(out);
}

static Value n_str_split(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "str_split", 0, "Text"); return val_nil();
  }
  Str *s = (Str *)args[0].o, *sep = (Str *)args[1].o;
  List *l = list_new(vm, 4);
  vm_push(vm, val_obj(l));
  if (sep->len == 0) {
    int i = 0;
    while (i < s->len) {
      int cl = 0;
      str_char_at(s, i, &cl);
      Str *piece = str_new(vm, s->bytes + i, cl);
      list_push_value(vm, l, val_obj(piece));
      i += cl;
    }
  } else {
    int start = 0, i = 0;
    while (i < s->len) {
      if (i + sep->len <= s->len && memcmp(s->bytes + i, sep->bytes, (size_t)sep->len) == 0) {
        Str *piece = str_new(vm, s->bytes + start, i - start);
        list_push_value(vm, l, val_obj(piece));
        i += sep->len;
        start = i;
      } else i++;
    }
    Str *piece = str_new(vm, s->bytes + start, s->len - start);
    list_push_value(vm, l, val_obj(piece));
  }
  vm_pop(vm);
  return val_obj(l);
}

static Value n_str_upper(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "str_upper", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  Buf b;
  buf_init(&b);
  for (int i = 0; i < s->len; i++) {
    char c = s->bytes[i];
    buf_putc(&b, (c >= 'a' && c <= 'z') ? (char)(c - 32) : c);
  }
  Str *out = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(out);
}

static Value n_str_lower(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "str_lower", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  Buf b;
  buf_init(&b);
  for (int i = 0; i < s->len; i++) {
    char c = s->bytes[i];
    buf_putc(&b, (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c);
  }
  Str *out = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(out);
}

static int k_is_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

static Value n_str_trim(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "str_trim", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  int a = 0, b = s->len;
  while (a < b && k_is_space(s->bytes[a])) a++;
  while (b > a && k_is_space(s->bytes[b - 1])) b--;
  return val_obj(str_new(vm, s->bytes + a, b - a));
}

static Value n_str_starts_with(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "str_starts_with", 0, "Text"); return val_nil();
  }
  Str *s = (Str *)args[0].o, *p = (Str *)args[1].o;
  return val_bool(p->len <= s->len && memcmp(s->bytes, p->bytes, (size_t)p->len) == 0);
}

static Value n_str_ends_with(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "str_ends_with", 0, "Text"); return val_nil();
  }
  Str *s = (Str *)args[0].o, *p = (Str *)args[1].o;
  return val_bool(p->len <= s->len &&
                  memcmp(s->bytes + s->len - p->len, p->bytes, (size_t)p->len) == 0);
}

static Value n_str_join(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "str_join", 0, "List"); return val_nil();
  }
  List *l = (List *)args[0].o;
  Str *sep = (Str *)args[1].o;
  Buf b;
  buf_init(&b);
  for (int i = 0; i < l->len; i++) {
    if (i > 0) buf_write(&b, sep->bytes, (size_t)sep->len);
    value_to_text(vm, l->items[i], &b);
  }
  Str *out = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(out);
}

static Value n_str_repeat(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || args[1].tag != VAL_INT) {
    bad_arg(vm, "str_repeat", 0, "Text"); return val_nil();
  }
  Str *s = (Str *)args[0].o;
  int64_t n = args[1].i;
  if (n < 0) { vm_raise_msg(vm, "fault", "str_repeat: count must be >= 0"); return val_nil(); }
  if (n > 10 * 1000 * 1000 || n * (int64_t)s->len > 100 * 1000 * 1000) {
    vm_raise_msg(vm, "fault", "str_repeat: result too large");
    return val_nil();
  }
  Buf b;
  buf_init(&b);
  for (int64_t i = 0; i < n; i++) buf_write(&b, s->bytes, (size_t)s->len);
  Str *out = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(out);
}

static Value n_chr(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "chr", 0, "Int"); return val_nil(); }
  int64_t cp = args[0].i;
  char buf[5];
  int n = 0;
  if (cp < 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
    vm_raise_msg(vm, "fault", "chr: %lld is not a valid code point", (long long)cp);
    return val_nil();
  }
  if (cp < 0x80) { buf[n++] = (char)cp; }
  else if (cp < 0x800) {
    buf[n++] = (char)(0xC0 | (cp >> 6));
    buf[n++] = (char)(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    buf[n++] = (char)(0xE0 | (cp >> 12));
    buf[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[n++] = (char)(0x80 | (cp & 0x3F));
  } else {
    buf[n++] = (char)(0xF0 | (cp >> 18));
    buf[n++] = (char)(0x80 | ((cp >> 12) & 0x3F));
    buf[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
    buf[n++] = (char)(0x80 | (cp & 0x3F));
  }
  return val_obj(str_new(vm, buf, n));
}

static Value n_ord(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "ord", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  if (s->len == 0) { vm_raise_msg(vm, "fault", "ord: empty Text"); return val_nil(); }
  unsigned char c = (unsigned char)s->bytes[0];
  int64_t cp;
  if (c < 0x80) cp = c;
  else if ((c & 0xE0) == 0xC0 && s->len >= 2)
    cp = ((c & 0x1F) << 6) | (s->bytes[1] & 0x3F);
  else if ((c & 0xF0) == 0xE0 && s->len >= 3)
    cp = ((c & 0x0F) << 12) | ((s->bytes[1] & 0x3F) << 6) | (s->bytes[2] & 0x3F);
  else if ((c & 0xF8) == 0xF0 && s->len >= 4)
    cp = ((c & 0x07) << 18) | ((s->bytes[1] & 0x3F) << 12) |
         ((s->bytes[2] & 0x3F) << 6) | (s->bytes[3] & 0x3F);
  else cp = c;
  return val_int(cp);
}

/* ---- collections ------------------------------------------------------------- */

static Value n_list_push(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST)) { bad_arg(vm, "list_push", 0, "List"); return val_nil(); }
  list_push_value(vm, (List *)args[0].o, args[1]);
  return args[0];
}

static Value n_list_pop(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST)) { bad_arg(vm, "list_pop", 0, "List"); return val_nil(); }
  List *l = (List *)args[0].o;
  if (l->len == 0) { vm_raise_msg(vm, "fault", "list_pop: list is empty"); return val_nil(); }
  return l->items[--l->len];
}

static Value n_list_insert(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST) || args[1].tag != VAL_INT) {
    bad_arg(vm, "list_insert", 0, "List"); return val_nil();
  }
  List *l = (List *)args[0].o;
  int64_t at = args[1].i;
  if (at < 0 || at > l->len) {
    vm_raise_msg(vm, "fault", "list_insert: index %lld out of bounds (length %d)",
                 (long long)at, l->len);
    return val_nil();
  }
  list_push_value(vm, l, val_nil());
  for (int64_t i = l->len - 1; i > at; i--) l->items[i] = l->items[i - 1];
  l->items[at] = args[2];
  return args[0];
}

static Value n_list_remove_at(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST) || args[1].tag != VAL_INT) {
    bad_arg(vm, "list_remove_at", 0, "List"); return val_nil();
  }
  List *l = (List *)args[0].o;
  int64_t at = args[1].i;
  if (at < 0 || at >= l->len) {
    vm_raise_msg(vm, "fault", "list_remove_at: index %lld out of bounds (length %d)",
                 (long long)at, l->len);
    return val_nil();
  }
  Value v = l->items[at];
  for (int64_t i = at; i < l->len - 1; i++) l->items[i] = l->items[i + 1];
  l->len--;
  return v;
}

static Value n_list_index_of(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST)) { bad_arg(vm, "list_index_of", 0, "List"); return val_nil(); }
  List *l = (List *)args[0].o;
  for (int i = 0; i < l->len; i++)
    if (value_eq(l->items[i], args[1])) return val_int(i);
  return val_int(-1);
}

static Value n_map_keys(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_MAP)) { bad_arg(vm, "map_keys", 0, "Map"); return val_nil(); }
  Map *m = (Map *)args[0].o;
  List *l = list_new(vm, m->len);
  int n = 0;
  for (int i = 0; i < m->cap; i++)
    if (m->state[i] == 1) l->items[n++] = m->keys[i];
  l->len = n;
  return val_obj(l);
}

static Value n_map_values(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_MAP)) { bad_arg(vm, "map_values", 0, "Map"); return val_nil(); }
  Map *m = (Map *)args[0].o;
  List *l = list_new(vm, m->len);
  int n = 0;
  for (int i = 0; i < m->cap; i++)
    if (m->state[i] == 1) l->items[n++] = m->vals[i];
  l->len = n;
  return val_obj(l);
}

static Value n_map_has(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_MAP)) { bad_arg(vm, "map_has", 0, "Map"); return val_nil(); }
  Value out;
  return val_bool(map_get((Map *)args[0].o, args[1], &out));
}

static Value n_map_remove(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_MAP)) { bad_arg(vm, "map_remove", 0, "Map"); return val_nil(); }
  return val_bool(map_delete((Map *)args[0].o, args[1]));
}

static Value n_cmp(VM *vm, Value *args, int argc) {
  (void)argc;
  Value a = args[0], b = args[1];
  int c = 0;
  if (a.tag == VAL_INT && b.tag == VAL_INT) c = a.i < b.i ? -1 : a.i > b.i ? 1 : 0;
  else if (a.tag == VAL_NUM && b.tag == VAL_NUM) c = a.n < b.n ? -1 : a.n > b.n ? 1 : 0;
  else if (a.tag == VAL_INT && b.tag == VAL_NUM) c = (double)a.i < b.n ? -1 : (double)a.i > b.n ? 1 : 0;
  else if (a.tag == VAL_NUM && b.tag == VAL_INT) c = a.n < (double)b.i ? -1 : a.n > (double)b.i ? 1 : 0;
  else if (is_obj(a, OBJ_STR) && is_obj(b, OBJ_STR)) {
    Str *x = (Str *)a.o, *y = (Str *)b.o;
    int n = x->len < y->len ? x->len : y->len;
    int r = memcmp(x->bytes, y->bytes, (size_t)n);
    c = r != 0 ? (r < 0 ? -1 : 1) : (x->len < y->len ? -1 : x->len > y->len ? 1 : 0);
  } else {
    vm_raise_msg(vm, "fault", "cmp: cannot compare %s and %s",
                 vm_type_name(vm, a), vm_type_name(vm, b));
    return val_nil();
  }
  return val_int(c);
}

static Value n_eq(VM *vm, Value *args, int argc) {
  (void)vm; (void)argc;
  return val_bool(value_eq(args[0], args[1]));
}

/* ---- IO / time --------------------------------------------------------------- */

static Value n_read_line(VM *vm, Value *args, int argc) {
  (void)args; (void)argc;
  Buf b;
  buf_init(&b);
  int c, got = 0;
  while ((c = fgetc(vm->in)) != EOF) {
    got = 1;
    if (c == '\n') break;
    buf_putc(&b, (char)c);
  }
  if (!got) {
    buf_free(&b);
    vm_raise_msg(vm, "io", "end of input");
    return val_nil();
  }
  if (b.len > 0 && b.data[b.len - 1] == '\r') b.len--, b.data[b.len] = 0;
  Str *s = str_new(vm, b.data ? b.data : "", (int)b.len);
  buf_free(&b);
  return val_obj(s);
}

static Value n_exit(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "exit", 0, "Int"); return val_nil(); }
  vm->exit_requested = 1;
  vm->exit_code = (int)args[0].i;
  fflush(vm->out);
  return val_nil();
}

static Value n_read_file(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "read_file", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  char *data = NULL;
  size_t len = 0;
  if (ramfs_read_file(path, &data, &len) != 0) {
    vm_raise_msg(vm, "io", "read_file: cannot read \"%s\"", path);
    return val_nil();
  }
  Str *s = str_new(vm, data, (int)len);
  free(data);
  return val_obj(s);
}

static Value n_write_file(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "write_file", 0, "Text"); return val_nil();
  }
  Str *p = (Str *)args[0].o, *d = (Str *)args[1].o;
  if (ramfs_write_file(p->bytes, d->bytes, (size_t)d->len, 0) != 0) {
    vm_raise_msg(vm, "io", "write_file: cannot write \"%s\"", p->bytes);
  }
  return val_nil();
}

static Value n_append_file(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR) || !arg_is(args, argc, 1, OBJ_STR)) {
    bad_arg(vm, "append_file", 0, "Text"); return val_nil();
  }
  Str *p = (Str *)args[0].o, *d = (Str *)args[1].o;
  if (ramfs_write_file(p->bytes, d->bytes, (size_t)d->len, 1) != 0) {
    vm_raise_msg(vm, "io", "append_file: cannot append \"%s\"", p->bytes);
  }
  return val_nil();
}

static Value n_fs_exists(VM *vm, Value *args, int argc) {
  (void)vm; (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_exists", 0, "Text"); return val_nil(); }
  return val_bool(ramfs_exists(((Str *)args[0].o)->bytes));
}

static Value n_fs_remove(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_remove", 0, "Text"); return val_nil(); }
  const char *p = ((Str *)args[0].o)->bytes;
  int rc = ramfs_remove(p);
  if (rc != 0 && ramfs_is_dir(p)) rc = ramfs_rmdir(p); /* remove(3) semantics */
  if (rc != 0) vm_raise_msg(vm, "io", "fs_remove: cannot remove \"%s\"", p);
  return val_nil();
}

static Value n_fs_mkdir(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_mkdir", 0, "Text"); return val_nil(); }
  const char *p = ((Str *)args[0].o)->bytes;
  int rc = ramfs_mkdir(p);
  if (rc != 0 && !(rc == RAMFS_EEXIST && ramfs_is_dir(p)))
    vm_raise_msg(vm, "io", "fs_mkdir: cannot create \"%s\"", p);
  return val_nil();
}

static Value n_fs_is_file(VM *vm, Value *args, int argc) {
  (void)vm; (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_is_file", 0, "Text"); return val_nil(); }
  return val_bool(ramfs_is_file(((Str *)args[0].o)->bytes));
}

static Value n_fs_is_dir(VM *vm, Value *args, int argc) {
  (void)vm; (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_is_dir", 0, "Text"); return val_nil(); }
  return val_bool(ramfs_is_dir(((Str *)args[0].o)->bytes));
}

static Value n_fs_list(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_list", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  char **names = NULL;
  int count = 0;
  if (ramfs_list(path, &names, &count) != 0) {
    vm_raise_msg(vm, "io", "fs_list: cannot open \"%s\"", path);
    return val_nil();
  }
  List *l = list_new(vm, count);
  vm_push(vm, val_obj(l));
  for (int i = 0; i < count; i++) {
    Str *s = str_new(vm, names[i], (int)strlen(names[i]));
    list_push_value(vm, l, val_obj(s));
  }
  vm_pop(vm);
  ramfs_free_names(names, count);
  return val_obj(l);
}

static Value n_now_ms(VM *vm, Value *args, int argc) {
  (void)vm; (void)args; (void)argc;
  /* Kernel deviation (documented): uptime ms since boot, not epoch. */
  return val_int((int64_t)kplat_uptime_ms());
}

static Value n_clock_s(VM *vm, Value *args, int argc) {
  (void)vm; (void)args; (void)argc;
  return val_num((double)kplat_uptime_ms() / 1000.0);
}

static Value n_sleep_ms(VM *vm, Value *args, int argc) {
  (void)vm; (void)argc;
  if (args[0].tag != VAL_INT || args[0].i < 0) {
    bad_arg(vm, "sleep_ms", 0, "Int >= 0");
    return val_nil();
  }
  int64_t remaining = args[0].i;
  while (remaining > 0) {
    uint32_t chunk = remaining > 0x3fffffffLL ? 0x3fffffffu : (uint32_t)remaining;
    kplat_sleep_ms(chunk);
    remaining -= chunk;
  }
  return val_nil();
}

static Value n_date_map(VM *vm, Value *args, int argc) {
  (void)args; (void)argc;
  struct kplat_date d;
  kplat_get_date(&d);
  Map *m = map_new(vm, 8);
  vm_push(vm, val_obj(m));
  struct { const char *k; int v; } fields[] = {
    {"year", d.year}, {"month", d.month}, {"day", d.day},
    {"hour", d.hour}, {"minute", d.minute}, {"second", d.second},
    {"weekday", d.weekday},
  };
  for (int i = 0; i < 7; i++) {
    Str *k = str_new(vm, fields[i].k, (int)strlen(fields[i].k));
    map_set(vm, m, val_obj(k), val_int(fields[i].v));
    if (vm->has_error) break;
  }
  vm_pop(vm);
  return val_obj(m);
}

/* ---- fs extras (kind "fs") ----------------------------------------------------- */

static void fs_fault(VM *vm, const char *what, const char *path, const char *detail) {
  if (detail && *detail)
    vm_raise_msg(vm, "fs", "%s '%s': %s", what, path ? path : "", detail);
  else
    vm_raise_msg(vm, "fs", "%s '%s'", what, path ? path : "");
}

static Value n_fs_size(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_size", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  long sz = ramfs_file_size(path);
  if (sz < 0) {
    if (!ramfs_exists(path)) fs_fault(vm, "cannot stat", path, "no such file");
    else fs_fault(vm, "cannot stat", path, "not a regular file");
    return val_nil();
  }
  return val_int(sz);
}

static Value n_fs_mtime(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_mtime", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  if (!ramfs_exists(path)) {
    fs_fault(vm, "cannot stat", path, "no such file");
    return val_nil();
  }
  /* Synthetic seconds (ramfs stamp / 1000); see audit deviations. */
  return val_int((int64_t)(ramfs_mtime_ms(path) / 1000u));
}

static Value n_fs_copy(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_copy", 0, "Text"); return val_nil(); }
  if (!arg_is(args, argc, 1, OBJ_STR)) { bad_arg(vm, "fs_copy", 1, "Text"); return val_nil(); }
  const char *from = ((Str *)args[0].o)->bytes;
  const char *to = ((Str *)args[1].o)->bytes;
  char *data = NULL; size_t len = 0;
  if (ramfs_read_file(from, &data, &len) != 0) {
    fs_fault(vm, "cannot copy", from, ramfs_is_dir(from) ? "cannot copy a directory" : "no such file");
    return val_nil();
  }
  int rc = ramfs_write_file(to, data, len, 0);
  free(data);
  if (rc != 0) { fs_fault(vm, "cannot copy", from, "cannot write destination"); return val_nil(); }
  return val_nil();
}

static Value n_fs_move(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_move", 0, "Text"); return val_nil(); }
  if (!arg_is(args, argc, 1, OBJ_STR)) { bad_arg(vm, "fs_move", 1, "Text"); return val_nil(); }
  const char *from = ((Str *)args[0].o)->bytes;
  const char *to = ((Str *)args[1].o)->bytes;
  char *data = NULL; size_t len = 0;
  if (ramfs_read_file(from, &data, &len) != 0) {
    fs_fault(vm, "cannot move", from, ramfs_is_dir(from) ? "cannot move a directory" : "no such file");
    return val_nil();
  }
  if (ramfs_write_file(to, data, len, 0) != 0) {
    free(data);
    fs_fault(vm, "cannot move", from, "cannot write destination");
    return val_nil();
  }
  free(data);
  ramfs_remove(from);
  return val_nil();
}

static Value n_fs_rmdir(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_rmdir", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  int rc = ramfs_rmdir(path);
  if (rc != 0) {
    const char *detail = rc == RAMFS_ENOENT ? "no such directory"
                       : rc == -39 ? "directory not empty"
                       : "not a directory";
    fs_fault(vm, "cannot remove directory", path, detail);
    return val_nil();
  }
  return val_nil();
}

static int remove_all_rec(const char *path) {
  if (ramfs_is_file(path)) return ramfs_remove(path);
  if (!ramfs_is_dir(path)) return RAMFS_ENOENT;
  char **names = NULL;
  int count = 0;
  if (ramfs_list(path, &names, &count) != 0) return RAMFS_ENOENT;
  for (int i = 0; i < count; i++) {
    char child[256];
    size_t pl = strlen(path), nl = strlen(names[i]);
    if (pl + 1 + nl >= sizeof child) continue;
    memcpy(child, path, pl);
    size_t at = pl;
    if (at == 0 || child[at - 1] != '/') child[at++] = '/';
    memcpy(child + at, names[i], nl + 1);
    remove_all_rec(child);
  }
  ramfs_free_names(names, count);
  if (strcmp(path, "/") != 0) return ramfs_rmdir(path);
  return 0;
}

static Value n_fs_remove_all(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_remove_all", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  if (!ramfs_exists(path)) {
    fs_fault(vm, "cannot remove", path, "no such file");
    return val_nil();
  }
  if (remove_all_rec(path) != 0) {
    fs_fault(vm, "cannot remove", path, "remove failed");
    return val_nil();
  }
  return val_nil();
}

static Value n_fs_join(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_join", 0, "Text"); return val_nil(); }
  if (!arg_is(args, argc, 1, OBJ_STR)) { bad_arg(vm, "fs_join", 1, "Text"); return val_nil(); }
  const char *a = ((Str *)args[0].o)->bytes;
  const char *b = ((Str *)args[1].o)->bytes;
  if (!*a) return val_obj(str_new(vm, b, (int)strlen(b)));
  if (!*b) return val_obj(str_new(vm, a, (int)strlen(a)));
  Buf buf;
  buf_init(&buf);
  buf_puts(&buf, a);
  size_t na = strlen(a);
  if (a[na - 1] != '/') buf_putc(&buf, '/');
  buf_puts(&buf, b);
  Str *s = str_new(vm, buf.data ? buf.data : "", (int)buf.len);
  buf_free(&buf);
  return val_obj(s);
}

static Value n_fs_normalize(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_normalize", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  if (!*path) return val_obj(str_new(vm, ".", 1));
  int absolute = (path[0] == '/');
  /* component stack of username-allocated strings */
  char *stack[32];
  int n = 0;
  const char *p = path;
  while (*p) {
    while (*p == '/') p++;
    if (!*p) break;
    const char *start = p;
    while (*p && *p != '/') p++;
    size_t len = (size_t)(p - start);
    if (len == 1 && start[0] == '.') continue;
    if (len == 2 && start[0] == '.' && start[1] == '.') {
      if (n > 0 && strcmp(stack[n - 1], "..") != 0) {
        free(stack[--n]);
      } else if (!absolute && n < 32) {
        stack[n++] = por_strdup("..");
      }
      continue;
    }
    if (n < 32) stack[n++] = por_strndup(start, len);
  }
  Buf buf;
  buf_init(&buf);
  if (absolute) buf_putc(&buf, '/');
  for (int i = 0; i < n; i++) {
    if (i > 0) buf_putc(&buf, '/');
    buf_puts(&buf, stack[i]);
    free(stack[i]);
  }
  if (buf.len == 0) buf_putc(&buf, '.');
  Str *s = str_new(vm, buf.data ? buf.data : "", (int)buf.len);
  buf_free(&buf);
  return val_obj(s);
}

static int temp_counter;
static Value n_fs_temp_file(VM *vm, Value *args, int argc) {
  (void)argc; (void)args;
  char path[64];
  snprintf(path, sizeof path, "/tmp/pooria-%d.tmp", temp_counter++);
  if (ramfs_write_file(path, "", 0, 0) != 0) {
    vm_raise_msg(vm, "fs", "cannot create temp file");
    return val_nil();
  }
  return val_obj(str_new(vm, path, (int)strlen(path)));
}

static Value n_fs_temp_dir(VM *vm, Value *args, int argc) {
  (void)argc; (void)args;
  char path[64];
  snprintf(path, sizeof path, "/tmp/pooria-dir-%d", temp_counter++);
  if (ramfs_mkdir(path) != 0 && !ramfs_is_dir(path)) {
    vm_raise_msg(vm, "fs", "cannot create temp directory");
    return val_nil();
  }
  return val_obj(str_new(vm, path, (int)strlen(path)));
}

static Value n_fs_cwd(VM *vm, Value *args, int argc) {
  (void)args; (void)argc;
  return val_obj(str_new(vm, "/", 1));
}

static Value n_fs_is_symlink(VM *vm, Value *args, int argc) {
  (void)vm; (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_is_symlink", 0, "Text"); return val_nil(); }
  return val_bool(0); /* ramfs has no symlinks */
}

/* kernel environment table (fs_env_*): process-wide, no inheritance */
#define ENV_MAX 32
static char *env_names[ENV_MAX];
static char *env_vals[ENV_MAX];
static int env_count;

static const char *env_find(const char *name) {
  for (int i = 0; i < env_count; i++)
    if (strcmp(env_names[i], name) == 0) return env_vals[i];
  return NULL;
}

static Value n_fs_env_get(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_env_get", 0, "Text"); return val_nil(); }
  const char *v = env_find(((Str *)args[0].o)->bytes);
  return val_obj(str_new(vm, v ? v : "", v ? (int)strlen(v) : 0));
}

static Value n_fs_env_set(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_env_set", 0, "Text"); return val_nil(); }
  if (!arg_is(args, argc, 1, OBJ_STR)) { bad_arg(vm, "fs_env_set", 1, "Text"); return val_nil(); }
  const char *name = ((Str *)args[0].o)->bytes;
  const char *val = ((Str *)args[1].o)->bytes;
  if (strchr(name, '=')) {
    /* hosted build passes "name=value" to putenv in that case; the
     * observable hosted behaviour via fs_env_get(name) would then be
     * empty.  Mirror it: no table entry is created. */
    return val_nil();
  }
  for (int i = 0; i < env_count; i++) {
    if (strcmp(env_names[i], name) == 0) {
      free(env_vals[i]);
      env_vals[i] = por_strdup(val);
      return val_nil();
    }
  }
  if (env_count >= ENV_MAX) {
    fs_fault(vm, "cannot set environment variable", name, "table full");
    return val_nil();
  }
  env_names[env_count] = por_strdup(name);
  env_vals[env_count] = por_strdup(val);
  env_count++;
  return val_nil();
}

/* advisory in-process locks: a locked path stays locked until unlock;
 * re-locking a path we hold returns true (matches Files.pooria docs);
 * contention never waits because the kernel is single-task
 * cooperative -- timeout_ms is accepted for API compatibility. */
#define LOCK_MAX 16
static char *lock_paths[LOCK_MAX];
static int lock_count;

static Value n_fs_lock(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_lock", 0, "Text"); return val_nil(); }
  if (args[1].tag != VAL_INT || args[1].i < 0) {
    bad_arg(vm, "fs_lock", 1, "Int >= 0"); return val_nil();
  }
  const char *path = ((Str *)args[0].o)->bytes;
  /* lock() creates the file if needed (documented hosted behaviour) */
  if (!ramfs_exists(path)) (void)ramfs_write_file(path, "", 0, 0);
  for (int i = 0; i < lock_count; i++)
    if (strcmp(lock_paths[i], path) == 0) return val_bool(1);
  if (lock_count >= LOCK_MAX) return val_bool(0);
  lock_paths[lock_count++] = por_strdup(path);
  return val_bool(1);
}

static Value n_fs_unlock(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "fs_unlock", 0, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  for (int i = 0; i < lock_count; i++) {
    if (strcmp(lock_paths[i], path) == 0) {
      free(lock_paths[i]);
      lock_paths[i] = lock_paths[--lock_count];
      return val_bool(1);
    }
  }
  return val_bool(0);
}

/* ---- JSON ---------------------------------------------------------------------- */

#define POR_JSON_MAX_DEPTH 64

static Value json_to_value(VM *vm, const Json *j, int depth) {
  if (depth > POR_JSON_MAX_DEPTH) return val_nil();
  switch (j->kind) {
    case JSON_NULL: return val_nil();
    case JSON_BOOL: return val_bool(j->u.b);
    case JSON_NUM: {
      double n = j->u.num;
      if (n == (double)(long long)n && n >= -9.0e15 && n <= 9.0e15)
        return val_int((long long)n);
      return val_num(n);
    }
    case JSON_STR: {
      const char *t = j->u.str ? j->u.str : "";
      return val_obj(str_new(vm, t, (int)strlen(t)));
    }
    case JSON_ARR: {
      List *l = list_new(vm, j->u.arr.len);
      vm_push(vm, val_obj(l));
      for (int i = 0; i < j->u.arr.len; i++) {
        Value v = json_to_value(vm, j->u.arr.items[i], depth + 1);
        vm_push(vm, v);
        list_push_value(vm, l, v);
        vm_pop(vm);
      }
      vm_pop(vm);
      return val_obj(l);
    }
    case JSON_OBJ: {
      Map *m = map_new(vm, j->u.obj.len);
      vm_push(vm, val_obj(m));
      for (int i = 0; i < j->u.obj.len; i++) {
        Value k = val_obj(str_new(vm, j->u.obj.keys[i], (int)strlen(j->u.obj.keys[i])));
        vm_push(vm, k);
        Value v = json_to_value(vm, j->u.obj.vals[i], depth + 1);
        vm_push(vm, v);
        map_set(vm, m, k, v);
        vm_pop(vm);
        vm_pop(vm);
      }
      vm_pop(vm);
      return val_obj(m);
    }
  }
  return val_nil();
}

static Json *value_to_json(VM *vm, Value v, int depth, int *ok) {
  if (depth > POR_JSON_MAX_DEPTH) { *ok = 0; return NULL; }
  switch (v.tag) {
    case VAL_NIL: return json_new(JSON_NULL);
    case VAL_BOOL: return json_bool(v.b);
    case VAL_INT: return json_num((double)v.i);
    case VAL_NUM: return json_num(v.n);
    case VAL_OBJ: break;
    default: *ok = 0; return NULL;
  }
  switch (v.o->kind) {
    case OBJ_STR:
      return json_str(((Str *)v.o)->bytes);
    case OBJ_LIST: {
      List *l = (List *)v.o;
      Json *arr = json_arr();
      for (int i = 0; i < l->len; i++) {
        Json *e = value_to_json(vm, l->items[i], depth + 1, ok);
        if (!*ok) { json_free(arr); return NULL; }
        json_arr_push(arr, e);
      }
      return arr;
    }
    case OBJ_MAP: {
      Map *m = (Map *)v.o;
      Json *o = json_obj();
      char kbuf[80];
      for (int i = 0; i < m->cap; i++) {
        if (m->state[i] != 1) continue;
        Value kv = m->keys[i];
        const char *k = NULL;
        switch (kv.tag) {
          case VAL_OBJ:
            if (kv.o->kind == OBJ_STR) k = ((Str *)kv.o)->bytes;
            break;
          case VAL_INT:
            snprintf(kbuf, sizeof kbuf, "%lld", (long long)kv.i);
            k = kbuf;
            break;
          case VAL_BOOL: k = kv.b ? "true" : "false"; break;
          case VAL_NIL: k = "null"; break;
          case VAL_NUM:
            if (kv.n == (double)(long long)kv.n && kv.n >= -9.0e15 && kv.n <= 9.0e15)
              snprintf(kbuf, sizeof kbuf, "%lld", (long long)kv.n);
            else
              snprintf(kbuf, sizeof kbuf, "%.17g", kv.n);
            k = kbuf;
            break;
          default: break;
        }
        if (!k) { json_free(o); *ok = 0; return NULL; }
        Json *e = value_to_json(vm, m->vals[i], depth + 1, ok);
        if (!*ok) { json_free(o); return NULL; }
        json_obj_set(o, k, e);
      }
      return o;
    }
    case OBJ_REC: {
      Rec *r = (Rec *)v.o;
      RecordDef *rd = &vm->im->records[r->rec_idx];
      Json *o = json_obj();
      for (int i = 0; i < rd->nfields; i++) {
        Json *e = value_to_json(vm, r->fields[i], depth + 1, ok);
        if (!*ok) { json_free(o); return NULL; }
        json_obj_set(o, rd->field_names[i], e);
      }
      return o;
    }
    default:
      *ok = 0;
      return NULL;
  }
}

static Value n_json_parse(VM *vm, Value *args, int argc) {
  if (!arg_is(args, argc, 0, OBJ_STR)) {
    bad_arg(vm, "JSON.parse", 0, "Text");
    return val_nil();
  }
  Str *s = (Str *)args[0].o;
  char err[160];
  Json *j = json_parse(s->bytes, (size_t)s->len, err, sizeof err);
  if (!j) {
    vm_raise_msg(vm, "json", "JSON.parse: %s", err);
    return val_nil();
  }
  Value v = json_to_value(vm, j, 0);
  json_free(j);
  return v;
}

static Value json_stringify_impl(VM *vm, Value *args, int pretty) {
  int ok = 1;
  Json *j = value_to_json(vm, args[0], 0, &ok);
  if (!ok || !j) {
    vm_raise_msg(vm, "json",
                 "JSON.stringify: value is not JSON-serializable "
                 "(function/error/module, or nested deeper than %d)",
                 POR_JSON_MAX_DEPTH);
    return val_nil();
  }
  char *text = json_dump(j, pretty);
  json_free(j);
  if (!text) {
    vm_raise_msg(vm, "json", "JSON.stringify: out of memory");
    return val_nil();
  }
  if (pretty) {
    size_t L = strlen(text);
    if (L > 0 && text[L - 1] == '\n') text[L - 1] = 0;
  }
  Value out = val_obj(str_new(vm, text, (int)strlen(text)));
  free(text);
  return out;
}

static Value n_json_stringify(VM *vm, Value *args, int argc) {
  (void)argc;
  return json_stringify_impl(vm, args, 0);
}

static Value n_json_stringify_pretty(VM *vm, Value *args, int argc) {
  (void)argc;
  return json_stringify_impl(vm, args, 1);
}

static Value n_json_valid(VM *vm, Value *args, int argc) {
  if (!arg_is(args, argc, 0, OBJ_STR)) {
    bad_arg(vm, "JSON.valid", 0, "Text");
    return val_nil();
  }
  Str *s = (Str *)args[0].o;
  char err[160];
  Json *j = json_parse(s->bytes, (size_t)s->len, err, sizeof err);
  if (!j) return val_bool(0);
  json_free(j);
  return val_bool(1);
}

/* ---- the kernel native table ---------------------------------------------------- */

static const NativeEntry TABLE[] = {
  /* prelude (required by vm_create fill_prelude) */
  {"print", n_print, 1},
  {"input", n_input, 1},
  {"len", n_len, 1},
  {"type_of", n_type_of, 1},
  {"to_text", n_to_text, 1},
  {"to_int", n_to_int, 1},
  {"to_num", n_to_num, 1},
  {"assert", n_assert, 2},
  /* conversion */
  {"expect_int", n_expect_int, 1}, {"expect_num", n_expect_num, 1},
  {"expect_text", n_expect_text, 1}, {"expect_bool", n_expect_bool, 1},
  {"expect_list", n_expect_list, 1}, {"expect_map", n_expect_map, 1},
  {"expect_func", n_expect_func, 1},
  /* json */
  {"json_parse", n_json_parse, 1}, {"json_stringify", n_json_stringify, 1},
  {"json_stringify_pretty", n_json_stringify_pretty, 1},
  {"json_valid", n_json_valid, 1},
  /* math */
  {"sqrt", n_sqrt, 1}, {"sin", n_sin, 1}, {"cos", n_cos, 1}, {"tan", n_tan, 1},
  {"exp", n_exp, 1}, {"log", n_log, 1}, {"pow", n_pow, 2}, {"atan2", n_atan2, 2},
  {"abs_num", n_abs_num, 1}, {"iabs", n_abs_int, 1},
  {"floor", n_floor, 1}, {"ceil", n_ceil, 1}, {"round", n_round, 1},
  {"trunc", n_trunc, 1}, {"min_num", n_min_num, 2}, {"max_num", n_max_num, 2},
  /* strings */
  {"str_length", n_str_length, 1}, {"str_slice", n_str_slice, 3},
  {"str_find", n_str_find, 2}, {"str_replace", n_str_replace, 3},
  {"str_split", n_str_split, 2}, {"str_upper", n_str_upper, 1},
  {"str_lower", n_str_lower, 1}, {"str_trim", n_str_trim, 1},
  {"str_starts_with", n_str_starts_with, 2}, {"str_ends_with", n_str_ends_with, 2},
  {"str_join", n_str_join, 2}, {"str_repeat", n_str_repeat, 2},
  {"chr", n_chr, 1}, {"ord", n_ord, 1},
  /* collections */
  {"list_push", n_list_push, 2}, {"list_pop", n_list_pop, 1},
  {"list_insert", n_list_insert, 3}, {"list_remove_at", n_list_remove_at, 2},
  {"list_index_of", n_list_index_of, 2},
  {"map_keys", n_map_keys, 1}, {"map_values", n_map_values, 1},
  {"map_has", n_map_has, 2}, {"map_remove", n_map_remove, 2},
  {"cmp", n_cmp, 2}, {"eq", n_eq, 2},
  /* io / files (ramfs) / time (PIT) */
  {"read_line", n_read_line, 0}, {"exit", n_exit, 1},
  {"read_file", n_read_file, 1}, {"write_file", n_write_file, 2},
  {"append_file", n_append_file, 2},
  {"fs_exists", n_fs_exists, 1}, {"fs_remove", n_fs_remove, 1},
  {"fs_mkdir", n_fs_mkdir, 1}, {"fs_is_file", n_fs_is_file, 1},
  {"fs_is_dir", n_fs_is_dir, 1}, {"fs_list", n_fs_list, 1},
  {"fs_size", n_fs_size, 1}, {"fs_mtime", n_fs_mtime, 1},
  {"fs_copy", n_fs_copy, 2}, {"fs_move", n_fs_move, 2},
  {"fs_rmdir", n_fs_rmdir, 1}, {"fs_remove_all", n_fs_remove_all, 1},
  {"fs_join", n_fs_join, 2}, {"fs_normalize", n_fs_normalize, 1},
  {"fs_temp_file", n_fs_temp_file, 0}, {"fs_temp_dir", n_fs_temp_dir, 0},
  {"fs_cwd", n_fs_cwd, 0}, {"fs_is_symlink", n_fs_is_symlink, 1},
  {"fs_env_get", n_fs_env_get, 1}, {"fs_env_set", n_fs_env_set, 2},
  {"fs_lock", n_fs_lock, 2}, {"fs_unlock", n_fs_unlock, 1},
  {"now_ms", n_now_ms, 0}, {"clock_s", n_clock_s, 0},
  {"sleep_ms", n_sleep_ms, 1}, {"date_map", n_date_map, 0},
  /* binary I/O (kernel_natives_bin.c) */
  {"bin_open", kn_bin_open, 2}, {"bin_close", kn_bin_close, 1},
  {"bin_size", kn_bin_size, 1}, {"bin_tell", kn_bin_tell, 1},
  {"bin_seek", kn_bin_seek, 3}, {"bin_read", kn_bin_read, 2},
  {"bin_read_at", kn_bin_read_at, 3}, {"bin_write", kn_bin_write, 2},
  {"bin_write_at", kn_bin_write_at, 3}, {"bin_truncate", kn_bin_truncate, 2},
  {"bin_flush", kn_bin_flush, 1}, {"bin_sync", kn_bin_sync, 1},
  {"bin_encode_int", kn_bin_encode_int, 4}, {"bin_decode_int", kn_bin_decode_int, 5},
  {"bin_encode_float", kn_bin_encode_float, 3}, {"bin_decode_float", kn_bin_decode_float, 4},
  {"bin_crc32", kn_bin_crc32, 1}, {"bin_str_bytes", kn_bin_str_bytes, 1},
  {"bin_bytes_str", kn_bin_bytes_str, 1}, {"bin_to_hex", kn_bin_to_hex, 1},
  {"bin_from_hex", kn_bin_from_hex, 1},
  {"bin_zeros", kn_bin_zeros, 1}, {"bin_slice", kn_bin_slice, 3},
  {"bin_concat", kn_bin_concat, 2}, {"bin_append", kn_bin_append, 2},
  {"bin_copy", kn_bin_copy, 1}, {"bin_equal", kn_bin_equal, 2},
  {"bin_compare", kn_bin_compare, 2},
  {"b64_encode", kn_b64_encode, 1}, {"b64_decode", kn_b64_decode, 1},
  /* deliberately absent: tcp_*, http_request (no network stack) */
  {NULL, NULL, 0}
};

const NativeEntry *native_find(const char *name) {
  for (int i = 0; TABLE[i].name; i++)
    if (strcmp(TABLE[i].name, name) == 0) return &TABLE[i];
  return NULL;
}

const NativeEntry *native_table(int *count) {
  int n = 0;
  while (TABLE[n].name) n++;
  if (count) *count = n;
  return TABLE;
}
