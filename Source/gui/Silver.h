#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include <cstdint>

namespace slitage::ui::silver
{
/** Unpolished silver, drawn from noise: no pictures are shipped, and every surface looks the same each
    time the plug-in opens, because the patterns come from fixed seeds.

    What tarnished silver looks like: a polished, cool grey metal that mirrors the room in soft bands,
    clouded by patches of tarnish. A thin film of silver sulfide is golden, a thicker one bronze and
    brown, the oldest almost black. It is heaviest along the edges and in the corners, where polishing
    does not reach, and small dark spots grow where the surface was touched. */

/** Smooth noise in 0..1 (value noise with a quintic fade), and its fractal sum over octaves. */
float noise (float x, float y, uint32_t seed) noexcept;
float fractal (float x, float y, uint32_t seed, int octaves) noexcept;

/** A random number in 0..1 for an integer key. */
float random (uint32_t key, uint32_t seed) noexcept;

/** The tarnish of a surface of width x height logical pixels with rounded corners: an image at half that
    resolution, transparent where the silver is clean. Cached, so it is computed once per size and seed. */
juce::Image tarnish (int width, int height, float corner, uint32_t seed, float amount);

/** A plate of tarnished silver: the polished metal, its tarnish, fine scratches, a lit top edge and a
    short shadow below it (which falls up to 5 pixels outside the area). */
void drawPlate (juce::Graphics&, juce::Rectangle<float> area, float corner, uint32_t seed, float tarnishAmount = 1.0f);

/** Crumpled aluminium foil: small flat facets that each catch the light differently. */
void drawFoil (juce::Graphics&, juce::Rectangle<float> area, uint32_t seed);

/** Soft patches of tarnish on a small round part (a knob, the cap of a meter), clipped to the ellipse,
    and a darker film along its rim. */
void drawBlotches (juce::Graphics&, juce::Rectangle<float> ellipse, uint32_t seed, float strength = 1.0f);

/** A stable seed from a name (the same name gives the same pattern). */
uint32_t seedOf (const juce::String& name) noexcept;
} // namespace slitage::ui::silver
