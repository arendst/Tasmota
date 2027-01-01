# Test: bytes methods must not leave dangling or overflowing buffers
# Regression tests for https://github.com/berry-lang/berry/issues/563 (items 1 to 4).
# Each case used to read or write freed or out-of-bounds memory; run under
# AddressSanitizer (make test) to catch a regression that does not crash.

def raises(f, err)
    try
        f()
    except .. as e
        return e == err
    end
    return false
end

# 1. A method that raises after growing the buffer must still store the new buffer
var b = bytes(24)
b.resize(32)
assert(raises(def () b.add("x") end, "type_error"))
for i: 0 .. size(b) - 1 b[i] = 0x55 end
assert(b == bytes("55" * 32))

b = bytes()
assert(raises(def () b.addfloat("x") end, "type_error"))
b.resize(100)
for i: 0 .. size(b) - 1 b[i] = 0xAA end
assert(b == bytes("AA" * 100))

# 2. Growing past the size limit raises instead of writing past the buffer
var a = bytes()
a.resize(32000)
var c = bytes()
c.resize(3000)
assert(raises(def () a.appendb64(c) end, "memory_error"))
assert(a.size() == 32000)
a[31999] = 1                  # buffer is still usable
assert(a[31999] == 1)

assert(raises(def () bytes().resize(40000) end, "memory_error"))
assert(raises(def () bytes(-40000) end, "memory_error"))

# 3. appendb64 with a huge length is clamped to the source
a = bytes("00")
a.appendb64(bytes("0011"), 1, 2147483647)
assert(a == bytes("0045513D3D"))     # 00 followed by "EQ=="
assert(a[1..].asstring() == "EQ==")

# 4. A bytes object appended to itself
b = bytes("01020304")
for i: 1 .. 6 b.append(b) end
assert(b == bytes("01020304" * 64))

b = bytes("0102")
for i: 1 .. 6 b .. b end
assert(b == bytes("0102" * 64))

b = bytes("AB" * 40)
var expected = b.copy().appendhex(b.copy())
b.appendhex(b)
assert(b == expected)

b = bytes("CD" * 40)
expected = b.copy().appendb64(b.copy())
b.appendb64(b)
assert(b == expected)
