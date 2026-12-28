# Generated from chap_4_35_color_pattern_meter_random.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc VU-meter with random level using custom Berry function
# 
# # Berry code can be embedded. It is copied unchanged to the generated code.
# berry """
# # pseudo-random generator, returns a value in range 0..255
# def rand_meter(time_ms)
#   return (time_ms * 40503) & 0xFF
# end
# """
# 
# # Declare the Berry function so that it can be called in expressions
# extern rand_meter
# 
# palette vue_meter_palette = [
#   0x00FF00 @ 0        # Green
#   0x00FF00 @ 143
#   0xFFFF00 @ 164      # Yellow
#   0xFFFF00 @ 207
#   0xFF0000 @ 228      # Red
#   0xFF0000 @ 255
# ]
# 
# anim back {
#   # `scale` maps the value returned by the function, 0 to 255, to a position on the strip.
#   # (the language also has `rand()`: `rand(len)` would do without Berry code)
#   let level = scale(rand_meter(t), 0, 255, 0, len)
#   draw vue_meter_palette[x] * bar(0, level)
# 
#   # A mark that shows the highest recent level. `var` declares a value that is kept
#   # from frame to frame: the mark is pushed up by the level, and falls slowly.
#   var peak = 0px
#   every 20ms { peak = peak - 0.3px }
#   if level > peak { peak = level }
#   draw 0xFF0000 * bar(peak - 1px, peak)
# }
# 
# run back
# 
import anim_1d
anim_1d.begin(0x0200)

# pseudo-random generator, returns a value in range 0..255
def rand_meter(time_ms)
  return (time_ms * 40503) & 0xFF
end

var vue_meter_palette_ = bytes("0000FF008F00FF00A4FFFF00CFFFFF00E4FF0000FFFF0000")

class back_c : anim_1d.anim
  var peak_,e0
  def start(n)
    self.peak_ = 0
    self.e0 = nil
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var level_ = anim_1d.scale(rand_meter(t),0,255,0,(n << 8))
    anim_1d.bar(s0,0,level_)
    anim_1d.paint(f,vue_meter_palette_,nil,s0,nil,256,0)
    do
      var e0p = 20, e0n = 0, e0m = 5
      if e0p <= 0
        e0p = 1
        e0m = 1
      end
      if self.e0 == nil
        self.e0 = t - e0p
      end
      while t - self.e0 >= e0p && e0n < e0m
        self.e0 += e0p
        e0n += 1
        self.peak_ = (self.peak_ - 77)
      end
      if t - self.e0 >= e0p
        self.e0 = t
      end
    end
    if (level_ > self.peak_)
      self.peak_ = level_
    end
    anim_1d.bar(s0,(self.peak_ - 256),self.peak_)
    anim_1d.paint(f,0xFFFF0000,nil,s0)
  end
end
var back_ = back_c()
anim_1d.play(back_,0)
