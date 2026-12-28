# anim_1d_webui - web page of the Animation DSL: edit a program, transpile it, run it
#
# `import anim_1d_webui` creates the page, once: a button "LED Anim-1D Editor" in
# the Tools menu of the Tasmota web interface, and the page `/anim_1d`.
# The firmware imports it at boot when it has the transpiler (USE_BERRY_ANIM_1D_DSL)
# and the web server.
#
# The page runs code on the device. Like every Tasmota page that changes something,
# it answers only after `webserver.check_privileged_access()`: with a web password set,
# the browser must be logged in.
#
# The page has a button that opens the LED Anim-1D Studio, a web page outside of the
# device where programs are tried on a simulated strip. The studio sends a program back
# to this page, which runs it: the request to the device still comes from this page.
# The address of the studio is `BERRY_ANIM_1D_STUDIO_URL` (be_anim_1d_ntv.c);
# `anim_1d_webui.studio = "http://..."` replaces it until the next restart.
#
# A program that runs from this page is kept for the boot, in a file whose name says on which
# strip it runs (see `anim_1d.file()`): `anim_1d.be` for WS2812-1, `anim_1d_ch2_60.be` for 60 LEDs
# on WS2812-2. "Stop Animation" removes it. The firmware starts it at boot (`anim_1d.boot()`).
#
# This file is solidified in the firmware. For this reason a function reads no global
# but `tasmota` (the native class `anim_1d_ntv` is read through `global`), and modules
# are imported in the function that uses them.

# (solidified with the module, at the end of this file)
class anim_1d_webui
  var dsl             # the program shown in the editor: the last one that was sent
  var studio          # address of the studio; nil for the one of the firmware (BERRY_ANIM_1D_STUDIO_URL)

  static var DEFAULT =
    "# Moving red eye - Cylon style\n"
    "anim eye {\n"
    "  let pos = sin(saw(5s), 0.5px, len - 0.5px)   # from one end to the other and back\n"
    "  draw 0xFF0000 * blob(pos, 3px, 2px)          # 3 LEDs, with 2 LEDs of shading around\n"
    "}\n"
    "\n"
    "run eye\n"

  def init()
    self.dsl = self.DEFAULT
    tasmota.add_driver(self)
    if tasmota.is_network_up()
      self.web_add_handler()      # the `web_add_handler` event is not sent again once the network is up
    end
  end

  # button in the Tools menu
  def web_add_console_button()
    import webserver
    webserver.content_send("<p></p><form style='display:block' action='anim_1d' method='get'><button>LED Anim-1D Editor</button></form>")
  end

  def web_add_handler()
    import webserver
    webserver.on("/anim_1d", / -> self.handle_request())
  end

  # remove the program kept for the boot
  def forget()
    import anim_1d
    import path
    var k
    while (k := anim_1d.kept()) != nil
      if !path.remove(anim_1d.dir + k[0])  break  end
    end
  end
  # keep `code` for the boot, on strip `ch` of `leds` LEDs, instead of the program kept before;
  # returns the name of the file
  def keep(code, ch, leds)
    import anim_1d
    self.forget()
    var name = anim_1d.file(ch, leds)
    var f = open(anim_1d.dir + name, "w")
    f.write(code)
    f.close()
    return name
  end
  # GET: the page. POST with `action`: "run" (transpile `dsl` and run it), "transpile", "stop",
  # or "berry" (run `code`, the Berry code that the studio generated from `dsl`); "run" and "berry"
  # run on strip `ch` (`leds` LEDs) and keep the program for the boot, "stop" removes it.
  # The answer is JSON: `message` or `error`, `berry` (the generated code), `kept` (the file kept)
  def handle_request()
    import webserver
    if !webserver.check_privileged_access()  return  end
    if !webserver.has_arg("action")
      self.page_main()
      return
    end
    import json
    var action = webserver.arg("action"), r = {}
    try
      if action == "stop"
        import anim_1d
        anim_1d.begin()                       # an empty program: the strip goes black
        self.forget()
        r["message"] = "Animation stopped"
        r["kept"] = ""
      else
        self.dsl = webserver.arg("dsl")
        var code
        if action == "berry"
          code = webserver.arg("code")
        else
          import anim_1d_dsl
          code = anim_1d_dsl.transpile(self.dsl)
          r["berry"] = code
        end
        if action == "run" || action == "berry"
          import anim_1d
          var ch = webserver.has_arg("ch") ? int(webserver.arg("ch")) : 1
          var leds = webserver.has_arg("leds") ? int(webserver.arg("leds")) : nil
          anim_1d.channel(ch, leds)
          compile(code)()
          r["kept"] = self.keep(code, ch, leds)
          r["message"] = f"Animation started on WS2812-{ch}"
        else
          r["message"] = "Transpiled"
        end
      end
    except .. as e, m
      r["error"] = f"{e}: {m}"
    end
    webserver.content_open(200, "application/json")
    webserver.content_send(json.dump(r))
    webserver.content_close()
  end

  # Each string below is sent on its own, and is kept short: the solidifier cuts a string
  # constant whose name, where every character but letters and digits counts for 4,
  # is longer than about 750 characters (measure_size.sh checks it).
  def page_main()
    import webserver
    webserver.content_start("LED Anim-1D Editor")
    webserver.content_send_style()
    webserver.content_send(
      "<style>"
      "body>div{width:calc(100% - 20px) !important;max-width:1200px !important;display:block !important;box-sizing:border-box !important;}"
      ".a1d{min-width:350px;padding:10px;}")
    webserver.content_send(
      ".a1d textarea{width:100%;font-family:monospace;font-size:12px;border:1px solid var(--c_frm);padding:8px;background:var(--c_intxt);box-sizing:border-box;}"
      "#dsl{min-height:300px;color:#b19cd9;}"
      "#out{min-height:200px;color:#fb1;}")
    webserver.content_send(
      ".tc{position:relative;}"
      ".cp{position:absolute;top:8px;right:0;width:20px;height:20px;cursor:pointer;}"
      ".cp::before,.cp::after{content:'';position:absolute;width:10px;height:10px;}")
    webserver.content_send(
      ".cp::before{top:2px;left:2px;border-left:2px solid var(--c_txt);border-top:2px solid var(--c_txt);}"
      ".cp::after{top:6px;left:6px;border:2px solid var(--c_txt);}")
    webserver.content_send(
      "#st{padding:8px;margin:5px 0;border:1px solid var(--c_btnsv);color:var(--c_btnsv);background:#e6ffe6;white-space:pre-wrap;}"
      "#st.er{border-color:var(--c_btnrst);color:var(--c_btnrst);background:#ffe6e6;}")
    webserver.content_send(
      "button:disabled{opacity:0.5;cursor:not-allowed;}"
      "</style>"
      "<div class='a1d'>"
      "<h3>Animation program</h3>"
      "<div class='tc'><textarea id='dsl' spellcheck='false'>")
    webserver.content_send(webserver.html_escape(self.dsl))
    webserver.content_send(
      "</textarea><div class='cp' onclick='cp(\"dsl\")' title='Copy the program'></div></div>"
      "<div id='st'>Ready</div>")
    # the strip: the configured WS2812 channels, and the program kept for the boot
    import anim_1d
    import gpio
    var k = anim_1d.kept(), ch = k != nil ? k[1] : 1, leds = k != nil && k[2] != nil ? k[2] : 60, i = 0
    webserver.content_send("<p>Strip <select id='ch' onchange='sl()'>")
    while i < 8
      if gpio.pin_used(gpio.WS2812, i)
        var sel = i + 1 == ch ? " selected" : ""
        webserver.content_send(f"<option value='{i + 1}'{sel}>WS2812-{i + 1}</option>")
      end
      i += 1
    end
    webserver.content_send(f"</select> LEDs <input id='ld' type='number' min='1' value='{leds}' style='width:6em'></p>")
    var kn = k != nil ? k[0] : "none"
    webserver.content_send(f"<p>Kept for the boot: <span id='kp'>{kn}</span></p>")
    webserver.content_send(
      "<p></p><button onclick='act(\"run\")' class='button bgrn'>Transpile &amp; Run</button>"
      "<p></p><button onclick='act(\"transpile\")' class='button'>Transpile Only</button>")
    webserver.content_send("<p></p><button onclick='act(\"stop\")' class='button'>Stop Animation</button>")
    import global
    var url = self.studio
    if url == nil  url = global.anim_1d_ntv.studio()  end
    webserver.content_send(f"<p></p><button id='os' data-u='{webserver.html_escape(url)}' onclick='os()' class='button'>Open LED Anim-1D Studio</button>")
    webserver.content_send(
      "<h3>Generated Berry code</h3>"
      "<div class='tc'><textarea id='out' readonly></textarea>")
    webserver.content_send(
      "<div class='cp' onclick='cp(\"out\")' title='Copy the Berry code'></div></div>"
      "</div>")
    webserver.content_button(webserver.BUTTON_MANAGEMENT)
    webserver.content_send(
      "<script>"
      "function st(m,e){var s=eb('st');s.className=e?'er':'';s.textContent=m;}"
      "function dis(d){document.querySelectorAll('.a1d button').forEach(function(y){y.disabled=d;});}"
      "function sl(){eb('ld').disabled=eb('ch').value=='1';}")
    # act('berry') runs the code of `out`, which came from the studio; `end(message, error)`
    # shows the result and, in that case, tells it to the studio
    webserver.content_send(
      "function act(a){"
        "var f=new FormData(),x=new XMLHttpRequest();"
        "function end(m,e){st(m,e);if(a=='berry'&&sw)sw.postMessage({anim_1d:'result',msg:m,error:!!e},so);}"
        "dis(true);"
        "st('Processing...');")
    webserver.content_send(
        "f.append('action',a);"
        "if(a!='stop')f.append('dsl',eb('dsl').value);"
        "if(a=='berry')f.append('code',eb('out').value);"
        "f.append('ch',eb('ch').value);f.append('leds',eb('ld').value);"
        "x.open('POST','/anim_1d',true);")
    webserver.content_send(
        "x.onreadystatechange=function(){"
          "if(x.readyState!=4)return;"
          "dis(false);"
          "if(x.status!=200){end('Network error: '+x.status,1);return;}"
          "var r;")
    webserver.content_send(
          "try{r=JSON.parse(x.responseText);}catch(e){end('Invalid response',1);return;}"
          "if(r.berry!==undefined)eb('out').value=r.berry;"
          "if(r.kept!==undefined)eb('kp').textContent=r.kept||'none';"
          "if(r.error)end(r.error,1);else end(r.message);"
        "};"
        "x.send(f);"
      "}")
    # The studio: `os()` opens it, `sw` is its window and `so` its origin. It sends back a program
    # and the Berry code generated from it, which is run at once. A message is accepted only
    # from the window that this page opened, and only while that window shows the studio.
    webserver.content_send(
      "var sw,so;"
      "function os(){"
        "var u=eb('os').dataset.u;"
        "so=new URL(u).origin;"
        "sw=window.open(u+'#device='+encodeURIComponent(location.origin));"
      "}")
    webserver.content_send(
      "window.addEventListener('message',function(e){"
        "var d=e.data;"
        "if(!sw||e.source!==sw||e.origin!==so||!d||typeof d.berry!='string'||typeof d.dsl!='string')return;"
        "eb('dsl').value=d.dsl;"
        "eb('out').value=d.berry;"
        "act('berry');"
      "});")
    webserver.content_send(
      "function cp(i){"
        "var t=eb(i);t.select();t.setSelectionRange(0,99999);"
        "try{document.execCommand('copy');st('Copied');}catch(e){st('Copy failed',1);}"
      "}"
      "sl();"
      "</script>")
    webserver.content_stop()
  end
end

# `import anim_1d_webui` returns the page object instead of the module
def anim_1d_webui_init(m)
  return m.ui()
end

#@ solidify:anim_1d_webui_module,weak
var anim_1d_webui_module = module("anim_1d_webui")
anim_1d_webui_module.ui = anim_1d_webui
anim_1d_webui_module.init = anim_1d_webui_init

return anim_1d_webui_module
