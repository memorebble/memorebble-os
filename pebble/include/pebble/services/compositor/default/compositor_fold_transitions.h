/* SPDX-FileCopyrightText: 2026 Core Devices LLC */
/* SPDX-License-Identifier: Apache-2.0 */

#pragma once

#include <pebble/services/compositor/compositor.h>

/**
 * @defgroup services_compositor_default_compositor_fold_transitions Fold transitions
 * @ingroup services_compositor_default
 * @brief Transitions of the classic interfaces, which fold the selected card or the screen.
 *
 * Only available with @c CONFIG_CLASSIC_UI.
 * @{
 */

/**
 * @brief Get the transition between the card launcher and an app.
 *
 * Uses the layout and the colors of the card launcher, see launcher/default/cards.h.
 *
 * @param app_is_destination Whether the transition goes from the launcher to the app.
 * @return Transition, or NULL if app-to-app transitions should be skipped.
 */
const CompositorTransition *compositor_fold_transition_get(bool app_is_destination);

/**
 * @brief Get the transition between the watchface and the card launcher.
 *
 * What was on the screen folds to a dot, which slides out. Another dot slides in and unfolds, as
 * in firmware 3.1.
 *
 * @param launcher_is_destination Whether the transition goes to the launcher.
 * @return Transition, or NULL if app-to-app transitions should be skipped.
 */
const CompositorTransition *compositor_dot_fold_transition_launcher_get(
    bool launcher_is_destination);

/**
 * @brief Get the same transition for going from a modal window to the app behind it.
 *
 * @return Transition.
 */
const CompositorTransition *compositor_dot_fold_transition_from_modal_get(void);

/** @} */
