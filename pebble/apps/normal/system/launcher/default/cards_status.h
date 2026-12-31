/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/ui/kino/reel.h>

// The boxes at the bottom of the Settings card

#define LAUNCHER_CARDS_BOX_HEIGHT 27

//! What the connection box of the Settings card shows, the first one that applies
typedef enum LauncherCardsStatus {
  LauncherCardsStatus_AirplaneMode,
  LauncherCardsStatus_Disconnected,
  LauncherCardsStatus_QuietTime,
  LauncherCardsStatus_CallsOnly,
  LauncherCardsStatus_Connected,
} LauncherCardsStatus;

//! Icon of the connection box, loaded when it is first drawn. The owner destroys the reel.
typedef struct LauncherCardsStatusIcon {
  KinoReel *reel;
  LauncherCardsStatus status;
} LauncherCardsStatusIcon;

void launcher_cards_draw_battery_box(GContext *ctx, GRect box);

//! Tells whether the phone is connected, and what keeps it from interrupting
void launcher_cards_draw_connection_box(GContext *ctx, LauncherCardsStatusIcon *icon, GRect box);
