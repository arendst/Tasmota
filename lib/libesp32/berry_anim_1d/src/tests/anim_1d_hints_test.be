# A comment "# @palette LABEL = [colors]" above a `palette` statement is another choice of colors
# for it: the simulator offers these choices in a list, and writes the chosen colors into the
# statement. This test does the same with every hint of the programs given as arguments, and
# transpiles the result: a hint with a mistake would only show when a user picks it.
#
# Run from the repository root with:
#   lib/libesp32/berry_anim_1d/run_tests.sh

import sys
sys.path().push("lib/libesp32/berry_anim_1d/src")
import string
import anim_1d_dsl

var total = 0, failures = 0

def fail(file, what, msg)
  failures += 1
  print(f"FAIL: {file}: {what}: {msg}")
end

def check(file)
  var f = open(file)
  var src = f.read()
  f.close()
  var hints = [], off = 0, i, a, b, ln
  for raw : string.split(src, "\n")
    i = 0
    while i < size(raw) && (raw[i] == " " || raw[i] == "\t")  i += 1  end
    ln = raw[i ..]
    if string.find(ln, "#") == 0                  # a comment: a hint when "@palette" comes first in it
      i = 1
      while i < size(ln) && ln[i] == " "  i += 1  end
      if string.find(ln, "@palette ", i) == i
        a = string.find(ln, "[")
        b = size(ln) - 1
        while b > a && ln[b] != "]"  b -= 1  end
        if a < 0 || b <= a
          fail(file, ln, "no [colors]")
        else
          hints.push(ln[a + 1 .. b - 1])
        end
      end
    elif string.find(ln, "palette ") == 0         # the statement that the hints above are for
      a = string.find(src, "[", off)
      b = string.find(src, "]", a)
      for h : hints
        total += 1
        try
          anim_1d_dsl.transpile(src[0 .. a] + h + src[b ..])
        except .. as e, m
          fail(file, h, m)
        end
      end
      hints = []
    end
    off += size(raw) + 1
  end
  if size(hints)  fail(file, hints[0], "no palette statement after this hint")  end
end

def run()
  var n = 0
  for file : _argv
    if string.find(file, ".anim") > 0
      check(file)
      n += 1
    end
  end
  print(f"{total} palette hints of {n} programs transpiled, {failures} failures")
end
run()
if failures  raise "test_failed", "a palette hint does not transpile"  end
