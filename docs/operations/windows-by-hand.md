# Windows by hand

Some things a player's PC does need a person or a second screen: the laptop sleeps, a screen is unplugged, a window is dragged across. No test does them. This is the list to go through on Windows, with the program that shows what the library answers. Go through it after a change to surfaces or to how a lost device is handled, on a PC that has what a row needs; no release waits for it.

## The program

`window_watch` (`test/window_watch.c`) is built with the tests on Windows, once for each driver:

```sh
cmake --preset windows-vulkan -DMAUL_RHI_SEAM=OFF
cmake --build --preset windows-vulkan --target window_watch
cmake --preset windows-d3d12 -DMAUL_RHI_SEAM=OFF -DMAUL_RHI_D3D12_AGILITY=
cmake --build --preset windows-d3d12 --target window_watch
```

It ends up as `out/<preset>/<configuration>/window_watch.exe`. Start it with a part of the card's name, such as `window_watch Radeon`. It opens a window whose color moves, and prints a line with the seconds since its start whenever something changes: the answer for the next image, the window's size with the answer to configuring it, the colors the screen shows, and a lost device. It also prints a wait of more than a tenth of a second for an image or for a frame to end, except one that ends in `mrhi_occluded`. Close the window to end it.

## Before you start

- **Save your work.** A driver with a fault can take the screens or the PC with it.
- **If a screen stays dark,** press Windows+Ctrl+Shift+B, which restarts the graphics driver. If that does not help, only the power button is left.
- **The window does not get smaller than 480 by 320.** On an integrated Radeon with AMD's driver 32.0.11024.2, some small sizes reset the card, with this library or without it.

## The list

Go through it once with each driver, in this order.

| Do this | Right is |
|---|---|
| Minimize the window, wait ten seconds, bring it back | `mrhi_occluded` while it is away, then `mrhi_success`; on Vulkan one `mrhi_suboptimal` may come first |
| Cover it with another window for an hour | It goes on, with `mrhi_success` or `mrhi_occluded`, and never with an error |
| Let the PC sleep for a minute and wake it | The color moves again within a few seconds; a lost device is opened again by itself |
| Lock the screen and unlock it | The same |
| Let the screen turn itself off and wake it | The same. `mrhi_occluded` while it is off is right, and so is going on |
| Unplug the screen the window is on, and plug it in again | The window moves to another screen and the color goes on |
| Drag the window to a screen with another scale | A line with the new size that ends in `mrhi_success` |
| Drag it to a screen that hangs on another card | It goes on, with no lost device |
| Drag it between a screen with HDR and one without | On Direct3D 12 a line that tells of the screen's colors each time, and the color goes on. Vulkan passes on what the card's driver lists, so there the line may be missing |

Three more change the PC itself. Do them only for the reason given.

| Do this | Only when | Right is |
|---|---|---|
| Turn HDR on and off in the Windows settings | You have a screen with HDR. It changes the whole desktop: put it back as it was | As in the row above |
| Watch the PC over remote desktop, and leave again | Remote desktop is in use on that PC already. Allowing it opens the PC to the network, and it locks the PC's own screen while it is used: know the account's password | It goes on; a lost device is opened again by itself |
| Update the card's driver while it runs, last of all | You want the update anyway. It replaces the driver for every program, may ask for a restart and may reset the card's settings. Write down the old version and have its installer at hand | On Direct3D 12 the device is lost and opened again on the same card. On Vulkan nobody knows yet whether the card is found again: write down what happens |

These are wrong in every row:

- The color stands while the window is in sight, and no line comes.
- Line after line of a wait of a second and more.
- `cannot go on` at the end, except after a driver's update that took longer than three minutes.
- An entry `LiveKernelEvent` in the Windows Application log at that time: the card was reset. Read the log before you try that row again.

Write what you saw in [#917](https://github.com/Rawframe-Project/maul-rhi/issues/917), with the card, its driver's version and the whole output.
