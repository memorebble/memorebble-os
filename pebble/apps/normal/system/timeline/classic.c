/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#ifdef CONFIG_CLASSIC_UI

#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/string.h>

#include <font_resource_keys.auto.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/graphics.h>
#include <pebble/apps/system/timeline/classic.h>
#include <pebble/apps/system/timeline/model.h>
#include <pebble/graphics/animation/interpolate.h>
#include <pebble/graphics/animation/timing.h>
#include <pebble/graphics/fonts/fonts.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/services/clock.h>
#include <pebble/services/timeline/timeline_layout.h>
#include <pebble/ui/kino/layer.h>
#include <pebble/ui/kino/reel/scale_segmented.h>

#define TEXT_MARGIN        10
#define ICON_CENTER_INSET  30
#define ICON_CLEARANCE     16
#define WORD_MARGIN        6
#define WORD_OFFSET_Y      4
#define ROW_ICON_OFFSET_Y  19 //!< From the top of the time to the center of the icon
#define TITLE_NUM_LINES    2
#define TITLE_TOP_BEARING  5
#define PEEK_TEXT_FUTURE_Y 150
#define PEEK_TEXT_PAST_Y   40

#define NUM_ROWS 3 //!< Includes the one that is off the screen

//! Times are in milliseconds, distances in pixels. A list that scrolls back plays it in reverse.
#define SCROLL_DURATION_MS 430
#define SCROLL_OUT_MS      160 //!< The previous event is gone
#define SCROLL_RULE_IN_MS  240
#define ROW_STAGGER_MS     70
#define LAND_DURATION_MS   600
#define PEEK_DURATION_MS   700

#define ONE ANIMATION_NORMALIZED_MAX

typedef struct ClassicStyle {
  int16_t label_y;
  int16_t time_y;
  int16_t title_y;
  int16_t icon_center_y;
  int16_t icon_out_center_y;
  int16_t rule_y;
  int16_t row_y[NUM_ROWS];
  int16_t direction; //!< Where the next events come from: 1 for below, -1 for above
} ClassicStyle;

static const ClassicStyle s_style_future = {
  .label_y = 2,
  .time_y = 14,
  .title_y = 42,
  .icon_center_y = 26,
  .icon_out_center_y = -30,
  .rule_y = 128,
  .row_y = {134, 176, 238},
  .direction = 1,
};

static const ClassicStyle s_style_past = {
  .label_y = 92,
  .time_y = 104,
  .title_y = 132,
  .icon_center_y = 116,
  .icon_out_center_y = PBL_DISPLAY_HEIGHT + 30,
  .rule_y = 88,
  .row_y = {44, 2, -60},
  .direction = -1,
};

typedef struct ClassicInfo {
  TimelineLayoutInfo info; //!< Has to be first
  char label[APP_NAME_SIZE_BYTES];
} ClassicInfo;

static const ClassicStyle *prv_get_style(const TimelineLayer *layer) {
  return (layer->scroll_direction == TimelineScrollDirectionUp) ? &s_style_past : &s_style_future;
}

/////////////////////////////
// Timing

typedef enum Ease {
  Ease_In,
  Ease_Out,
  Ease_InOut,
} Ease;

//! Progress through [start_ms, end_ms], with a cubic curve
static AnimationProgress prv_ease(int32_t now_ms, int32_t start_ms, int32_t end_ms, Ease ease) {
  const int64_t one = ONE;
  const int64_t x = PBL_CLAMP(now_ms - start_ms, 0, end_ms - start_ms) * one / (end_ms - start_ms);
  const int64_t rest = one - x;
  switch (ease) {
    case Ease_In:
      return x * x / one * x / one;
    case Ease_Out:
      return one - rest * rest / one * rest / one;
    default:
      return (x < one / 2) ? 4 * (x * x / one * x / one)
                           : one - 4 * (rest * rest / one * rest / one);
  }
}

static int16_t prv_lerp(int32_t from, int32_t to, AnimationProgress progress) {
  return from + (to - from) * progress / ONE;
}

static int64_t prv_interpolate_ease(int32_t normalized, int64_t from, int64_t to) {
  return interpolate_int64_linear(animation_timing_curve(normalized, AnimationCurveEaseInOut), from,
                                  to);
}

/////////////////////////////
// Content

static const char *prv_get_layout_label(LayoutId layout_id) {
  switch (layout_id) {
    case LayoutIdCalendar:
      return pbl_i18n_noop("Meeting");
    case LayoutIdWeather:
      return pbl_i18n_noop("Weather");
    case LayoutIdSports:
      return pbl_i18n_noop("Sports");
    case LayoutIdAlarm:
      return pbl_i18n_noop("Alarm");
    case LayoutIdHealth:
      return pbl_i18n_noop("Activity");
    default:
      return nullptr;
  }
}

TimelineLayoutInfo *timeline_classic_create_info(const TimelineItem *item) {
  ClassicInfo *classic_info = app_malloc_check(sizeof(ClassicInfo));
  *classic_info = (ClassicInfo){};
  const char *label = prv_get_layout_label(item->header.layout);
  if (label) {
    pbl_i18n_get_with_buffer(label, classic_info->label, sizeof(classic_info->label));
  } else {
    AppInstallEntry *entry = app_malloc_check(sizeof(AppInstallEntry));
    const AppInstallId app_id = app_install_get_id_for_uuid(&item->header.parent_id);
    if ((app_id != INSTALL_ID_INVALID) && app_install_get_entry_for_install_id(app_id, entry)) {
      strncpy(classic_info->label, entry->name, sizeof(classic_info->label) - 1);
    }
    app_free(entry);
  }
  toupper_str(classic_info->label);
  return &classic_info->info;
}

static void prv_get_time_strings(const TimelineLayoutInfo *info, char *number, char *word,
                                 size_t size) {
  number[0] = '\0';
  word[0] = '\0';
  const time_t now = pbl_realtime();
  if (info->all_day) {
    pbl_i18n_get_with_buffer("All day", word, size);
  } else if (PBL_ABS(info->pin_time - now) < (time_t)PBL_SEC_PER_HOUR) {
    clock_get_event_relative_time_string(number, size, word, size, info->timestamp,
                                         info->duration_s / PBL_SEC_PER_MIN, info->current_day,
                                         info->all_day);
  } else {
    clock_get_time_number(number, size, info->pin_time);
    clock_get_time_word(word, size, info->pin_time);
  }
}

static const char *prv_get_title(const TimelineLayout *layout) {
  const AttributeList *attributes = layout->layout_layer.attributes;
  const char *text =
      layout->impl->get_primary_text ? layout->impl->get_primary_text(layout) : nullptr;
  return text ?: attribute_get_string(attributes, AttributeIdShortTitle, nullptr)
             ?: attribute_get_string(attributes, layout->impl->attributes.primary_id, "");
}

static const char *prv_get_subtitle(const TimelineLayout *layout) {
  const AttributeList *attributes = layout->layout_layer.attributes;
  return attribute_get_string(attributes, AttributeIdShortSubtitle, nullptr)
             ?: attribute_get_string(attributes, layout->impl->attributes.secondary_id, "");
}

/////////////////////////////
// Geometry

static int16_t prv_get_icon_center_x(void) {
  return timeline_layer_sidebar_is_on_right() ? (PBL_DISPLAY_WIDTH - ICON_CENTER_INSET)
                                              : ICON_CENTER_INSET;
}

static int16_t prv_get_text_x(void) {
  return timeline_layer_sidebar_is_on_right() ? TEXT_MARGIN
                                              : (ICON_CENTER_INSET + ICON_CLEARANCE + WORD_MARGIN);
}

//! Next to an icon
static int16_t prv_get_text_max_x(void) {
  return timeline_layer_sidebar_is_on_right()
             ? (PBL_DISPLAY_WIDTH - ICON_CENTER_INSET - ICON_CLEARANCE)
             : (PBL_DISPLAY_WIDTH - WORD_MARGIN);
}

static GRect prv_get_icon_frame_at(int16_t center_y) {
  const GSize size = timeline_resources_get_gsize(TimelineResourceSizeTiny);
  return (GRect){{prv_get_icon_center_x() - size.w / 2, center_y - size.h / 2}, size};
}

void timeline_classic_get_icon_frame(const TimelineLayer *layer, int index, GRect *frame_out) {
  const ClassicStyle *style = prv_get_style(layer);
  int16_t center_y;
  if (index <= 0) {
    center_y = style->icon_out_center_y;
  } else if (index == TIMELINE_LAYER_FIRST_VISIBLE_LAYOUT) {
    center_y = style->icon_center_y;
  } else {
    center_y = style->row_y[PBL_MIN(index - 2, NUM_ROWS - 1)] + ROW_ICON_OFFSET_Y;
  }
  *frame_out = prv_get_icon_frame_at(center_y);
}

void timeline_classic_get_day_sep_frame(const TimelineLayer *layer, int index, GRect *frame_out) {
  GRect icon_frame;
  timeline_classic_get_icon_frame(layer, index, &icon_frame);
  *frame_out = GRect(0, icon_frame.origin.y, PBL_DISPLAY_WIDTH, icon_frame.size.h);
}

void timeline_classic_get_end_of_timeline_frame(const TimelineLayer *layer, GRect *frame_out) {
  const ClassicStyle *style = prv_get_style(layer);
  const int16_t margin = 10;
  const int16_t top = (style->direction > 0) ? (style->rule_y + margin) : margin;
  const int16_t bottom = (style->direction > 0) ? PBL_DISPLAY_HEIGHT : style->rule_y;
  *frame_out = GRect(0, top, PBL_DISPLAY_WIDTH, bottom - top);
}

//! Going back to the previous day, the events leave the screen instead of moving down a row
static bool prv_is_leaving_day(const TimelineLayer *layer) {
  return (layer->classic_view.phase == TimelineClassicPhase_ScrollPrev) &&
         !layer_get_hidden((const Layer *)&layer->day_separator);
}

/////////////////////////////
// Drawing

static void prv_draw_text(GContext *ctx, const char *text, const char *font_key, GPoint origin,
                          int16_t max_x, int num_lines) {
  const GFont font = fonts_get_system_font(font_key);
  const GRect box = {
    origin,
    {max_x - origin.x, num_lines * fonts_get_font_height(font) + TITLE_TOP_BEARING}
  };
  graphics_draw_text(ctx, text, font, box, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft,
                     nullptr);
}

static GSize prv_measure_text(GContext *ctx, const char *text, const char *font_key, int16_t width,
                              int num_lines) {
  const GFont font = fonts_get_system_font(font_key);
  const GRect box = GRect(0, 0, width, num_lines * fonts_get_font_height(font) + TITLE_TOP_BEARING);
  return graphics_text_layout_get_max_used_size(
      ctx, text, font, box, GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft, nullptr);
}

//! Width of the time, and the time itself if it should be drawn
static int16_t prv_draw_time(GContext *ctx, const TimelineLayout *layout, GPoint origin,
                             bool draw) {
  char number[TIME_STRING_REQUIRED_LENGTH];
  char word_buffer[TIME_STRING_REQUIRED_LENGTH];
  prv_get_time_strings(layout->info, number, word_buffer, sizeof(number));
  const char *word = string_strip_leading_whitespace(word_buffer);

  int16_t width = 0;
  if (number[0] != '\0') {
    width = prv_measure_text(ctx, number, FONT_KEY_GOTHIC_28_BOLD, PBL_DISPLAY_WIDTH, 1).w;
    if (draw) {
      prv_draw_text(ctx, number, FONT_KEY_GOTHIC_28_BOLD, origin, PBL_DISPLAY_WIDTH, 1);
    }
    width += WORD_MARGIN;
  }
  if (word[0] != '\0') {
    if (draw) {
      const GPoint word_origin = gpoint_add(origin, GPoint(width, WORD_OFFSET_Y));
      prv_draw_text(ctx, word, FONT_KEY_GOTHIC_24_BOLD, word_origin,
                    PBL_MAX(prv_get_text_max_x(), word_origin.x), 1);
    }
    width += prv_measure_text(ctx, word, FONT_KEY_GOTHIC_24_BOLD, PBL_DISPLAY_WIDTH, 1).w;
  }
  return width;
}

//! Unrolls the title and the subtitle from the top
//! @param shown How much has been unrolled
//! @param rolled_up How much has been rolled up again, also from the top
static void prv_draw_title(GContext *ctx, const TimelineLayout *layout, int16_t y,
                           AnimationProgress shown, AnimationProgress rolled_up) {
  if ((shown <= 0) || (rolled_up >= ONE)) {
    return;
  }
  const int16_t x = prv_get_text_x();
  const int16_t max_x = PBL_DISPLAY_WIDTH - WORD_MARGIN;
  const char *title = prv_get_title(layout);
  const char *subtitle = prv_get_subtitle(layout);
  const int16_t title_height =
      prv_measure_text(ctx, title, FONT_KEY_GOTHIC_24_BOLD, max_x - x, TITLE_NUM_LINES).h;
  const int16_t subtitle_height =
      PBL_IS_EMPTY_STRING(subtitle)
          ? 0
          : (fonts_get_font_height(fonts_get_system_font(FONT_KEY_GOTHIC_18)) + TITLE_TOP_BEARING);
  const int16_t height = title_height + subtitle_height + TITLE_TOP_BEARING;

  const GRect saved_clip_box = ctx->draw_state.clip_box;
  GRect visible = GRect(0, y + prv_lerp(0, height, rolled_up), PBL_DISPLAY_WIDTH, 0);
  visible.size.h = PBL_MAX(y + prv_lerp(0, height, shown) - visible.origin.y, 0);
  gpoint_add_eq(&visible.origin, ctx->draw_state.drawing_box.origin);
  grect_clip(&ctx->draw_state.clip_box, &visible);
  if (!grect_is_empty(&ctx->draw_state.clip_box)) {
    prv_draw_text(ctx, title, FONT_KEY_GOTHIC_24_BOLD, GPoint(x, y), max_x, TITLE_NUM_LINES);
    if (subtitle_height) {
      prv_draw_text(ctx, subtitle, FONT_KEY_GOTHIC_18, GPoint(x, y + title_height), max_x, 1);
    }
  }
  ctx->draw_state.clip_box = saved_clip_box;
}

static void prv_draw_label(GContext *ctx, const TimelineLayout *layout, int16_t y) {
  const ClassicInfo *classic_info = (const ClassicInfo *)layout->info;
  prv_draw_text(ctx, classic_info->label, FONT_KEY_GOTHIC_14, GPoint(prv_get_text_x(), y),
                prv_get_text_max_x(), 1);
}

static void prv_draw_rule(GContext *ctx, int16_t y) {
  graphics_fill_rect(ctx, &GRect(0, y, PBL_DISPLAY_WIDTH, 1));
}

static const TimelineLayout *prv_get_visible_layout(const TimelineLayer *layer, int index) {
  if ((index < 0) || (index >= TIMELINE_MAX_ITEMS_IN_TIMELINE_LAYER)) {
    return nullptr;
  }
  const TimelineLayout *layout = layer->layouts[index];
  return (layout && !layer_get_hidden((const Layer *)layout)) ? layout : nullptr;
}

static void prv_draw_scroll(TimelineLayer *layer, GContext *ctx, int32_t now_ms, int first_index) {
  const ClassicStyle *style = prv_get_style(layer);
  const int16_t direction = style->direction;
  const int16_t x = prv_get_text_x();
  const bool is_leaving_day = prv_is_leaving_day(layer);

  // The event that leaves
  const TimelineLayout *layout = prv_get_visible_layout(layer, first_index);
  if (layout && (now_ms < SCROLL_OUT_MS)) {
    const int16_t offset = prv_lerp(0, 70 * direction, prv_ease(now_ms, 0, 150, Ease_In));
    // The label stays ahead of the time
    prv_draw_label(ctx, layout, style->label_y - offset * ((direction > 0) ? 14 : 7) / 10);
    prv_draw_time(ctx, layout, GPoint(x, style->time_y - offset), true);
    prv_draw_title(ctx, layout, style->title_y - offset / 3, ONE,
                   prv_ease(now_ms, 40, SCROLL_OUT_MS, Ease_InOut));
    prv_draw_rule(ctx, style->rule_y - prv_lerp(0, 20 * direction,
                                                prv_ease(now_ms, 60, SCROLL_OUT_MS, Ease_In)));
  }

  // The event that takes its place
  layout = prv_get_visible_layout(layer, first_index + 1);
  if (layout) {
    const int16_t y = prv_lerp(style->row_y[is_leaving_day ? (NUM_ROWS - 1) : 0], style->time_y,
                               prv_ease(now_ms, 100, 240, Ease_InOut));
    prv_draw_time(ctx, layout, GPoint(x, y), true);
    if (now_ms > 260) {
      prv_draw_label(
          ctx, layout,
          style->label_y + prv_lerp(4 * direction, 0, prv_ease(now_ms, 260, 330, Ease_Out)));
    }
    prv_draw_title(ctx, layout, style->title_y, prv_ease(now_ms, 210, 330, Ease_InOut), 0);
    if (now_ms > SCROLL_RULE_IN_MS) {
      prv_draw_rule(ctx, style->rule_y);
    }
  }

  // The events after it
  for (int row = 1; row < NUM_ROWS; row++) {
    layout = prv_get_visible_layout(layer, first_index + 1 + row);
    if (layout) {
      const int32_t start_ms = 180 + ROW_STAGGER_MS * (row - 1);
      const int16_t y =
          prv_lerp(style->row_y[is_leaving_day ? (NUM_ROWS - 1) : row], style->row_y[row - 1],
                   prv_ease(now_ms, start_ms, start_ms + 130, Ease_InOut));
      prv_draw_time(ctx, layout, GPoint(x, y), true);
    }
  }
}

//! How far away the first event is, centered on the screen
static GPoint prv_get_peek_time_origin(TimelineLayer *layer, GContext *ctx,
                                       const TimelineLayout *layout) {
  const bool is_future = (prv_get_style(layer)->direction > 0);
  const int16_t width = prv_draw_time(ctx, layout, GPointZero, false);
  return GPoint(PBL_MAX((PBL_DISPLAY_WIDTH - width) / 2, 0),
                is_future ? PEEK_TEXT_FUTURE_Y : PEEK_TEXT_PAST_Y);
}

static int16_t prv_get_edge_y(const ClassicStyle *style) {
  return (style->direction > 0) ? PBL_DISPLAY_HEIGHT : -40;
}

static void prv_draw_peek(TimelineLayer *layer, GContext *ctx, int32_t now_ms) {
  // Its layout is still hidden
  const TimelineLayout *layout = layer->layouts[TIMELINE_LAYER_FIRST_VISIBLE_LAYOUT];
  if (!layout) {
    return;
  }
  GPoint origin = prv_get_peek_time_origin(layer, ctx, layout);
  origin.y = prv_lerp(prv_get_edge_y(prv_get_style(layer)), origin.y,
                      prv_ease(now_ms, 400, 650, Ease_Out));
  prv_draw_time(ctx, layout, origin, true);
}

static void prv_draw_land(TimelineLayer *layer, GContext *ctx, int32_t now_ms) {
  const ClassicStyle *style = prv_get_style(layer);
  const int16_t edge_y = prv_get_edge_y(style);
  const int16_t x = prv_get_text_x();

  const TimelineLayout *layout = prv_get_visible_layout(layer, TIMELINE_LAYER_FIRST_VISIBLE_LAYOUT);
  if (!layout) {
    return;
  }
  const GPoint from = layer->classic_view.from_peek ? prv_get_peek_time_origin(layer, ctx, layout)
                                                    : GPoint(x, edge_y);
  const AnimationProgress progress = prv_ease(now_ms, 40, 140, Ease_InOut);
  prv_draw_time(ctx, layout,
                GPoint(prv_lerp(from.x, x, progress), prv_lerp(from.y, style->time_y, progress)),
                true);
  if (now_ms > 150) {
    prv_draw_label(ctx, layout, style->label_y);
  }
  prv_draw_title(ctx, layout, style->title_y, prv_ease(now_ms, 100, 240, Ease_InOut), 0);
  if (now_ms > 330) {
    prv_draw_rule(ctx, prv_lerp(edge_y, style->rule_y, prv_ease(now_ms, 330, 460, Ease_Out)));
  }
  for (int row = 0; row < NUM_ROWS - 1; row++) {
    layout = prv_get_visible_layout(layer, TIMELINE_LAYER_FIRST_VISIBLE_LAYOUT + 1 + row);
    if (layout) {
      const int32_t start_ms = 330 + ROW_STAGGER_MS * row;
      const int16_t y =
          prv_lerp(edge_y, style->row_y[row], prv_ease(now_ms, start_ms, start_ms + 170, Ease_Out));
      prv_draw_time(ctx, layout, GPoint(x, y), true);
    }
  }
}

void timeline_classic_draw(TimelineLayer *layer, GContext *ctx) {
  const TimelineClassicView *view = &layer->classic_view;
  graphics_context_set_text_color(ctx, GColorBlack);
  graphics_context_set_fill_color(ctx, GColorBlack);
  switch (view->phase) {
    case TimelineClassicPhase_Hidden:
      break;
    case TimelineClassicPhase_Peek:
      prv_draw_peek(layer, ctx, view->elapsed_ms);
      break;
    case TimelineClassicPhase_Land:
      prv_draw_land(layer, ctx, view->elapsed_ms);
      break;
    case TimelineClassicPhase_List:
      prv_draw_scroll(layer, ctx, SCROLL_DURATION_MS, 0);
      break;
    case TimelineClassicPhase_ScrollNext:
      prv_draw_scroll(layer, ctx, view->elapsed_ms, 0);
      break;
    case TimelineClassicPhase_ScrollPrev:
      prv_draw_scroll(layer, ctx, SCROLL_DURATION_MS - view->elapsed_ms, 1);
      break;
  }
}

/////////////////////////////
// Animations

void timeline_classic_set_phase(TimelineLayer *layer, TimelineClassicPhase phase) {
  layer->classic_view.phase = phase;
  layer->classic_view.elapsed_ms = 0;
  layer_mark_dirty((Layer *)layer);
}

static void prv_view_update(Animation *animation, AnimationProgress normalized) {
  TimelineLayer *layer = animation_get_context(animation);
  const int32_t duration_ms = animation_get_duration(animation, false, false);
  layer->classic_view.elapsed_ms = (int64_t)normalized * duration_ms / ONE;
  layer_mark_dirty((Layer *)layer);
}

//! Its context is the layer, so it has to be in a spawn before callers can set their own handlers
static Animation *prv_create_view_animation(TimelineLayer *layer, TimelineClassicPhase phase,
                                            uint32_t duration_ms) {
  static const AnimationImplementation s_view_impl = {
    .update = prv_view_update,
  };
  timeline_classic_set_phase(layer, phase);
  Animation *animation = animation_create();
  animation_set_implementation(animation, &s_view_impl);
  animation_set_handlers(animation, (AnimationHandlers){}, layer);
  animation_set_curve(animation, AnimationCurveLinear);
  animation_set_duration(animation, duration_ms);
  return animation;
}

static void prv_wait_update(Animation *animation, AnimationProgress normalized) {
}

//! Stretches the icon of a layout from one place to another
static int prv_add_icon_animations(TimelineLayout *layout, const GRect *from, const GRect *to,
                                   uint32_t delay_ms, uint32_t duration_ms,
                                   Animation **animations) {
  layer_set_frame((Layer *)&layout->icon_layer, from);
  // Only the icon moves, the layout itself draws nothing
  const GRect *frame = &((Layer *)layout)->frame;
  Animation *move = timeline_layout_create_up_down_animation(layout, frame, frame, from, to,
                                                             duration_ms, prv_interpolate_ease);
  animation_set_delay(move, delay_ms);
  int num_animations = 0;
  animations[num_animations++] = move;

  KinoReel *reel = kino_layer_get_reel(&layout->icon_layer);
  if (!reel) {
    return num_animations;
  }
  const Fixed_S32_16 point_duration = Fixed_S32_16(FIXED_S32_16_ONE.raw_value / 2);
  kino_reel_scale_segmented_set_point_duration(reel, point_duration);

  Animation *play =
      (Animation *)kino_layer_create_play_section_animation(&layout->icon_layer, 0, duration_ms);
  if (delay_ms > 0) {
    // The kino animation cannot be changed, not even to delay it
    static const AnimationImplementation s_wait_impl = {
      .update = prv_wait_update,
    };
    Animation *wait = animation_create();
    animation_set_implementation(wait, &s_wait_impl);
    animation_set_duration(wait, delay_ms);
    play = animation_sequence_create(wait, play, nullptr);
  }
  animations[num_animations++] = play;
  return num_animations;
}

#define MAX_ANIMATIONS (2 * TIMELINE_MAX_ITEMS_IN_TIMELINE_LAYER + 1)

Animation *timeline_classic_create_scroll_animation(TimelineLayer *layer) {
  static const struct {
    uint16_t delay_ms;
    uint16_t duration_ms;
  } s_icon_times[] = {
    {20, 150},
    {100, 230},
    {180, 180},
    {180 + ROW_STAGGER_MS, 180},
  };

  // Whether the events went from index + 1 to index
  const bool is_next = (layer->move_delta * prv_get_style(layer)->direction > 0);
  Animation *animations[MAX_ANIMATIONS];
  int num_animations = 0;
  animations[num_animations++] = prv_create_view_animation(
      layer, is_next ? TimelineClassicPhase_ScrollNext : TimelineClassicPhase_ScrollPrev,
      SCROLL_DURATION_MS);
  for (int i = 0; i < (int)PBL_ARRAY_SIZE(s_icon_times); i++) {
    const int index = is_next ? i : (i + 1);
    TimelineLayout *layout = layer->layouts[index];
    if (!layout) {
      continue;
    }
    GRect from, to;
    timeline_classic_get_icon_frame(layer, is_next ? (index + 1) : (index - 1), &from);
    timeline_classic_get_icon_frame(
        layer, prv_is_leaving_day(layer) ? (timeline_model_get_num_visible_items() + 1) : index,
        &to);
    const uint32_t duration_ms = s_icon_times[i].duration_ms;
    const uint32_t delay_ms = is_next
                                  ? s_icon_times[i].delay_ms
                                  : (SCROLL_DURATION_MS - s_icon_times[i].delay_ms - duration_ms);
    num_animations += prv_add_icon_animations(layout, &from, &to, delay_ms, duration_ms,
                                              &animations[num_animations]);
  }
  return animation_spawn_create_from_array(animations, num_animations);
}

Animation *timeline_classic_create_peek_animation(TimelineLayer *layer) {
  Animation *animation =
      prv_create_view_animation(layer, TimelineClassicPhase_Peek, PEEK_DURATION_MS);
  return animation_spawn_create_from_array(&animation, 1);
}

Animation *timeline_classic_create_land_animation(TimelineLayer *layer, bool from_peek) {
  layer->classic_view.from_peek = from_peek;
  Animation *animations[MAX_ANIMATIONS];
  int num_animations = 0;
  animations[num_animations++] =
      prv_create_view_animation(layer, TimelineClassicPhase_Land, LAND_DURATION_MS);
  const GRect from =
      prv_get_icon_frame_at(prv_get_style(layer)->row_y[NUM_ROWS - 1] + ROW_ICON_OFFSET_Y);
  for (int index = TIMELINE_LAYER_FIRST_VISIBLE_LAYOUT;
       index <= timeline_model_get_num_visible_items(); index++) {
    TimelineLayout *layout = layer->layouts[index];
    const int row = index - TIMELINE_LAYER_FIRST_VISIBLE_LAYOUT - 1;
    if (!layout || (from_peek && (row < 0))) {
      continue;
    }
    GRect to;
    timeline_classic_get_icon_frame(layer, index, &to);
    const uint32_t delay_ms = (row < 0) ? 0 : (330 + ROW_STAGGER_MS * row);
    num_animations +=
        prv_add_icon_animations(layout, &from, &to, delay_ms, 200, &animations[num_animations]);
  }
  return animation_spawn_create_from_array(animations, num_animations);
}

#endif // CONFIG_CLASSIC_UI
