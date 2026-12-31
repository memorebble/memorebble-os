/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#include "cards_live_text.h"

#ifdef CONFIG_CLASSIC_UI

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include <pbl/i18n/i18n.h>
#include <pbl/kernel/time.h>
#include <pbl/kernel/timezone.h>
#include <pbl/util/math.h>
#include <pbl/util/size.h>
#include <pbl/util/string.h>
#include <pbl/util/units.h>

#include <pebble/applib/app_glance.h>
#include <pebble/applib/pbl_std/pbl_std.h>
#include <pebble/applib/template_string.h>
#include <pebble/apps/system/notifications_history.h>
#include <pebble/apps/system/workout/utils.h>
#include <pebble/apps/system_app_ids.h>
#include <pebble/process_management/app_install_manager.h>
#include <pebble/process_management/pebble_process_info.h>
#include <pebble/services/activity/activity.h>
#include <pebble/services/activity/health_util.h>
#include <pebble/services/activity/workout_service.h>
#include <pebble/services/alarms/alarm.h>
#include <pebble/services/app_glances/app_glance_service.h>
#include <pebble/services/clock.h>
#include <pebble/services/notifications/notification_storage.h>
#include <pebble/services/time.h>
#include <pebble/services/timeline/attribute.h>
#include <pebble/services/weather/weather_service.h>
#include <pebble/shell/normal/watchface.h>

#define MUSIC_PAUSED_TIMEOUT_S (30 * PBL_SEC_PER_MIN)
#define STEPS_INTERVAL_S       PBL_SEC_PER_MIN

static time_t prv_get_watchface(char *buffer, size_t size) {
  AppInstallEntry entry;
  if (app_install_get_entry_for_install_id(watchface_get_default_install_id(), &entry)) {
    snprintf(buffer, size, "%s", entry.name);
  }
  return 0;
}

static time_t prv_get_next_alarm(char *buffer, size_t size) {
  time_t alarm_time;
  if (!alarm_get_next_enabled_alarm(&alarm_time)) {
    return 0;
  }
  char time_buffer[TIME_STRING_REQUIRED_LENGTH] = {};
  clock_copy_time_string_timestamp(time_buffer, sizeof(time_buffer), alarm_time);

  const time_t alarm_midnight = time_util_get_midnight_of(alarm_time);
  if (alarm_midnight == time_util_get_midnight_of(pbl_realtime())) {
    snprintf(buffer, size, "%s", time_buffer);
    return 0;
  }
  char day_buffer[TIME_STRING_REQUIRED_LENGTH] = {};
  struct pbl_tm local_time;
  pbl_localtime_r(&alarm_time, &local_time);
  pbl_strftime_r(day_buffer, sizeof(day_buffer), "%a", &local_time);
  snprintf(buffer, size, "%s, %s", day_buffer, time_buffer);
  return alarm_midnight; // Then the day goes away
}

static time_t prv_get_song(char *buffer, size_t size) {
  time_t refresh_time = 0;
  switch (music_get_playback_state()) {
    case MusicPlayStatePlaying:
    case MusicPlayStateForwarding:
    case MusicPlayStateRewinding:
      break;
    case MusicPlayStatePaused: {
      // What was paused long ago is not of interest
      const uint32_t paused_s = music_get_ms_since_pos_last_updated() / PBL_MSEC_PER_SEC;
      if (paused_s >= MUSIC_PAUSED_TIMEOUT_S) {
        return 0;
      }
      refresh_time = pbl_realtime() + MUSIC_PAUSED_TIMEOUT_S - paused_s;
      break;
    }
    case MusicPlayStateUnknown:
    case MusicPlayStateInvalid:
      return 0;
  }
  char title[MUSIC_BUFFER_LENGTH] = {};
  char artist[MUSIC_BUFFER_LENGTH] = {};
  music_get_now_playing(title, artist, nullptr);
  const bool has_both = !PBL_IS_EMPTY_STRING(artist) && !PBL_IS_EMPTY_STRING(title);
  snprintf(buffer, size, "%s%s%s", artist, has_both ? " - " : "", title);
  return refresh_time;
}

#ifdef CONFIG_SERVICE_WEATHER
static time_t prv_get_weather(char *buffer, size_t size) {
  WeatherLocationForecast *forecast = weather_service_create_default_forecast();
  if (!forecast) {
    return 0;
  }
  const char *phrase = weather_type_get_phrase(forecast->current_weather_type);
  phrase = phrase ? pbl_i18n_get(phrase, buffer) : forecast->current_weather_phrase;
  if (forecast->current_temp == WEATHER_SERVICE_LOCATION_FORECAST_UNKNOWN_TEMP) {
    snprintf(buffer, size, "%s", phrase);
  } else {
    snprintf(buffer, size, "%i° %s", forecast->current_temp, phrase);
  }
  pbl_i18n_free_all(buffer);
  weather_service_destroy_default_forecast(forecast);
  return 0;
}
#endif

static bool prv_find_last_notification(void *data, SerializedTimelineItemHeader *header) {
  // The last one received comes last
  if (!notifications_history_is_hidden(&header->common)) {
    *(Uuid *)data = header->common.id;
  }
  return true;
}

static time_t prv_get_last_notification(char *buffer, size_t size) {
  Uuid id = UUID_INVALID_INIT;
  notification_storage_iterate(prv_find_last_notification, &id);
  TimelineItem item;
  if (uuid_is_invalid(&id) || !notification_storage_get(&id, &item)) {
    return 0;
  }
  static const AttributeId s_ids[] = {AttributeIdTitle, AttributeIdSubtitle, AttributeIdBody};
  for (size_t i = 0; (i < PBL_ARRAY_SIZE(s_ids)) && PBL_IS_EMPTY_STRING(buffer); i++) {
    snprintf(buffer, size, "%s", attribute_get_string(&item.attr_list, s_ids[i], ""));
  }
  timeline_item_free_allocated_buffer(&item);

  // Only one line is shown
  buffer[strcspn(buffer, "\r\n")] = '\0';
  return 0;
}

static time_t prv_get_workout(char *buffer, size_t size) {
  ActivitySession session = {};
  int32_t duration_s = 0;
  if (workout_service_is_workout_ongoing()) {
    workout_service_get_current_workout_info(nullptr, &duration_s, nullptr, nullptr, nullptr);
  } else if (workout_utils_find_ongoing_activity_session(&session)) {
    duration_s = pbl_realtime() - session.start_utc;
  } else {
    return pbl_realtime() + PBL_SEC_PER_MIN;
  }
  health_util_format_hours_minutes_seconds(buffer, size, duration_s, true, buffer);
  pbl_i18n_free_all(buffer);
  return pbl_realtime() + 1;
}

static time_t prv_get_steps(char *buffer, size_t size) {
  int32_t steps = 0;
  if (!activity_tracking_on() || !activity_get_metric(ActivityMetricStepCount, 1, &steps) ||
      (steps < 0)) {
    return 0;
  }
  char number[16];
  if (steps >= 1000) {
    snprintf(number, sizeof(number), "%" PRId32 ",%03" PRId32, steps / 1000, steps % 1000);
  } else {
    snprintf(number, sizeof(number), "%" PRId32, steps);
  }
  /// Steps of today in the app menu, e.g. "6,240 steps"
  snprintf(buffer, size, pbl_i18n_get("%s steps", buffer), number);
  pbl_i18n_free_all(buffer);
  return pbl_realtime() + STEPS_INTERVAL_S;
}

//! Installed apps provide their text as an app glance
static time_t prv_get_app_glance(const AppMenuNode *node, char *buffer, size_t size) {
  const Version min_sdk_version = {
    PROCESS_INFO_FIRST_4X_SDK_VERSION_MAJOR, PROCESS_INFO_FIRST_4X_SDK_VERSION_MINOR
  };
  AppGlanceSliceInternal slice = {};
  if (!app_install_id_from_app_db(node->install_id) ||
      (version_compare(node->sdk_version, min_sdk_version) < 0) ||
      !app_glance_service_get_current_slice(&node->uuid, &slice) ||
      (slice.type != AppGlanceSliceType_IconAndSubtitle)) {
    return 0;
  }
  const time_t now = pbl_realtime();
  TemplateStringEvalConditions conditions = {};
  const TemplateStringVars vars = {.current_time = now};
  TemplateStringError error = {};
  template_string_evaluate(slice.icon_and_subtitle.template_string, buffer, size, &conditions,
                           &vars, &error);
  if (error.status != TemplateStringErrorStatus_Success) {
    buffer[0] = '\0';
  }
  buffer[strcspn(buffer, "\r\n")] = '\0';

  time_t refresh_time = slice.expiration_time;
  if ((conditions.eval_time != 0) &&
      ((refresh_time == 0) || (conditions.eval_time < refresh_time))) {
    refresh_time = conditions.eval_time;
  }
  return refresh_time;
}

static time_t prv_get_live_text(const AppMenuNode *node, char *buffer, size_t size) {
  buffer[0] = '\0';
  switch (node->install_id) {
    case APP_ID_WATCHFACES:
      return prv_get_watchface(buffer, size);
    case APP_ID_ALARMS:
      return prv_get_next_alarm(buffer, size);
    case APP_ID_MUSIC:
      return prv_get_song(buffer, size);
#ifdef CONFIG_SERVICE_WEATHER
    case APP_ID_WEATHER:
      return prv_get_weather(buffer, size);
#endif
    case APP_ID_NOTIFICATIONS:
      return prv_get_last_notification(buffer, size);
    case APP_ID_WORKOUT:
      return prv_get_workout(buffer, size);
    case APP_ID_HEALTH_APP:
      return prv_get_steps(buffer, size);
    default:
      return prv_get_app_glance(node, buffer, size);
  }
}

time_t launcher_cards_get_live_text(const AppMenuNode *node, char *buffer, size_t size) {
  const time_t refresh_time = prv_get_live_text(node, buffer, size);
  // Text which was cut may end within a character: drop its bytes
  size_t length = strlen(buffer);
  if (length + 1 == size) {
    while ((length > 0) && ((buffer[length - 1] & 0xC0) == 0x80)) {
      length--;
    }
    length -= (length > 0) ? 1 : 0;
    buffer[length] = '\0';
  }
  return refresh_time;
}

#endif // CONFIG_CLASSIC_UI
