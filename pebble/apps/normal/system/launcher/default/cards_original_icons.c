// The clock that Pebble firmware 3.x draws on the Watchfaces card. It was reverse engineered from
// the assembly code of firmware 3.14: the shapes and the movement are the original ones, and the C
// code is new. It is artwork of Pebble Technology Corp. and not part of the released PebbleOS, so
// the license of this repository may not cover it. Without this file, the build uses an icon of
// PebbleOS.

#include "cards_original_icons.h"

#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/trig.h>

#include <pebble/graphics/animation/interpolate.h>
#include <pebble/graphics/animation/timing.h>
#include <pebble/graphics/draw/gpath.h>
#include <pebble/graphics/draw/line.h>
#include <pebble/services/clock.h>

// The original is on a grid of 80x80, in eighths of a pixel, for a card which is 120 wide
#define GRID(px)            ((int32_t)((px) * 8))
#define ORIGINAL_CARD_WIDTH 120
#define GRID_CENTER_X       GRID(39.5)
#define GRID_CENTER_Y       GRID(40)
#define GRID_TOP_ON_CARD    GRID(24)

//! Where to draw the icon, and how large
typedef struct Placement {
  GPoint top_center;
  int16_t card_width;
} Placement;

#define SWING_PERIOD_MS 2000
#define SWING_ANGLE     (TRIG_MAX_ANGLE / 8)
#define PENDULUM_LENGTH GRID(14)

#define HANDS_SPIN_MS    1200
#define HANDS_GROW_MS    500
#define HOUR_HAND_LENGTH GRID(4)
#define MIN_HAND_LENGTH  GRID(6)

typedef struct Vec {
  int16_t x;
  int16_t y;
} Vec;

#define VEC(x_px, y_px) {GRID(x_px), GRID(y_px)}

static const Vec s_house[] = {VEC(14.5, 30.5), VEC(39.5, 5.5),  VEC(64.5, 30.5), VEC(59.5, 30.5),
                              VEC(54.5, 55.5), VEC(24.5, 55.5), VEC(19.5, 30.5)};
static const Vec s_dial[] = {VEC(35.5, 26.5), VEC(43.5, 26.5), VEC(48.5, 31.5), VEC(48.5, 39.5),
                             VEC(43.5, 44.5), VEC(35.5, 44.5), VEC(30.5, 39.5), VEC(30.5, 31.5)};
static const Vec s_bob[] = {VEC(-2, -5), VEC(2, -5), VEC(5, -2), VEC(5, 2),
                            VEC(2, 5),   VEC(-2, 5), VEC(-5, 2), VEC(-5, -2)};
static const Vec s_dial_center = VEC(39.5, 35.5);
static const Vec s_pivot = VEC(39.5, 55.5);

static Vec prv_polar(Vec origin, int32_t angle, int32_t length) {
  return (Vec){
    origin.x + length * sin_lookup(angle) / TRIG_MAX_RATIO,
    origin.y - length * cos_lookup(angle) / TRIG_MAX_RATIO
  };
}

static int32_t prv_scale(int32_t value, int16_t card_width) {
  return value * card_width / ORIGINAL_CARD_WIDTH;
}

static GPointPrecise prv_to_screen(const Placement *card, Vec point) {
  return GPointPrecise(
      card->top_center.x * 8 - 4 + prv_scale(point.x - GRID_CENTER_X, card->card_width),
      card->top_center.y * 8 + prv_scale(point.y + GRID_TOP_ON_CARD, card->card_width));
}

static void prv_draw_line(GContext *ctx, const Placement *card, Vec from, Vec to) {
  graphics_line_draw_precise_stroked(ctx, prv_to_screen(card, from), prv_to_screen(card, to));
}

static void prv_draw_shape(GContext *ctx, const Placement *card, const Vec *points,
                           size_t num_points, Vec origin, bool filled) {
  GPoint pixels[8];
  for (size_t i = 0; i < num_points; i++) {
    const GPointPrecise point =
        prv_to_screen(card, (Vec){origin.x + points[i].x, origin.y + points[i].y});
    pixels[i] = GPointFromGPointPrecise(point);
  }
  if (filled) {
    gpath_draw_filled(ctx, &(GPath){.num_points = num_points, .points = pixels});
  }
  for (size_t i = 0; i < num_points; i++) {
    const Vec *next = &points[(i + 1) % num_points];
    prv_draw_line(ctx, card, (Vec){origin.x + points[i].x, origin.y + points[i].y},
                  (Vec){origin.x + next->x, origin.y + next->y});
  }
}

static AnimationProgress prv_ease_out(uint32_t elapsed_ms, uint32_t duration_ms) {
  const uint32_t ms = PBL_MIN(elapsed_ms, duration_ms);
  return animation_timing_curve(ANIMATION_NORMALIZED_MAX * ms / duration_ms, AnimationCurveEaseOut);
}

static void prv_draw_hands(GContext *ctx, const Placement *card, uint32_t elapsed_ms) {
  struct pbl_tm now;
  clock_get_time_tm(&now);
  const int32_t minute = TRIG_MAX_ANGLE * now.tm_min / 60;
  const int32_t hour = TRIG_MAX_ANGLE * ((now.tm_hour % 12) * 60 + now.tm_min) / (12 * 60);

  // Both spin into place as they grow, in opposite directions
  const AnimationProgress spin = prv_ease_out(elapsed_ms, HANDS_SPIN_MS);
  const AnimationProgress grow = prv_ease_out(elapsed_ms, HANDS_GROW_MS);
  const int32_t minute_angle = interpolate_int64_linear(spin, minute - TRIG_MAX_ANGLE, minute);
  const int32_t hour_angle = interpolate_int64_linear(spin, hour + TRIG_MAX_ANGLE, hour);
  prv_draw_line(
      ctx, card, s_dial_center,
      prv_polar(s_dial_center, minute_angle, interpolate_int64_linear(grow, 0, MIN_HAND_LENGTH)));
  prv_draw_line(
      ctx, card, s_dial_center,
      prv_polar(s_dial_center, hour_angle, interpolate_int64_linear(grow, 0, HOUR_HAND_LENGTH)));
}

static void prv_draw_pendulum(GContext *ctx, const Placement *card, uint32_t elapsed_ms) {
  const int32_t phase = TRIG_MAX_ANGLE * (elapsed_ms % SWING_PERIOD_MS) / SWING_PERIOD_MS;
  const int32_t angle = (int64_t)SWING_ANGLE * cos_lookup(phase) / TRIG_MAX_RATIO;
  // Hangs down, and starts on the left
  const Vec bob = prv_polar(s_pivot, TRIG_MAX_ANGLE / 2 + angle, PENDULUM_LENGTH);
  prv_draw_line(ctx, card, s_pivot, bob);
  prv_draw_shape(ctx, card, s_bob, PBL_ARRAY_SIZE(s_bob), bob, true /* filled */);
}

void launcher_cards_draw_watchfaces_icon(GContext *ctx, GPoint top_center, int16_t card_width,
                                         uint32_t elapsed_ms) {
  const Placement card = {top_center, card_width};
  const uint8_t stroke_width = (4 * card_width + ORIGINAL_CARD_WIDTH / 2) / ORIGINAL_CARD_WIDTH;
  const uint8_t hand_stroke_width = PBL_MAX(stroke_width - 2, 1);
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, GColorWhite);
  graphics_context_set_stroke_color(ctx, GColorBlack);

  graphics_context_set_stroke_width(ctx, stroke_width);
  prv_draw_shape(ctx, &card, s_house, PBL_ARRAY_SIZE(s_house), (Vec){}, true /* filled */);
  prv_draw_shape(ctx, &card, s_dial, PBL_ARRAY_SIZE(s_dial), (Vec){}, false /* filled */);

  graphics_context_set_stroke_width(ctx, hand_stroke_width);
  prv_draw_hands(ctx, &card, elapsed_ms);

  graphics_context_set_stroke_width(ctx, stroke_width);
  prv_draw_pendulum(ctx, &card, elapsed_ms);
}

int16_t launcher_cards_get_watchfaces_icon_center_y(int16_t card_width) {
  return prv_scale(GRID_TOP_ON_CARD + GRID_CENTER_Y, card_width) / 8;
}
