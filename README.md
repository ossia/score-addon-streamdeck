# score-addon-streamdeck

Elgato Stream Deck and Mirabox / Ajazz Stream Dock support for [ossia score](https://ossia.io): pages of keys with actions, feedbacks, scripts and remote widgets, addresses to map along the score, and key faces from a texture.

Documentation: [Stream Deck device](https://ossia.io/score-docs/devices/streamdeck-device.html) in the score manual.

## Remote widgets

Open **Edit the layout…** on the device. In **Page presets**, double-click a layout or select it and click **Add as new page**. Presets adapt to the deck and leave existing pages intact. In **Widgets**, drag a widget onto the top key of its column. Dropping onto another widget replaces the entire widget in one undo step. Drag a placed widget to move it, Ctrl-drag to copy it, or select it to change its settings.

**Test keys** turns the preview border green. Click keys to run their actions, scroll on dials to turn them, or right-click a key to edit it. You can still add pages, edit settings and drop widgets. Stop testing to move keys by dragging them.

Drag **Video tile** onto a key or **Video strip** onto a dial with an LCD. Each shows its part of the deck’s video input. Key and dial actions still work. **Remove video** restores the regular face. The **Video** page preset fills every display, and existing video pages open as individual tiles.

Use **Page presets → Save current page…** or right-click a page and choose **Save as page preset…**. Each saved page is a JSON file in `presets/StreamDeck/` in your score user library. **User:** entries add independent copies, keeping the original page name and key positions. On another deck, all keys, widgets and dials must fit. Images are referenced, not copied; page links and device addresses still refer to their original numbers and names.

Select a process in score to map its controls. **Pin process** keeps this deck on that process as you select other things. Press **Unpin** to follow the selection again. Slot 1 is the first control in the bank; reuse a slot to mirror a control. Bank buttons move by the highest assigned slot on the current page; channel buttons move one control. Vectors and string choices follow the scalar slots. Controls that rebuild the process's ports are excluded.

- **1 key:** press to increment or toggle. Double-click for the initial value, triple-click for the minimum.
- **2 keys:** + above, − below. Tap to step by 10% of a continuous range. Double-click + for the maximum or − for the minimum.
- **3 keys:** same, with the current value in the middle. Double-click the middle to restore the initial value.
- **Dial:** turn to adjust, press to toggle. Double- and triple-press work as on a single key.
- **Bangs** fire once on every press, even in rapid succession.

Integers and choices move one step per press or dial notch, even with fine or coarse controls. Time and grid controls stay in their current mode: adjust seconds, note divisions, bars or period multiples without switching units. Empty slots show their number in the layout editor but stay blank on the deck.

**Double-click interval** defaults to 125 ms. Change it in the device settings or layout editor to set the maximum gap between presses for double- and triple-clicks on this deck. Choose **System** (0) to follow the desktop setting.

**Hold to repeat:** a press acts immediately. Hold a numeric control (including a single key), device value, gain, pan, BPM, brightness, scroll, zoom or jog key for 300 ms to repeat every 75 ms. Choices, banks, channels, device entry pages, rewind and fast forward repeat after 400 ms, then every 200 ms. Release to stop. Repeats never count as extra clicks. Switches, bangs and tap tempo act once per press.

Search the palette by group or name. Select a placed widget to see its behavior and options. **Delete** requires a second press within two seconds by default; you can enable this guard on other action widgets. Decks saved in the former remote mode open with a remote page before their existing pages.

- **Controls:** fine and coarse steps, fixed percentages, choice cycling and independent X, Y and Z axes. Assign the axes of one vector to the same slot.
- **Device tree:** **Browse devices** opens folders and shows values. In **Device controls**, select a number and tap **Value −** or **Value +** to step, or hold to repeat. **Value +** toggles a switch or sends an impulse once per press. Opening or selecting an entry never writes a value.
- **Transport and timeline:** play, pause, stop, toggle, restart, seek, jog and dial scrub. Tap either jog key for 100 ms or hold to repeat. Remaining time and progress use the interval's nominal duration. Timecode uses the chosen integer frame rate.
- **Scenario and selection:** launch or stop an interval, fire a trigger, activate a state, step through states with messages in timeline order, or select a sibling process or parent interval.
- **Presets:** store and recall up to 16 process snapshots for this deck session, browse compatible library and built-in presets, randomize or reset controls. Select a **Morph** key to choose its source slot, destination slot and percentage. It blends matching continuous controls, not opaque plug-in state.
- **Mixer:** gain, pan, unity gain and peak level use the first audio outlet. Mute applies to the process.
- **Recording and tempo** (recording plug-in): record, arm, capture, record selected value ports as automation, or manually punch in and out during playback. BPM and tap tempo change interval speed without rewriting the tempo curve. Metronome toggles the playback click.
- **View and editing:** **Show selection** centers the selected process or opens the selected interval. **Fit view** shows all nodes or the whole displayed timeline. You can also zoom, scroll, switch views, save, copy, paste, duplicate, delete, undo and redo.
- **Deck:** open a named page, go home or back, hold a key for a temporary page, or adjust brightness.
- **Monitoring:** score's CPU use (100% per core), cumulative audio dropouts, a window's `/fps`, or device connections. Choose a device or leave it blank for the first window or the online device count.

## Building

Build it as part of score: clone it into `score/src/addons`. It needs score's HID support (`OSSIA_PROTOCOL_HID`) and a libossia checkout providing `ossia/protocols/hid/hid_device.hpp`.

With `SCORE_TESTING`, `score_addon_streamdeck_models` checks every model of the table in `StreamDeck/Model.cpp`. `score_addon_streamdeck_remote` checks widget layouts and control gestures.

## Adding a model

A model is an entry of the table in `StreamDeck/Model.cpp`: USB ids, key grid and image size, image transform, report size, and the key maps of Mirabox devices. If a deck shows its images rotated, or reports the wrong keys, its entry needs fixing.
