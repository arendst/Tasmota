# Stand-in for the Tasmota `webserver` module, for anim_1d_webui_test.be:
# a test sets the request arguments in `args`, calls a route, and reads what was sent in `out`.

var webserver = module("webserver")
webserver.BUTTON_MANAGEMENT = 4
webserver.args = {}           # arguments of the request
webserver.out = ""            # content sent
webserver.mime = nil          # content type given to content_open()
webserver.allow = true        # answer of check_privileged_access()
webserver.routes = {}         # uri -> handler

webserver.on = def (uri, f)  webserver.routes[uri] = f  end
webserver.check_privileged_access = def ()  return webserver.allow  end
webserver.has_arg = def (k)  return webserver.args.contains(k)  end
webserver.arg = def (k)  return webserver.args.find(k, "")  end
webserver.content_start = def (title)  webserver.out += "<title>" + title + "</title>"  end
webserver.content_send = def (s)  webserver.out += s  end
webserver.content_send_style = def ()  end
webserver.content_button = def (b)  end
webserver.content_stop = def ()  end
webserver.content_open = def (code, mime)  webserver.mime = mime  end
webserver.content_close = def ()  end
webserver.html_escape = def (s)
  import string
  s = string.replace(s, "&", "&amp;")
  s = string.replace(s, "<", "&lt;")
  s = string.replace(s, ">", "&gt;")
  s = string.replace(s, '"', "&quot;")
  return string.replace(s, "'", "&#39;")
end

# call the handler of `uri` with these arguments and return what it sent
webserver.request = def (uri, args)
  webserver.args = args
  webserver.out = ""
  webserver.mime = nil
  webserver.routes[uri]()
  return webserver.out
end

return webserver
