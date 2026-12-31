/* SPDX-FileCopyrightText: 2024 Google LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/applib/graphics/gtypes.h>
#include <pebble/apps/system/launcher/default/menu_layer.h>
#include <pebble/apps/system/launcher/launcher.h>
#include <pebble/process_management/app_menu_data_source.h>

typedef struct LauncherMenuArgs {
  bool reset_scroll;
} LauncherMenuArgs;

typedef struct LauncherDrawState {
  GRangeVertical selection_vertical_range;
  GColor selection_background_color;
} LauncherDrawState;

const LauncherDrawState *launcher_app_get_draw_state(void);

//! Whether the launcher that was opened last shows cards instead of the list
bool launcher_shows_cards(void);

//! Initialize a data source with the apps the launcher shows, in its order.
void launcher_app_data_source_init(AppMenuDataSource *data_source, AppMenuDataSourceFunc changed,
                                   void *context);
