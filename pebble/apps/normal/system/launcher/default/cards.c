/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <pebble/apps/system/launcher/default/cards.h>

#ifdef CONFIG_CLASSIC_UI

#include "cards_live_text.h"
#include "cards_original_icons.h"
#include "cards_status.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <pbl/kernel/assert.h>
#include <pbl/kernel/compiler.h>
#include <pbl/kernel/scratch.h>
#include <pbl/kernel/time.h>
#include <pbl/util/math.h>
#include <pbl/util/math_fixed.h>
#include <pbl/util/size.h>
#include <pbl/util/string.h>
#include <pbl/util/units.h>
#include <pbl/wire/wire.h>

#include <pebble/applib/app_focus_service.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/app_timer.h>
#include <pebble/applib/battery_state_service.h>
#include <pebble/applib/connection_service.h>
#include <pebble/applib/graphics/fonts.h>
#include <pebble/applib/graphics/text.h>
#include <pebble/applib/pbl_std/pbl_std.h>
#include <pebble/apps/system/launcher/launcher.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/core/pebble_tasks.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/animation/gdraw_command_transforms.h>
#include <pebble/graphics/draw/graphics.h>
#include <pebble/graphics/draw/raw_image.h>
#include <pebble/graphics/text/text.h>
#include <pebble/graphics/ui/theme.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/process_management/app_manager.h>
#include <pebble/process_management/process_manager.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/alarms/alarm.h>
#include <pebble/services/app_glances/app_glance_service.h>
#include <pebble/services/bluetooth/bluetooth_ctl.h>
#include <pebble/services/clock.h>
#include <pebble/services/imaging.h>
#include <pebble/services/music.h>
#include <pebble/services/notifications/do_not_disturb.h>
#include <pebble/services/notifications/notifications.h>
#include <pebble/services/timeline/timeline_resources.h>
#include <pebble/services/weather/weather_service.h>
#include <pebble/services/weather/weather_types.h>
#include <pebble/shell/prefs.h>
#include <pebble/syscalls.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/kino/reel.h>
#include <resource/resource_ids.auto.h>

#define CARD_APP_ICON_SCALE   3
#define CARD_APP_ICON_MAX_LEN (8 * 1024)

#define SCROLL_REPEAT_INTERVAL_MS 200
#define NUM_SCROLL_OUT_STEPS      3
#define NUM_SCROLL_IN_STEPS       5
#define NUM_SCROLL_STEPS          (NUM_SCROLL_OUT_STEPS + NUM_SCROLL_IN_STEPS)
//! Until this step the incoming card is where the name of the item after it goes
#define SCROLL_IN_BOTH_STRIPS_STEP 2

// Text that is too long moves to its end once, and then starts over
#define MARQUEE_DELAY_MS     1000
#define MARQUEE_HOLD_MS      1500
#define MARQUEE_PX_PER_S     45
#define MARQUEE_TEXT_PADDING 3

#define ALBUM_ART_DELAY_MS       300
#define ALBUM_ART_RETRY_DELAY_MS 3000
#define ALBUM_ART_MAX_RETRIES    2
//! Album art is only fetched if the system still has this much memory in one piece afterwards
#define ALBUM_ART_FREE_RESERVE (32 * 1024)

//! Sizes of the text on the cards. The text size setting moves them one up or down.
typedef enum CardFont {
  CardFont_14,
  CardFont_18,
  CardFont_24,
  CardFont_28,
} CardFont;

static const struct {
  const char *key;
  uint8_t height;
  uint8_t capitals_center_y;
} s_card_fonts[] = {
  [CardFont_14] = {FONT_KEY_GOTHIC_14_BOLD, 14, 9},
  [CardFont_18] = {FONT_KEY_GOTHIC_18_BOLD, 18, 12},
  [CardFont_24] = {FONT_KEY_GOTHIC_24_BOLD, 24, 17},
  [CardFont_28] = {FONT_KEY_GOTHIC_28_BOLD, 28, 19},
};

//! Font of the live text, the captions and the names on cards without an icon
#define CARD_TEXT_FONT CardFont_24

#define CARD_TEXT_BOX_HEIGHT 28
#define LARGE_NAME_MAX_LINES 3

typedef struct CardLayout {
  LauncherCardsLayout card;
  uint8_t icon_size;
  uint8_t settings_icon_size;
  //! Width of the card that the Watchfaces icon is drawn for
  uint8_t watchfaces_icon_width;
  uint8_t title_y;
  uint8_t title_height; //!< Zero if there is no title
  uint8_t text_y;
  int8_t top_strip_text_y;
  int8_t bottom_strip_text_y;
  //! Font of the title and of the names of the neighbors
  CardFont title_font;
} CardLayout;

//! Names of both neighbors
#define COMPACT_CARD .x = 33, .y = 40, .y_last = 40, .width = 134, .height = 148, .strip_height = 33
//! Name of the next item, as in firmware 3.x
#define DEFAULT_CARD .x = 24, .y = 12, .y_last = 36, .width = 152, .height = 180, .strip_height = 28
//! Only half dots, the card is as large as the default one
#define FULL_SCREEN_CARD .x = 24, .y = 24, .y_last = 24, .width = 152, .height = 180

//! Firmware 3.x: title, icon and text are on the color of the app
static const CardLayout s_classic_layouts[] = {
  [ShellMenuSize_Compact] =
      {
        .card = {COMPACT_CARD, .frame = 3},
        .icon_size = 89,
        .settings_icon_size = 56,
        .watchfaces_icon_width = 134,
        .title_y = 5,
        .title_height = 20,
        .text_y = 112,
        .top_strip_text_y = 5,
        .bottom_strip_text_y = 5,
        .title_font = CardFont_18,
      },
  [ShellMenuSize_Default] =
      {
        .card = {DEFAULT_CARD, .frame = 4},
        .icon_size = 112,
        .settings_icon_size = 70,
        .watchfaces_icon_width = 168,
        .title_y = 4,
        .title_height = 25,
        .text_y = 142,
        .top_strip_text_y = -1,
        .bottom_strip_text_y = 1,
        .title_font = CardFont_24,
      },
  [ShellMenuSize_FullScreen] = {
    .card = {FULL_SCREEN_CARD, .frame = 4},
    .icon_size = 112,
    .settings_icon_size = 70,
    .watchfaces_icon_width = 168,
    .title_y = 4,
    .title_height = 25,
    .text_y = 142,
    .title_font = CardFont_24,
  },
};
static_assert(PBL_ARRAY_SIZE(s_classic_layouts) == ShellMenuSizeCount);

//! Kickstarter video: a picture in a thick frame, with the text as its caption
static const CardLayout s_kickstarter_layouts[] = {
  [ShellMenuSize_Compact] =
      {
        .card = {COMPACT_CARD, .frame = 5, .caption_height = 31},
        .icon_size = 72,
        .settings_icon_size = 54,
        .watchfaces_icon_width = 108,
        .title_y = 4,
        .title_height = 20,
        .text_y = 116,
        .top_strip_text_y = 5,
        .bottom_strip_text_y = 5,
        .title_font = CardFont_18,
      },
  [ShellMenuSize_Default] =
      {
        .card = {DEFAULT_CARD, .frame = 7, .caption_height = 38},
        .icon_size = 80,
        .settings_icon_size = 64,
        .watchfaces_icon_width = 134,
        .title_y = 3,
        .title_height = 25,
        .text_y = 145,
        .top_strip_text_y = -1,
        .bottom_strip_text_y = 1,
        .title_font = CardFont_24,
      },
  [ShellMenuSize_FullScreen] = {
    .card = {FULL_SCREEN_CARD, .frame = 7, .caption_height = 38},
    .icon_size = 80,
    .settings_icon_size = 64,
    .watchfaces_icon_width = 134,
    .text_y = 145,
  },
};
static_assert(PBL_ARRAY_SIZE(s_kickstarter_layouts) == ShellMenuSizeCount);

// How a scroll moves things, for each frame and for the height of a compact card
#define SCROLL_CARD_HEIGHT 148
//! Offset of the outgoing card, away from the new item
static const int16_t s_scroll_out[NUM_SCROLL_OUT_STEPS] = {0, 2, 34};
//! Offsets of the incoming card, the name strips and the half dots
static const struct {
  int16_t card;
  int8_t strip;
  int8_t dot;
} s_scroll_in[NUM_SCROLL_IN_STEPS] = {{138, 6, 4}, {96, 2, 0}, {-8, 0, 0}, {-2, 0, 0}, {0, 0, 0}};

//! Row widths of the half dots, from the edge of the screen inwards
static const uint8_t s_dot_widths[] = {15, 15, 13, 11, 9, 5};

//! Icon sizes which the vertical positions of the icons of firmware 3.x are for
#define SMALL_ICON_SIZE     89
#define LARGE_ICON_SIZE     112
#define SMALL_ICON_CENTER_Y 74
#define LARGE_ICON_CENTER_Y 92

typedef struct CardStyle {
  AppInstallId app_id;
  uint32_t icon_id;
  uint8_t small_icon_y;
  uint8_t large_icon_y;
  GColor8 text_color;
} CardStyle;

static const CardStyle s_card_styles[] = {
  {APP_ID_SETTINGS, RESOURCE_ID_SETTINGS_LARGE, 40, 50, {GColorBlackARGB8}},
  {APP_ID_MUSIC, RESOURCE_ID_AUDIO_CASSETTE_LARGE, 26, 32, {GColorBlackARGB8}},
  {APP_ID_NOTIFICATIONS, RESOURCE_ID_NOTIFICATION_GENERIC_LARGE, 28, 36, {GColorBlackARGB8}},
  {APP_ID_ALARMS, RESOURCE_ID_ALARM_CLOCK_LARGE_STATIC, 26, 32, {GColorBlackARGB8}},
  {APP_ID_HEALTH_APP, RESOURCE_ID_HEART_LARGE, 30, 40, {GColorBlackARGB8}},
  {APP_ID_WORKOUT, RESOURCE_ID_ACTIVITY_LARGE, 28, 36, {GColorBlackARGB8}},
  // The weather has its own icon and colors
  {APP_ID_WEATHER, RESOURCE_ID_PARTLY_CLOUDY_LARGE, 28, 36, {GColorBlackARGB8}},
  {APP_ID_SEND_TEXT, RESOURCE_ID_GENERIC_SMS_LARGE, 28, 36, {GColorBlackARGB8}},
  {APP_ID_REMINDERS, RESOURCE_ID_GENERIC_REMINDER_LARGE, 28, 36, {GColorBlackARGB8}},
  {APP_ID_TIMELINE_FULL, RESOURCE_ID_DAY_SEPARATOR_LARGE, 28, 36, {GColorWhiteARGB8}},
};

//! What a card shows, ready to be drawn
typedef struct CardContent {
  AppInstallId app_id;
  GColor color;
  GColor text_color;
  //! The icon: at most one of the pointers is set
  KinoReel *reel;
  GDrawCommandImage *image;
  bool has_live_text; //!< Whether the live text is up to date, it may be empty
  time_t live_text_refresh_time;
  int16_t live_text_width;
  char live_text[LAUNCHER_CARDS_LIVE_TEXT_SIZE];
} CardContent;

typedef struct LauncherCardsData {
  Window window;
  AppMenuDataSource data_source;
  const CardLayout *layout;
  int8_t font_step; //!< What the text size setting adds to a CardFont

  uint16_t index;

  Animation *scroll_animation;
  uint8_t scroll_step;
  bool scroll_forward;
  uint16_t scroll_from_index;

  //! The current card's content and the previous one's
  CardContent contents[2];
  LauncherCardsStatusIcon status_icon;
  struct pbl_wire_subscriber airplane_mode_subscriber;
  struct pbl_wire_subscriber quiet_time_subscriber;
  struct pbl_wire_subscriber alarm_subscriber;
  struct pbl_wire_subscriber app_glance_subscriber;
  struct pbl_wire_subscriber music_subscriber;
  struct pbl_wire_subscriber notification_subscriber;
  struct pbl_wire_subscriber weather_subscriber;
  AppTimer *live_text_timer;

  //! Redraws the card while the Watchfaces icon or a text moves
  Animation *card_animation;
  pbl_tick_t card_start_ticks; //!< When the card has settled, or zero
  bool in_focus;

  bool uses_album_art;
  uint8_t album_art_retries;
  uint8_t album_art_generation;
  AppTimer *album_art_timer;

  AppInstallId app_to_launch_after_next_render;
} LauncherCardsData;

//! What to restore when coming back to the menu
static struct {
  bool valid;
  uint64_t leave_time;
  AppInstallId app_id;
  GColor color;
  int16_t card_y;
  const CardLayout *layout;
} s_persisted;

/////////////////////////////
// Layout

static const CardLayout *prv_get_layout(void) {
  const ShellMenuSize size = shell_prefs_get_menu_size();
  return (shell_prefs_get_interface() == ShellInterface_Kickstarter) ? &s_kickstarter_layouts[size]
                                                                     : &s_classic_layouts[size];
}

static int8_t prv_get_font_step(void) {
  return PBL_CLAMP((int)system_theme_get_content_size() - (int)PreferredContentSizeDefault, -1, 1);
}

static CardFont prv_get_font(const LauncherCardsData *data, CardFont font) {
  return font + data->font_step;
}

const LauncherCardsLayout *launcher_cards_get_layout(void) {
  // The setting may have changed while the menu was open
  return &(s_persisted.layout ?: prv_get_layout())->card;
}

GColor launcher_cards_get_bg_color(void) {
  if (!shell_prefs_is_accent_color_default()) {
    return shell_prefs_get_theme_highlight_color();
  }
  return sys_dark_mode_is_active() ? GColorDarkGray : GColorLightGray;
}

GColor launcher_cards_get_frame_color(void) {
  return sys_dark_mode_is_active() ? GColorBlack : GColorWhite;
}

/////////////////////////////
// Data

static AppMenuNode *prv_get_node(LauncherCardsData *data, uint16_t index) {
  return app_menu_data_source_get_node_at_index(&data->data_source, index);
}

static bool prv_has_next(LauncherCardsData *data, uint16_t index) {
  return index + 1 < app_menu_data_source_get_count(&data->data_source);
}

static int16_t prv_get_card_y(LauncherCardsData *data, uint16_t index) {
  const bool is_last = (index > 0) && !prv_has_next(data, index);
  return is_last ? data->layout->card.y_last : data->layout->card.y;
}

static const CardStyle *prv_get_style(AppInstallId app_id) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_card_styles); i++) {
    if (s_card_styles[i].app_id == app_id) {
      return &s_card_styles[i];
    }
  }
  return nullptr;
}

/////////////////////////////
// Content

static void prv_unload_content(CardContent *content) {
  gdraw_command_image_destroy(content->image);
  kino_reel_destroy(content->reel);
  *content = (CardContent){};
}

static void prv_unload_contents(LauncherCardsData *data) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(data->contents); i++) {
    prv_unload_content(&data->contents[i]);
  }
}

//! Resources can be mapped straight from flash, so scale a copy
static GDrawCommandImage *prv_create_scaled_image(GDrawCommandImage *image, int16_t width) {
  GDrawCommandImage *scaled = image ? gdraw_command_image_clone(image) : nullptr;
  if (!scaled) {
    return nullptr;
  }
  const GSize from = gdraw_command_image_get_bounds_size(image);
  const Fixed_S16_3 scale = Fixed_S16_3((width << FIXED_S16_3_PRECISION) / PBL_MAX(from.w, 1));
  gdraw_command_image_scale(scaled, GSize(width, from.h * width / PBL_MAX(from.w, 1)));
  gdraw_command_list_scale_stroke_width(gdraw_command_image_get_command_list(scaled), scale, scale,
                                        GStrokeWidthOpMultiply, GStrokeWidthOpMultiply, 0);
  return scaled;
}

//! How much to enlarge the menu icon of an app
static int16_t prv_get_app_icon_scale(const LauncherCardsData *data, GSize size) {
  const int16_t longest = PBL_MAX(PBL_MAX(size.w, size.h), 1);
  return PBL_CLAMP(data->layout->icon_size / longest, 1, CARD_APP_ICON_SCALE);
}

#ifdef CONFIG_SERVICE_WEATHER
//! The weather decides on the icon and the colors of its card
static uint32_t prv_load_weather(CardContent *content) {
  WeatherLocationForecast *forecast = weather_service_create_default_forecast();
  WeatherType type = forecast ? forecast->current_weather_type : WeatherType_Generic;
  weather_service_destroy_default_forecast(forecast);
  if (type == WeatherType_Unknown) {
    type = WeatherType_Generic;
  }
  content->color = weather_type_get_bg_color(type);
  content->text_color = weather_type_get_text_color(type);
  AppResourceInfo info;
  const bool is_found = timeline_resources_get_id_system(
      weather_type_get_timeline_resource_id(type), TimelineResourceSizeLarge, SYSTEM_APP, &info);
  return is_found ? info.res_id : (uint32_t)RESOURCE_ID_PARTLY_CLOUDY_LARGE;
}
#endif

static void prv_load_content(const LauncherCardsData *data, CardContent *content,
                             const AppMenuNode *node) {
  const CardStyle *style = prv_get_style(node->install_id);
  content->app_id = node->install_id;
  content->color = gcolor_is_invisible(node->color) ? GColorPictonBlue : node->color;
  content->text_color = style ? style->text_color : gcolor_legible_over(content->color);

  if (style) {
    uint32_t icon_id = style->icon_id;
#ifdef CONFIG_SERVICE_WEATHER
    if (node->install_id == APP_ID_WEATHER) {
      icon_id = prv_load_weather(content);
    }
#endif
    const bool is_settings = (node->install_id == APP_ID_SETTINGS);
    GDrawCommandImage *image = gdraw_command_image_create_with_resource_system(SYSTEM_APP, icon_id);
    content->image = prv_create_scaled_image(
        image, is_settings ? data->layout->settings_icon_size : data->layout->icon_size);
    gdraw_command_image_destroy(image);
    return;
  }

  // Apps bring their own small menu icon
  if ((node->icon_resource_id != RESOURCE_ID_INVALID) &&
      (sys_resource_size(node->app_num, node->icon_resource_id) <= CARD_APP_ICON_MAX_LEN)) {
    content->reel = kino_reel_create_with_resource_system(node->app_num, node->icon_resource_id);
  }
  // Firmware 3.x shows just the name of these apps, but a picture needs something to show
  if (!content->reel && (data->layout->card.caption_height > 0)) {
    content->reel = kino_reel_create_with_resource_system(
        SYSTEM_APP, RESOURCE_ID_MENU_LAYER_GENERIC_WATCHAPP_ICON);
  }
  if (content->reel) {
    const GSize size = kino_reel_get_size(content->reel);
    content->image = prv_create_scaled_image(kino_reel_get_gdraw_command_image(content->reel),
                                             size.w * prv_get_app_icon_scale(data, size));
  }
  if (content->image) {
    kino_reel_destroy(content->reel);
    content->reel = nullptr;
  }
}

static CardContent *prv_get_content(LauncherCardsData *data, const AppMenuNode *node) {
  for (size_t i = 0; i < PBL_ARRAY_SIZE(data->contents); i++) {
    if (data->contents[i].app_id == node->install_id) {
      return &data->contents[i];
    }
  }
  // Replace the content that isn't the current card's
  const AppMenuNode *current = prv_get_node(data, data->index);
  const bool keep_first = (data->contents[0].app_id == current->install_id);
  CardContent *content = &data->contents[keep_first ? 1 : 0];
  prv_unload_content(content);
  prv_load_content(data, content, node);
  return content;
}

static int16_t prv_get_picture_width(const LauncherCardsData *data) {
  return data->layout->card.width - 2 * data->layout->card.frame;
}

static void prv_update_live_text(LauncherCardsData *data, CardContent *content,
                                 const AppMenuNode *node) {
  if (content->has_live_text) {
    return;
  }
  content->has_live_text = true;
  content->live_text_refresh_time =
      launcher_cards_get_live_text(node, content->live_text, sizeof(content->live_text));
  content->live_text_width =
      PBL_IS_EMPTY_STRING(content->live_text)
          ? 0
          : app_graphics_text_layout_get_content_size(
                content->live_text,
                fonts_get_system_font(s_card_fonts[prv_get_font(data, CARD_TEXT_FONT)].key),
                GRect(0, 0, INT16_MAX / 2, CARD_TEXT_BOX_HEIGHT), GTextOverflowModeFill,
                GTextAlignmentLeft)
                .w;
}

//! How much of the live text does not fit
static int16_t prv_get_marquee_distance(const LauncherCardsData *data, const CardContent *content) {
  return PBL_MAX(
      content->live_text_width - (prv_get_picture_width(data) - 2 * MARQUEE_TEXT_PADDING), 0);
}

static uint32_t prv_get_marquee_duration_ms(const LauncherCardsData *data,
                                            const CardContent *content) {
  const uint32_t distance = prv_get_marquee_distance(data, content);
  return distance ? (MARQUEE_DELAY_MS + distance * 1000 / MARQUEE_PX_PER_S + MARQUEE_HOLD_MS) : 0;
}

static GColor prv_get_bitmap_pixel(const GBitmap *bitmap, int16_t x, int16_t y) {
  const GBitmapFormat format = gbitmap_get_format(bitmap);
  const GBitmapDataRowInfo row = gbitmap_get_data_row_info(bitmap, y);
  if (format == GBitmapFormat1Bit) {
    // Without transparency, the light pixels are the background
    return ((row.data[x / 8] >> (x % 8)) & 1) ? GColorClear : GColorBlack;
  }
  const uint8_t bpp = gbitmap_get_bits_per_pixel(format);
  if (bpp == 8) {
    return (GColor){.argb = row.data[x]};
  }
  const uint8_t value =
      raw_image_get_value_for_bitdepth(row.data, x, 0, gbitmap_get_bytes_per_row(bitmap), bpp);
  return gbitmap_get_palette(bitmap)[value];
}

static void prv_draw_scaled_bitmap(GContext *ctx, const LauncherCardsData *data,
                                   const GBitmap *bitmap, GPoint center) {
  const GRect bounds = gbitmap_get_bounds(bitmap);
  const int16_t scale = prv_get_app_icon_scale(data, bounds.size);
  const int16_t max_size = data->layout->icon_size;
  const GSize size = GSize(PBL_MIN(bounds.size.w, max_size), PBL_MIN(bounds.size.h, max_size));
  const GPoint origin = GPoint(center.x - (size.w * scale) / 2, center.y - (size.h * scale) / 2);
  for (int16_t y = 0; y < size.h; y++) {
    for (int16_t x = 0; x < size.w; x++) {
      const GColor color = prv_get_bitmap_pixel(bitmap, bounds.origin.x + x, bounds.origin.y + y);
      if (color.a < 2) {
        continue;
      }
      graphics_context_set_fill_color(ctx, gcolor_closest_opaque(color));
      graphics_fill_rect(ctx, &GRect(origin.x + x * scale, origin.y + y * scale, scale, scale));
    }
  }
}

/////////////////////////////
// Drawing

static void prv_fill(GContext *ctx, GColor color, GRect rect) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_rect(ctx, &rect);
}

//! Fit a box for a line of text in the given font to the text size setting
static GRect prv_get_text_box(const LauncherCardsData *data, CardFont font, GRect box) {
  const CardFont sized_font = prv_get_font(data, font);
  box.origin.y += s_card_fonts[font].capitals_center_y - s_card_fonts[sized_font].capitals_center_y;
  // Not high enough for a second line
  box.size.h = s_card_fonts[sized_font].height + 4;
  return box;
}

//! @param font Font for the default text size, which the box is for
static void prv_draw_centered_text(GContext *ctx, const LauncherCardsData *data, const char *text,
                                   CardFont font, GColor color, GRect box) {
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, text, fonts_get_system_font(s_card_fonts[prv_get_font(data, font)].key),
                     prv_get_text_box(data, font, box), GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentCenter, nullptr);
}

static void prv_cut_corners(GContext *ctx, const GRect *rect, bool top, bool bottom) {
  const GColor color = launcher_cards_get_bg_color();
  for (int16_t i = 0; i < 3; i++) {
    const int16_t w = 3 - i;
    const int16_t right = grect_get_max_x(rect) - w;
    if (top) {
      prv_fill(ctx, color, GRect(rect->origin.x, rect->origin.y + i, w, 1));
      prv_fill(ctx, color, GRect(right, rect->origin.y + i, w, 1));
    }
    if (bottom) {
      const int16_t y = grect_get_max_y(rect) - 1 - i;
      prv_fill(ctx, color, GRect(rect->origin.x, y, w, 1));
      prv_fill(ctx, color, GRect(right, y, w, 1));
    }
  }
}

//! Name of the previous item at the top or of the next one at the bottom. A positive offset pushes
//! it further into the screen.
static void prv_draw_strip(GContext *ctx, LauncherCardsData *data, uint16_t index, bool bottom,
                           int16_t offset) {
  const LauncherCardsLayout *card = &data->layout->card;
  const int16_t height = card->strip_height + offset;
  const GRect rect =
      GRect(card->x, bottom ? (PBL_DISPLAY_HEIGHT - height) : 0, card->width, height);
  const GColor color = launcher_cards_get_frame_color();
  prv_fill(ctx, color, rect);
  prv_cut_corners(ctx, &rect, bottom, !bottom);
  int16_t text_y = bottom ? (rect.origin.y + data->layout->bottom_strip_text_y)
                          : (offset + data->layout->top_strip_text_y);
  if (!bottom) {
    // Keep the descenders of a larger font on the strip
    const GRect text_box = prv_get_text_box(data, data->layout->title_font, GRect(0, text_y, 0, 0));
    text_y -= PBL_MAX(grect_get_max_y(&text_box) - height, 0);
  }
  prv_draw_centered_text(ctx, data, prv_get_node(data, index)->name, data->layout->title_font,
                         gcolor_legible_over(color),
                         GRect(rect.origin.x + 4, text_y, rect.size.w - 8, CARD_TEXT_BOX_HEIGHT));
}

static void prv_draw_half_dot(GContext *ctx, bool bottom, int16_t offset) {
  const GColor color = launcher_cards_get_frame_color();
  for (int16_t i = offset; i < (int16_t)PBL_ARRAY_SIZE(s_dot_widths); i++) {
    const int16_t w = s_dot_widths[i];
    const int16_t row = i - offset;
    prv_fill(
        ctx, color,
        GRect(PBL_DISPLAY_WIDTH / 2 - w / 2, bottom ? (PBL_DISPLAY_HEIGHT - 1 - row) : row, w, 1));
  }
}

//! The hints about the neighbors: a strip with the name where there is room, or a half dot
static void prv_draw_neighbors(GContext *ctx, LauncherCardsData *data, uint16_t index,
                               bool draw_prev_strip, bool draw_next_strip, int16_t strip_offset,
                               int16_t dot_offset) {
  const LauncherCardsLayout *card = &data->layout->card;
  const bool has_strips = (card->strip_height > 0);
  const bool has_prev = (index > 0);
  const bool has_next = prv_has_next(data, index);
  // With room for only one name, that of the previous item is just for the last one
  if (has_prev && (!has_strips || (has_next && (card->y != card->y_last)))) {
    prv_draw_half_dot(ctx, false /* bottom */, dot_offset);
  } else if (has_prev && draw_prev_strip) {
    prv_draw_strip(ctx, data, index - 1, false /* bottom */, strip_offset);
  }
  if (has_next && !has_strips) {
    prv_draw_half_dot(ctx, true /* bottom */, dot_offset);
  } else if (has_next && draw_next_strip) {
    prv_draw_strip(ctx, data, index + 1, true /* bottom */, strip_offset);
  }
}

//! Time since the card has settled, or zero
static uint32_t prv_get_elapsed_ms(const LauncherCardsData *data, uint16_t index) {
  const bool is_leaving = data->scroll_animation && (index != data->index);
  if ((!data->card_animation && !is_leaving) || (data->card_start_ticks == 0)) {
    return 0;
  }
  return (pbl_uptime_ticks() - data->card_start_ticks) * 1000 / PBL_TICK_HZ;
}

static void prv_draw_live_text(GContext *ctx, const LauncherCardsData *data,
                               const CardContent *content, GColor color, GRect box,
                               uint32_t elapsed_ms) {
  const int16_t distance = prv_get_marquee_distance(data, content);
  if (distance == 0) {
    prv_draw_centered_text(ctx, data, content->live_text, CARD_TEXT_FONT, color, box);
    return;
  }

  box = prv_get_text_box(data, CARD_TEXT_FONT, box);
  int16_t offset = 0;
  if ((elapsed_ms > MARQUEE_DELAY_MS) &&
      (elapsed_ms < prv_get_marquee_duration_ms(data, content))) {
    offset = PBL_MIN((elapsed_ms - MARQUEE_DELAY_MS) * MARQUEE_PX_PER_S / 1000, (uint32_t)distance);
  }
  const GDrawState saved_state = graphics_context_get_drawing_state(ctx);
  grect_clip(&ctx->draw_state.clip_box, &box);
  GRect text_box = grect_inset(box, GEdgeInsets(0, MARQUEE_TEXT_PADDING));
  if (offset > 0) {
    text_box.origin.x -= offset;
    text_box.size.w = content->live_text_width + 8;
  }
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, content->live_text,
                     fonts_get_system_font(s_card_fonts[prv_get_font(data, CARD_TEXT_FONT)].key),
                     text_box,
                     (offset > 0) ? GTextOverflowModeFill : GTextOverflowModeTrailingEllipsis,
                     GTextAlignmentLeft, nullptr);
  graphics_context_set_drawing_state(ctx, saved_state);
}

//! Draw the album art of the song which is playing
//! @return false if there is none
static bool prv_draw_album_art(GContext *ctx, const LauncherCardsData *data,
                               const CardContent *content, const GRect *picture) {
  if (!data->uses_album_art || PBL_IS_EMPTY_STRING(content->live_text) ||
      !music_album_art_is_current()) {
    return false;
  }
  const GBitmap *art = music_album_art_lock();
  if (art) {
    const GSize size = art->bounds.size;
    const GPoint center = grect_center_point(picture);
    const GDrawState saved_state = graphics_context_get_drawing_state(ctx);
    grect_clip(&ctx->draw_state.clip_box, picture);
    graphics_context_set_compositing_mode(ctx, GCompOpAssign);
    graphics_draw_bitmap_in_rect(
        ctx, art, &GRect(center.x - size.w / 2, center.y - size.h / 2, size.w, size.h));
    graphics_context_set_drawing_state(ctx, saved_state);
  }
  music_album_art_unlock();
  if (!art) {
    return false;
  }

  uint32_t position_ms;
  uint32_t length_ms;
  music_get_pos(&position_ms, &length_ms);
  if (length_ms > 0) {
    const uint32_t left_s = (length_ms - PBL_MIN(position_ms, length_ms)) / 1000;
    char text[16];
    snprintf(text, sizeof(text), "-%" PRIu32 ":%02" PRIu32, left_s / 60, left_s % 60);
    graphics_context_set_text_color(ctx, GColorWhite);
    graphics_draw_text(ctx, text, fonts_get_system_font(FONT_KEY_GOTHIC_18_BOLD),
                       GRect(picture->origin.x, picture->origin.y - 2, picture->size.w - 4, 22),
                       GTextOverflowModeFill, GTextAlignmentRight, nullptr);
  }
  return true;
}

//! Between the positions on the small and on the large card
static int16_t prv_get_classic_y(const CardLayout *layout, int16_t small_y, int16_t large_y) {
  return small_y + (large_y - small_y) * (layout->icon_size - SMALL_ICON_SIZE) /
                       (LARGE_ICON_SIZE - SMALL_ICON_SIZE);
}

//! Draw the icon of a card
//! @param center Middle of the space for the icon, for cards with a caption
static void prv_draw_icon(GContext *ctx, const LauncherCardsData *data, const CardContent *content,
                          int16_t card_y, GPoint center, uint32_t elapsed_ms) {
  const CardLayout *layout = data->layout;
  const bool has_caption = (layout->card.caption_height > 0);
  if (!has_caption) {
    center.y = card_y + prv_get_classic_y(layout, SMALL_ICON_CENTER_Y, LARGE_ICON_CENTER_Y);
  }

  if (LAUNCHER_CARDS_HAS_ORIGINAL_ICONS && (content->app_id == APP_ID_WATCHFACES)) {
    const int16_t width = layout->watchfaces_icon_width;
    const int16_t top =
        has_caption ? (center.y - launcher_cards_get_watchfaces_icon_center_y(width)) : card_y;
    launcher_cards_draw_watchfaces_icon(ctx, GPoint(center.x, top), width, elapsed_ms);
    return;
  }

  const GBitmap *bitmap = content->reel ? kino_reel_get_gbitmap(content->reel) : nullptr;
  if (bitmap) {
    prv_draw_scaled_bitmap(ctx, data, bitmap, center);
  } else if (content->reel) {
    const GSize size = kino_reel_get_size(content->reel);
    kino_reel_draw(content->reel, ctx, GPoint(center.x - size.w / 2, center.y - size.h / 2));
  } else if (content->image) {
    const CardStyle *style = prv_get_style(content->app_id);
    const GSize size = gdraw_command_image_get_bounds_size(content->image);
    const int16_t y =
        (style && !has_caption)
            ? (card_y + prv_get_classic_y(layout, style->small_icon_y, style->large_icon_y))
            : (center.y - size.h / 2);
    gdraw_command_image_draw(ctx, content->image, GPoint(center.x - size.w / 2, y));
  }
}

static bool prv_has_icon(const CardContent *content) {
  return content->reel || content->image ||
         (LAUNCHER_CARDS_HAS_ORIGINAL_ICONS && (content->app_id == APP_ID_WATCHFACES));
}

//! Draw the name of an app without an icon in the middle of its card, as firmware 3.x does
static void prv_draw_large_name(GContext *ctx, const LauncherCardsData *data, const char *name,
                                GColor color, const GRect *picture) {
  const CardFont card_font = prv_get_font(data, CARD_TEXT_FONT);
  const GFont font = fonts_get_system_font(s_card_fonts[card_font].key);
  const int16_t line_height = s_card_fonts[card_font].height;
  GRect box = grect_inset(*picture, GEdgeInsets(0, 4));
  box.size.h = LARGE_NAME_MAX_LINES * line_height + 4;
  const int16_t height =
      graphics_text_layout_get_max_used_size(
          ctx, name, font, box, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter, nullptr)
          .h;
  box.origin.y = grect_center_point(picture).y - s_card_fonts[card_font].capitals_center_y -
                 PBL_MAX(height - line_height, 0) / 2;
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, name, font, box, GTextOverflowModeTrailingEllipsis, GTextAlignmentCenter,
                     nullptr);
}

static void prv_draw_card(GContext *ctx, LauncherCardsData *data, uint16_t index, int16_t y) {
  const CardLayout *layout = data->layout;
  const AppMenuNode *node = prv_get_node(data, index);
  CardContent *content = prv_get_content(data, node);
  prv_update_live_text(data, content, node);
  const uint32_t elapsed_ms = prv_get_elapsed_ms(data, index);
  const bool has_caption = (layout->card.caption_height > 0);
  const bool is_settings = (node->install_id == APP_ID_SETTINGS);
  const bool has_live_text = !PBL_IS_EMPTY_STRING(content->live_text);

  const GRect card = GRect(layout->card.x, y, layout->card.width, layout->card.height);
  GRect picture = grect_inset(card, GEdgeInsets(layout->card.frame));
  if (has_caption) {
    picture.size.h = card.size.h - layout->card.frame - layout->card.caption_height;
  }
  const GColor frame_color = launcher_cards_get_frame_color();
  prv_fill(ctx, frame_color, card);
  prv_fill(ctx, content->color, picture);

  const bool has_art =
      (node->install_id == APP_ID_MUSIC) && prv_draw_album_art(ctx, data, content, &picture);
  const bool has_large_name = !has_caption && !is_settings && !prv_has_icon(content);
  // The caption is the title if there is nothing else to tell
  const bool has_title = (layout->title_height > 0) && !has_art && !has_large_name &&
                         (!has_caption || has_live_text || is_settings);
  if (has_large_name) {
    prv_draw_large_name(ctx, data, node->name, content->text_color, &picture);
  } else if (!has_art) {
    GRect icon_box = picture;
    if (has_title) {
      icon_box.origin.y += layout->title_height;
      icon_box.size.h -= layout->title_height;
    }
    if (is_settings) {
      icon_box.size.h -= LAUNCHER_CARDS_BOX_HEIGHT;
    }
    prv_draw_icon(ctx, data, content, y, grect_center_point(&icon_box), elapsed_ms);
  }

  char date[24];
  if (is_settings) {
    GRect box = GRect(picture.origin.x, grect_get_max_y(&picture) - LAUNCHER_CARDS_BOX_HEIGHT,
                      picture.size.w / 2, LAUNCHER_CARDS_BOX_HEIGHT);
    launcher_cards_draw_battery_box(ctx, box);
    box.origin.x += box.size.w;
    launcher_cards_draw_connection_box(ctx, &data->status_icon, box);

    struct pbl_tm now;
    clock_get_time_tm(&now);
    pbl_strftime_r(date, sizeof(date), "%b %d, %Y", &now);
  }

  if (has_title) {
    prv_draw_centered_text(
        ctx, data, (is_settings && !has_caption) ? date : node->name, layout->title_font,
        content->text_color,
        GRect(picture.origin.x + 2, y + layout->title_y, picture.size.w - 4, CARD_TEXT_BOX_HEIGHT));
  }
  const GColor text_color = has_caption ? gcolor_legible_over(frame_color) : content->text_color;
  const GRect text_box =
      GRect(picture.origin.x, y + layout->text_y, picture.size.w, CARD_TEXT_BOX_HEIGHT);
  if (has_live_text) {
    prv_draw_live_text(ctx, data, content, text_color, text_box, elapsed_ms);
  } else if (has_caption) {
    prv_draw_centered_text(ctx, data, is_settings ? date : node->name, CARD_TEXT_FONT, text_color,
                           text_box);
  }

  prv_cut_corners(ctx, &card, true /* top */, true /* bottom */);
}

static void prv_draw_scroll_step(GContext *ctx, LauncherCardsData *data) {
  const bool forward = data->scroll_forward;
  const int16_t height = (forward ? 1 : -1) * data->layout->card.height;
  const uint8_t step = data->scroll_step;
  if (step < NUM_SCROLL_OUT_STEPS) {
    // The strip which the card moves away from stays for one more frame
    const bool draw_both = (step + 1 < NUM_SCROLL_OUT_STEPS);
    prv_draw_neighbors(ctx, data, data->scroll_from_index, draw_both || !forward,
                       draw_both || forward, 0, 0);
    prv_draw_card(ctx, data, data->scroll_from_index,
                  prv_get_card_y(data, data->scroll_from_index) -
                      s_scroll_out[step] * height / SCROLL_CARD_HEIGHT);
  } else {
    const uint8_t in_step = step - NUM_SCROLL_OUT_STEPS;
    const bool has_one_strip = (data->layout->card.y != data->layout->card.y_last);
    const bool draw_both = has_one_strip || (in_step >= SCROLL_IN_BOTH_STRIPS_STEP);
    prv_draw_card(ctx, data, data->index,
                  prv_get_card_y(data, data->index) +
                      s_scroll_in[in_step].card * height / SCROLL_CARD_HEIGHT);
    prv_draw_neighbors(ctx, data, data->index, draw_both || forward, draw_both || !forward,
                       s_scroll_in[in_step].strip, s_scroll_in[in_step].dot);
  }
}

static void prv_launch_app_cb(void *context) {
  const AppInstallId app_id = (AppInstallId)(intptr_t)context;
  app_manager_put_launch_app_event(&(AppLaunchEventConfig){
    .id = app_id,
    .common.reason = APP_LAUNCH_USER,
    .common.button = BUTTON_ID_SELECT,
  });
}

static void prv_layer_update_proc(Layer *layer, GContext *ctx) {
  LauncherCardsData *data = window_get_user_data(layer_get_window(layer));
  prv_fill(ctx, launcher_cards_get_bg_color(), layer->bounds);
  if (app_menu_data_source_get_count(&data->data_source) == 0) {
    return;
  }

  if (data->scroll_animation) {
    prv_draw_scroll_step(ctx, data);
  } else {
    prv_draw_neighbors(ctx, data, data->index, true /* prev */, true /* next */, 0, 0);
    prv_draw_card(ctx, data, data->index, prv_get_card_y(data, data->index));
  }

  // The compositor folds this frame into the app, so launch it only once it is rendered
  if (data->app_to_launch_after_next_render != INSTALL_ID_INVALID) {
    const AppInstallId app_id = data->app_to_launch_after_next_render;
    data->app_to_launch_after_next_render = INSTALL_ID_INVALID;
    process_manager_call(PebbleTask_App, prv_launch_app_cb, (void *)(uintptr_t)app_id);
  }
}

static void prv_mark_dirty(LauncherCardsData *data) {
  layer_mark_dirty(window_get_root_layer(&data->window));
}

/////////////////////////////
// Animations

static void prv_card_animation_update(Animation *animation,
                                      [[maybe_unused]] const AnimationProgress progress) {
  prv_mark_dirty(animation_get_context(animation));
}

static void prv_card_animation_stopped([[maybe_unused]] Animation *animation,
                                       [[maybe_unused]] bool finished, void *context) {
  LauncherCardsData *data = context;
  data->card_animation = nullptr;
  prv_mark_dirty(data);
}

static void prv_stop_card_animation(LauncherCardsData *data) {
  if (data->card_animation) {
    animation_unschedule(data->card_animation);
  }
}

//! Start what moves on the current card, if there is anything
//! @param resume Go on from where it is now, instead of from the start
static void prv_start_card_animation(LauncherCardsData *data, bool resume) {
  const pbl_tick_t resume_ticks = (resume && data->card_animation) ? data->card_start_ticks : 0;
  prv_stop_card_animation(data);
  if (!data->in_focus || data->scroll_animation ||
      (app_menu_data_source_get_count(&data->data_source) == 0)) {
    return;
  }

  const AppMenuNode *node = prv_get_node(data, data->index);
  CardContent *content = prv_get_content(data, node);
  prv_update_live_text(data, content, node);
  const bool has_moving_icon =
      LAUNCHER_CARDS_HAS_ORIGINAL_ICONS && (node->install_id == APP_ID_WATCHFACES);
  uint32_t duration_ms =
      has_moving_icon ? ANIMATION_DURATION_INFINITE : prv_get_marquee_duration_ms(data, content);
  pbl_tick_t start_ticks = pbl_uptime_ticks();
  if ((resume_ticks != 0) && !has_moving_icon) {
    const uint32_t elapsed_ms = (start_ticks - resume_ticks) * 1000 / PBL_TICK_HZ;
    duration_ms -= PBL_MIN(elapsed_ms, duration_ms);
    start_ticks = resume_ticks;
  }
  if (duration_ms == 0) {
    return;
  }

  static const AnimationImplementation s_impl = {.update = prv_card_animation_update};
  data->card_start_ticks = start_ticks;
  data->card_animation = animation_create();
  animation_set_implementation(data->card_animation, &s_impl);
  animation_set_curve(data->card_animation, AnimationCurveLinear);
  animation_set_duration(data->card_animation, duration_ms);
  animation_set_handlers(data->card_animation,
                         (AnimationHandlers){
                           .stopped = prv_card_animation_stopped,
                         },
                         data);
  if (!animation_schedule(data->card_animation)) {
    data->card_animation = nullptr;
  }
}

/////////////////////////////
// Live text

static void prv_stop_live_text_timer(LauncherCardsData *data) {
  if (data->live_text_timer) {
    app_timer_cancel(data->live_text_timer);
    data->live_text_timer = nullptr;
  }
}

static void prv_refresh_live_text(LauncherCardsData *data, bool is_same);

static void prv_live_text_timer_cb(void *context) {
  LauncherCardsData *data = context;
  data->live_text_timer = nullptr;
  prv_refresh_live_text(data, true /* is_same */);
}

//! Update the text again when it is due
static void prv_start_live_text_timer(LauncherCardsData *data) {
  prv_stop_live_text_timer(data);
  if (app_menu_data_source_get_count(&data->data_source) == 0) {
    return;
  }
  const AppMenuNode *node = prv_get_node(data, data->index);
  const CardContent *content = prv_get_content(data, node);
  const time_t now = pbl_realtime();
  time_t refresh_time = content->live_text_refresh_time;
  if ((node->install_id == APP_ID_MUSIC) && data->uses_album_art &&
      (music_get_playback_state() == MusicPlayStatePlaying)) {
    refresh_time = now + 1; // The time left
  }
  if (refresh_time == 0) {
    return;
  }
  const time_t delay_s = PBL_CLAMP(refresh_time - now, 1, PBL_SEC_PER_HOUR);
  data->live_text_timer =
      app_timer_register(delay_s * PBL_MSEC_PER_SEC, prv_live_text_timer_cb, data);
}

static void prv_update_album_art(LauncherCardsData *data);

//! @param is_same Whether it is the same text, e.g. a countdown, which then keeps scrolling
static void prv_refresh_live_text(LauncherCardsData *data, bool is_same) {
  if (app_menu_data_source_get_count(&data->data_source) == 0) {
    return;
  }
  const AppMenuNode *node = prv_get_node(data, data->index);
  for (size_t i = 0; i < PBL_ARRAY_SIZE(data->contents); i++) {
    data->contents[i].has_live_text = false;
  }
  CardContent *content = prv_get_content(data, node);
  char old_text[LAUNCHER_CARDS_LIVE_TEXT_SIZE];
  strcpy(old_text, content->live_text);
  prv_update_live_text(data, content, node);
  if ((strcmp(old_text, content->live_text) != 0) && (node->install_id != APP_ID_WATCHFACES)) {
    prv_start_card_animation(data, is_same);
  }
  if (!data->scroll_animation) {
    prv_update_album_art(data);
    prv_start_live_text_timer(data);
  }
  prv_mark_dirty(data);
}

/////////////////////////////
// Album art

static void prv_album_art_timer_cb(void *context) {
  LauncherCardsData *data = context;
  data->album_art_timer = nullptr;
  if (!data->uses_album_art || !music_has_now_playing() || music_album_art_is_current() ||
      !imaging_is_type_supported(ImagingImageTypeAlbumArt)) {
    return;
  }
  // The memory is shared with the system, so rather do without if it is getting tight
  const int16_t side = prv_get_picture_width(data);
  struct pbl_scratch_stats stats;
  pbl_scratch_get_stats(&stats);
  if (stats.max_free < (size_t)(side * side / 2 + ALBUM_ART_FREE_RESERVE)) {
    return;
  }
  char title[MUSIC_BUFFER_LENGTH];
  char artist[MUSIC_BUFFER_LENGTH];
  music_get_now_playing(title, artist, nullptr);
  data->album_art_generation = music_get_now_playing_generation();
  imaging_request_album_art(data->album_art_generation, ImagingFormat4BitPalette, side, side, title,
                            artist);
}

static void prv_request_album_art(LauncherCardsData *data, uint32_t delay_ms) {
  if (data->album_art_timer) {
    app_timer_cancel(data->album_art_timer);
  }
  data->album_art_timer = app_timer_register(delay_ms, prv_album_art_timer_cb, data);
}

static void prv_stop_album_art(LauncherCardsData *data) {
  if (data->album_art_timer) {
    app_timer_cancel(data->album_art_timer);
    data->album_art_timer = nullptr;
  }
  if (data->uses_album_art) {
    data->uses_album_art = false;
    music_album_art_release();
  }
}

//! Album art takes memory, so only have it while the Music card shows a song
static void prv_update_album_art(LauncherCardsData *data) {
  bool should_use = false;
  if ((data->layout->card.caption_height > 0) && shell_prefs_get_music_show_album_art() &&
      (app_menu_data_source_get_count(&data->data_source) > 0)) {
    const AppMenuNode *node = prv_get_node(data, data->index);
    if (node->install_id == APP_ID_MUSIC) {
      CardContent *content = prv_get_content(data, node);
      prv_update_live_text(data, content, node);
      should_use = !PBL_IS_EMPTY_STRING(content->live_text);
    }
  }
  if (!should_use) {
    prv_stop_album_art(data);
  } else if (!data->uses_album_art) {
    data->uses_album_art = true;
    data->album_art_retries = 0;
    music_album_art_retain();
    prv_request_album_art(data, ALBUM_ART_DELAY_MS);
  }
}

static void prv_album_art_updated(LauncherCardsData *data) {
  if (!data->uses_album_art) {
    return;
  }
  // The transfer was dropped if this is still not the art of the current song
  if (!music_album_art_is_current() && (data->album_art_retries < ALBUM_ART_MAX_RETRIES)) {
    data->album_art_retries++;
    prv_request_album_art(data, ALBUM_ART_RETRY_DELAY_MS);
  }
  prv_mark_dirty(data);
}

/////////////////////////////
// Scrolling

//! The card stays where it is from now on
static void prv_card_settled(LauncherCardsData *data) {
  prv_update_album_art(data);
  prv_start_card_animation(data, false /* resume */);
  prv_start_live_text_timer(data);
  prv_mark_dirty(data);
}

static void prv_scroll_update(Animation *animation, const AnimationProgress progress) {
  LauncherCardsData *data = animation_get_context(animation);
  const uint8_t step =
      PBL_MIN(progress * NUM_SCROLL_STEPS / ANIMATION_NORMALIZED_MAX, NUM_SCROLL_STEPS - 1);
  if (step != data->scroll_step) {
    data->scroll_step = step;
    prv_mark_dirty(data);
  }
}

static void prv_scroll_stopped([[maybe_unused]] Animation *animation,
                               [[maybe_unused]] bool finished, void *context) {
  LauncherCardsData *data = context;
  data->scroll_animation = nullptr;
  prv_card_settled(data);
}

static void prv_finish_scroll(LauncherCardsData *data) {
  if (data->scroll_animation) {
    animation_unschedule(data->scroll_animation);
  }
}

static void prv_scroll(LauncherCardsData *data, bool forward) {
  // A new click cuts the previous scroll short
  prv_finish_scroll(data);

  if (forward ? !prv_has_next(data, data->index) : (data->index == 0)) {
    return;
  }

  if (!data->card_animation) {
    data->card_start_ticks = 0;
  }
  prv_stop_card_animation(data);
  prv_stop_live_text_timer(data);

  data->scroll_forward = forward;
  data->scroll_from_index = data->index;
  data->scroll_step = 0;
  data->index += forward ? 1 : -1;
  s_persisted.app_id = prv_get_node(data, data->index)->install_id;

  static const AnimationImplementation s_impl = {.update = prv_scroll_update};
  data->scroll_animation = animation_create();
  animation_set_implementation(data->scroll_animation, &s_impl);
  animation_set_curve(data->scroll_animation, AnimationCurveLinear);
  animation_set_duration(data->scroll_animation,
                         NUM_SCROLL_STEPS * ANIMATION_TARGET_FRAME_INTERVAL_MS);
  animation_set_handlers(data->scroll_animation,
                         (AnimationHandlers){
                           .stopped = prv_scroll_stopped,
                         },
                         data);
  if (!animation_schedule(data->scroll_animation)) {
    // Out of memory: move on without it
    data->scroll_animation = nullptr;
    prv_card_settled(data);
  }
}

/////////////////////////////
// Clicks

static void prv_up_down_click_handler(ClickRecognizerRef recognizer, void *context) {
  prv_scroll(context, click_recognizer_get_button_id(recognizer) == BUTTON_ID_DOWN);
}

static void prv_select_click_handler([[maybe_unused]] ClickRecognizerRef recognizer,
                                     void *context) {
  LauncherCardsData *data = context;
  if (app_menu_data_source_get_count(&data->data_source) == 0) {
    return;
  }
  prv_finish_scroll(data);
  // Ignore input until the app is launched
  window_set_click_config_provider(&data->window, nullptr);
  data->app_to_launch_after_next_render = prv_get_node(data, data->index)->install_id;
  prv_mark_dirty(data);
}

static void prv_click_config_provider([[maybe_unused]] void *context) {
  window_single_repeating_click_subscribe(BUTTON_ID_UP, SCROLL_REPEAT_INTERVAL_MS,
                                          prv_up_down_click_handler);
  window_single_repeating_click_subscribe(BUTTON_ID_DOWN, SCROLL_REPEAT_INTERVAL_MS,
                                          prv_up_down_click_handler);
  window_single_click_subscribe(BUTTON_ID_SELECT, prv_select_click_handler);
}

/////////////////////////////
// Events

static void prv_did_focus(bool in_focus) {
  LauncherCardsData *data = app_state_get_user_data();
  data->in_focus = in_focus;
  if (in_focus) {
    prv_start_card_animation(data, false /* resume */);
  } else {
    prv_stop_card_animation(data);
  }
}

static void prv_battery_state_changed([[maybe_unused]] BatteryChargeState state) {
  prv_mark_dirty(app_state_get_user_data());
}

static void prv_connection_changed([[maybe_unused]] bool connected) {
  prv_mark_dirty(app_state_get_user_data());
}

static void prv_status_changed([[maybe_unused]] void *event, void *context) {
  prv_mark_dirty(context);
}

static void prv_live_text_changed([[maybe_unused]] void *event, void *context) {
  prv_refresh_live_text(context, false /* is_same */);
}

static void prv_music_changed(void *event, void *context) {
  LauncherCardsData *data = context;
  switch (music_event_type(event)) {
    case PebbleMediaEventTypeNowPlayingChanged:
      if (data->uses_album_art && !music_album_art_is_current() &&
          (music_get_now_playing_generation() != data->album_art_generation)) {
        data->album_art_retries = 0;
        prv_request_album_art(data, ALBUM_ART_DELAY_MS);
      }
      [[fallthrough]];
    case PebbleMediaEventTypePlaybackStateChanged:
    case PebbleMediaEventTypeServerConnected:
    case PebbleMediaEventTypeServerDisconnected:
      prv_refresh_live_text(data, false /* is_same */);
      return;
    case PebbleMediaEventTypeAlbumArtUpdated:
      prv_album_art_updated(data);
      return;
    case PebbleMediaEventTypeVolumeChanged:
    case PebbleMediaEventTypeTrackPosChanged:
      return;
  }
}

#ifdef CONFIG_SERVICE_WEATHER
static void prv_weather_changed([[maybe_unused]] void *event, void *context) {
  LauncherCardsData *data = context;
  // The icon and the colors change, too
  prv_unload_contents(data);
  prv_refresh_live_text(data, false /* is_same */);
}
#endif

static void prv_subscribe(LauncherCardsData *data, struct pbl_wire_subscriber *subscriber,
                          struct pbl_wire_channel *channel,
                          void (*callback)(void *event, void *context)) {
  *subscriber = (struct pbl_wire_subscriber){
    .chan = channel,
    .fn = callback,
    .context = data,
  };
  pbl_wire_subscribe(subscriber);
}

//! Remember the selected card, for the compositor to fold it and to return to it
static void prv_persist(LauncherCardsData *data) {
  if (app_menu_data_source_get_count(&data->data_source) == 0) {
    return;
  }
  const AppMenuNode *node = prv_get_node(data, data->index);
  s_persisted.valid = true;
  s_persisted.leave_time = pbl_uptime_ticks();
  s_persisted.app_id = node->install_id;
  s_persisted.color = prv_get_content(data, node)->color;
  s_persisted.card_y = prv_get_card_y(data, data->index);
  s_persisted.layout = data->layout;
}

//! Select the card shown last, or stay near it if its app is gone
static void prv_restore_selection(LauncherCardsData *data) {
  const uint16_t count = app_menu_data_source_get_count(&data->data_source);
  if (count == 0) {
    return;
  }
  data->index = PBL_MIN(data->index, count - 1);
  if (s_persisted.valid) {
    for (uint16_t i = 0; i < count; i++) {
      if (prv_get_node(data, i)->install_id == s_persisted.app_id) {
        data->index = i;
        break;
      }
    }
  }
}

static void prv_data_changed(void *context) {
  LauncherCardsData *data = context;
  // Keep the selected app selected, wherever it moved to. The index may be past the end until then
  prv_restore_selection(data);
  prv_finish_scroll(data);
  prv_unload_contents(data);
  prv_persist(data);
  prv_card_settled(data);
}

/////////////////////////////
// Window

static void prv_window_load(Window *window) {
  LauncherCardsData *data = window_get_user_data(window);
  launcher_app_data_source_init(&data->data_source, prv_data_changed, data);
  // Start on the second card: Settings, the first one, shows as its neighbor
  data->index = 1;
  prv_restore_selection(data);
  prv_persist(data);

  layer_set_update_proc(window_get_root_layer(window), prv_layer_update_proc);
  window_set_click_config_provider_with_context(window, prv_click_config_provider, data);

  app_focus_service_subscribe_handlers((AppFocusHandlers){.did_focus = prv_did_focus});
  battery_state_service_subscribe(prv_battery_state_changed);
  connection_service_subscribe(
      (ConnectionHandlers){.pebble_app_connection_handler = prv_connection_changed});
  prv_subscribe(data, &data->airplane_mode_subscriber, &bt_state_chan, prv_status_changed);
  prv_subscribe(data, &data->quiet_time_subscriber, &do_not_disturb_chan, prv_status_changed);
  prv_subscribe(data, &data->alarm_subscriber, &alarm_chan, prv_live_text_changed);
  prv_subscribe(data, &data->app_glance_subscriber, &app_glance_chan, prv_live_text_changed);
  prv_subscribe(data, &data->notification_subscriber, &notification_chan, prv_live_text_changed);
  prv_subscribe(data, &data->music_subscriber, &music_chan, prv_music_changed);
#ifdef CONFIG_SERVICE_WEATHER
  prv_subscribe(data, &data->weather_subscriber, &weather_chan, prv_weather_changed);
#endif
  prv_card_settled(data);
}

static void prv_window_unload(Window *window) {
  LauncherCardsData *data = window_get_user_data(window);
#ifdef CONFIG_SERVICE_WEATHER
  pbl_wire_unsubscribe(&data->weather_subscriber);
#endif
  pbl_wire_unsubscribe(&data->music_subscriber);
  pbl_wire_unsubscribe(&data->notification_subscriber);
  pbl_wire_unsubscribe(&data->app_glance_subscriber);
  pbl_wire_unsubscribe(&data->alarm_subscriber);
  pbl_wire_unsubscribe(&data->quiet_time_subscriber);
  pbl_wire_unsubscribe(&data->airplane_mode_subscriber);
  connection_service_unsubscribe();
  battery_state_service_unsubscribe();
  app_focus_service_unsubscribe();

  prv_finish_scroll(data);
  data->in_focus = false;
  prv_stop_card_animation(data);
  prv_stop_live_text_timer(data);
  prv_stop_album_art(data);
  prv_persist(data);
  prv_unload_contents(data);
  kino_reel_destroy(data->status_icon.reel);
  app_menu_data_source_deinit(&data->data_source);
}

void launcher_cards_window_push(bool reset_scroll) {
  if (reset_scroll && ((s_persisted.leave_time + RETURN_TIMEOUT_TICKS) <= pbl_uptime_ticks())) {
    s_persisted.valid = false;
  }

  LauncherCardsData *data = app_zalloc_check(sizeof(*data));
  app_state_set_user_data(data);
  data->layout = prv_get_layout();
  data->font_step = prv_get_font_step();

  Window *window = &data->window;
  window_init(window, WINDOW_NAME("Launcher Cards"));
  window_set_user_data(window, data);
  window_set_window_handlers(window, &(WindowHandlers){
                                       .load = prv_window_load,
                                       .unload = prv_window_unload,
                                     });

  const bool animated = false;
  app_window_stack_push(window, animated);
}

GColor launcher_cards_get_selected_color(void) {
  return s_persisted.color;
}

int16_t launcher_cards_get_selected_y(void) {
  return s_persisted.card_y;
}

#endif // CONFIG_CLASSIC_UI
