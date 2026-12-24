#include "Look.h"

#if JUCE_WINDOWS
extern "C" __declspec (dllimport) int __stdcall SystemParametersInfoW (unsigned int, unsigned int, void*, unsigned int);
#endif

namespace yosegi::ui
{
using namespace juce;
static const float root3 = std::sqrt (3.f);

/* ---------- woods ---------- */
uint32 woodColour (int i) { static const uint32 c[] { 0xff3aa59b, 0xffecae2e, 0xffc4619a, 0xff5f90da, 0xff9fb03c, 0xffe97b2a, 0xffd9c39a, 0xffe0454a }; return c[((i % weaves) + weaves) % weaves]; }
Weave weaveFor (Colour c)
{
    int best = 0; float near = 1e9f; for (int i = 0; i < weaves; ++i) { const Colour w (woodColour (i)); const float r = c.getFloatRed() - w.getFloatRed(), g = c.getFloatGreen() - w.getFloatGreen(), b = c.getFloatBlue() - w.getFloatBlue(), d = r * r + g * g + b * b; if (d < near) { near = d; best = i; } } return (Weave) best;
}
Woods woodsFor (Colour c) { return { c.interpolatedWith (Colour (0xfffff0d2), 0.52f), c, c.interpolatedWith (Colour (0xff1a0d0a), 0.58f), Colour (0xfffbeccb), Colour (0xff150c09) }; }
Woods Woods::dimmed (float a) const { const auto f = [a] (Colour c) { return c.interpolatedWith (Colour (0xff140d0a), a); }; return { f (light), f (mid), f (dark), f (accent), f (joint) }; }
Woods Woods::calm() const { return { mid.interpolatedWith (light, 0.45f), mid.interpolatedWith (light, 0.12f), mid.interpolatedWith (dark, 0.2f), mid.interpolatedWith (accent, 0.42f), mid.interpolatedWith (joint, 0.5f) }; }

/* ---------- weaves ---------- */
namespace
{
struct Piece { std::vector<Point<float>> p; int tone; float shade = 0; };
struct Plate { float w, h; std::vector<Piece> pieces; };

/** One repeat of a weave at the given motif size. Pieces may hang over the edge; the plate is drawn wrapped. */
Plate cut (Weave weave, float s)
{
    Plate t { s, s, {} }; auto add = [&t] (std::vector<Point<float>> p, int tone, float shade = 0) { t.pieces.push_back ({ std::move (p), tone, shade }); }; const float h = s * root3 / 2;
    // Upward and downward triangles of side s, row by row.
    auto triangles = [&] (auto each) { t.h = 2 * h; for (int j = 0; j < 2; ++j) { const float y = (float) j * h, o = j ? s / 2 : 0; each (std::array<Point<float>, 3> { Point<float> (o, y), { o + s, y }, { o + s / 2, y + h } }, false, j); each (std::array<Point<float>, 3> { Point<float> (o + s * 1.5f, y + h), { o + s / 2, y + h }, { o + s, y } }, true, j); } };
    // Hexagons standing on a point, radius a.
    auto hexagons = [&] (float a, auto each) { t.w = root3 * a; t.h = 3 * a; for (int j = 0; j < 2; ++j) each (Point<float> (j ? t.w / 2 : 0.f, (float) j * 1.5f * a), j); };
    switch (weave)
    {
        case Weave::hemp: triangles ([&] (const auto& v, bool up, int) { const auto c = (v[0] + v[1] + v[2]) / 3.f; for (int k = 0; k < 3; ++k) add ({ v[(size_t) k], v[(size_t) ((k + 1) % 3)], c }, k, up ? 0.16f : 0.f); }); break;
        case Weave::blocks: hexagons (s * 0.56f, [&] (Point<float> c, int) { const auto a = s * 0.56f; auto v = [&] (int k) { return c.getPointOnCircumference (a, MathConstants<float>::pi * (float) k / 3); }; add ({ c, v (5), v (0), v (1) }, 0); add ({ c, v (1), v (2), v (3) }, 1); add ({ c, v (3), v (4), v (5) }, 2); }); break;
        case Weave::pinwheel: hexagons (s * 0.56f, [&] (Point<float> c, int) { const auto a = s * 0.56f; auto v = [&] (int k, float r) { return c.getPointOnCircumference (r, MathConstants<float>::pi * (float) k / 3); }; for (int k = 0; k < 6; ++k) { add ({ v (k, a), v (k + 1, a), v (k + 1, a * 0.42f), v (k, a * 0.42f) }, k & 1 ? 2 : 1, k % 3 ? 0.08f : 0.f); add ({ c, v (k, a * 0.42f), v (k + 1, a * 0.42f) }, k & 1 ? 0 : 3); } }); break;
        case Weave::scales: triangles ([&] (const auto& v, bool up, int j) { add ({ v[0], v[1], v[2] }, up ? (j ? 0 : 1) : 2); if (up) { const auto c = (v[0] + v[1] + v[2]) / 3.f; add ({ c + (v[0] - c) * 0.42f, c + (v[1] - c) * 0.42f, c + (v[2] - c) * 0.42f }, j ? 1 : 3); } }); break;
        case Weave::measures: for (auto [cx, cy, o] : { std::tuple { 0.f, 0.f, 0 }, { s / 2, s / 2, 1 } }) { int n = 0; for (float r : { 0.5f, 0.35f, 0.2f }) { const float q = r * s; add ({ { cx, cy - q }, { cx + q, cy }, { cx, cy + q }, { cx - q, cy } }, (o ? std::array { 1, 2, 3 } : std::array { 2, 0, 1 })[(size_t) n++]); } } break;
        case Weave::checker: { const float q = s / 2; for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) { const float x = (float) i * q, y = (float) j * q; const Point<float> a (x, y), b (x + q, y), c (x + q, y + q), d (x, y + q), m (x + q / 2, y + q / 2); if ((i + j) & 1) { add ({ a, b, m }, 2); add ({ b, c, m }, 1); add ({ c, d, m }, 2, 0.12f); add ({ d, a, m }, 1, 0.12f); } else { add ({ a, b, c, d }, 0); const float r = q * 0.27f; add ({ { m.x, m.y - r }, { m.x + r, m.y }, { m.x, m.y + r }, { m.x - r, m.y } }, 2); } } break; }
        case Weave::feathers: { const float c = s / 2, k = s * 0.42f; t.h = 2 * k; for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) { const float x = (float) i * c, y = (float) j * k, m = x + c / 2, d = (i ? -1.f : 1.f) * c * 0.5f; const int tone = i ? (j ? 0 : 2) : (j ? 3 : 1); add ({ { x, y }, { m, y + d }, { m, y + d + k }, { x, y + k } }, tone); add ({ { m, y + d }, { x + c, y }, { x + c, y + k }, { m, y + d + k } }, tone, 0.2f); } break; }
        case Weave::basket: { const float q = s / 2, b = q / 3; for (int i = 0; i < 2; ++i) for (int j = 0; j < 2; ++j) for (int n = 0; n < 3; ++n) { const float x = (float) i * q, y = (float) j * q; const bool flat = ((i + j) & 1) == 0; const Rectangle<float> r = flat ? Rectangle<float> (x, y + (float) n * b, q, b) : Rectangle<float> (x + (float) n * b, y, b, q); add ({ r.getTopLeft(), r.getTopRight(), r.getBottomRight(), r.getBottomLeft() }, flat ? (n == 1 ? 3 : 0) : (n == 1 ? 1 : 2)); } break; }
    }
    return t;
}

Image drawPlate (Weave weave, const Woods& w, float size, float scale, Point<float>& unit)
{
    const auto t = cut (weave, size); const int pw = std::max (2, roundToInt (t.w * scale)), ph = std::max (2, roundToInt (t.h * scale)); unit = { (float) pw / scale, (float) ph / scale }; Image im (Image::ARGB, pw, ph, true); Graphics g (im); g.fillAll (w.joint);
    const Colour tones[] { w.light, w.mid, w.dark, w.accent }; const float sx = (float) pw / t.w, sy = (float) ph / t.h; Random r ((int) weave * 77 + 5);
    for (size_t n = 0; n < t.pieces.size(); ++n)
    {
        const auto& q = t.pieces[n]; const auto c = tones[q.tone].darker (q.shade); const float seed = r.nextFloat(); for (int ox = -1; ox <= 1; ++ox) for (int oy = -1; oy <= 1; ++oy)
        {
            Path p; for (size_t i = 0; i < q.p.size(); ++i) { const Point<float> v ((q.p[i].x + (float) ox * t.w) * sx, (q.p[i].y + (float) oy * t.h) * sy); if (i) p.lineTo (v); else p.startNewSubPath (v); } p.closeSubPath(); if (! p.getBounds().intersects (Rectangle<float> (0, 0, (float) pw, (float) ph))) continue; g.setColour (c); g.fillPath (p);
            if (size * scale > 22) // grain, running along the first edge of the piece
            {
                Graphics::ScopedSaveState st (g); g.reduceClipRegion (p); const Point<float> a (q.p[0].x * sx, q.p[0].y * sy), b (q.p[1].x * sx, q.p[1].y * sy); auto d = b - a; const float len = std::max (0.01f, d.getDistanceFromOrigin()); d /= len; const Point<float> nrm (-d.y, d.x), m = p.getBounds().getCentre(); const float reach = p.getBounds().getWidth() + p.getBounds().getHeight(); g.setColour (c.getPerceivedBrightness() > 0.45f ? Colours::black.withAlpha (0.1f) : Colours::white.withAlpha (0.07f));
                for (float k = -reach + seed * 3; k < reach; k += 2.6f + 1.4f * std::sin (k * 0.7f + seed * 9)) g.drawLine ({ m + nrm * k - d * reach, m + nrm * k + d * reach }, 0.7f);
            }
            g.setColour (w.joint); g.strokePath (p, PathStrokeType (std::max (0.8f, 0.7f * scale)));
        }
    }
    return im;
}
} // namespace

FillType inlay (Graphics& g, Weave weave, const Woods& w, float size, Point<float> origin, float angle, float opacity)
{
    struct Tile { Image image; Point<float> unit; }; static std::map<std::tuple<int, uint32, uint32, uint32, int, int>, Tile> cache; const float scale = jlimit (1.f, 4.f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (cache.size() > 600) cache.clear(); auto& t = cache[{ (int) weave, w.light.getARGB(), w.mid.getARGB(), w.dark.getARGB(), roundToInt (size * 8), roundToInt (scale * 100) }]; if (! t.image.isValid()) t.image = drawPlate (weave, w, size, scale, t.unit);
    FillType f (t.image, AffineTransform::scale (t.unit.x / (float) t.image.getWidth(), t.unit.y / (float) t.image.getHeight()).rotated (angle).translated (origin)); f.setOpacity (opacity); return f;
}
void fillInlay (Graphics& g, const Path& p, Colour c, float size, Point<float> o, float dim, float opacity, bool calm) { auto w = woodsFor (c); if (calm) w = w.calm(); if (dim > 0) w = w.dimmed (dim); g.setFillType (inlay (g, weaveFor (c), w, size, o, 0, opacity)); g.fillPath (p); }

/* ---------- shapes ---------- */
static Path polygon (std::initializer_list<Point<float>> v) { Path p; bool first = true; for (auto& q : v) { if (first) p.startNewSubPath (q); else p.lineTo (q); first = false; } p.closeSubPath(); return p; }
Path mitre (Rectangle<float> r, float c) { c = std::min ({ c, r.getHeight() / 2, r.getWidth() / 2 }); const float x = c / root3 * 1.2f; return polygon ({ { r.getX() + x, r.getY() }, r.getTopRight(), { r.getRight(), r.getBottom() - c }, { r.getRight() - x, r.getBottom() }, r.getBottomLeft(), { r.getX(), r.getY() + c } }); }
Path slant (Rectangle<float> r, float k, bool left, bool right) { return polygon ({ { r.getX() + (left ? k : 0), r.getY() }, { r.getRight(), r.getY() }, { r.getRight() - (right ? k : 0), r.getBottom() }, { r.getX(), r.getBottom() } }); }
Path hexagon (Point<float> c, float r, float turn) { Path p; for (int k = 0; k < 6; ++k) { const auto q = c.getPointOnCircumference (r, turn + MathConstants<float>::pi * (float) k / 3); if (k) p.lineTo (q); else p.startNewSubPath (q); } p.closeSubPath(); return p; }

float drawFigures (Graphics& g, const String& text, Point<float> o, float h, Colour lit, Colour slot)
{
    static const int seg[] { 0x3f, 0x06, 0x5b, 0x4f, 0x66, 0x6d, 0x7d, 0x07, 0x7f, 0x6f }; const float w = h * 0.52f, t = h * 0.15f, gap = h * 0.022f, lean = h * 0.1f; Path on, off; float x = o.x;
    auto bar = [&] (Path& to, float x0, float y0, float x1, float y1) { const bool flat = y0 == y1; const float k = t / 2; if (flat) to.addPath (polygon ({ { x0 + gap, y0 }, { x0 + k, y0 - k + gap }, { x1 - k, y0 - k + gap }, { x1 - gap, y0 }, { x1 - k, y0 + k - gap }, { x0 + k, y0 + k - gap } })); else to.addPath (polygon ({ { x0, y0 + gap }, { x0 + k - gap, y0 + k }, { x0 + k - gap, y1 - k }, { x0, y1 - gap }, { x0 - k + gap, y1 - k }, { x0 - k + gap, y0 + k } })); };
    for (auto p = text.getCharPointer(); ! p.isEmpty();)
    {
        const auto c = p.getAndAdvance(); if (c == ':' || c == '.') { const float k = t * 0.62f, cx = x + t * 0.55f; if (c == ':') on.addPath (hexagon ({ cx, h * 0.3f }, k)); on.addPath (hexagon ({ cx, c == ':' ? h * 0.7f : h - k }, k)); x += t * 1.5f; continue; } const int bits = c >= '0' && c <= '9' ? seg[c - '0'] : 0, k2 = 7;
        const float l = x + t / 2, r = x + w - t / 2, top = t / 2, mid = h / 2, low = h - t / 2; const float s[7][4] { { l, top, r, top }, { r, top, r, mid }, { r, mid, r, low }, { l, low, r, low }, { l, mid, l, low }, { l, top, l, mid }, { l, mid, r, mid } }; for (int i = 0; i < k2; ++i) bar (bits >> i & 1 ? on : off, s[i][0], s[i][1], s[i][2], s[i][3]); x += w + t * 0.55f;
    }
    const auto place = AffineTransform::shear (-lean / h, 0).translated (lean, o.y); g.setColour (slot); g.fillPath (off, place); g.setColour (lit); g.fillPath (on, place); return x - o.x + lean;
}

Path wordmark (float h)
{
    static const std::vector<std::pair<float, std::vector<std::vector<Point<float>>>>> letters { { 0.86f, { { { 0.06f, 0 }, { 0.43f, 0.5f } }, { { 0.8f, 0 }, { 0.43f, 0.5f } }, { { 0.43f, 0.44f }, { 0.43f, 1 } } } }, { 0.86f, { { { 0.43f, 0.1f }, { 0.78f, 0.3f }, { 0.78f, 0.7f }, { 0.43f, 0.9f }, { 0.08f, 0.7f }, { 0.08f, 0.3f } } } }, { 0.84f, { { { 0.8f, 0.31f }, { 0.43f, 0.1f }, { 0.08f, 0.3f }, { 0.78f, 0.7f }, { 0.43f, 0.9f }, { 0.05f, 0.69f } } } },
        { 0.72f, { { { 0.7f, 0.09f }, { 0.1f, 0.09f }, { 0.1f, 0.91f }, { 0.7f, 0.91f } }, { { 0.1f, 0.5f }, { 0.58f, 0.5f } } } }, { 0.86f, { { { 0.8f, 0.31f }, { 0.43f, 0.1f }, { 0.08f, 0.3f }, { 0.08f, 0.7f }, { 0.43f, 0.9f }, { 0.78f, 0.7f }, { 0.78f, 0.52f }, { 0.44f, 0.52f } } } }, { 0.2f, { { { 0.1f, 0 }, { 0.1f, 1 } } } } };
    Path all; float x = 0; for (auto& [w, lines] : letters) { Path p; for (auto& l : lines) { for (size_t i = 0; i < l.size(); ++i) if (i) p.lineTo (l[i]); else p.startNewSubPath (l[i]); if (l.size() == 6 && l[5] == Point<float> (0.08f, 0.3f)) p.closeSubPath(); } Path s; PathStrokeType (0.19f, PathStrokeType::mitered).createStrokedPath (s, p); all.addPath (s, AffineTransform::translation (x, 0)); x += w + 0.16f; }
    all.applyTransform (AffineTransform::scale (h)); return all;
}

void drawMark (Graphics& g, Point<float> c, float r)
{
    const int order[] { 1, 7, 3, 0, 2, 5 }; g.setColour (Colour (0xff150c09)); g.fillPath (hexagon (c, r)); for (int k = 0; k < 6; ++k) { const float a = MathConstants<float>::pi * (float) k / 3, b = a + MathConstants<float>::pi / 3; Path p = polygon ({ c, c.getPointOnCircumference (r, a), c.getPointOnCircumference (r, b) }); const auto m = p.getBounds().getCentre(); p.applyTransform (AffineTransform::scale (0.9f, 0.9f, m.x, m.y)); const Colour w (woodColour (order[k])); g.setColour (k & 1 ? w : w.interpolatedWith (Colour (0xfffff0d2), 0.35f)); g.fillPath (p); }
}

bool motionAllowed()
{
   #if JUCE_WINDOWS
    int on = 1; SystemParametersInfoW (0x1042, 0, &on, 0); return on != 0;
   #else
    return true;
   #endif
}

/* ---------- the lid ---------- */
void drawLid (Graphics& g, Rectangle<float> area, float open)
{
    Graphics::ScopedSaveState st (g); g.reduceClipRegion (area.getSmallestIntegerContainer()); g.setColour (Colour (0xff0d0806)); g.fillRect (area); const auto c = area.getCentre(); const float tilt = -MathConstants<float>::pi / 3 + 0.12f, reach = area.getWidth() + area.getHeight(), away = open * reach * 0.42f;
    // Everything is laid out in a frame turned so that the long bands run along x.
    const auto turn = AffineTransform::rotation (tilt).translated (c); auto lay = [&] (Rectangle<float> r, Point<float> shift, int wood, float size, float angle, float joint = 5)
    {
        Path p; p.addRectangle (r.reduced (joint / 2)); const auto at = turn.translated (shift); p.applyTransform (at); if (! p.getBounds().intersects (area)) return; const auto o = r.getTopLeft().transformedBy (at); g.setFillType (inlay (g, (Weave) wood, woodsFor (Colour (woodColour (wood))).dimmed (0.2f), size, o, tilt + angle)); g.fillPath (p);
    };
    const Point<float> along = Point<float> (1, 0).transformedBy (AffineTransform::rotation (tilt)), up = Point<float> (0, -1).transformedBy (AffineTransform::rotation (tilt)); const float q = MathConstants<float>::halfPi;
    // Two long bands slide past each other; the fields on either side pull away from them, cut into cross bands.
    lay ({ -reach, -78, reach * 2, 104 }, along * away * 1.6f, 7, 52, 0); lay ({ -reach, 26, reach * 2, 46 }, along * -away * 1.6f, 1, 23, 0); lay ({ -reach, 72, reach * 2, 12 }, along * -away * 1.6f, 6, 12, 0, 3);
    const int above[] { 3, 6, 5, 0, 4, 2, 1 }, below[] { 2, 4, 0, 1, 3, 5, 6 }; const float widths[] { 168, 92, 210, 64, 150, 120, 188 }; for (int side = 0; side < 2; ++side) { float x = -reach * 0.9f; for (int n = 0; x < reach; ++n) { const int k = n % 7; const float w = widths[(k + side * 3) % 7]; const auto shift = up * (side ? -away : away); lay (side ? Rectangle<float> (x, 84, w, reach) : Rectangle<float> (x, -78 - reach, w, reach), shift, (side ? below : above)[k], k % 3 == 0 ? 44.f : 34.f, side ? 0 : q); x += w; } }
}
} // namespace yosegi::ui
