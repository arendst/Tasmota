# Tests that the parser refuses pathologically deep nesting cleanly,
# rather than overflowing the C stack (B-08).
#
# Nothing here assumes a particular BE_MAX_PARSER_DEPTH: the limit is
# measured from nested `do` blocks, then every other construct is checked
# against it, so the test holds for any build configuration.

def accepts(src)
    try
        compile(src)
        return true
    except 'syntax_error'
        return false
    end
end

def expect_syntax_error(src, hint)
    assert(!accepts(src), 'expected syntax_error for ' + hint)
end

# Wrap `body` in `n` nested `open ... close` pairs (prefix may declare vars).
def nest(o, c, n, prefix)
    var s = prefix != nil ? prefix : ''
    for i : 1..n s += o end
    for i : 1..n s += c end
    return s
end

# Measure the limit L: the deepest `do ... end` nesting that compiles.
# The depth counter is a bbyte, so the limit is at most 255.
var L = 0
while L <= 256 && accepts(nest('do ', 'end ', L + 1))
    L += 1
end
assert(L >= 1 && L <= 255, 'could not measure the parser depth limit')

# Far past any limit: must be refused cleanly, never crash.
var PATHOLOGICAL = 1000

# Deeply nested parens: the depth limit should kick in cleanly.
expect_syntax_error(nest('(', ')', PATHOLOGICAL, 'var a = '), 'deep parens')

# Every nested statement body counts one level, like do/end: the last level
# accepted is L and the first refused is L + 1. The conditions and the `for`
# iterator are single-level expressions, parsed before the body is entered,
# so they do not change the boundary.
var bodies = [
    ['if true ',       'end ', nil,     'if/end'],
    ['while false ',   'end ', nil,     'while/end'],
    ['for i : x ',     'end ', 'var x ', 'for/end'],
    ['def f() ',       'end ', nil,     'def/end'],
    ['try except .. ', 'end ', nil,     'except block'],
    ['try ',           'except .. end ', nil, 'try block'],
]
for b : bodies
    var o = b[0], c = b[1], prefix = b[2], hint = b[3]
    assert(accepts(nest(o, c, L, prefix)), hint + ' should compile at depth ' + str(L))
    expect_syntax_error(nest(o, c, L + 1, prefix), hint + ' at depth ' + str(L + 1))
    expect_syntax_error(nest(o, c, PATHOLOGICAL, prefix), hint + ' at depth ' + str(PATHOLOGICAL))
end

# Nested static classes are counted too (the outer class is not).
def nest_static(n)
    var s = 'class A0 '
    for i : 1..n s += 'static class A' + str(i) + ' ' end
    for i : 0..n s += 'end ' end
    return s
end
assert(accepts(nest_static(L)), 'static class should compile at depth ' + str(L))
expect_syntax_error(nest_static(L + 1), 'static class at depth ' + str(L + 1))
expect_syntax_error(nest_static(PATHOLOGICAL), 'static class at depth ' + str(PATHOLOGICAL))

# A nested expression well within the limit should still compile fine.
var half = L / 2
assert(accepts('var a = ' + '(' * half + '1 + 2' + ')' * half), 'normal nesting should compile')
