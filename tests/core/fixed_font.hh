#pragma once
// FixedFont: a TextFont for tests that need Canvas to have SOME font without
// shipping one. Every codepoint advances size/2 px, no kerning, and no glyph is
// drawn (q.draw = false), so text produces measurable layout and no quads.
// Canvas has no stroke-glyph fallback any more (it asserts in Debug), so tests
// that exercise widgets with text hand it this.

#include "text_font.hh"

#include <string_view>
#include <vector>

namespace vce_test {
// Every codepoint advances exactly size/2 px; no kerning.
struct FixedFont : TextFont {
    float layout(uint32_t, float pen, float, float size, GlyphQuad& q,
                 uint32_t) const override {
        q.draw = false;
        return pen + 0.5f * size;
    }
    float layoutByKey(uint32_t, float pen, float, float size, GlyphQuad& q) const override {
        q.draw = false;
        return pen + 0.5f * size;
    }
    float advance(uint32_t, float size) const override { return 0.5f * size; }
    float advanceKey(uint32_t, float size) const override { return 0.5f * size; }
    float textWidth(std::string_view s, float size) const override {
        return float(s.size()) * 0.5f * size;
    }
    float lineHeight(float size) const override { return 1.2f * size; }
    float ascender(float size) const override { return 0.8f * size; }
    uint32_t keyForStyle(FontStyle, uint32_t cp) const override { return cp; }
    float kernEmStyled(FontStyle, uint32_t, uint32_t) const override { return 0.0f; }
    bool hasCodepoint(uint32_t) const override { return true; }
    bool valid() const override { return true; }
    const std::vector<uint8_t>& atlas() const override {
        static const std::vector<uint8_t> empty;
        return empty;
    }
    uint32_t atlasW() const override { return 1; }
    uint32_t atlasH() const override { return 1; }
    uint32_t atlasChannels() const override { return 1; }
};
}  // namespace vce_test
