# Negative test: an uncaught runtime error must be reported by the VM
# (kind + message + trace), and the kernel must shut down with a
# failure status -- never silently succeed.  Division by zero raises
# a catchable fault in POORIA; here it is deliberately uncaught.
let x be 10 / 0.
print(x).
