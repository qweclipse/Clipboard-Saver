# Changelog

## 1.3.3

- Scoped Settings scrolling to the content area and made child control repainting explicit after each layout batch.
- Fixed overlapping Settings and wizard controls at different dimensions and DPI values.
- Stabilized hover and pressed states on buttons and presets. Added a themed keyboard focus outline with the system outline retained in high contrast.
- Buffered collapsed combo boxes and preset/checkbox rendering.

## 1.3.2

- Added a Windows clipboard history indicator to the main window, compact window and first-run setup. The Enable button opens Windows Settings.
- Clipboard Saver updates the indicator when Windows reports a change. When history is unavailable, the app shows the current clipboard item and supports preview and export.
- Windows clipboard history is configured in Windows Settings. This release does not change the system preference.

## 1.3.1

- Installed updates confirm both versions, finish pending exports and save settings before closing. Inno Setup starts the verified new version and the Updates page reports success. If setup ends early after shutdown, it reopens the previous version when it is still installed.
- Settings includes a Maintenance page for clearing thumbnails and stale temporary files, restoring default preferences and choosing an uninstall mode. Complete uninstall removes known profile files and journals after explicit confirmation. Both modes keep saved PNG and TXT files.

## 1.3.0

- Capture clipboard snapshots separately from file export so an item already acquired survives subsequent copies. Retry temporarily unavailable data, honor Windows privacy markers and bound the save queue.
- Configure shortcuts, automatic export and appearance in the first-run setup. New profiles use the system theme and start with notifications off.
- Keep existing configuration on installer upgrades. Add opt-in `/AUTOSTART=1` for silent first installs.
- Reuse verified update packages or download a separate copy. Revalidate the package before an explicit installer launch or opening the portable ZIP.

## 1.2.3

- Paste the same clipboard-history item repeatedly. The original window receives the standard paste shortcut at its current input focus.
- Prepare compact history before showing it and prioritize visible thumbnails.
- Draw themed buttons in one pass while opening, moving or resizing windows.
- Open hover previews over an image thumbnail or text icon. Image previews include Reset zoom.
- Handle the standalone Win gesture when optional Win+V replacement consumes a shortcut.

## 1.2.2

- Batched window layout and buffered painting reduce redundant redraws during resizing.
- Compact history has an icon-only refresh button, wider search and separate favorite and menu hit areas.
- Themed scrollbars support dragging and keyboard navigation in history, settings and text previews.
- Hotkey recording supports cancellation, conflict checks, defaults and disabling optional shortcuts.
- The filename builder accepts plain Unicode names, offers token completion and previews both PNG and TXT. Sequential names stay unique across restarts.

## 1.2.1

- Compact history restores the original input target and can paste the selected item.
- Independent click actions for the main and compact windows, with migration of a disabled click-copy preference.
- The compact window remembers DPI-independent dimensions and offers placement, size lock and reset.
- Resizing invalidates newly laid-out controls and the complete card surface.
- Official GitHub Releases channel and MIT licensing for project sources.

## 1.2.0

- Image and text previews, with image zoom and pan, text selection, and configurable hover behavior.
- Pixel scrolling in the main and compact windows with system animation preferences.
- Lucide icons and a themed tray menu with a single mode switch.
- Per-user installer, portable package, and optional GitHub Releases update checks.
- Versioned settings with migration from previous versions.

[Detailed change history in Russian](docs/CHANGELOG.md)
