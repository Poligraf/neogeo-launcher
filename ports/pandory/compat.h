/* Force-included in the C++ files of the Pandory DX build: what GCC 6.3 (C++14) and SDL 2.0.7 lack. */
#pragma once
#ifdef __cplusplus
#if __cplusplus < 201703L
#include <algorithm>
namespace std {
template <class T> constexpr const T &clamp(const T &v, const T &lo, const T &hi)
{
    return v < lo ? lo : hi < v ? hi : v;
}
}
#endif
#include <SDL.h>
#if !SDL_VERSION_ATLEAST(2, 0, 14)
#define SDL_CONTROLLER_BUTTON_TOUCHPAD 20   /* never reported by 2.0.7; only named in the button list */
#endif
#endif
