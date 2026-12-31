/* SPDX-FileCopyrightText: 2025 Elad Dvash */
/* SPDX-License-Identifier: Apache-2.0 */

#include "themes.h"

#include "dark_mode_menu.h"
#include "window.h"

#include <pbl/i18n/i18n.h>
#include <pbl/logging/logging.h>
#include <pbl/util/size.h>

#include <pebble/applib/app_malloc.h>
#include <pebble/applib/graphics/gtypes.h>
#include <pebble/apps/system/settings/menu.h>
#include <pebble/apps/system/settings/option_menu.h>
#include <pebble/graphics/ui/menu_layer.h>
#include <pebble/shell/prefs.h>
#include <pebble/ui/dialogs/expandable_dialog.h>

#define DEFAULT_THEME_HIGHLIGHT_COLOR GColorVividCerulean

typedef struct SettingsThemesData {
  SettingsCallbacks callbacks;
  DarkModeMenu dark_mode_menu;
} SettingsThemesData;

typedef struct ColorDefinition {
  const char *name;
  const GColor color;
} ColorDefinition;

static const ColorDefinition s_color_definitions[11] = {
  {"Default", GColorClear},
  {"Red", GColorSunsetOrange},
  {"Orange", GColorChromeYellow},
  {"Yellow", GColorYellow},
  {"Green", GColorGreen},
  {"Cyan", GColorCyan},
  {"Light Blue", GColorVividCerulean},
  {"Periwinkle", GColorBabyBlueEyes},
  {"Purple", GColorLavenderIndigo},
  {"Magenta", GColorShockingPink},
  {"Pink", GColorBrilliantRose},
};
static const char *color_names[PBL_ARRAY_SIZE(s_color_definitions)];
static bool color_names_initialized = false;

static const char **prv_get_color_names(bool short_list) {
  if (!color_names_initialized) {
    for (size_t i = 0; i < PBL_ARRAY_SIZE(s_color_definitions); i++) {
      color_names[i] = (char *)s_color_definitions[i].name;
    }
    color_names_initialized = true;
  }
  return color_names;
}

static bool prv_is_default_color(GColor color, GColor default_color) {
#ifdef CONFIG_CLASSIC_UI
  if (color.argb == default_color.argb) {
    return shell_prefs_is_accent_color_default();
  }
#endif
  return (color.argb == GColorClear.argb) || (color.argb == default_color.argb);
}

static int prv_color_to_index(GColor color, GColor default_color) {
  if (prv_is_default_color(color, default_color)) {
    return 0;
  }
  for (size_t i = 0; i < PBL_ARRAY_SIZE(s_color_definitions); i++) {
    GColor selected_color = s_color_definitions[i].color;
    if ((uint8_t)(color.argb) == (uint8_t)(selected_color.argb)) {
      return i;
    }
  }
  return -1;
}

/////////////////////////////
// Unified Accent Color Settings
/////////////////////////////

static void prv_color_menu_select(OptionMenu *option_menu, int selection, void *context) {
  GColor color;
  if (selection == 0) {
    /* Default option selected -> restore default color. */
    color = DEFAULT_THEME_HIGHLIGHT_COLOR;
  } else {
    color = s_color_definitions[selection].color;
  }

  /* Set the theme highlight color */
  shell_prefs_set_theme_highlight_color(color);
#ifdef CONFIG_CLASSIC_UI
  shell_prefs_set_accent_is_light_blue((selection != 0) &&
                                       gcolor_equal(color, DEFAULT_THEME_HIGHLIGHT_COLOR));
#endif
  settings_menu_reload_data(SettingsMenuItemThemes);
  settings_menu_mark_dirty(SettingsMenuItemThemes);

  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_option_menu_selection_will_change(OptionMenu *option_menu, uint16_t new_row,
                                                  uint16_t old_row, void *context) {
  if (new_row == old_row) {
    return;
  }
  GColor color = s_color_definitions[new_row].color;
  if (color.argb != GColorClear.argb) {
    option_menu_set_highlight_colors(option_menu, color, gcolor_legible_over(color));
  } else {
    option_menu_set_highlight_colors(option_menu, DEFAULT_THEME_HIGHLIGHT_COLOR,
                                     gcolor_legible_over(DEFAULT_THEME_HIGHLIGHT_COLOR));
  }
}

static OptionMenu *prv_push_color_menu(void) {
  const char *title = pbl_i18n_noop("Accent Color");
  int selected =
      prv_color_to_index(shell_prefs_get_theme_highlight_color(), DEFAULT_THEME_HIGHLIGHT_COLOR);
  const char **color_names = prv_get_color_names(false);
  const OptionMenuCallbacks callbacks = {
    .select = prv_color_menu_select,
    .selection_will_change = prv_option_menu_selection_will_change,
  };
  if (selected < 0) {
    // Invalid color stored - fall back to default instead of crashing
    // This can happen if an invalid color was synced from the phone
    PBL_LOG_WRN("Invalid menu color, using default");
    selected = 0;
  }
  OptionMenu *const option_menu = settings_option_menu_push(
      title, OptionMenuContentType_SingleLine, selected, &callbacks,
      PBL_ARRAY_SIZE(s_color_definitions), true /* icons_enabled */, color_names, nullptr);

  if (option_menu) {
    if (selected == 0) {
      option_menu_set_highlight_colors(option_menu, DEFAULT_THEME_HIGHLIGHT_COLOR,
                                       gcolor_legible_over(DEFAULT_THEME_HIGHLIGHT_COLOR));
    } else {
      option_menu_set_highlight_colors(option_menu, s_color_definitions[selected].color,
                                       gcolor_legible_over(s_color_definitions[selected].color));
    }
  }

  return option_menu;
}

#ifdef CONFIG_CLASSIC_UI
/////////////////////////////
// Interface Settings
/////////////////////////////

static void prv_reload(void) {
  settings_menu_reload_data(SettingsMenuItemThemes);
  settings_menu_mark_dirty(SettingsMenuItemThemes);
}

static const char *s_interface_labels[] = {
  [ShellInterface_PebbleOS] = "PebbleOS",
  [ShellInterface_Classic] = "Classic 3.x",
  [ShellInterface_Kickstarter] = "Kickstarter",
};
static_assert(PBL_ARRAY_SIZE(s_interface_labels) == ShellInterfaceCount);

static void prv_interface_menu_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_interface((ShellInterface)selection);
  prv_reload();
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_interface_menu_push(void) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_interface_menu_select,
  };
  settings_option_menu_push(pbl_i18n_noop("Interface"), OptionMenuContentType_SingleLine,
                            shell_prefs_get_interface(), &callbacks,
                            PBL_ARRAY_SIZE(s_interface_labels), true /* icons_enabled */,
                            s_interface_labels, nullptr);
}

static const char *s_menu_size_labels[] = {
  /// Size of the app menu
  [ShellMenuSize_Compact] = pbl_i18n_noop("Compact"),
  /// Size of the app menu
  [ShellMenuSize_Default] = pbl_i18n_noop("Default"),
  /// Size of the app menu
  [ShellMenuSize_FullScreen] = pbl_i18n_noop("Full Screen"),
};
static_assert(PBL_ARRAY_SIZE(s_menu_size_labels) == ShellMenuSizeCount);

static void prv_menu_size_menu_select(OptionMenu *option_menu, int selection, void *context) {
  shell_prefs_set_menu_size((ShellMenuSize)selection);
  prv_reload();
  app_window_stack_remove(&option_menu->window, true /* animated */);
}

static void prv_menu_size_menu_push(void) {
  const OptionMenuCallbacks callbacks = {
    .select = prv_menu_size_menu_select,
  };
  settings_option_menu_push(pbl_i18n_noop("Menu Size"), OptionMenuContentType_SingleLine,
                            shell_prefs_get_menu_size(), &callbacks,
                            PBL_ARRAY_SIZE(s_menu_size_labels), true /* icons_enabled */,
                            s_menu_size_labels, nullptr);
}
#endif

/////////////////////////////
// Menu Callbacks
/////////////////////////////

typedef enum SettingsThemesItem {
#ifdef CONFIG_CLASSIC_UI
  SettingsThemesInterface,
  SettingsThemesMenuSize,
#endif
  SettingsThemesDarkMode,
  SettingsThemesDarkModeSchedule,
  SettingsThemesAccentColor,
  NumSettingsThemesItems
} SettingsThemesItem;

static bool prv_item_is_visible(SettingsThemesItem item) {
  switch (item) {
#ifdef CONFIG_CLASSIC_UI
    case SettingsThemesMenuSize:
      return shell_prefs_get_interface() != ShellInterface_PebbleOS;
#endif
    case SettingsThemesDarkModeSchedule:
      return shell_prefs_get_dark_mode() == DarkModeScheduled;
    case SettingsThemesAccentColor:
      // Accent colors need a color display
      return PBL_IF_COLOR_ELSE(true, false);
    default:
      return true;
  }
}

static SettingsThemesItem prv_item_from_row(uint16_t row) {
  int item = 0;
  for (; item < NumSettingsThemesItems; item++) {
    if (prv_item_is_visible((SettingsThemesItem)item) && (row-- == 0)) {
      break;
    }
  }
  return (SettingsThemesItem)item;
}

static void prv_select_click_cb(SettingsCallbacks *context, uint16_t row) {
  SettingsThemesData *data = (SettingsThemesData *)context;
  switch (prv_item_from_row(row)) {
#ifdef CONFIG_CLASSIC_UI
    case SettingsThemesInterface:
      prv_interface_menu_push();
      break;
    case SettingsThemesMenuSize:
      prv_menu_size_menu_push();
      break;
#endif
    case SettingsThemesDarkMode:
      dark_mode_menu_push(&data->dark_mode_menu);
      break;
    case SettingsThemesDarkModeSchedule:
      dark_mode_menu_schedule_push(&data->dark_mode_menu);
      break;
    case SettingsThemesAccentColor:
      prv_push_color_menu();
      break;
    case NumSettingsThemesItems:
      break;
  }
}

static void prv_draw_row_cb(SettingsCallbacks *context, GContext *ctx, const Layer *cell_layer,
                            uint16_t row, bool selected) {
  const char *title = nullptr;
  const char *subtitle = nullptr;
  char time_buf[32];
  switch (prv_item_from_row(row)) {
#ifdef CONFIG_CLASSIC_UI
    case SettingsThemesInterface:
      /// The option in the Settings app for choosing the look of the app menu and the timeline
      title = pbl_i18n_noop("Interface");
      subtitle = s_interface_labels[shell_prefs_get_interface()];
      break;
    case SettingsThemesMenuSize:
      /// The option in the Settings app for choosing the size of the app menu
      title = pbl_i18n_noop("Menu Size");
      subtitle = s_menu_size_labels[shell_prefs_get_menu_size()];
      break;
#endif
    case SettingsThemesDarkMode:
      title = pbl_i18n_noop("Dark Mode");
      subtitle = dark_mode_menu_get_mode_label();
      break;
    case SettingsThemesDarkModeSchedule:
      title = pbl_i18n_noop("Schedule Time");
      dark_mode_menu_format_schedule(time_buf, sizeof(time_buf));
      subtitle = time_buf;
      break;
    case SettingsThemesAccentColor: {
      const int index = prv_color_to_index(shell_prefs_get_theme_highlight_color(),
                                           DEFAULT_THEME_HIGHLIGHT_COLOR);
      title = pbl_i18n_noop("Accent Color");
      subtitle = s_color_definitions[index < 0 ? 0 : index].name;
      break;
    }
    case NumSettingsThemesItems:
      return;
  }
  menu_cell_basic_draw(ctx, cell_layer, pbl_i18n_get(title, context),
                       pbl_i18n_get(subtitle, context), nullptr);
}

static uint16_t prv_num_rows_cb(SettingsCallbacks *context) {
  uint16_t num_rows = 0;
  for (int item = 0; item < NumSettingsThemesItems; item++) {
    num_rows += prv_item_is_visible((SettingsThemesItem)item) ? 1 : 0;
  }
  return num_rows;
}

static void prv_deinit_cb(SettingsCallbacks *context) {
  SettingsThemesData *data = (SettingsThemesData *)context;
  dark_mode_menu_deinit(&data->dark_mode_menu);
  pbl_i18n_free_all(context);
  app_free(context);
}

static Window *prv_create_color_menu(void) {
  SettingsThemesData *data = app_malloc_check(sizeof(*data));
  *data = (SettingsThemesData){
    .callbacks = {
      .deinit = prv_deinit_cb,
      .draw_row = prv_draw_row_cb,
      .select_click = prv_select_click_cb,
      .num_rows = prv_num_rows_cb,
    },
  };
  dark_mode_menu_init(&data->dark_mode_menu, SettingsMenuItemThemes,
                      shell_prefs_get_theme_highlight_color);
  return settings_window_create(SettingsMenuItemThemes, &data->callbacks);
}

static Window *prv_init(void) {
  return prv_create_color_menu();
}

const SettingsModuleMetadata *settings_themes_get_info(void) {
  static const SettingsModuleMetadata s_module_info = {
    /// Title of the Themes Settings submenu in Settings
    .name = pbl_i18n_noop("Themes"),
    .init = prv_init,
  };

  return &s_module_info;
}
