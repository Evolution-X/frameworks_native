/*
 * SPDX-FileCopyrightText: PixelOS
 * SPDX-License-Identifier: Apache-2.0
 */

#include <android/rect.h>

// android-17.0.0_r2 made Rect::EMPTY_RECT an inline constexpr member, so libui no longer exports
// it, but prebuilt libraries built before r2 import it. android::Rect adds no data members to
// ARect. Including ui/Rect.h here would declare the inline member under the same symbol name.
extern "C" const ARect _ZN7android4Rect10EMPTY_RECTE = {0, 0, 0, 0};
