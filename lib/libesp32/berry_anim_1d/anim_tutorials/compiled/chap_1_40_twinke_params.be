# Generated from chap_1_40_twinke_params.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Twinkle stars with parameters - using animation parameters
# 
# # Parameters are declared with a default value. The unit of the default gives the type
# # of the parameter: a color, a level (%), a time (ms, s)...
# # Parameters can be changed while the animation runs.
# # A comment `# @param NAME MIN..MAX` above the animation is a hint for the simulator:
# # the range of the slider of that parameter. The transpiler ignores it.
# # @param density 0.5%..15%
# # @param speed 20ms..500ms
# # @param decay 0.5%..10%
# anim stars(color = 0xFFFFAA, density = 3%, speed = 100ms, decay = 2%) {
#   field glow
#   every speed {
#     glow = glow - decay
#     glow = max(glow, spark(density) * randx(12%, 100%))
#   }
#   draw color * glow
# }
# 
# run stars
# 
import anim_1d
anim_1d.begin(0x0200)

class stars_c : anim_1d.anim
  var color_,density_,speed_,decay_,glow_,e0
  static var P = "color:C,density:l,speed:t,decay:l"
  def init()
    self.color_ = 0xFFFFFFAA
    self.density_ = 8
    self.speed_ = 100
    self.decay_ = 5
  end
  def start(n)
    self.glow_ = bytes(-n)
    self.e0 = nil
  end
  def stop()
    self.glow_ = nil
  end
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var s1 = anim_1d.tmp(1)
    do
      var e0p = self.speed_, e0n = 0, e0m = 5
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
        anim_1d.op(s0,self.glow_,self.decay_,1)
        anim_1d.copy(self.glow_,s0)
        anim_1d.spark(s0,self.density_)
        anim_1d.randx(s1,31,255)
        anim_1d.op(s0,s0,s1,2)
        anim_1d.op(s0,self.glow_,s0,3)
        anim_1d.copy(self.glow_,s0)
      end
      if t - self.e0 >= e0p
        self.e0 = t
      end
    end
    anim_1d.paint(f,self.color_,nil,self.glow_)
  end
end
var stars_ = stars_c()
anim_1d.play(stars_,0)
