/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <string.h>

#include <pbl/kernel/compiler.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>

#include <pebble/applib/graphics/framebuffer.h>
#include <pebble/apps/system/launcher/default/cards.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/draw/circle.h>
#include <pebble/graphics/draw/graphics.h>
#include <pebble/services/compositor/compositor_transitions.h>
#include <pebble/services/compositor/default/compositor_fold_transitions.h>
#include <pebble/shell/system_theme.h>

// The screen shows a quadrilateral with an outline, whose corners move one after the other: from
// the card to the whole screen when an app opens, and back when it closes. Halfway, the top and
// the bottom swap sides, so the quadrilateral becomes an hourglass; one of its halves shows the
// app and the other one the card. What is inside does not move.
//
// There is no spare framebuffer to keep the outgoing screen in, so it is cut out in place, in the
// system framebuffer.

#define FOLD_OUTLINE_WIDTH 4
#define FOLD_NUM_CORNERS   4

typedef struct FoldStep {
  GPoint corners[FOLD_NUM_CORNERS]; //!< Top left, top right, bottom right, bottom left
  GPoint crossing;                  //!< Where the sides of an hourglass cross, or zero
  uint8_t card_percent;             //!< How much the corners follow the size of the card
} FoldStep;

// The corners of the first and last steps scale with the card, those near the whole screen do not
#define FOLD_CARD_Y      12
#define FOLD_CARD_WIDTH  168
#define FOLD_CARD_HEIGHT 180

static const FoldStep s_open_steps[] = {
  {{{35, 23}, {190, 8}, {190, 194}, {31, 187}}, {0, 0}, 100},
  {{{36, 27}, {185, 4}, {185, 194}, {31, 185}}, {0, 0}, 90},
  {{{79, 35}, {181, -5}, {183, 198}, {36, 182}}, {0, 0}, 75},
  {{{181, 22}, {32, -12}, {181, 204}, {67, 175}}, {116, 109}, 46},
  {{{-7, 0}, {212, -12}, {212, 240}, {36, 236}}, {0, 0}, 0},
};

static const FoldStep s_close_steps[] = {
  {{{-12, -12}, {176, 0}, {194, 228}, {-12, 240}}, {0, 0}, 0},
  {{{26, -7}, {131, 38}, {156, 201}, {19, 229}}, {0, 0}, 41},
  {{{24, 26}, {183, 3}, {143, 191}, {25, 227}}, {96, 126}, 71},
  {{{19, 16}, {183, 12}, {83, 244}, {29, 201}}, {0, 0}, 92},
  {{{15, 12}, {178, 19}, {178, 187}, {15, 195}}, {0, 0}, 100},
  {{{17, 14}, {179, 16}, {178, 187}, {15, 194}}, {0, 0}, 100},
  {{{17, 12}, {179, 14}, {181, 190}, {17, 191}}, {0, 0}, 100},
};

//! Opening shows only the app after this step
#define OPEN_HOURGLASS_STEP 3
//! Closing starts with the app and shows the launcher from this step on
#define CLOSE_HOURGLASS_STEP 2

//! Pixels [begin, end) of a row
typedef struct Span {
  int16_t begin;
  int16_t end;
} Span;

typedef struct FoldTransitionData {
  bool app_is_destination;
  int8_t step; //!< Last step drawn
  GColor card_color;
  GColor bg_color;
  GColor frame_color;
  const LauncherCardsLayout *layout;
  int16_t card_y;
  //! Part of each row of the system framebuffer that still shows the outgoing screen
  Span outgoing[PBL_DISPLAY_HEIGHT];
} FoldTransitionData;

static FoldTransitionData s_data;

/////////////////////////////
// Geometry

static bool prv_span_is_empty(Span span) {
  return span.end <= span.begin;
}

static Span prv_span_intersect(Span a, Span b) {
  return (Span){PBL_MAX(a.begin, b.begin), PBL_MIN(a.end, b.end)};
}

static Span prv_card_span(int16_t y) {
  const LauncherCardsLayout *layout = s_data.layout;
  const int16_t top = s_data.card_y + layout->frame;
  const int16_t bottom = s_data.card_y + layout->height - layout->frame;
  if ((y < top) || (y >= bottom)) {
    return (Span){};
  }
  return (Span){layout->x + layout->frame, layout->x + layout->width - layout->frame};
}

//! Whether the row is in a strip with the name of a neighbor
static bool prv_is_strip_row(int16_t y) {
  const LauncherCardsLayout *layout = s_data.layout;
  const bool has_both = (layout->y == layout->y_last);
  const bool is_last = (s_data.card_y == layout->y_last);
  return ((has_both || is_last) && (y < layout->strip_height)) ||
         ((has_both || !is_last) && (y >= PBL_DISPLAY_HEIGHT - layout->strip_height));
}

static GPoint prv_fit_to_card(GPoint point, int32_t percent) {
  const LauncherCardsLayout *card = s_data.layout;
  const int32_t center_x = PBL_DISPLAY_WIDTH / 2;
  const int32_t x = center_x + (point.x - center_x) * card->width / FOLD_CARD_WIDTH;
  const int32_t y = s_data.card_y + (point.y - FOLD_CARD_Y) * card->height / FOLD_CARD_HEIGHT;
  return GPoint(point.x + (x - point.x) * percent / 100, point.y + (y - point.y) * percent / 100);
}

static FoldStep prv_get_step(int index) {
  FoldStep step = s_data.app_is_destination ? s_open_steps[index] : s_close_steps[index];
  for (int i = 0; i < FOLD_NUM_CORNERS; i++) {
    step.corners[i] = prv_fit_to_card(step.corners[i], step.card_percent);
  }
  if (!gpoint_equal(&step.crossing, &GPointZero)) {
    step.crossing = prv_fit_to_card(step.crossing, step.card_percent);
  }
  return step;
}

//! The part of a row inside of a polygon that has at most two sides on any row
static Span prv_polygon_span(const GPoint *points, int num_points, int16_t y) {
  Span span = {INT16_MAX, INT16_MIN};
  for (int i = 0; i < num_points; i++) {
    const GPoint a = points[i];
    const GPoint b = points[(i + 1) % num_points];
    if ((a.y == b.y) || (y < PBL_MIN(a.y, b.y)) || (y > PBL_MAX(a.y, b.y))) {
      continue;
    }
    const int16_t x = a.x + ((int32_t)(b.x - a.x) * (y - a.y)) / (b.y - a.y);
    span.begin = PBL_MIN(span.begin, x);
    span.end = PBL_MAX(span.end, x);
  }
  return prv_span_is_empty(span) ? (Span){}
                                 : prv_span_intersect(span, (Span){0, PBL_DISPLAY_WIDTH});
}

/////////////////////////////
// Drawing

static void prv_fill_span(GBitmap *fb, int16_t y, Span span, GColor color) {
  if (!prv_span_is_empty(span)) {
    memset(&gbitmap_get_data_row_info(fb, y).data[span.begin], color.argb, span.end - span.begin);
  }
}

static void prv_fill_outside(GBitmap *fb, int16_t y, Span span, GColor color) {
  if (prv_span_is_empty(span)) {
    span = (Span){};
  }
  prv_fill_span(fb, y, (Span){0, span.begin}, color);
  prv_fill_span(fb, y, (Span){span.end, PBL_DISPLAY_WIDTH}, color);
}

//! Fill what is inside of the shape but was never part of the content shown in it
static void prv_fill_around_content(GBitmap *fb, int16_t y, Span shape, Span content,
                                    GColor color) {
  content = prv_span_intersect(shape, content);
  if (prv_span_is_empty(content)) {
    prv_fill_span(fb, y, shape, color);
  } else {
    prv_fill_span(fb, y, (Span){shape.begin, content.begin}, color);
    prv_fill_span(fb, y, (Span){content.end, shape.end}, color);
  }
}

static void prv_copy_from_app(int16_t y, Span span) {
  if (!prv_span_is_empty(span)) {
    compositor_scaled_app_fb_copy(GRect(span.begin, y, span.end - span.begin, 1),
                                  true /* copy_relative_to_origin */);
  }
}

static void prv_draw_outline(GContext *ctx, const GPoint *points, int num_points, int16_t width) {
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_stroke_color(ctx, s_data.frame_color);
  graphics_context_set_stroke_width(ctx, width);
  for (int i = 0; i < num_points; i++) {
    graphics_draw_line(ctx, points[i], points[(i + 1) % num_points]);
  }
}

//! What the shape leaves outside is gone, and so is what its outline covers
static void prv_shrink_outgoing(const GPoint *points, int num_points, int16_t margin) {
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    Span *outgoing = &s_data.outgoing[y];
    for (int16_t dy = -margin; dy <= margin; dy += margin) {
      Span inside = prv_polygon_span(points, num_points, y + dy);
      inside.begin += margin;
      inside.end -= margin;
      *outgoing = prv_span_intersect(*outgoing, inside);
    }
  }
}

//! Cut the outgoing screen into shape
static void prv_draw_outgoing(GContext *ctx, GBitmap *fb, const GPoint *points, bool keep_strips) {
  const Span strip = {s_data.layout->x, s_data.layout->x + s_data.layout->width};
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    const Span shape = prv_polygon_span(points, FOLD_NUM_CORNERS, y);
    if (keep_strips && prv_is_strip_row(y)) {
      // The previous outline may have reached beyond the strip
      prv_fill_around_content(fb, y, (Span){0, PBL_DISPLAY_WIDTH}, strip, s_data.bg_color);
    } else {
      prv_fill_outside(fb, y, shape, s_data.bg_color);
    }
    prv_fill_around_content(fb, y, shape, s_data.outgoing[y], s_data.card_color);
  }
  prv_draw_outline(ctx, points, FOLD_NUM_CORNERS, FOLD_OUTLINE_WIDTH);
  prv_shrink_outgoing(points, FOLD_NUM_CORNERS, FOLD_OUTLINE_WIDTH);
}

//! Incoming screen in the upper half of the hourglass, outgoing one in the lower half
static void prv_draw_hourglass(GContext *ctx, GBitmap *fb, const GPoint *corners, GPoint crossing) {
  const GPoint top[] = {corners[0], corners[1], crossing};
  const GPoint bottom[] = {crossing, corners[2], corners[3]};
  GColor outgoing_color = s_data.card_color;
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    const Span top_shape = prv_polygon_span(top, PBL_ARRAY_SIZE(top), y);
    const Span bottom_shape = prv_polygon_span(bottom, PBL_ARRAY_SIZE(bottom), y);
    if (!prv_span_is_empty(bottom_shape)) {
      prv_fill_outside(fb, y, bottom_shape, s_data.bg_color);
      const Span content = prv_span_intersect(bottom_shape, s_data.outgoing[y]);
      if (!s_data.app_is_destination && !prv_span_is_empty(content)) {
        // Continue the app with its own background
        outgoing_color.argb = gbitmap_get_data_row_info(fb, y).data[content.begin];
      }
      prv_fill_around_content(fb, y, bottom_shape, content, outgoing_color);
    } else {
      prv_fill_outside(fb, y, top_shape, s_data.bg_color);
    }
    if (!prv_span_is_empty(top_shape)) {
      const Span content =
          s_data.app_is_destination ? (Span){0, PBL_DISPLAY_WIDTH} : prv_card_span(y);
      prv_copy_from_app(y, prv_span_intersect(top_shape, content));
      prv_fill_around_content(fb, y, top_shape, content, s_data.card_color);
    }
  }
  prv_draw_outline(ctx, top, PBL_ARRAY_SIZE(top), FOLD_OUTLINE_WIDTH);
  prv_draw_outline(ctx, bottom, PBL_ARRAY_SIZE(bottom), FOLD_OUTLINE_WIDTH);
}

//! The launcher as it will stay, with its card still out of shape
static void prv_draw_launcher(GContext *ctx, GBitmap *fb, const GPoint *points) {
  compositor_scaled_app_fb_copy(GRect(0, 0, PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT),
                                true /* copy_relative_to_origin */);
  const Span card = {s_data.layout->x, s_data.layout->x + s_data.layout->width};
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    const Span shape = prv_polygon_span(points, FOLD_NUM_CORNERS, y);
    if ((y >= s_data.card_y) && (y < s_data.card_y + s_data.layout->height)) {
      prv_fill_around_content(fb, y, card, shape, s_data.bg_color);
    }
    prv_fill_around_content(fb, y, shape, prv_card_span(y), s_data.card_color);
  }
  prv_draw_outline(ctx, points, FOLD_NUM_CORNERS, FOLD_OUTLINE_WIDTH);
}

//! The app as it will stay, not quite covering the whole screen yet
static void prv_draw_app(GContext *ctx, GBitmap *fb, const GPoint *points) {
  compositor_scaled_app_fb_copy(GRect(0, 0, PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT),
                                true /* copy_relative_to_origin */);
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    prv_fill_outside(fb, y, prv_polygon_span(points, FOLD_NUM_CORNERS, y), s_data.bg_color);
  }
  prv_draw_outline(ctx, points, FOLD_NUM_CORNERS, FOLD_OUTLINE_WIDTH);
}

/////////////////////////////
// Fold transition

static void prv_init_data(bool is_card_outgoing) {
  s_data.layout = launcher_cards_get_layout();
  s_data.card_y = launcher_cards_get_selected_y();
  s_data.bg_color = launcher_cards_get_bg_color();
  s_data.frame_color = launcher_cards_get_frame_color();
  s_data.card_color = (s_data.layout->caption_height > 0) ? s_data.frame_color
                                                          : launcher_cards_get_selected_color();
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    s_data.outgoing[y] = is_card_outgoing ? prv_card_span(y) : (Span){0, PBL_DISPLAY_WIDTH};
  }
}

static void prv_fold_transition_update(GContext *ctx, [[maybe_unused]] Animation *animation,
                                       uint32_t distance_normalized) {
  const bool is_opening = s_data.app_is_destination;
  const int num_steps = is_opening ? PBL_ARRAY_SIZE(s_open_steps) : PBL_ARRAY_SIZE(s_close_steps);
  int step = distance_normalized * num_steps / ANIMATION_NORMALIZED_MAX;
  if (step < num_steps) {
    // Rather shorten the end than skip a fold when a frame comes late
    step = PBL_MIN(step, s_data.step + 1);
  }
  if (step == s_data.step) {
    return;
  }
  if (s_data.step < 0) {
    // Only now has a launcher that is opening selected its card
    prv_init_data(is_opening);
  }
  s_data.step = step;
  framebuffer_dirty_all(compositor_get_framebuffer());

  if (step >= num_steps) {
    compositor_scaled_app_fb_copy(GRect(0, 0, PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT),
                                  true /* copy_relative_to_origin */);
    return;
  }

  const FoldStep fold = prv_get_step(step);
  const GPoint *corners = fold.corners;
  const GPoint crossing = fold.crossing;

  GBitmap fb = compositor_get_framebuffer_as_bitmap();
  if (!gpoint_equal(&crossing, &GPointZero)) {
    prv_draw_hourglass(ctx, &fb, corners, crossing);
  } else if (is_opening && (step > OPEN_HOURGLASS_STEP)) {
    prv_draw_app(ctx, &fb, corners);
  } else if (is_opening || (step < CLOSE_HOURGLASS_STEP)) {
    prv_draw_outgoing(ctx, &fb, corners, is_opening /* keep_strips */);
  } else {
    prv_draw_launcher(ctx, &fb, corners);
  }
}

static void prv_fold_transition_init(Animation *animation, bool app_is_destination) {
  s_data.app_is_destination = app_is_destination;
  s_data.step = -1;

  const int num_steps =
      s_data.app_is_destination ? PBL_ARRAY_SIZE(s_open_steps) : PBL_ARRAY_SIZE(s_close_steps);
  animation_set_curve(animation, AnimationCurveLinear);
  animation_set_duration(animation, num_steps * ANIMATION_TARGET_FRAME_INTERVAL_MS);
}

static void prv_fold_open_init(Animation *animation) {
  prv_fold_transition_init(animation, true /* app_is_destination */);
}

static void prv_fold_close_init(Animation *animation) {
  prv_fold_transition_init(animation, false /* app_is_destination */);
}

const CompositorTransition *compositor_fold_transition_get(bool app_is_destination) {
  if (compositor_transition_app_to_app_should_be_skipped()) {
    return nullptr;
  }

  static const CompositorTransition s_open_impl = {
    .init = prv_fold_open_init,
    .update = prv_fold_transition_update,
  };
  static const CompositorTransition s_close_impl = {
    .init = prv_fold_close_init,
    .update = prv_fold_transition_update,
  };
  return app_is_destination ? &s_open_impl : &s_close_impl;
}

/////////////////////////////
// Dot fold transitions

// The outgoing screen folds to a dot, which slides out. Another dot slides in from the other side
// and the incoming screen unfolds from it. The shapes and times are those of firmware 3.1.

#define DOT_FOLD_STEP_MS       20
#define DOT_FOLD_SLIDE_MS      80 //!< Of each of the dots
#define DOT_FOLD_OUT_HOLD_MS   30
#define DOT_FOLD_IN_HOLD_MS    40
#define DOT_FOLD_STRIPS_MS     40
#define DOT_FOLD_OUTLINE_WIDTH 16
#define DOT_FOLD_DOT_RADIUS    8

//! From the 144x168 screen of firmware 3.1 to this one
#define DOT_FOLD_POINT(x_, y_) {(x_) * PBL_DISPLAY_WIDTH / 144, (y_) * PBL_DISPLAY_HEIGHT / 168}

typedef enum DotFoldKind {
  DotFoldKind_WatchfaceToLauncher,
  DotFoldKind_LauncherToWatchface,
  DotFoldKind_ModalToApp,
} DotFoldKind;

typedef struct DotFoldShape {
  GPoint corners[FOLD_NUM_CORNERS]; //!< Top left, top right, bottom right, bottom left
  uint8_t card_corners;             //!< Bit for each corner that follows the card
  uint8_t width;                    //!< Of the outline
} DotFoldShape;

static const DotFoldShape s_dot_fold_screen_shapes[] = {
  {{DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(71, 85), DOT_FOLD_POINT(73, 85), DOT_FOLD_POINT(80, 93), DOT_FOLD_POINT(71, 87)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(72, 83), DOT_FOLD_POINT(73, 83), DOT_FOLD_POINT(97, 114),
    DOT_FOLD_POINT(61, 98)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(74, 81), DOT_FOLD_POINT(78, 80), DOT_FOLD_POINT(118, 139),
    DOT_FOLD_POINT(44, 117)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(69, 75), DOT_FOLD_POINT(88, 66), DOT_FOLD_POINT(136, 159),
    DOT_FOLD_POINT(21, 145)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(53, 62), DOT_FOLD_POINT(108, 42), DOT_FOLD_POINT(147, 173),
    DOT_FOLD_POINT(5, 162)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(32, 35), DOT_FOLD_POINT(129, 17), DOT_FOLD_POINT(149, 183),
    DOT_FOLD_POINT(-3, 183)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(14, 15), DOT_FOLD_POINT(153, 2), DOT_FOLD_POINT(153, 185),
    DOT_FOLD_POINT(-5, 185)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(-8, -8), DOT_FOLD_POINT(152, -8), DOT_FOLD_POINT(152, 176),
    DOT_FOLD_POINT(-8, 176)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
};

//! The card of firmware 3.1, on its screen
#define DOT_FOLD_CARD_X      12
#define DOT_FOLD_CARD_Y      27
#define DOT_FOLD_CARD_WIDTH  120
#define DOT_FOLD_CARD_HEIGHT 132

// Corners that follow the card are still in the coordinates of firmware 3.1
static const DotFoldShape s_dot_fold_card_shapes[] = {
  {{DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84)},
   0,
   DOT_FOLD_OUTLINE_WIDTH},
  {{DOT_FOLD_POINT(69, 87), DOT_FOLD_POINT(73, 84), DOT_FOLD_POINT(79, 95), DOT_FOLD_POINT(76, 96)},
   0,
   14},
  {{DOT_FOLD_POINT(64, 95), DOT_FOLD_POINT(72, 82), {101, 135}, {98, 137}}, 0b1100, 14},
  {{DOT_FOLD_POINT(72, 84), DOT_FOLD_POINT(72, 84), {95, 133}, {33, 155}}, 0b1100, 11},
  {{{27, 41}, DOT_FOLD_POINT(72, 84), {94, 131}, {35, 157}}, 0b1101, 6},
  {{{14, 28}, DOT_FOLD_POINT(75, 81), {93, 131}, {35, 157}}, 0b1101, 5},
  {{{14, 28}, {130, 28}, {94, 130}, {36, 157}}, 0b1111, FOLD_OUTLINE_WIDTH},
  {{{14, 28}, {130, 28}, {130, 157}, {14, 157}}, 0b1111, FOLD_OUTLINE_WIDTH},
};

#define DOT_FOLD_SCREEN_MS \
  ((int32_t)(PBL_ARRAY_SIZE(s_dot_fold_screen_shapes) - 1) * DOT_FOLD_STEP_MS)
#define DOT_FOLD_CARD_MS ((int32_t)(PBL_ARRAY_SIZE(s_dot_fold_card_shapes) - 1) * DOT_FOLD_STEP_MS)

typedef struct DotFoldData {
  DotFoldKind kind;
  bool is_started;
  GColor outgoing_color;
  GColor incoming_color;
} DotFoldData;

static DotFoldData s_dot_fold;

static int32_t prv_lerp(int32_t from, int32_t to, int32_t elapsed_ms, int32_t duration_ms) {
  return from + (to - from) * elapsed_ms / duration_ms;
}

static GPoint prv_dot_fold_get_corner(const DotFoldShape *shape, int index) {
  const GPoint point = shape->corners[index];
  if (!(shape->card_corners & (1 << index))) {
    return point;
  }
  const LauncherCardsLayout *card = s_data.layout;
  return GPoint(card->x + (point.x - DOT_FOLD_CARD_X) * card->width / DOT_FOLD_CARD_WIDTH,
                s_data.card_y + (point.y - DOT_FOLD_CARD_Y) * card->height / DOT_FOLD_CARD_HEIGHT);
}

//! @param open_ms How far the shape is from the dot
//! @return Width of the outline
static int16_t prv_dot_fold_get_shape(bool is_card, int32_t open_ms,
                                      GPoint corners[FOLD_NUM_CORNERS]) {
  const DotFoldShape *shapes = is_card ? s_dot_fold_card_shapes : s_dot_fold_screen_shapes;
  const int32_t last = (is_card ? PBL_ARRAY_SIZE(s_dot_fold_card_shapes)
                                : PBL_ARRAY_SIZE(s_dot_fold_screen_shapes)) -
                       1;
  const int32_t index = PBL_CLAMP(open_ms / DOT_FOLD_STEP_MS, 0, last - 1);
  const int32_t step_ms = PBL_CLAMP(open_ms - index * DOT_FOLD_STEP_MS, 0, DOT_FOLD_STEP_MS);
  const DotFoldShape *from = &shapes[index];
  const DotFoldShape *to = &shapes[index + 1];
  for (int i = 0; i < FOLD_NUM_CORNERS; i++) {
    const GPoint a = prv_dot_fold_get_corner(from, i);
    const GPoint b = prv_dot_fold_get_corner(to, i);
    corners[i] = GPoint(prv_lerp(a.x, b.x, step_ms, DOT_FOLD_STEP_MS),
                        prv_lerp(a.y, b.y, step_ms, DOT_FOLD_STEP_MS));
  }
  return prv_lerp(from->width, to->width, step_ms, DOT_FOLD_STEP_MS);
}

static void prv_dot_fold_draw_dot(GContext *ctx, GBitmap *fb, int16_t offset_x, GColor color) {
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    prv_fill_span(fb, y, (Span){0, PBL_DISPLAY_WIDTH}, s_data.bg_color);
  }
  graphics_context_set_antialiased(ctx, true);
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_circle(ctx, GPoint(PBL_DISPLAY_WIDTH / 2 + offset_x, PBL_DISPLAY_HEIGHT / 2),
                       DOT_FOLD_DOT_RADIUS);
}

static void prv_dot_fold_draw_outgoing(GContext *ctx, GBitmap *fb, bool is_card, int32_t open_ms) {
  GPoint corners[FOLD_NUM_CORNERS];
  const int16_t width = prv_dot_fold_get_shape(is_card, open_ms, corners);
  s_data.frame_color = s_dot_fold.outgoing_color;
  const GColor fill_color = is_card ? s_data.card_color : s_dot_fold.outgoing_color;
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    const Span shape = prv_polygon_span(corners, FOLD_NUM_CORNERS, y);
    prv_fill_outside(fb, y, shape, s_data.bg_color);
    prv_fill_around_content(fb, y, shape, s_data.outgoing[y], fill_color);
  }
  prv_draw_outline(ctx, corners, FOLD_NUM_CORNERS, width);
  prv_shrink_outgoing(corners, FOLD_NUM_CORNERS, width / 2 + 1);
}

static void prv_dot_fold_draw_incoming(GContext *ctx, GBitmap *fb, bool is_card, int32_t open_ms) {
  GPoint corners[FOLD_NUM_CORNERS];
  const int16_t width = prv_dot_fold_get_shape(is_card, open_ms, corners);
  s_data.frame_color = s_dot_fold.incoming_color;
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    const Span shape = prv_polygon_span(corners, FOLD_NUM_CORNERS, y);
    const Span content = is_card ? prv_card_span(y) : (Span){0, PBL_DISPLAY_WIDTH};
    prv_fill_outside(fb, y, shape, s_data.bg_color);
    prv_copy_from_app(y, prv_span_intersect(shape, content));
    prv_fill_around_content(fb, y, shape, content, s_data.card_color);
  }
  prv_draw_outline(ctx, corners, FOLD_NUM_CORNERS, width);
}

//! The launcher with its card in place, while the names of the neighbors slide in
static void prv_dot_fold_draw_strips(int32_t elapsed_ms) {
  const int16_t top = s_data.card_y;
  const int16_t bottom = top + s_data.layout->height;
  const int16_t hidden_top = prv_lerp(top, 0, elapsed_ms, DOT_FOLD_STRIPS_MS);
  const int16_t hidden_bottom =
      prv_lerp(PBL_DISPLAY_HEIGHT - bottom, 0, elapsed_ms, DOT_FOLD_STRIPS_MS);
  GBitmap fb = compositor_get_framebuffer_as_bitmap();
  for (int16_t y = 0; y < PBL_DISPLAY_HEIGHT; y++) {
    int16_t source_y = y;
    if (y < top) {
      source_y = y + hidden_top;
    } else if (y >= bottom) {
      source_y = y - hidden_bottom;
    }
    if (((y < top) && (source_y >= top)) || ((y >= bottom) && (source_y < bottom))) {
      prv_fill_span(&fb, y, (Span){0, PBL_DISPLAY_WIDTH}, s_data.bg_color);
    } else {
      compositor_scaled_app_fb_copy_offset(GRect(0, y, PBL_DISPLAY_WIDTH, 1),
                                           true /* copy_relative_to_origin */, source_y - y);
    }
  }
}

static bool prv_dot_fold_is_card_outgoing(void) {
  return s_dot_fold.kind == DotFoldKind_LauncherToWatchface;
}

static bool prv_dot_fold_is_card_incoming(void) {
  return s_dot_fold.kind == DotFoldKind_WatchfaceToLauncher;
}

static int32_t prv_dot_fold_get_out_ms(void) {
  return prv_dot_fold_is_card_outgoing() ? DOT_FOLD_CARD_MS : DOT_FOLD_SCREEN_MS;
}

static int32_t prv_dot_fold_get_in_ms(void) {
  return prv_dot_fold_is_card_incoming() ? DOT_FOLD_CARD_MS + DOT_FOLD_STRIPS_MS
                                         : DOT_FOLD_SCREEN_MS;
}

static void prv_dot_fold_start(void) {
  const bool has_card = prv_dot_fold_is_card_outgoing() || prv_dot_fold_is_card_incoming();
  // Only now has a launcher that is opening selected its card
  prv_init_data(prv_dot_fold_is_card_outgoing());

  // The watchface, or whatever is behind a modal, has the color of the text
  const GColor back_color = system_theme_get_fg_color();
  GColor front_color = s_data.frame_color;
  if (!has_card) {
    front_color = system_theme_get_bg_color();
    s_data.bg_color = system_theme_is_dark_mode() ? GColorDarkGray : GColorLightGray;
  }
  const bool is_front_incoming = prv_dot_fold_is_card_incoming();
  s_dot_fold.outgoing_color = is_front_incoming ? back_color : front_color;
  s_dot_fold.incoming_color = is_front_incoming ? front_color : back_color;
}

static void prv_dot_fold_update(GContext *ctx, Animation *animation, uint32_t distance_normalized) {
  if (!s_dot_fold.is_started) {
    s_dot_fold.is_started = true;
    prv_dot_fold_start();
  }
  framebuffer_dirty_all(compositor_get_framebuffer());

  if (distance_normalized >= ANIMATION_NORMALIZED_MAX) {
    compositor_scaled_app_fb_copy(GRect(0, 0, PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT),
                                  true /* copy_relative_to_origin */);
    return;
  }

  GBitmap fb = compositor_get_framebuffer_as_bitmap();
  const int32_t duration_ms = animation_get_duration(animation, false, false);
  int32_t ms = (int64_t)distance_normalized * duration_ms / ANIMATION_NORMALIZED_MAX;

  const int32_t out_ms = prv_dot_fold_get_out_ms();
  if (ms < out_ms) {
    prv_dot_fold_draw_outgoing(ctx, &fb, prv_dot_fold_is_card_outgoing(), out_ms - ms);
    return;
  }
  ms -= out_ms;

  // The dots move to the left on the way in and to the right on the way back
  const bool is_way_back =
      prv_dot_fold_is_card_outgoing() || (s_dot_fold.kind == DotFoldKind_ModalToApp);
  const int32_t distance = PBL_DISPLAY_WIDTH * 7 / 10 * (is_way_back ? 1 : -1);
  const int32_t slide_square = DOT_FOLD_SLIDE_MS * DOT_FOLD_SLIDE_MS;
  if (ms < DOT_FOLD_OUT_HOLD_MS + DOT_FOLD_SLIDE_MS) {
    const int32_t slide_ms = PBL_MAX(ms - DOT_FOLD_OUT_HOLD_MS, 0);
    prv_dot_fold_draw_dot(ctx, &fb, distance * slide_ms * slide_ms / slide_square,
                          s_dot_fold.outgoing_color);
    return;
  }
  ms -= DOT_FOLD_OUT_HOLD_MS + DOT_FOLD_SLIDE_MS;
  if (ms < DOT_FOLD_SLIDE_MS + DOT_FOLD_IN_HOLD_MS) {
    const int32_t slide_ms = PBL_MAX(DOT_FOLD_SLIDE_MS - ms, 0);
    prv_dot_fold_draw_dot(ctx, &fb, -distance * slide_ms * slide_ms / slide_square,
                          s_dot_fold.incoming_color);
    return;
  }
  ms -= DOT_FOLD_SLIDE_MS + DOT_FOLD_IN_HOLD_MS;

  const bool is_card = prv_dot_fold_is_card_incoming();
  if (is_card && (ms >= DOT_FOLD_CARD_MS)) {
    prv_dot_fold_draw_strips(ms - DOT_FOLD_CARD_MS);
  } else {
    prv_dot_fold_draw_incoming(ctx, &fb, is_card, ms);
  }
}

static void prv_dot_fold_init(Animation *animation, DotFoldKind kind) {
  s_dot_fold = (DotFoldData){.kind = kind};
  animation_set_curve(animation, AnimationCurveLinear);
  animation_set_duration(animation, prv_dot_fold_get_out_ms() + DOT_FOLD_OUT_HOLD_MS +
                                        2 * DOT_FOLD_SLIDE_MS + DOT_FOLD_IN_HOLD_MS +
                                        prv_dot_fold_get_in_ms());
}

static void prv_dot_fold_watchface_to_launcher_init(Animation *animation) {
  prv_dot_fold_init(animation, DotFoldKind_WatchfaceToLauncher);
}

static void prv_dot_fold_launcher_to_watchface_init(Animation *animation) {
  prv_dot_fold_init(animation, DotFoldKind_LauncherToWatchface);
}

static void prv_dot_fold_modal_to_app_init(Animation *animation) {
  prv_dot_fold_init(animation, DotFoldKind_ModalToApp);
}

// A transparent modal, like the timeline peek, is part of the screen that folds
#define DOT_FOLD_TRANSITION(init_)          \
  {                                         \
    .init = init_,                          \
    .update = prv_dot_fold_update,          \
    .skip_modal_render_after_update = true, \
  }

static const CompositorTransition s_dot_fold_transitions[] = {
  [DotFoldKind_WatchfaceToLauncher] = DOT_FOLD_TRANSITION(prv_dot_fold_watchface_to_launcher_init),
  [DotFoldKind_LauncherToWatchface] = DOT_FOLD_TRANSITION(prv_dot_fold_launcher_to_watchface_init),
  [DotFoldKind_ModalToApp] = DOT_FOLD_TRANSITION(prv_dot_fold_modal_to_app_init),
};

const CompositorTransition *compositor_dot_fold_transition_launcher_get(
    bool launcher_is_destination) {
  if (compositor_transition_app_to_app_should_be_skipped()) {
    return nullptr;
  }
  return &s_dot_fold_transitions[launcher_is_destination ? DotFoldKind_WatchfaceToLauncher
                                                         : DotFoldKind_LauncherToWatchface];
}

const CompositorTransition *compositor_dot_fold_transition_from_modal_get(void) {
  return &s_dot_fold_transitions[DotFoldKind_ModalToApp];
}
