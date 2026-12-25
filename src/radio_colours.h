// Colours for the garage's music player: RGBA8 pixels, changed in place (radio_colours.cpp).
#pragma once
#include <cstdint>

void paint_radio(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height);
void paint_radio_dial(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height);
