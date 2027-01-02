<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/_static/images/memorebble-logo-dark.svg">
    <img src="docs/_static/images/memorebble-logo.svg" alt="Memorebble" width="320">
  </picture>
</p>

<p align="center">
  <a href="https://github.com/memorebble/memorebble-os/releases"><img src="https://img.shields.io/github/v/release/memorebble/memorebble-os?include_prereleases&label=firmware&color=00AAFF" alt="Newest firmware"></a>
  <a href="https://github.com/memorebble/memorebble-os/actions/workflows/release.yml"><img src="https://github.com/memorebble/memorebble-os/actions/workflows/release.yml/badge.svg" alt="Release build"></a>
  <a href="#install"><img src="https://img.shields.io/badge/watch-Pebble%20Time%202%20(pvt)-00AAFF" alt="Watch: Pebble Time 2 (pvt)"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/memorebble/memorebble-os" alt="Licence"></a>
</p>

<p align="center">
  The colour timeline, big app cards and paper folds, back on the Pebble Time 2.
</p>

<p align="center">
  <img src="docs/_static/images/memorebble-cards.webp" alt="App cards moving and an app opening on the watch" width="200">
  &nbsp;&nbsp;
  <img src="docs/_static/images/memorebble-timeline.webp" alt="The timeline unfolding on the watch" width="200">
</p>

Memorebble is an unofficial version of [PebbleOS](https://github.com/coredevices/PebbleOS). It isn't
connected with Pebble or Core Devices.

## Resources

### Getting Started

- 🌐 [Website](https://memorebble.github.io/memorebble-os/)
- ⬇️ [Firmware downloads](https://github.com/memorebble/memorebble-os/releases)
- 📱 [Memorebble app for Android](https://github.com/memorebble/updater)

### Code and Development

- 🛠️ [Build it yourself](#build)
- 📖 [PebbleOS documentation](https://pebbleos.readthedocs.io/latest)
- ⌚ [Official PebbleOS](https://github.com/coredevices/PebbleOS)

### Support

- ✉️ [memorebble@gmail.com](mailto:memorebble@gmail.com)
- 🔒 [Report a security problem](SECURITY.md)

## What it adds

- **App cards:** one large card for each app, with its colour, icon and name.
- **Colour timeline:** the next event unfolds on a full page of colour.
- **Paper folds:** apps, the menu and the watchface fold into each other.
- **Themes:** pick Kickstarter or Classic 3.x, a menu size and an accent colour. The standard
  PebbleOS look is still there. All of it is in Settings, Themes.

## Install

> [!WARNING]
> This is unofficial firmware, only for the first hardware version (pvt) of the Pebble Time 2.
> Installing it is at your own risk. Never install it on another watch.

1. Keep the [official firmware file](https://github.com/coredevices/PebbleOS/releases) for your watch
   on your phone, so you can go back.
2. Get the file from [Releases](https://github.com/memorebble/memorebble-os/releases), or use the
   [Memorebble app](https://github.com/memorebble/updater) for Android.
3. Without that app: in the Pebble app, turn on **Show debug options** in Settings. Then tap your
   watch on the Devices tab, **Firmware Update Debug**, **Sideload FW**, and pick the file.

If the watch doesn't start, hold Back, Select and Up for about five seconds to open recovery. Then
install the official firmware from the Pebble app.

## Build

Set up your computer as in the
[PebbleOS guide](https://pebbleos.readthedocs.io/latest/getting_started/index.html), then:

    pbl configure --board obelix@pvt pebble/apps/normal
    pbl build

To try it without a watch, see the
[emulator guide](https://pebbleos.readthedocs.io/latest/development/emulation/emulator.html).

## Where things are

The changes to PebbleOS are one commit on top of it, so they are easy to compare. Most of them are
behind the `CLASSIC_UI` option:

- `pebble/apps/normal/system/launcher/default/cards.c`: the app cards
- `pebble/apps/normal/system/timeline/classic.c`: the timeline
- `pebble/apps/common/services/compositor/default/compositor_fold_transitions.c`: the folds
- `pebble/apps/normal/system/settings/themes.c`: the settings

## Release

Describe the changes in [release-notes.md](.github/release-notes.md). Then open **Actions**,
**Release**, **Run workflow**, and enter the next version. GitHub builds the firmware, checks it and
publishes it. The Memorebble app then offers it to everyone.

## Problems and ideas

Report problems with Memorebble to memorebble@gmail.com, not to the PebbleOS project.

## Licence

Memorebble has the same licences as PebbleOS, see [LICENSE](LICENSE). The one exception is
the clock on the Watchfaces card: it is original artwork of Pebble firmware 3.x, which the licence
may not cover. Pebble is a trademark of its owner.
