# SPDX-FileCopyrightText: 2026 Core Devices LLC
# SPDX-License-Identifier: Apache-2.0

pebble_unit_test(test_outline
  MODULES resources graphics_bitdepth text_render png
  SOURCES
    pebble/subsys/graphics/text/resources.c
    pebble/subsys/graphics/ui/layer.c
    pebble/apps/common/applib/ui/layer_sdk.c
    pebble/subsys/graphics/ui/window.c
    pebble/tests/unit/support/fakes/fake_gbitmap_get_data_row.c
    pebble/tests/unit/support/stubs/stubs_animation.c
    pebble/apps/normal/watch/outline/outline.c
  PLATFORMS emery gabbro flint
  TEST_IMAGES
)
