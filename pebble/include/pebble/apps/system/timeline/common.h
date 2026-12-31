/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/services/timeline/timeline.h>

#define TIMELINE_NUM_VISIBLE_ITEMS (2)
//! The classic interface shows the time of one more event
#define TIMELINE_NUM_VISIBLE_ITEMS_CLASSIC (3)
#ifdef CONFIG_CLASSIC_UI
#define TIMELINE_MAX_VISIBLE_ITEMS TIMELINE_NUM_VISIBLE_ITEMS_CLASSIC
#else
#define TIMELINE_MAX_VISIBLE_ITEMS TIMELINE_NUM_VISIBLE_ITEMS
#endif

#define TIMELINE_PAST_COLOR   PBL_IF_COLOR_ELSE(GColorChromeYellow, GColorLightGray)
#define TIMELINE_FUTURE_COLOR GColorVividCerulean
#define TIMELINE_DOT_COLOR    GColorBlack

typedef TimelineIterDirection TimelineDirection;
