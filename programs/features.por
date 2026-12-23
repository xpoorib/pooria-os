# Feature tour exercised identically on the host (por run) and on
# POORIA OS (freestanding kernel): records, closures, recursion,
# lists/maps, strings, math, JSON, conversion, text + binary files,
# environment and locks.  Paths are relative so the hosted run and
# the kernel ramfs run produce the same output.  Anything whose
# value legitimately differs between the two environments (wall
# clock, temp paths, cwd) is exercised for side effects only and
# never printed.
use Math.
use Strings.
use Collections.
use Conversion.
use JSON.
use Files.
use Binary.
use Encoding.
use Time.

# ---- records and closures ----
type Counter { count as Int }

let c be Counter { count: 0 }.
let bump be function() as Int
  set c.count to c.count + 1.
  return c.count.
end.
print(bump()).
print(bump()).
print(c.count).

# ---- recursion and loops ----
function fib(n as Int) as Int
  if n < 2 then
    return n.
  end
  return fib(n - 1) + fib(n - 2).
end
print(fib(10)).

let total be 0.
let i be 1.
while i <= 5 do
  set total to total + i.
  set i to i + 1.
end
print(total).

# ---- lists and maps ----
let xs be [3, 1, 2].
print(Collections.sort(xs)).
print(Collections.sum(xs)).
Collections.push(xs, 4).
print(Collections.pop(xs)).
Collections.insert(xs, 1, 99).
print(xs).
print(Collections.remove_at(xs, 0)).
print(Collections.index_of(xs, 99)).
print(Collections.contains(xs, 2)).

let m be { "one": 1, "two": 2 }.
print(Collections.has(m, "two")).
print(Collections.remove(m, "one")).
print(Collections.has(m, "one")).
print(Collections.sort(Collections.map_keys(m))).

# ---- math ----
print(Math.sqrt(2.0)).
print(Math.sqrt(16.0)).
print(Math.floor(3.7)).
print(Math.ceil(3.2)).
print(Math.round(2.5)).
print(Math.trunc(-2.9)).
print(Math.sin(0.0)).
print(Math.cos(0.0)).
print(Math.exp(0.0)).
print(Math.log(1.0)).
print(Math.atan2(0.0, 1.0)).
print(Math.iabs(0 - 42)).
print(Math.abs_num(0.0 - 1.5)).
print(Math.min(3.0, 7.0)).
print(Math.max(3.0, 7.0)).

# ---- strings ----
print(Strings.upper("pooria")).
print(Strings.lower("POORIA")).
print(Strings.trim("  hi  ")).
print(Strings.slice("hello world", 0, 5)).
print(Strings.find("hello", "ll")).
print(Strings.replace("a-b-a", "a", "x")).
print(Strings.split("a,b,c", ",")).
print(Strings.join(["x", "y"], "-")).
print(Strings.repeat("ab", 3)).
print(Strings.starts_with("pooria", "poo")).
print(Strings.ends_with("pooria", "ria")).
print(Strings.length("héllo")).
print(Strings.reverse("abc")).
print(Strings.chr(65)).
print(Strings.ord("A")).
print("con" + "cat").

# ---- type_of / conversion / assert ----
print(type_of(42)).
print(type_of("text")).
print(type_of(1.5)).
print(type_of(true)).
print(type_of(nil)).
print(Conversion.expect_int(to_int("42"))).
print(Conversion.expect_num(to_num("2.5"))).
print(Conversion.expect_text(to_text(7))).
assert(true, "must hold").
print("assert ok").

attempt
  let bad be Conversion.expect_text(42).
  print(bad).
rescue e as Error
  print(e.kind).
  print(e.message).
end

attempt
  let xs2 be [1, 2, 3].
  print(xs2[10]).
rescue e2 as Error
  print(e2.kind).
  print(e2.message).
end

# ---- JSON ----
let doc be JSON.parse("{\"name\": \"pooria\", \"n\": 42}").
print(doc["name"]).
print(doc["n"]).
print(JSON.stringify(doc)).
print(JSON.stringify_pretty({"a": 1})).
print(JSON.valid("{}")).
print(JSON.valid("nope")).

attempt
  let broken be JSON.parse("{bad").
  print(broken).
rescue e3 as Error
  print(e3.kind).
end

# ---- files (relative paths: same behaviour in ramfs and on disk) ----
Files.mkdir("demo").
Files.write("demo/notes.txt", "bare metal").
Files.append("demo/notes.txt", "!").
print(Files.read("demo/notes.txt")).
print(Files.exists("demo/notes.txt")).
print(Files.is_file("demo/notes.txt")).
print(Files.is_dir("demo")).
print(Files.size("demo/notes.txt")).
print(Files.list("demo")).
Files.copy("demo/notes.txt", "demo/copy.txt").
print(Files.exists("demo/copy.txt")).
Files.move("demo/copy.txt", "demo/moved.txt").
print(Files.exists("demo/copy.txt")).
print(Files.exists("demo/moved.txt")).
print(Files.join("demo", "x.txt")).
print(Files.normalize("demo/./a/../b.txt")).
print(Files.is_symlink("demo/notes.txt")).

let tp be Files.temp_file().
Files.write(tp, "tmp").
print(Files.exists(tp)).

Files.set_env("POORIA_OS_TEST", "baremetal").
print(Files.env("POORIA_OS_TEST")).
print(Files.env_or("POORIA_OS_MISSING_XYZ", "fallback")).

print(Files.lock("demo/notes.txt", 0)).
print(Files.lock("demo/notes.txt", 0)).
print(Files.unlock("demo/notes.txt")).

# ---- binary buffers and binary files ----
print(Binary.to_hex(Binary.str_bytes("hi"))).
print(Binary.bytes_str(Binary.from_hex("6869"))).
print(Binary.to_hex(Binary.encode_int(258, 2, false, true))).
print(Binary.decode_int(Binary.encode_int(258, 2, false, true), 0, 2, false, true)).
print(Binary.decode_float(Binary.encode_float(1.5, 8, true), 0, 8, true)).
print(Binary.crc32(Binary.str_bytes("hello"))).
print(Encoding.base64_encode(Binary.str_bytes("hello"))).
print(Binary.bytes_str(Encoding.base64_decode("aGVsbG8="))).
print(Binary.to_hex(Binary.zeros(3))).
print(Binary.equal(Binary.str_bytes("ab"), Binary.str_bytes("ab"))).
print(Binary.compare(Binary.str_bytes("ab"), Binary.str_bytes("ac"))).
print(Binary.bytes_str(Binary.slice(Binary.str_bytes("hello"), 1, 3))).
print(Binary.bytes_str(Binary.concat(Binary.str_bytes("a"), Binary.str_bytes("b")))).
print(Binary.bytes_str(Binary.append(Binary.str_bytes("a"), 98))).

let h be Binary.open("demo/data.bin", "write").
print(Binary.write(h, Binary.str_bytes("Hi"))).
print(Binary.tell(h)).
Binary.seek(h, 0, "start").
print(Binary.bytes_str(Binary.read(h, 2))).
Binary.close(h).
let h2 be Binary.open("demo/data.bin", "read").
print(Binary.size(h2)).
print(Binary.bytes_str(Binary.read_at(h2, 1, 1))).
Binary.close(h2).

Files.remove_all("demo").
print(Files.exists("demo")).

# ---- time (side effects only; values differ by environment) ----
Time.sleep(1).
print("slept").
print("features done").
