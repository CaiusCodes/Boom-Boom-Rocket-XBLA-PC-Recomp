// Mid-function hooks for the 21:9 / 32:9 wide view, called from the generated
// game code (patches/generated.json). Implemented in src/widescreen.cpp.
#pragma once
#include <rex/ppc/context.h>

// UI renderer (sub_820A2D10) at 0x820A3054: f31 = horizontal scale, f30 = x
// offset, r9 = the game's widescreen flag.
void BbrUiTransformHook(PPCRegister& f31, PPCRegister& f30, PPCRegister& r9);

// Same renderer: f0 = vertex shader vScale.x at 0x820A2DF4, and vOffset.x
// just after it is loaded at 0x820A2E44.
void BbrUiScaleXHook(PPCRegister& f0);
void BbrUiOffsetXHook(PPCRegister& f0);

// Arrow icon quad (sub_8206A600) at 0x8206A844: f0 = width/height factor (9/16).
void BbrArrowAspectHook(PPCRegister& f0);
