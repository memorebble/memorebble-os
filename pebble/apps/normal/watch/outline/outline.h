/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/applib/ui/layer.h>
#include <pebble/graphics/animation/animation.h>
#include <pebble/graphics/ui/window.h>
#include <pebble/process_management/pebble_process_md.h>

typedef struct OutlineData {
  Window window;
  Layer canvas_layer;
  Animation *animation;
  int elapsed_ms;
  int minutes; //!< Minutes since midnight or noon
} OutlineData;

const PebbleProcessMd *outline_get_app_info(void);
