// Canvas is an emitter: it appends plain float records. That makes its
// geometry and clip rules testable without a GPU, a font atlas or a swapchain.
// This test is the CPU-side contract for the curve path and the SDF shape path.
#undef NDEBUG
#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

#include "canvas.hh"

static bool near(float a, float b) { return std::fabs(a - b) < 0.001f; }

static constexpr size_t kCurve = 20;   // floats per curve record
static constexpr size_t kShapeVert = 14;
static constexpr size_t kShapeVerts = 6;

int main() {
    // ── clear(): one full-screen rounded-box record ────────────────────────
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        c.clear(Color{0.1f, 0.2f, 0.3f, 0.4f});
        assert(out.size() == kCurve);
        assert(near(out[0], 2.0f));       // rounded box
        assert(near(out[1], 500.0f));     // centre x
        assert(near(out[2], 400.0f));     // centre y
        assert(near(out[3], 500.0f));     // half width
        assert(near(out[4], 400.0f));     // half height
        assert(near(out[9], 0.1f) && near(out[12], 0.4f));
        assert(near(out[14], -1.0f) && near(out[15], -1.0f));
        assert(near(out[16], 1001.0f) && near(out[17], 801.0f));
    }

    // ── rect(): exact centre, half extents, colour and 1px tiling box ──────
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        c.rect(10.0f, 20.0f, 30.0f, 40.0f, Color{1.0f, 0.0f, 0.0f, 1.0f}, 6.0f);
        assert(out.size() == kCurve);
        assert(near(out[0], 2.0f));
        assert(near(out[1], 25.0f));
        assert(near(out[2], 40.0f));
        assert(near(out[3], 15.0f));
        assert(near(out[4], 20.0f));
        assert(near(out[5], 6.0f));
        assert(near(out[9], 1.0f) && near(out[10], 0.0f));
        assert(near(out[14], 9.0f) && near(out[15], 19.0f));
        assert(near(out[16], 41.0f) && near(out[17], 61.0f));
    }

    // ── rectOutline(): inner stroke, path inset by half the thickness ──────
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        c.rectOutline(10.0f, 20.0f, 30.0f, 40.0f,
                      Color{0.0f, 1.0f, 0.0f, 1.0f}, 6.0f, 2.0f);
        assert(out.size() == kCurve);
        assert(near(out[0], 2.0f));
        assert(near(out[1], 25.0f));
        assert(near(out[2], 40.0f));
        assert(near(out[3], 14.0f));   // 15 - half thickness
        assert(near(out[4], 19.0f));   // 20 - half thickness
        assert(near(out[5], 5.0f));    // radius - half thickness
        assert(near(out[13], 1.0f));   // half stroke width

        const size_t before = out.size();
        c.rectOutline(0.0f, 0.0f, 0.0f, 10.0f, Color{1, 1, 1, 1});
        c.rectOutline(0.0f, 0.0f, 10.0f, 10.0f, Color{1, 1, 1, 1}, 2.0f, 0.0f);
        assert(out.size() == before);  // degenerate outlines emit nothing
    }

    // ── SDF shape path: six vertices, kind + params packed per vertex ──────
    {
        std::vector<float> shapes;
        Canvas c(shapes, 1000, 800, 0, 0, 0, 0);
        c.useShapes(&shapes);

        c.rect(10.0f, 20.0f, 30.0f, 40.0f,
               Color{1.0f, 0.5f, 0.25f, 1.0f}, 6.0f);
        assert(shapes.size() == kShapeVert * kShapeVerts);

        // First vertex: expanded by the 1px AA margin.
        assert(near(shapes[0], 9.0f) && near(shapes[1], 19.0f));
        assert(near(shapes[2], 1.0f) && near(shapes[3], 0.5f));
        assert(near(shapes[6], 0.0f));       // kind 0 = rounded box
        assert(near(shapes[7], 25.0f));      // centre x
        assert(near(shapes[8], 40.0f));      // centre y
        assert(near(shapes[9], 15.0f));      // half width
        assert(near(shapes[10], 20.0f));     // half height
        assert(near(shapes[11], 6.0f));      // radius
        assert(near(shapes[12], 0.0f));      // reserved

        // Vertex 2 is the opposite corner; the last vertex returns to x0/y1
        // (two triangles: 0-1-2 and 3-4-5).
        const size_t opposite = 2 * kShapeVert;
        assert(near(shapes[opposite + 0], 41.0f));
        assert(near(shapes[opposite + 1], 61.0f));
        const size_t last = (kShapeVerts - 1) * kShapeVert;
        assert(near(shapes[last + 0], 9.0f));
        assert(near(shapes[last + 1], 61.0f));

        // rectOutline on the shape path: kind 3, path radius and half thickness.
        c.rectOutline(10.0f, 20.0f, 30.0f, 40.0f,
                      Color{0.0f, 1.0f, 0.0f, 1.0f}, 6.0f, 2.0f);
        assert(shapes.size() == 2 * kShapeVert * kShapeVerts);
        const size_t r = kShapeVert * kShapeVerts;
        assert(near(shapes[r + 6], 3.0f));
        assert(near(shapes[r + 7], 25.0f));
        assert(near(shapes[r + 8], 40.0f));
        assert(near(shapes[r + 9], 14.0f));
        assert(near(shapes[r + 10], 19.0f));
        assert(near(shapes[r + 11], 5.0f));
        assert(near(shapes[r + 12], 1.0f));

        // Triangle on the shape path: kind 2 carries the three points.
        const size_t tri = shapes.size();
        c.triangle(10.0f, 10.0f, 50.0f, 10.0f, 30.0f, 40.0f,
                   Color{0.0f, 0.0f, 1.0f, 1.0f});
        assert(shapes.size() == tri + kShapeVert * kShapeVerts);
        assert(near(shapes[tri + 6], 2.0f));
        assert(near(shapes[tri + 7], 10.0f));
        assert(near(shapes[tri + 8], 10.0f));
        assert(near(shapes[tri + 9], 50.0f));
        assert(near(shapes[tri + 10], 10.0f));
        assert(near(shapes[tri + 11], 30.0f));
        assert(near(shapes[tri + 12], 40.0f));
    }

    // ── Image records: texture, rect, UVs, tone defaults, clip ─────────────
    {
        std::vector<float> out;
        std::vector<ImageDraw> images;
        std::vector<ImageDraw> foreground;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        c.useImages(&images);
        c.useImagesFg(&foreground);

        c.image(7, 1.0f, 2.0f, 3.0f, 4.0f);
        assert(images.size() == 1);
        assert(images[0].tex == 7);
        assert(near(images[0].x, 1.0f) && near(images[0].y, 2.0f));
        assert(near(images[0].w, 3.0f) && near(images[0].h, 4.0f));
        assert(near(images[0].u0, 0.0f) && near(images[0].u1, 1.0f));
        assert(near(images[0].v0, 0.0f) && near(images[0].v1, 1.0f));
        assert(!images[0].hasClip);

        c.image(kInvalidTexture, 0, 0, 10, 10);
        assert(images.size() == 1);   // invalid handle is a no-op

        c.setClip(5.0f, 6.0f, 20.0f, 30.0f);
        c.image(8, 10.0f, 12.0f, 4.0f, 5.0f);
        assert(images.size() == 2);
        assert(images[1].hasClip);
        assert(near(images[1].clipX, 5.0f) && near(images[1].clipY, 6.0f));
        assert(near(images[1].clipW, 20.0f) && near(images[1].clipH, 30.0f));
        c.clearClip();

        c.imageFg(9, 0.0f, 0.0f, 1.0f, 1.0f);
        assert(foreground.size() == 1);
        assert(foreground[0].tex == 9);
    }

    // ── Clipping: outside records are dropped, inside bboxes are clamped ──
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        c.setClip(0.0f, 0.0f, 50.0f, 50.0f);

        c.rect(60.0f, 60.0f, 10.0f, 10.0f, Color{1, 1, 1, 1});
        assert(out.empty());   // fully outside

        c.rect(45.0f, 45.0f, 10.0f, 10.0f, Color{1, 1, 1, 1});
        assert(out.size() == kCurve);
        assert(near(out[14], 44.0f) && near(out[15], 44.0f));
        assert(near(out[16], 50.0f) && near(out[17], 50.0f));  // clamped

        // Nested clips intersect, never replace.
        c.setClip(10.0f, 10.0f, 20.0f, 20.0f);
        out.clear();
        c.rect(0.0f, 0.0f, 100.0f, 100.0f, Color{1, 1, 1, 1});
        assert(out.size() == kCurve);
        assert(near(out[14], 10.0f) && near(out[15], 10.0f));
        assert(near(out[16], 30.0f) && near(out[17], 30.0f));
        c.clearClip();
    }

    // ── fillPolygons(): closed line records, holes, skip degenerate ─────────
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        // A square with a square hole (opposite winding) plus a 2-point strip.
        const float xy[] = {
            5, 0, 45, 0, 45, 40, 5, 40,          // outer, 4 edges (off the x=0 border)
            10, 10, 10, 30, 30, 30, 30, 10,      // hole, 4 edges
            5, 5, 6, 6 };                        // degenerate, skipped
        const int lens[] = {4, 4, 2};
        c.fillPolygons(xy, lens, 3, Color{0.5f, 0.25f, 0.75f, 1.0f});
        assert(out.size() == 8 * kCurve);
        for (int i = 0; i < 8; ++i) {
            const float* r = out.data() + i * kCurve;
            assert(near(r[0], 6.0f));
            assert(near(r[9], 0.5f) && near(r[10], 0.25f) && near(r[11], 0.75f));
        }
        // First outer edge (0,0)->(40,0); last outer edge closes (0,40)->(0,0).
        assert(near(out[1], 5) && near(out[3], 45) && near(out[4], 0));
        const float* last = out.data() + 3 * kCurve;
        assert(near(last[1], 5) && near(last[2], 40) && near(last[3], 5) && near(last[4], 0));
        // Bounding box is the edge's own box.
        assert(near(out[14], 5) && near(out[16], 45));
        // A clip entirely away from the polygon drops its records.
        std::vector<float> out2;
        Canvas c2(out2, 1000, 800, 0, 0, 0, 0);
        c2.setClip(500, 500, 10, 10);
        c2.fillPolygons(xy, lens, 3, Color{1, 1, 1, 1});
        assert(out2.empty());
    }

    // ── group ids (slot 18): one id per fillPolygons()/polyline() call ──────
    // The compute shader sums winding per group and composites groups in draw
    // order, so overlapping translucent fills stack and the capsules of one
    // stroke never double-blend. Legacy records (glyphs, rect, triangle) keep
    // group 0.
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        const float sq[] = {1, 1, 11, 1, 11, 11, 1, 11};   // off the x=0 border (see culling)
        const int one[] = {4};
        c.fillPolygons(sq, one, 1, Color{1, 0, 0, 0.5f});           // 4 records
        const float pl[] = {0, 0, 20, 0, 20, 20};
        c.polyline(pl, 3, 4.0f, Color{0, 1, 0, 0.5f});              // 2 capsules
        c.fillPolygons(sq, one, 1, Color{0, 0, 1, 0.5f});           // 4 records
        c.rect(0, 0, 5, 5, Color{1, 1, 1, 1});                      // legacy
        assert(out.size() == 11 * kCurve);
        auto grp = [&](int i) { return out[i * kCurve + 18]; };
        assert(grp(0) != 0.0f);
        for (int i = 1; i < 4; ++i) assert(grp(i) == grp(0));       // one call, one id
        assert(grp(4) != 0.0f && grp(5) == grp(4));                 // stroke group
        assert(grp(6) != 0.0f && grp(7) == grp(6) && grp(8) == grp(6) && grp(9) == grp(6));
        assert(grp(4) != grp(0) && grp(6) != grp(0) && grp(6) != grp(4));
        assert(grp(10) == 0.0f);                                    // rect stays legacy
        // Ids grow with draw order (the shader orders groups by first record).
        assert(grp(0) < grp(4) && grp(4) < grp(6));
    }

    // ── fillPolygons(): a clip must keep the visible part filled ────────────
    // Culling whole edge records would drop right-hand edges the winding ray
    // needs, so the polygon is clipped geometrically instead.
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        c.setClip(20, 20, 30, 30);                    // clip x 20..50, y 20..50
        const float big[] = {0, 0, 100, 0, 100, 100, 0, 100};
        const int one[] = {4};
        c.fillPolygons(big, one, 1, Color{1, 1, 1, 1});
        assert(out.size() >= 3 * kCurve);             // the visible part is still there
        float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
        for (size_t r = 0; r + kCurve <= out.size(); r += kCurve) {
            for (int k = 0; k < 2; ++k) {
                float x = out[r + 1 + 2 * k], y = out[r + 2 + 2 * k];
                x0 = std::min(x0, x); x1 = std::max(x1, x);
                y0 = std::min(y0, y); y1 = std::max(y1, y);
            }
        }
        assert(near(x0, 20) && near(x1, 50) && near(y0, 20) && near(y1, 50));
        // The clipped square is closed: edges chain end to start.
        const size_t n = out.size() / kCurve;
        for (size_t i = 0; i < n; ++i) {
            const float* a = out.data() + i * kCurve;
            const float* b = out.data() + ((i + 1) % n) * kCurve;
            assert(near(a[3], b[1]) && near(a[4], b[2]));
        }
    }

    // ── fillPolygons(): non-finite input is skipped like polyline() does ────
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        const float nan = std::nanf("");
        const float xy[] = {0, 0, 10, 0, nan, 10, 0, 10,     // poisoned contour
                            50, 50, 60, 50, 60, 60, 50, 60}; // fine
        const int lens[] = {4, 4};
        c.fillPolygons(xy, lens, 2, Color{1, 1, 1, 1});
        // One bad contour could be a hole or the outline of a shape with holes;
        // drawing the rest would fill the hole in, so the whole call is skipped.
        assert(out.empty());
        c.fillPolygons(xy + 8, lens + 1, 1, Color{1, 1, 1, 1});   // the fine one alone
        assert(out.size() == 4 * kCurve);
    }

    // ── fillPolygons(): edges that cannot reach any pixel are not emitted ───
    // A winding edge costs a slot in its tile row's cell, and a cell holds 256;
    // a polygon scrolled off the top of the screen must not fill row 0 with them.
    {
        std::vector<float> out;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        const int one[] = {4};
        const float above[] = {10, -500, 90, -500, 90, -100, 10, -100};  // wholly above
        const float below[] = {10, 900, 90, 900, 90, 990, 10, 990};      // wholly below
        const float left[]  = {-90, 10, -10, 10, -10, 90, -90, 90};      // wholly left
        c.fillPolygons(above, one, 1, Color{1, 1, 1, 1});
        c.fillPolygons(below, one, 1, Color{1, 1, 1, 1});
        c.fillPolygons(left, one, 1, Color{1, 1, 1, 1});
        assert(out.empty());
        // Right of the screen still matters: its edges cross rays that start inside.
        const float right[] = {1100, 10, 1200, 10, 1200, 90, 1100, 90};
        c.fillPolygons(right, one, 1, Color{1, 1, 1, 1});
        assert(!out.empty());
        // A polygon straddling the top keeps the edges its rays cross.
        out.clear();
        const float straddle[] = {10, -50, 90, -50, 90, 50, 10, 50};
        c.fillPolygons(straddle, one, 1, Color{1, 1, 1, 1});
        assert(out.size() >= 2 * kCurve);
    }

    // ── polygon(): single-ring wrapper; useFrontShapes(): SDF routing ───────
    {
        std::vector<float> out, shapes, front;
        Canvas c(out, 1000, 800, 0, 0, 0, 0);
        const float sq[] = {5, 5, 25, 5, 25, 25, 5, 25, 5, 5};  // closing dup point
        c.polygon(sq, 5, Color{1, 0, 0, 1});
        assert(out.size() == 4 * kCurve);          // zero-length closing edge skipped
        out.clear();
        c.useShapes(&shapes);
        c.useFrontShapes(&front);
        c.rect(0, 0, 10, 10, Color{1, 1, 1, 1}, 0.0f);
        assert(shapes.empty() && front.size() == 6 * 14);
        c.clear(Color{0, 0, 0, 1});                // background stays behind fills
        assert(front.size() == 6 * 14 && out.size() == kCurve);
        c.useFrontShapes(nullptr);
        c.rect(0, 0, 10, 10, Color{1, 1, 1, 1}, 0.0f);
        assert(shapes.size() == 6 * 14);
    }

    std::printf("canvas_records_test: all assertions passed\n");
    return 0;
}
