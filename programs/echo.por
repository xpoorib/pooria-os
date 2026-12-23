# Interactive console input: reads one line with the prelude input()
# and echoes it back.  In QEMU the line arrives over the serial
# console (or the PS/2 keyboard); see tools/qemu_test.sh.
let name be input("Name? ").
print("Hello, " + name + "!").
print("length=" + to_text(len(name))).
