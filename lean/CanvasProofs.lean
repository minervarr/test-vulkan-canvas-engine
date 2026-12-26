/-
  CanvasProofs -- a Lean 4 model of the CPU-side arithmetic of vulkan_canvas_engine:
    * colour packing: `RGB`, `GetRValue`.. (app_shell/color.hh), `toBgr8`/`fromBgr8`/`quantize8` (core/color/vce_color.hh)
    * `easeInOutCubic` (core/base/animated_float.cc)
    * `utf16::to_utf8` and `utf16::to_utf16` (app_shell/utf16_utf8.cc)
  PROVED: statements about this model. NOT PROVED: IEEE-754 behaviour of the float code (the float facts are
  tested exhaustively in C++ instead) and that the C++ equals the model (tests/core/color_math_test.cc and
  tests/app_shell/utf16_math_test.cc compare the real code).
-/
import Std.Tactic.BVDecide

namespace CanvasProofs

/-! ## Colour packing: 0x00BBGGRR -/

def rgb (r g b : BitVec 8) : BitVec 32 := r.zeroExtend 32 ||| (g.zeroExtend 32 <<< 8) ||| (b.zeroExtend 32 <<< 16)
def getR (c : BitVec 32) : BitVec 8 := (c &&& 0xFF).truncate 8
def getG (c : BitVec 32) : BitVec 8 := ((c >>> 8) &&& 0xFF).truncate 8
def getB (c : BitVec 32) : BitVec 8 := ((c >>> 16) &&& 0xFF).truncate 8

/-- Unpacking inverts packing, for every one of the 2^24 colours. -/
theorem rgb_roundtrip (r g b : BitVec 8) : getR (rgb r g b) = r ∧ getG (rgb r g b) = g ∧ getB (rgb r g b) = b := by
  simp only [rgb, getR, getG, getB]
  bv_decide

/-- The top byte is zero (alpha is dropped, as the header says). -/
theorem rgb_top_byte_zero (r g b : BitVec 8) : (rgb r g b) >>> 24 = 0 := by
  simp only [rgb]
  bv_decide

/-- Packing is injective: different colours never collide. -/
theorem rgb_injective (r g b r' g' b' : BitVec 8) (h : rgb r g b = rgb r' g' b') : r = r' ∧ g = g' ∧ b = b' := by
  have h1 := rgb_roundtrip r g b
  have h2 := rgb_roundtrip r' g' b'
  rw [h] at h1
  exact ⟨h1.1.symm.trans h2.1, h1.2.1.symm.trans h2.2.1, h1.2.2.symm.trans h2.2.2⟩

/-! ## 8-bit quantisation -/

/-- `quantize8(v/255)` in exact arithmetic: floor(v/255*255 + 1/2) = floor(v + 1/2) = v. Scaled by 510 to stay in Nat.
    (The float version of this round trip is tested exhaustively in C++, where rounding errors live.) -/
theorem quantize8_exact_model : ∀ v : Fin 256, (v.val * 510 + 255) / 510 = v.val := by decide +kernel

/-- The rounding `floor(x + 1/2)` on a fixed-point number with 8 fractional bits never decreases when x grows. -/
theorem quantize8_monotone (a b : Nat) (h : a ≤ b) : (a + 128) / 256 ≤ (b + 128) / 256 := by omega

/-! ## easeInOutCubic, exact, at the points t = k/8 -/

/-- ease(k/8) in units of 1/128:  t < 1/2 : 4t^3 = k^3/128 ;  t >= 1/2 : 1 - (2-2t)^3/2 = (128 - (8-k)^3)/128. -/
def easeQ (k : Nat) : Nat := if k < 4 then k ^ 3 else 128 - (8 - k) ^ 3

theorem ease_endpoints : easeQ 0 = 0 ∧ easeQ 8 = 128 := by decide
/-- Continuity at the join: the value at t = 1/2 is exactly 1/2 from either branch. -/
theorem ease_join : 4 ^ 3 = 128 - (8 - 4) ^ 3 ∧ easeQ 4 = 64 := by decide
/-- Point symmetry: ease(1-t) = 1 - ease(t). -/
theorem ease_symmetric : ∀ k : Fin 9, easeQ (8 - k.val) = 128 - easeQ k.val := by decide +kernel
/-- Monotone at the samples: the animation never moves backwards. -/
theorem ease_monotone : ∀ k : Fin 8, easeQ k.val ≤ easeQ (k.val + 1) := by decide +kernel

/-! ## UTF-16 <-> UTF-8 (app_shell/utf16_utf8.cc) -/

/-- Surrogate pair to code point, the C++ `0x10000 + ((hi-0xD800)<<10) + (lo-0xDC00)`. -/
def join16 (hi lo : BitVec 32) : BitVec 32 := 0x10000 + ((hi - 0xD800) <<< 10) + (lo - 0xDC00)
def split16 (c : BitVec 32) : BitVec 32 × BitVec 32 := (0xD800 + ((c - 0x10000) >>> 10), 0xDC00 + ((c - 0x10000) &&& 0x3FF))

theorem utf16_roundtrip (c : BitVec 32) (h1 : 0x10000 ≤ c) (h2 : c ≤ 0x10FFFF) :
    join16 (split16 c).1 (split16 c).2 = c := by
  simp only [join16, split16]; bv_decide

def enc2 (c : BitVec 32) : BitVec 8 × BitVec 8 :=
  (((0xC0 : BitVec 32) ||| (c >>> 6)).truncate 8, ((0x80 : BitVec 32) ||| (c &&& 0x3F)).truncate 8)
def enc3 (c : BitVec 32) : BitVec 8 × BitVec 8 × BitVec 8 :=
  (((0xE0 : BitVec 32) ||| (c >>> 12)).truncate 8, ((0x80 : BitVec 32) ||| ((c >>> 6) &&& 0x3F)).truncate 8,
   ((0x80 : BitVec 32) ||| (c &&& 0x3F)).truncate 8)
def enc4 (c : BitVec 32) : BitVec 8 × BitVec 8 × BitVec 8 × BitVec 8 :=
  (((0xF0 : BitVec 32) ||| (c >>> 18)).truncate 8, ((0x80 : BitVec 32) ||| ((c >>> 12) &&& 0x3F)).truncate 8,
   ((0x80 : BitVec 32) ||| ((c >>> 6) &&& 0x3F)).truncate 8, ((0x80 : BitVec 32) ||| (c &&& 0x3F)).truncate 8)

/-- `to_utf16`'s decoder: lead bits masked, continuation bits 6 at a time. -/
def dec2 (a b : BitVec 8) : BitVec 32 := ((a.zeroExtend 32 &&& 0x1F) <<< 6) ||| (b.zeroExtend 32 &&& 0x3F)
def dec3 (a b c : BitVec 8) : BitVec 32 :=
  ((((a.zeroExtend 32 &&& 0x0F) <<< 6) ||| (b.zeroExtend 32 &&& 0x3F)) <<< 6) ||| (c.zeroExtend 32 &&& 0x3F)
def dec4 (a b c d : BitVec 8) : BitVec 32 :=
  ((((((a.zeroExtend 32 &&& 0x07) <<< 6) ||| (b.zeroExtend 32 &&& 0x3F)) <<< 6) ||| (c.zeroExtend 32 &&& 0x3F)) <<< 6) ||| (d.zeroExtend 32 &&& 0x3F)

theorem utf8_2 (c : BitVec 32) (h1 : 0x80 ≤ c) (h2 : c ≤ 0x7FF) : dec2 (enc2 c).1 (enc2 c).2 = c := by
  simp only [dec2, enc2]; bv_decide
theorem utf8_3 (c : BitVec 32) (h1 : 0x800 ≤ c) (h2 : c ≤ 0xFFFF) :
    dec3 (enc3 c).1 (enc3 c).2.1 (enc3 c).2.2 = c := by
  simp only [dec3, enc3]; bv_decide
theorem utf8_4 (c : BitVec 32) (h1 : 0x10000 ≤ c) (h2 : c ≤ 0x10FFFF) :
    dec4 (enc4 c).1 (enc4 c).2.1 (enc4 c).2.2.1 (enc4 c).2.2.2 = c := by
  simp only [dec4, enc4]; bv_decide

/-! ### What the decoder does NOT check (documented limits, proved as facts about the model) -/

/-- A 4-byte sequence can decode above U+10FFFF (F7 BF BF BF gives U+1FFFFF); the C++ then computes a
    "high surrogate" outside D800..DBFF. Inputs like this are not valid UTF-8, the function does not reject them. -/
theorem dec4_exceeds_unicode : dec4 0xF7 0xBF 0xBF 0xBF = 0x1FFFFF := by decide
theorem dec4_bad_high : (0xD800 + ((dec4 0xF7 0xBF 0xBF 0xBF - 0x10000) >>> 10) : BitVec 32) > 0xDBFF := by decide

/-- Overlong encodings are accepted: C0 80 decodes to U+0000 (a 2-byte NUL). -/
theorem overlong_accepted : dec2 0xC0 0x80 = 0 := by decide

/-- `to_utf8` of a lone surrogate (it is not paired, so it is encoded as it stands) yields ED A0 80:
    three bytes that are not valid UTF-8 (the "WTF-8" form of an unpaired surrogate). -/
theorem lone_surrogate_encoding : enc3 0xD800 = (0xED, 0xA0, 0x80) := by decide


/-! ## GPU resampler: the rounding of the shader (tests/gpu_resample)

  resampleRGBA ends each channel with lround and a clamp to 0..255. The shader cannot call lround; it takes the integer part and
  adds one when the fraction is at least one half. PROVED (`round_split`): for every non-negative rational q/d this equals
  floor(q/d + 1/2), the rounding with halves away from zero (negative values are the mirror image, the shader negates after
  rounding the magnitude). NOT PROVED: that float addition and multiplication of the taps match, which holds because IEEE
  add and mul are correctly rounded and the shader forbids fma contraction (`precise`); tests/gpu_resample/gpu_resample_test.cc
  compares the whole function with the CPU, byte for byte, on both GPUs.
-/
/-- lround on a non-negative value q/d (d > 0), halves away from zero, is floor(q/d + 1/2) = (2q + d) / (2d). The shader computes it from the
    integer part and the fraction instead: trunc(x) + (fraction >= 1/2). -/
theorem round_split (q d : Nat) (hd : 0 < d) :
    q / d + (if d ≤ 2 * (q % d) then 1 else 0) = (2 * q + d) / (2 * d) := by
  have h1 := Nat.div_add_mod q d
  have h2 := Nat.mod_lt q hd
  generalize q / d = a at h1 ⊢
  generalize q % d = r at h1 h2 ⊢
  have hq : q = d * a + r := h1.symm
  subst hq
  have e : 2 * (d * a + r) + d = 2 * d * a + (2 * r + d) := by rw [Nat.mul_add]; have : 2 * (d * a) = 2 * d * a := (Nat.mul_assoc 2 d a).symm; omega
  rw [e, Nat.add_comm (2 * d * a), Nat.add_mul_div_left]
  · split
    · rename_i h
      have : (2 * r + d) / (2 * d) = 1 := by
        exact Nat.div_eq_of_lt_le (by omega) (by omega)
      omega
    · rename_i h
      have : (2 * r + d) / (2 * d) = 0 := Nat.div_eq_of_lt (by omega)
      omega
  · omega
end CanvasProofs

#print axioms CanvasProofs.rgb_roundtrip
#print axioms CanvasProofs.ease_symmetric
#print axioms CanvasProofs.quantize8_exact_model
#print axioms CanvasProofs.round_split
