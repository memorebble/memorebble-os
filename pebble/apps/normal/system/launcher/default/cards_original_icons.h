/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/graphics/draw/graphics.h>

//! Whether the build has the Watchfaces icon of firmware 3.x. That is optional: the build defines
//! this if cards_original_icons.c is next to this file.
#ifndef LAUNCHER_CARDS_HAS_ORIGINAL_ICONS
#define LAUNCHER_CARDS_HAS_ORIGINAL_ICONS 0
#endif

//! Draw the current frame of the icon of the Watchfaces card.
//! @param top_center Middle of the upper edge of the card
//! @param card_width Width of a card with the size of the icon in proportion
//! @param elapsed_ms Time since the card has settled, 0 while it moves in
void launcher_cards_draw_watchfaces_icon(GContext *ctx, GPoint top_center, int16_t card_width,
                                         uint32_t elapsed_ms);

//! Distance of the middle of the icon from the upper edge of the card
int16_t launcher_cards_get_watchfaces_icon_center_y(int16_t card_width);
