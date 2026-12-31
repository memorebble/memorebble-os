/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/apps/system/timeline/layer.h>

// The list of the classic interface: the whole screen has the color of the timeline, the current
// event shows its app, time, title and subtitle, and the events after it only their time and icon.
// A line separates them. In the past, everything is upside down: the current event is at the
// bottom.

//! Creates the info of a pin along with the name shown above its time
TimelineLayoutInfo *timeline_classic_create_info(const TimelineItem *item);

//! Where the icon of a layout rests, with the same index as TimelineLayer.layouts
void timeline_classic_get_icon_frame(const TimelineLayer *layer, int index, GRect *frame_out);

//! The dot that announces another day
void timeline_classic_get_day_sep_frame(const TimelineLayer *layer, int index, GRect *frame_out);

void timeline_classic_get_end_of_timeline_frame(const TimelineLayer *layer, GRect *frame_out);

void timeline_classic_draw(TimelineLayer *layer, GContext *ctx);

//! Changes what is shown without an animation
void timeline_classic_set_phase(TimelineLayer *layer, TimelineClassicPhase phase);

//! Moves on to the next or the previous event, after timeline_layer_move_data
Animation *timeline_classic_create_scroll_animation(TimelineLayer *layer);

//! Shows how far away the first event is, below or above its large icon
Animation *timeline_classic_create_peek_animation(TimelineLayer *layer);

//! Brings in the list
//! @param from_peek Whether the time and the icon of the first event are already on the screen. Its
//! icon then has to be animated by the caller.
Animation *timeline_classic_create_land_animation(TimelineLayer *layer, bool from_peek);
