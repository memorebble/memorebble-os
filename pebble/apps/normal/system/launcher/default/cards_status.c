/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "cards_status.h"

#ifdef CONFIG_CLASSIC_UI

#include <inttypes.h>
#include <stdio.h>

#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/battery_state_service.h>
#include <pebble/applib/connection_service.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/graphics/draw/graphics.h>
#include <pebble/graphics/text/text.h>
#include <pebble/process_management/app_install_types.h>
#include <pebble/services/bluetooth/bluetooth_ctl.h>
#include <pebble/services/notifications/alerts_private.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <resource/resource_ids.auto.h>

static void prv_fill(GContext *ctx, GColor color, GRect rect) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, &rect);
}

//! Bolt of the battery box, as the horizontal span of each row
static const struct {
  uint8_t x;
  uint8_t w;
} s_bolt_rows[] = {{5, 1}, {4, 2}, {3, 3}, {2, 3}, {1, 3}, {0, 9},
                   {0, 9}, {4, 3}, {3, 3}, {3, 2}, {2, 2}, {2, 1}};

#define BOLT_WIDTH    9
#define BATTERY_WIDTH 23

static void prv_draw_bolt(GContext *ctx, GPoint origin) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_bolt_rows); i++) {
    prv_fill(ctx, GColorBlack,
             GRect(origin.x + s_bolt_rows[i].x, origin.y + i, s_bolt_rows[i].w, 1));
  }
}

void launcher_cards_draw_battery_box(GContext *ctx, GRect box) {
  const BatteryChargeState state = battery_state_service_peek();
  const uint8_t percent = state.charge_percent;
  const GColor color = state.is_charging ? (percent < 100 ? GColorChromeYellow : GColorIslamicGreen)
                                         : (percent <= 10 ? GColorRed : GColorIslamicGreen);
  prv_fill(ctx, color, box);

  // A bolt while charging, or the percentage, and then the battery
  const int16_t y = box.origin.y + 7;
  int16_t x;
  if (state.is_charging) {
    const int16_t gap = 4;
    const int16_t width = (percent < 100) ? (BOLT_WIDTH + gap + BATTERY_WIDTH) : BOLT_WIDTH;
    x = box.origin.x + (box.size.w - width) / 2;
    prv_draw_bolt(ctx, GPoint(x, y));
    if (percent >= 100) {
      return;
    }
    x += BOLT_WIDTH + gap;
  } else {
    const int16_t gap = 3;
    char text[8];
    snprintf(text, sizeof(text), "%" PRIu8 "%%", percent);
    const GFont font = fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD);
    const int16_t text_width =
        graphics_text_layout_get_max_used_size(ctx, text, font, GRect(0, 0, box.size.w, 22),
                                               GTextOverflowModeFill, GTextAlignmentLeft, nullptr)
            .w;
    x = box.origin.x + (box.size.w - text_width - gap - BATTERY_WIDTH) / 2;
    graphics_context_set_text_color(ctx, GColorBlack);
    graphics_draw_text(ctx, text, font, GRect(x, box.origin.y + 2, text_width, 22),
                       GTextOverflowModeFill, GTextAlignmentLeft, nullptr);
    x += text_width + gap;
  }

  prv_fill(ctx, GColorBlack, GRect(x, y, 20, 13));
  prv_fill(ctx, GColorBlack, GRect(x + 20, y + 3, 3, 7));
  prv_fill(ctx, color, GRect(x + 3, y + 3, 14 * PBL_CLAMP(percent, 10, 100) / 100, 7));
}

static LauncherCardsStatus prv_get_status(void) {
  if (bt_ctl_is_airplane_mode_on()) {
    return LauncherCardsStatus_AirplaneMode;
  } else if (!connection_service_peek_pebble_app_connection()) {
    return LauncherCardsStatus_Disconnected;
  } else if (do_not_disturb_is_active()) {
    return LauncherCardsStatus_QuietTime;
  } else if (alerts_get_mask() == AlertMaskPhoneCalls) {
    return LauncherCardsStatus_CallsOnly;
  }
  return LauncherCardsStatus_Connected;
}

void launcher_cards_draw_connection_box(GContext *ctx, LauncherCardsStatusIcon *icon, GRect box) {
  static const struct {
    GColor8 color;
    uint32_t icon_id;
  } s_styles[] = {
    [LauncherCardsStatus_AirplaneMode] =
        {{GColorChromeYellowARGB8}, RESOURCE_ID_CONNECTIVITY_BLUETOOTH_AIRPLANE_MODE},
    [LauncherCardsStatus_Disconnected] =
        {{GColorRedARGB8}, RESOURCE_ID_CONNECTIVITY_BLUETOOTH_DISCONNECTED},
    [LauncherCardsStatus_QuietTime] =
        {{GColorChromeYellowARGB8}, RESOURCE_ID_CONNECTIVITY_BLUETOOTH_DND},
    [LauncherCardsStatus_CallsOnly] =
        {{GColorVividCeruleanARGB8}, RESOURCE_ID_CONNECTIVITY_BLUETOOTH_CALLS_ONLY},
    [LauncherCardsStatus_Connected] = {
      {GColorVividCeruleanARGB8},
      RESOURCE_ID_CONNECTIVITY_BLUETOOTH_CONNECTED
    },
  };
  const LauncherCardsStatus status = prv_get_status();
  const GPoint center = grect_center_point(&box);
  prv_fill(ctx, s_styles[status].color, box);

  if (!icon->reel || (icon->status != status)) {
    kino_reel_destroy(icon->reel);
    icon->reel = kino_reel_create_with_resource_system(SYSTEM_APP, s_styles[status].icon_id);
    icon->status = status;
  }
  if (icon->reel) {
    const GSize size = kino_reel_get_size(icon->reel);
    kino_reel_draw(icon->reel, ctx, GPoint(center.x - size.w / 2, center.y - size.h / 2));
  }
}

#endif // CONFIG_CLASSIC_UI
