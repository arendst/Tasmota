/* sedit - tiny highlighting editor for the Tasmota Scripter page.
   Enhances the existing <textarea id='t1'> in place: the textarea stays the only
   place that holds the text. Saving works like the Mac script editor: the full source
   (comments, indents) is kept as /<name>.tas on the device, the stripped version becomes
   /script.txt. Its second line ;<name>.tas tells which source it was made from.
   A device without a file system (ESP8266 1M) keeps one source, gzipped here, in flash. */
(function () {
  var d = document, T = d.getElementById('t1');
  if (!T || T._se) return;
  T._se = 1;
  var ROM = /&f/.test((d.currentScript || {}).src);     // source in flash instead of files
  var ml = T.maxLength;               // buffer size incl. terminating zero
  function el(tag, css, parent) {
    var e = d.createElement(tag);
    e.className = css;
    parent.appendChild(e);
    return e;
  }

  // theme: pick the palette from the textarea's background
  var rgb = getComputedStyle(T).backgroundColor.match(/\d+/g);
  var dark = +rgb[0] + +rgb[1] + +rgb[2] < 380;
  // c comment, k keyword, h section, x command, v other %variable%. As in the Mac editor numeric
  // things are red and strings green: n number and numeric variable, f numeric function,
  // s text and string variable, z string function. Unknown names keep the plain colour.
  var pal = dark ? 'c8a8a8a s86d986 nff8f80 k6cb6ff fffb454 hffe96b xd49be0 v9fc5c5 z4fd8c0'
                 : 'c777777 s0a7d28 nb3261e k0b4fc4 fb35c00 h7a6a00 x8a2ba8 v4a6a6a z00757a';
  var css = '.se{position:relative;height:60vh;min-height:200px;overflow:hidden;resize:vertical;text-align:left;' +
    'background:var(--c_csl);color:var(--c_csltxt);border:1px solid #8886}' +
    '.se *{box-sizing:border-box}' +
    '.se .g,.se pre,.se textarea{position:absolute;top:0;margin:0;border:0;padding:4px 6px;' +
    'font:12pt/1.35 Menlo,Consolas,monospace;tab-size:2;white-space:pre;letter-spacing:0}' +
    '.se .g{left:0;width:3.4em;text-align:right;opacity:.5}' +
    '.se .o{position:absolute;left:3.4em;right:0;top:0;bottom:0;overflow:hidden}' +
    '.se textarea{width:100%;height:100%;resize:none;outline:0;background:none;overflow:auto;' +
    '-webkit-text-fill-color:transparent;caret-color:var(--c_csltxt)}' +
    '.se textarea::selection{background:#48f6}' +
    '.se pre{color:' + (dark ? '#ddd' : '#222') + '}' +
    '.se .m{position:absolute;background:#fb08;outline:1px solid #fb0}' +
    '.sb button{width:auto;line-height:1.7;font-size:1em;padding:0 9px}' +
    '.sb{display:flex;flex-wrap:wrap;gap:8px;align-items:center;padding:4px 0}.sb input{flex:1;min-width:6em;padding:4px}.sb .fn{flex:0 1 11em}.sb span{white-space:nowrap}.sb select{width:8em;padding:4px}';
  pal.replace(/(\w) ?(\w{6})/g, function (_, k, c) { css += '.se .' + k + '{color:#' + c + '}'; });
  d.head.appendChild(d.createElement('style')).textContent = css;

  // layout: search bar, file bar, then a box holding gutter + (coloured pre below the textarea)
  var P = T.parentNode;
  function row() { var b = el('div', 'sb', P); P.insertBefore(b, T); return b; }
  function btn(text, title, fn) {
    var b = el('button', '', bar);
    b.type = 'button';                // must not submit the form
    b.textContent = text;
    b.title = title;
    b.onclick = fn;
  }
  var bar = row(), Q = el('input', '', bar), C = el('span', '', bar);
  btn('\u25b2', 'previous (Shift+Enter)', function () { find(1); });
  btn('\u25bc', 'next (Enter, Ctrl/Cmd+G)', function () { find(); });
  var R = el('input', '', bar);
  btn('\u21c4', 'replace this one (Enter)', function () { swap(); });
  btn('\u21c4 all', 'replace all', function () { swap(1); });
  btn(';', 'comment on/off (Ctrl/Cmd+/ or #)', function () { T.focus(); note(); });
  Q.placeholder = '\u2315 search or :line';
  Q.title = 'Ctrl/Cmd+F';
  R.placeholder = 'replace';
  bar = row();
  var L = el('select', '', bar), F = el('input', 'fn', bar);
  btn('\u2b07', 'save a copy on this computer', function () {
    var a = el('a', '', bar);
    a.href = URL.createObjectURL(new Blob([T.value]));
    a.download = F.value;
    a.click();
    a.remove();
  });
  var I = el('span', '', bar);
  F.title = 'source file on the device';
  F.value = 'script.tas';
  var B = d.createElement('div');
  B.className = 'se';
  P.insertBefore(B, T);
  var G = el('div', 'g', B), O = el('div', 'o', B), H = el('pre', '', O);
  O.appendChild(T);
  T.removeAttribute('style');
  T.wrap = 'off';
  // The limit applies to the stripped script, see info(). The page's own handlers read this
  // attribute, so raise it instead of removing it, and hide their now meaningless counter.
  T.setAttribute('maxlength', 1e6);
  var N = d.getElementById('charNum');
  if (N) N.style.display = 'none';
  T.spellcheck = false;
  T.autocapitalize = 'off';
  // the Tasmota page is a narrow inline-block: let it grow on wide screens
  for (var p = P; p && p != d.body; p = p.parentNode) if (p.tagName == 'DIV') p.style.width = 'min(96vw,1000px)';

  function esc(s) { return s.replace(/&/g, '&amp;').replace(/</g, '&lt;'); }
  function sp(c, s) { return s && c ? '<span class=' + c + '>' + esc(s) + '</span>' : esc(s); }
  // colour all matches of re (groups map to the classes in cls), escape the rest
  function col(s, re, cls) {
    var out = '', at = 0;
    s.replace(re, function () {
      var a = arguments, i = 1, pos = a[cls.length + 1];
      while (a[i] === undefined) i++;
      out += esc(s.slice(at, pos));
      at = pos + a[0].length;
      i = cls[i - 1];
      out += sp(i == 'w' ? kind(a[0], s[at]) : i == 'v' ? kind(a[0].replace(/^%[\d.]*|%$/g, '')) || i : i, a[0]);
    });
    return out + esc(s.slice(at));
  }
  // class of a name: the script's variables by their type in >D, then the built-in names
  var vars = {};
  var SF = /^(is[12]?|s|st|sb|hn|hxi?|mo|tc|rr|frnm|dvnm|frln|wsrs|smls|s2hms|gwr)$/,
    SV = /^(tstamp|g?topic|lu?ip|prefix[123])$/,
    NV = /^(upsecs|uptime|time|sunrise|sunset|t(per|set|init)|hours|mins|secs|w?day|month|year|epoch|eres|p?heap|stack|ram|slen|freq|micros|millis|loglvl|g(tmp|hum|prs)|mqtt[cds]|wifi[cds]|w[mr]|tbut)$/;
  function kind(n, next) {
    var m = n.match(/^(\w+)([(\[]?)/);
    if (!m) return '';
    n = m[1];
    return vars.hasOwnProperty(n) ? vars[n] : /[(\[]/.test(next || m[2]) ? (SF.test(n) ? 'z' : 'f') : SV.test(n) ? 's' : NV.test(n) ? 'n' : '';
  }
  var CODE = /("[^"\n]*"?)|(;.*)|(\b(?:if|then|else|endif|and|or|for|next|switch|case|ends|break|return)\b|^\s*[ptigmMI]:(?:p:)?)|(\b[A-Za-z_]\w*)|(\b(?:0x[\da-fA-F]+|\d+\.?\d*)\b)|(=?#\w+)/g;
  var TEXT = /(%[^%\s]+%)|("[^"\n]*"?)|(<\/?\w+|>)|(^\s*[$@&]?\w+(?=[(]))/g;

  function hl(src) {
    var web = 0;                      // inside a text section (>W, >w, >M, ...)?
    vars = {};
    // declarations: optional prefixes (p: t: g: M: ...), name=value; a quoted value makes it a string
    (src.match(/^>D.*(\n(?!>).*)*/m) || [''])[0].replace(/^[ \t]*(?:\w:)*([A-Za-z_]\w*)=[ \t]*("?)/gm, function (_, n, q) { vars[n] = q ? 's' : 'n'; });
    return src.split('\n').map(function (l) {
      var m;
      if (/^\s*;/.test(l)) return sp('c', l);
      if (/^>/.test(l)) {
        web = /^>[WwMJmHhj]/.test(l);
        return sp('h', l);
      }
      if (/^#/.test(l)) return sp('h', l);
      if (!web && (m = l.match(/^(.*?(?:^|\s))(=>|->|\+>|print\b)(.*)$/)) && !/[";]/.test(m[1]))
        return col(m[1], CODE, 'sckwnh') + sp('x', m[2]) + col(m[3], /(%[^%\s]+%)/g, 'v');
      return web ? col(l, TEXT, 'vskf') : col(l, CODE, 'sckwnh');
    }).join('\n');
  }

  var last, lines, busy, lost, saved, own;   // own: source file the text belongs to
  function scroll() {
    H.style.transform = 'translate(' + -T.scrollLeft + 'px,' + -T.scrollTop + 'px)';
    G.style.transform = 'translateY(' + -T.scrollTop + 'px)';
  }
  // same rules as SendTasmFile in the Mac editor: trim blanks and tabs, drop empty lines,
  // comment lines and the editor's own directives; trailing comments stay
  function strip(s) {
    return s.replace(/\r\n?/g, '\n').split('\n').map(function (l) { return l.replace(/^[ \t]+|[ \t]+$/g, ''); })
      .filter(function (l) { return l && !/^(;|IP=|SB=|UFILES=)/.test(l); }).join('\n') + '\n';
  }
  // the script as the device gets it, with the name of its source as second line
  function pack() { return strip(T.value).replace('\n', '\n;' + F.value + '\n'); }
  function info(msg) {
    var n = new Blob([pack()]).size, v = T.value.slice(0, T.selectionStart).split('\n');
    I.textContent = (msg || '') + ' ' + v.length + ':' + (v.pop().length + 1) + '  ' + n + '/' + (ml - 1);
    I.style.color = n >= ml ? 'red' : '';
    return n < ml;
  }
  function draw() {
    if (T.value !== last) {
      last = T.value;
      H.innerHTML = hl(last) + '\n';
      var n = last.split('\n').length, s = '';
      if (n != lines) {
        for (var i = 1; i <= n; i++) s += i + '\n';
        G.textContent = s;
        lines = n;
      }
      count();
    }
    scroll();
    info();
  }

  function ins(s) { s ? d.execCommand('insertText', false, s) : d.execCommand('delete'); }   // keeps native undo
  function put(a, b, s) { T.focus(); T.setSelectionRange(a, b); if (a != b || s) ins(s); }

  // search ignores case; the hit is marked in the coloured layer, so the focus can stay in the search field
  function count(i) {
    var q = Q.value.toLowerCase(), v = T.value.toLowerCase();
    C.textContent = !q || /^:\d*$/.test(q) ? '' : (i >= 0 ? v.slice(0, i).split(q).length + '/' : '') + (v.split(q).length - 1);
  }
  function mark(i, n) {
    var w = d.createTreeWalker(H, 4), r = d.createRange(), at = 0, t, l, o = H.getBoundingClientRect(), m = H.querySelector('.m');
    if (m) m.remove();
    while ((t = w.nextNode())) {
      l = t.length;
      if (i >= at && i < at + l) r.setStart(t, i - at);
      if (i + n > at && i + n <= at + l) { r.setEnd(t, i + n - at); break; }
      at += l;
    }
    r = r.getBoundingClientRect();
    m = el('div', 'm', H);
    m.style.cssText = 'left:' + (r.left - o.left) + 'px;top:' + (r.top - o.top) + 'px;width:' + r.width + 'px;height:' + r.height + 'px';
    T.scrollTop = r.top - o.top - T.clientHeight / 2;
    T.scrollLeft = r.right - o.left > T.clientWidth ? r.left - o.left - T.clientWidth / 2 : 0;
    scroll();
  }
  function find(back) {
    var q = Q.value.toLowerCase(), v = T.value.toLowerCase(), i, f = d.activeElement, m;
    if (!q) return Q.focus();
    if ((m = q.match(/^:(\d+)$/))) {  // :123 = go to line
      m = Math.max(1, Math.min(m[1], lines));
      i = v.split('\n').slice(0, m - 1).join('\n').length + (m > 1);
      T.focus();
      T.setSelectionRange(i, i);
      T.scrollTop = (m - 1) * H.offsetHeight / (lines + 1) - T.clientHeight / 2;
      return scroll();
    }
    i = back ? (T.selectionStart ? v.lastIndexOf(q, T.selectionStart - 1) : -1) : v.indexOf(q, T.selectionEnd);
    if (i < 0) i = back ? v.lastIndexOf(q) : v.indexOf(q);
    count(i);
    if (i < 0) return;
    T.setSelectionRange(i, i + q.length);
    if (f && f != d.body) f.focus();  // Safari moves the focus with the selection
    mark(i, q.length);
    info();
    return 1;
  }
  function swap(all) {
    var q = Q.value, v = T.value, a = T.selectionStart, b = T.selectionEnd, f = d.activeElement, y = T.scrollTop, n = 0, t;
    if (!q) return Q.focus();
    if (all) {
      t = v.replace(new RegExp(q.replace(/[.*+?^${}()|[\]\\]/g, '\\$&'), 'gi'), function () { n++; return R.value; });
      if (n) {
        put(0, v.length, t);
        T.setSelectionRange(a, a);
        T.scrollTop = y;
      }
      C.textContent = n + ' \u2713';
    } else {
      if (v.slice(a, b).toLowerCase() == q.toLowerCase()) put(a, b, R.value);
      find();
    }
    if (f && f != d.body) f.focus();
  }

  // whole lines touched by the selection: [start, end, text]
  function rows() {
    var v = T.value, a = v.lastIndexOf('\n', T.selectionStart - 1) + 1, e = T.selectionEnd, b;
    if (!T.selectionStart) a = 0;
    if (e > T.selectionStart && v[e - 1] == '\n') e--;
    b = v.indexOf('\n', e);
    if (b < 0) b = v.length;
    return [a, b, v.slice(a, b)];
  }
  function note() {                   // comment lines on or off
    var r = rows(), s = T.selectionStart, one = s == T.selectionEnd, t = r[2];
    t = /^[ \t]*[^; \t\n]/m.test(t) ? t.replace(/^([ \t]*)(?=[^ \t\n])/gm, '$1; ') : t.replace(/^([ \t]*); ?/gm, '$1');
    if (t == r[2]) return;
    put(r[0], r[1], t);
    one ? T.setSelectionRange(s = Math.max(r[0], s + t.length - r[2].length), s) : T.setSelectionRange(r[0], r[0] + t.length);
  }
  function move(up) {                 // swap the lines with the one above or below
    var r = rows(), v = T.value, a = r[0], b = r[1], t = r[2], p;
    if (up ? !a : b == v.length) return;
    if (up) {
      p = a > 1 ? v.lastIndexOf('\n', a - 2) + 1 : 0;
      put(p, b, t + '\n' + v.slice(p, a - 1));
    } else {
      p = v.indexOf('\n', b + 1);
      if (p < 0) p = v.length;
      put(a, p, v.slice(b + 1, p) + '\n' + t);
      p = a + p - b;
    }
    T.setSelectionRange(p, p + t.length);
  }
  function twice() {                  // duplicate the lines
    var r = rows(), s = T.selectionStart, e = T.selectionEnd, n = r[2].length + 1;
    put(r[1], r[1], '\n' + r[2]);
    T.setSelectionRange(s + n, e + n);
  }

  // file as text, '' if missing. The ESP8266 server now and then stalls in the middle of an
  // answer: give up after a while and retry. Rejects if all tries fail (missing != unreadable).
  function get(u, n) {
    return fetch(u, { cache: 'no-store', signal: AbortSignal.timeout(6000) }).then(function (r) { return r.ok ? r.text() : ''; })
      .catch(function (e) { if (n > 1) throw e; return get(u, (n || 0) + 1); });
  }
  // /ufs/* answers without "Connection: close", but the device closes the connection anyway.
  // Safari then sends the next POST into the dead connection and does not repeat it. So save()
  // reads no /ufs file, and a failed POST is repeated: it writes the same content again.
  function post(u, name, text, more, n) {
    var f = new FormData();
    for (var k in more) f.append(k, more[k]);
    f.append(name, new Blob([text], { type: 'text/plain' }), name);
    return fetch(u, { method: 'POST', body: f, signal: AbortSignal.timeout(15000) })
      .catch(function (e) { if (n > 1) throw e; return post(u, name, text, more, (n || 0) + 1); })
      .then(function (r) { if (r && !r.ok) throw r.status; });
  }
  // Flash store: 'SCE1', length (2 bytes, low first), gzip data. gzip brings its own checksum.
  function pipe(data, how) { return new Response(new Blob([data]).stream().pipeThrough(how)); }
  function romGet() {
    return fetch('/se.src', { cache: 'no-store', signal: AbortSignal.timeout(9000) }).then(function (r) {
      if (!r.ok) throw r.status;
      return r.arrayBuffer();
    }).then(function (b) {
      b = new Uint8Array(b);
      var n = b[4] + b[5] * 256;
      if (b[0] != 83 || b[1] != 67 || b[2] != 69 || b[3] != 49 || n > b.length - 6) return '';
      // damaged, for example half overwritten by an update: the same as no source
      return pipe(b.slice(6, 6 + n), new DecompressionStream('gzip')).text().catch(function () { return ''; });
    });
  }
  function romPut(src) {
    return pipe(src, new CompressionStream('gzip')).arrayBuffer().then(function (z) {
      var n = z.byteLength;
      if (n > 8186) throw 'source too large, packed ' + n + '/8186';
      return post('/se.src', 'src', new Blob([new Uint8Array([83, 67, 69, 49, n & 255, n >> 8]), z]));
    }).then(romGet).then(function (t) { if (t !== src) throw 'not written'; });
  }
  // names of all .tas files, and their sizes in files.size; also resets the upload folder to the root
  function files() {
    if (ROM) return Promise.resolve([]);
    return get('/ufsd?dir=1').then(function (h) {
      var a = [];
      if (!h) throw 'no file system';
      files.size = {};
      h.replace(/file='([^']+\.tas)'>[^<]*<\/a>\s+(?:\S*T\S*\s+)?(\d+)/g, function (_, n, z) { a.push(n); files.size[n] = +z; });
      return a;
    });
  }
  function save() {                   // save and stay on the page
    if (busy) return info('\u2026');
    // LittleFS on the ESP8266 allows 31 characters including the leading slash
    var n = F.value = F.value.replace(/\.tas$/, '').replace(/[^\w.-]/g, '_').slice(0, 26) + '.tas';
    if (lost && !confirm(lost + ' could not be read. Save anyway?')) return;
    if (!info()) return alert('script > ' + (ml - 1) + ' bytes');
    var c = d.getElementById('c1'), more = { save: 1 }, src = T.value, txt = pack(), len = new Blob([src]).size, step = 'list: ';
    if (c && c.checked) more.c1 = 1;
    busy = 2;                         // 2 = saving: warn when the page is left half way
    info('\u2026 saving');
    files().then(function (a) {
      if (ROM ? !own && !confirm('Replace the script on the device?') :
        n != own && a.indexOf(n) >= 0 && !confirm('Overwrite ' + n + ' on the device?')) throw 'not saved';
      step = n + ': ';
      if (ROM) return romPut(src);
      return post('/ufsu?fsz=' + len, n, src).then(files).then(function () {
        if (files.size[n] !== len) throw 'not written'; // disk full or write error: keep the old script.txt
      });
    }).then(function () {
      step = 'script: ';
      return post('/tu', 't1', txt, more);
    }).then(function () { own = n; saved = src; lost = 0; list(); busy = 0; info('\u2713'); },
      function (e) { busy = 0; info('\u2717 ' + step + e); });
  }
  function show(text, name, from) {   // put a file into the editor
    T.value = saved = text;
    F.value = name;
    own = from ? name : '';           // '' = not from this device: ask before overwriting
    T.setSelectionRange(0, 0);
    T.scrollTop = 0;
    draw();
  }
  // open: show the commented source the active script was made from
  function open() {
    var act = T.value, n;
    busy = 1;                         // no saving before the source is there
    saved = act;
    (ROM ? Promise.resolve('') : get('/ufs/script.txt')).then(function (t) {   // raw file: the page decodes &nbsp; and friends
      act = t || act;
      n = (act.match(/^.*\n;(\S+\.tas)\n/) || [0, 'script.tas'])[1];
      return ROM ? romGet() : get('/ufs/' + n);
    }).then(function (src) {
      if (T.value !== saved) return;                    // already typing
      var same = strip(src), x = d.createElement('textarea');
      if (ROM) { x.innerHTML = same; same = x.value; }  // only the decoded script is at hand
      var ok = src && (same === strip(act) || confirm(n + ' differs from the active script. Load it?'));
      show(ok ? src : act, n, ok || !src);
    }).catch(function () { lost = n || 'script.txt'; info('\u2717 ' + lost); })
      .then(list).then(function () { busy = 0; });
  }

  T.addEventListener('keydown', function (e) {
    var k = e.key, s = T.selectionStart, v = T.value, a, t;
    if (k == 'Tab') {
      e.preventDefault();
      if (s == T.selectionEnd && !e.shiftKey) return ins('  ');
      a = v.lastIndexOf('\n', s - 1) + 1;               // indent / outdent whole lines
      t = v.slice(a, T.selectionEnd);
      T.setSelectionRange(a, T.selectionEnd);
      t = e.shiftKey ? t.replace(/^ {1,2}/gm, '') : t.replace(/^/gm, '  ');
      t ? ins(t) : d.execCommand('delete');
      T.setSelectionRange(a, a + t.length);
    } else if (k == 'Enter' && !e.isComposing) {
      e.preventDefault();
      ins('\n' + v.slice(v.lastIndexOf('\n', s - 1) + 1, s).match(/^\s*/)[0]);
    } else if (e.altKey && /^Arrow(Up|Down)$/.test(k)) {
      e.preventDefault();
      move(k == 'ArrowUp');
    } else if ((e.ctrlKey || e.metaKey) && !e.altKey) {
      // on a German keyboard / is Shift+7, and # has a key of its own
      if (/^[\/#]$/.test(k) || e.shiftKey && e.code == 'Digit7') { e.preventDefault(); note(); }
      if (k == 'd') { e.preventDefault(); twice(); }
    }
  });
  B.parentNode.addEventListener('keydown', function (e) {
    if (e.ctrlKey || e.metaKey) {
      if (e.key == 's') { e.preventDefault(); save(); }
      if (e.key == 'g' || e.key == 'G') { e.preventDefault(); find(e.shiftKey); }
      if (e.key == 'f') {
        e.preventDefault();
        var t = T.value.slice(T.selectionStart, T.selectionEnd);
        if (e.target == T && t && !/\n/.test(t)) Q.value = t;
        count();
        Q.focus();
        Q.select();
      }
    }
  });
  Q.onkeydown = function (e) {
    if (e.key == 'Enter') { e.preventDefault(); find(e.shiftKey); }   // must not submit the form
    if (e.key == 'Escape') T.focus();
  };
  R.onkeydown = function (e) {
    if (e.key == 'Enter') { e.preventDefault(); swap(); }
    if (e.key == 'Escape') T.focus();
  };
  Q.oninput = function () { count(); };
  T.addEventListener('input', draw);
  T.addEventListener('scroll', scroll);
  d.addEventListener('selectionchange', function () { if (d.activeElement == T) info(); });
  // the page's example picker replaces the text through innerHTML, which fires no input event
  new MutationObserver(draw).observe(T, { childList: true, characterData: true, subtree: true });
  // scripts to load: sources on the device, and examples from the repository. The browser
  // fetches the latter itself, and only asks GitHub when the user picks that entry.
  var REPO = 'gemu2015/Sonoff-Tasmota', DIR = 'tasmota/scripting', REF = 'universal', repo = [];
  function list() {
    return files().then(function (a) {
      L.length = 0;
      L.add(new Option('Load \u2026', ''));
      a.forEach(function (n) { L.add(new Option(n, '/ufs/' + n)); });
      L.add(new Option('Computer \u2026', '#'));
      if (!repo.length) L.add(new Option('GitHub \u2026', '*'));
      repo.forEach(function (f) { L.add(new Option('GitHub: ' + f.name, f.download_url)); });
    }).catch(function (e) { info('\u2717 ' + e); });
  }
  function web(u) {
    return fetch(u, { referrerPolicy: 'no-referrer' }).then(function (r) { if (!r.ok) throw 'GitHub ' + r.status; return r; });
  }
  L.onchange = function () {
    var u = L.value, n = u.split('/').pop(), dev = /^\/ufs/.test(u);
    L.selectedIndex = 0;
    if (!u || busy) return;
    if (u == '#') {
      var c = d.createElement('input');
      c.type = 'file';
      c.onchange = function () {
        var f = c.files[0];
        if (f && (T.value === saved || confirm('Discard unsaved changes?')))
          f.text().then(function (t) { lost = 0; show(t.replace(/\r\n?/g, '\n'), f.name); });
      };
      return c.click();
    }
    if (u == '*') {
      info('\u2026');
      return web('https://api.github.com/repos/' + REPO + '/contents/' + DIR + '?ref=' + REF)
        .then(function (r) { return r.json(); }).then(function (a) {
          repo = a.filter(function (f) { return /\.tas$/.test(f.name); });
          return list();
        }).then(function () { info(repo.length + ' \u2713'); L.focus(); if (L.showPicker) try { L.showPicker(); } catch (e) { } })
        .catch(function (e) { info('\u2717 ' + e); });
    }
    if (T.value !== saved && !confirm('Discard unsaved changes?')) return;
    (dev ? get(u) : web(u).then(function (r) { return r.text(); })).then(function (t) {
      if (!t) throw n;
      lost = 0;
      show(t.replace(/\r\n?/g, '\n'), n, dev);          // not active before it is saved
    }).catch(function (e) { info('\u2717 ' + e); });
  };
  F.oninput = function () { info(); };
  F.onkeydown = function (e) { if (e.key == 'Enter') e.preventDefault(); };

  addEventListener('beforeunload', function (e) { if (busy > 1 || T.value !== saved) e.preventDefault(); });
  window.scrsav = save;               // the page's Save button
  draw();
  open();
})();
