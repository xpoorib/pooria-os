/* Cross-file declarations for the kernel native tables. */
#ifndef POORIA_NATIVES_INTERNAL_H
#define POORIA_NATIVES_INTERNAL_H

#include "vm.h"

/* kernel_natives_bin.c */
Value kn_bin_open(VM *vm, Value *args, int argc);
Value kn_bin_close(VM *vm, Value *args, int argc);
Value kn_bin_size(VM *vm, Value *args, int argc);
Value kn_bin_tell(VM *vm, Value *args, int argc);
Value kn_bin_seek(VM *vm, Value *args, int argc);
Value kn_bin_read(VM *vm, Value *args, int argc);
Value kn_bin_read_at(VM *vm, Value *args, int argc);
Value kn_bin_write(VM *vm, Value *args, int argc);
Value kn_bin_write_at(VM *vm, Value *args, int argc);
Value kn_bin_truncate(VM *vm, Value *args, int argc);
Value kn_bin_flush(VM *vm, Value *args, int argc);
Value kn_bin_sync(VM *vm, Value *args, int argc);
Value kn_bin_encode_int(VM *vm, Value *args, int argc);
Value kn_bin_decode_int(VM *vm, Value *args, int argc);
Value kn_bin_encode_float(VM *vm, Value *args, int argc);
Value kn_bin_decode_float(VM *vm, Value *args, int argc);
Value kn_bin_crc32(VM *vm, Value *args, int argc);
Value kn_bin_str_bytes(VM *vm, Value *args, int argc);
Value kn_bin_bytes_str(VM *vm, Value *args, int argc);
Value kn_bin_to_hex(VM *vm, Value *args, int argc);
Value kn_bin_from_hex(VM *vm, Value *args, int argc);
Value kn_bin_zeros(VM *vm, Value *args, int argc);
Value kn_bin_slice(VM *vm, Value *args, int argc);
Value kn_bin_concat(VM *vm, Value *args, int argc);
Value kn_bin_append(VM *vm, Value *args, int argc);
Value kn_bin_copy(VM *vm, Value *args, int argc);
Value kn_bin_equal(VM *vm, Value *args, int argc);
Value kn_bin_compare(VM *vm, Value *args, int argc);
Value kn_b64_encode(VM *vm, Value *args, int argc);
Value kn_b64_decode(VM *vm, Value *args, int argc);

#endif
