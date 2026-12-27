# Generated from chap_5_40_cylon_rainbow.anim by the Animation DSL v2 transpiler (anim_1d_dsl) - do not edit
#
# Source:
# # @desc Moving rainbow beacon and stars
# 
# # In this example we combine twinkling stars as background
# # and a moving beacon with a color that follows the rainbow palette
# 
# palette rainbow_w2 = [0xFC0000, 0xFF8000, 0xFFFF00, 0x00FF00, 0x00FFFF, 0x0080FF, 0x8000FF, 0xCCCCCC, 0xFC0000]
# 
# # @param density 0.5%..15%
# # @param speed 20ms..500ms
# # @param decay 0.5%..10%
# anim stars(color = 0xFFFFAA, density = 1%, speed = 100ms, decay = 3%) {
#   field glow
#   every speed {
#     glow = glow - decay
#     glow = max(glow, spark(density) * randx(12%, 100%))
#   }
#   draw color * glow
# }
# 
# anim eye {
#   let pos = sin(saw(5s), 0.5px, len - 0.5px)
#   # the color and the position both change with time
#   draw rainbow_w2[saw(5s)] * blob(pos, 3px, 2px)
# }
# 
# # `eye` is started last, so it is painted over the stars
# run stars, eye
# 
import anim_1d
anim_1d.begin(0x0200)
var rainbow_w2_ = bytes("00FC00001FFF80003FFFFF005F00FF007F00FFFF9F0080FFBF8000FFDFCCCCCCFFFC0000")

class stars_c : anim_1d.anim
  var color_,density_,speed_,decay_,glow_,e0
  static var P = "color:C,density:l,speed:t,decay:l"
  def init()
    self.color_ = 0xFFFFFFAA
    self.density_ = 3
    self.speed_ = 100
    self.decay_ = 8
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

class eye_c : anim_1d.anim
  def render(f,t,n)
    var s0 = anim_1d.tmp(0)
    var pos_ = anim_1d.wav(1,anim_1d.saw(t,5000),128,((n << 8) - 128))
    anim_1d.blob(s0,pos_,768,512)
    anim_1d.paint(f,anim_1d.pal(rainbow_w2_,(anim_1d.saw(t,5000) >> 8)),nil,s0)
  end
end
var eye_ = eye_c()
anim_1d.play(stars_,0)
anim_1d.play(eye_,0)
