/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/graphics/draw/gcolor_definitions.h>
#include <pebble/graphics/draw/gtypes.h>

//! App menu showing one large colored card per app, as firmware 3.x did. It replaces the list
//! while one of the classic interfaces is selected in Settings.

//! Geometry, also used by the compositor to fold the card
typedef struct LauncherCardsLayout {
  int16_t x;
  int16_t y;
  //! Where the last card is. If that is not y, there is only room for one name: the next one below
  //! the card, or the previous one above the last card.
  int16_t y_last;
  int16_t width;
  int16_t height;
  //! Width of the card's frame
  int16_t frame;
  //! Height of the caption, which includes the frame below the picture, or zero
  int16_t caption_height;
  //! Height of the strips with the names of the neighbors, or zero
  int16_t strip_height;
} LauncherCardsLayout;

//! Layout which is selected in Settings
const LauncherCardsLayout *launcher_cards_get_layout(void);

//! Color around the cards: the accent color, if one is picked
GColor launcher_cards_get_bg_color(void);

//! Color of the frame of the card, and of its neighbors
GColor launcher_cards_get_frame_color(void);

//! Push the card menu window onto the app's window stack.
//! @param reset_scroll Forget the last selected card, unless the menu was left just now.
void launcher_cards_window_push(bool reset_scroll);

//! Color of the card selected last, also after the menu is closed
GColor launcher_cards_get_selected_color(void);

//! Where that card is on the screen
int16_t launcher_cards_get_selected_y(void);
