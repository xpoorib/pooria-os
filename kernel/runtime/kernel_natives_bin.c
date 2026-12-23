/* Kernel Binary natives: pure byte-buffer operations plus binary
 * file handles backed by ramfs (whole-file sync on writes -- stronger
 * visibility than the hosted stdio buffering, never weaker).
 * Semantics and error messages mirror the hosted natives in
 * pooria-language src/natives.c (Binary section) where observable. */
#include "vm.h"
#include "natives_internal.h"
#include "ramfs.h"
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#define BIN_MAX_ELEMS (16 * 1024 * 1024)
#define BIN_MAX_READ (4 * 1024 * 1024)
#define BIN_MAX_WRITE (64 * 1024 * 1024)

static int arg_is(Value *args, int argc, int i, ObjKind k) {
  return argc > i && is_obj(args[i], k);
}
static void bad_arg(VM *vm, const char *fn, int i, const char *want) {
  vm_raise_msg(vm, "fault", "%s: argument %d must be %s", fn, i + 1, want);
}

static int bin_list_bytes(VM *vm, const char *fn, int idx, Value v,
                          unsigned char **out, size_t *n) {
  if (!is_obj(v, OBJ_LIST)) { bad_arg(vm, fn, idx, "List[Int]"); return 0; }
  List *l = (List *)v.o;
  if (l->len > BIN_MAX_WRITE) {
    vm_raise_msg(vm, "fault", "%s: too many bytes (max %d)", fn, BIN_MAX_WRITE);
    return 0;
  }
  size_t count = (size_t)l->len;
  unsigned char *buf = (unsigned char *)malloc(count ? count : 1);
  if (!buf) { vm_raise_msg(vm, "fault", "%s: out of memory", fn); return 0; }
  for (int i = 0; i < l->len; i++) {
    Value e = l->items[i];
    if (e.tag != VAL_INT || e.i < 0 || e.i > 255) {
      vm_raise_msg(vm, "fault", "%s: element %d must be a byte 0..255", fn, i);
      free(buf);
      return 0;
    }
    buf[i] = (unsigned char)e.i;
  }
  *out = buf;
  *n = count;
  return 1;
}

static Value bin_bytes_list(VM *vm, const unsigned char *b, size_t n) {
  List *l = list_new(vm, n ? (int)n : 0);
  vm_push(vm, val_obj(l));
  for (size_t i = 0; i < n; i++) list_push_value(vm, l, val_int(b ? b[i] : 0));
  vm_pop(vm);
  return val_obj(l);
}

/* ---- pure buffers ------------------------------------------------------- */

Value kn_bin_zeros(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT || args[0].i < 0 || args[0].i > BIN_MAX_ELEMS) {
    vm_raise_msg(vm, "fault", "bin_zeros: length must be 0..%d", BIN_MAX_ELEMS);
    return val_nil();
  }
  return bin_bytes_list(vm, NULL, (size_t)args[0].i);
}

Value kn_bin_slice(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_slice", 0, args[0], &buf, &n)) return val_nil();
  if (args[1].tag != VAL_INT || args[1].i < 0) { free(buf); bad_arg(vm, "bin_slice", 1, "Int"); return val_nil(); }
  if (args[2].tag != VAL_INT || args[2].i < 0 || args[2].i > BIN_MAX_ELEMS) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_slice: count must be 0..%d", BIN_MAX_ELEMS);
    return val_nil();
  }
  size_t at = (size_t)args[1].i, cnt = (size_t)args[2].i;
  if (at > n || cnt > n - at) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_slice: range [%zu, %zu) exceeds length %zu", at, at + cnt, n);
    return val_nil();
  }
  Value out = bin_bytes_list(vm, buf + at, cnt);
  free(buf);
  return out;
}

Value kn_bin_concat(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *a = NULL; size_t na = 0;
  if (!bin_list_bytes(vm, "bin_concat", 0, args[0], &a, &na)) return val_nil();
  unsigned char *b = NULL; size_t nb = 0;
  if (!bin_list_bytes(vm, "bin_concat", 1, args[1], &b, &nb)) { free(a); return val_nil(); }
  if (na + nb > BIN_MAX_ELEMS) {
    free(a); free(b);
    vm_raise_msg(vm, "fault", "bin_concat: result would exceed %d bytes", BIN_MAX_ELEMS);
    return val_nil();
  }
  unsigned char *m = (unsigned char *)malloc(na + nb ? na + nb : 1);
  if (!m) { free(a); free(b); vm_raise_msg(vm, "fault", "bin_concat: out of memory"); return val_nil(); }
  if (na) memcpy(m, a, na);
  if (nb) memcpy(m + na, b, nb);
  Value out = bin_bytes_list(vm, m, na + nb);
  free(a); free(b); free(m);
  return out;
}

Value kn_bin_append(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_LIST)) { bad_arg(vm, "bin_append", 0, "List[Int]"); return val_nil(); }
  List *l = (List *)args[0].o;
  if (args[1].tag != VAL_INT || args[1].i < 0 || args[1].i > 255) {
    vm_raise_msg(vm, "fault", "bin_append: byte must be 0..255");
    return val_nil();
  }
  if (l->len >= BIN_MAX_ELEMS) {
    vm_raise_msg(vm, "fault", "bin_append: buffer at %d-byte capacity limit", BIN_MAX_ELEMS);
    return val_nil();
  }
  for (int i = 0; i < l->len; i++) {
    Value e = l->items[i];
    if (e.tag != VAL_INT || e.i < 0 || e.i > 255) {
      vm_raise_msg(vm, "fault", "bin_append: element %d is not a byte 0..255", i);
      return val_nil();
    }
  }
  vm_push(vm, args[0]);
  list_push_value(vm, l, val_int(args[1].i));
  vm_pop(vm);
  return args[0];
}

Value kn_bin_copy(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_copy", 0, args[0], &buf, &n)) return val_nil();
  Value out = bin_bytes_list(vm, buf, n);
  free(buf);
  return out;
}

Value kn_bin_equal(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *a = NULL; size_t na = 0;
  if (!bin_list_bytes(vm, "bin_equal", 0, args[0], &a, &na)) return val_nil();
  unsigned char *b = NULL; size_t nb = 0;
  if (!bin_list_bytes(vm, "bin_equal", 1, args[1], &b, &nb)) { free(a); return val_nil(); }
  int eq = (na == nb) && (na == 0 || memcmp(a, b, na) == 0);
  free(a); free(b);
  return val_bool(eq);
}

Value kn_bin_compare(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *a = NULL; size_t na = 0;
  if (!bin_list_bytes(vm, "bin_compare", 0, args[0], &a, &na)) return val_nil();
  unsigned char *b = NULL; size_t nb = 0;
  if (!bin_list_bytes(vm, "bin_compare", 1, args[1], &b, &nb)) { free(a); return val_nil(); }
  size_t m = na < nb ? na : nb;
  int r = m ? memcmp(a, b, m) : 0;
  if (r == 0) r = (na > nb) - (na < nb);
  free(a); free(b);
  return val_int(r < 0 ? -1 : (r > 0 ? 1 : 0));
}

/* ---- encode/decode ------------------------------------------------------- */

Value kn_bin_encode_int(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_encode_int", 0, "Int"); return val_nil(); }
  if (args[1].tag != VAL_INT || (args[1].i != 1 && args[1].i != 2 && args[1].i != 4 && args[1].i != 8)) {
    vm_raise_msg(vm, "fault", "bin_encode_int: width must be 1, 2, 4 or 8");
    return val_nil();
  }
  if (args[2].tag != VAL_BOOL) { bad_arg(vm, "bin_encode_int", 2, "Bool"); return val_nil(); }
  if (args[3].tag != VAL_BOOL) { bad_arg(vm, "bin_encode_int", 3, "Bool"); return val_nil(); }
  int width = (int)args[1].i;
  int is_signed = args[2].b;
  int little = args[3].b;
  int64_t v = args[0].i;
  if (!is_signed) {
    if (v < 0) {
      vm_raise_msg(vm, "fault", "bin_encode_int: unsigned value must be >= 0");
      return val_nil();
    }
    if (width < 8 && (uint64_t)v >= (1ULL << (width * 8))) {
      vm_raise_msg(vm, "fault", "bin_encode_int: value %lld does not fit in %d unsigned byte(s)",
                   (long long)v, width);
      return val_nil();
    }
  } else {
    if (width < 8) {
      int64_t lim = (int64_t)1 << (width * 8 - 1);
      if (v < -lim || v >= lim) {
        vm_raise_msg(vm, "fault", "bin_encode_int: value %lld does not fit in %d signed byte(s)",
                     (long long)v, width);
        return val_nil();
      }
    }
  }
  uint64_t u = (uint64_t)v;
  unsigned char b[8];
  for (int i = 0; i < width; i++) b[i] = (unsigned char)((u >> (8 * i)) & 0xFFu);
  if (!little)
    for (int i = 0; i < width / 2; i++) {
      unsigned char t = b[i]; b[i] = b[width - 1 - i]; b[width - 1 - i] = t;
    }
  return bin_bytes_list(vm, b, (size_t)width);
}

Value kn_bin_decode_int(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_decode_int", 0, args[0], &buf, &n)) return val_nil();
  if (args[1].tag != VAL_INT || args[1].i < 0) { free(buf); bad_arg(vm, "bin_decode_int", 1, "Int"); return val_nil(); }
  if (args[2].tag != VAL_INT || (args[2].i != 1 && args[2].i != 2 && args[2].i != 4 && args[2].i != 8)) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_decode_int: width must be 1, 2, 4 or 8");
    return val_nil();
  }
  if (args[3].tag != VAL_BOOL) { free(buf); bad_arg(vm, "bin_decode_int", 3, "Bool"); return val_nil(); }
  if (args[4].tag != VAL_BOOL) { free(buf); bad_arg(vm, "bin_decode_int", 4, "Bool"); return val_nil(); }
  int width = (int)args[2].i;
  int is_signed = args[3].b;
  int little = args[4].b;
  size_t off = (size_t)args[1].i;
  if (off + (size_t)width > n) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_decode_int: need %d byte(s) at offset %lld, have %zu",
                 width, (long long)args[1].i, n - (off > n ? n : off));
    return val_nil();
  }
  const unsigned char *p = buf + off;
  uint64_t u = 0;
  for (int i = 0; i < width; i++) {
    unsigned char byte = little ? p[i] : p[width - 1 - i];
    u |= (uint64_t)byte << (8 * i);
  }
  free(buf);
  if (is_signed && width < 8) {
    int bits = 8 * width;
    if (u & (1ULL << (bits - 1))) u |= ~0ULL << bits;
    return val_int((int64_t)u);
  }
  if (!is_signed && u > (uint64_t)INT64_MAX) {
    vm_raise_msg(vm, "fault", "bin_decode_int: value does not fit in Int");
    return val_nil();
  }
  return val_int((int64_t)u);
}

Value kn_bin_encode_float(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_NUM && args[0].tag != VAL_INT) { bad_arg(vm, "bin_encode_float", 0, "Num"); return val_nil(); }
  if (args[1].tag != VAL_INT || (args[1].i != 4 && args[1].i != 8)) {
    vm_raise_msg(vm, "fault", "bin_encode_float: width must be 4 or 8");
    return val_nil();
  }
  if (args[2].tag != VAL_BOOL) { bad_arg(vm, "bin_encode_float", 2, "Bool"); return val_nil(); }
  double d = args[0].tag == VAL_NUM ? args[0].n : (double)args[0].i;
  int width = (int)args[1].i;
  int little = args[2].b;
  unsigned char b[8];
  if (width == 4) {
    float f = (float)d;
    uint32_t bits;
    memcpy(&bits, &f, 4);
    for (int i = 0; i < 4; i++) b[i] = (unsigned char)((bits >> (8 * i)) & 0xFFu);
    if (!little) { unsigned char t; t=b[0]; b[0]=b[3]; b[3]=t; t=b[1]; b[1]=b[2]; b[2]=t; }
  } else {
    uint64_t bits;
    memcpy(&bits, &d, 8);
    for (int i = 0; i < 8; i++) b[i] = (unsigned char)((bits >> (8 * i)) & 0xFFu);
    if (!little)
      for (int i = 0; i < 4; i++) { unsigned char t = b[i]; b[i] = b[7 - i]; b[7 - i] = t; }
  }
  return bin_bytes_list(vm, b, (size_t)width);
}

Value kn_bin_decode_float(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_decode_float", 0, args[0], &buf, &n)) return val_nil();
  if (args[1].tag != VAL_INT || args[1].i < 0) { free(buf); bad_arg(vm, "bin_decode_float", 1, "Int"); return val_nil(); }
  if (args[2].tag != VAL_INT || (args[2].i != 4 && args[2].i != 8)) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_decode_float: width must be 4 or 8");
    return val_nil();
  }
  if (args[3].tag != VAL_BOOL) { free(buf); bad_arg(vm, "bin_decode_float", 3, "Bool"); return val_nil(); }
  int width = (int)args[2].i;
  int little = args[3].b;
  size_t off = (size_t)args[1].i;
  if (off + (size_t)width > n) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_decode_float: need %d byte(s) at offset, have %zu", width, n);
    return val_nil();
  }
  const unsigned char *p = buf + off;
  double d;
  if (width == 4) {
    uint32_t bits = 0;
    for (int i = 0; i < 4; i++) {
      unsigned char byte = little ? p[i] : p[3 - i];
      bits |= (uint32_t)byte << (8 * i);
    }
    float f;
    memcpy(&f, &bits, 4);
    d = (double)f;
  } else {
    uint64_t bits = 0;
    for (int i = 0; i < 8; i++) {
      unsigned char byte = little ? p[i] : p[7 - i];
      bits |= (uint64_t)byte << (8 * i);
    }
    memcpy(&d, &bits, 8);
  }
  free(buf);
  return val_num(d);
}

Value kn_bin_crc32(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_crc32", 0, args[0], &buf, &n)) return val_nil();
  uint32_t c = por_crc32(buf, n);
  free(buf);
  return val_int((int64_t)c);
}

Value kn_bin_str_bytes(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "bin_str_bytes", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  return bin_bytes_list(vm, (const unsigned char *)s->bytes, (size_t)s->len);
}

static int utf8_valid(const unsigned char *s, size_t n, size_t *bad_at) {
  size_t i = 0;
  while (i < n) {
    unsigned char c = s[i];
    if (c < 0x80) { i++; continue; }
    int extra;
    uint32_t cp;
    uint32_t min_cp;
    if ((c & 0xE0) == 0xC0) { extra = 1; cp = c & 0x1F; min_cp = 0x80; }
    else if ((c & 0xF0) == 0xE0) { extra = 2; cp = c & 0x0F; min_cp = 0x800; }
    else if ((c & 0xF8) == 0xF0) { extra = 3; cp = c & 0x07; min_cp = 0x10000; }
    else { *bad_at = i; return 0; }
    if (i + (size_t)extra >= n + 1 || i + (size_t)extra > n - 1) { *bad_at = i; return 0; }
    for (int j = 1; j <= extra; j++) {
      unsigned char cc = s[i + j];
      if ((cc & 0xC0) != 0x80) { *bad_at = i + (size_t)j; return 0; }
      cp = (cp << 6) | (cc & 0x3F);
    }
    if (cp < min_cp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
      *bad_at = i; return 0;
    }
    i += (size_t)extra + 1;
  }
  return 1;
}

Value kn_bin_bytes_str(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_bytes_str", 0, args[0], &buf, &n)) return val_nil();
  size_t bad = 0;
  if (!utf8_valid(buf, n, &bad)) {
    free(buf);
    vm_raise_msg(vm, "fault", "bin_bytes_str: invalid UTF-8 at byte %zu", bad);
    return val_nil();
  }
  Str *s = str_new(vm, (const char *)buf, (int)n);
  free(buf);
  return val_obj(s);
}

Value kn_bin_to_hex(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_to_hex", 0, args[0], &buf, &n)) return val_nil();
  if (n > (size_t)INT32_MAX / 2) { free(buf); vm_raise_msg(vm, "fault", "bin_to_hex: out of memory"); return val_nil(); }
  char *out = (char *)malloc(n * 2 + 1);
  if (!out) { free(buf); vm_raise_msg(vm, "fault", "bin_to_hex: out of memory"); return val_nil(); }
  static const char hexd[] = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) out[2 * i] = hexd[buf[i] >> 4], out[2 * i + 1] = hexd[buf[i] & 15];
  free(buf);
  Str *s = str_new(vm, out, (int)(n * 2));
  free(out);
  return val_obj(s);
}

Value kn_bin_from_hex(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "bin_from_hex", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  if (s->len % 2 != 0) {
    vm_raise_msg(vm, "fault", "bin_from_hex: odd-length hex string");
    return val_nil();
  }
  size_t n = (size_t)s->len / 2;
  unsigned char *buf = (unsigned char *)malloc(n ? n : 1);
  if (!buf) { vm_raise_msg(vm, "fault", "bin_from_hex: out of memory"); return val_nil(); }
  for (size_t i = 0; i < n; i++) {
    int hi = -1, lo = -1;
    unsigned char a = (unsigned char)s->bytes[2 * i];
    unsigned char b = (unsigned char)s->bytes[2 * i + 1];
    if (a >= '0' && a <= '9') hi = a - '0';
    else if (a >= 'a' && a <= 'f') hi = a - 'a' + 10;
    else if (a >= 'A' && a <= 'F') hi = a - 'A' + 10;
    if (b >= '0' && b <= '9') lo = b - '0';
    else if (b >= 'a' && b <= 'f') lo = b - 'a' + 10;
    else if (b >= 'A' && b <= 'F') lo = b - 'A' + 10;
    if (hi < 0 || lo < 0) {
      free(buf);
      vm_raise_msg(vm, "fault", "bin_from_hex: invalid hex digit at position %zu", 2 * i);
      return val_nil();
    }
    buf[i] = (unsigned char)((hi << 4) | lo);
  }
  Value out = bin_bytes_list(vm, buf, n);
  free(buf);
  return out;
}

/* ---- base64 (RFC 4648, strict) ------------------------------------------ */

static const char b64_alpha[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static int b64_val(int c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+') return 62;
  if (c == '/') return 63;
  return -1;
}

Value kn_b64_encode(VM *vm, Value *args, int argc) {
  (void)argc;
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "b64_encode", 0, args[0], &buf, &n)) return val_nil();
  size_t outn = ((n + 2) / 3) * 4;
  char *out = (char *)malloc(outn + 1);
  if (!out) { free(buf); vm_raise_msg(vm, "fault", "b64_encode: out of memory"); return val_nil(); }
  size_t oi = 0;
  for (size_t i = 0; i < n; i += 3) {
    size_t rem = n - i;
    uint32_t triple = (uint32_t)buf[i] << 16;
    if (rem > 1) triple |= (uint32_t)buf[i + 1] << 8;
    if (rem > 2) triple |= buf[i + 2];
    out[oi++] = b64_alpha[(triple >> 18) & 63];
    out[oi++] = b64_alpha[(triple >> 12) & 63];
    out[oi++] = rem > 1 ? b64_alpha[(triple >> 6) & 63] : '=';
    out[oi++] = rem > 2 ? b64_alpha[triple & 63] : '=';
  }
  free(buf);
  Str *s = str_new(vm, out, (int)outn);
  free(out);
  return val_obj(s);
}

Value kn_b64_decode(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "b64_decode", 0, "Text"); return val_nil(); }
  Str *s = (Str *)args[0].o;
  size_t n = (size_t)s->len;
  const char *err = NULL;
  if (n % 4 != 0) err = "b64_decode: invalid length";
  size_t pad = 0;
  if (!err && n >= 1 && s->bytes[n - 1] == '=') pad++;
  if (!err && n >= 2 && s->bytes[n - 2] == '=') pad++;
  for (size_t i = 0; !err && i + pad < n; i++)
    if (b64_val((unsigned char)s->bytes[i]) < 0) err = "b64_decode: invalid character";
  if (!err) {
    /* canonical trailing bits must be zero */
    if (pad == 2 && n >= 2) {
      int v = b64_val((unsigned char)s->bytes[n - 3]);
      if (v < 0 || (v & 0x0F) != 0) err = "b64_decode: non-canonical trailing bits";
    } else if (pad == 1 && n >= 2) {
      int v = b64_val((unsigned char)s->bytes[n - 2]);
      if (v < 0 || (v & 0x03) != 0) err = "b64_decode: non-canonical trailing bits";
    }
  }
  if (err) { vm_raise_msg(vm, "fault", "%s", err); return val_nil(); }
  size_t outn = (n / 4) * 3 - pad;
  unsigned char *buf = (unsigned char *)malloc(outn ? outn : 1);
  if (!buf) { vm_raise_msg(vm, "fault", "b64_decode: out of memory"); return val_nil(); }
  size_t oi = 0;
  for (size_t i = 0; i < n; i += 4) {
    int v0 = b64_val((unsigned char)s->bytes[i]);
    int v1 = b64_val((unsigned char)s->bytes[i + 1]);
    int v2 = s->bytes[i + 2] == '=' ? 0 : b64_val((unsigned char)s->bytes[i + 2]);
    int v3 = s->bytes[i + 3] == '=' ? 0 : b64_val((unsigned char)s->bytes[i + 3]);
    uint32_t triple = ((uint32_t)v0 << 18) | ((uint32_t)v1 << 12) |
                      ((uint32_t)v2 << 6) | (uint32_t)v3;
    if (oi < outn) buf[oi++] = (unsigned char)(triple >> 16);
    if (oi < outn) buf[oi++] = (unsigned char)(triple >> 8);
    if (oi < outn) buf[oi++] = (unsigned char)triple;
  }
  Value out = bin_bytes_list(vm, buf, outn);
  free(buf);
  return out;
}

/* ---- binary file handles over ramfs -------------------------------------- */

#define BIN_MAX_HANDLES 16
typedef struct {
  int used;
  int can_read, can_write, append_mode;
  char path[128];
  unsigned char *data;
  size_t len, pos;
} BinHandle;

static BinHandle bin_handles[BIN_MAX_HANDLES];

static BinHandle *bin_handle(VM *vm, Value v, const char *fn, int want_read, int want_write) {
  (void)vm;
  if (v.tag != VAL_INT) { bad_arg(vm, fn, 0, "Int"); return NULL; }
  int64_t h = v.i;
  if (h < 0 || h >= BIN_MAX_HANDLES || !bin_handles[h].used) return NULL;
  BinHandle *bh = &bin_handles[h];
  if (want_read && !bh->can_read) return NULL;
  if (want_write && !bh->can_write) return NULL;
  return bh;
}

static int bin_sync(BinHandle *bh) {
  return ramfs_write_file(bh->path, (const char *)bh->data, bh->len, 0) == 0;
}

static int bin_load(BinHandle *bh) {
  char *data = NULL; size_t len = 0;
  if (ramfs_read_file(bh->path, &data, &len) != 0) return -1;
  bh->data = (unsigned char *)data;
  bh->len = len;
  bh->pos = 0;
  return 0;
}

Value kn_bin_open(VM *vm, Value *args, int argc) {
  (void)argc;
  if (!arg_is(args, argc, 0, OBJ_STR)) { bad_arg(vm, "bin_open", 0, "Text"); return val_nil(); }
  if (!arg_is(args, argc, 1, OBJ_STR)) { bad_arg(vm, "bin_open", 1, "Text"); return val_nil(); }
  const char *path = ((Str *)args[0].o)->bytes;
  const char *mode = ((Str *)args[1].o)->bytes;
  int slot = -1;
  for (int i = 0; i < BIN_MAX_HANDLES; i++)
    if (!bin_handles[i].used) { slot = i; break; }
  if (slot < 0) {
    vm_raise_msg(vm, "io", "bin_open: too many open files");
    return val_nil();
  }
  BinHandle *bh = &bin_handles[slot];
  memset(bh, 0, sizeof *bh);
  strncpy(bh->path, path, sizeof bh->path - 1);
  char norm[128];
  ramfs_normalize(bh->path, norm, sizeof norm);
  strncpy(bh->path, norm, sizeof bh->path - 1);
  if (strcmp(mode, "read") == 0) {
    bh->can_read = 1;
    if (bin_load(bh) != 0) {
      vm_raise_msg(vm, "io", "bin_open: cannot open \"%s\"", path);
      return val_nil();
    }
  } else if (strcmp(mode, "write") == 0) {
    bh->can_read = bh->can_write = 1;
    bh->data = (unsigned char *)malloc(1);
    bh->len = 0; bh->pos = 0;
    if (!bh->data || !bin_sync(bh)) {
      vm_raise_msg(vm, "io", "bin_open: cannot create \"%s\"", path);
      free(bh->data); bh->data = NULL;
      return val_nil();
    }
  } else if (strcmp(mode, "append") == 0) {
    bh->can_read = bh->can_write = 1;
    bh->append_mode = 1;
    if (bin_load(bh) != 0) {
      bh->data = (unsigned char *)malloc(1);
      bh->len = 0; bh->pos = 0;
      if (!bh->data || !bin_sync(bh)) {
        vm_raise_msg(vm, "io", "bin_open: cannot create \"%s\"", path);
        free(bh->data); bh->data = NULL;
        return val_nil();
      }
    }
  } else if (strcmp(mode, "update") == 0) {
    bh->can_read = bh->can_write = 1;
    if (bin_load(bh) != 0) {
      bh->data = (unsigned char *)malloc(1);
      bh->len = 0; bh->pos = 0;
      if (!bh->data || !bin_sync(bh)) {
        vm_raise_msg(vm, "io", "bin_open: cannot create \"%s\"", path);
        free(bh->data); bh->data = NULL;
        return val_nil();
      }
    }
  } else {
    vm_raise_msg(vm, "io", "bin_open: unknown mode \"%s\" (want read|write|append|update)", mode);
    return val_nil();
  }
  bh->used = 1;
  return val_int(slot);
}

Value kn_bin_close(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_close", 0, "Int"); return val_nil(); }
  BinHandle *bh = bin_handle(vm, args[0], "bin_close", 0, 0);
  if (!bh) {
    vm_raise_msg(vm, "fault", "bin_close: invalid or closed handle");
    return val_nil();
  }
  if (bh->can_write) (void)bin_sync(bh);
  free(bh->data);
  memset(bh, 0, sizeof *bh);
  return val_nil();
}

Value kn_bin_size(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_size", 0, "Int"); return val_nil(); }
  BinHandle *bh = bin_handle(vm, args[0], "bin_size", 0, 0);
  if (!bh) { vm_raise_msg(vm, "io", "bin_size: invalid handle or I/O error"); return val_nil(); }
  return val_int((int64_t)bh->len);
}

Value kn_bin_tell(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_tell", 0, "Int"); return val_nil(); }
  BinHandle *bh = bin_handle(vm, args[0], "bin_tell", 0, 0);
  if (!bh) { vm_raise_msg(vm, "io", "bin_tell: invalid handle or I/O error"); return val_nil(); }
  return val_int((int64_t)bh->pos);
}

Value kn_bin_seek(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_seek", 0, "Int"); return val_nil(); }
  if (args[1].tag != VAL_INT) { bad_arg(vm, "bin_seek", 1, "Int"); return val_nil(); }
  if (!arg_is(args, argc, 2, OBJ_STR)) { bad_arg(vm, "bin_seek", 2, "Text"); return val_nil(); }
  const char *w = ((Str *)args[2].o)->bytes;
  int whence;
  if (strcmp(w, "start") == 0) whence = 0;
  else if (strcmp(w, "current") == 0) whence = 1;
  else if (strcmp(w, "end") == 0) whence = 2;
  else {
    vm_raise_msg(vm, "fault", "bin_seek: whence must be start|current|end");
    return val_nil();
  }
  BinHandle *bh = bin_handle(vm, args[0], "bin_seek", 0, 0);
  int64_t base = !bh ? 0 : whence == 0 ? 0 : whence == 1 ? (int64_t)bh->pos : (int64_t)bh->len;
  if (!bh || base + args[1].i < 0) {
    vm_raise_msg(vm, "io", "bin_seek: invalid handle or seek failed");
    return val_nil();
  }
  bh->pos = (size_t)(base + args[1].i);
  return val_nil();
}

Value kn_bin_read(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_read", 0, "Int"); return val_nil(); }
  if (args[1].tag != VAL_INT || args[1].i < 0 || args[1].i > BIN_MAX_READ) {
    vm_raise_msg(vm, "fault", "bin_read: count must be 0..%d", BIN_MAX_READ);
    return val_nil();
  }
  BinHandle *bh = bin_handle(vm, args[0], "bin_read", 1, 0);
  if (!bh) {
    vm_raise_msg(vm, "io", "bin_read: invalid handle, not open for reading, or I/O error");
    return val_nil();
  }
  size_t want = (size_t)args[1].i;
  size_t avail = bh->pos < bh->len ? bh->len - bh->pos : 0;
  size_t got = want < avail ? want : avail;
  Value out = bin_bytes_list(vm, bh->data ? bh->data + bh->pos : NULL, got);
  bh->pos += got;
  return out;
}

Value kn_bin_read_at(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_read_at", 0, "Int"); return val_nil(); }
  if (args[1].tag != VAL_INT || args[1].i < 0) { bad_arg(vm, "bin_read_at", 1, "Int"); return val_nil(); }
  if (args[2].tag != VAL_INT || args[2].i < 0 || args[2].i > BIN_MAX_READ) {
    vm_raise_msg(vm, "fault", "bin_read_at: count must be 0..%d", BIN_MAX_READ);
    return val_nil();
  }
  BinHandle *bh = bin_handle(vm, args[0], "bin_read_at", 1, 0);
  if (!bh) {
    vm_raise_msg(vm, "io", "bin_read_at: invalid handle or I/O error");
    return val_nil();
  }
  size_t at = (size_t)args[1].i, want = (size_t)args[2].i;
  size_t avail = at < bh->len ? bh->len - at : 0;
  size_t got = want < avail ? want : avail;
  return bin_bytes_list(vm, bh->data ? bh->data + at : NULL, got);
}

static int bin_write_at_offset(BinHandle *bh, size_t at, const unsigned char *buf, size_t n) {
  size_t end = at + n;
  if (end > bh->len) {
    unsigned char *nd = (unsigned char *)realloc(bh->data, end ? end : 1);
    if (!nd) return -1;
    bh->data = nd;
    if (at > bh->len) memset(bh->data + bh->len, 0, at - bh->len);
    bh->len = end;
  }
  if (n) memcpy(bh->data + at, buf, n);
  return bin_sync(bh) ? 0 : -1;
}

Value kn_bin_write(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_write", 0, "Int"); return val_nil(); }
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_write", 1, args[1], &buf, &n)) return val_nil();
  BinHandle *bh = bin_handle(vm, args[0], "bin_write", 0, 1);
  if (!bh) {
    free(buf);
    vm_raise_msg(vm, "io", "bin_write: invalid handle, not open for writing, or short write");
    return val_nil();
  }
  size_t at = bh->append_mode ? bh->len : bh->pos;
  if (bin_write_at_offset(bh, at, buf, n) != 0) {
    free(buf);
    vm_raise_msg(vm, "io", "bin_write: invalid handle, not open for writing, or short write");
    return val_nil();
  }
  free(buf);
  bh->pos = at + n;
  return val_int((int64_t)n);
}

Value kn_bin_write_at(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_write_at", 0, "Int"); return val_nil(); }
  if (args[1].tag != VAL_INT || args[1].i < 0) { bad_arg(vm, "bin_write_at", 1, "Int"); return val_nil(); }
  unsigned char *buf = NULL; size_t n = 0;
  if (!bin_list_bytes(vm, "bin_write_at", 2, args[2], &buf, &n)) return val_nil();
  BinHandle *bh = bin_handle(vm, args[0], "bin_write_at", 0, 1);
  if (!bh) {
    free(buf);
    vm_raise_msg(vm, "io", "bin_write_at: invalid handle, not open for writing, or short write");
    return val_nil();
  }
  size_t at = bh->append_mode ? bh->len : (size_t)args[1].i;
  if (bin_write_at_offset(bh, at, buf, n) != 0) {
    free(buf);
    vm_raise_msg(vm, "io", "bin_write_at: invalid handle, not open for writing, or short write");
    return val_nil();
  }
  free(buf);
  return val_int((int64_t)n);
}

Value kn_bin_truncate(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_truncate", 0, "Int"); return val_nil(); }
  if (args[1].tag != VAL_INT || args[1].i < 0) { bad_arg(vm, "bin_truncate", 1, "Int"); return val_nil(); }
  BinHandle *bh = bin_handle(vm, args[0], "bin_truncate", 0, 1);
  if (!bh) {
    vm_raise_msg(vm, "io", "bin_truncate: invalid handle or truncate failed");
    return val_nil();
  }
  size_t sz = (size_t)args[1].i;
  if (sz > bh->len) {
    unsigned char *nd = (unsigned char *)realloc(bh->data, sz ? sz : 1);
    if (!nd) { vm_raise_msg(vm, "io", "bin_truncate: invalid handle or truncate failed"); return val_nil(); }
    memset(nd + bh->len, 0, sz - bh->len);
    bh->data = nd;
  }
  bh->len = sz;
  if (!bin_sync(bh)) {
    vm_raise_msg(vm, "io", "bin_truncate: invalid handle or truncate failed");
    return val_nil();
  }
  return val_nil();
}

Value kn_bin_flush(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_flush", 0, "Int"); return val_nil(); }
  BinHandle *bh = bin_handle(vm, args[0], "bin_flush", 0, 0);
  if (!bh || (bh->can_write && !bin_sync(bh))) {
    vm_raise_msg(vm, "io", "bin_flush: invalid handle or flush failed");
    return val_nil();
  }
  return val_nil();
}

Value kn_bin_sync(VM *vm, Value *args, int argc) {
  (void)argc;
  if (args[0].tag != VAL_INT) { bad_arg(vm, "bin_sync", 0, "Int"); return val_nil(); }
  BinHandle *bh = bin_handle(vm, args[0], "bin_sync", 0, 0);
  if (!bh || (bh->can_write && !bin_sync(bh))) {
    vm_raise_msg(vm, "io", "bin_sync: invalid handle or sync failed");
    return val_nil();
  }
  /* ramfs has no durability boundary; sync == flush here (documented). */
  return val_nil();
}
