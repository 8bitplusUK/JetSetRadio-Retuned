// The garage's INTERNET sign becomes EXPLORE: RGBA8 pixels, changed in place (explore_sign.cpp).
#pragma once
#include <cstdint>

void paint_sign_white(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height);
void paint_sign_blue(std::uint32_t* pixels, std::uint32_t width, std::uint32_t height);
