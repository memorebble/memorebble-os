/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "outline.h"

#include <time.h>

#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/testing.h>
#include <pbl/util/trig.h>

#include <pebble/applib/app.h>
#include <pebble/applib/app_focus_service.h>
#include <pebble/applib/app_malloc.h>
#include <pebble/applib/dark_mode_service.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/applib/unobstructed_area_service.h>
#include <pebble/graphics/draw/circle.h>
#include <pebble/graphics/draw/line.h>
#include <pebble/process_state/app_state/app_state.h>
#include <pebble/services/clock.h>
#include <pebble/ui/app_window_stack.h>
#include <pebble/ui/ui.h>
#include <resource/resource_ids.auto.h>

//! Width of the screen the sizes below are given for
#define DESIGN_WIDTH 200
#define HAND_WIDTH   5

#define MINUTES_PER_TURN (12 * 60)

//! The outer half of a hand follows the inner half this much later, which bends the hand
#define HAND_LAG_MS 30
//! The dot opens into a ring before the hands come out of it
#define HANDS_START_MS 125

#define PRECISE(px) ((int16_t)((px) * GPOINT_PRECISE_FACTOR))

typedef struct {
  int16_t ms;
  int16_t radius; //!< Outer radius of the ring, precise
  int16_t stroke; //!< Width of the ring, precise
  int16_t minute_hand;
  int16_t hour_hand;
  int32_t turn; //!< Angle between the hands and the time
} Keyframe;

#define KEYFRAME(ms_, radius_, stroke_, turn_deg, minute_hand_, hour_hand_) \
  {.ms = (ms_),                                                             \
   .radius = PRECISE(radius_),                                              \
   .stroke = PRECISE(stroke_),                                              \
   .minute_hand = PRECISE(minute_hand_),                                    \
   .hour_hand = PRECISE(hour_hand_),                                        \
   .turn = (int32_t)((turn_deg) * TRIG_MAX_ANGLE / 360)}

static const Keyframe s_keyframes[] = {
  KEYFRAME(0, 11, 11, -175, 0, 0),          KEYFRAME(83, 12, 12, -165, 0, 0),
  KEYFRAME(125, 24, 12, -150, 8, 6),        KEYFRAME(167, 38, 12, -130, 22, 15),
  KEYFRAME(208, 48, 13, -105, 30, 21),      KEYFRAME(250, 54.5, 14, -83, 37, 24),
  KEYFRAME(292, 60, 13.5, -64, 42.5, 28.5), KEYFRAME(333, 63, 12, -48, 47, 32),
  KEYFRAME(375, 66, 11, -39, 50, 34),       KEYFRAME(417, 67.5, 10, -29, 51, 36),
  KEYFRAME(458, 68.5, 8, -23, 52, 39),      KEYFRAME(500, 69, 7, -14.5, 53, 42),
  KEYFRAME(542, 69, 6, -9, 54, 43),         KEYFRAME(584, 69, 5, -4, 55, 44.5),
  KEYFRAME(625, 69, 4.25, -1, 55, 45),      KEYFRAME(667, 69, 4, 0, 55, 45),
};
#define LAST_KEYFRAME (PBL_ARRAY_SIZE(s_keyframes) - 1)
#define DURATION_MS   667

static Keyframe prv_get_keyframe(int ms) {
  if (ms <= s_keyframes[0].ms) {
    return s_keyframes[0];
  }
  if (ms >= s_keyframes[LAST_KEYFRAME].ms) {
    return s_keyframes[LAST_KEYFRAME];
  }
  size_t i = 1;
  while (s_keyframes[i].ms < ms) {
    i++;
  }
  const Keyframe *from = &s_keyframes[i - 1];
  const Keyframe *to = &s_keyframes[i];
  const int elapsed = ms - from->ms;
  const int duration = to->ms - from->ms;
#define INTERPOLATE(field) (from->field + (to->field - from->field) * elapsed / duration)
  return (Keyframe){
    .ms = ms,
    .radius = INTERPOLATE(radius),
    .stroke = INTERPOLATE(stroke),
    .minute_hand = INTERPOLATE(minute_hand),
    .hour_hand = INTERPOLATE(hour_hand),
    .turn = INTERPOLATE(turn),
  };
#undef INTERPOLATE
}

static int prv_scale(int value, int width) {
  return (value * width + DESIGN_WIDTH / 2) / DESIGN_WIDTH;
}

static void prv_draw_hand(GContext *ctx, const GPointPrecise *center, int length, int32_t angle,
                          int32_t turn, int32_t late_turn) {
  const GPointPrecise joint = gpoint_from_polar_precise(center, length / 2, angle + turn);
  const GPointPrecise tip = gpoint_from_polar_precise(&joint, length / 2, angle + late_turn);
  graphics_line_draw_precise_stroked(ctx, *center, joint);
  graphics_line_draw_precise_stroked(ctx, joint, tip);
}

static void prv_canvas_layer_update_proc(Layer *layer, GContext *ctx) {
  const OutlineData *data = window_get_user_data(layer_get_window(layer));
  const bool dark = dark_mode_service_peek();
  const GColor color = dark ? GColorWhite : GColorBlack;

  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, dark ? GColorBlack : GColorWhite);
  graphics_fill_rect(ctx, &layer->bounds);

  GRect bounds;
  layer_get_unobstructed_bounds(layer, &bounds);
  const GPoint center_point = grect_center_point(&bounds);
  const GPointPrecise center = GPointPreciseFromGPoint(center_point);
  const int width = PBL_MIN(bounds.size.w, bounds.size.h);

  const Keyframe now = prv_get_keyframe(data->elapsed_ms);
  const int radius = prv_scale(now.radius, width);
  const int inner_radius = radius - prv_scale(now.stroke, width);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_radial_precise_internal(ctx, center,
                                        (Fixed_S16_3){.raw_value = PBL_MAX(inner_radius, 0)},
                                        (Fixed_S16_3){.raw_value = radius}, 0, TRIG_MAX_ANGLE);

  if (data->elapsed_ms < HANDS_START_MS) {
    return;
  }

  const int32_t late_turn = prv_get_keyframe(data->elapsed_ms - HAND_LAG_MS).turn;
  const int32_t hour_angle = TRIG_MAX_ANGLE * data->minutes / MINUTES_PER_TURN;
  const int32_t minute_angle = TRIG_MAX_ANGLE * (data->minutes % 60) / 60;
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, PBL_MAX(prv_scale(HAND_WIDTH, width), 2));
  prv_draw_hand(ctx, &center, prv_scale(now.hour_hand, width), hour_angle, now.turn, late_turn);
  prv_draw_hand(ctx, &center, prv_scale(now.minute_hand, width), minute_angle, now.turn, late_turn);
}

static void prv_set_elapsed(OutlineData *data, int elapsed_ms) {
  data->elapsed_ms = elapsed_ms;
  layer_mark_dirty(&data->canvas_layer);
}

static void prv_animation_update(Animation *animation, const AnimationProgress progress) {
  prv_set_elapsed(app_state_get_user_data(), progress * DURATION_MS / ANIMATION_NORMALIZED_MAX);
}

static void prv_animation_stopped(Animation *animation, bool finished, void *context) {
  // The animation destroys itself after this
  ((OutlineData *)context)->animation = nullptr;
}

static void prv_play_opening(OutlineData *data) {
  static const AnimationImplementation s_impl = {.update = prv_animation_update};
  data->animation = animation_create();
  if (!data->animation) {
    prv_set_elapsed(data, DURATION_MS);
    return;
  }
  animation_set_implementation(data->animation, &s_impl);
  animation_set_curve(data->animation, AnimationCurveLinear);
  animation_set_duration(data->animation, DURATION_MS);
  animation_set_handlers(data->animation, (AnimationHandlers){.stopped = prv_animation_stopped},
                         data);
  animation_schedule(data->animation);
}

//! Wait as a dot while covered, so that the dot is what comes back on the screen
static void prv_did_focus_handler(bool in_focus) {
  OutlineData *data = app_state_get_user_data();
  if (!in_focus) {
    animation_unschedule(data->animation);
    prv_set_elapsed(data, 0);
  } else if (!data->animation && data->elapsed_ms == 0) {
    prv_play_opening(data);
  }
}

static void prv_minute_tick_handler(struct pbl_tm *tick_time, TimeUnits changed) {
  OutlineData *data = app_state_get_user_data();
  data->minutes = (tick_time->tm_hour * 60 + tick_time->tm_min) % MINUTES_PER_TURN;
  layer_mark_dirty(&data->canvas_layer);
}

static void prv_dark_mode_handler(bool is_dark) {
  OutlineData *data = app_state_get_user_data();
  layer_mark_dirty(&data->canvas_layer);
}

static void prv_unobstructed_area_handler(AnimationProgress progress, void *context) {
  OutlineData *data = context;
  layer_mark_dirty(&data->canvas_layer);
}

PBL_T_STATIC void prv_window_load(Window *window) {
  OutlineData *data = window_get_user_data(window);
  Layer *window_layer = window_get_root_layer(window);
  layer_init(&data->canvas_layer, &window_layer->bounds);
  layer_set_update_proc(&data->canvas_layer, prv_canvas_layer_update_proc);
  layer_add_child(window_layer, &data->canvas_layer);
}

static void prv_init(void) {
  OutlineData *data = app_zalloc_check(sizeof(OutlineData));
  app_state_set_user_data(data);

  window_init(&data->window, WINDOW_NAME("Outline"));
  window_set_user_data(&data->window, data);
  window_set_window_handlers(&data->window, &(WindowHandlers){.load = prv_window_load});
  app_window_stack_push(&data->window, true);

  struct pbl_tm now;
  clock_get_time_tm(&now);
  prv_minute_tick_handler(&now, MINUTE_UNIT);

  tick_timer_service_subscribe(MINUTE_UNIT, prv_minute_tick_handler);
  dark_mode_service_subscribe(prv_dark_mode_handler);
  app_unobstructed_area_service_subscribe(
      (UnobstructedAreaHandlers){.change = prv_unobstructed_area_handler}, data);
  app_focus_service_subscribe_handlers((AppFocusHandlers){.did_focus = prv_did_focus_handler});
}

static void prv_deinit(void) {
  OutlineData *data = app_state_get_user_data();
  app_focus_service_unsubscribe();
  app_unobstructed_area_service_unsubscribe();
  dark_mode_service_unsubscribe();
  tick_timer_service_unsubscribe();
  animation_unschedule(data->animation);
  layer_deinit(&data->canvas_layer);
  window_deinit(&data->window);
  app_free(data);
}

static void prv_main(void) {
  prv_init();
  app_event_loop();
  prv_deinit();
}

const PebbleProcessMd *outline_get_app_info(void) {
  static const PebbleProcessMdSystem s_app_md = {
    .common =
        {
          // UUID: edf2800d-7933-4a53-875b-eb453f948323
          .uuid =
              {0xed, 0xf2, 0x80, 0x0d, 0x79, 0x33, 0x4a, 0x53, 0x87, 0x5b, 0xeb, 0x45, 0x3f, 0x94,
               0x83, 0x23},
          .main_func = prv_main,
          .process_type = ProcessTypeWatchface,
        },
    .icon_resource_id = RESOURCE_ID_MENU_ICON_OUTLINE_WATCH,
    .name = "Outline",
  };
  return (const PebbleProcessMd *)&s_app_md;
}
