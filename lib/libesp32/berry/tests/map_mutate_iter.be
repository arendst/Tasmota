# Test: growing a map while it is iterated must not read freed memory
# Regression tests for https://github.com/berry-lang/berry/issues/563 (item 5).
# Inserting can resize the map and free its slots array. The iteration order
# after such a change is unspecified, so these tests only check that the
# loop ends and that no key is lost. Run under AddressSanitizer (make test).
import json

# keys() iterator
var m = {"a": 1, "b": 2}
var n = 0
for k: m.keys()
    if n < 200 m[str(k) + "x"] = 1 end
    n += 1
end
assert(m.contains("a") && m.contains("b"))
assert(m.size() > 2)

# value iterator
m = {"a": 1, "b": 2}
n = 0
for v: m
    if n < 200 m["k" + str(n)] = n end
    n += 1
end
assert(m.contains("a") && m.contains("b"))
assert(m.size() > 2)

# removing every key while iterating
m = {"a": 1, "b": 2, "c": 3}
for k: m.keys()
    m.remove(k)
end
assert(m.size() == 0)

# tostring() of an element grows the map while str() and json.dump() walk it
var g
class Grower
    def tostring()
        for i: 0 .. 200 g[str(i)] = i end
        return "grower"
    end
end
g = {"x": Grower()}
assert(type(str(g)) == 'string')
g = {"x": Grower()}
assert(type(json.dump(g)) == 'string')
