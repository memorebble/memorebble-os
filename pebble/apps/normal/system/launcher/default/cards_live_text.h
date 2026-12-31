/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <stddef.h>
#include <time.h>

#include <pebble/process_management/app_menu_data_source.h>
#include <pebble/services/music.h>

//! Fits "artist - title"
#define LAUNCHER_CARDS_LIVE_TEXT_SIZE (2 * MUSIC_BUFFER_LENGTH + 3)

//! Get the line that tells what is new in an app, e.g. the next alarm or the song which plays.
//! @param[out] buffer The text, empty if there is none
//! @return UTC time at which the text has to be updated, even without an event, or zero
time_t launcher_cards_get_live_text(const AppMenuNode *node, char *buffer, size_t size);
