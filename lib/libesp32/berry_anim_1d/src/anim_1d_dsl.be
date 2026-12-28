# Animation DSL v2 - single-pass transpiler (prototype)
#
# Converts DSL source into Berry source. The generated code only calls the
# `anim_1d` runtime module (native kernels + engine), see docs/Dsl_Reference.md.
#
# Design constraints: one pass, no token list, no AST. The lexer produces one
# token at a time, expressions are compiled while they are parsed.

# This file is solidified in the firmware. For this reason a function reads no global:
# classes are reached through `self` (`self.E` is DslExpr), and modules are imported
# in the function that uses them.

#@ solidify:DslExpr,weak
# Descriptor of an expression result or of a declared name
class DslExpr
  var k     # kind: 'N' number, 'C' color, 'P' palette, 'F' field, 'R' ramp, 'I' image,
            #       'S' string, 'A' array, 'M' animation, 'Q' sequence, 'X' extern function
  var c     # Berry code (for 'I': opacity code or nil)
  var u     # unit of a number: 't' time, 'p' position, 'l' level, 'n' plain, nil unknown
  var w     # number is wide: 16 bits phase instead of 8 bits level
  var s     # field: scratch buffer index, nil for a named field
  var m     # name can be assigned
  var a     # 'R': cycles code (8.8) / 'I': source color or palette / 'M': parameters map
  var b     # 'R': offset code (16 bits) / 'I': palette index (field or ramp) / 'M': class name
  var d     # 'I': opacity field

  def init(k, c, u)
    self.k = k
    self.c = c
    self.u = u
  end
end

# The transpiler is split in three classes (lexer, expressions, statements) that
# inherit from each other, only to keep each class under the solidifier's limit
# for a shared table of constants.

#@ solidify:DslLexer,weak
class DslLexer
  static var E = DslExpr
  # built-in functions: result kind, flags (1 = needs time, 2 = needs seed, 4 = wide without range),
  # then argument kinds: t/p/l/n unit of a number, * any number, F field, R ramp, C color, P palette, S string,
  # arguments after '|' are optional. 'W' + waveform number is a shape function, 'T' is tile().
  static var BI = {
    "saw": "N5t|**", "drift": "N7t|**", "rand": "N0*|*", "scale": "N0*****",
    "abs": "N0*", "min": "N0**", "max": "N0**", "input": "N0S",
    "hsv": "C0lll", "blend": "C0CCl", "pick": "C0Pn",
    "noise": "F3Rt|t", "blob": "F0ppp", "bar": "F0pp|p", "tile": "T", "randx": "F0*|*", "spark": "F0l",
    "blur": "F0Fl", "shift": "F0Fn", "rotate": "F0Fn",
    "sin": "W1", "tri": "W2", "sq": "W3", "ease": "W4"
  }
  # binary operators precedence
  static var PR = {"||": 1, "&&": 2, "==": 3, "!=": 3, "<": 3, "<=": 3, ">": 3, ">=": 3,
                   "+": 4, "-": 4, "*": 5, "/": 5, "%": 5}
  # operators on fields and their code in anim_1d.op()
  static var FO = {"+": 0, "-": 1, "*": 2, "<": 5, ">": 6, "<=": 7, ">=": 8}
  # unit suffixes and their scale
  static var UN = {"ms": 1, "s": 1000, "m": 60000, "h": 3600000, "px": 256}
  # unit names for error messages
  static var UL = {"t": "time (s, ms)", "p": "position (px)", "l": "level (%)", "n": "plain number"}
  # reserved names
  static var KW = " palette anim seq on run berry extern field var let every if else for in draw add play stop wait repeat set fade loop x t len value rainbow "
  # keywords that can follow a `play` statement
  static var SK = " play stop wait repeat if set fade "

  var src, by       # source as string and as bytes
  var i, ln, ll     # lexer position, current line, line of the last token read
  var tt, tv, tu    # current token: type (0 end, 1 name, 2 number, 3 string, 4 operator), value, unit
  var o             # current output (list of Berry lines)
  var ind           # indentation of the next line of output
  var glo, loc      # global and local (animation) names
  var sc            # local names in declaration order (for block scopes)
  var ctx           # 0 top level, 1 animation body, 2 animation var init, 3 sequence, 4 trigger
  var sp, base, smax  # scratch fields: next free, first free for a statement, number used
  var seed          # next seed for drift() and noise()
  var mem, sta, rel # animation: member names, start() code, stop() code
  var ne, dp        # animation: number of `every` blocks, block depth
  var st, nc        # sequence: current state, depth of nested repeat

  def init(src)
    self.src = src
    self.by = bytes().fromstring(src)
    self.i = 0
    self.ln = 1
    self.ll = 1
    self.o = []
    self.ind = ""
    self.glo = {}
    self.ctx = 0
    self.seed = 1
    self.nx()
  end

  def err(m)
    raise "dsl_error", f"line {self.ll}: {m}"
  end

  #############################################################
  # Lexer
  #############################################################
  static def al(c)    # letter or underscore
    return c >= 97 && c <= 122 || c >= 65 && c <= 90 || c == 95
  end

  static def dg(c)    # digit
    return c >= 48 && c <= 57
  end

  # read the next token
  def nx()
    var b = self.by, n = size(b), i = self.i, c
    self.ll = self.ln
    while i < n       # skip spaces and comments
      c = b[i]
      if c == 10
        self.ln += 1
        i += 1
      elif c == 32 || c == 9 || c == 13
        i += 1
      elif c == 35
        while i < n && b[i] != 10  i += 1  end
      else
        break
      end
    end
    var s = i
    self.tv = nil
    if i >= n
      self.tt = 0
    elif self.al(c)
      while i < n && (self.al(b[i]) || self.dg(b[i]))  i += 1  end
      self.tt = 1
      self.tv = self.src[s .. i - 1]
    elif self.dg(c)
      i = self.num(i)
    elif c == 34
      var q = (i + 2 < n && b[i + 1] == 34 && b[i + 2] == 34) ? 3 : 1    # """ or "
      i += q
      s = i
      while i < n && !(b[i] == 34 && (q == 1 || i + 2 < n && b[i + 1] == 34 && b[i + 2] == 34))
        if b[i] == 10  self.ln += 1  end
        i += 1
      end
      if i >= n  self.err("unterminated string")  end
      self.tt = 3
      self.tv = self.src[s .. i - 1]
      i += q
    else
      import string
      i += 1
      if i < n && (b[i] == 61 && string.find("+-=!<>", self.src[s]) >= 0 || (c == 38 || c == 124) && b[i] == c)
        i += 1
      end
      self.tt = 4
      self.tv = self.src[s .. i - 1]
    end
    self.i = i
  end

  # read a number with its unit, returns the new position
  def num(i)
    var b = self.by, n = size(b), s = i, v = 0, den = 1, sc = 1
    self.tt = 2
    self.tu = 'n'
    if b[i] == 48 && i + 1 < n && (b[i + 1] | 32) == 120       # 0x: color
      i += 2
      while i < n && (self.dg(b[i]) || self.al(b[i]))  i += 1  end
      v = int(self.src[s .. i - 1])
      self.tv = i - s <= 8 ? v | 0xFF000000 : v
      self.tu = 'c'
      return i
    end
    while i < n && self.dg(b[i])
      v = v * 10 + b[i] - 48
      i += 1
    end
    if i + 1 < n && b[i] == 46 && self.dg(b[i + 1])
      i += 1
      while i < n && self.dg(b[i])
        v = v * 10 + b[i] - 48
        den *= 10
        i += 1
      end
    end
    if i < n && b[i] == 37        # %
      i += 1
      sc = 255
      den *= 100
      self.tu = 'l'
    else
      s = i
      while i < n && self.al(b[i])  i += 1  end
      if i > s
        var un = self.src[s .. i - 1]
        sc = self.UN.find(un)
        if sc == nil  self.err("unknown unit " + un)  end
        self.tu = un == "px" ? 'p' : 't'
      elif den > 1
        self.err("a decimal number needs a unit")
      end
    end
    self.tv = (v * sc + den / 2) / den
    return i
  end

  # next significant character, without consuming it
  def pk()
    var b = self.by, n = size(b), i = self.i
    while i < n && (b[i] == 32 || b[i] == 9)  i += 1  end
    return i < n ? b[i] : 0
  end

  def is(v)
    return self.tv == v && self.tt != 3
  end

  def eat(v)
    if self.is(v)
      self.nx()
      return true
    end
    return false
  end

  def exp(v)
    if !self.eat(v)  self.err("expected " + v)  end
  end

  # expect a name and return it
  def id()
    if self.tt != 1  self.err(self.tt == 0 ? "unexpected end of program" : "name expected")  end
    var v = self.tv
    self.nx()
    return v
  end

  #############################################################
  # Output and names
  #############################################################
  def p(s)              # a line of output
    self.o.push(self.ind + s)
  end

  def op(s)             # a line that opens a block
    self.p(s)
    self.ind += "  "
  end

  def cl(s)             # a line that closes a block
    self.ind = self.ind[0 .. -3]
    self.p(s)
  end

  def pl(l)             # lines that keep their own indentation, one level in
    for s : l  self.p(s)  end
  end

  def chkn(name)
    import string
    if self.BI.contains(name) || string.find(self.KW, f" {name} ") >= 0
      self.err("reserved name: " + name)
    end
    if self.glo.contains(name) || self.loc != nil && self.loc.contains(name)
      self.err("name already used: " + name)
    end
  end

  def dfg(name, e)      # define a global name
    self.chkn(name)
    self.glo[name] = e
  end

  def dfl(name, e)      # define a local name
    self.chkn(name)
    self.loc[name] = e
    self.sc.push(name)
  end

  def pop(m)            # forget local names declared after position m
    while size(self.sc) > m  self.loc.remove(self.sc.pop())  end
  end

end

#@ solidify:DslExprParser,weak
class DslExprParser : DslLexer
  #############################################################
  # Names
  #############################################################
  # resolve a name used in an expression
  def sym(name)
    var e
    if self.loc != nil  e = self.loc.find(name)  end
    if e == nil  e = self.glo.find(name)  end
    if e != nil  return e  end
    var cx = self.ctx
    if name == "x" && cx == 1
      e = self.E('R')
      e.a = "256"
      e.b = "0"
    elif name == "t" && cx == 1
      e = self.E('N', "t", 't')
    elif name == "len" && (cx == 1 || cx == 2)
      e = self.E('N', "(n << 8)", 'p')
    elif name == "value" && cx == 4
      e = self.E('N', "s.value")
    elif name == "rainbow"
      e = self.E('P', "anim_1d.rainbow")
    else
      self.err("unknown name " + name)
    end
    return e
  end

  #############################################################
  # Numbers: units and precision
  #############################################################
  def nar(e)    # code of a number as 8 bits level
    return e.w ? f"({e.c} >> 8)" : e.c
  end

  def wid(e)    # code of a number as 16 bits phase
    return e.w ? e.c : f"({e.c} << 8)"
  end

  # check that `e` is a number that fits unit `w`
  def chk(e, w)
    if e.k != 'N'  self.err("number expected")  end
    var u = e.u
    if w != '*' && u != nil && u != w && !(w == 'l' && u == 'n')
      self.err("expected a " + self.UL[w])
    end
  end

  def un(e, w)  # same, and return its code
    self.chk(e, w)
    return self.nar(e)
  end

  # unit of the sum or comparison of two numbers
  def mrg(a, b)
    if a == nil  return b  end
    if b == nil || a == b  return a  end
    if a == 'n' && b == 'l' || a == 'l' && b == 'n'  return 'l'  end
    self.err("unit mismatch")
  end

  #############################################################
  # Fields
  #############################################################
  def tmp()     # allocate a scratch field
    if self.ctx != 1  self.err("field not allowed here")  end
    var e = self.E('F', f"s{self.sp}")
    e.s = self.sp
    self.sp += 1
    if self.sp > self.smax  self.smax = self.sp  end
    return e
  end

  def fld(e)    # make `e` a field
    if e.k == 'R'
      var d = self.tmp()
      self.p(f"anim_1d.wave({d.c},0,{e.a},{e.b})")
      return d
    elif e.k != 'F'
      self.err("field expected")
    end
    return e
  end

  def fon(e)    # make `e` a field or a level
    if e.k == 'N'  return self.E('N', self.un(e, 'l'))  end
    return self.fld(e)
  end

  # field operation: 0 add, 1 subtract, 2 scale, 3 max, 4 min, 5 to 8 compare (< > <= >=)
  def fop(op, a, b)
    a = self.fon(a)
    b = self.fon(b)
    var d = a.s != nil ? a : (b.s != nil ? b : self.tmp())
    self.p(f"anim_1d.op({d.c},{a.c},{b.c},{op})")
    self.sp = d.s + 1
    return d
  end

  #############################################################
  # Expressions
  #############################################################
  def expr(p)
    var a = self.una()
    while self.tt == 4
      var op = self.tv
      var q = self.PR.find(op, 0)
      if q <= p  break  end
      self.nx()
      a = self.bin(op, a, self.expr(q))
    end
    return a
  end

  def una()
    var e
    if self.eat("-")
      e = self.una()
      self.chk(e, '*')
      var r = self.E('N', f"(-{e.c})", e.u)
      r.w = e.w
      return r
    elif self.eat("!")
      return self.E('N', f"(!{self.un(self.una(), '*')})", 'n')
    end
    return self.prim()
  end

  def prim()
    var e, v = self.tv, tt = self.tt
    if tt == 2
      var col = self.tu == 'c'
      e = self.E(col ? 'C' : 'N', col ? f"0x{v:08X}" : str(v), col || v == 0 && self.tu == 'n' ? nil : self.tu)     # a bare 0 fits any unit
      self.nx()
      return e
    elif tt == 3
      self.nx()
      return self.E('S', f'"{v}"')
    elif self.eat("(")
      e = self.expr(0)
      self.exp(")")
      return e
    end
    v = self.id()
    if self.eat("(")  return self.call(v)  end
    e = self.sym(v)
    if self.eat("[")
      var ix = self.expr(0)
      self.exp("]")
      if e.k == 'P'
        if ix.k == 'N'  return self.E('C', f"anim_1d.pal({e.c},{self.un(ix, 'l')})")  end
        var im = self.E('I')
        im.a = e
        im.b = ix.k == 'R' ? ix : self.fld(ix)
        return im
      end
      v = self.un(ix, 'n')
      if e.k == 'F'  return self.E('N', f"anim_1d.get({e.c},{v})", 'l')  end
      if e.k != 'A'  self.err("cannot index")  end
      return self.E('N', f"{e.c}[{v}]", e.u)
    elif self.eat(".")
      return self.memb(e)
    end
    return e
  end

  # parameter of an animation: NAME.param, or number of colors of a palette: NAME.count
  def memb(e)
    var pn = self.id(), pe
    if e.k == 'P' && pn == "count"  return self.E('N', f"(size({e.c}) / 4)", 'n')  end
    if e.k == 'M'  pe = e.a.find(pn)  end
    if pe == nil  self.err("unknown parameter " + pn)  end
    var r = self.E(pe.k, f"{e.c}.{pe.c}", pe.u)
    r.m = true
    return r
  end

  # binary operator on two numbers
  def binn(op, a, b)
    var au = a.u, bu = b.u, u, w = false, ac, bc
    if op == "+" || op == "-"
      u = self.mrg(au, bu)
      w = a.w || b.w
    elif op == "*"
      if (au == 'l' || bu == 'l') && au != 'n' && bu != 'n'     # multiply by a level: scale
        return self.E('N', f"({self.nar(a)} * {self.nar(b)} / 255)", au == 'l' ? bu : au)
      end
      u = au == nil || au == 'n' ? bu : au
      w = a.w || b.w
    elif op == "/"
      if bu == 'l' && (au == 'p' || au == 't')                  # divide by a level: scale
        return self.E('N', f"({self.nar(a)} * 255 / {self.nar(b)})", au)
      end
      if bu == nil || bu == 'n'
        u = au
        w = a.w
      elif au == bu || au == nil
        u = 'n'
      else
        self.err("unit mismatch")
      end
    elif op == "%"
      u = au
    else
      if self.PR[op] == 3  self.mrg(au, bu)  end
      u = 'n'
    end
    if !w
      ac = self.nar(a)
      bc = self.nar(b)
    elif op == "+" || op == "-"
      ac = self.wid(a)
      bc = self.wid(b)
    else
      ac = a.c
      bc = b.c
    end
    var r = self.E('N', f"({ac} {op} {bc})", u)
    r.w = w
    return r
  end

  def bin(op, a, b)
    var ak = a.k, bk = b.k, r, c
    if ak == 'N' && bk == 'N'  return self.binn(op, a, b)  end
    if op == "*"
      if bk == 'C' || bk == 'I'       # put the color or image first
        r = a
        a = b
        b = r
        ak = a.k
        bk = b.k
      end
      if ak == 'C'
        r = self.E('I')
        r.a = a
        a = r
        ak = 'I'
      end
      if ak == 'I'
        if bk == 'N'
          c = self.un(b, 'l')
          a.c = a.c == nil ? c : f"({a.c} * {c} / 255)"
        else
          b = self.fld(b)
          a.d = a.d == nil ? b : self.fop(2, a.d, b)
        end
        return a
      end
    end
    if ak == 'R' && bk == 'N' || ak == 'N' && bk == 'R'
      var sw = ak == 'N'              # number on the left
      if sw
        r = a
        a = b
        b = r
      end
      self.chk(b, 'l')
      r = self.E('R')
      r.a = a.a
      if op == "+" || op == "-"
        c = self.wid(b)
        if op == "+"
          r.b = a.b == "0" ? c : f"({a.b} + {c})"
        elif sw
          r.a = f"(-{a.a})"
          r.b = f"({c} - {a.b})"
        else
          r.b = f"({a.b} - {c})"
        end
        return r
      elif op == "*" || op == "/" && !sw
        c = f" {op} {self.nar(b)}"
        if b.u == 'l'
          if op == "/"  self.err("cannot divide by a level")  end
          c += " / 255"
        end
        r.a = f"({a.a}{c})"
        r.b = a.b == "0" ? "0" : f"({a.b}{c})"
        return r
      end
    end
    c = self.FO.find(op)
    if c == nil  self.err("bad operands for " + op)  end
    return self.fop(c, a, b)
  end

  # function call, the name and the opening parenthesis are already read
  def call(name)
    var args = [], cl = [], na, i = 0, e, d, ru, a
    if !self.is(")")
      args.push(self.expr(0))
      while self.eat(",")  args.push(self.expr(0))  end
    end
    self.exp(")")
    na = size(args)
    var sig = self.BI.find(name)
    if sig == nil                           # extern Berry function
      e = self.glo.find(name)
      if e == nil || e.k != 'X'  self.err("unknown function " + name)  end
      while i < na
        cl.push(self.un(args[i], '*'))
        i += 1
      end
      return self.E('N', f'{name}({cl.concat(",")})')
    end
    var rk = sig[0]
    if rk == 'W'                            # shape function: phase [, [lo,] hi]
      if na < 1 || na > 3  self.err("bad arguments for " + name)  end
      a = args[0]
      var rg = ""
      i = 1
      while i < na
        rg += "," + self.un(args[i], '*')
        ru = args[i].u
        i += 1
      end
      if a.k == 'N'
        self.chk(a, 'l')
        e = self.E('N', f"anim_1d.wav({sig[1]},{self.wid(a)}{rg})", na == 1 ? 'l' : ru)
        e.w = na == 1
        return e
      elif a.k == 'R'
        d = self.tmp()
        self.p(f"anim_1d.wave({d.c},{sig[1]},{a.a},{a.b}{rg})")
      else
        a = self.fld(a)
        d = a.s != nil ? a : self.tmp()
        self.p(f"anim_1d.map({d.c},{a.c},{sig[1]}{rg})")
      end
      self.sp = d.s + 1
      return d
    end
    if rk == 'T'                            # ramp that makes one turn every `size`
      if na != 1  self.err("bad arguments for " + name)  end
      if self.ctx != 1  self.err(name + " not allowed here")  end
      e = self.E('R')
      e.a = f"anim_1d.tile(n,{self.un(args[0], 'p')})"
      e.b = "0"
      return e
    end
    if (name == "min" || name == "max") && na == 2 && (args[0].k != 'N' || args[1].k != 'N')
      return self.fop(name == "max" ? 3 : 4, args[0], args[1])
    end
    var fl = int(sig[1]), k = 2, ns = size(sig), opt = false
    if fl & 1
      if self.ctx != 1  self.err(name + " not allowed here")  end
      cl.push("t")
    end
    if fl & 2
      cl.push(str(self.seed))
      self.seed += 1
    end
    while k < ns
      var ak = sig[k]
      k += 1
      if ak == '|'
        opt = true
        continue
      end
      if i >= na
        if opt  break  end
        self.err("missing argument for " + name)
      end
      a = args[i]
      i += 1
      if ak == 'F'
        a = self.fld(a)
        if d == nil && a.s != nil  d = a  end
        cl.push(a.c)
      elif ak == 'R'
        if a.k == 'N'
          self.chk(a, 'l')
          cl.push("0")
          cl.push(self.wid(a))
        elif a.k == 'R'
          cl.push(a.a)
          cl.push(a.b)
        else
          self.err("bad argument for " + name)
        end
      elif ak == 'C' || ak == 'S' || ak == 'P'
        if a.k != ak  self.err("bad argument for " + name)  end
        cl.push(a.c)
      else
        cl.push(self.un(a, ak))
        ru = a.u
      end
    end
    if i < na  self.err("too many arguments for " + name)  end
    var c = f"anim_1d.{name}("
    if rk == 'F'
      if d == nil  d = self.tmp()  end
      self.p(f'{c}{d.c},{cl.concat(",")})')
      self.sp = d.s + 1
      return d
    end
    e = self.E(rk, f'{c}{cl.concat(",")})', rk == 'N' ? ru : nil)
    if (fl & 4) && na == 1
      e.u = 'l'
      e.w = true
    end
    return e
  end

end

# (solidified with the module, at the end of this file)
class DslTranspiler : DslExprParser
  #############################################################
  # Assignment: target [ '[' index ']' ] ( = | += | -= ) expression
  #############################################################
  def asg(e)
    var ix, k = e.k, t = e.c, c
    if self.eat("[")
      ix = self.un(self.expr(0), 'n')
      self.exp("]")
    end
    var op = self.tv
    if self.tt != 4 || op != "=" && op != "+=" && op != "-="  self.err("expected =")  end
    self.nx()
    var r = self.expr(0)
    if !e.m  self.err("cannot assign")  end
    if k == 'F'
      if ix == nil                              # whole field
        if op != "="
          r = self.fon(r)
          c = op == "+=" ? 0 : 1
          self.p(f"anim_1d.op({t},{t},{r.c},{c})")
        elif r.k == 'R'
          self.p(f"anim_1d.wave({t},0,{r.a},{r.b})")
        else
          self.p(f"anim_1d.copy({t},{self.fon(r).c})")
        end
        return
      end
      c = self.un(r, 'l')                       # one LED of a field
      if op == "="
        self.p(f"anim_1d.put({t},{ix},{c})")
      else
        if op == "-="  c = "-" + c  end
        self.p(f"anim_1d.add({t},{ix},{c})")
      end
      return
    end
    if ix != nil
      if k != 'A'  self.err("cannot index")  end
      t += f"[{ix}]"
      k = 'N'
    end
    if k == 'N'
      self.mrg(e.u, r.u)
      c = self.un(r, '*')
    elif r.k == k && op == "=" && (k == 'C' || k == 'P')
      c = r.c
    else
      self.err("type mismatch")
    end
    self.p(f"{t} {op} {c}")
  end

  #############################################################
  # Animations
  #############################################################
  # block of animation statements, the opening brace is already read
  def blk()
    var m = size(self.sc), bs = self.base
    self.dp += 1
    while !self.eat("}")
      self.sp = self.base
      self.stmt()
    end
    self.dp -= 1
    self.pop(m)
    self.base = bs
  end

  def sif()
    self.op("if " + self.un(self.expr(0), '*'))
    self.exp("{")
    self.blk()
    if self.eat("else")
      self.cl("else")
      self.ind += "  "
      if self.eat("if")
        self.sif()
      else
        self.exp("{")
        self.blk()
      end
    end
    self.cl("end")
  end

  # one animation statement
  def stmt()
    var v = self.id(), e, nm, c, s
    if v == "draw"
      e = self.expr(0)
      if e.k == 'C'
        s = e
        e = self.E('I')
        e.a = s
      end
      if e.k != 'I' || e.a.k == 'P' && e.b == nil  self.err("draw needs a color or an indexed palette")  end
      var l = [e.a.c, e.c, e.d != nil ? e.d.c : nil, self.eat("add") ? "1" : nil]
      s = e.b
      if s == nil
        while l[-1] == nil  l.pop()  end
      elif s.k == 'R'
        l.push(s.a)
        l.push(s.b)
      else
        l.push(s.c)
      end
      c = "anim_1d.paint(f"
      for a : l  c += "," + (a == nil ? "nil" : a)  end
      self.p(c + ")")
    elif v == "let"
      nm = self.id()
      self.exp("=")
      e = self.expr(0)
      c = e.k
      if c == 'N' || c == 'C'
        self.p(f"var {nm}_ = {e.c}")
        s = self.E(c, nm + "_", e.u)
        s.w = e.w
      elif c == 'F'
        s = self.E(c, e.c)
        if e.s != nil  self.base = e.s + 1  end     # keep this scratch field until the end of the block
      elif c == 'R' || c == 'P'
        s = e
      else
        self.err("cannot name this value")
      end
      self.dfl(nm, s)
    elif v == "every"
      c = self.un(self.expr(0), 't')
      var en = self.ne
      s = f"self.e{en}"
      self.mem.push(f"e{en}")
      self.ne += 1
      self.sta.push(s + " = nil")
      # Keep a fixed-step deadline. A late frame catches up at most five updates,
      # then drops the remaining backlog so a long pause cannot create a CPU burst.
      self.op("do")
      self.p(f"var e{en}p = {c}, e{en}n = 0, e{en}m = 5")
      self.op(f"if e{en}p <= 0")
      self.p(f"e{en}p = 1")                 # every 0 runs once per delivered frame
      self.p(f"e{en}m = 1")
      self.cl("end")
      self.op(f"if {s} == nil")
      self.p(f"{s} = t - e{en}p")            # run on the first frame
      self.cl("end")
      self.op(f"while t - {s} >= e{en}p && e{en}n < e{en}m")
      self.p(f"{s} += e{en}p")
      self.p(f"e{en}n += 1")
      self.exp("{")
      self.blk()
      self.cl("end")
      self.op(f"if t - {s} >= e{en}p")
      self.p(s + " = t")
      self.cl("end")
      self.cl("end")
    elif v == "if"
      self.sif()
    elif v == "for"
      nm = self.id()
      self.exp("in")
      # a `while` loop: a Berry `for` would create a range and an iterator at every frame.
      # loop_count() also reserves this loop's iterations from the per-frame budget.
      self.op("do")
      self.p(f"var {nm}_ = 0, {nm}_n = anim_1d.loop_count({self.un(self.expr(0), 'n')})")
      self.op(f"while {nm}_ < {nm}_n")
      s = size(self.sc)
      self.dfl(nm, self.E('N', nm + "_", 'n'))
      self.exp("{")
      self.blk()
      self.pop(s)
      self.p(f"{nm}_ += 1")
      self.cl("end")
      self.cl("end")
    elif v == "field" || v == "var"
      if self.dp > 1  self.err(v + " not allowed in a block")  end
      while true
        nm = self.id()
        c = f"self.{nm}_"
        self.mem.push(nm + "_")
        if v == "field"
          self.sta.push(c + " = bytes(-n)")
          self.rel.push(c + " = nil")
          s = self.E('F', c)
        else
          var top = self.o, sz
          self.o = self.sta
          self.ctx = 2
          if self.eat("[")
            sz = self.un(self.expr(0), 'n')
            self.exp("]")
          end
          e = self.eat("=") ? self.expr(0) : self.E('N', "0")
          self.o = top
          self.ctx = 1
          if e.k != 'C' || sz != nil  self.chk(e, '*')  end
          s = self.E(sz != nil ? 'A' : e.k, c, e.u)
          e = e.k == 'N' ? self.nar(e) : e.c
          self.sta.push(sz != nil ? f"{c} = anim_1d.arr({sz},{e})" : f"{c} = {e}")
          if sz != nil  self.rel.push(c + " = nil")  end
        end
        s.m = true
        self.dfl(nm, s)
        if !self.eat(",")  break  end
      end
    else
      self.asg(self.sym(v))
    end
  end

  # anim NAME [ ( param = default, ... ) ] { ... }   or   anim NAME = OTHER ( param = value, ... )
  def anim()
    var name = self.id(), g, e, pn
    if self.eat("=")                    # new instance of an existing animation
      g = self.sym(self.id())
      if g.k != 'M'  self.err("animation expected")  end
      self.p(f"var {name}_ = {g.b}()")
      self.exp("(")
      while !self.eat(")")
        pn = self.E('M', name + "_")
        pn.a = g.a
        self.asg(self.memb(pn))
        self.eat(",")
      end
      e = self.E('M', name + "_")
      e.a = g.a
      e.b = g.b
      self.dfg(name, e)
      return
    end
    self.chkn(name)
    var pm = {}, ps = [], ini = [], sta = [], bod = [], top = self.o
    self.loc = {}
    self.sc = []
    self.mem = []
    self.sta = sta
    self.rel = []
    self.smax = 0
    self.base = 0
    self.ne = 0
    self.dp = 0
    if self.eat("(")
      while !self.eat(")")
        pn = self.id()
        self.exp("=")
        e = self.expr(0)
        var k = e.k
        if k != 'C' && k != 'P'  self.chk(e, '*')  end
        pm[pn] = self.E(k, pn + "_", e.u)
        g = self.E(k, f"self.{pn}_", e.u)
        g.m = true
        self.dfl(pn, g)
        self.mem.push(pn + "_")
        ini.push(g.c + " = " + (k == 'N' ? self.nar(e) : e.c))
        ps.push(pn + ":" + (k == 'N' ? (e.u != nil ? e.u : 'n') : k))
        self.eat(",")
      end
    end
    self.exp("{")
    self.o = bod
    self.ctx = 1
    self.blk()
    self.o = top
    self.ctx = 0
    self.loc = nil
    var cn = name + "_c"
    self.p("")
    self.op(f"class {cn} : anim_1d.anim")
    if size(self.mem)  self.p("var " + self.mem.concat(","))  end
    if size(ps)
      self.p(f'static var P = "{ps.concat(",")}"')
      self.op("def init()")
      self.pl(ini)
      self.cl("end")
    end
    if size(sta)
      self.op("def start(n)")
      self.pl(sta)
      self.cl("end")
    end
    if size(self.rel)
      self.op("def stop()")
      self.pl(self.rel)
      self.cl("end")
    end
    self.op("def render(f,t,n)")
    var i = 0
    while i < self.smax
      self.p(f"var s{i} = anim_1d.tmp({i})")
      i += 1
    end
    self.pl(bod)
    self.cl("end")
    self.cl("end")
    self.p(f"var {name}_ = {cn}()")
    e = self.E('M', name + "_")
    e.a = pm
    e.b = cn
    self.dfg(name, e)
  end

  #############################################################
  # Sequences and triggers: compiled to a state machine `def (s,pc)` where `s` is the
  # runtime sequence object. It returns the time to wait, -1 to wait for a trigger, nil when done
  #############################################################
  def brk(d)    # end the current state, wait `d`, then continue with the next state
    self.st += 1
    self.p(f"s.pc = {self.st} return {d}")
    self.cl(f"elif pc == {self.st}")
    self.ind += "  "
  end

  # list of animation or sequence names, returns their Berry names
  def names()
    var l = [], g
    while self.tt == 1
      g = self.glo.find(self.tv)
      if g == nil || g.k != 'M' && g.k != 'Q'  break  end
      l.push(g.c)
      self.nx()
      if !self.eat(",")  break  end
    end
    return l
  end

  # block of sequence statements, the opening brace is already read
  def sblk()
    import string
    while !self.eat("}")
      var v = self.id(), l, c, s
      if v == "play" || v == "stop"
        l = self.names()
        var du, fa = "0", pl = v == "play"
        if pl
          if !size(l)  self.err("animation expected")  end
          if self.tt == 2 || self.is("(") || self.tt == 1 && string.find(self.SK, f" {self.tv} ") < 0
            du = self.un(self.expr(0), 't')
          end
        end
        if self.eat("fade")  fa = self.un(self.expr(0), 't')  end
        if pl
          for a : l  self.p(f"anim_1d.play({a},{fa})")  end
          if du == nil  continue  end
          self.brk(du)
        elif !size(l)
          l.push("nil")
        end
        for a : l  self.p(f"anim_1d.stop({a},{fa})")  end
      elif v == "wait"
        if self.tt == 1 && self.pk() == 34      # wait SOURCE "argument"
          s = self.id()
          self.p(f'anim_1d.wait(s,"{s}","{self.tv}")')
          self.nx()
          self.brk("-1")
        else
          self.brk(self.un(self.expr(0), 't'))
        end
      elif v == "repeat"
        if !self.is("{")
          c = self.un(self.expr(0), 'n')
          if self.nc > 3  self.err("too many nested repeat")  end
          s = f"s.c{self.nc}"       # the runtime sequence object has 4 counters
          self.p(s + " = 0")
        end
        self.brk("0")
        l = self.st
        self.exp("{")
        self.nc += 1
        self.sblk()
        self.nc -= 1
        if c != nil
          self.p(s + " += 1")
          self.p(f"if {s} < {c} s.pc = {l} return 0 end")
        else
          self.p(f"s.pc = {l} return 0")
        end
      elif v == "if"
        c = self.un(self.expr(0), '*')
        l = size(self.o)
        self.p("")
        self.exp("{")
        self.sblk()
        self.brk("0")
        self.o[l] += f"if !{c} s.pc = {self.st} return 0 end"
      elif v == "set"
        s = self.sym(self.id())
        self.exp(".")
        self.asg(self.memb(s))
      else
        self.err("unknown statement " + v)
      end
    end
  end

  # compile a sequence body to a function, `pre` is the Berry code that receives it
  def sq(pre, cx, loop)
    self.ctx = cx
    self.st = 0
    self.nc = 0
    self.p("")
    self.op(pre + "def (s,pc)")
    self.op("if pc == 0")
    self.exp("{")
    self.sblk()
    self.p(loop ? "s.pc = 0 return 0" : "return nil")
    self.cl("end")
    self.cl("end)")
    self.ctx = 0
  end

  #############################################################
  # Top level
  #############################################################
  def pal()
    import string
    var name = self.id(), cs = [], ps = [], np = 0, s = "", i = 0, n
    self.exp("=")
    self.exp("[")
    while !self.eat("]")
      if self.tt != 2 || self.tu != 'c'  self.err("color expected (0xRRGGBB)")  end
      cs.push(self.tv)
      self.nx()
      if self.eat("@")
        if self.tt != 2 || self.tu != 'l' && self.tu != 'n' || self.tv > 255  self.err("level expected (%)")  end
        ps.push(self.tv)
        self.nx()
        np += 1
      end
      self.eat(",")
    end
    n = size(cs)
    if n < 2 || np != 0 && np != n  self.err("palette needs 2 colors or more, all or none with a position")  end
    while i < n
      if np && i > 0 && ps[i] <= ps[i - 1]  self.err("palette positions must increase")  end
      s += string.format("%02X%06X", np ? ps[i] : i * 255 / (n - 1), cs[i] & 0xFFFFFF)
      i += 1
    end
    self.p(f'var {name}_ = bytes("{s}")')
    self.dfg(name, self.E('P', name + "_"))
  end

  # transpile the whole program, returns the Berry source
  def run()
    import string
    self.p("# " + string.replace(self.src, "\n", "\n# "))     # the program, as comments
    self.p("import anim_1d")
    self.p("anim_1d.begin(0x0200)")
    while self.tt != 0
      var v = self.id(), nm, e
      if v == "palette"
        self.pal()
      elif v == "anim"
        self.anim()
      elif v == "seq"
        nm = self.id()
        self.chkn(nm)
        self.sq(f"var {nm}_ = anim_1d.seq(", 3, self.eat("loop"))
        self.dfg(nm, self.E('Q', nm + "_"))
      elif v == "on"
        nm = self.id()
        if self.tt != 3  self.err("string expected")  end
        e = self.tv
        self.nx()
        self.sq(f'anim_1d.on("{nm}","{e}",', 4, false)
      elif v == "run"
        e = self.names()
        if !size(e)  self.err("animation expected")  end
        for a : e  self.p(f"anim_1d.play({a},0)")  end
      elif v == "let"
        nm = self.id()
        self.exp("=")
        e = self.expr(0)
        if e.k != 'C'  self.chk(e, '*')  end
        self.dfg(nm, e)
      elif v == "extern"
        nm = self.id()
        self.dfg(nm, self.E('X', nm))
      elif v == "berry" && self.tt == 3
        self.p(self.tv)
        self.nx()
      else
        self.err("unknown statement " + v)
      end
    end
    return self.o.concat("\n")
  end
end

# DSL source to Berry source (the program as comments, then the code), raises "dsl_error" with the line number on the first error
def anim_1d_dsl_transpile(src)
  import anim_1d_dsl
  return anim_1d_dsl.DslTranspiler(src).run()
end

#@ solidify:anim_1d_dsl,weak
var anim_1d_dsl = module("anim_1d_dsl")
anim_1d_dsl.DslTranspiler = DslTranspiler
anim_1d_dsl.transpile = anim_1d_dsl_transpile
return anim_1d_dsl
