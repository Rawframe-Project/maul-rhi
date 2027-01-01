# Windows by hand

Some things a player's PC does need a person or a second screen: the laptop sleeps, a screen is unplugged, a window is dragged across. No test does them. This is the list to go through on Windows, with the program that shows what the library answers. Go through it after a change to surfaces or to how a lost device is handled, on a PC that has what a row needs; no release waits for it.

## The program

`window_watch` (`test/window_watch.c`) is built with the tests on Windows, with the Vulkan or the Direct3D 12 driver:

```sh
cmake --preset windows-vulkan
cmake --build --preset windows-vulkan --target window_watch
```

Start it with a part of the card's name, such as `window_watch Radeon`. It opens a window whose color moves, and prints a line with the seconds since its start whenever something changes: the answer for the next image, the window's size, the colors the screen shows, a wait of more than a tenth of a second, and a lost device. Close the window to end it.

Save your work first. A driver with a fault can take the screens or the PC with it. On an integrated Radeon with AMD's driver 32.0.11024.2, some small sizes reset the card, with this library or without it: do not drag the window's edges there.

## The list

Go through it once with each driver.

| Do this | Right is |
|---|---|
| Minimize the window, wait ten seconds, bring it back | `mrhi_occluded` while it is away, then `mrhi_success`; on Vulkan one `mrhi_suboptimal` may come first |
| Cover it with another window for an hour | It goes on, with `mrhi_success` or `mrhi_occluded`, and never with an error |
| Let the PC sleep for a minute and wake it | The color moves again within a few seconds; a lost device is opened again by itself |
| Lock the screen and unlock it | The same |
| Let the screen turn itself off and wake it | The same. `mrhi_occluded` while it is off is right, and so is going on |
| Unplug the screen the window is on, and plug it in again | The window moves to another screen and the color goes on |
| Drag the window to a screen with another scale | One line with the new size, then `mrhi_success` |
| Drag it to a screen that hangs on another card | It goes on, with no lost device |
| Turn HDR on and off in the Windows settings, and drag it between a screen with HDR and one without | One line that tells of the screen's colors each time, then `mrhi_success` |
| Watch the PC over remote desktop, and leave again | It goes on; a lost device is opened again by itself |
| Update the card's driver while it runs | The device is lost and opened again on the same card |

These are wrong, whatever was done:

- The color stands while the window is in sight, and no line comes.
- One wait after another of a second and more.
- `cannot go on` at the end.
- An entry `LiveKernelEvent` in the Windows Application log at that time: the card was reset. Read the log before you try that row again.

Write what you saw in [#917](https://github.com/Rawframe-Project/maul-rhi/issues/917), with the card, its driver's version and the whole output.
