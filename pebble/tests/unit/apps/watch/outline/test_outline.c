/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include <apps/normal/watch/outline/outline.h>
#include <graphics/util.h>
#include <pbl_test.h>
#include <pebble/applib/app_focus_service.h>
#include <pebble/applib/dark_mode_service.h>
#include <pebble/applib/graphics/context.h>
#include <pebble/applib/graphics/framebuffer.h>
#include <pebble/applib/tick_timer_service.h>
#include <pebble/applib/unobstructed_area_service_private.h>
#include <pebble/graphics/ui/window_private.h>
#include <pebble/popups/timeline/peek.h>

extern void prv_window_load(Window *window);

static bool s_dark;
bool dark_mode_service_peek(void) {
  return s_dark;
}

void app_focus_service_subscribe_handlers(AppFocusHandlers handlers) {
}

void app_focus_service_unsubscribe(void) {
}

void app_unobstructed_area_service_subscribe(UnobstructedAreaHandlers handlers, void *context) {
}

void app_unobstructed_area_service_unsubscribe(void) {
}

void dark_mode_service_subscribe(DarkModeHandler handler) {
}

void dark_mode_service_unsubscribe(void) {
}

void tick_timer_service_subscribe(TimeUnits tick_units, TickHandler handler) {
}

void tick_timer_service_unsubscribe(void) {
}

static int s_unobstructed_height;
void unobstructed_area_service_get_area(UnobstructedAreaState *state, GRect *area) {
  *area = GRect(0, 0, PBL_DISPLAY_WIDTH, s_unobstructed_height);
}

static FrameBuffer s_fb;
static GContext s_ctx;
static OutlineData s_data;

static void prv_render(int elapsed_ms) {
  s_data.elapsed_ms = elapsed_ms;
  window_render(&s_data.window, &s_ctx);
}

PBL_TEST_SETUP(outline) {
  framebuffer_init(&s_fb, &(GSize){PBL_DISPLAY_WIDTH, PBL_DISPLAY_HEIGHT});
  framebuffer_clear(&s_fb);
  graphics_context_init(&s_ctx, &s_fb, GContextInitializationMode_App);

  s_dark = false;
  s_unobstructed_height = PBL_DISPLAY_HEIGHT;
  s_data = (OutlineData){.minutes = 11 * 60 + 6};
  window_init(&s_data.window, WINDOW_NAME("Outline"));
  window_set_user_data(&s_data.window, &s_data);
  window_set_window_handlers(&s_data.window, &(WindowHandlers){.load = prv_window_load});
  window_set_on_screen(&s_data.window, true, true);
}

PBL_TEST_TEARDOWN(outline) {
  layer_deinit(&s_data.canvas_layer);
  window_deinit(&s_data.window);
}

PBL_TEST(outline, dot) {
  prv_render(0);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(outline, opening) {
  prv_render(250);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(outline, clock) {
  prv_render(667);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(outline, clock_dark) {
  s_dark = true;
  prv_render(667);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.dest_bitmap, TEST_PBI_FILE));
}

PBL_TEST(outline, clock_obstructed) {
  s_unobstructed_height -= TIMELINE_PEEK_HEIGHT;
  prv_render(667);
  pbl_test_check(gbitmap_pbi_eq(&s_ctx.dest_bitmap, TEST_PBI_FILE));
}
