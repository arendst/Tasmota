# Generated from chap_1_30_twinkle.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Twinkle stars - an animation that keeps state between frames
# 
# # There is no built-in twinkle effect: it is written with a few statements.
# # A `field` holds one level (0% to 100%) for each LED and is kept from frame to frame.
# anim stars {
#   field glow
#   every 100ms {                                        # 10 times per second:
#     glow = glow - 5%                                   #   every star fades a little
#     glow = max(glow, spark(15%) * randx(12%, 100%))    #   15% of the LEDs get a new star of random brightness
#   }
#   draw 0xFFFFBB * glow                                 # light yellow, with the field as opacity
# }
# 
# run stars
# 
import anim_1d
anim_1d.begin(0x0200)

class stars_c : anim_1d.anim
  var glow_,e0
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
      var e0p = 100, e0n = 0, e0m = 5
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
        anim_1d.op(s0,self.glow_,13,1)
        anim_1d.copy(self.glow_,s0)
        anim_1d.spark(s0,38)
        anim_1d.randx(s1,31,255)
        anim_1d.op(s0,s0,s1,2)
        anim_1d.op(s0,self.glow_,s0,3)
        anim_1d.copy(self.glow_,s0)
      end
      if t - self.e0 >= e0p
        self.e0 = t
      end
    end
    anim_1d.paint(f,0xFFFFFFBB,nil,self.glow_)
  end
end
var stars_ = stars_c()
anim_1d.play(stars_,0)
