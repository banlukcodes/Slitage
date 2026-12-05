#include "Silver.h"

#include <cmath>
#include <vector>

namespace slitage::ui::silver
{
namespace
{
    uint32_t hash (uint32_t a, uint32_t b, uint32_t seed) noexcept
    {
        uint32_t h = seed * 0x9e3779b9u ^ a * 0x85ebca6bu ^ b * 0xc2b2ae35u;
        h ^= h >> 16;
        h *= 0x7feb352du;
        h ^= h >> 15;
        h *= 0x846ca68bu;
        h ^= h >> 16;
        return h;
    }

    float unit (uint32_t h) noexcept   { return (float) (h >> 8) * (1.0f / 16777216.0f); }

    float smooth (float e0, float e1, float x) noexcept
    {
        const float t = juce::jlimit (0.0f, 1.0f, (x - e0) / (e1 - e0));
        return t * t * (3.0f - 2.0f * t);
    }

    /** Distance from a point inside the rounded rectangle (0, 0, w, h) to its edge. */
    float distanceToEdge (float x, float y, float w, float h, float corner) noexcept
    {
        const float dx = juce::jmin (x, w - x), dy = juce::jmin (y, h - y);

        if (dx < corner && dy < corner)
        {
            const float cx = corner - dx, cy = corner - dy;
            return corner - std::sqrt (cx * cx + cy * cy);
        }

        return juce::jmin (dx, dy);
    }

    struct Rgb
    {
        float r, g, b;

        juce::Colour colour (float alpha = 1.0f) const noexcept
        {
            return juce::Colour ((juce::uint8) juce::jlimit (0.0f, 255.0f, r), (juce::uint8) juce::jlimit (0.0f, 255.0f, g),
                                 (juce::uint8) juce::jlimit (0.0f, 255.0f, b), juce::jlimit (0.0f, 1.0f, alpha));
        }
    };

    Rgb mix (Rgb a, Rgb b, float t) noexcept
    {
        return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
    }

    // The colours of the film as it grows: straw and gold, then bronze and brown, at last almost black
    constexpr Rgb straw { 208.0f, 176.0f, 114.0f }, gold { 198.0f, 160.0f, 98.0f }, bronze { 146.0f, 101.0f, 56.0f },
                  umber { 52.0f, 44.0f, 40.0f };

    /** The tarnish of one surface: how thick the film is at a point, from 0 (clean) to 1 (almost black). */
    struct Film
    {
        float width, height, corner, amount;
        uint32_t seed;

        float at (float x, float y, float* tideLine = nullptr) const noexcept
        {
            // Soft clouds of fractal noise with their coordinates bent by more noise, so the patches get
            // ragged, organic outlines
            constexpr float cloud = 1.0f / 110.0f;
            const float wx = fractal (x * cloud * 0.6f, y * cloud * 0.6f, seed + 7u, 3) - 0.5f;
            const float wy = fractal (x * cloud * 0.6f + 4.3f, y * cloud * 0.6f + 9.1f, seed + 13u, 3) - 0.5f;
            const float n = fractal (x * cloud + 2.2f * wx, y * cloud + 2.2f * wy, seed, 4);

            // Thickest along the edge, where polishing does not reach: dark in a narrow rim, and a little
            // deeper where a patch comes near the edge
            const float d = juce::jmax (0.0f, distanceToEdge (x, y, width, height, corner));
            const float rim = std::exp (-d / 7.0f) * (0.3f + 1.25f * juce::jmax (0.0f, n - 0.3f));
            const float near = 0.22f * std::exp (-d / 30.0f) * smooth (0.45f, 0.8f, n);

            if (tideLine != nullptr)   // a patch's outline, a little darker, as where a drop dried
                *tideLine = std::exp (-std::pow ((n - 0.62f) / 0.035f, 2.0f));

            // Inside, the patches stay a thin golden film, so what is engraved there can still be read
            return juce::jlimit (0.0f, 1.0f, amount * (0.48f * smooth (0.5f, 0.8f, n) + rim + near));
        }
    };

    /** The colour and opacity of a film of thickness t: clear and pale at first, darker and denser as it grows. */
    void filmColour (float t, Rgb& colour, float& alpha) noexcept
    {
        if (t < 0.3f)
        {
            colour = straw;
            alpha = 0.26f * t / 0.3f;
        }
        else if (t < 0.62f)
        {
            const float u = (t - 0.3f) / 0.32f;
            colour = mix (straw, bronze, u);
            alpha = 0.26f + 0.18f * u;
        }
        else
        {
            const float u = (t - 0.62f) / 0.38f;
            colour = mix (bronze, umber, u);
            alpha = 0.44f + 0.28f * u;
        }
    }

    struct Vec3
    {
        float x, y, z;

        Vec3 operator- (Vec3 o) const noexcept   { return { x - o.x, y - o.y, z - o.z }; }
        float dot (Vec3 o) const noexcept        { return x * o.x + y * o.y + z * o.z; }
        Vec3 cross (Vec3 o) const noexcept       { return { y * o.z - z * o.y, z * o.x - x * o.z, x * o.y - y * o.x }; }

        Vec3 normalised() const noexcept
        {
            const float l = std::sqrt (dot (*this));
            return l > 0.0f ? Vec3 { x / l, y / l, z / l } : *this;
        }
    };
}

//==============================================================================
float random (uint32_t key, uint32_t seed) noexcept
{
    return unit (hash (key, key ^ 0x5bd1e995u, seed));
}

float noise (float x, float y, uint32_t seed) noexcept
{
    const float fx = std::floor (x), fy = std::floor (y);
    const auto ix = (uint32_t) (int32_t) fx, iy = (uint32_t) (int32_t) fy;
    const float u = x - fx, v = y - fy;
    const float su = u * u * u * (u * (u * 6.0f - 15.0f) + 10.0f);
    const float sv = v * v * v * (v * (v * 6.0f - 15.0f) + 10.0f);
    const float a = unit (hash (ix, iy, seed)), b = unit (hash (ix + 1u, iy, seed));
    const float c = unit (hash (ix, iy + 1u, seed)), d = unit (hash (ix + 1u, iy + 1u, seed));
    return a + (b - a) * su + (c - a) * sv + (a - b - c + d) * su * sv;
}

float fractal (float x, float y, uint32_t seed, int octaves) noexcept
{
    float sum = 0.0f, amplitude = 1.0f, norm = 0.0f;

    for (int o = 0; o < octaves; ++o)
    {
        sum += amplitude * noise (x, y, seed + (uint32_t) o * 1013u);
        norm += amplitude;
        amplitude *= 0.5f;
        x = x * 2.03f + 17.17f;
        y = y * 2.03f + 3.71f;
    }

    return sum / norm;
}

uint32_t seedOf (const juce::String& name) noexcept
{
    return (uint32_t) name.hashCode() * 2654435761u + 0x7f4a7c15u;
}

//==============================================================================
juce::Image tarnish (int width, int height, float corner, uint32_t seed, float amount)
{
    struct Entry
    {
        int w, h;
        float corner, amount;
        uint32_t seed;
        juce::Image image;
    };

    static std::vector<Entry> cache;   // the message thread only

    for (const auto& e : cache)
        if (e.w == width && e.h == height && e.seed == seed && std::abs (e.corner - corner) < 0.01f && std::abs (e.amount - amount) < 0.001f)
            return e.image;

    constexpr int step = 2;   // logical pixels per texel: the film is soft, and it keeps this quick
    const int tw = width / step + 2, th = height / step + 2;
    juce::Image image (juce::Image::ARGB, tw, th, true);
    const Film film { (float) width, (float) height, corner, amount, seed };

    {
        juce::Image::BitmapData bits (image, juce::Image::BitmapData::writeOnly);

        for (int ty = 0; ty < th; ++ty)
        {
            for (int tx = 0; tx < tw; ++tx)
            {
                float tide = 0.0f;
                const float t = film.at ((float) (tx * step), (float) (ty * step), &tide);
                Rgb c;
                float alpha;
                filmColour (t, c, alpha);

                // The outline of a patch over the film, premultiplied
                const float line = 0.08f * amount * tide;
                const float a = line + alpha * (1.0f - line);
                const float r = bronze.r * line + c.r * alpha * (1.0f - line);
                const float g = bronze.g * line + c.g * alpha * (1.0f - line);
                const float b = bronze.b * line + c.b * alpha * (1.0f - line);

                reinterpret_cast<juce::PixelARGB*> (bits.getPixelPointer (tx, ty))
                    ->setARGB ((juce::uint8) juce::jlimit (0.0f, 255.0f, a * 255.0f), (juce::uint8) juce::jlimit (0.0f, 255.0f, r),
                               (juce::uint8) juce::jlimit (0.0f, 255.0f, g), (juce::uint8) juce::jlimit (0.0f, 255.0f, b));
            }
        }
    }

    cache.push_back ({ width, height, corner, amount, seed, image });

    if (cache.size() > 24)
        cache.erase (cache.begin());

    return image;
}

//==============================================================================
void drawPlate (juce::Graphics& g, juce::Rectangle<float> r, float corner, uint32_t seed, float amount)
{
    // A short shadow on the foil
    g.setColour (juce::Colours::black.withAlpha (0.08f));
    g.fillRoundedRectangle (r.translated (0.0f, 4.0f).expanded (1.0f), corner + 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.16f));
    g.fillRoundedRectangle (r.translated (0.0f, 2.0f), corner);

    juce::Path shape;
    shape.addRoundedRectangle (r, corner);

    // Polished silver mirrors the room: bright towards the top, a darker horizon below the middle,
    // lighter again towards the bottom
    juce::ColourGradient metal (juce::Colour (0xffeceef0), 0.0f, r.getY(), juce::Colour (0xffc8cdd2), 0.0f, r.getBottom(), false);
    metal.addColour (0.05, juce::Colour (0xfffafbfc));
    metal.addColour (0.32, juce::Colour (0xffe5e8eb));
    metal.addColour (0.6, juce::Colour (0xffcfd4d9));
    metal.addColour (0.8, juce::Colour (0xffdcdfe3));
    g.setGradientFill (metal);
    g.fillPath (shape);

    g.saveState();
    g.reduceClipRegion (shape);

    // The tarnish
    const auto image = tarnish (juce::roundToInt (r.getWidth()), juce::roundToInt (r.getHeight()), corner, seed, amount);
    g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
    g.drawImageTransformed (image, juce::AffineTransform::scale (2.0f).translated (r.getX() - 1.0f, r.getY() - 1.0f));

    // Dark spots where the film is thick: mostly along the edge
    juce::Random rng ((juce::int64) seed);
    const Film film { r.getWidth(), r.getHeight(), corner, amount, seed };
    const int candidates = juce::roundToInt (r.getWidth() * r.getHeight() / 500.0f);

    for (int i = 0; i < candidates; ++i)
    {
        const float x = rng.nextFloat() * r.getWidth(), y = rng.nextFloat() * r.getHeight();
        const float t = film.at (x, y);
        const float size = 0.5f + 1.5f * rng.nextFloat() * rng.nextFloat();
        const float alpha = 0.22f + 0.4f * rng.nextFloat();

        if (rng.nextFloat() > 1.6f * t * t)
            continue;

        const juce::Point<float> p (r.getX() + x, r.getY() + y);
        g.setGradientFill (juce::ColourGradient (umber.colour (alpha), p.x, p.y, umber.colour (0.0f), p.x + size * 1.6f, p.y, true));
        g.fillEllipse (juce::Rectangle<float> (size * 3.2f, size * 3.2f).withCentre (p));
    }

    // Fine scratches from polishing, mostly in one direction
    const int scratches = juce::roundToInt (r.getWidth() * r.getHeight() / 2600.0f);

    for (int i = 0; i < scratches; ++i)
    {
        const juce::Point<float> p (r.getX() + rng.nextFloat() * r.getWidth(), r.getY() + rng.nextFloat() * r.getHeight());
        const float angle = -0.32f + (rng.nextFloat() - 0.5f) * 0.5f;
        const float length = 8.0f + 55.0f * rng.nextFloat() * rng.nextFloat();
        const juce::Point<float> q (p.x + length * std::cos (angle), p.y + length * std::sin (angle));
        g.setColour (juce::Colours::black.withAlpha (0.04f));
        g.drawLine (juce::Line<float> (p.translated (0.0f, 0.6f), q.translated (0.0f, 0.6f)), 0.6f);
        g.setColour (juce::Colours::white.withAlpha (0.22f));
        g.drawLine (juce::Line<float> (p, q), 0.6f);
    }

    // The gloss, over the tarnish: the film is thin and clear, so the metal still shines through it.
    // A broad reflection at a slant, like a window, and a narrow bright streak beside it.
    {
        const juce::Point<float> from (r.getX(), r.getY()), to (r.getX() + r.getWidth() * 0.55f, r.getY() + r.getHeight() * 0.75f);
        juce::ColourGradient sheen (juce::Colours::white.withAlpha (0.0f), from.x, from.y, juce::Colours::white.withAlpha (0.0f), to.x, to.y, false);
        sheen.addColour (0.3, juce::Colours::white.withAlpha (0.0f));
        sheen.addColour (0.42, juce::Colours::white.withAlpha (0.2f));
        sheen.addColour (0.52, juce::Colours::white.withAlpha (0.1f));
        sheen.addColour (0.6, juce::Colours::white.withAlpha (0.0f));
        sheen.addColour (0.66, juce::Colours::white.withAlpha (0.0f));
        sheen.addColour (0.69, juce::Colours::white.withAlpha (0.26f));
        sheen.addColour (0.72, juce::Colours::white.withAlpha (0.0f));
        g.setGradientFill (sheen);
        g.fillRect (r);
    }

    g.restoreState();

    // The edge: lit along the top, a firm darker rim all round
    g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.95f), 0.0f, r.getY(),
                                             juce::Colours::white.withAlpha (0.0f), 0.0f, r.getY() + corner * 2.5f, false));
    g.drawRoundedRectangle (r.reduced (1.2f), juce::jmax (0.0f, corner - 1.2f), 1.2f);
    g.setColour (juce::Colour (0xff4a4744).withAlpha (0.65f));
    g.drawRoundedRectangle (r.reduced (0.5f), corner, 1.0f);
}

//==============================================================================
void drawFoil (juce::Graphics& g, juce::Rectangle<float> area, uint32_t seed)
{
    // A jittered grid of points at random heights, folded into flat triangles
    constexpr float spacing = 16.0f;
    const int nx = (int) std::ceil (area.getWidth() / spacing) + 3, ny = (int) std::ceil (area.getHeight() / spacing) + 3;
    std::vector<Vec3> v ((size_t) (nx * ny));

    for (int j = 0; j < ny; ++j)
    {
        for (int i = 0; i < nx; ++i)
        {
            const auto key = (uint32_t) (j * nx + i);
            const float x = area.getX() + ((float) i - 1.0f + 0.8f * (random (key * 2u, seed) - 0.5f)) * spacing;
            const float y = area.getY() + ((float) j - 1.0f + 0.8f * (random (key * 2u + 1u, seed) - 0.5f)) * spacing;
            const float z = 80.0f * fractal (x / 190.0f, y / 190.0f, seed + 3u, 4) + 15.0f * random (key, seed + 5u);
            v[(size_t) key] = { x, y, z };
        }
    }

    // Light from the upper left and towards the viewer (y grows downwards on the screen)
    const auto light = Vec3 { -0.42f, -0.62f, 0.66f }.normalised();
    const auto halfway = Vec3 { light.x, light.y, light.z + 1.0f }.normalised();
    constexpr Rgb crease { 92.0f, 98.0f, 107.0f }, lit { 232.0f, 235.0f, 239.0f }, glint { 253.0f, 254.0f, 255.0f };

    auto facet = [&] (const Vec3& a, const Vec3& b, const Vec3& c)
    {
        auto n = (b - a).cross (c - a).normalised();

        if (n.z < 0.0f)
            n = { -n.x, -n.y, -n.z };

        const float diffuse = juce::jmax (0.0f, n.dot (light));
        const float specular = std::pow (juce::jmax (0.0f, n.dot (halfway)), 28.0f);
        auto colour = mix (crease, lit, juce::jlimit (0.0f, 1.0f, 0.05f + 0.95f * diffuse * diffuse));
        colour = mix (colour, glint, juce::jmin (1.0f, 1.6f * specular));

        juce::Path t;
        t.addTriangle (a.x, a.y, b.x, b.y, c.x, c.y);
        g.setColour (colour.colour());
        g.fillPath (t);
        g.strokePath (t, juce::PathStrokeType (0.6f));   // closes the hairline seams between facets
    };

    for (int j = 0; j + 1 < ny; ++j)
    {
        for (int i = 0; i + 1 < nx; ++i)
        {
            const auto& a = v[(size_t) (j * nx + i)];
            const auto& b = v[(size_t) (j * nx + i + 1)];
            const auto& c = v[(size_t) ((j + 1) * nx + i)];
            const auto& d = v[(size_t) ((j + 1) * nx + i + 1)];

            if (random ((uint32_t) (j * nx + i), seed + 9u) < 0.5f)
            {
                facet (a, b, d);
                facet (a, d, c);
            }
            else
            {
                facet (a, b, c);
                facet (b, d, c);
            }
        }
    }

    // A little deeper towards the bottom
    g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.0f), 0.0f, area.getY(),
                                             juce::Colours::black.withAlpha (0.1f), 0.0f, area.getBottom(), false));
    g.fillRect (area);
}

//==============================================================================
void drawBlotches (juce::Graphics& g, juce::Rectangle<float> e, uint32_t seed, float strength)
{
    juce::Path clip;
    clip.addEllipse (e);
    g.saveState();
    g.reduceClipRegion (clip);

    const auto c = e.getCentre();
    const float R = e.getWidth() * 0.5f;

    // A darker film along the rim, where polishing does not reach
    juce::ColourGradient rim (bronze.colour (0.0f), c.x, c.y, bronze.colour (0.34f * strength), c.x + R, c.y, true);
    rim.addColour (0.7, bronze.colour (0.0f));
    g.setGradientFill (rim);
    g.fillEllipse (e);

    // and a few soft patches, golden to brown
    for (uint32_t k = 0; k < 5; ++k)
    {
        const float angle = random (k * 3u + 1u, seed) * juce::MathConstants<float>::twoPi;
        const float distance = R * (0.25f + 0.7f * random (k * 3u + 2u, seed));
        const float size = R * (0.3f + 0.35f * random (k * 3u + 3u, seed));
        const juce::Point<float> p (c.x + distance * std::cos (angle), c.y + distance * std::sin (angle));
        const auto film = k % 3 == 2 ? bronze : gold;
        const float alpha = (0.2f + 0.24f * random (k * 7u + 5u, seed)) * strength;
        g.setGradientFill (juce::ColourGradient (film.colour (alpha), p.x, p.y, film.colour (0.0f), p.x + size, p.y, true));
        g.fillEllipse (juce::Rectangle<float> (size * 2.0f, size * 2.0f).withCentre (p));
    }

    g.restoreState();
}
} // namespace slitage::ui::silver
