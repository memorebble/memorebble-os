/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pbl/kernel/compiler.h>

#include <pebble/services/timeline/notification_layout.h>

bool PBL_WEAK notification_layout_is_full_color(void) {
  return false;
}

GColor PBL_WEAK notification_layout_get_card_bg_color(const LayoutLayer *layout) {
  return GColorWhite;
}

GColor PBL_WEAK notification_layout_get_card_fg_color(const LayoutLayer *layout) {
  return GColorBlack;
}
