// vce_paint / vce_geom: gradient stop evaluation, stroke defaults, transforms.
#undef NDEBUG
#include "vce_paint.hh"

#include <cassert>
#include <cmath>
#include <cstdio>

static bool near(float a, float b, float eps = 1e-5f) { return std::fabs(a - b) <= eps; }
static bool same(Color a, Color b, float eps = 1e-5f) {
  return near(a.r, b.r, eps) && near(a.g, b.g, eps) && near(a.b, b.b, eps) && near(a.a, b.a, eps);
}

int main() {
  const Color black{0, 0, 0, 1}, white{1, 1, 1, 1}, red{1, 0, 0, 1};

  // Solid.
  Paint s = Paint::solid(red);
  assert(s.isSolid() && same(s.colorAt(123, -4), red) && s.stopCount == 0);

  // Linear, two stops, left to right over x in [0,100].
  Paint l = Paint::linear({0, 0}, {100, 0}, {{0.0f, black}, {1.0f, white}});
  assert(!l.isSolid() && l.stopCount == 2);
  assert(same(l.colorAt(0, 7), black));
  assert(same(l.colorAt(100, 7), white));
  assert(same(l.colorAt(25, 50), {0.25f, 0.25f, 0.25f, 1.0f}));  // y is ignored on a horizontal axis
  assert(same(l.colorAt(-50, 0), black));                          // pad before
  assert(same(l.colorAt(500, 0), white));                          // pad after
  assert(near(l.parameterAt(50, 0), 0.5f));

  // Diagonal axis projects onto it.
  Paint d = Paint::linear({0, 0}, {10, 10}, {{0.0f, black}, {1.0f, white}});
  assert(near(d.parameterAt(5, 5), 0.5f) && near(d.parameterAt(10, 0), 0.5f));

  // Three stops with an uneven middle.
  Paint m = Paint::linear({0, 0}, {1, 0}, {{0.0f, black}, {0.25f, red}, {1.0f, white}});
  assert(same(m.colorAtT(0.25f), red));
  assert(same(m.colorAtT(0.125f), {0.5f, 0.0f, 0.0f, 1.0f}));
  assert(same(m.colorAtT(0.625f), lerp(red, white, 0.5f)));
  assert(same(m.colorAtT(1.0f), white));

  // Hard stop (equal offsets): the later colour wins at and after the edge.
  Paint h = Paint::linear({0, 0}, {1, 0}, {{0.0f, black}, {0.5f, black}, {0.5f, white}, {1.0f, white}});
  assert(same(h.colorAtT(0.49f), black) && same(h.colorAtT(0.51f), white));

  // First stop not at 0: hold the first colour before it.
  Paint o = Paint::linear({0, 0}, {1, 0}, {{0.5f, red}, {1.0f, white}});
  assert(same(o.colorAtT(0.0f), red) && same(o.colorAtT(0.25f), red));

  // Alpha interpolates like colour.
  Paint a = Paint::linear({0, 0}, {1, 0}, {{0.0f, {0, 0, 0, 0}}, {1.0f, {1, 1, 1, 1}}});
  assert(near(a.colorAtT(0.5f).a, 0.5f));

  // Radial.
  Paint r = Paint::radial({10, 10}, 20, {{0.0f, white}, {1.0f, black}});
  assert(same(r.colorAt(10, 10), white));
  assert(same(r.colorAt(30, 10), black));
  assert(same(r.colorAt(10, 20), {0.5f, 0.5f, 0.5f, 1.0f}));
  assert(same(r.colorAt(1000, 1000), black));

  // Degenerate geometry and stop lists do not divide by zero.
  assert(near(Paint::linear({1, 1}, {1, 1}, {{0, black}, {1, white}}).parameterAt(5, 5), 0.0f));
  assert(near(Paint::radial({0, 0}, 0, {{0, black}, {1, white}}).parameterAt(5, 5), 0.0f));
  assert(Paint::linear({0, 0}, {1, 0}, {}).colorAtT(0.5f).a == 0.0f);
  Paint many = Paint::linear({0, 0}, {1, 0},
      {{0, black}, {.1f, black}, {.2f, black}, {.3f, black}, {.4f, black}, {.5f, black},
       {.6f, black}, {.7f, black}, {.8f, white}, {.9f, white}});
  assert(many.stopCount == Paint::kMaxStops);

  // Stroke defaults reproduce the engine's round capsule strokes.
  Stroke st;
  assert(st.width == 1.0f && st.cap == LineCap::Round && st.join == LineJoin::Round &&
         st.miterLimit == 4.0f);
  assert(FillRule::NonZero == FillRule{} && PaintKind::Solid == PaintKind{});

  // vce_geom.
  Rect rc{10, 20, 30, 40};
  assert(rc.contains(10, 20) && rc.contains(40, 60) && !rc.contains(41, 60));
  assert(near(rc.center().x, 25) && near(rc.center().y, 40));
  assert(near(length(Vec2{3, 4}), 5) && near(dot(Vec2{1, 2}, Vec2{3, 4}), 11));
  Transform2D t = Transform2D::translate(5, 7) * Transform2D::scale(2, 3);
  Vec2 q = t.apply({1, 1});
  assert(near(q.x, 7) && near(q.y, 10));  // scale first, then translate
  Transform2D inv;
  assert(t.inverse(&inv));
  Vec2 back = inv.apply(q);
  assert(near(back.x, 1) && near(back.y, 1));
  Transform2D rot = Transform2D::rotate(1.5707963f);
  Vec2 rp = rot.apply({1, 0});
  assert(near(rp.x, 0, 1e-6f) && near(rp.y, 1, 1e-6f));
  assert(!Transform2D::scale(0, 1).inverse(&inv));

  std::puts("paint_test: ok");
  return 0;
}
