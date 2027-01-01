# Changelog

All notable changes to this project are recorded here, grouped as
Added, Changed, Fixed, Removed and Security. The project uses
[Semantic Versioning](https://semver.org/). Before 1.0.0, any release
may change the API, the ABI and every data format.

## [0.54.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.53.1...v0.54.0) (2027-01-01)


### Added

* **device:** tell a program what it still holds ([#943](https://github.com/Rawframe-Project/maul-rhi/issues/943)) ([434ba89](https://github.com/Rawframe-Project/maul-rhi/commit/434ba89ec4c5db1103f910ecd7ef045cc45bdd40)), refs [#942](https://github.com/Rawframe-Project/maul-rhi/issues/942)

## [0.53.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.53.0...v0.53.1) (2027-01-01)

The graphics card spends less time on targets that a frame declares, and memory that a game took
while loading is given back sooner. Nothing in your program or your cooked containers has to
change.

### Fixed

* **On Vulkan a program no longer waits forever after its driver crashed**
  ([#923](https://github.com/Rawframe-Project/maul-rhi/issues/923)). When Vulkan reported the
  loss to a wait for a frame or to a present, the library did not pass it on: the wait returned
  `mrhi_timeout` at once, and no notification came. Now the wait ends and the next notification
  or submission tells of the loss, as on Direct3D 12 and Metal.
* **On Metal a glance at a wall no longer has a whole frame's textures made again**
  ([#940](https://github.com/Rawframe-Project/maul-rhi/issues/940)). Since 0.52.1, a small frame
  that came 30 seconds after the largest one, as of a wall, a menu or a loading screen, could
  make the library let go of what your large frames use. The next large frame then made it all
  again. Now it stays as long as it was used in the last 30 seconds.

### Changed

* **On Vulkan the card draws into a frame's targets faster with AMD's Windows driver**
  ([#934](https://github.com/Rawframe-Project/maul-rhi/issues/934)). Each was made for all queues
  of the card at once, which a driver may answer by not compressing it. One that a frame uses on
  a single queue is now made for that queue.
  * A frame like a game's, with 15 targets, took an integrated Radeon 0.41 ms and not 0.95. At 60
    pictures a second, where the card runs slower to save power, it was 1.02 ms and not 1.59.
  * We have not timed it on another card or on Linux. Your frames gain by how much of their time
    goes into such targets.
  * Textures you make yourself with `mrhiCreateTexture` are as before.
* **On Direct3D 12 a target that is cleared whole starts once and not twice**
  ([#930](https://github.com/Rawframe-Project/maul-rhi/issues/930)). The same frame took the
  Radeon 0.46 to 0.47 ms and not 0.55 to 0.57. It counts where the first pass clears every mip and
  layer, and the stencil where the format has one.
* **Memory that a game took while loading is given back after a second and not after 30**, on
  Direct3D 12 and Vulkan ([#899](https://github.com/Rawframe-Project/maul-rhi/issues/899)). Once
  your frames have stopped growing for a second, memory of over twice what they need becomes one
  block of their size.
  * In a game on an RTX 5080 with Direct3D 12, all frames in flight together held 922 MiB on
    average and not 1,064 in one ride, and 671 and not 701 in another. At 3840 by 2160 a steady
    ride held the same 1,398 MiB as before. The time of a picture did not change beyond the
    scatter.
  * While it moves, which takes a second or two after loading, each frame in flight in turn holds
    its new block beside the old ones: some 465 MB more at 3840 by 2160. Making that block takes
    about 3 ms for 220 MB, once for each.
  * A view turned to a wall or a menu still keeps everything for 30 seconds.

## [0.53.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.52.1...v0.53.0) (2027-01-01)

A frame costs the processor less, and the library tells you when memory ran out, when a window
shows nothing, and how much memory your frames hold. Build your program again with the new
header; your cooked containers stay as they are.

### ⚠ BREAKING CHANGES

* **`textureBlockBytes` and `textureUsedBytes` of `mrhiDeviceMemory` mean the memory for
  textures alone again**, as in 0.52.0
  ([#902](https://github.com/Rawframe-Project/maul-rhi/issues/902)). In 0.52.1 they also
  counted what frames declare.
  * If you want both, add the two new members, `frameBlockBytes` and `frameUsedBytes`.
  * If you raised a limit of your own for 0.52.1, set it back.
  * The struct is larger, so a program built with the old header has to be built again.
* **Memory that runs out has a result of its own, `mrhi_errorMemory`**
  ([#912](https://github.com/Rawframe-Project/maul-rhi/issues/912)). It was
  `mrhi_errorCapacity`, like a full limit, or for a pipeline on Direct3D 12
  `mrhi_errorPlatform`, like a refused shader.
  * If your program compares with `mrhi_errorCapacity` to learn that memory ran out, as after
    `mrhiDevice_ReserveMemory`, compare with `mrhi_errorMemory` instead.
  * What is refused for another reason is now `mrhi_errorPlatform` where it was
    `mrhi_errorCapacity`: a buffer, texture, query set, frame or device on Direct3D 12, and a
    view, sampler or timestamp query set on Metal.
  * Metal's pipelines and browsers do not say why something failed, so there nothing changes
    for those.
  * The [devices page](docs/user/devices.md#when-something-is-not-made) says what helps for
    each result, and what you can tell a player.
* **A window without area is now `mrhi_occluded` everywhere, and an acquire waits a second at
  most** ([#915](https://github.com/Rawframe-Project/maul-rhi/issues/915)). A minimized window on
  Vulkan, and a window of size 0 on Vulkan and Direct3D 12, used to give images nobody saw. On
  Vulkan an acquire could wait without end for a screen that is off.
  * If your loop waits for nothing but the screen, let it rest some milliseconds on
    `mrhi_occluded`, or it runs as fast as the processor lets it. Do not wait for an event of
    the window alone: after a second without an image, none need come.
  * On Metal a layer without area is occluded too
    ([#920](https://github.com/Rawframe-Project/maul-rhi/issues/920)). A view has no area before
    its first layout, as with Auto Layout or SwiftUI: if your program does not draw in a loop,
    draw again once the view is laid out. If you draw to a layer outside any window, set its
    bounds too.
  * A window that is only hidden still gives images, so you can draw before you show it. The
    guide used to say otherwise.
* **A driver of your own has to be built again.** The driver interface is version 36, and the
  library refuses a driver built for an older one. The driver may leave everything new unset:
  `frameBlockBytes` and `frameUsedBytes` stay 0, and without `mapsUploads` the library keeps
  uploads in its own memory, as before. The library now asks for the memory of a declared
  texture once for each different texture, so your answer must depend on the texture's
  definition alone.

### Added

* **How much memory frames hold**: `frameBlockBytes` of `mrhiDeviceMemory` has the blocks for
  what frames declare, of every frame in flight, and `frameUsedBytes` what the last frame of
  each needed. Metal and WebGPU have no such blocks and report 0.

### Changed

* **A frame takes the processor less time**, on every driver. We timed a frame like a game's,
  with 1,179 draws in 22 passes, from declaring it to its end, on Windows. The graphics card's
  own time stays as it was, and we have not timed it on a Mac.

  | Processor time a frame, in µs | 60 frames a second | Draws' tables much alike, no pause |
  |---|---|---|
  | Integrated Radeon, Direct3D 12 | 764 → 589 | 539 → 393 |
  | Integrated Radeon, Vulkan | 706 → 589 | 500 → 392 |
  | RTX 5080, Direct3D 12 | 733 → 683 | 512 → 417 |
  | RTX 5080, Vulkan | 761 → 667 | 549 → 417 |

  * Compiling a frame no longer asks the driver again what a texture takes that an earlier
    frame declared too ([#907](https://github.com/Rawframe-Project/maul-rhi/issues/907)), and
    no longer looks for parts of a texture that is used whole
    ([#910](https://github.com/Rawframe-Project/maul-rhi/issues/910)).
  * A table that differs from the last by a few bindings has only those checked. The more
    your tables have in common, the more you gain
    ([#908](https://github.com/Rawframe-Project/maul-rhi/issues/908)).
  * Drawing again with the same pipeline, tables and buffers checks them once
    ([#906](https://github.com/Rawframe-Project/maul-rhi/issues/906)).
* **Uploads are written once, straight into memory the card reads**, on Direct3D 12, Vulkan
  and Metal ([#909](https://github.com/Rawframe-Project/maul-rhi/issues/909)). They used to
  be copied twice.
  * The library sets `frameUploadBytes` less memory aside for each frame in flight: with 16 MB
    and three frames, that is 48 MB.
  * It saves about 13 µs for each megabyte a frame uploads, measured on an integrated Radeon.

### Fixed

* **Frames that ask for different kinds of memory in turn no longer make all their textures
  again each time**, on Vulkan ([#898](https://github.com/Rawframe-Project/maul-rhi/issues/898)).
  We know of no card on which a game met this.
* **A Direct3D 12 frame that finds no memory for its command lists is refused alone**
  ([#912](https://github.com/Rawframe-Project/maul-rhi/issues/912)). The device used to be
  told as lost, so your program opened everything again just when memory was short.
* **A graphics card is found again after its driver was updated while your program ran**, on
  Direct3D 12 ([#916](https://github.com/Rawframe-Project/maul-rhi/issues/916)). A new search
  found only the software adapter until the program was started again. The card may come back
  as another adapter, so search again when the old one does not open.
* **A Direct3D 12 driver that cannot say what a declared texture takes fails the compile**
  with `mrhi_errorPlatform`. The frame used to fail later, when it was submitted.

## [0.52.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.52.0...v0.52.1) (2026-12-29)

A game no longer stutters while its frames need a little more memory each time. Nothing in
your program or your cooked containers has to change.

### Fixed

* **A frame that grows no longer makes all its textures again**, on Direct3D 12 and Vulkan
  ([#896](https://github.com/Rawframe-Project/maul-rhi/issues/896)). The library keeps the
  textures and buffers a frame declares for the frames after it. When a frame needed even a
  little more memory than any before, it used to throw all of them away. It now adds a block
  of memory for what does not fit and leaves the rest where it is.
  * In a game on an RTX 5080 at 1920 by 1080, with Direct3D 12, 16 to 52 pictures of a ride
    of 13 seconds took over 16 ms before, and 3 to 8 do now. A second view of the game, which
    seldom grew, is as before. We have not timed it on Vulkan or on another card.
  * Once in a while a frame still pays for a large new block: 6 ms at the most in these
    rides, three times in each.
  * Everything is still made again at once in two cases: where the card has no memory for a
    further block, and where a frame grows to more than twice its size within a second or
    so, as while a level loads.
* **Looking away and back makes nothing again**, on Direct3D 12, Vulkan and Metal. What a
  frame declared was let go after 8 frames without use, and now stays for 30 seconds.
* **A removed Direct3D 12 device is reported as lost, not as out of memory**
  ([#891](https://github.com/Rawframe-Project/maul-rhi/issues/891)). A program that made a
  buffer, a texture, a query set or a pipeline, or reserved memory, right after the device
  was removed, got `mrhi_errorCapacity` or `mrhi_errorPlatform`. It now gets
  `mrhi_errorDeviceLost`, and the loss report names the reason.

### Changed

* **Frames can hold more memory than they need.** On Direct3D 12 and Vulkan, each frame in
  flight has memory of its own, which can be a little over twice what its frames need, and
  for a few frames two and a half times. This is for each: with three frames in flight, a
  program whose frames need 200 MB can hold some 1.2 GB for them, and 1.5 GB for a moment.
  Memory that no frame used for 30 seconds is given back, also after a change to a smaller
  resolution.
* **`mrhiDevice_GetMemory` counts this memory for the first time**: the blocks in
  `textureBlockBytes`, and what the last frames needed in `textureUsedBytes`. Both numbers
  are larger than before in the same program; in the game above the first went from 201 to
  893 MB, most of which was there before and not shown. If your program compares them with a
  limit of its own, look at that limit again.

## [0.52.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.51.3...v0.52.0) (2026-12-29)

Every shader container has to be cooked again. In return the library now refuses, on every
driver, a shader that a browser would refuse for the way it samples a texture. And a shader
can have free float math on Direct3D 12, if it asks for it.

### ⚠ BREAKING CHANGES

* **Containers cooked before this release are refused** with `mrhi_errorVersion`, those of
  exact and of free math alike. Cook them all again with this release's tools:
  * the containers your program ships;
  * the ones a game keeps for its own materials;
  * any cache of cooked containers on a player's disk. Put the release of Maul RHI that
    cooked into the cache's key, so that this happens by itself.

  With `budgets.diagnostics` above 0, the device records the new
  `mrhi_diagnosticShaderContainerVersion`, whose text says which release's tools to use.
* **If you write containers with a cook of your own:** the format is version 6. Name every
  texture an entry reads through a sampler, in section 17
  ([the format's page](https://github.com/Rawframe-Project/maul-rhi/blob/v0.52.0/docs/user/shader-container-format.md#sampled-pairs)).
  The library cannot see a pair you leave out.
* **Our cook refuses one mistake more:** a comparison sampler on a texture whose sample type
  is not `depth`.

### Added

* **A shader that samples a texture wrongly is refused everywhere**
  ([#745](https://github.com/Rawframe-Project/maul-rhi/issues/745)). WebGPU lets a filtering
  sampler read only textures of the sample type `float`. Our cook has checked that since
  0.43.0, but a container from another cook could break the rule, draw on every native
  driver and fail in a browser. `mrhiCreateShader` now answers `mrhi_errorFormat`. Make the
  sampler non-filtering, or load the texture without one.
* **Free float math on Direct3D 12**
  ([#883](https://github.com/Rawframe-Project/maul-rhi/issues/883)). Put
  `"d3d12_math": "free"` into a container's reflection, and its DXIL is compiled without
  DXC's `-Gis`. It is off unless you ask, and apart from `"math"`, which stays Metal's.
  * In one view of a game at 3840 by 2160 on an RTX 5080, a picture took 5.22 ms with all
    programs free and 5.47 ms with exact math: 4.4 % less, give or take 1.5. We have no
    time from another card.
  * Free a container only after you compared its pictures, exact and free, on a card of
    each maker. On an RTX 5080 it brought out a fault in NVIDIA's compiler, in one line of
    an engine's shadows.
  * [The guide](https://github.com/Rawframe-Project/maul-rhi/blob/v0.52.0/docs/user/shaders.md#float-math-exact-or-free)
    says what may change, how to test for a NaN, and how to find the line when a picture
    goes wrong. The new `tools/dxil_marks.py` helps with that on Windows.

### If your build runs the cook's tools itself

* Free DXIL is written as `NAME.free.dxil`, exact DXIL as `NAME.dxil` as before.
* `mrhi_container.py --tools` prints one line more, `tool dxc flags of free math`.

### For drivers built outside the tree

* The driver interface is version 35, for the new diagnostic code. Nothing else changes for a
  driver, but it has to be built against this release.
* The conformance suite has no new case, but `binding.free_math` asks for more of a Metal or
  Direct3D 12 driver. It now also runs a container of exact math, which has to find a NaN and
  an infinity and keep the order of a sum.

## [0.51.3](https://github.com/Rawframe-Project/maul-rhi/compare/v0.51.2...v0.51.3) (2026-12-28)

One mend for Metal. No function changes and nothing has to be cooked again, so a program
only needs to link this release.

### Fixed

* **Metal: a timed pass no longer loses its end time**
  ([#824](https://github.com/Rawframe-Project/maul-rhi/issues/824)). When one frame timed
  its passes and did not resolve the queries, and the next frame used the same queries
  again, a late time of the first frame could land over the second one's. The second frame
  then reported a wrong duration. We found this by reading the code; no program has reported
  it.

### Changed on Metal

* **A timed pass may start a little later.** After a frame that timed its passes without
  resolving them, the next timed pass waits until that work is complete, by way of the
  processor. That took about 185 microseconds more on an M5 Pro. A program that resolves its
  queries in every frame waits no longer than before, and one that times nothing is not
  touched.

## [0.51.2](https://github.com/Rawframe-Project/maul-rhi/compare/v0.51.1...v0.51.2) (2026-12-28)

One mend for Direct3D 12, and the credit that Matt Conte's TLSF was missing. No function
changes, so a program only needs to link this release. Two things to look at: the license
text below, and a program that holds the Direct3D 12 queue with a fence of its own.

### If you ship Maul RHI, any release of it

* **Pass on one more license text.** The allocator of GPU memory on Vulkan and Direct3D 12
  follows Matt Conte's TLSF, which is under the BSD 3-Clause license. We did not say so
  ([#881](https://github.com/Rawframe-Project/maul-rhi/issues/881)). That license asks for
  its text to go along with programs too, and it is missing from every release before this
  one. The text is in `LICENSES/BSD-3-Clause-tlsf.txt`, and fits the earlier releases as
  well.
* An installed package now has our license and those of the outside code in
  `share/licenses/maul-rhi/`. If you pass on the source, `LICENSES/` also has the texts for
  the table of SPIR-V instructions (Khronos, MIT) and for the tests translated from the
  WebGPU CTS (BSD 3-Clause).

### Fixed

* **Direct3D 12: a device no longer asks for several times the descriptors its frames
  need** ([#870](https://github.com/Rawframe-Project/maul-rhi/issues/870)). It took a heap
  of views and one of samplers for every frame in flight, and where a graphics card's driver
  allows fewer in all, no device opened. It now takes one of each kind for all frames, and
  fewer where the driver refuses. No limit is lower than before.

### Changed on Direct3D 12

* **`mrhiDevice_SubmitFrame` may wait for earlier frames.** With the default budgets that
  is rare: it takes frames in flight with more different tables of samplers than there is
  room for.
* **A program that holds the queue with a fence of its own must signal it before its next
  submission,** or from another thread. If it signals only after that submission, on the
  same thread, the submission can now wait for ever.

### For drivers built outside the tree

* The conformance suite has one case more to pass, `binding.sampler_tables_turn`: frames
  submitted while earlier ones still run, each with tables of samplers of its own. The
  driver interface stays at version 34.

## [0.51.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.51.0...v0.51.1) (2026-12-27)

Four mends for frames that are refused, for waits, and for queries. Every release so far
has these faults. Nothing in the interface changes, so a program only needs to link this
release.

### Fixed

* **Direct3D 12: a wait could end before the frame had.** After a
  `mrhiRequest_WaitFrame` or `mrhiDevice_WaitNotification` that ran out of time, the end of
  a device, or a surface configured again or unconfigured, could release what the graphics
  card still used: a lost device or a crash, now and then.
* **Direct3D 12: a frame too large for the driver inside a query lost the device.** A frame
  that ran out of something, such as one with more than 2,048 samplers, while an occlusion
  or pipeline statistics query was open got `mrhi_errorDeviceLost`, and no later frame ran.
  It now gets `mrhi_errorCapacity` with a diagnostic that names what ran out, and the next
  frame runs.
* **Direct3D 12: queries of a refused frame counted as written in the next.** That frame,
  resolving such a query before it writes it, got a result from another frame. It reads
  zeros now, as the contract says.
* **Web: a frame that resolved queries it had not written did not run,** when the buffer
  was declared in the frame and nothing copied to it. The browser logged "usage doesn't
  include BufferUsage::CopyDst".

### For drivers built outside the tree

* The conformance suite has one case more to pass, `api.queries_dropped`: a frame that
  resolves two timestamps before it writes them reads zeros, also right after a refused
  frame. `api.queries` now resolves into a declared buffer too. The driver interface stays
  at version 34.

## [0.51.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.50.1...v0.51.0) (2026-12-27)

A program can now tell its player why the graphics card is not used: which cards a search
left out, whether the card's driver runs indirect work, and what was refused when a
device did not open.

**Build your program again with this release:** `mrhiAdapterInfo` and `mrhiTestAdapter`
have grown.

### Added

* **Cards a search left out.** `mrhiInstance_GetLeftOutAdapters` lists the adapters the
  last search found but cannot use, at most 8, each with its name, the version of its
  driver, a reason a program can decide by (the system did not open it, API version,
  shader model, a feature, a format, a limit) and the system's own answer where there is
  one. Until now such a card was left out without a word, and the program ran on the
  software adapter at a picture or two a second. Pass over entries whose `info.kind` is
  `mrhi_adapterSoftware` when you name a card to the player.
* **`driverVersion` in `mrhiAdapterInfo`,** the version of the card's driver as the
  system writes it, such as `32.0.16.1088`. It is empty on Metal and on the web.
* **Asking before the first frame.** `mrhiDevice_PrepareIndirect` makes the small programs
  the library needs on Direct3D 12 for indirect dispatches, and for indirect draws whose
  vertex shader reads the vertex or instance number. It answers `mrhi_errorUnsupported`
  where the card's driver refuses one. Call it once the device is ready, while the program
  loads: it may take a tenth of a second and more at the first start on a computer. On the
  other systems it succeeds at once. Without the call everything stays as it was: a frame
  that needs a refused program is refused with `mrhi_diagnosticSubmitKernel`.
* **Why a device did not open.** `mrhiInstance_GetDeviceRefusal` tells which part of the
  last device was refused, how much of it was asked for, and the system's answer. Write
  all of it into your log. Smaller budgets may help where it was descriptors or memory,
  and nowhere else: where it was a program of the library's, the card needs a newer
  driver. Metal tells only the part, and the size of a buffer.
* **The test driver** can do all of this on request, so you can test what your program
  tells its player: `leftOut`, `leftOutResult`, `refuseDispatches`, `refuseDraws` and
  `deviceRefusal` in `mrhiTestAdapter`.

### Changed

* **Drivers built outside the tree:** the driver interface is version 34. `getAdapters`
  has a table to write left out adapters to, `createDevice` a record of what was refused,
  and the device's table a new entry, `prepareIndirect`. A driver without that entry has
  its devices refused; one that needs nothing for indirect work returns `mrhi_success`.

Shader containers stay as they are: nothing has to be cooked again.

**Not tried:** a card below Direct3D's feature level 12_0, and a Vulkan driver older than
1.3. None was at hand.

([#864](https://github.com/Rawframe-Project/maul-rhi/issues/864)) ([9fd45cb](https://github.com/Rawframe-Project/maul-rhi/commit/9fd45cbfcc9f768ca980e18769a9083a16cd1b95)),
([#866](https://github.com/Rawframe-Project/maul-rhi/issues/866)) ([4c1de24](https://github.com/Rawframe-Project/maul-rhi/commit/4c1de245efbccbe194852cbeb2833ac0620e8256)),
([#867](https://github.com/Rawframe-Project/maul-rhi/issues/867)) ([4deb9e8](https://github.com/Rawframe-Project/maul-rhi/commit/4deb9e834343b5aa75ab004313d8972a582982b0)), closes [#862](https://github.com/Rawframe-Project/maul-rhi/issues/862)

## [0.50.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.50.0...v0.50.1) (2026-12-27)

On Direct3D 12 a device now opens where the graphics card's driver refuses one of the
library's own small programs.

The library has two: one checks the counts of indirect dispatches, the other writes the
arguments of indirect draws whose vertex shader reads the vertex or instance number. A
GeForce RTX 2060 with driver 610.88 refused the first, and `mrhiCreateDevice` answered
`mrhi_errorCapacity` there at every budget. The new release has not been tried on that
card.

### Added

* `mrhi_diagnosticSubmitKernel`: a frame was refused because the graphics card's driver
  does not make one of these programs.

### Changed

* **Drivers built outside the tree:** the driver interface is version 33. Build such a
  driver again with this release.
* **The two programs are made with the first pipeline that may need each,** and no longer
  while the device opens: the first compute pipeline, and the first graphics pipeline
  whose vertex shader reads the vertex or instance number. That pipeline takes longer
  instead, once for a device. On a GeForce RTX 5080 one program took 16 to 143 ms at the
  first start on a computer, and 1 to 2 ms at later ones. Make these pipelines while the
  program loads. With `mrhi_buildByProgram` the time falls on the thread that builds the
  pipeline, and never on its creation.

### Fixed

* **A refused program no longer costs the device.** The device and its pipelines are made,
  and only a frame that needs the refused program is refused, with `mrhi_errorCapacity`
  and the new diagnostic. It is refused each time on that device, so do not submit it
  again: run without those indirect passes, or ask the player for a newer driver. A
  device made anew asks for the program again.
* **The check of indirect dispatches has no integer division any more,** which may be what
  that driver refused. It gives the same results in the same time.

Shader containers stay as they are: nothing has to be cooked again.

([#861](https://github.com/Rawframe-Project/maul-rhi/issues/861)) ([d71674e](https://github.com/Rawframe-Project/maul-rhi/commit/d71674e3bf26bc028c8118bbdd8e35dd6063a8c4)), refs [#860](https://github.com/Rawframe-Project/maul-rhi/issues/860)

## [0.50.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.49.1...v0.50.0) (2026-12-26)

On a Mac, shaders that only draw can take a third to a half less of a picture's time: a
container can now say that its float math need not be exact. Containers that do not say
so keep their bytes and are computed as before, but for positions marked `invariant` on
Metal (below).

**Free float math.** `"math": "free"` in a container's reflection lets a driver regroup
and fuse its float math and use faster functions. On Metal, with macOS 15 or iOS 18 and
later, a game's scene at 1080p on an M5 Pro went from 23.4 to 14.2 ms a picture in open
country, and from 43.9 to 21.4 in a tunnel. Its still pictures differ by more than 2 of
255 in at most 33 of 2 million pixels.

- **Exact stays the default.** Leave it for kernels whose results have to match a
  reference or another card, and put those in containers of their own.
- **Positions marked `invariant` stay the same between two pipelines** that compute them
  by the same terms, when both are of the same math. Mark them where one pass tests for
  the depth another wrote, and free the programs of both passes or of neither.
- **NaN and infinity stay on Metal,** so a shader may still look for them.
- **Elsewhere nothing is gained yet.** Direct3D 12, Vulkan and the web run the same code
  as for an exact container. On Direct3D 12 the compiler's freer mode can drop a shader's
  test for NaN, so the cook leaves it off. Older Apple systems and Macs with another GPU
  than Apple's compile a free container as exact, but may still fuse a multiply and an
  add in it, so its bits can differ from those of an exact one there too.
- **A metallib** you bring for a free container needs other compiler flags. The guide to
  shaders gives them, with the rest of what free math may change.

**Invariant positions on Metal.** The mark counts in exact containers too now: the driver
compiles them with `preserveInvariance`, without which Metal may ignore it. So marked
positions can move in their last bits. In a game's still pictures no pixel changed by more
than 1 of 255, and the time stayed the same. A metallib of your own with marked positions
needs the flag `-fpreserve-invariance`, exact or free.

**`tools/mrhi_inline.py --drop-loop-counters` gains more.** With it the tool also joins
the blocks that the inlining leaves in a row. A cloth kernel of 65,536 particles on a
GeForce RTX 5080 took 4.6 ms with the counters out alone and takes 2.6 to 2.8 now. That
is one kernel on one card, so measure yours.

**What has to be cooked again.** Nothing. Containers of version 4 load as before. A free
container is of version 5, and a library before this release refuses it with
`mrhi_errorVersion`: update the library first, then cook.

**Tools that read containers** and expect version 4, or Metal source that opens with
`#pragma clang fp contract(off)`, have to know the free ones, which have neither.

**Drivers built outside the tree** need to be built again: the SPI is version 32, and one
built for 31 is refused with `mrhi_errorVersion` until then. A parsed container has a new
field, `freeMath`; a driver that ignores it is still right, and only gains nothing. There
is one conformance case more to pass, `binding.free_math`.

### Added

* **shader:** a container can free its float math, and Metal keeps positions marked invariant
  ([#857](https://github.com/Rawframe-Project/maul-rhi/issues/857)) ([d08f19d](https://github.com/Rawframe-Project/maul-rhi/commit/d08f19d778bda1c384ff709f02ee91f58d8e90b4)), refs [#856](https://github.com/Rawframe-Project/maul-rhi/issues/856)

### Changed

* **tools:** `mrhi_inline.py --drop-loop-counters` also merges the blocks that inlining leaves in a row
  ([#851](https://github.com/Rawframe-Project/maul-rhi/issues/851)) ([9e20ac7](https://github.com/Rawframe-Project/maul-rhi/commit/9e20ac7247599e6654a3ca8457ce8ee8ae19ebe3)), refs [#837](https://github.com/Rawframe-Project/maul-rhi/issues/837)

## [0.49.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.49.0...v0.49.1) (2026-12-26)

Times that a program reads from the GPU are right on AMD cards with Vulkan now, and
small async compute passes no longer hold up pictures on Metal. The API does not
change.

**Times and query results on AMD, with Vulkan on Windows.** A pass that read a buffer
right after `mrhiPass_ResolveQueries` had written it could get the bytes from before:
an earlier frame's times, or other data of the program. Programs that resolve and read
their passes' times in the same frame were hit in most frames on an integrated Radeon
with driver 24.10.24. So distrust times taken that way. Direct3D 12 on that card, and an
RTX 5080 with either API, gave right ones.

**Async compute on Metal.** Such a pass waited at each picture's start for all of the
picture before. Now it waits only for work that shares something with it: what wrote
a resource it reads, or used one it writes. A picture that begins with a small async
compute pass took 4.34 ms on an M5 Pro before and takes 3.99 now, as long as without
that pass. On Direct3D 12 and Vulkan it still waits for the whole picture before, and
costs 0.1 to 0.25 ms more there than in the graphics class. The guide to frames has the
numbers and says when to use which.

**`tools/mrhi_inline.py`.** Its output held a module's workgroup variables twice where
only some of the entry points were named, and most of the copies were unused. Vulkan
counts them all, so a kernel with much workgroup memory could go over the device's
limit. The unused ones are left out now. Cook again to get it.

**Drivers built outside the tree** have one conformance case more to pass,
`api.resolve_read`: a pass that reads what the pass before it resolved gets the queries'
values. The SPI stays at version 31.

**What has to be built again.** Only the library. No header, container or SPI version
changes, so programs, containers and drivers made for 0.49.0 go on as they are.

### Fixed

* **vulkan:** on AMD a read waits for the query resolve before it
  ([#854](https://github.com/Rawframe-Project/maul-rhi/issues/854)) ([0ef16ea](https://github.com/Rawframe-Project/maul-rhi/commit/0ef16eaaa9c931c1f26756c516a6dbe217703c8c)), closes [#853](https://github.com/Rawframe-Project/maul-rhi/issues/853)
* **tools:** `mrhi_inline.py` leaves out the workgroup variables that inlining makes spare
  ([#850](https://github.com/Rawframe-Project/maul-rhi/issues/850)) ([dde7358](https://github.com/Rawframe-Project/maul-rhi/commit/dde7358b016d8cbe09052632fe0c03db819f050d)), closes [#849](https://github.com/Rawframe-Project/maul-rhi/issues/849), refs [#846](https://github.com/Rawframe-Project/maul-rhi/issues/846)

### Changed

* **metal:** an async compute pass waits only for what it shares with the frames before
  ([#840](https://github.com/Rawframe-Project/maul-rhi/issues/840)) ([b6096b1](https://github.com/Rawframe-Project/maul-rhi/commit/b6096b110817916061cf9fcc11c6a634ce21cfa8)), refs [#827](https://github.com/Rawframe-Project/maul-rhi/issues/827)

## [0.49.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.48.0...v0.49.0) (2026-12-26)

Large compute kernels can run much faster on Vulkan with two new steps for a
shader cook, and on Metal pictures come more evenly. The API does not change.

**Kernels of many small functions, on Vulkan.** Compilers to SPIR-V leave a
shader's functions as calls, naga and glslang among them, and a Vulkan driver may
run them so. NVIDIA's does. `tools/mrhi_inline.py --entry NAME SPIRV OUTPUT` puts
the calls of the entry points you name in their place. Hand its output to
`tools/mrhi_container.py` as the SPIR-V. Measured on a GeForce RTX 5080 by a
library whose kernels are written in WGSL, with the same four passes of
`spirv-opt`:

| Kernels | As compiled | Calls in their place |
|---|---:|---:|
| Cloth | 28.8 ms | 4.2 ms |
| 512 boxes that meet each other | 36.9 ms | 27.7 ms |
| Hulls on a sphere | | 28 % slower |

It harms some kernels and makes the code larger, so measure, and name only those
that gain. **Run your tests on the card again with such code:** one test of that library
came out wrong on the RTX 5080 with the calls in place, while Mesa's software driver
gave the right numbers with the same module. Direct3D 12 and Metal need nothing here.

**Counters in WGSL's loops.** naga counts the turns of every loop, so that a loop
without an end cannot confuse a driver. With `--drop-loop-counters` the same tool
takes the count out of loops that surely end and leaves it in all others. Measure
whether it gains a kernel of yours anything. The guide to shaders says which three
habits keep a loop from it.

**The same bits.** Both steps do no arithmetic, so a module still asks for the same
results where they are marked `precise`, or `NoContraction` in SPIR-V. A test on the
card shows whether its driver gives them. What is not marked may be fused by a driver
where it was not before.

**If you keep a copy of the cook's scripts,** take every `.py` file of `tools/`
again. New are `mrhi_inline.py`, `spirv_layouts.py`, `spirv_loops.py`,
`spirv_words.py` and `spirv_grammar.py`. A cook that does not run the new tool gets
the bytes it got from 0.48.0.

**Even pictures on Metal.** Since 0.48.0 pictures overlap there, and in a game on an
M5 Pro about 1.2 % of them came some 6 ms late and the next one early: a frame's last
small passes stood behind the next frame's first large one. The vertices of the frames
now keep their turn. In three more rides of that game 0.06 % stood out by 4 ms or more,
5 pictures of 8288, against 1 where pictures were kept apart, and the overlap still
saved 0.7 ms a picture. The next frame waits for a frame's last pass with targets alone,
so a small pass before that one may still be overtaken. And a frame whose last pass has
to wait before its own vertices run no longer overlaps with the next.

**On the web** the library is 3.8 KB smaller, since what WebGPU does not have, heaps
and shared textures, is left out. A program that brings a driver of its own to the
web sees one difference: its adapters no longer offer those two features there. The
check of a draw's storage bindings takes 6 KiB of stack instead of 20.

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; no declaration they use changes, and `contract_version` is still
63. The container format stays at version 4 and the SPI at 31: containers written for
0.48.0 load as they are.

### Added

* **tools:** `mrhi_inline.py` puts the calls of chosen kernels in their place
  ([#832](https://github.com/Rawframe-Project/maul-rhi/issues/832)) ([33c47d5](https://github.com/Rawframe-Project/maul-rhi/commit/33c47d5d853c78e774f5fbded7bdf4cc5fee3318)), closes [#829](https://github.com/Rawframe-Project/maul-rhi/issues/829)
* **tools:** `--drop-loop-counters` takes naga's loop counters out where a loop surely
  ends
  ([#838](https://github.com/Rawframe-Project/maul-rhi/issues/838)) ([f78d32e](https://github.com/Rawframe-Project/maul-rhi/commit/f78d32ef928324c3d2d487dd220a9601b234d297)), closes [#837](https://github.com/Rawframe-Project/maul-rhi/issues/837), ([#844](https://github.com/Rawframe-Project/maul-rhi/issues/844)) ([892c22e](https://github.com/Rawframe-Project/maul-rhi/commit/892c22e7bedee099f7abf688439a29459c00abd5))

### Fixed

* **metal:** pictures that overlap come more evenly
  ([#843](https://github.com/Rawframe-Project/maul-rhi/issues/843)) ([ab6e28a](https://github.com/Rawframe-Project/maul-rhi/commit/ab6e28a08fb7181bc3f9d048338c52270229db66)), refs [#842](https://github.com/Rawframe-Project/maul-rhi/issues/842)

### Changed

* **binding:** the check of storage bindings takes less stack
  ([#834](https://github.com/Rawframe-Project/maul-rhi/issues/834)) ([626a569](https://github.com/Rawframe-Project/maul-rhi/commit/626a569ccffdd12be66fed71ddfc0ae83561e4ec)), refs [#833](https://github.com/Rawframe-Project/maul-rhi/issues/833)
* **webgpu:** the web's library leaves out heaps and shared textures
  ([#835](https://github.com/Rawframe-Project/maul-rhi/issues/835)) ([6ec2fb9](https://github.com/Rawframe-Project/maul-rhi/commit/6ec2fb902bbc4399066196e484f1ba7e51ae9749)), refs [#833](https://github.com/Rawframe-Project/maul-rhi/issues/833)

## [0.48.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.47.0...v0.48.0) (2026-12-25)

This release lets more of a frame's work run at once: pictures on Metal overlap
again, and copies in transfer passes no longer hold up a frame on any driver.
The API does not change.

**Pictures overlap on Metal.** An Apple GPU can run a pass's vertices beside the
pixels of the passes before it, and of the picture before. Up to 0.47.0 the
library's waits kept it from that at each picture's start, and wherever a pass
followed a transfer pass. Eight passes of 6 million vertices each and 24 layers
of pixels, 1920 by 1080, on an M5 Pro, in milliseconds a frame:

| | 0.47.0 | Now |
|---|---:|---:|
| With a copy before each pass | 6.7 | 4.0 to 4.2 |
| Without copies | 4.3 | 4.0 |

A game built on the library went from 32.6 to 36.6 pictures a second there.

**Transfer passes run where their copies are used.** A transfer pass had a queue
of its own on Direct3D 12 and Vulkan, whatever it copied. That queue first waits
for the frame before, and the passes that read the copies wait for the queue. Now
the library chooses for each frame:

| What the pass copies | Where it runs |
|---|---|
| Something a graphics pass of the frame uses | With the graphics passes |
| Something only async compute passes of the frame use | With those |
| Something nothing else in the frame touches, as textures streamed for a later one | Beside the frame, on a queue of its own, as before |

A texture counts by its mips and layers. On Vulkan a mip streamed into a texture
whose other mips the frame samples still runs beside the frame, as long as the
frame's accesses name only the mips they sample. On Direct3D 12 it runs with the
graphics passes, as before, since a texture they sampled stays on their queue.

The library's zeroing of new buffers and textures follows the same rule. In a
frame of 4.3 ms on an RTX 5080, uploads at the start and a new buffer each frame
cost 0.2 ms before, and a copy before each of eight passes 0.2 to 0.4 ms. Now none
of them costs more than two runs differ, with Direct3D 12 and Vulkan alike.

Metal has no queue for copies. Transfer passes run with the graphics passes there,
but for those that share what they copy with async compute passes alone, which run
with them. A pass that only copies no longer opens an empty compute encoder.

Nothing needs to change in a program. One that put its copies in graphics passes
to get around this can move them back. What a transfer pass may record is the
same.

**On the web, mind the stack.** A WebAssembly program has 64 KiB of stack unless
its link says otherwise, and the library's calls take up to 20 KiB of it. A
program that runs past the end may write over its own data without a word. The
guide to platforms has the link options that give more and make it stop instead.
This is not new in this release, only written down.

**For drivers built outside the tree.** The list a driver must pass has one more
case, `hazards.frames`: two frames in a row that write and read the same buffers,
count into the same query set and time their passes, each of which must see what
the one before left. A pass that the program declared as a transfer may now come
with the class of the passes that use its copies. The SPI's version is still 31.

**For measuring.** The new `maul-rhi_bench_overlap` times how well vertices and
pixels overlap, with and without copies.

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; no declaration they use changes, and `contract_version` is
63. The container format stays at version 4: containers written for 0.47.0 load
as they are.

### Changed

* **graph:** a transfer pass runs with the passes that use what it copies, and on a
  queue of its own only where none does
  ([#826](https://github.com/Rawframe-Project/maul-rhi/issues/826)) ([784c824](https://github.com/Rawframe-Project/maul-rhi/commit/784c824b1dd8a53fafc1e17af7eeb4fe66ac4462)), closes [#825](https://github.com/Rawframe-Project/maul-rhi/issues/825)
* **graph:** a mip or layer streamed into a texture keeps a queue of its own while the
  frame samples the texture's other parts
  ([#828](https://github.com/Rawframe-Project/maul-rhi/issues/828)) ([55b0d5f](https://github.com/Rawframe-Project/maul-rhi/commit/55b0d5f72b058b408240af82013981ba951c60a4)), refs [#825](https://github.com/Rawframe-Project/maul-rhi/issues/825)
* **metal:** vertices run beside the pixels before them, across pictures too
  ([#822](https://github.com/Rawframe-Project/maul-rhi/issues/822)) ([ffa562f](https://github.com/Rawframe-Project/maul-rhi/commit/ffa562fa2e8d23fdeb84de167de1af91a664f970)), closes [#820](https://github.com/Rawframe-Project/maul-rhi/issues/820)

## [0.47.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.46.0...v0.47.0) (2026-12-25)

This release makes many indirect draws cheap on Direct3D 12, checks shaders with
the processor's own instructions on 64-bit ARM, and refuses two more kinds of
container.

**For whoever cooks shaders.** Two containers that 0.46.0 took are refused now:

| Refused | By | What to do |
|---|---|---|
| A binding whose stages leave out an entry point that uses it **in the WGSL alone** | `tools/mrhi_container.py` | Add the stage to the binding's `stages` in the reflection. A browser refused the pipeline. 0.46.0 looked for such uses in the SPIR-V only |
| Subgroup operations over clusters (SPIR-V's `GroupNonUniformClustered`) | `mrhiCreateShader`, with `mrhi_errorUnsupported` on every device, and the cook even with `--device-has` | Use operations over the whole subgroup or over a quad, and cook the shader again |

The second is a change for programs too: 0.46.0 made such a shader on any device
with `subgroups`, and it ran where the card has the operations. On a card without
them it reached the driver unchecked.

**Indirect draws on Direct3D 12.** Single indirect draws with nothing set between
them now go to the card in one call, where their arguments follow one another in
the buffer. If the vertex shader reads the vertex's or the instance's number,
they go in one call wherever the arguments lie. 4096 of them with such a shader,
in milliseconds:

| | Submission, 0.46.0 | Now | Wait for the card, 0.46.0 | Now |
|---|---:|---:|---:|---:|
| Integrated AMD Radeon | 2.9 | 0.1 | 3.0 | 0.8 |
| RTX 5080 | 0.3 | 0.1 | 0.2 | 0.2 |

A root block, a table or a pipeline set between each two draws still makes every
one a call of its own. The guide to frames says which way costs least.

**Shaders on 64-bit ARM.** On Linux and Android the check of a container's digest
now uses the processor's SHA-256 instructions where it has them, as it did on
Apple's. How much faster a load gets was not measured there. On an x86 PC the
same step took loading 114 containers from 206 to 25 ms. Builds for big-endian
ARM keep the portable code, or go back to it.

**For drivers built outside the tree.** The list a driver must pass has one more
case, `binding.indirect_runs`: indirect draws in a row, with gaps, backwards, and
with a state set among them. The SPI stays at version 31.

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; no declaration they use changes, and `contract_version` is
62. The container format stays at version 4: containers written
for 0.46.0 load as they are, but for the one refused above.

### ⚠ BREAKING CHANGES

* **shader:** `mrhiCreateShader` refuses a container with subgroup operations over
  clusters on every device, with `mrhi_errorUnsupported`.
* **tools:** `tools/mrhi_container.py` refuses a binding whose stages leave out a
  use that only the WGSL has.

### Changed

* **d3d12:** indirect draws in a row go in one call
  ([#816](https://github.com/Rawframe-Project/maul-rhi/issues/816)) ([788a8f5](https://github.com/Rawframe-Project/maul-rhi/commit/788a8f51c601ad428e5e086b850a06888b247d38))
* **shader:** Linux and Android on 64-bit ARM use the processor's SHA-256
  instructions
  ([#813](https://github.com/Rawframe-Project/maul-rhi/issues/813)) ([78887ac](https://github.com/Rawframe-Project/maul-rhi/commit/78887aca0ac695a676ceb8e5a33cdeb2fbae8435)), closes [#801](https://github.com/Rawframe-Project/maul-rhi/issues/801)

### Fixed

* **shader:** subgroup operations over clusters no longer reach a driver that lacks
  them
  ([#812](https://github.com/Rawframe-Project/maul-rhi/issues/812)) ([b2ecc6c](https://github.com/Rawframe-Project/maul-rhi/commit/b2ecc6c2ba8316d87f1c25d51f246e88e944c944)), closes [#809](https://github.com/Rawframe-Project/maul-rhi/issues/809)
* **shader:** builds for big-endian ARM check digests with the portable code
  ([#814](https://github.com/Rawframe-Project/maul-rhi/issues/814)) ([3f7a64e](https://github.com/Rawframe-Project/maul-rhi/commit/3f7a64eb94bd1e2970bca99bc18db2166ecc4127))
* **tools:** the cook finds the uses of a binding in the WGSL too
  ([#810](https://github.com/Rawframe-Project/maul-rhi/issues/810)) ([3fb10a4](https://github.com/Rawframe-Project/maul-rhi/commit/3fb10a4fb522c7564eeab2c0319891d4e880dae9)), closes [#803](https://github.com/Rawframe-Project/maul-rhi/issues/803)

## [0.46.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.45.1...v0.46.0) (2026-12-25)

This release makes the shader cook refuse two kinds of container that Vulkan
forbids and no driver has to report. One of them ended a game on NVIDIA's
Vulkan driver.

**For whoever cooks shaders.** `tools/mrhi_container.py` may now refuse a
container it wrote before. Each refusal begins with the container's path and
says what to change:

| Refused | What to do |
|---|---|
| A binding whose stages leave out an entry point that uses it | Add the stage to the binding's `stages` in the reflection. A use behind a branch that is never taken counts |
| SPIR-V that declares a capability the library asks of no device, such as `DrawParameters`, `ImageGatherExtended`, `Int16`, `Int8`, `ClipDistance`, `GroupNonUniformClustered`, or a storage texture without a format | Follow the message. In Slang `SV_VulkanVertexID` takes the place of `SV_VertexID`, which adds `DrawParameters` |
| SPIR-V with a capability whose feature the reflection does not ask for, such as non-uniform indexing without `heap_uses` | Name the use in the reflection |

A program that turns on more of the device itself, with
`mrhiDeviceVulkanExtensions`, is cooked for with the new `--device-has` and the
capability's name or number. The first check reads the SPIR-V alone; a use that
only the WGSL has is still refused by the browser and not by the cook
([#803](https://github.com/Rawframe-Project/maul-rhi/issues/803)).

**The crash on NVIDIA's Vulkan driver**
([#798](https://github.com/Rawframe-Project/maul-rhi/issues/798)) was such a
container, and not the driver's fault: the vertex stage read a buffer that the
reflection gave to the fragment stage alone. With 95 of the game's 114 recorded
shaders cooked again, all that crashed among them, an RTX 5080 with driver 617.14
makes all 214 of its pipelines on Vulkan, and the game, cooked again in full,
starts there and draws. Its picture was judged by eye, not compared.

**What a program may notice on Vulkan.** The driver now asks an adapter for
every feature it uses:

* A device has the features on that a discarded fragment needs. Shaders with
  `discard` ran before on the drivers we know, against Vulkan's rules.
* An adapter that claims Vulkan 1.3 and lacks a feature 1.3 requires is no longer
  listed. 0.45.1 still opened one that lacked only the four features for
  shaders.
* `bindlessSampling` and `bindlessHeterogeneous` need the features for an index
  that is no constant.
* `mrhi_formatBgra8Unorm` loses its `storage` capability, and no other format
  does, on an adapter that cannot write it without naming the format.

We know of no driver that any of the last three concerns.

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; nothing they use changes, and `contract_version` stays 61.
Containers stay as they are, unless the cook refuses them now: those were never
right and should be cooked again. **Drivers built outside the tree** keep version
31 of the driver interface; its conformance list has one more case,
`binding.discard`, which draws with shaders that discard fragments.

### Added

* **tools:** the cook refuses SPIR-V that asks more of a device than the library
  has on, by the capability's name and with a way around it. `--device-has` names
  one that the program turns on itself
  ([#807](https://github.com/Rawframe-Project/maul-rhi/issues/807)) ([3e5424a](https://github.com/Rawframe-Project/maul-rhi/commit/3e5424a01f8f55afc5f79b7f2ad119a419d60cb1)), closes [#805](https://github.com/Rawframe-Project/maul-rhi/issues/805)

### Fixed

* **tools:** the cook refuses a binding whose stages leave out an entry point
  that uses it, and every refusal names the container
  ([#799](https://github.com/Rawframe-Project/maul-rhi/issues/799)) ([62793b9](https://github.com/Rawframe-Project/maul-rhi/commit/62793b90b56d2ae319561575d7694fa3f3ba5ca4)), closes [#798](https://github.com/Rawframe-Project/maul-rhi/issues/798)
* **vulkan:** an adapter is listed, and has the heap features and the `storage`
  of `bgra8Unorm`, only with every feature the driver uses for them
  ([#808](https://github.com/Rawframe-Project/maul-rhi/issues/808)) ([ddc0a79](https://github.com/Rawframe-Project/maul-rhi/commit/ddc0a79a3d118da081a5927821d32029b6211c43)), closes [#806](https://github.com/Rawframe-Project/maul-rhi/issues/806)
* **vulkan:** a device has the features on that a shader's `discard` needs, which
  the validation layer reported before
  ([#802](https://github.com/Rawframe-Project/maul-rhi/issues/802)) ([0718dd8](https://github.com/Rawframe-Project/maul-rhi/commit/0718dd8b17821b7f7462500970c058119f6ffb4a)), closes [#800](https://github.com/Rawframe-Project/maul-rhi/issues/800)

## [0.45.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.45.0...v0.45.1) (2026-12-25)

This release loads shader containers about eight times faster, and makes the
power preference of an adapter search work in a browser.

**What a program gains.** `mrhiCreateShader` checks each container's SHA-256 at
every load, and that check was slow. It now uses the processor's own SHA-256
instructions where it has them: AMD's from Zen on, Intel's desktops from Rocket
Lake on, and Apple's. The 114 containers of a game, 32 MB, on a Ryzen 9 9950X:

| | Before | This release |
|---|---|---|
| Loading all 114 | 206 ms | 25 ms |
| Of that the check | 178 ms | 14 ms, or 67 ms on a processor without the instructions |

A program changes nothing for it, and every container is checked as before.

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; nothing they use changes, and `contract_version` stays 61.
**Drivers built outside the tree** have to be changed for version 31 of the
driver interface: `requestAdapters` takes the search too, which a driver may
ignore. The conformance list has the same cases. Containers need not be cooked
again.

### Fixed

* **webgpu:** a search for low or high power asks the browser for it, and the
  device opens on the adapter the search found. Before, the browser's default
  adapter answered every preference. A browser may still ignore the preference
  ([#793](https://github.com/Rawframe-Project/maul-rhi/issues/793)) ([4efc341](https://github.com/Rawframe-Project/maul-rhi/commit/4efc3417d6e42c4586c43451074a296a6824d2ef)), closes [#792](https://github.com/Rawframe-Project/maul-rhi/issues/792)

### Changed

* **shader:** a container's digest is taken with the processor's SHA-256
  instructions, and the code for other processors is faster too
  ([#797](https://github.com/Rawframe-Project/maul-rhi/issues/797)) ([524d864](https://github.com/Rawframe-Project/maul-rhi/commit/524d864e5550a538fd4176437b515576c13ddc37)), closes [#796](https://github.com/Rawframe-Project/maul-rhi/issues/796)

## [0.45.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.44.0...v0.45.0) (2026-12-25)

This release lets a program on Direct3D 12 show its first picture sooner, when
it asks for the one graphics card it will use, and mends a write past the end of
a table that has been there since 0.0.1.

**What a program gains, and how.** On Direct3D 12 a search for graphics cards
opens every card to read it, which takes a tenth of a second and more for each,
and opening the chosen one did the same work again. Set `maxAdapters = 1` in the
search's request: it opens no more cards than it needs, and `mrhiCreateDevice`
takes the one it opened. From making the instance to the open device, on a PC
with an integrated Radeon and Windows' software rasterizer, the middle of seven
runs each:

| | Time |
|---|---|
| Before | 431 ms |
| This release, one adapter asked for | 247 ms |

A program that changes nothing gains nothing. Other cards in the PC should make
the difference larger, since each one had to be opened; that is not measured
here. Vulkan and Metal open nothing in a search, so there the time stays.

After a search with `maxAdapters`, open a device or end the instance. Until then
a card that is lost cannot be opened again by another instance in the program
([the guide](https://github.com/Rawframe-Project/maul-rhi/blob/main/docs/user/devices.md#finding-adapters)).

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; one that builds its request with
`mrhiDefaultAdapterRequestDef` changes nothing. `contract_version` rises to 61.
**Drivers built outside the tree** have to be changed for version 30 of the
driver interface: `getAdapters` takes the search, which a driver may ignore, and
every pass says which commands it holds (`commandTypes`). Containers need not be
cooked again.

### Added

* **instance:** an adapter request takes the most adapters to list
  (`maxAdapters`) and the `features` and `limits` each must grant. The best by
  the preference is taken, and one that lacks something leaves its place to the
  next; `mrhiAdapter_GetInfo` tells which one you got. If `mrhiCreateDevice`
  fails on it, search for all and try the next
  ([#791](https://github.com/Rawframe-Project/maul-rhi/issues/791)) ([2491cd5](https://github.com/Rawframe-Project/maul-rhi/commit/2491cd502e531da864f4b95b96a1392c7311fd6a)), closes [#785](https://github.com/Rawframe-Project/maul-rhi/issues/785)

### Changed

* **d3d12:** a search for low or high power takes the adapters in Windows' own
  order for it, within each kind of card
  ([#791](https://github.com/Rawframe-Project/maul-rhi/issues/791)) ([2491cd5](https://github.com/Rawframe-Project/maul-rhi/commit/2491cd502e531da864f4b95b96a1392c7311fd6a))
* **spi:** the core tells a driver which commands a pass holds, so that the
  drivers no longer walk each pass to find out. Submitting a frame takes about
  1 % less time
  ([#786](https://github.com/Rawframe-Project/maul-rhi/issues/786)) ([dd7bfaa](https://github.com/Rawframe-Project/maul-rhi/commit/dd7bfaad2748582491ded618a6eec4c0e0d74021))

### Fixed

* **instance:** a second search no longer writes past the end of the instance's
  table of adapters when the table is full and a card is new to it; the program
  also got an id that names nothing. With room for one adapter
  (`limits.adapters = 1`) that happened when a card's driver was updated while
  the program ran; with the default room it took 16 adapters. It was there since
  0.0.1
  ([#790](https://github.com/Rawframe-Project/maul-rhi/issues/790)) ([c789c61](https://github.com/Rawframe-Project/maul-rhi/commit/c789c614d1a6603fd58f0a4be6ca115bb191b2b2)), closes [#788](https://github.com/Rawframe-Project/maul-rhi/issues/788)

## [0.44.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.43.2...v0.44.0) (2026-12-24)

This release takes a pause out of games that stream: on Direct3D 12 and Vulkan a
program can have the graphics card's memory made while it loads, so that no
buffer or texture placed in it has to wait for the system while it plays.

**What a program gains, and how.** On Direct3D 12 every buffer and texture used
to be a request to the system. Now buffers, and textures that are only sampled
and copied, share blocks of up to 64 MiB, as they already did on Vulkan.
Making one takes microseconds. Where a new block is needed a program still
pauses, more rarely than before but for longer; call `mrhiDevice_ReserveMemory`
while you load and it does not. Making 1,300 buffers and textures of 4 KB to
4 MB with Direct3D 12, three runs each:

| | RTX 5080, all | Longest call | Integrated Radeon, all | Longest call |
|---|---|---|---|---|
| 0.43.2 | 343 to 379 ms | 1.0 ms | 778 to 1,231 ms | 10 ms |
| This release | 43 to 60 ms | 2.5 ms | 161 to 304 ms | 49 ms |
| This release, memory reserved | 9 to 12 ms | 0.1 ms | 5 to 7 ms | 0.2 ms |

Reserving that memory, 1.9 GB, took 40 to 47 ms on the RTX and 130 to 208 ms on
the Radeon.

Large resources, render targets and storage textures still have memory of their
own; make those while you load too
([the guide](https://github.com/Rawframe-Project/maul-rhi/blob/main/docs/user/devices.md#the-cards-memory)).

**What has to be built again.** Programs have to be compiled again, as for every
release before 1.0; nothing they use changes. `contract_version` rises to 60.
**Drivers built outside the tree** have to be built again for version 29 of the
driver interface: such a driver gives two functions more, `reserveMemory` and
`deviceMemory`, may count on every object being destroyed before its device, and
has one more conformance case to pass, `api.memory`. Containers need not be
cooked again.

### Added

* **device:** `mrhiDevice_ReserveMemory` makes blocks for buffers and for
  textures ahead. It stops at the system's budget for the process; what could be
  made stays, and resources made later are not held to the budget. Metal and
  WebGPU place each resource themselves, and the call does nothing there
  ([#778](https://github.com/Rawframe-Project/maul-rhi/issues/778)) ([c60d100](https://github.com/Rawframe-Project/maul-rhi/commit/c60d100d2ea6db34c033f1ba4d44a0d60812d4da))
* **device:** `mrhiDevice_GetMemory` tells the system's budget for the process,
  how much of it is used, and how full the blocks are. WebGPU tells nothing,
  and Vulkan the budget only where the driver has `VK_EXT_memory_budget`
  ([#778](https://github.com/Rawframe-Project/maul-rhi/issues/778)) ([c60d100](https://github.com/Rawframe-Project/maul-rhi/commit/c60d100d2ea6db34c033f1ba4d44a0d60812d4da))

### Changed

* **d3d12:** buffers and sampled textures are placed in shared heaps. Making a
  small buffer takes about 1 µs where it took 300 on the same card. A program
  that makes a single small buffer now holds a whole heap for it, up to 64 MiB
  ([#777](https://github.com/Rawframe-Project/maul-rhi/issues/777)) ([a0cd735](https://github.com/Rawframe-Project/maul-rhi/commit/a0cd735560cf1587d7425b17994fdf1df3f2c6fd))
* **vulkan:** a program that makes and destroys a resource at the edge of a full
  block no longer asks the system for a block each time
  ([#777](https://github.com/Rawframe-Project/maul-rhi/issues/777)) ([a0cd735](https://github.com/Rawframe-Project/maul-rhi/commit/a0cd735560cf1587d7425b17994fdf1df3f2c6fd))

### Fixed

* **device:** destroying a device releases the buffers, textures, samplers and
  query sets still alive on it. On Direct3D 12 and Metal their memory was lost
  until the process ended, for example each time a program recovered from a lost
  device
  ([#780](https://github.com/Rawframe-Project/maul-rhi/issues/780)) ([a3ff1a3](https://github.com/Rawframe-Project/maul-rhi/commit/a3ff1a312b3e942279dfc3b09f8655d71d7f289f)), closes [#779](https://github.com/Rawframe-Project/maul-rhi/issues/779)

## [0.43.2](https://github.com/Rawframe-Project/maul-rhi/compare/v0.43.1...v0.43.2) (2026-12-24)

This release mends four faults, three of which could draw or copy wrong data
without a word. A program changes nothing.

**Take it if you use Vulkan** and write the same bytes of a buffer or the same
texels of a texture twice in one pass, for example a clear and then a write.
The second write could be lost, and on an AMD card it was.

**Containers need not be cooked again**, and the version of the driver
interface stays 28. A driver built outside the tree has two more conformance
cases to pass, `transfers.order` and `binding.vertex_slots`, and ranges that
end short of a stride in `binding.vertex_sets`.

### Fixed

* **vulkan:** the copies, buffer clears and query resolves of a pass take
  effect in the order they are recorded, as in WebGPU. Copies that write apart
  still run beside each other
  ([#774](https://github.com/Rawframe-Project/maul-rhi/issues/774)) ([f6d1c40](https://github.com/Rawframe-Project/maul-rhi/commit/f6d1c401b5093d29bd5313e58f325db91ecbc60c)), closes [#773](https://github.com/Rawframe-Project/maul-rhi/issues/773)
* **metal:** a draw no longer reads wrong data when the pass has more vertex
  buffers set than the pipeline reads
  ([#771](https://github.com/Rawframe-Project/maul-rhi/issues/771)) ([66722a1](https://github.com/Rawframe-Project/maul-rhi/commit/66722a1cc3c73817cd4ccbf10bebd580bfe47ac9)), closes [#770](https://github.com/Rawframe-Project/maul-rhi/issues/770)
* **encoder:** on AMD cards, with Vulkan and Direct3D 12, a vertex buffer's
  last element reads right when the buffer or the range set ends before the
  element's whole stride. It read as zeros. A vertex buffer takes up to 2 KiB
  more memory on Metal and on AMD cards, which can round up to 64 KiB on
  Direct3D 12
  ([#769](https://github.com/Rawframe-Project/maul-rhi/issues/769)) ([8aefa47](https://github.com/Rawframe-Project/maul-rhi/commit/8aefa47259281369689cb023856c2fec2591e22b)), closes [#765](https://github.com/Rawframe-Project/maul-rhi/issues/765)
* **vulkan:** `mrhiTexture_GetVulkanTexture` reports every usage the image was
  made with, also those the library adds. It left them out
  ([#775](https://github.com/Rawframe-Project/maul-rhi/issues/775)) ([3163a43](https://github.com/Rawframe-Project/maul-rhi/commit/3163a43d6f442c4293d100ca090fe9319e9fe4f6))

### Changed

* **encoder:** setting a vertex or index buffer that the pass has set already
  records nothing. In our benchmark, a submission on Direct3D 12 spends 6.5 %
  of its time on these buffers where it spent 9.0 %, with other buffers set at
  every draw as a game does
  ([#768](https://github.com/Rawframe-Project/maul-rhi/issues/768)) ([02939fd](https://github.com/Rawframe-Project/maul-rhi/commit/02939fdb5166382553a06d5366eb81c4ca31f179))

## [0.43.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.43.0...v0.43.1) (2026-12-24)

This release mends a fault that 0.43.0 brought to Vulkan and makes submitting a
frame on Direct3D 12 a little cheaper. A program changes nothing.

**Take it if you use 0.43.0 on Vulkan** and sample a depth texture you never
render to, one that is uploaded or cleared for example. 0.43.0 moved such a
texture to a layout Vulkan does not allow for it, which the validation layer
reports as `VUID-VkImageMemoryBarrier2-oldLayout-01210`.

**Containers need not be cooked again**, and the version of the driver
interface stays 28. A driver built outside the tree has one more conformance
case to pass, `hazards.lone_usages`.

### Fixed

* **vulkan:** a depth texture that is only sampled is made with the usage its
  layout needs, `VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT`. The layouts are
  as in 0.43.0, also those a native pass finds
  ([#767](https://github.com/Rawframe-Project/maul-rhi/issues/767)) ([3155c46](https://github.com/Rawframe-Project/maul-rhi/commit/3155c464cc50abc09084399bc686328bd9c11818)), closes [#766](https://github.com/Rawframe-Project/maul-rhi/issues/766)

### Changed

* **d3d12:** submitting a frame no longer looks through the commands of a pass
  for clears and indirect draws the pass cannot hold. In our benchmark that
  search was about 7 % of a submission
  ([#763](https://github.com/Rawframe-Project/maul-rhi/issues/763)) ([1c82c0b](https://github.com/Rawframe-Project/maul-rhi/commit/1c82c0b83de32a9e8dae734193f6af0fd73608ed))

## [0.43.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.42.0...v0.43.0) (2026-12-24)

This release mends how depth is read on Vulkan while a pass also tests it, and
makes the shader cook refuse shaders that a browser would refuse.

**What a program may have to change.**

- **A native pass on Vulkan that samples a depth texture** finds it in
  `VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL`, where it was
  `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL`. Name that layout to the library
  you call, such as FSR or DLSS, and leave the texture in it. Color textures
  are as they were.
- **A shader the cook refuses now** reads a texture whose sample type is not
  `float` through a `filtering` sampler, or has a texture and its sampler in
  one slot. The first entry below says what to do.

**A project that copies the cook's files** copies `tools/shader_pairs.py`
beside `tools/mrhi_container.py`. Containers need not be cooked again: their
format is as it was.

**Drivers built outside the tree have to be built again** for version 28 of the
driver interface. In a pass with a read-only depth target, such a driver binds
everything the pass samples of the target's texture as `mrhi_stateDepthRead`,
not only the target's own mip and layer. Programs have to be compiled again, as
for every release before 1.0. `contract_version` rises to 59.

### Changed

- **Breaking:** `tools/mrhi_container.py` refuses a shader that reads a texture
  of a sample type other than `float` through a filtering sampler. WebGPU
  refuses its pipeline, and on other drivers a device may not filter the
  format. If every format you bind there can be filtered, say the sample type
  `float` in the reflection. Otherwise make the sampler `non_filtering` and
  bind one that filters nothing, as the slot refuses a linear one, or load the
  texture without a sampler. A slot that holds a texture and its sampler in one
  (`sampler2D` in GLSL) is refused too: give each its own. Textures and
  samplers of a heap are not looked at.
  ([#757](https://github.com/Rawframe-Project/maul-rhi/pull/757),
  part of [#745](https://github.com/Rawframe-Project/maul-rhi/issues/745))
- **Breaking:** on Vulkan, a texture with depth or stencil that is only read is
  in `VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL`, which a native pass
  sees. The Vulkan driver now needs `separateDepthStencilLayouts`, a feature
  every Vulkan 1.2 device has.
  ([#761](https://github.com/Rawframe-Project/maul-rhi/pull/761))
- The guide says that what a pass declares holds for all its dispatches
  together: one that writes a texture and one that samples it belong in two
  passes ([frames](https://github.com/Rawframe-Project/maul-rhi/blob/v0.43.0/docs/user/frames.md)).
  The rule is not new.
  ([#755](https://github.com/Rawframe-Project/maul-rhi/pull/755),
  closes [#746](https://github.com/Rawframe-Project/maul-rhi/issues/746))

### Fixed

- A pass with a read-only depth target may sample any mip or layer of the
  target's texture, through as many accesses as it likes. Before, two accesses
  that met could be refused with `mrhi_errorInvalid` though nothing was
  written. On Vulkan, a mip or layer beside the target was read in the wrong
  image layout, and so was the target itself through a heap. A program whose
  depth textures have one mip and one layer, and that uses no heap, did not
  meet this.
  ([#761](https://github.com/Rawframe-Project/maul-rhi/pull/761),
  closes [#756](https://github.com/Rawframe-Project/maul-rhi/issues/756))
- On Vulkan, sampling the depth or the stencil of a texture that has both no
  longer breaks a rule of Vulkan: the driver did not enable the feature that
  lets it move one without the other.
  ([#761](https://github.com/Rawframe-Project/maul-rhi/pull/761),
  closes [#762](https://github.com/Rawframe-Project/maul-rhi/issues/762))
- On Vulkan, a read-only depth target is no longer written when its pass ends.
  Nothing waited for that write, so passes that only read the same depth, one
  after another, had a hazard between them.
  ([#760](https://github.com/Rawframe-Project/maul-rhi/pull/760),
  closes [#758](https://github.com/Rawframe-Project/maul-rhi/issues/758))

No wrong picture is known from any of the three faults on Vulkan.
`conformance/mustpass/spi-28.txt` has two new cases for them,
`hazards.depth_reads` and `binding.heap_depth`.

## [0.42.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.41.2...v0.42.0) (2026-12-24)

This release refuses a buffer that one draw or dispatch binds both to be
written and to be only read, as WebGPU does, and lets a frame on Direct3D 12
change between its sampler tables as often as it likes.

**What a program may have to change.** A shader that reads and writes one
buffer binds it once, to a slot that may be written, not a second time to a
slot that only reads. One that writes a part of a buffer and only reads
another does the same, or uses two buffers. A program that does otherwise ran
before and is refused now, with `mrhi_errorInvalid`. If its device has a
`budgets.diagnostics` above the default of 0, it is told why:

> Storage bindings that may not stand together. A dispatch, or a pass with
> targets as a whole, binds a buffer or a part of a texture both to be written
> and to be only read; or one draw or dispatch binds two parts that meet, one
> of which it may write.

**Drivers built outside the tree have to be built again:** the driver
interface is at version 27, with nothing to change in a driver. Programs have
to be compiled again, as for every release before 1.0; shader cooks need
nothing. `contract_version` rises to 58.

### Changed

- **Breaking:** storage bindings that may not stand together are refused, with
  the new `mrhi_diagnosticBindingScope`. Until now the library took them. In a
  browser the commands then failed, on Direct3D 12 one of the bindings had the
  wrong state, and on Vulkan and Metal the shader raced with itself. Refused
  are:
  - a dispatch that binds a buffer, or a part of a texture, both to be written
    and to be only read, also where the ranges of the buffer lie apart;
  - a pass with targets that does so in any of its draws together, at the table
    that brings the second way;
  - a draw or dispatch with two bindings that overlap where one may be written.

  In a pass with targets, declare an access for each range of mips or layers
  that is written or only read, and move a buffer's reads and writes into two
  passes where they are different draws.
  Two dispatches of one pass may still use a buffer in different ways, one
  after the other.
  Recording a draw with a table of its own takes about 10 ns more on the CPU,
  and about 25 where the table may be written.
  ([#744](https://github.com/Rawframe-Project/maul-rhi/pull/744),
  closes [#740](https://github.com/Rawframe-Project/maul-rhi/issues/740))

### Fixed

- A frame on Direct3D 12 that goes back and forth between a few tables of
  samplers is no longer refused. Direct3D 12 lets a frame see 2,048 samplers,
  and each change of the table took places anew, so 512 changes of a table of
  four used them up. Now a table counts once in a frame however often it is
  set, and samplers of the same settings count as one. In the game this was
  found in, an evening with 18 lamps that asked for shadows needed up to 2,054
  places and had frames refused; with this change it takes 65 at the most, in
  2,840 frames. A frame whose different tables need more places together than
  there are is still refused with `mrhi_errorCapacity`;
  [shaders](https://github.com/Rawframe-Project/maul-rhi/blob/v0.42.0/docs/user/shaders.md)
  says how to stay below that.
  `conformance/mustpass/spi-27.txt` has two new cases for it,
  `binding.sampler_tables` and `binding.sampler_tables_full`.
  ([#748](https://github.com/Rawframe-Project/maul-rhi/pull/748),
  closes [#747](https://github.com/Rawframe-Project/maul-rhi/issues/747))

## [0.41.2](https://github.com/Rawframe-Project/maul-rhi/compare/v0.41.1...v0.41.2) (2026-12-24)

This release lets the dispatches of a pass run at the same time where they
share nothing that is written, and takes the library's own work from between
indirect dispatches. Their results stay the same; only the time changes.
It also mends the pipeline cache on two software drivers of Vulkan.

**Drivers built outside the tree have to be built again:** the driver
interface is at version 26, and one built for another version is refused when
it is opened. What is new in it is named below, and a driver may ignore it.
Programs have to be compiled again, as for every release before 1.0, and need
no other change; shader cooks need none. `contract_version` stays at 57.

### Fixed

- On Vulkan the pipeline cache is written right on two software drivers, which
  0.40.0 to 0.41.1 got wrong. Cards' own drivers were not affected.
  On Android's emulator `mrhiDevice_GetPipelineCache` answered
  `mrhi_errorCapacity` for any room but the exact one, each time with a size
  one byte above the room given, so a program that made that room and asked
  again never came to an end. On Mesa's lavapipe it told the whole room as the
  cache's size, and the bytes the program's memory held before became the end
  of the cache: if a program sent such a file on, those bytes went with it.
  Now the size told is the cache's own on both.
  A cache of an earlier release is refused with `mrhi_errorVersion`, as after
  every update, so pipelines are built anew once and no such cache is read.
  ([#751](https://github.com/Rawframe-Project/maul-rhi/pull/751),
  closes [#750](https://github.com/Rawframe-Project/maul-rhi/issues/750))

### Changed

- The dispatches of a pass overlap on Vulkan, Direct3D 12 and Metal where none
  of them writes what another reads or writes. Until now each waited for the
  one before it. The library compares what their binding tables name: buffers
  by the ranges bound, textures whole. In doubt a dispatch waits, as one does
  whose shader uses storage through a heap. A frame of 48 particle effects
  that waited 3.7 ms for the GPU waits 0.23 on an M5 Pro, and on an integrated
  AMD card 2.2 in place of 5.1 ms on Direct3D 12 and 2.5 in place of 6.2 on
  Vulkan.
  On an RTX 5080 a whole frame of 48 effects of 256 particles takes 1.6 in
  place of 4.8 ms on Direct3D 12 and 2.5 in place of 5.6 on Vulkan, against
  0.41.1: medians of 600 frames of one start each. With 4,096 particles an
  effect it waits 0.36 in place of 3.3 ms for the GPU on Direct3D 12 and 0.64
  in place of 3.6 on Vulkan: medians of three starts each of one build, with
  the overlap and without. Another program used the card at times.
  Dispatches that each have a pass of their own gain nothing.
  Two habits help: bind the range of a buffer a dispatch uses, not all of it,
  and record what is independent side by side
  ([frames](https://github.com/Rawframe-Project/maul-rhi/blob/v0.41.2/docs/user/frames.md)).
  Recording a dispatch with its table takes 55 to 90 ns on the CPU where it
  took 40, and 335 for each of 1,000 that write shuffled ranges of one buffer.
  For drivers built outside the tree: `d` of a dispatch's record says whether
  it waits for all before it (0) or may overlap those since the last that
  waits (1). A driver that takes each for 0 stays right.
  `conformance/mustpass/spi-26.txt` has the new case `hazards.dispatches`.
  ([#741](https://github.com/Rawframe-Project/maul-rhi/pull/741),
  closes [#728](https://github.com/Rawframe-Project/maul-rhi/issues/728))
- On Vulkan and Direct3D 12 the library checks the counts of all of a pass's
  indirect dispatches before the first, not each right before its dispatch.
  On an integrated AMD card a pass of 200 such dispatches waits 0.28 in place
  of 0.51 ms for the GPU on Direct3D 12, and 0.34 in place of 0.69 on Vulkan,
  each still waiting for the one before it.
  ([#738](https://github.com/Rawframe-Project/maul-rhi/pull/738),
  closes [#736](https://github.com/Rawframe-Project/maul-rhi/issues/736),
  [#731](https://github.com/Rawframe-Project/maul-rhi/issues/731))

For anyone who runs the conformance suite: `MAUL_RHI_ADAPTER` keeps a run to
the one adapter whose name holds that text
([#737](https://github.com/Rawframe-Project/maul-rhi/pull/737)).

## [0.41.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.41.0...v0.41.1) (2026-12-23)

This release mends the shader tools, which could cook a shader that gives
wrong results, and makes Direct3D 12's indirect draws faster.

**Cook your shaders again** if you cook for Metal, or if you cook for
Direct3D 12 and a function reads a storage texture or a storage buffer is
decorated `Restrict` (`restrict` in GLSL). A wrong container is not refused:
its shader reads a value too late and computes with it. A container that comes
out the same byte for byte was right, and one that changes may have been wrong.
Cooks for Vulkan and WebGPU alone need nothing.
Programs have to be compiled again, as for every release before 1.0, and need
no other change. The driver interface stays at version 25, but drivers built
outside the tree have one more conformance case to pass, named below.

### Fixed

- A shader cooked for Metal could use a private or workgroup variable's
  changed value where it had read the one before.
  `let v = own; change(); return v;` always did when `change` stores `own`,
  and so did a value read by a function, as in `let v = readOwn();`. In any
  function but the entry point a workgroup variable was also read behind a
  barrier that follows the read, and WGSL's `workgroupUniformLoad` behind
  both of its own, so it could give what another invocation stored later.
  The same held in both languages for storage buffers decorated `Restrict`,
  and for a storage texture that a function reads and the shader then
  writes. The shader and its SPIR-V were right, so Vulkan and WebGPU were
  too: SPIRV-Cross writes such a read where its value is used.
  `tools/spirv_loads.py` now copies the value first; its `copy_loop_loads` is
  `copy_late_loads` and takes the language. None of the library's own
  containers had the fault.
  For drivers built outside the tree: `conformance/mustpass/spi-25.txt` has
  the new case `binding.late_loads`.
  ([#733](https://github.com/Rawframe-Project/maul-rhi/pull/733),
  closes [#732](https://github.com/Rawframe-Project/maul-rhi/issues/732))

### Changed

- On Direct3D 12 the indirect draws of a pass no longer wait for one another
  when their vertex entry reads the vertex's or instance's number. The driver
  wrote each draw's arguments between the draws; it now writes all of the
  pass's before the first, with a small compute kernel. A frame of the
  Rawframe Engine went from 3.1 to 2.2 ms on an RTX 5080, against 2.1 with
  the numbers left out. On an integrated AMD card, 1,000 such draws took 0.6
  in place of 1.5 ms, and still take 0.2 when the vertex entry reads neither
  number, so it is worth leaving them out there.
  The contract's notes on Direct3D 12's indirect draws say so, and
  `contract_version` rises to 57. No type, function or container changes.
  ([#730](https://github.com/Rawframe-Project/maul-rhi/pull/730),
  closes [#729](https://github.com/Rawframe-Project/maul-rhi/issues/729))

## [0.41.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.40.1...v0.41.0) (2026-12-23)

This release adds an option that shows a program where it reads parts of a
transient nobody wrote.

**Drivers built outside the tree have to be built again:** the driver
interface is at version 25, and one built for another version is refused
when it is opened. What they have to change is named below. Programs have
to be compiled again, as for every release before 1.0, and need no other
change; shader cooks need none.

### Added

- `mrhiDeviceDef.fillTransients`, off by default: in every frame, just
  before the first pass that uses a declared buffer or texture, the library
  fills all of it with a value that shows. A part no pass wrote then reads
  as NaN in a floating point texture, magenta in a normalized one, set bits
  in an integer or compressed one and in a buffer, and a depth of 0.8.
  Without it such a part holds what an earlier frame left there, which can
  look right for a long time. Never time a frame with it. A normalized
  texture is also made as a render target for its fill, so the driver may
  give it another size or alignment. A buffer with indirect arguments gets
  zeros, but a shader that takes a loop's bound from an unwritten part of
  another buffer may hang the GPU. On WebGPU a multisampled floating point
  texture holds 65504, as no clear takes NaN there. `mrhiResource_GetPlan`
  says in its new `fill` what each resource was filled with, if at all: a
  texture that its first pass clears whole and keeps is left alone, as is
  one that lives only inside its render passes. `troubleshooting.md` tells
  how to use it all.
  For drivers built outside the tree: `mrhiCommandClearBuffer` and
  `mrhiCommandClearTexture` say in `b` what they write (`mrhiClearKind`), a
  texture's clear may name a declared texture, and
  `conformance/mustpass/spi-25.txt` has the new case
  `transfers.filled_transients`.
  ([#726](https://github.com/Rawframe-Project/maul-rhi/pull/726),
  closes [#687](https://github.com/Rawframe-Project/maul-rhi/issues/687))
- On Metal a device lost to a hang says so: the loss report's reason is
  `mrhi_lossHung` where Metal names a timeout, or access taken away after too
  many. It was always unknown, and any other loss still is, with Metal's
  text as the message. The call that finds the loss may wait up to a quarter
  of a second for the other work to end, once, even
  `mrhiDevice_WaitNotification` with a timeout of 0. No real hang was made to
  test this; the errors were made up.
  ([#722](https://github.com/Rawframe-Project/maul-rhi/pull/722))

### Fixed

- A device lost inside a pipeline's creation, while other pipelines
  compile, answers exactly those others. It gave an answer for the refused
  pipeline, whose request the program never received, and could leave one of
  the others without any, so that a program waiting for every answer waited
  for ever.
  ([#725](https://github.com/Rawframe-Project/maul-rhi/pull/725),
  closes [#724](https://github.com/Rawframe-Project/maul-rhi/issues/724))

## [0.40.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.40.0...v0.40.1) (2026-12-23)

This release mends wrong drawing. A pass that goes back to an earlier
pipeline without setting its tables again could draw with wrong ones or
hang the device, on Direct3D 12, Vulkan and WebGPU. Programs that do so
should take it.

Programs have to be compiled again, as for every release before 1.0, and
need no other change; shader cooks need none. The driver interface stays
at version 24, but drivers built outside the tree have one more conformance
case to pass, named below.

### Fixed

- A pass's tables stay set while it sets pipelines of other containers. A
  pass that set a pipeline and its tables, then a pipeline of another
  container, then the first again, and drew without setting the tables
  again, read wrong tables, and could hang the device: on Direct3D 12
  always, on Vulkan and WebGPU in some orders. Metal was right. It was so
  since v0.0.1 on Direct3D 12. A program that sets its tables after each
  change of pipeline never met it. Drivers built outside the tree have to
  pass the new case `binding.kept_tables` in
  `conformance/mustpass/spi-24.txt`. The driver interface's version stays
  24, so one with the same fault is not refused when it is opened: run the
  case.
  ([#721](https://github.com/Rawframe-Project/maul-rhi/pull/721),
  closes [#720](https://github.com/Rawframe-Project/maul-rhi/issues/720))
- An empty table that the pipeline's shader lacks can be set on every
  driver and does nothing, as in WebGPU. One past the shader's last table
  stopped a debug build on Vulkan and left a release build with a set
  layout that does not exist; by reading, WebGPU failed too. The core now
  hands no driver an empty table. A driver built outside the tree must not
  count on that, as an older core of the same interface still does.
  ([#718](https://github.com/Rawframe-Project/maul-rhi/pull/718),
  closes [#717](https://github.com/Rawframe-Project/maul-rhi/issues/717))

### Changed

- Recording a table costs the CPU less where its bindings come in the
  order of the shader's slots. On the test driver, so without any GPU, a
  table of 29 took 1,097 to 1,392 ns a call and takes 814 to 1,101: the
  middle of 120 rounds, from the least to the greatest of four runs, on a
  busy PC. One given backwards takes up to a tenth longer than before.
  ([#714](https://github.com/Rawframe-Project/maul-rhi/pull/714))
- On Vulkan, a table that differs from the last one of its place in a few
  bindings has only those looked up, and one that equals it takes no new
  descriptor set. A frame of 1,512 draws in 189 passes, with 378 tables of
  29 of which 4 changed, took 555 ns a draw to submit and takes 501, the
  lowest of eight runs each on AMD's integrated graphics. A GeForce was
  not measured.
  ([#715](https://github.com/Rawframe-Project/maul-rhi/pull/715))
- On Vulkan, a frame without queries is no longer searched for them. That
  search was 7.9% of the samples of the same frame's submission. A device
  with a query set for pipeline statistics still pays for it.
  ([#719](https://github.com/Rawframe-Project/maul-rhi/pull/719))

## [0.40.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.7...v0.40.0) (2026-12-23)

Drivers built outside the tree have to change for this release: the
driver interface is version 24. Programs have to be compiled again, as
for every release before 1.0. A program that takes shaders from outside
and looks only at a shader's status has to look at its pipelines' answers
too, since on Metal it is they that now tell of source Metal refuses.
Nothing else changes for programs, and nothing for shader cooks.

### ⚠ BREAKING CHANGES, for drivers built outside the tree

- **Breaking:** `MRHI_SPI_VERSION` is 24, and a driver built against
  another version is refused. A pipeline handed to
  `createComputePipeline` or `createGraphicsPipeline` says in `byProgram`
  whether the program has it built. What a driver has to do:
  - Fill in the new `buildPipeline`. For a pipeline whose creation said
    `byProgram`, it compiles there and returns the outcome. The call comes
    from any thread, beside every other call of the device but `destroy`,
    and beside other builds. It writes only its own pipeline and what the
    driver guards against other threads itself, and calls nothing of the
    allocator.
  - Or go on compiling in the creation, or by itself, answer by an event
    as before, and return `mrhi_empty` from `buildPipeline`. The core holds
    the answer back until the program has asked for the build.
  - Let `exportPipelineCache` run beside a build, and return a size past
    the room it was given when the cache does not fit.
  - Pass `conformance/mustpass/spi-24.txt`, which adds
    `api.built_pipelines`.
  ([#709](https://github.com/Rawframe-Project/maul-rhi/pull/709))
- A driver may now tell of shader code its platform refuses by the
  pipelines made of it, in place of the shader.
  ([#713](https://github.com/Rawframe-Project/maul-rhi/pull/713))

### Added

- A program can have a pipeline compiled on a thread of its own. With
  `mrhi_buildByProgram` in the new field `build` of a pipeline's def, the
  creation checks the def and compiles nothing.
  `mrhiComputePipeline_Build` or `mrhiGraphicsPipeline_Build` then compiles
  it on whatever thread calls them, while the device is used elsewhere.
  The answer comes in the device's queue as before. Until then, setting
  the pipeline in a pass is refused with `mrhi_errorState`, and the pass
  keeps the pipeline it had. A build cannot be stopped, and a device is not
  destroyed while one runs: that is refused and counted as misuse. The
  default, `mrhi_buildAtCreation`, is what the library did before.
  On a GeForce RTX 5080 with Direct3D 12, one pipeline built in the frame
  loop stopped it for 9 s. Built on one worker, the 99th percentile of
  recording and submitting a frame was 2.9 ms, and 3.2 ms with nothing
  built: one run each, on a busy PC. Vulkan was measured too, but the PC's
  other work hid the answer.
  ([#709](https://github.com/Rawframe-Project/maul-rhi/pull/709))

### Changed

- On Metal, `mrhiCreateShader` no longer compiles the shader's source.
  The first pipeline that needs an entry compiles it, on the thread that
  makes or builds that pipeline, and an entry no pipeline needs is never
  compiled. With maul-vfx's 22 shaders on an Apple M5 Pro with macOS
  27.0.1, their creations took 46 s together at a first start and take
  0.05 s now. The 21 pipelines after them took 1.2 s and take 2.5 s, as
  they now compile the source of their own entries. That is two runs
  each, with source and code new to Metal's caches. Source that Metal
  refuses is now told by the pipeline's answer, `mrhi_errorPlatform`,
  and no longer by the shader's status. The shader holds one copy of the
  container's MSL, of the program's allocator, until it is destroyed and
  its last unbuilt pipeline is built: 4.6 MiB for all 22. A container
  with a metallib is loaded as before; a start with one was not
  measured.
  ([#713](https://github.com/Rawframe-Project/maul-rhi/pull/713))
- `mrhiDevice_GetPipelineCache` may run while pipelines are built. A cache
  that grew since its size was asked for is written where it fits, and
  else the call answers `mrhi_errorCapacity` with the new size.
  ([#709](https://github.com/Rawframe-Project/maul-rhi/pull/709))
- On Metal, a frame whose passes run on several queues takes fewer command
  buffers, as Direct3D 12 and Vulkan do since 0.39.7: a pass opens one only
  for a wait its queue has not had in the frame. One upload and four
  passes that each first read a part of it take 3 command buffers where
  they took 6, and a frame of 40 passes made after a game's takes 7 where
  it took 9, counted on the same Mac. What that saves in time was not
  measured.
  ([#710](https://github.com/Rawframe-Project/maul-rhi/pull/710))

### Fixed

- A pipeline whose driver answers that the device is lost now loses the
  device, as any other call does. Before, only that pipeline failed.
  ([#709](https://github.com/Rawframe-Project/maul-rhi/pull/709))

## [0.39.7](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.6...v0.39.7) (2026-12-23)

Programs, shader cooks and drivers built outside the tree need no change
for this release: the contract, the container format and the SPI stay as
they were. Such drivers have one more conformance case to pass, and see
one thing they did not see before; both are below.

### Changed

- On Direct3D 12, setting a table of textures and storage buffers costs
  the CPU far less. The device now keeps their views and copies them into
  a table, where it wrote each of them anew. A uniform buffer's view is
  still written each time, so a table of uniform buffers alone costs what
  it did. A table equal to the last one set at its place, with pipelines
  of the same shader, is not written at all. Measured
  on a GeForce RTX 5080 with driver 617.14, the lowest of 200 rounds in
  each of two runs, on a PC busy with other work, so read the ratio and
  not the figures. A draw that sets a table of 29 bindings went from 2.23
  and 2.28 us in `mrhiDevice_SubmitFrame` down to 0.35 and 0.42 us. A
  frame made after a game's counts, of 1,512 draws and 378 such tables
  with 4 bindings changed in each, went from 1.55 and 1.65 ms down to 0.81
  and 0.96 ms. Recording takes as long as before, and so do Vulkan and
  Metal.
  ([#702](https://github.com/Rawframe-Project/maul-rhi/pull/702))
- What a device holds more of for it, on Direct3D 12: up to 160 KiB of
  memory from the program's allocator, and a descriptor heap of up to
  4,096 views that only the CPU reads. A view used for the first time
  costs one copy more than before.
  ([#702](https://github.com/Rawframe-Project/maul-rhi/pull/702))
- On Direct3D 12 and Vulkan, a frame whose passes run on several queues
  takes far fewer command lists. A pass that follows one on another queue
  opened a list of its own each time, with a signal, a wait and a call to
  run it. It now does so only when its queue has not waited for that pass,
  or for a later one, in the frame. The frame's end joins the last list in
  the same way. Metal works as before. Measured in a game's frame on a
  GeForce RTX 5080 with driver 617.14 on Direct3D 12, where the lists went
  from 33 to 6. With this change, the tables' and the barriers' together,
  submitting that frame took a median of 1.16 ms, where 0.39.6 took 2.16
  ms and the tables' change alone 1.87 ms. At the 99th percentile it took
  2.8 ms, where 0.39.6 took 6.6 ms. The PC was busy with other work, so
  read the ratio and not the figures. Vulkan was not measured.
  ([#705](https://github.com/Rawframe-Project/maul-rhi/pull/705))
- On Direct3D 12, the barriers before a pass go out in one call. The
  plan's, the buffers' transitions and each new target's move before its
  discard were calls of their own. In the same game's frame the calls went
  from 54 to 47 with as many barriers, and the time they took stayed about
  the same.
  ([#707](https://github.com/Rawframe-Project/maul-rhi/pull/707))
- After a frame unseals a texture or buffer, the passes that use it wait
  only for earlier passes that name a heap, as no other pass can have
  read it undeclared. Since 0.39.6 they waited for every earlier graphics
  and async compute pass. A frame whose earlier passes name no heap no
  longer pays for an unseal, on Metal with a command buffer less.
  ([#699](https://github.com/Rawframe-Project/maul-rhi/pull/699))
- The conformance suite has a new case, `binding.many_tables`, which a
  driver built outside the tree has to pass too: thousands of buffer
  ranges bound in one pass, a table set again, and a buffer made and
  destroyed in each of a few frames.
  ([#702](https://github.com/Rawframe-Project/maul-rhi/pull/702))
- The time that 0.39.6 saves on Direct3D 12 by leaving out buffer
  barriers, which its notes did not give: in `bench_frame` on the same
  card and busy PC, `ResourceBarrier` took 109 us of a frame before and 31
  us after with 400 more buffers that are only read, and 37 us before and
  23 us after without them, the lowest of 12 means each.
  ([#690](https://github.com/Rawframe-Project/maul-rhi/pull/690))

### Fixed

- A texture or buffer that a frame unseals stays unsealed, also when no
  pass the frame keeps uses it after that. Before, it was sealed again in
  the next frame, and a pass writing it there was refused as invalid.
  A driver built outside the tree may now be given a barrier out of the
  sealed state for an object whose `sealed` is false in the frame.
  ([#698](https://github.com/Rawframe-Project/maul-rhi/pull/698))

## [0.39.6](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.5...v0.39.6) (2026-12-23)

Programs, shader cooks and drivers built outside the tree have nothing
to change: the contract, the container format and the SPI stay as they
were. Only a program on Metal that read parts of a transient it never
wrote has to look at the second point below.

### Changed

- On Metal, a frame's transient textures and buffers are kept for the
  frames after it, where each submit made them all anew. The first use
  of new memory costs an Apple GPU milliseconds, so most of what this
  saves is GPU time. On an M5 Pro, the library's own benchmark of a
  game's frame (`bench_frame`) went from 3.7 to 4.9 ms down to 1.66 ms
  on the GPU at 60 frames a second, from 3.5 to 4.6 ms down to 0.64 to
  1.02 ms with one frame after another, and from 0.42 to 0.48 ms down to
  0.33 to 0.36 ms in `mrhiDevice_SubmitFrame`. The poll that sees a
  frame finish went up, from 0.001 to 0.004 ms to 0.013 to 0.018 ms. No
  phone was measured.
  ([#686](https://github.com/Rawframe-Project/maul-rhi/pull/686))
- What a program may see of it, on Metal: a part of a transient that no
  pass of the frame wrote now holds an earlier frame's contents, where
  until now it probably read as zeros. It was undefined before and still
  is, and Vulkan and Direct3D 12 already behave so. A program that relied
  on the zeros has to clear what it reads.
  ([#686](https://github.com/Rawframe-Project/maul-rhi/pull/686))
- What a program holds more of for it, on Metal: a set of transients for
  each frame that overlaps, at most 3, each with at most twice the memory
  of its largest frame of late, and up to three times while a frame of a
  new size runs. The system may take a set's memory back once its frame
  has finished, and a transient that 8 of its set's frames did not use
  goes. The device takes about 0.5 MB more CPU memory at the default
  budgets. A program that takes turns between three or more large frames
  with nothing in common gains little
  ([#688](https://github.com/Rawframe-Project/maul-rhi/issues/688)).
  ([#686](https://github.com/Rawframe-Project/maul-rhi/pull/686))
- On Direct3D 12, a buffer's first use in a command list, and the other
  reads that follow a first read, take no barrier, as Direct3D 12 makes
  these moves by itself. A buffer that is only read, sealed or not, now
  costs none, and one that is written and read costs one at each change.
  In `bench_frame` with 400 more buffers that are only read, a frame
  went from 444 buffer barriers down to 20. The time this saves was not
  measured on a quiet machine.
  ([#690](https://github.com/Rawframe-Project/maul-rhi/pull/690))

### Fixed

- A write to a texture or buffer that the frame unsealed now waits for
  the frame's earlier passes that may have read it through a heap
  undeclared. Before, a pass on another queue was not waited for, on any
  driver with more than one queue, nor on Metal a pass on the same
  queue, so the write could in theory overtake the read. Earlier
  releases have this too. In a frame that unseals an object, the passes
  that use it afterwards, reads too, now wait for the other queues'
  earlier graphics and async compute passes. On Metal each pass that
  first uses such an object takes one more command buffer at most. Other
  frames pay nothing.
  ([#692](https://github.com/Rawframe-Project/maul-rhi/pull/692) and
  [#696](https://github.com/Rawframe-Project/maul-rhi/pull/696))

### Known

- A texture or buffer that a frame unseals, and that no pass the frame
  keeps uses after that, stays sealed. A pass of the next frame that
  writes it is then refused as invalid. Unseal it in the frame that
  writes it. Earlier releases have this too.
  ([#697](https://github.com/Rawframe-Project/maul-rhi/issues/697))

## [0.39.5](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.4...v0.39.5) (2026-12-22)

### Changed

- On Vulkan, a frame's transient images and buffers are kept for the
  frames after it, and so are the image views its targets and bindings
  take, where each submit made them all anew. On an RTX 5080, the
  library's own benchmark of a game's frame (`bench_frame`: 22 passes,
  15 transient textures, 8 of them depth targets, and 2,062 views) went
  from 3.7 to 4.3 ms down to 0.54 to 0.65 ms in
  `mrhiDevice_SubmitFrame`, from 2.3 to 2.8 ms down to about 0.02 ms in
  the poll that sees it finish, and from 0.09 ms to 0.07 ms on the GPU.
  Most of that was binding depth images to their memory and destroying
  them, which this GPU's driver takes about 0.28 ms each for. No tile
  GPU was measured.
  ([#679](https://github.com/Rawframe-Project/maul-rhi/pull/679),
  [#683](https://github.com/Rawframe-Project/maul-rhi/pull/683) and
  [#685](https://github.com/Rawframe-Project/maul-rhi/pull/685))
- What a program holds more of for it, on Vulkan: the transients lie in
  the memory the frames already had, and one goes once 8 frames of its
  frame slot have not used it, or when the frames need a larger block or
  another type of memory. A transient target that a tile GPU keeps on
  chip keeps its lazily allocated memory with it. A device keeps 5,120
  views in all by default, the sum of its `textures` and
  `frameResources` budgets, and one goes with its texture, or once 16
  frames have not used it. The device takes about 0.9 MB more CPU memory
  at the default budgets, and more with a larger `textures` or
  `frameResources`.
  ([#679](https://github.com/Rawframe-Project/maul-rhi/pull/679),
  [#683](https://github.com/Rawframe-Project/maul-rhi/pull/683) and
  [#685](https://github.com/Rawframe-Project/maul-rhi/pull/685))

### Fixed

- On Vulkan, a mip or layer of a transient texture that is first used in
  a later pass than the texture's first, as in a bloom chain, waits for
  what used its memory earlier in the frame. Before, only the part the
  first pass used did, so an earlier resource's writes could in theory
  land in the others. Earlier releases have this too; the other drivers
  do not.
  ([#681](https://github.com/Rawframe-Project/maul-rhi/pull/681))

## [0.39.4](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.3...v0.39.4) (2026-12-22)

### Changed

- On Direct3D 12, a kept transient texture has an aliasing barrier only
  where its memory may have held another resource since its last use.
  0.39.3 gave every texture of a frame one while any two transients
  shared memory, and for up to 24 frames after a frame declared other
  transients. On an RTX 5080, a frame of 158 passes with 15 transient
  textures and 19 buffers went from 0.10 ms to 0.09 ms on the GPU. A
  frame whose transients are placed otherwise than three frames before
  looks for those that share memory, which takes 1.4 µs of CPU time with
  34 transients and 0.3 ms with 600. A device takes 48 KB more CPU
  memory at the default budgets, and more with a larger
  `frameResources`.
  ([#672](https://github.com/Rawframe-Project/maul-rhi/pull/672),
  [#674](https://github.com/Rawframe-Project/maul-rhi/pull/674) and
  [#675](https://github.com/Rawframe-Project/maul-rhi/pull/675))

### Fixed

- On Direct3D 12, a transient buffer placed in memory that another
  resource used in an earlier frame has the aliasing barrier Direct3D
  asks for. Before, only textures had one. A copy queue cannot record
  it, so a transfer pass that first writes such a buffer runs on the
  compute queue in that frame.
  ([#672](https://github.com/Rawframe-Project/maul-rhi/pull/672))

## [0.39.3](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.2...v0.39.3) (2026-12-22)

### Added

- For drivers built outside the tree, the mustpass list
  `conformance/mustpass/spi-23.txt` adds `binding.names`: a shader whose
  functions, a parameter and a member have names that HLSL or Metal
  uses itself, and which reads back which function ran. The SPI stays at
  version 23
  ([#668](https://github.com/Rawframe-Project/maul-rhi/pull/668)).

### Changed

- On Direct3D 12, a frame's transient textures and buffers are kept for
  the frames after it, where each submit made them anew. That costs less
  on the CPU and on the GPU, where the first use of a new texture is
  dear. On an RTX 5080, a frame of 158 passes with targets of 1024 by
  1024 went from 0.44 ms to 0.33 ms in `mrhiDevice_SubmitFrame` and from
  0.18 ms to 0.10 ms on the GPU with 15 transient textures and 19
  buffers, and from 1.3 ms to 0.5 ms and from 1.2 ms to 0.24 ms with 200
  textures. A frame that declares other transients than the last makes
  only those that are new, or all of them when it needs more memory.
  What is kept lies in the memory the frames already had, and goes once
  it is unused for some frames. A device
  takes 576 KB more CPU memory at the default budgets, and more with a
  larger `frameResources`.
  ([#671](https://github.com/Rawframe-Project/maul-rhi/pull/671))

### Fixed

- MSL and DXIL cooked by `tools/mrhi_msl.py` and `tools/mrhi_dxil.py`
  keep a shader's own names apart from those of the language they are
  written in. On Direct3D 12, a shader's own function named like one of
  HLSL's, such as `saturate`, `lerp` or `mad`, was replaced by HLSL's
  without a word, so the shader computed something else than on Vulkan.
  On Metal, a value named like a function it calls, such as
  `level(level)`, made the pipeline fail. Such names are now replaced in
  the native code. Shader cooks see it: cook again any shader with such
  a name, and copy two more files, `tools/shader_names.py` and
  `tools/shader_words.py`, where the tools are copied. A function that
  only shares its name with one of Metal's worked before; it gets
  another name in the MSL too, and computes the same. Metal cannot take
  every name for an entry point: one named like a keyword, or like
  something its own text needs, is refused with a message, since a
  program asks for it by name. Other shaders give the same native code,
  and containers cooked before still load. Each entry is now crossed
  twice, so a cook takes longer.
  ([#668](https://github.com/Rawframe-Project/maul-rhi/pull/668),
  closes [#666](https://github.com/Rawframe-Project/maul-rhi/issues/666)
  and [#667](https://github.com/Rawframe-Project/maul-rhi/issues/667))

## [0.39.2](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.1...v0.39.2) (2026-12-22)

### Added

- For drivers built outside the tree, the mustpass list
  `conformance/mustpass/spi-23.txt` adds `binding.culled_draw`: a
  compute pass writes a list and an indirect draw's instance count, and
  the draw's vertex stage reads storage buffers and textures. The SPI
  stays at version 23. Programs and shader cooks see nothing
  ([#662](https://github.com/Rawframe-Project/maul-rhi/pull/662)).

### Changed

- A frame whose passes declare many resources costs much less CPU time.
  `mrhiAddPass` compared every resource a pass declares with every
  other, and the compile read every declaration of the frame for each
  resource, so both grew with the square of a scene's size. Both now
  grow with the number of declarations, and so does recording: a command
  finds its declaration without reading the pass's others. With 4,000
  buffers read in each of five passes, on an Apple M5 Pro, adding a pass
  went from 1.8 ms to 25 µs and the compile from 19 ms to 0.3 ms; with
  150, from 3.6 µs to 0.6 µs and from 46 µs to 10 µs. What a program is
  refused, the barriers and the frame a driver is handed stay the same.
  A device takes 78 KB more memory at the default budgets, and more with
  larger `frameAccesses` and `frameResources`; a frame still allocates
  nothing. One texture declared part by part, some parts written or in
  different states, still has its parts compared with each other.
  ([#664](https://github.com/Rawframe-Project/maul-rhi/pull/664),
  closes [#663](https://github.com/Rawframe-Project/maul-rhi/issues/663))

## [0.39.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.39.0...v0.39.1) (2026-12-22)

### Changed

- On Vulkan, a program should open a shared texture only from a process
  it trusts. The documentation of `mrhiSharedTexture` said that every
  field is checked as hostile input, but Vulkan gives no way to check
  its two handles, and a handle of something else puts the driver
  outside valid usage. D3D12 and Metal check what their handles name.
  Two processes of one program, such as an editor and the game it runs,
  are inside that boundary. No code changes: the documentation now says
  so, and `contract_version` rises to 53.
  ([#647](https://github.com/Rawframe-Project/maul-rhi/pull/647))

### Fixed

- MSL and DXIL cooked by `tools/mrhi_msl.py` and `tools/mrhi_dxil.py`
  read each value when the SPIR-V does. SPIRV-Cross could write a read
  later than it was made, so a shader computed something else on Metal
  or D3D12 than on Vulkan, in two cases: a value loaded before a loop
  and used in it above a store to its source, and, on Metal, a storage
  texture read before a write to the same texel. Shader cooks see it:
  cook such shaders again to get the fix. Bytes may change where the
  results do not. Containers cooked before still load.
  ([#656](https://github.com/Rawframe-Project/maul-rhi/pull/656),
  closes [#646](https://github.com/Rawframe-Project/maul-rhi/issues/646)
  and [#653](https://github.com/Rawframe-Project/maul-rhi/issues/653))
- On macOS, `mrhiImportSharedTexture` refuses a surface Metal cannot
  make a texture on with `mrhi_errorPlatform`. Before, a peer process
  that sent a surface with unaligned rows aborted the importing process.
  A surface with another pixel format or with planes is refused too, and
  one Metal makes no texture on is no longer reported as
  `mrhi_errorCapacity`. What a Maul RHI program exports opens as before.
  ([#649](https://github.com/Rawframe-Project/maul-rhi/pull/649),
  closes [#644](https://github.com/Rawframe-Project/maul-rhi/issues/644))
- On Direct3D 12, `mrhiImportSharedTexture` refuses memory whose layout
  or flags no Maul RHI program makes, such as a row-major texture, with
  `mrhi_errorPlatform`. Before, it opened such memory and sampled and
  copied it as its own.
  ([#648](https://github.com/Rawframe-Project/maul-rhi/pull/648),
  closes [#642](https://github.com/Rawframe-Project/maul-rhi/issues/642))
- `tools/ci_agility.sh` unpacks the Agility SDK with Windows' own `tar`.
  GitHub's newer `windows-2025` images have no `unzip` in Git Bash, so
  the script failed there, also for a library that runs it from the tag
  it fetches.
  ([#654](https://github.com/Rawframe-Project/maul-rhi/pull/654),
  closes [#652](https://github.com/Rawframe-Project/maul-rhi/issues/652))

## [0.39.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.38.2...v0.39.0) (2026-12-05)

### Changed

- **Breaking, for programs that open shared textures:**
  `mrhiImportSharedTexture` returns `mrhi_errorFormat`, not
  `mrhi_errorInvalid`, for a malformed description, and a handle that
  names nothing now counts as one. The description comes from the other
  process, so neither that refusal nor an export the device has open
  already (still `mrhi_errorState`) counts a misuse any more: before,
  the peer process moved the importer's misuse counter. Both refusals
  still record their diagnostics, `mrhi_diagnosticSharedTextureDef` and
  `mrhi_diagnosticSharedOpen`. `mrhi_errorInvalid` and a misuse stay
  for what the program itself passes: a NULL argument, a def without
  its cookie, or a label that is not UTF-8. A program that branched on
  `mrhi_errorInvalid` from this call should check `mrhi_errorFormat`.
  Shader cooks and drivers built outside the tree see nothing: the SPI
  is unchanged. `contract_version` rises to 52.
  ([#640](https://github.com/Rawframe-Project/maul-rhi/pull/640),
  closes [#638](https://github.com/Rawframe-Project/maul-rhi/issues/638))

## [0.38.2](https://github.com/Rawframe-Project/maul-rhi/compare/v0.38.1...v0.38.2) (2026-12-05)

### Fixed

- On Direct3D 12, a search lists an adapter only if it can load every
  storage format of the floor. The driver binds read-only storage
  textures as unordered access views, so reading one is a typed UAV
  load, which D3D12 guarantees only for `r32float`, `r32uint` and
  `r32sint`. An adapter is now listed only if it reports typed UAV
  loads and stores for `rgba8unorm`, `rgba16float`, `r32float`,
  `rg32float`, `rgba32float`, `r32uint` and `r32sint`. Before, a
  shader reading such a binding on an adapter that lacked one of them
  reached a load the device does not support. WARP reports all of them.
  ([#632](https://github.com/Rawframe-Project/maul-rhi/pull/632),
  closes [#629](https://github.com/Rawframe-Project/maul-rhi/issues/629))
- Metal no longer fuses a multiply and an add in cooked MSL.
  Metal's compiler turns `a * b + c` into a fused multiply-add,
  even under `MTLMathModeSafe`, so Metal rounded differently from the
  other APIs. Every entry's MSL from `tools/mrhi_msl.py` now opens with
  `#pragma clang fp contract(off)`, and the stamp check refuses a
  committed container whose MSL lacks it, as it refuses DXIL built
  without `-Gis`. All committed containers are regenerated. Shader
  cooks that write their own MSL should open it with the same pragma.
  The container format is unchanged.
  ([#634](https://github.com/Rawframe-Project/maul-rhi/pull/634),
  closes [#630](https://github.com/Rawframe-Project/maul-rhi/issues/630))
- Metal compiles MSL with the precise math functions as well as the
  safe math mode, so Metal results change: the safe mode alone left
  the functions fast, and `sqrt` was a unit in the last place off on
  28% of the normal inputs measured, where the other APIs round
  correctly. Where Metal has the option (macOS 15 and iOS 18 on) the
  driver sets `mathFloatingPointFunctions` to precise; before those
  versions fast math is off, which already selects the precise
  functions. A cook that builds a metallib should pass
  `-fmetal-math-fp32-functions=precise` beside
  `-fmetal-math-mode=safe`.
  ([#637](https://github.com/Rawframe-Project/maul-rhi/pull/637),
  closes [#636](https://github.com/Rawframe-Project/maul-rhi/issues/636))

## [0.38.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.38.0...v0.38.1) (2026-12-05)

### Fixed

- Parsing a shader container no longer compares every pair of an
  entry's interface records. A valid container of 4096 entries that
  each named the same 4096 inputs took about 3.4·10¹⁰ comparisons, and
  `mrhiCreateShader` parses before any limit check, so a container
  from an untrusted source could hold the call for minutes (228 s in a
  Windows debug build). Each section's records are now sorted by
  location once, and each entry's range is checked in time linear in
  its length. The format and the containers the parse accepts are
  unchanged.
  ([#625](https://github.com/Rawframe-Project/maul-rhi/pull/625),
  closes [#622](https://github.com/Rawframe-Project/maul-rhi/issues/622))
- On Vulkan, `interStageVariables` leaves room for the position
  built-in, which Vulkan counts against `maxVertexOutputComponents` and
  `maxFragmentInputComponents`. Every Vulkan adapter now reports one
  variable fewer (31 instead of 32 on lavapipe and most desktop GPUs),
  and a device with Vulkan's least, 64 components, falls below the
  floor of 16 and is no longer listed.
  ([#624](https://github.com/Rawframe-Project/maul-rhi/pull/624),
  closes [#621](https://github.com/Rawframe-Project/maul-rhi/issues/621))
- On Vulkan, `textureDimension2d` is the smallest of
  `maxImageDimension2D`, `maxImageDimensionCube`, `maxFramebufferWidth`,
  `maxFramebufferHeight` and `maxViewportDimensions`, since the limit
  also bounds cube textures, render targets and viewports. Before, a
  device whose cube, framebuffer or viewport limit was below its 2D
  image limit was handed sizes past it.
  ([#626](https://github.com/Rawframe-Project/maul-rhi/pull/626),
  closes [#623](https://github.com/Rawframe-Project/maul-rhi/issues/623))

## [0.38.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.37.0...v0.38.0) (2026-12-05)

### Added

- The `shared_viewport` sample shows a viewport that another process
  renders. It starts itself again as a consumer, moves each shared
  texture's handles into it (NT handles with `DuplicateHandle` on
  Windows, mach port rights in a mach message on macOS, file
  descriptors with `SCM_RIGHTS` elsewhere), and passes each texture's
  turn back and forth with `mrhiResource_HandOver` and
  `mrhiTexture_IsSharedReady`, with no GPU waits. On macOS, the
  processes take rights only from each other, by the messages' audit
  tokens. Setting `MAUL_RHI_REQUIRE_SHARING` makes the sample fail when
  the adapter lacks the `sharedTextures` feature; the `windows-d3d12`
  and `metal` test presets set it. It passes on Direct3D 12 (an RTX
  5080 and WARP), on Vulkan on Windows (an RTX 5080) and on Metal (an
  Apple M5 Pro and the paravirtual GPU of the hosted macOS runners).
  The file descriptor path is untested, since no Linux GPU driver on
  hand grants `sharedTextures`
  ([#617](https://github.com/Rawframe-Project/maul-rhi/issues/617)).
  ([#616](https://github.com/Rawframe-Project/maul-rhi/pull/616),
  closes [#543](https://github.com/Rawframe-Project/maul-rhi/issues/543))

## [0.37.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.36.1...v0.37.0) (2026-12-05)

### Added

- The Metal driver grants `bindlessSampling` and `bindlessHeterogeneous`
  on `MTLGPUFamilyMetal3` devices with argument buffers at tier 2, from
  macOS 15 and iOS 18, with a `heapSize` of 65536 and a
  `samplerHeapSize` of 256, as on Direct3D 12. A heap is a buffer of
  8-byte entries that shaders read as an argument buffer. Each encoder
  of a heap pass names the resources the pass declares to Metal. A
  residency set keeps every object a heap entry names resident, and a
  destroyed object is released only once the frames submitted before
  it have finished. On an Apple M5 Pro, the conformance `binding.heaps`
  case passes with the features required, and the `metal_native` and
  `metal_queues` suites pass with it. iOS is untested, since no iOS
  device is available.
  ([#612](https://github.com/Rawframe-Project/maul-rhi/pull/612),
  closes [#5](https://github.com/Rawframe-Project/maul-rhi/issues/5))

## [0.36.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.36.0...v0.36.1) (2026-12-04)

### Fixed

- On Metal, a destroyed object now counts against its kind's budget
  until it is released, once the frames that may still use it have
  finished. Before, a program that made and destroyed objects faster
  than its frames finished could hold more objects than the device's
  budgets allowed and overflow the driver's list of objects waiting to
  be released, which trapped. Making an object past its budget is now
  refused with `mrhi_errorCapacity`, as on Vulkan and D3D12.
  ([#609](https://github.com/Rawframe-Project/maul-rhi/pull/609),
  closes [#607](https://github.com/Rawframe-Project/maul-rhi/issues/607))

## [0.36.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.35.0...v0.36.0) (2026-12-04)

### Changed

- **Breaking:** shader containers are format version 4. A version 3
  container is refused with `mrhi_errorVersion` and must be cooked again
  with this release's `tools/mrhi_container.py` and `tools/mrhi_msl.py`:
  maul-ui re-cooks its committed containers at version 4, and the
  engine re-cooks its `.mrsc` containers when it takes this release.
  The Metal map gains the heaps' buffer indices (bytes 1 and 2, 255 for
  none) and is present whenever a container has MSL or a metallib. An
  entry that reads a heap now carries MSL 3.0, which reads each heap as
  an argument buffer of 8-byte entries. The Metal driver does not grant
  heaps yet, so a container that reads a heap is still refused on Metal.
  ([#606](https://github.com/Rawframe-Project/maul-rhi/pull/606))
- **Breaking:** for drivers built outside the tree, the SPI is version
  23. A container's Metal map may now come with heap uses, and
  `mrhiContainerMetalHeaps` reads the heaps' buffer indices. The
  mustpass list is `conformance/mustpass/spi-23.txt`.
  ([#606](https://github.com/Rawframe-Project/maul-rhi/pull/606))

## [0.35.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.34.0...v0.35.0) (2026-12-04)

### Added

- The Metal driver grants `timestampQuery` on devices with the timestamp
  counter set sampled at stage boundaries, as on Apple silicon: a pass's
  start and end are sampled at its encoders' boundaries and resolved as
  on the other drivers. The conformance, `metal_native` and
  `metal_queues` suites pass with it on an Apple M5 Pro; CI's
  paravirtual device has no such counters, so CI still runs without it.
  ([#605](https://github.com/Rawframe-Project/maul-rhi/pull/605))

### Fixed

- The shader tool pins take the macOS Vulkan SDK's own spirv-cross. Its
  build names its revision as Git describes it from an earlier tag,
  `vulkan-sdk-1.4.335.0-28-ga0fba56c`, which is the commit of the pinned
  tag `vulkan-sdk-1.4.341.0`; `tools/fetch_shader_tools.py`,
  `tools/mrhi_msl.py`, `tools/mrhi_dxil.py` and the generators refused
  it on macOS. Any other revision is still refused. Cooked with the
  macOS SDK, every committed container and kernel is the same bytes as
  on Windows and Linux.
  ([#603](https://github.com/Rawframe-Project/maul-rhi/pull/603))
- `tools/fetch_shader_tools.py` unpacks the Linux SDK's tools on Python
  versions without `TarInfo.replace` (before 3.12 and its 3.8.17,
  3.9.17, 3.10.12 and 3.11.4 backports), such as macOS's own `python3`.
  ([#602](https://github.com/Rawframe-Project/maul-rhi/pull/602))

## [0.34.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.33.0...v0.34.0) (2026-12-04)

### Changed

- In a web build without the test driver, `mrhiGetDiagnosticText` gives
  the code's name, such as `"mrhi_diagnosticNullArgument"`, instead of
  its English sentence; look the name up in `base.h`. The sentences took
  about 17 KB of the 128 KiB wasm budget, which the library had nearly
  reached. Codes, results and every other build are unchanged, and
  programs should compare codes, never texts.
  ([#591](https://github.com/Rawframe-Project/maul-rhi/pull/591))

### Fixed

- A render pipeline whose depth format has no stencil, such as
  `depth32float`, takes stencil read and write masks other than the
  default (`stencilReadMask`, `stencilWriteMask`), which then mean
  nothing, as WebGPU does. `mrhiCreateGraphicsPipeline` refused them
  with `mrhi_errorInvalid`; masks without a depth or stencil format are
  still refused.
  ([#596](https://github.com/Rawframe-Project/maul-rhi/pull/596))
- `tools/check_nodiscard.py` names places with forward slashes on every
  host. On Windows it wrote backslashes, so its self-test failed there
  although the check found the right problems.
  ([#584](https://github.com/Rawframe-Project/maul-rhi/pull/584))

## [0.33.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.32.0...v0.33.0) (2026-12-04)

### Added

- A counted multi-draw without a count resource draws all `maxCount`
  records, on every device and without the `multiDrawIndirectCount`
  feature: `mrhiPass_DrawIndirectCount` and
  `mrhiPass_DrawIndexedIndirectCount` take a null `countResource`. A
  program that draws GPU-written records where no GPU count is
  available, as on the web, makes one call for many draws instead of
  one call per draw. Vulkan draws them in one call where
  `multiDrawIndirect` is enabled, D3D12 with `ExecuteIndirect` and no
  count buffer, Metal from the records in place, and WebGPU one draw per
  record. A counted record may now carry no count, so drivers built
  outside the tree see SPI version 22
  (`conformance/mustpass/spi-22.txt`).
  ([#587](https://github.com/Rawframe-Project/maul-rhi/pull/587))

### Changed

- The contract now says that a timestamp is written only at a pass's
  start and end, never at a draw or a dispatch inside it
  (`timestampQuery`, `mrhi_queryTimestamp`). Every driver already worked
  this way.
  ([#577](https://github.com/Rawframe-Project/maul-rhi/pull/577))
- The Metal driver records timestamps at stage boundaries, but does not
  grant `timestampQuery` yet. It will once the conformance and Metal
  suites have run with timestamps on Apple silicon
  ([#579](https://github.com/Rawframe-Project/maul-rhi/issues/579)).
  ([#577](https://github.com/Rawframe-Project/maul-rhi/pull/577))

### Fixed

- A device's request ids stay right when its 32-bit counter wraps, after
  2^32 requests. The id after `UINT32_MAX` is 1, never the null id; a
  wait on a frame given its token before the wrap waits instead of being
  refused as misuse; the wait for the next notification ends the frame
  submitted first; and a heap entry emptied, or a texture opened from an
  export, just before the wrap is no longer held while later frames run.
  ([#580](https://github.com/Rawframe-Project/maul-rhi/pull/580))
- A container whose storage texture reads `bgra8_unorm` is refused on
  every device. WebGPU never reads `bgra8unorm` through a storage
  texture, but an adapter that stores the format, as Vulkan reports
  wherever it has storage image support, took one. `mrhiCreateShader`
  refuses it with `mrhi_errorFormat`, and `tools/mrhi_container.py` no
  longer cooks it; write-only `bgra8_unorm` is unchanged.
  ([#589](https://github.com/Rawframe-Project/maul-rhi/pull/589))
- `tools/gen_contract.py` names the contract `contract/mrhi.json` in the
  files it generates on every host. On Windows it wrote a backslash, so
  headers and sources generated there differed from the committed ones.
  ([#575](https://github.com/Rawframe-Project/maul-rhi/pull/575))

## [0.32.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.31.0...v0.32.0) (2026-12-03)

### Added

- A program can ask when a surface image reaches the screen, with the
  new `presentTiming` feature.
  ([#555](https://github.com/Rawframe-Project/maul-rhi/pull/555),
  [#557](https://github.com/Rawframe-Project/maul-rhi/pull/557),
  [#560](https://github.com/Rawframe-Project/maul-rhi/pull/560),
  [#562](https://github.com/Rawframe-Project/maul-rhi/pull/562),
  [#569](https://github.com/Rawframe-Project/maul-rhi/pull/569))
  - **Asking.** `mrhiResource_RequestPresentTime` asks, during a frame,
    for one of its surface images. The answer comes once, as a
    `mrhi_devicePresentTimed` record after the frame's
    `mrhi_deviceFrameDone`, often frames later.
    `mrhiRequest_TakePresentTime` reads it as an `mrhiPresentTime`.
  - **The answer.** Its outcome is `mrhi_presentShown`,
    `mrhi_presentSkipped` (a later image replaced it) or
    `mrhi_presentUnknown`. A shown image also has `shownNs`, in the
    host's monotonic nanoseconds (`QueryPerformanceCounter`,
    `CLOCK_MONOTONIC`, `mach_absolute_time`), and `refreshNs`, the
    display's refresh period, or 0 where the refresh varies.
  - **The bound.** Every request is answered within a second of its
    frame finishing, or of its target time when that is later.
  - **The budget.** `presentTimings` (16 by default) bounds the times
    requested and not yet taken.
  - **Vulkan** grants it where the adapter offers
    `VK_EXT_present_timing`, `VK_KHR_present_id2` and
    `VK_KHR_calibrated_timestamps`, and the host's clock can be
    calibrated against. An adopted instance must name
    `VK_KHR_get_surface_capabilities2` for it.
  - **D3D12** grants it on a hardware adapter with an output, from
    DXGI's frame statistics. Where those read all zero, as a windowed
    swapchain's do on some runs, presents are answered unknown.
  - **Metal** does not grant it yet.
  - **The web** never has it, since the browser reports nothing.
- A program can ask for a surface image to be shown no earlier than a
  time, with the new `presentTimingTarget` feature and
  `mrhiResource_SetTargetTime`. The time is in the host's monotonic
  nanoseconds, at most a second ahead; a later time is refused with
  `mrhi_diagnosticPresentTargetHorizon`. Only the test driver grants it
  so far: Vulkan waits for surfaces that present at absolute times,
  and Metal comes later. D3D12 and the web never will.
  ([#564](https://github.com/Rawframe-Project/maul-rhi/pull/564),
  [#567](https://github.com/Rawframe-Project/maul-rhi/pull/567))
- `tools/fetch_shader_tools.py DIR` fetches the pinned shader tools for
  the host from LunarG. It checks the download against the SHA-256
  LunarG publishes before anything in it runs. On Linux it unpacks the
  tools; on macOS it installs them into `DIR` only; on Windows it only
  checks the installer. `python3 tools/shader_tools.py` prints each
  installed tool's identity beside its pin.
  ([#573](https://github.com/Rawframe-Project/maul-rhi/pull/573))

### Changed

- **Shader cooks: the pinned shader tools are now Vulkan SDK
  1.4.341.1's, on every host.** They are glslang 16.2.0, SPIRV-Tools
  v2026.1, spirv-cross `vulkan-sdk-1.4.341.0`, and DXC libdxcompiler
  1.9.0.5180, commit e3554182.
  ([#573](https://github.com/Rawframe-Project/maul-rhi/pull/573))
  - **Why.** The old pins were Ubuntu's spirv-cross package and DXC's
    Linux release, which no Windows or macOS build could match. So
    `tools/mrhi_dxil.py` and `tools/mrhi_msl.py` refused to cook on
    those hosts.
  - **Same bytes on every host.** The SDK's Windows and Linux builds
    cook every committed container and kernel to the same bytes.
  - **What a cook does.** Install the SDK's tools.
    `tools/mrhi_container.py --tools` prints new `tool` lines.
  - **Programs.** The committed containers and kernels were cooked
    again with the new tools, so their bytes changed. The API did not.
- `contract_version` rises to 45. The driver interface is SPI 21: a
  driver built outside the tree answers present times and honors
  target times, and its conformance list is
  `conformance/mustpass/spi-21.txt`.

### Fixed

- The crossing scripts write the MSL and HLSL they pass on with LF line
  ends. Before, MSL cooked on Windows kept spirv-cross's CRLF, so its
  containers differed from those cooked elsewhere.
  ([#573](https://github.com/Rawframe-Project/maul-rhi/pull/573))
- On Windows, the conformance suite's window cases now run with the
  Vulkan driver too, not only with D3D12.
  ([#559](https://github.com/Rawframe-Project/maul-rhi/pull/559))

## [0.31.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.30.0...v0.31.0) (2026-11-29)

### Added

- Vulkan and Metal share textures between processes, as D3D12 has since
  0.30.0, so the `sharedTextures` feature is now granted on all three
  native APIs. The API is unchanged; `docs/user/shared-textures.md` says
  where each driver grants it.
  ([#550](https://github.com/Rawframe-Project/maul-rhi/pull/550),
  [#552](https://github.com/Rawframe-Project/maul-rhi/pull/552))
  - **Vulkan:** granted on an adapter whose driver exports and imports
    memory and timeline semaphores as opaque handles. It uses NT handles
    on Windows (`VK_KHR_external_memory_win32`,
    `VK_KHR_external_semaphore_win32`) and file descriptors elsewhere
    (their `_fd` twins). A texture is shared only between devices of the
    same GPU and driver; a description from another adapter is
    `mrhi_errorUnsupported`. A pass that uses a shared texture runs on
    the graphics queue. The library duplicates a file descriptor before
    importing it, so the program's own stays open for it to close.
    lavapipe exports no semaphore and does not grant the feature.
  - **Metal:** granted on every macOS device, not on iOS. The texture
    lives on an IOSurface, and both handles are mach port send rights,
    which the program moves in a mach message and deallocates. The
    other side sees a turn handed over as soon as the GPU finishes the
    frame: 17 µs after submission at the median on an Apple M5 Pro.

### Changed

- The contract documents the macOS handles of `mrhiSharedTexture` as
  mach port send rights of IOSurfaces: the timeline is an IOSurface whose
  first 8 bytes hold its value, not an `MTLSharedEvent`. No release
  granted the feature on Metal before. `contract_version` rises to 42.
  ([#550](https://github.com/Rawframe-Project/maul-rhi/pull/550),
  [#552](https://github.com/Rawframe-Project/maul-rhi/pull/552))

### Fixed

- The library builds with the macOS 27 SDK (Xcode 27.2), which
  deprecates `MTLGPUFamilyMac2`. Before, the deprecation warnings
  failed the build. Adapters and features are unchanged on Apple GPUs,
  and on every Mac GPU from macOS 13 on, the paravirtual GPU of macOS
  virtual machines among them. Before macOS 13, a Mac GPU outside the
  Apple families no longer reports `subgroups` and `shaderInt64`.
  ([#553](https://github.com/Rawframe-Project/maul-rhi/pull/553))
- On Vulkan, ending a device no longer destroys adopted images
  (`mrhiTextureVulkanAdopt`) that are still alive, as
  `docs/user/native-interop.md` promised. It also frees the dedicated
  memory of buffers and textures still alive, which leaked before.
  ([#548](https://github.com/Rawframe-Project/maul-rhi/pull/548))

## [0.30.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.29.0...v0.30.0) (2026-11-29)

### Added

- Textures shared between processes, in turns. On a device granted the
  new `sharedTextures` feature, a texture made with the new
  `mrhi_textureShared` usage is described by `mrhiTexture_ExportShared`:
  plain data with two handles the program owns, to the texture's memory
  and to its timeline, which the program moves to one other process.
  That process opens it with `mrhiImportSharedTexture`, once per export.
  The two sides take turns: `mrhiTexture_IsSharedReady` says without
  waiting whether a side's turn has begun, a frame uses the texture only
  in its side's turn, and `mrhiResource_HandOver` gives the turn to the
  other side when the frame finishes, also for a texture none of the
  frame's passes used. No frame waits on the other process. A shared
  texture is 2D, of one mip, layer and sample, in `rgba8Unorm`,
  `rgba8UnormSrgb`, `bgra8Unorm`, `bgra8UnormSrgb` or `rgba16Float`,
  with no view formats, and not transient; a surface config refuses the
  usage. Every field of a description is checked as hostile input.
  Five diagnostics name the refusals, from `mrhi_diagnosticTextureShared`
  to `mrhi_diagnosticSharedOpen`. The D3D12 driver grants the feature on
  every adapter; Vulkan and Metal follow in later releases, and WebGPU
  does not grant it. `docs/user/shared-textures.md` describes it.
  ([#544](https://github.com/Rawframe-Project/maul-rhi/pull/544),
  [#545](https://github.com/Rawframe-Project/maul-rhi/pull/545))
- On Vulkan adapters with a compute family without graphics, or a
  family that only transfers, async compute and transfer passes run on
  those queues and overlap graphics work. Before, every pass ran on one
  queue. A native pass, and a pass that uses a depth or stencil texture,
  a surface image or an adopted texture, still runs on the graphics
  queue. The API is unchanged.
  ([#541](https://github.com/Rawframe-Project/maul-rhi/pull/541))

### Changed

- **Breaking:** the texture usage bit 0x40, which `mrhiCreateTexture`
  refused as unknown with `mrhi_errorInvalid`, is now
  `mrhi_textureShared`. A program that set it now gets a shared texture,
  or `mrhi_errorUnsupported` on a device without `sharedTextures`, or
  `mrhi_errorInvalid` for a texture that cannot be shared.
  ([#544](https://github.com/Rawframe-Project/maul-rhi/pull/544))
- **Breaking:** shader containers are format version 3. A version 2
  container is refused with `mrhi_errorVersion` and must be cooked again
  with this release's `tools/mrhi_container.py`: maul-ui and maul-vfx
  regenerate their committed containers. `mrhiShaderBuiltins` gains
  `builtin_subgroup_invocation_id` (0x80) and `builtin_subgroup_size`
  (0x100), taken only on a fragment entry and counted toward the
  inter-stage variables limit as WebGPU counts them, and
  `builtin_workgroup_index` (0x200) and `builtin_global_invocation_index`
  (0x400), taken only on a compute entry. `mrhiPass_Dispatch` refuses a
  dispatch whose workgroups, or invocations, pass 2^32 - 1 for the
  flattened index its entry reads, with `mrhi_errorInvalid` and the new
  `mrhi_diagnosticDispatchIndexRange`, as WebGPU refuses it. The cook
  tool refuses a `read_write` storage texture outside `r32_float`,
  `r32_uint` and `r32_sint`, which the library refused only at load.
  `contract_version` rises to 41.
  ([#521](https://github.com/Rawframe-Project/maul-rhi/pull/521))
- **Breaking:** for shader cooks, `tools/mrhi_dxil.py` and
  `tools/mrhi_msl.py` refuse a `spirv-cross` or `dxc` other than the
  release's pin, naming the installed and the pinned one. Before, they
  ran whichever was on the path. Install the pinned tools, which
  `docs/operations/development.md` lists; `mrhi_container.py --tools`
  prints the pins, for a cook to keep in its own stamp.
  ([#536](https://github.com/Rawframe-Project/maul-rhi/pull/536))
- **Breaking:** for drivers built outside the tree, the SPI is version
  20. The device vtable gains `exportTexture`, `importTexture` and
  `sharedReady`, called only on a device granted `sharedTextures`;
  `mrhiDriverResource` gains `sharedWait`, the turn's value a frame's
  shared texture has reached when the core imports it, and
  `sharedSignal`, the value a hand-over signals, reached by the time the
  core sees the frame finish. The builtin values above reach drivers
  too. The mustpass list is `conformance/mustpass/spi-20.txt`, which adds
  `api.shared_textures` and `binding.dispatch_past_limit`.
  ([#521](https://github.com/Rawframe-Project/maul-rhi/pull/521),
  [#534](https://github.com/Rawframe-Project/maul-rhi/pull/534),
  [#544](https://github.com/Rawframe-Project/maul-rhi/pull/544))

### Fixed

- An indirect dispatch whose counts, read on the GPU, pass
  `workgroupsPerDimension`, or pass its entry's flattened index, does
  nothing on Vulkan, D3D12 and Metal, as WebGPU's
  `dispatchWorkgroupsIndirect` does and `docs/user/frames.md` promised.
  Before, those drivers ran it: 70000 workgroups ran on an RTX 5080 and
  on lavapipe.
  ([#525](https://github.com/Rawframe-Project/maul-rhi/pull/525),
  [#530](https://github.com/Rawframe-Project/maul-rhi/pull/530),
  [#532](https://github.com/Rawframe-Project/maul-rhi/pull/532),
  [#534](https://github.com/Rawframe-Project/maul-rhi/pull/534))
- Two dispatches of one compute pass that read and write one resource
  run in order on Vulkan and D3D12, as WebGPU makes each dispatch a
  usage scope of its own. Before, nothing stood between them, and an
  RTX 5080 and an AMD integrated GPU overlapped them; WARP and lavapipe
  happen to run them in order.
  ([#537](https://github.com/Rawframe-Project/maul-rhi/pull/537),
  [#540](https://github.com/Rawframe-Project/maul-rhi/pull/540))
- Pipeline statistics give the geometry and tessellation counters as 0
  on Vulkan and D3D12, as the contract says. Before, AMD's driver
  counted a geometry invocation for each draw though no pipeline has
  that stage.
  ([#537](https://github.com/Rawframe-Project/maul-rhi/pull/537),
  [#540](https://github.com/Rawframe-Project/maul-rhi/pull/540))
- Finding adapters no longer hangs where a Vulkan driver reports its
  per-stage descriptor limits as `UINT32_MAX`, as AMD's proprietary
  24.10.24 does. Fitting those limits never ended there.
  ([#539](https://github.com/Rawframe-Project/maul-rhi/pull/539))

## [0.29.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.28.1...v0.29.0) (2026-11-08)

### Changed

- **Breaking:** `mrhiCreateDevice` refuses a `frameAccesses` budget
  past `UINT32_MAX` less `frameResources` with `mrhi_errorInvalid`.
  Before, at such a budget the library's own uses of a frame's fresh
  resources wrapped to index 0 and overwrote the program's first use.
  The contract now also documents the `framePasses` and `frameBarriers`
  bounds it already refused. `contract_version` rises to 40.
  ([#509](https://github.com/Rawframe-Project/maul-rhi/pull/509))
- **Breaking:** where `size_t` is 32 bits (the web builds),
  `mrhiCreateDevice` refuses budgets whose staging, pipeline vertex or
  pass vertex tables pass `size_t` with `mrhi_errorCapacity`, before
  asking the allocator. Before, such a table was laid out smaller than
  its count and the device wrote past its own block: on the web, 2
  frames of 2^31 upload bytes made a staging of 0 bytes. A def whose
  frame planning parts pass `UINT32_MAX` is refused with
  `mrhi_errorCapacity` on every build; before, the device kept fewer
  parts than its budgets need and could refuse a frame within them.
  ([#509](https://github.com/Rawframe-Project/maul-rhi/pull/509))

### Fixed

- `mrhiPass_Draw` and `mrhiPass_DrawIndexed` refuse a draw whose
  vertex reach passes 64 bits with `mrhi_errorInvalid` and
  `mrhi_diagnosticVertexBufferTooSmall`, as they refuse a buffer too
  small. Before, the stride times the vertices could wrap and come out
  within the buffer, and the draw was recorded with the driver told to
  read past it. Only a device whose driver reports a `vertexStride`
  limit far above WebGPU's 2048 can make such a pipeline: the test
  driver can, and so can a driver built outside the tree.
  ([#507](https://github.com/Rawframe-Project/maul-rhi/pull/507))
- The Vulkan and D3D12 drivers check the counts they size from the
  device's budgets, refusing the device with `mrhi_errorCapacity` where
  one passes its width. Before, such a count could wrap and lay a table
  or a descriptor heap out smaller than the driver then indexed it.
  Only budgets the core cannot hold today reach these checks. The SPI
  stays 18. ([#512](https://github.com/Rawframe-Project/maul-rhi/pull/512))

## [0.28.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.28.0...v0.28.1) (2026-11-05)

### Fixed

- `mrhiPass_ReadTexture` refuses a texture read whose bytes in the
  readback ring pass 64 bits with `mrhi_errorCapacity` and
  `mrhi_diagnosticReadbackBytes`. Before, the row pitch times the rows
  went unchecked and could wrap to 0, so such a read fit any ring and
  was recorded with a ring share that did not describe the copy. Only a
  device whose driver reports texture limits that large can make such a
  texture: the test driver can, and so can a driver built outside the
  tree; the native drivers' limits keep rows far below it.
  ([#502](https://github.com/Rawframe-Project/maul-rhi/pull/502))
- The test driver and the validation layer (`MAUL_RHI_VALIDATION`),
  which walk every frame a driver is handed, stop the walk at two
  faults that left later reads unsafe: an upload whose source lies past
  the frame's staging, and a pass with more color targets than
  `MRHI_MAX_COLOR_TARGETS`. Before, they counted the fault and then read
  past the staging or past the pass's color targets.
  ([#495](https://github.com/Rawframe-Project/maul-rhi/pull/495))
- The same walk counts a fault for a texture copy whose staging or
  readback ring side passes 64 bits. Before, its size wrapped, could
  come out small or 0, and passed the range check, so the fault went
  unreported. ([#499](https://github.com/Rawframe-Project/maul-rhi/pull/499))

## [0.28.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.27.0...v0.28.0) (2026-11-05)

### Changed

- **Breaking:** on a device with `rg11b10Renderable`, rg11b10ufloat
  blends and takes 4 samples, as WebGPU's `rg11b10ufloat-renderable`
  allows. `mrhiAdapter_GetFormatCaps` reports `blending` and 1 and 4
  samples for it, `mrhiCreateTexture` makes a 4-sample rg11b10ufloat
  texture, a pass resolves one, and `mrhiCreateGraphicsPipeline` takes
  a blended rg11b10ufloat target. Before, the caps reported `blending`
  false and `sampleCounts` 1, and those calls were refused with
  `mrhi_errorUnsupported`. The WebGPU, Metal and D3D12 drivers and the
  test driver change; the Vulkan driver reads the format's own
  properties as before. A device without the feature is unchanged. The
  SPI stays 18. `contract_version` rises to 39.
  ([#491](https://github.com/Rawframe-Project/maul-rhi/pull/491))

### Fixed

- `MRHI_NODISCARD` is `[[nodiscard]]` in C under GCC 14's C23, which
  reports `__STDC_VERSION__` as `202000L`, so a program built that way
  now gets a warning when it drops a status. Before, the macro was
  empty there. It now takes the attribute in any C dialect after C17
  whose compiler has it; C17 and older dialects and C++ are unchanged.
  ([#487](https://github.com/Rawframe-Project/maul-rhi/pull/487))

## [0.27.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.26.0...v0.27.0) (2026-11-04)

### Changed

- **Breaking:** `mrhiCreateGraphicsPipeline` refuses a blend that reads
  the second source beside more than one color target with
  `mrhi_errorInvalid`, on every device, as WebGPU refuses it. Before, it
  returned `mrhi_errorUnsupported` for that state when the fragment
  entry had a second source, with or without `dualSourceBlending`, and
  `mrhi_errorFormat` when the entry had none. Dual-source blending
  without the feature, on one target, is still `mrhi_errorUnsupported`,
  which the contract now names. Shader cooks and drivers see no change,
  and the SPI is untouched. `contract_version` rises to 38.
  ([#467](https://github.com/Rawframe-Project/maul-rhi/pull/467))

## [0.26.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.25.0...v0.26.0) (2026-11-04)

### Changed

- **Breaking:** `mrhiPass_SetRootBlock` takes a write of no bytes at an
  offset that is a multiple of 4 within the device's root block, as
  WebGPU's `setImmediates` does, and records nothing for it. Its bytes
  may then be NULL. Before, such a write was refused with
  `mrhi_errorInvalid`, counted as `mrhi_diagnosticRootBlock`. An empty
  write is still refused at an offset that is not a multiple of 4, past
  the root block, in a transfer pass, or in a pass that found the
  frame's commands full. Drivers built outside the tree see no change,
  since no driver receives an empty write, and the SPI stays 18.
  `contract_version` rises to 37.
  ([#448](https://github.com/Rawframe-Project/maul-rhi/pull/448))

## [0.25.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.24.0...v0.25.0) (2026-11-03)

### Changed

- **Breaking:** `mrhiPass_DrawIndexed`, `mrhiPass_DrawIndexedIndirect`
  and `mrhiPass_DrawIndexedIndirectCount` refuse, with
  `mrhi_errorState`, an indexed draw with a strip pipeline whose
  `stripIndexFormat` is `mrhi_indexNone`, as WebGPU refuses it. Before,
  such a draw was taken with an index buffer of either width. The
  pipeline's non-indexed draws are taken as before. Give a strip
  pipeline drawn with indices the strip index format of its index
  buffer. Drivers built outside the tree see no change, since no driver
  receives such a draw, and the SPI stays 18. The contract and the
  container format are unchanged.
  ([#438](https://github.com/Rawframe-Project/maul-rhi/pull/438))

## [0.24.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.23.1...v0.24.0) (2026-11-02)

### Changed

- **Breaking:** `mrhiAddPass` refuses, with `mrhi_errorInvalid`, a depth
  target whose format has no stencil, such as
  `mrhi_formatDepth32Float`, when its stencil operations are not keep
  and keep, as WebGPU gives such a target no stencil operations. Before,
  they were accepted and ignored on every driver. Keep and keep, the
  defaults, stand for none given. Drivers built outside the tree see no
  change, and the SPI stays 18. `contract_version` rises to 36.
  ([#412](https://github.com/Rawframe-Project/maul-rhi/pull/412))

## [0.23.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.23.0...v0.23.1) (2026-11-02)

### Fixed

- `mrhiCreateQuerySet` takes a query set of 0 queries, as WebGPU's
  `createQuerySet` does. Before, it was refused on every driver with
  `mrhi_errorInvalid`, counted as `mrhi_diagnosticQuerySetDef`. No pass
  writes or resolves a query of such a set. It holds none of the
  device's `queries` budget, and drivers are still handed a set of at
  least one query. `contract_version` rises to 35.
  ([#407](https://github.com/Rawframe-Project/maul-rhi/pull/407))

## [0.23.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.22.0...v0.23.0) (2026-11-02)

### Changed

- **Breaking:** `mrhiCreateBuffer` and `mrhiDeclareBuffer` take a buffer
  of any size up to the device's `bufferBytes`, 0 and sizes not a
  multiple of 4 included, as WebGPU's `createBuffer` does. Copies,
  clears, reads, writes and binding ranges still keep to multiples of 4,
  checked against the program's size. Before, such a buffer was refused
  on every driver with `mrhi_errorInvalid`, counted as
  `mrhi_diagnosticBufferSize`, which is removed. Drivers built outside
  the tree must be rebuilt for SPI version 18; they are still handed
  buffers in whole fours of at least 4. The mustpass list is
  `conformance/mustpass/spi-18.txt`. `contract_version` rises to 34.
  ([#404](https://github.com/Rawframe-Project/maul-rhi/pull/404))

## [0.22.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.21.0...v0.22.0) (2026-11-02)

### Changed

- **Breaking:** `mrhiCreateTexture` takes a `mrhi_textureCubeArray`
  texture of any count of six or more square layers, as WebGPU puts the
  sixes on the view, not the texture. Its views still take 6 layers for
  a cube and a multiple of 6 for a cube array, within the texture, so a
  7-layer texture takes a cube of any six layers in a row. Before, such
  a texture was refused unless its layers were a multiple of 6, with
  `mrhi_errorInvalid`, counted as `mrhi_diagnosticTextureSize`. On
  Metal, a cube array whose layers are not a multiple of 6 is a 2D
  array texture viewed as cubes. Drivers built outside the tree must be
  rebuilt for SPI version 17, and may be handed such a texture; the
  mustpass list is `conformance/mustpass/spi-17.txt`.
  `contract_version` rises to 33.
  ([#397](https://github.com/Rawframe-Project/maul-rhi/pull/397))
- **Breaking:** `mrhiCreateSampler` takes any `maxAnisotropy` of 1 or
  more, with every filter linear above 1, as WebGPU's `createSampler`
  does. The drivers clamp it to what the device takes: D3D12 and Metal
  to 16, Vulkan to the device's `maxSamplerAnisotropy`, and WebGPU
  leaves it to the browser. Before, a value above 16 was refused on
  every driver with `mrhi_errorInvalid`, counted as
  `mrhi_diagnosticSamplerDef`. Drivers built outside the tree may be
  handed such a value and must clamp it.
  ([#400](https://github.com/Rawframe-Project/maul-rhi/pull/400))

## [0.21.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.20.0...v0.21.0) (2026-11-02)

### Changed

- **Breaking:** a texture def or surface config may list its own format
  among its view formats, as WebGPU's `createTexture` and `configure`
  allow:
  - `mrhiCreateTexture` takes a texture def listing the texture's own
    format as well as its sRGB or linear twin. A transient texture
    still lists none, so one listing its own format stays refused, and
    the frame graph makes no declared texture listing it transient.
  - `mrhiDevice_ConfigureSurface` takes a config listing its color
    format, on a surface without twin views too.

  Before, both were refused on every driver with `mrhi_errorInvalid`,
  counted as `mrhi_diagnosticTextureViewFormats` and
  `mrhi_diagnosticSurfaceConfig`. Drivers built outside the tree must
  be rebuilt for SPI version 16, and may be handed such an entry; the
  mustpass list is `conformance/mustpass/spi-16.txt`.
  `contract_version` rises to 32.
  ([#386](https://github.com/Rawframe-Project/maul-rhi/pull/386))

## [0.20.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.19.0...v0.20.0) (2026-11-01)

### Changed

- **Breaking:** `mrhiCreateSampler` refuses an infinite `lodMin` or
  `lodMax` with `mrhi_errorInvalid`, counted as
  `mrhi_diagnosticSamplerDef`, as WebGPU's `createSampler` never takes
  one. Before, Vulkan, D3D12 and Metal took such a sampler, and the
  WebGPU driver passed it on to the browser.
  ([#377](https://github.com/Rawframe-Project/maul-rhi/pull/377))
- **Breaking:** `mrhiCreateView` refuses two views WebGPU refuses, with
  `mrhi_errorInvalid`, counted as `mrhi_diagnosticViewRange`:
  - a 2D array view of a multisampled texture;
  - a view of a transient texture without all of the texture's usages.
    A usage of 0 still resolves to all of them.

  Binding a texture through a table resolves its view the same way, so
  such a binding is refused too. Before, both views were made on every
  driver, and the browser refused the first.
  ([#378](https://github.com/Rawframe-Project/maul-rhi/pull/378))
- **Breaking:** textures follow WebGPU's `createTexture` rules:
  - `mrhiCreateTexture` and `mrhiDeclareTexture` refuse a 3D texture of
    a depth or stencil format with `mrhi_errorInvalid`, counted as
    `mrhi_diagnosticTextureSize`, as for a compressed volume.
  - `mrhiCreateTexture` refuses a transient texture that is not one 2D
    layer of one mip without view formats, with `mrhi_errorInvalid`,
    counted as `mrhi_diagnosticTextureUsage`. A 2D array of one layer
    qualifies.
  - The frame graph makes a declared texture transient only with that
    shape. On Vulkan and Metal, a declared texture of several mips or
    layers, or with a view format in a later entry, now takes frame
    memory where it was kept on chip.

  Before, the core took a 3D depth or stencil texture and checked only
  a transient texture's usages, and the plan checked only the first
  view format entry.
  ([#379](https://github.com/Rawframe-Project/maul-rhi/pull/379))

### Fixed

- The WebGPU driver and Metal surfaces read every view format entry, as
  the contract says unused entries may be anywhere. Before, WebGPU
  stopped at the first unused entry, so a view in the sRGB twin listed
  after one was refused by the browser, for textures and canvases alike.
  A Metal surface's drawables were framebuffer-only when the first entry
  was unused, whatever the others named.
  ([#381](https://github.com/Rawframe-Project/maul-rhi/pull/381))

## [0.19.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.18.0...v0.19.0) (2026-11-01)

### Changed

- **Breaking:** every draw checks the device's `tablesPlusVertexBuffers`
  limit, as WebGPU checks `maxBindGroupsPlusVertexBuffers` at each draw.
  The highest table set plus one and the highest vertex buffer slot set
  plus one must together stay within it, even for slots the pipeline
  does not read. Before, the core checked the limit only against a
  pipeline's own tables and vertex buffers, when the pipeline was made.
  - Past the device's limit within the adapter's is
    `mrhi_errorCapacity`, past the adapter's `mrhi_errorUnsupported`,
    both naming `mrhi_diagnosticLimitTablesPlusVertexBuffers`.
  - The direct, indexed, indirect and counted draws are checked alike.

  ([#367](https://github.com/Rawframe-Project/maul-rhi/pull/367))

### Fixed

- `mrhiPass_SetViewport` compares a viewport's far edges, `x + width`
  and `y + height`, with the range exactly, as WebGPU does. Before, the
  core added them as floats, so a sum just past the range could round
  onto its edge: on a device with `textureDimension2d` 8192,
  `x = 8191 + 2^-11` with `width = 8192` was accepted. Such a viewport
  is now refused like any other past the range.
  ([#369](https://github.com/Rawframe-Project/maul-rhi/pull/369))
- Each pass starts with its root block zeroed on every driver, as
  `docs/user/shaders.md` promises, and bytes written before the pass
  sets a pipeline are kept for it. Before:
  - WebGPU sent immediates only for bytes a pass wrote, so a pass that
    drew without `mrhiPass_SetRootBlock` failed its frame in Chrome;
  - Vulkan and D3D12 set only the bytes a pass wrote, and a write
    before any pipeline stopped the driver;
  - Metal zeroed the block once per frame, so a pass that wrote none
    saw the last pass's bytes.

  On Vulkan, `rootBlockBytes` is now at most 256, the most a container's
  root block holds. Before, it was the adapter's `maxPushConstantsSize`,
  so a device could ask for up to 4096 bytes no container can use.
  ([#371](https://github.com/Rawframe-Project/maul-rhi/pull/371))

## [0.18.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.17.0...v0.18.0) (2026-11-01)

### Changed

- **Breaking:** `mrhiAddPass` refuses a pass whose color targets' bytes
  per sample pass the device's `colorBytesPerSample` limit, as WebGPU's
  `beginRenderPass` does. Before, the core applied the limit to a
  pipeline's targets but not to a pass, so eight `rgba8unorm` targets,
  64 bytes, were accepted at the default limit of 32.
  - The sum is WebGPU's: the render target bytes of each target's view
    format, each from a multiple of its component alignment, in the
    targets' order, skipping null targets.
  - Past the device's limit within the adapter's is
    `mrhi_errorCapacity`, past the adapter's `mrhi_errorUnsupported`,
    both naming `mrhi_diagnosticLimitColorBytesPerSample` as a pipeline
    past it does.

  ([#353](https://github.com/Rawframe-Project/maul-rhi/pull/353))
- **Breaking:** `mrhiAddPass` refuses a transient texture
  (`mrhi_textureTransient`) where WebGPU's `beginRenderPass` does, with
  `mrhi_errorInvalid` counted as `mrhi_diagnosticPassUses`:
  - as a color target, unless it loads `mrhi_loadClear` and stores
    `mrhi_storeDiscard`;
  - as a depth target, unless its depth does both, and its stencil too
    if the format has one;
  - as a resolve target.

  A transient texture's contents live only in its pass, so nothing can
  be loaded from it or kept in it.
  ([#355](https://github.com/Rawframe-Project/maul-rhi/pull/355))
- **Breaking:** `mrhiAddPass` refuses two resolves that WebGPU's
  `beginRenderPass` refuses, with `mrhi_errorInvalid` counted as
  `mrhi_diagnosticPassUses`:
  - a resolve of a format WebGPU does not resolve: `r32float`,
    `rg32float`, `rgba32float`, `r32uint` and `r32sint`;
  - a resolve into a 3D texture's slice.

  A multisampled target of such a format, without a resolve, stays
  allowed where the adapter reports it, and a 3D slice stays a valid
  target. Before, on an adapter that multisamples `r32uint` or
  `r32sint`, as lavapipe does, the Vulkan driver's resolve broke
  `VUID-VkRenderingAttachmentInfo-imageView-06130`.
  ([#358](https://github.com/Rawframe-Project/maul-rhi/pull/358))
- **Breaking:** a pipeline's constant values convert to their
  constants' types as WebGPU converts them. Before,
  `mrhiCreateComputePipeline` and `mrhiCreateGraphicsPipeline` refused
  each of these with `mrhi_errorFormat`:
  - a boolean other than 0 or 1; any finite value is now taken, true
    when it is not 0;
  - an integer with a fraction, which is now truncated toward zero and
    must then fit its type;
  - a float just above `FLT_MAX` that rounds to it.

  NaN and infinities are still refused.

  Drivers built outside the tree must be rebuilt for
  `MRHI_SPI_VERSION` 15, whose mustpass list is
  `conformance/mustpass/spi-15.txt`. A driver may now be handed an
  integer constant with a fraction, which it must truncate, and a
  boolean other than 0 or 1, which is true.
  ([#361](https://github.com/Rawframe-Project/maul-rhi/pull/361))
- **Breaking:** `mrhiCreateShader` refuses storage textures that
  WebGPU's layout refuses:
  - one read and written (`mrhi_storageReadWrite`) in a format other
    than `r32float`, `r32uint` or `r32sint`, as `mrhi_errorFormat`;
  - one of a format the device does not store
    (`mrhiFormatCaps.storage`), such as an sRGB or depth format, as
    `mrhi_errorUnsupported`.

  `tools/mrhi_container.py` does not check the first rule yet
  ([#365](https://github.com/Rawframe-Project/maul-rhi/issues/365)).
  Until it does, the library refuses such a container when the shader
  is made. A driver built outside the tree may assume both rules, also
  from `MRHI_SPI_VERSION` 15.
  ([#363](https://github.com/Rawframe-Project/maul-rhi/pull/363))

## [0.17.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.16.0...v0.17.0) (2026-11-01)

### Changed

- **Breaking:** `mrhiAddPass` accepts a color target whose resource is
  the null id as a location without a target, as WebGPU accepts a null
  color attachment. Before, it refused one as `mrhi_errorStale`, so a
  pipeline with a target of no format between two targets matched no
  pass.
  - A pass with targets still needs at least one color or depth
    target.
  - A null target that names a resolve target is refused as
    `mrhi_errorInvalid`, counted as `mrhi_diagnosticPassUses`.
  - `mrhiPassPlan.colorStores` reads `mrhi_storeDiscard` at a null
    location.

  The core also leaves trailing empty locations out of what drivers
  see: a pass's trailing null targets, and a pipeline's trailing
  targets without a format. Before, a pipeline `[rgba8unorm, none]`
  drawn in a pass `[t]` broke
  `VUID-vkCmdDraw-colorAttachmentCount-06179` on Vulkan, as the two
  color attachment counts differed.

  Drivers built outside the tree may now see a pass color target of
  resource 0, never the last one, and a pipeline def's last color
  target always has a format. They must be rebuilt for
  `MRHI_SPI_VERSION` 14, whose mustpass list is
  `conformance/mustpass/spi-14.txt`.
  ([#343](https://github.com/Rawframe-Project/maul-rhi/pull/343))

### Fixed

- The Vulkan driver orders each frame's copies into the readback ring
  after every earlier frame's. Before, once the ring wrapped, a later
  frame copied into bytes an earlier frame wrote with no dependency
  between them, and synchronization validation reported
  `SYNC-HAZARD-WRITE-AFTER-WRITE`.
  ([#349](https://github.com/Rawframe-Project/maul-rhi/pull/349))
- The Vulkan driver makes readback bytes visible to the host before
  the program takes them. Before, no barrier to the host stage was
  recorded, so a GPU whose caches the host does not snoop could hand
  `mrhiRequest_TakeReadback` stale bytes. One memory barrier at the end
  of a frame that copied into the ring fixes both.
  ([#349](https://github.com/Rawframe-Project/maul-rhi/pull/349))

## [0.16.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.15.1...v0.16.0) (2026-11-01)

### Changed

- **Breaking:** `mrhiAddPass` refuses the clear values WebGPU refuses:
  a cleared color target whose clear value has a NaN or infinite
  component, or, for `r32uint` and `r32sint`, a component whose
  integer part the 32-bit type cannot hold; and a cleared depth target
  whose `clearDepth` is outside 0 to 1, or NaN. All four color
  components are checked, as the driver converts all four, and
  fractions are dropped as WebGPU drops them. Each refusal is misuse
  counted as `mrhi_diagnosticPassUses`, and a target that is loaded or
  discarded takes any value. Before, the Vulkan driver converted an
  integer target's components with C casts, which are undefined for
  such values. Programs see the refusals, and drivers never receive
  such a value.
  ([#336](https://github.com/Rawframe-Project/maul-rhi/pull/336))

### Fixed

- `mrhiDevice_CompileFrame` no longer refuses a frame within
  `frameAccesses` whose uses cut a texture into a grid, such as one
  whose mips are used one at a time and then its layers. It returned
  `mrhi_errorCapacity` naming `mrhi_diagnosticFrameAccesses`. The
  planner's room now holds the most parts a resource's uses can cut it
  into, and the default device's room shrinks from 16400 boxes to
  14336.
  ([#322](https://github.com/Rawframe-Project/maul-rhi/pull/322))
- The Vulkan driver refuses a swapchain image index past the
  swapchain's images from `vkAcquireNextImageKHR` as
  `mrhi_errorDeviceLost`, and a memory requirement of no bytes or with
  an alignment of 0 or not a power of two as `mrhi_errorPlatform`. A
  release build wrote past an array or handed out overlapping memory.
  ([#317](https://github.com/Rawframe-Project/maul-rhi/pull/317))
- The D3D12 driver refuses a back buffer index past the swapchain's
  buffers as `mrhi_errorDeviceLost`, where a release build read past
  its images.
  ([#319](https://github.com/Rawframe-Project/maul-rhi/pull/319))

## [0.15.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.15.0...v0.15.1) (2026-10-31)

### Fixed

- The D3D12 driver gives a buffer read as indirect arguments the
  non-pixel shader resource state too, from the start. On the Agility
  SDK 1.620.1 with GPU-based validation, a counted multi-draw for a
  pipeline that reads the vertex information moved its arguments buffer
  from the indirect argument state to both, a legal transition that
  runtime refuses: `Close` returned `E_INVALIDARG` with no debug-layer
  message, and the program lost the frame. Indirect draws and dispatches
  no longer fail there. Nothing in the API, the contract or the SPI
  changes. ([#312](https://github.com/Rawframe-Project/maul-rhi/pull/312))

## [0.15.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.14.0...v0.15.0) (2026-10-31)

### Changed

- **Breaking:** `mrhiPass_WriteBuffer` takes the number of bytes it
  reads as `size_t`, like every other length of bytes in the program's
  memory: `mrhiPass_WriteTexture`'s `byteCount`, `mrhiPass_SetRootBlock`'s
  size, the readback and pipeline cache capacities. Before, it took a
  `uint64_t`, so on wasm32 a program passed a 64-bit count for a 32-bit
  memory length. The offset into the buffer stays `uint64_t`.
  ([#301](https://github.com/Rawframe-Project/maul-rhi/pull/301))
- **Breaking:** `mrhiResourcePlan.usage`, a bare `uint32_t` that held
  either kind of usage bits, is replaced by two typed fields:
  `bufferUsage` (`mrhiBufferUsage`) for a buffer and `textureUsage`
  (`mrhiTextureUsage`) for a texture or a surface image.
  `mrhiResource_GetPlan` fills the one that fits the resource and leaves
  the other at 0.
  ([#303](https://github.com/Rawframe-Project/maul-rhi/pull/303))
- **Breaking:** `mrhiQuerySetDef.type` is `kind`, and its enum
  `mrhiQueryType` is `mrhiQueryKind`, as every other field holding a
  choice is a kind. The values keep their names.
  ([#306](https://github.com/Rawframe-Project/maul-rhi/pull/306))

  Programs see all three changes. Drivers built outside the tree see
  the last, and `MRHI_SPI_VERSION` is 13.

## [0.14.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.13.0...v0.14.0) (2026-10-31)

### Changed

- **Breaking:** every public enumeration type is `int32_t`: kinds,
  modes and choices, as `mrhiResult` is. Sets of bit flags and
  `mrhiStructType`, whose bits mark hints and driver-defined types, are
  `uint32_t`. Before, the 44 enumerations were `uint8_t`, `uint16_t` or
  `uint32_t` each, so struct layouts change. `mrhiFormatCaps.sampleCounts`
  has a type of its own, `mrhiSampleCounts`, with `mrhi_samples1Bit`,
  `mrhi_samples2Bit` and `mrhi_samples4Bit`. Every check of a kind
  refuses -1 and `INT32_MIN` as well as values past the last, and a
  switch over a kind no longer takes an unknown value for a known one:
  before, a view of kind -1 on a 3D texture passed as a 3D view.
  ([#283](https://github.com/Rawframe-Project/maul-rhi/pull/283))
- **Breaking:** counters are named for what they count.
  `mrhiFrameUsage`'s counts are `frameResourceCount`, `framePassCount`,
  `frameAccessCount`, `frameBarrierCount` and `frameIndirectDrawCount`;
  its byte measures keep their names. `mrhiDiagnostic.count` is
  `callsRefused`, and `mrhiInstance_GetDriverFaults` is
  `mrhiInstance_GetDriverFaultCount`.
  ([#286](https://github.com/Rawframe-Project/maul-rhi/pull/286))
- **Breaking:** a take call refused with `mrhi_errorBusy` from inside an
  allocator (`mrhiInstance_TakeDiagnostic`,
  `mrhiInstance_TakeNotification`, `mrhiDevice_TakeDiagnostic`,
  `mrhiDevice_TakeNotification`, `mrhiRequest_TakeReadback`) leaves its
  record, bytes and size as they were. Before, it zeroed them, though
  the call in progress may have been filling them.
  ([#266](https://github.com/Rawframe-Project/maul-rhi/pull/266))

  Programs see all three changes. Drivers built outside the tree see
  the first, and `MRHI_SPI_VERSION` is 12.

### Fixed

- A destroy makes its id stale before the allocator gets the object's
  memory back. Before, `mrhiDestroyShader`, the pipeline destroys and
  `mrhiDestroyHeap` freed memory while the id was still live, so a free
  hook could read a shader's reflection being freed, or record a
  pipeline whose driver object was gone; now such a call gets
  `mrhi_errorStale`.
  ([#276](https://github.com/Rawframe-Project/maul-rhi/pull/276))
- `mrhiSuggestSurfaceColor` with `colorOut` pointing at the caps color
  it picks answers that color. Before, it answered `mrhi_success` with
  an all-zero color. Every output copy now reads its source before it
  clears the output.
  ([#281](https://github.com/Rawframe-Project/maul-rhi/pull/281))
- What a driver reports reaches the program only as the contract lists
  it, in every build, with or without the validation layer:
  - A device loss reason the contract does not list reads as
    `mrhi_lossUnknown`, and the loss message is well-formed UTF-8
    without NUL within `MRHI_LOSS_MESSAGE_BYTES`, ending before a
    character the room cuts, a malformed byte or a NUL.
    ([#287](https://github.com/Rawframe-Project/maul-rhi/pull/287))
  - A surface color with an unknown format, primaries, transfer or
    range is left out of the caps.
    ([#287](https://github.com/Rawframe-Project/maul-rhi/pull/287))
  - An adapter kind the contract does not list reads as
    `mrhi_adapterUnknown`, and an adapter's name is well-formed UTF-8
    within `MRHI_ADAPTER_NAME_BYTES`.
    ([#289](https://github.com/Rawframe-Project/maul-rhi/pull/289))
  - Caps a driver reports as presentable without every floor (FIFO,
    opaque alpha, render target usage, a twin, and 8-bit sRGB in
    Rec. 709) read as an adapter that does not present, in
    `mrhiSurface_GetCaps`, the compatible-surface search and surface
    configuration alike. Before, a Debug build trapped and a Release
    build passed the caps on.
    ([#291](https://github.com/Rawframe-Project/maul-rhi/pull/291))
- The core no longer relies on the validation layer to keep a driver's
  answers in range:
  - A poll that claims more events than its room no longer makes the
    core read past its array.
    ([#289](https://github.com/Rawframe-Project/maul-rhi/pull/289))
  - A pipeline answer for a slot past the budget, a pipeline not
    compiling, or another request is ignored, where it wrote past the
    pipeline slots or flipped a ready pipeline.
    ([#289](https://github.com/Rawframe-Project/maul-rhi/pull/289))
  - A pipeline cache size too large to hold with its envelope's header
    fails `mrhiDevice_GetPipelineCache` with `mrhi_errorPlatform`.
    ([#289](https://github.com/Rawframe-Project/maul-rhi/pull/289))
  - A memory alignment of zero, or one that is not a power of two,
    fails `mrhiDevice_CompileFrame` (and a submission that compiles)
    with `mrhi_errorPlatform`, the frame staying open, instead of
    placing transient resources over each other.
    ([#289](https://github.com/Rawframe-Project/maul-rhi/pull/289))
  - A refused submission's budget is recorded only when it is one of
    the `mrhi_diagnosticSubmit` codes.
    ([#289](https://github.com/Rawframe-Project/maul-rhi/pull/289))
- The validation layer counts the breaches above as driver faults,
  under three new codes: `mrhi_diagnosticDriverLossReport`,
  `mrhi_diagnosticDriverSurfaceCaps` and
  `mrhi_diagnosticDriverSurfaceFloors`, and under the existing
  `mrhi_diagnosticDriverAdapter` for an adapter name that is not UTF-8.
  ([#287](https://github.com/Rawframe-Project/maul-rhi/pull/287),
  [#289](https://github.com/Rawframe-Project/maul-rhi/pull/289),
  [#291](https://github.com/Rawframe-Project/maul-rhi/pull/291))
- On Vulkan, a surface that lists more than 16 colors before its 8-bit
  sRGB pair in Rec. 709, as `VK_EXT_swapchain_colorspace` may, keeps
  that color and presents. The driver reads up to 256 surface formats,
  where it read 64; a pair listed past the 256th is not seen.
  ([#293](https://github.com/Rawframe-Project/maul-rhi/pull/293))

## [0.13.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.12.0...v0.13.0) (2026-10-29)

### Changed

- **Breaking:** the four Take calls, `mrhiInstance_TakeDiagnostic`,
  `mrhiInstance_TakeNotification`, `mrhiDevice_TakeDiagnostic` and
  `mrhiDevice_TakeNotification`, leave zeros in their record when they
  return `mrhi_empty`. Before, the diagnostic takes left the record
  untouched, and a record kept across an empty take could read as a new
  one. A program that read the record after an empty take, expecting
  the one it took before, now reads zeros.
  ([#239](https://github.com/Rawframe-Project/maul-rhi/pull/239))
- **Breaking:** `tools/mrhi_dxil.py` cooks DXIL with `-Gis`, so a shader
  cooked again from the same SPIR-V gives different DXIL. Shader cooks,
  and every library that cooks through it (maul-vfx, maul-ui),
  regenerate their containers when they move to this release. A cook's
  own stamp can record the flags from `mrhi_dxil.DXC_FLAGS`. The cook's
  interface and the container format are unchanged. On Metal, the
  driver's own kernel that clamps counted draws' records compiles in the
  safe math mode, as pipelines already did.
  ([#249](https://github.com/Rawframe-Project/maul-rhi/pull/249))

  Programs see the first change, and shader cooks the second. Drivers
  built outside the tree see neither: `MRHI_SPI_VERSION` stays 11.

### Fixed

- 28 calls on an object clear their outputs on any failure, before they
  check anything: the Take calls, the adapter's and the device's
  getters, `mrhiSurface_GetCaps`, `mrhiPass_IsKept`,
  `mrhiResource_GetPlan`, `mrhiPass_GetPlan`, `mrhiShader_GetInfo` and
  the interop calls of `vulkan.h`, `d3d12.h` and `metal.h`. Before, a
  failure left the outputs as the caller had them: `mrhiAdapter_GetInfo`
  with a stale adapter, or `mrhiResource_GetPlan` before a compile, left
  `*infoOut` and `*planOut` holding a value from before the call. Each
  out-parameter's doc says what a failure leaves: zeros, `false`, 0 or
  NULL, or zeros unless a record is taken.
  ([#239](https://github.com/Rawframe-Project/maul-rhi/pull/239))
- On D3D12, float math in a shader runs as its source writes it, once
  the shader is cooked again with this release. Without `-Gis`, DXC
  marked every float operation fast, then reassociated and folded the
  math, so a cooked shader computed something other than its source and
  other than the same shader on Vulkan, Metal and WebGPU. The library's
  own D3D12 kernels and the containers of its tests and samples are
  cooked again.
  ([#249](https://github.com/Rawframe-Project/maul-rhi/pull/249))
- A graphics pipeline def with several vertex attributes past both the
  `vertexStride` and `vertexAttributes` limits no longer fills the
  device's diagnostic queue with that one call's limit records. Each
  limit is named once per def, so the record of the check that refused
  the def is kept. Before, the program could get `mrhi_errorInvalid` and
  a misuse count with no diagnostic naming the check. The status a def
  gets does not change.
  ([#256](https://github.com/Rawframe-Project/maul-rhi/pull/256))

## [0.12.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.11.0...v0.12.0) (2026-10-29)

### Changed

- **Breaking:** the calls on one object are named `mrhiObject_Verb`, by
  the family's naming rule. The object is the kind of the call's first
  id, or else its root, the instance or the device: `mrhiBeginPass` is
  `mrhiPass_Begin`, and `mrhiGetDeviceMisuse` is `mrhiDevice_GetMisuse`.
  Creation, destruction, defaults and calls on no object keep their
  verb-first names, and so do the calls that make a frame's objects:
  `mrhiDeclareTexture`, `mrhiDeclareBuffer`, `mrhiImportTexture`,
  `mrhiImportBuffer`, `mrhiAddPass` and `mrhiAcquireSurfaceImage`. A call
  that takes the oldest record of a queue has the verb `Take`, as
  `mrhiRequest_TakeReadback` does. `mrhiResultName` and
  `mrhiDiagnosticText` are `mrhiGetResultName` and
  `mrhiGetDiagnosticText`. Old to new:

  | Old | New |
  | --- | --- |
  | `mrhiResultName` | `mrhiGetResultName` |
  | `mrhiDiagnosticText` | `mrhiGetDiagnosticText` |
  | `mrhiGetInstanceMisuse` | `mrhiInstance_GetMisuse` |
  | `mrhiNextInstanceDiagnostic` | `mrhiInstance_TakeDiagnostic` |
  | `mrhiGetDriverFaults` | `mrhiInstance_GetDriverFaults` |
  | `mrhiRequestAdapters` | `mrhiInstance_RequestAdapters` |
  | `mrhiNextInstanceNotification` | `mrhiInstance_TakeNotification` |
  | `mrhiGetAdapters` | `mrhiInstance_GetAdapters` |
  | `mrhiGetAdapterInfo` | `mrhiAdapter_GetInfo` |
  | `mrhiGetAdapterFeatures` | `mrhiAdapter_GetFeatures` |
  | `mrhiGetAdapterLimits` | `mrhiAdapter_GetLimits` |
  | `mrhiGetFormatCaps` | `mrhiAdapter_GetFormatCaps` |
  | `mrhiGetDeviceState` | `mrhiDevice_GetState` |
  | `mrhiGetDeviceFeatures` | `mrhiDevice_GetFeatures` |
  | `mrhiGetDeviceLimits` | `mrhiDevice_GetLimits` |
  | `mrhiGetDeviceBudgets` | `mrhiDevice_GetBudgets` |
  | `mrhiGetDeviceTimestampPeriod` | `mrhiDevice_GetTimestampPeriod` |
  | `mrhiGetDeviceMisuse` | `mrhiDevice_GetMisuse` |
  | `mrhiNextDeviceDiagnostic` | `mrhiDevice_TakeDiagnostic` |
  | `mrhiGetDeviceLossReport` | `mrhiDevice_GetLossReport` |
  | `mrhiSimulateDeviceLoss` | `mrhiDevice_SimulateLoss` |
  | `mrhiSetHeapEntry` | `mrhiHeap_SetEntry` |
  | `mrhiClearHeapEntry` | `mrhiHeap_ClearEntry` |
  | `mrhiSetHeapSampler` | `mrhiHeap_SetSampler` |
  | `mrhiClearHeapSampler` | `mrhiHeap_ClearSampler` |
  | `mrhiGetSurfaceCaps` | `mrhiSurface_GetCaps` |
  | `mrhiConfigureSurface` | `mrhiDevice_ConfigureSurface` |
  | `mrhiUnconfigureSurface` | `mrhiSurface_Unconfigure` |
  | `mrhiBeginFrame` | `mrhiDevice_BeginFrame` |
  | `mrhiDropFrame` | `mrhiDevice_DropFrame` |
  | `mrhiSubmitFrame` | `mrhiDevice_SubmitFrame` |
  | `mrhiWaitFrame` | `mrhiRequest_WaitFrame` |
  | `mrhiNextDeviceNotification` | `mrhiDevice_TakeNotification` |
  | `mrhiWaitDeviceNotification` | `mrhiDevice_WaitNotification` |
  | `mrhiSealResource` | `mrhiResource_Seal` |
  | `mrhiUnsealResource` | `mrhiResource_Unseal` |
  | `mrhiCompileFrame` | `mrhiDevice_CompileFrame` |
  | `mrhiIsPassKept` | `mrhiPass_IsKept` |
  | `mrhiGetFrameBarriers` | `mrhiDevice_GetFrameBarriers` |
  | `mrhiGetResourcePlan` | `mrhiResource_GetPlan` |
  | `mrhiGetPassPlan` | `mrhiPass_GetPlan` |
  | `mrhiGetFrameUsage` | `mrhiDevice_GetFrameUsage` |
  | `mrhiGetShaderInfo` | `mrhiShader_GetInfo` |
  | `mrhiGetPipelineCache` | `mrhiDevice_GetPipelineCache` |
  | `mrhiGetPipelineCacheOutcome` | `mrhiDevice_GetPipelineCacheOutcome` |
  | `mrhiBeginPass` | `mrhiPass_Begin` |
  | `mrhiEndPass` | `mrhiPass_End` |
  | `mrhiTakeReadback` | `mrhiRequest_TakeReadback` |
  | `mrhiDescribeVulkanDevice` | `mrhiInstance_DescribeVulkanDevice` |
  | `mrhiGetVulkanPhysicalDevice` | `mrhiAdapter_GetVulkanPhysicalDevice` |
  | `mrhiGetVulkanQueue` | `mrhiDevice_GetVulkanQueue` |
  | `mrhiGetVulkanDevice` | `mrhiDevice_GetVulkanDevice` |
  | `mrhiGetVulkanTexture` | `mrhiTexture_GetVulkanTexture` |
  | `mrhiSetVulkanPassCommands` | `mrhiPass_SetVulkanCommands` |
  | `mrhiGetD3d12Device` | `mrhiDevice_GetD3d12Device` |
  | `mrhiGetD3d12Texture` | `mrhiTexture_GetD3d12Texture` |
  | `mrhiSetD3d12PassCommands` | `mrhiPass_SetD3d12Commands` |
  | `mrhiGetMetalDevice` | `mrhiDevice_GetMetalDevice` |
  | `mrhiGetMetalTexture` | `mrhiTexture_GetMetalTexture` |
  | `mrhiSetMetalPassCommands` | `mrhiPass_SetMetalCommands` |
  | `mrhiSetGraphicsPipeline` | `mrhiPass_SetGraphicsPipeline` |
  | `mrhiSetComputePipeline` | `mrhiPass_SetComputePipeline` |
  | `mrhiSetBindings` | `mrhiPass_SetBindings` |
  | `mrhiSetVertexBuffer` | `mrhiPass_SetVertexBuffer` |
  | `mrhiSetIndexBuffer` | `mrhiPass_SetIndexBuffer` |
  | `mrhiDraw` | `mrhiPass_Draw` |
  | `mrhiDrawIndexed` | `mrhiPass_DrawIndexed` |
  | `mrhiDispatch` | `mrhiPass_Dispatch` |
  | `mrhiDrawIndirect` | `mrhiPass_DrawIndirect` |
  | `mrhiDrawIndexedIndirect` | `mrhiPass_DrawIndexedIndirect` |
  | `mrhiDrawIndirectCount` | `mrhiPass_DrawIndirectCount` |
  | `mrhiDrawIndexedIndirectCount` | `mrhiPass_DrawIndexedIndirectCount` |
  | `mrhiDispatchIndirect` | `mrhiPass_DispatchIndirect` |
  | `mrhiBeginOcclusionQuery` | `mrhiPass_BeginOcclusionQuery` |
  | `mrhiEndOcclusionQuery` | `mrhiPass_EndOcclusionQuery` |
  | `mrhiBeginStatisticsQuery` | `mrhiPass_BeginStatisticsQuery` |
  | `mrhiEndStatisticsQuery` | `mrhiPass_EndStatisticsQuery` |
  | `mrhiResolveQueries` | `mrhiPass_ResolveQueries` |
  | `mrhiCopyBuffer` | `mrhiPass_CopyBuffer` |
  | `mrhiClearBuffer` | `mrhiPass_ClearBuffer` |
  | `mrhiCopyBufferToTexture` | `mrhiPass_CopyBufferToTexture` |
  | `mrhiCopyTextureToBuffer` | `mrhiPass_CopyTextureToBuffer` |
  | `mrhiCopyTexture` | `mrhiPass_CopyTexture` |
  | `mrhiWriteBuffer` | `mrhiPass_WriteBuffer` |
  | `mrhiWriteTexture` | `mrhiPass_WriteTexture` |
  | `mrhiReadBuffer` | `mrhiPass_ReadBuffer` |
  | `mrhiReadTexture` | `mrhiPass_ReadTexture` |
  | `mrhiSetRootBlock` | `mrhiPass_SetRootBlock` |
  | `mrhiSetViewport` | `mrhiPass_SetViewport` |
  | `mrhiSetScissor` | `mrhiPass_SetScissor` |
  | `mrhiSetBlendConstant` | `mrhiPass_SetBlendConstant` |
  | `mrhiSetStencilReference` | `mrhiPass_SetStencilReference` |
  | `mrhiPushDebugGroup` | `mrhiPass_PushDebugGroup` |
  | `mrhiPopDebugGroup` | `mrhiPass_PopDebugGroup` |
  | `mrhiInsertDebugMarker` | `mrhiPass_InsertDebugMarker` |

  ([#232](https://github.com/Rawframe-Project/maul-rhi/pull/232))
- **Breaking:** the arrays four calls fill end in `Out`:
  `mrhiRequest_TakeReadback`'s and `mrhiDevice_GetPipelineCache`'s
  `bytes` is `bytesOut`, `mrhiInstance_GetAdapters`'s `adapters` is
  `adaptersOut`, and `mrhiDevice_GetFrameBarriers`'s `barriers` is
  `barriersOut`.
  ([#237](https://github.com/Rawframe-Project/maul-rhi/pull/237))

  Programs see both changes. Shader cooks and drivers built outside the
  tree see nothing: `MRHI_SPI_VERSION` stays 11.

### Fixed

- `mrhiRequest_TakeReadback`, `mrhiDevice_GetPipelineCache`,
  `mrhiInstance_GetAdapters` and `mrhiDevice_GetFrameBarriers` clear
  their outputs on any failure: zeros in the array's capacity elements,
  and a count or size of 0. A too-small array is the exception: the call
  still reports the size it needed. Before, a failure left the array and
  the count or size as the caller had them. When the driver failed to
  write a pipeline cache, the array held the part it wrote, behind a
  header never filled in.
  ([#237](https://github.com/Rawframe-Project/maul-rhi/pull/237))

## [0.11.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.10.0...v0.11.0) (2026-10-29)

### Added

- `MRHI_MAX_CONTAINER_SECTIONS` (64), `MRHI_MAX_CONTAINER_RECORDS`
  (4096), `MRHI_MAX_CONTAINER_NAME_BYTES` (256) and
  `MRHI_MAX_CONTAINER_ROOT_BLOCK_BYTES` (256) in `maul-rhi/shader.h`:
  the shader container format's fixed bounds, for shader cooks that
  write their own containers. A container past one is still
  `mrhi_errorFormat`.
  ([#213](https://github.com/Rawframe-Project/maul-rhi/pull/213))
- For tests on the test driver: `mrhiTestFrameLog.recordSum`, the sum
  of every byte of a frame's command records, payloads included.
  ([#200](https://github.com/Rawframe-Project/maul-rhi/pull/200))

### Changed

- **Breaking:** a device's own sizes are called budgets.
  `mrhiDeviceLimits` is `mrhiDeviceBudgets`, the device def member
  `deviceLimits` is `budgets`, `mrhiGetDeviceOwnLimits` is
  `mrhiGetDeviceBudgets`, and `mrhi_diagnosticDeviceLimits` is
  `mrhi_diagnosticDeviceBudgets`. The diagnostic texts of the frame
  refusals name the budget, such as "the device's frameUploadBytes
  budget". `mrhiLimits` and `mrhiGetDeviceLimits`, WebGPU's capability
  limits, keep their names.
  ([#227](https://github.com/Rawframe-Project/maul-rhi/pull/227))
- **Breaking:** `mrhiSurfaceConfig.presentMode` and `alphaMode` take the
  enums `mrhiPresentMode` (`mrhi_presentFifo` 0, `mrhi_presentMailbox`
  1, `mrhi_presentImmediate` 2) and `mrhiAlphaMode` (`mrhi_alphaOpaque`
  0, `mrhi_alphaPremultiplied` 1), where they took the caps' bit sets
  and had to set exactly one bit. A zeroed config asks for fifo and
  opaque. A value past the last mode is `mrhi_errorInvalid`, and a mode
  the caps lack is `mrhi_errorUnsupported`. `mrhiSurfaceCaps` keeps the
  sets, with their bits renamed `mrhi_presentFifoBit`,
  `mrhi_presentMailboxBit`, `mrhi_presentImmediateBit`,
  `mrhi_alphaOpaqueBit` and `mrhi_alphaPremultipliedBit`, each 1
  shifted left by its mode.
  ([#217](https://github.com/Rawframe-Project/maul-rhi/pull/217))
- **Breaking:** byte lengths in memory are `size_t`:
  `mrhiAdapterInfo.nameLength`, `mrhiDeviceLossReport.messageLength`
  and `mrhiSetRootBlock`'s `size`, as every label and name length
  already was. Array counts in defs stay `uint32_t`.
  ([#218](https://github.com/Rawframe-Project/maul-rhi/pull/218))
- **Breaking:** `mrhiClearColor` is `mrhiColor`, with the same members.
  It is the type of `mrhiColorTarget.clear` and of
  `mrhiSetBlendConstant`'s color.
  ([#215](https://github.com/Rawframe-Project/maul-rhi/pull/215))
- **Breaking for drivers built outside the tree:** `MRHI_SPI_VERSION`
  is 11, and the mustpass list is `conformance/mustpass/spi-11.txt`,
  with the same cases. Since 0.10.0, `configureSurface` hands a driver
  the renumbered present and alpha modes; the adapter record and the
  loss report a driver fills hold `size_t` lengths; a pass's color
  targets clear to an `mrhiColor`; and a device def's budgets are its
  `budgets` member. A driver built against 0.10.0 is refused at the
  handshake until it is rebuilt against this release.

  Programs and shader cooks see nothing of the version itself;
  contract_version is 22.
  ([#230](https://github.com/Rawframe-Project/maul-rhi/pull/230),
  [#217](https://github.com/Rawframe-Project/maul-rhi/pull/217),
  [#218](https://github.com/Rawframe-Project/maul-rhi/pull/218),
  [#215](https://github.com/Rawframe-Project/maul-rhi/pull/215),
  [#227](https://github.com/Rawframe-Project/maul-rhi/pull/227))

### Fixed

- A call that fills a struct writes every byte of it when it succeeds,
  its padding as zeros. Before, several getters left in the padding
  whatever the library's store, its stack or the caller's storage
  held, so two calls returning the same values could return different
  bytes. Built with GCC 14, the instance and device notifications, the
  diagnostics and the resource plan showed it.
  ([#225](https://github.com/Rawframe-Project/maul-rhi/pull/225))
- The command records drivers read hold zeros where a payload does not
  fill them, and in each payload's padding. Before, they held whatever
  the caller's allocator memory or the stack held, so the same frame
  recorded over memory that held other bytes handed a driver different
  records.
  ([#200](https://github.com/Rawframe-Project/maul-rhi/pull/200))

### Removed

- **Breaking:** `mrhiGetFrameMemory`. A frame's memory is
  `mrhiFrameUsage.frameMemoryBytes`, read with `mrhiGetFrameUsage`: 0
  until the frame's compile succeeds, then kept until the next frame
  begins, after a submission or a drop too. Where `mrhiGetFrameMemory`
  refused with `mrhi_errorState`, it reads 0.
  ([#216](https://github.com/Rawframe-Project/maul-rhi/pull/216))
- **Breaking:** `MRHI_CONTRACT_VERSION`, which only repeated the library
  version. A program that read it uses `MRHI_VERSION_*` or
  `mrhiGetVersion`.
  ([#214](https://github.com/Rawframe-Project/maul-rhi/pull/214))

## [0.10.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.9.0...v0.10.0) (2026-10-28)

### Added

- `mrhi_errorBusy` (-10). The only program code the library calls is
  the allocator a def gives an instance or a device. A function that
  would change that object, called from inside its allocator, now
  returns `mrhi_errorBusy` and counts one misuse, recorded under the
  new `mrhi_diagnosticAllocatorCall`, where before it ran on an object
  in the middle of a change. That is 7 instance functions and 43 device
  functions; `mrhiDestroyInstance` and `mrhiDestroyDevice` called that
  way count the misuse and destroy nothing. While
  `mrhiConfigureSurface`, `mrhiUnconfigureSurface` or
  `mrhiDestroyDevice` runs the device's allocator, the instance is busy
  too, and `mrhiDestroySurface` is refused while the device the surface
  is configured on is busy. Functions that only read, and pass
  recording calls, are not refused.
  ([#187](https://github.com/Rawframe-Project/maul-rhi/pull/187))
- `mrhi_errorLimit` (-9), for an argument past a fixed bound of the
  library, refused before anything past the bound is read and counted
  as misuse. Each bound is a published constant:
  `MRHI_MAX_LABEL_BYTES`, `MRHI_MAX_COLOR_TARGETS`,
  `MRHI_MAX_INDIRECT_DRAWS`, `MRHI_MAX_NATIVE_PASSES`,
  `MRHI_MAX_TABLE_BINDINGS` and the new `MRHI_MAX_QUERY_SET_QUERIES`
  (4096).
  ([#175](https://github.com/Rawframe-Project/maul-rhi/pull/175))
- One diagnostic code per device limit, `mrhi_diagnosticLimit` and the
  limit's name (125 to 155). Every refusal past a limit records its
  limit's code: the device's limit for capacity, the adapter's for
  unsupported.
  ([#186](https://github.com/Rawframe-Project/maul-rhi/pull/186))
- For tests on the test driver: `mrhiTestAdapter.refuseObjects`, set to
  refuse every object its devices make with `mrhi_errorCapacity` as a
  driver out of memory does, and `mrhiTestFrameLog.stagingSum`, the sum
  of every byte of a frame's staging.
  ([#194](https://github.com/Rawframe-Project/maul-rhi/pull/194),
  [#197](https://github.com/Rawframe-Project/maul-rhi/pull/197))

### Changed

- **Breaking:** results follow the Maul family's shared numbering.
  `mrhi_errorFormat` is -8, `mrhi_errorOutOfDate` is -32 and
  `mrhi_errorDeviceLost` is -33. These refusals move:
  - to `mrhi_errorLimit`, from `mrhi_errorInvalid`: a label past its
    bound, more color targets than the bound on a pass or a graphics
    pipeline, a counted multi-draw's `maxCount` past its bound, and a
    query set past its bound;
  - to `mrhi_errorLimit`, from `mrhi_errorCapacity`: more native passes
    in a frame than the bound, which now counts a misuse;
  - to `mrhi_errorFormat`, counting no misuse: a damaged pipeline cache
    (`mrhiGetPipelineCacheOutcome`), which was `mrhi_errorInvalid`, and
    a shader container with a table past `MRHI_MAX_TABLE_BINDINGS`,
    which was `mrhi_errorUnsupported`.
  
  The bounds' constants are renamed with no aliases: `MRHI_LABEL_BYTES`
  to `MRHI_MAX_LABEL_BYTES`, `MRHI_COLOR_TARGETS` to
  `MRHI_MAX_COLOR_TARGETS`, `MRHI_INDIRECT_DRAWS` to
  `MRHI_MAX_INDIRECT_DRAWS`, `MRHI_NATIVE_PASSES` to
  `MRHI_MAX_NATIVE_PASSES` and `MRHI_TABLE_BINDINGS` to
  `MRHI_MAX_TABLE_BINDINGS`.
  ([#175](https://github.com/Rawframe-Project/maul-rhi/pull/175))
- **Breaking:** a value past one of the device's limits is
  `mrhi_errorCapacity` when the adapter's limit holds it, since a
  device asking for more would take it, and `mrhi_errorUnsupported`
  when not. Neither counts a misuse.
  - Creations that answered unsupported for every such value now answer
    capacity within the adapter's limits: a buffer's or texture's size,
    a heap's entries, a shader container, a graphics pipeline's vertex
    state, color bytes or views, and a surface's size. The same holds
    for a pass's views and the root block while recording.
  - Recording calls that answered `mrhi_errorInvalid` and counted a
    misuse now answer capacity or unsupported: a table index, a vertex
    buffer slot, a binding's offset alignment or size, a heap entry's
    offset alignment, a viewport past the 2D texture limit, and a
    dispatch past the workgroups per dimension.
  - `mrhi_diagnosticVertexBufferSlot` and `mrhi_diagnosticDispatchSize`
    are removed.
  ([#186](https://github.com/Rawframe-Project/maul-rhi/pull/186))
- A reconfiguration that `mrhiConfigureSurface` refuses keeps the
  surface configured as it was. Before, every failed reconfiguration
  left the surface unconfigured. Now only a platform call that fails
  after retiring the old swapchain does: Vulkan retires it whatever
  `vkCreateSwapchainKHR` answers, and Direct3D 12 releases it first, as
  a window holds one swapchain.
  ([#195](https://github.com/Rawframe-Project/maul-rhi/pull/195))
- **Breaking for drivers built outside the tree:** `MRHI_SPI_VERSION`
  is 10, and the mustpass list is `conformance/mustpass/spi-10.txt`.
  - The command payload structs (`mrhiCommandBinding`,
    `mrhiCommandBufferSide`, `mrhiCommandTextureSide`) and the chunk
    header of `mrhiCommandChunk` lose their reserved fields. Each
    payload struct is read from its own 32-byte record, a side is 24
    bytes, and a chunk is 4072 bytes.
  - `configureSurface` may hand back `oldSwapchain` in `swapchainOut`
    when it refuses before its platform call, and the old swapchain
    keeps working. A driver that leaves it 0 behaves as before.

  Programs and shader cooks see nothing of this; contract_version is
  21.
  ([#174](https://github.com/Rawframe-Project/maul-rhi/pull/174),
  [#175](https://github.com/Rawframe-Project/maul-rhi/pull/175),
  [#195](https://github.com/Rawframe-Project/maul-rhi/pull/195))

### Fixed

- A device def whose `uniformOffsetAlignment` or
  `storageOffsetAlignment` is not a power of two is refused as
  `mrhi_errorInvalid` under `mrhi_diagnosticLimitsFloor`. Before, a
  device could ask for 96 on an adapter whose alignment is 64, and a
  binding at offset 96 reached the driver. An adapter whose driver
  reports such an alignment is no longer listed.
  ([#179](https://github.com/Rawframe-Project/maul-rhi/pull/179))
- A graphics pipeline def with more vertex buffers than the limit is
  refused before its attributes are read. Before, an attribute naming a
  buffer past the limit read that buffer, past the end of an array that
  held only the limit's entries.
  ([#167](https://github.com/Rawframe-Project/maul-rhi/pull/167))
- `mrhiCreateDevice` refused for memory leaves the instance as it was.
  Before, it took a request id, so later requests got later ids. With
  the validation layer, it also left a false driver fault in the
  instance's diagnostics.
  ([#192](https://github.com/Rawframe-Project/maul-rhi/pull/192))
- A creation the driver refuses, or a shader whose reflection cannot be
  allocated, leaves its pool as it was, so the next object gets the id
  it would have. Before, the refused slot's generation moved on. This
  covers samplers, buffers, textures, views, query sets, heaps,
  shaders, compute and graphics pipelines, and surfaces.
  ([#194](https://github.com/Rawframe-Project/maul-rhi/pull/194))
- Two staging fixes:
  - Staging hands drivers no bytes the program never wrote. The gaps
    after each texture row and after each upload hold zeros. Before,
    they held what the device's memory held, and the Vulkan,
    Direct3D 12 and Metal drivers copy the staging whole into GPU
    upload memory.
  - An upload no longer takes staging past the frame's region when
    `frameUploadBytes` is not a multiple of 512. Before, the driver was
    handed bytes past the region, and Debug builds trapped.
  ([#197](https://github.com/Rawframe-Project/maul-rhi/pull/197))
- `tools/check_contract_version.py` asks a contract change for a
  version above the latest release's and not below the base's. Before,
  it asked every change to raise the version again, so a second
  contract change in one release failed.
  ([#184](https://github.com/Rawframe-Project/maul-rhi/pull/184))

## [0.9.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.8.0...v0.9.0) (2026-10-27)

### Added

- `mrhiGetFrameUsage(device, &usage)` fills `mrhiFrameUsage` with what
  the frame begun last took of each frame limit: `frameResources`,
  `framePasses`, `frameAccesses`, `frameBarriers`, `frameCommandBytes`,
  `frameUploadBytes` and `frameIndirectDraws`, each named after the
  `mrhiDeviceLimits` member it is measured against, so the headroom is
  the difference from `mrhiGetDeviceOwnLimits`. It can be read while
  the frame is open, once compiled, after a refusal and after the frame
  is submitted or dropped, until the next frame begins; before the
  first frame every field is 0. The library's own zeroing pass is left
  out, and command bytes count in whole 4 KiB chunks.
  ([#161](https://github.com/Rawframe-Project/maul-rhi/pull/161))
- A frame call's `mrhi_errorCapacity` now names the limit it hit in the
  device's diagnostic queue, and counts no misuse. Twelve codes cover
  the frame limits (`mrhi_diagnosticFrameResources`, `FramePasses`,
  `FrameAccesses`, `FrameBarriers`, `FrameCommandBytes`,
  `FrameUploadBytes`, `FrameIndirectDraws`), the readback limits
  (`Readbacks`, `ReadbackBytes`) and `FramesInFlight`, `Notifications`
  and `NativePasses`. A pass that found the command arena or the
  staging full keeps that code, so its later calls and the frame's
  submission are refused under it too. Object limits outside frames
  still refuse without a code.
  ([#161](https://github.com/Rawframe-Project/maul-rhi/pull/161))
- A driver's refusal of a frame's submission names the budget that ran
  out: `mrhi_diagnosticSubmitMemory`, `SubmitDescriptors`,
  `SubmitScratch` or `SubmitCommandLists`, recorded beside the frame
  limits' codes with no misuse counted. Direct3D 12, Vulkan and Metal
  fill it in; WebGPU never refuses for capacity. The validation layer
  counts `mrhi_diagnosticDriverSubmitBudget` when a driver's capacity
  refusal names no submit code or another code, or when a code comes
  with another result. `mrhiTestAdapter.submitBudget` makes the test
  driver run out of a budget at every submission.
  ([#163](https://github.com/Rawframe-Project/maul-rhi/pull/163))

### Changed

- **Breaking for drivers built outside the tree:** `MRHI_SPI_VERSION` is
  9, and `submitFrame` takes a fourth argument,
  `mrhiDiagnosticCode* budgetOut`. A driver sets it to the submit code
  of the budget that ran out when it returns `mrhi_errorCapacity`, and
  leaves it 0 otherwise. The mustpass list is
  `conformance/mustpass/spi-9.txt`. Programs and shader cooks see only
  the new codes; contract_version is 20.
  ([#161](https://github.com/Rawframe-Project/maul-rhi/pull/161),
  [#163](https://github.com/Rawframe-Project/maul-rhi/pull/163),
  [#165](https://github.com/Rawframe-Project/maul-rhi/pull/165))

### Fixed

- A refused upload leaves the staging as it was. Before, its bytes were
  added to the staging anyway, so later uploads in other passes of the
  frame could be refused too.
  ([#161](https://github.com/Rawframe-Project/maul-rhi/pull/161))
- On Vulkan, a command buffer that fails to begin or end, and a command
  pool that fails to reset, name `mrhi_diagnosticSubmitCommandLists`
  instead of `mrhi_diagnosticSubmitMemory`, and the two codes' texts now
  say what each covers.
  ([#165](https://github.com/Rawframe-Project/maul-rhi/pull/165))
- `tools/check_contract_version.py` refuses a base commit whose tree git
  cannot read, instead of passing as if the base had no contract.
  ([#144](https://github.com/Rawframe-Project/maul-rhi/pull/144))

## [0.8.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.7.0...v0.8.0) (2026-10-26)

### Changed

- **Breaking:** every new device texture reads as zeros in its first
  frame, on every driver, as buffers have since 0.7.0. The first frame
  that imports a new texture clears it whole, every mip, layer and
  aspect, in the library's zero pass, now labeled `maul-rhi: zero new
  objects`, which takes nothing from the program's budgets. Before, a
  new texture held whatever its memory held on Vulkan, Metal and
  Direct3D 12, and zeros on WebGPU.
  - A texture of one mip and layer, not a volume, whose first use in
    the frame is a whole color target that clears and keeps it, or a
    depth target that clears and keeps depth and any stencil, with no
    other use in that pass, is not cleared, since that use writes all of
    it. Textures a frame declares keep their read-before-write rule and
    are not zeroed, nor are adopted images or textures made
    `mrhi_textureTransient`.
  - The clear adds usage: on Vulkan, `TRANSFER_DST` on every image the
    library makes but transient ones; on Direct3D 12,
    `ALLOW_DEPTH_STENCIL` on depth textures made without render target
    usage; on Metal, `MTLTextureUsageRenderTarget` on depth textures
    made without render target usage. Their cost on hardware GPUs is
    unmeasured.
  - Measured on 64 MiB textures, best of five: on WARP, 0.7 to 0.8 ms by
    a view clear and 5 to 7 ms by copies; on Metal's paravirtual device,
    23 to 38 ms, about what a 64 MiB texture's own first write costs
    there (25 to 32 ms); on lavapipe, 28 to 34 ms, of which the first
    write alone takes 15 to 21 ms. Direct3D 12's buffer of zeros grows
    from 64 KiB to 1 MiB.
  - Drivers built outside the tree must handle the new
    `mrhiCommandClearTexture` record and declare `MRHI_SPI_VERSION` 8; a
    driver of SPI version 7 is refused with `mrhi_errorVersion`. The
    mustpass list is `conformance/mustpass/spi-8.txt`. Shader cooks are
    not affected. `contract_version` rises to 17
    ([#137](https://github.com/Rawframe-Project/maul-rhi/pull/137)).

## [0.7.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.6.0...v0.7.0) (2026-10-26)

### Added

- Every new buffer reads as zeros until the frame graph writes it, on
  every driver. The first frame that imports a buffer clears it whole,
  in a transfer pass of the library's own that takes nothing from the
  frame's budgets, so the program's first use of the buffer sees zeros;
  passes that do not use it may run beside the clear. Before, a new
  buffer held zeros on WebGPU and Metal, usually zeros on D3D12, and on
  Vulkan possibly a destroyed buffer's old bytes. The cost is paid once
  per buffer, in its first frame; a frame with no new buffer runs
  without the pass. Measured clear times, best of five: on lavapipe 0.04
  ms for 1 MiB, 29.4 ms for 64 MiB and 458 ms for 1 GiB; on Metal's
  paravirtual device 1.67 ms, 28.4 ms and 196 ms; D3D12 below. A device
  with the default def takes 157,736 more bytes on lavapipe for the
  reserved pass, uses, command chunks and barriers. The program's pass
  ids now start at 2, and the frame log counts the library's pass, its
  clears and its accesses in a buffer's first frame. Drivers built
  outside the tree meet a first transfer pass of clears, see the copy
  destination usage on every buffer, and receive a device def whose
  framePasses and frameBarriers include the library's share; the SPI
  headers do not change. `contract_version` rises to 14, and to 15 for
  the wording of the first-use promise
  ([#132](https://github.com/Rawframe-Project/maul-rhi/pull/132),
  [#133](https://github.com/Rawframe-Project/maul-rhi/pull/133)).
- Metal runs async compute and transfer passes on command queues of
  their own, beside the graphics queue, ordered by one `MTLEvent` per
  lane, so they may overlap graphics work; a pass touching a surface
  image stays on the graphics queue. A native pass's command buffer must
  still come from the queue `mrhiGetMetalDevice` returns, now named the
  graphics queue. The overlap is unmeasured: CI's macOS runners have
  only Apple's paravirtual device. `contract_version` rises to 12
  ([#121](https://github.com/Rawframe-Project/maul-rhi/pull/121)).

### Changed

- **Breaking:** shader containers are version 2, and version 1 is
  refused with `mrhi_errorVersion`, so every container must be written
  again with this release's `tools/mrhi_container.py`. Sections are
  tagged fields: an unknown section type is `mrhi_errorVersion`, an
  empty section is refused, an absent meta is a root block of 0 bytes,
  and the sections must fill the container in order with zero padding,
  which gives a container one encoding and one digest. Containers are 24
  to 136 bytes smaller. A shader cook of its own must follow the layout
  and default rules. `contract_version` rises to 9
  ([#110](https://github.com/Rawframe-Project/maul-rhi/pull/110)).
- **Breaking:** a pipeline cache is read only under the ABI version that
  wrote it, `MRHI_ABI_VERSION`: before 1.0 every other release refuses
  it, a patch release included. A cache of another ABI or envelope
  version is refused with `mrhi_errorVersion` instead of
  `mrhi_errorStale`, which still names another driver or adapter; the
  device opens either way. Caches written by 0.6.0 or earlier are
  refused. Keep shader containers, not caches, across an upgrade.
  `contract_version` rises to 10
  ([#108](https://github.com/Rawframe-Project/maul-rhi/pull/108)).
- **Breaking:** every call that gives a pointer or an id sets each one
  it was given to NULL or the null id on any failure, before checking
  its owner: the creations, `mrhiRequestAdapters`, `mrhiCreateDevice`'s
  request, the declarations and imports, `mrhiAcquireSurfaceImage`,
  `mrhiAddPass`, `mrhiReadBuffer`, `mrhiReadTexture` and
  `mrhiSubmitFrame`. Before, most left their outputs as they were, and
  the two reads documented their request as untouched on failure.
  `contract_version` rises to 11
  ([#117](https://github.com/Rawframe-Project/maul-rhi/pull/117)).
- D3D12 clears a buffer, for `mrhiClearBuffer` and for the zeroing of
  new buffers, with `ClearUnorderedAccessViewUint` instead of copies
  from a 64 KiB buffer of zeros; past a frame slot's views it still
  copies. Every D3D12 buffer allows unordered access, and a transfer
  pass that clears runs on the compute queue, since copy lists cannot
  clear: it loses its overlap with async compute work. Transfer passes
  without clears stay on the copy queue. On WARP, zeroing a new buffer
  went from 615.6 to 189.8 us for 1 MiB and from 29.8 to 1.45 ms for 64
  MiB; a standalone program cleared 1 GiB in 21.6 ms instead of 496 ms.
  No hardware GPU was measured. `contract_version` rises to 16
  ([#134](https://github.com/Rawframe-Project/maul-rhi/pull/134)).

### Fixed

- The Vulkan mapping rows of async compute and transfer passes said a
  compute-only and a transfer-only queue family; they now say the
  graphics queue, in frame order, which is what the driver does. Only
  readers of the mapping tables see a change. `contract_version` rises
  to 13 ([#123](https://github.com/Rawframe-Project/maul-rhi/pull/123)).

## [0.6.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.5.0...v0.6.0) (2026-10-25)

### Added

- `mrhiWaitDeviceNotification(device, timeoutNs)` waits until the
  device's notification queue holds a record, or the deadline passes,
  without taking the record. It returns `mrhi_success` once a record is
  there, a lost device's notice included, and `mrhi_timeout` when the
  deadline passes first; a NULL device is `mrhi_errorInvalid`. When the
  queue is empty and the device owes no answer (no pipeline pending, no
  frame running) it returns `mrhi_empty` at once, so a program never
  sleeps for an answer that cannot come; a readback is owed only once
  its frame is submitted. The timeout is in nanoseconds, as
  `mrhiWaitFrame`'s, and 0 only checks. On native drivers a pending
  pipeline's answer is already there at the first poll, and otherwise it
  waits for the oldest running frame through the driver's frame wait, so
  a program waiting for a pipeline, a frame or a readback no longer
  spins. On the web it never blocks: it finds only an answer the browser
  has already settled, and otherwise times out at once.
  `contract_version` rises to 8; drivers built outside the tree see no
  change, since the SPI is untouched
  ([#102](https://github.com/Rawframe-Project/maul-rhi/pull/102)).

## [0.5.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.4.1...v0.5.0) (2026-10-25)

### Added

- Passes of every class take timestamps. An async compute or transfer
  pass may name a timestamp set and the queries written at its start
  and end, as a graphics pass could. A pass that declares a query
  resolve access runs after every timed pass before it, and a timed
  pass after every such pass, whatever their classes and queues, so a
  resolve reads the times of the passes before it in the frame's order
  and zero for the others. A pass's end is never before its start, but
  two passes' times are not ordered against each other. WebGPU writes a
  transfer pass's times in empty compute passes. Drivers built outside
  the tree meet timestamps on passes of every class and the new
  `waitFor` edges; the SPI headers do not change, and the new
  conformance case is in `spi-7.txt`
  ([#92](https://github.com/Rawframe-Project/maul-rhi/pull/92)).
- D3D12 runs a timed pass on the compute queue when that queue's
  timestamp frequency matches the direct queue's. A timed async compute
  pass stays on the compute queue wherever an untimed one would run,
  and a timed transfer pass runs there too: it measures the compute
  engine's time and loses its overlap with the copy queue, for that pass
  only. Where the frequencies differ, a timed pass runs on the direct
  queue. The copy queue takes no timed pass
  ([#96](https://github.com/Rawframe-Project/maul-rhi/pull/96)).

### Changed

- The library is built with SSE math on 32-bit x86 and the compiler's
  default trapping math, from the family's shared flags. 64-bit builds'
  tests pass unchanged
  ([#101](https://github.com/Rawframe-Project/maul-rhi/pull/101)).

## [0.4.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.4.0...v0.4.1) (2026-10-25)

### Fixed

- D3D12: a frame that fails after part of it was queued waits for that
  work before releasing its transients. It used to release them at
  once, so a queue still holding the frame could run it against
  released memory. A failed frame now queues nothing after the first
  wait or signal that fails, and every queue is drained before the
  frame's resources go
  ([#86](https://github.com/Rawframe-Project/maul-rhi/pull/86)).

## [0.4.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.3.0...v0.4.0) (2026-10-25)

### Changed

- **Breaking: no old mustpass lists and no fixed diagnostic codes.**
  The conformance mustpass lists for SPI versions 4 to 6 are gone, so a
  driver built outside the tree against one of those versions has no
  list to be admitted on; the core already refused their tables with
  `mrhi_errorVersion`. Only the current version's list stays. Diagnostic
  codes are no longer promised to stay fixed between releases, and a
  program may see codes renumbered or removed. No code changes value in
  this release
  ([#88](https://github.com/Rawframe-Project/maul-rhi/pull/88)).

## [0.3.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.2.1...v0.3.0) (2026-10-25)

Async compute and transfer passes run on queues of their own on D3D12.

### Added

- D3D12: async compute and transfer passes run on a compute and a copy
  queue of their own, beside the graphics work, each after the passes
  it depends on. A transfer pass that touches only buffers runs on the
  copy queue. An async compute pass, or a transfer pass that touches a
  texture, runs on the compute queue when its textures are only stored
  to, copied, or untouched before. An async compute or transfer pass that
  samples a texture, or uses one a graphics pass left as a target or
  sampled, runs with the graphics work in the frame's order, as every
  pass did before. A frame of graphics passes only runs as before
  ([#79](https://github.com/Rawframe-Project/maul-rhi/pull/79)).

### Changed

- D3D12: a device makes a compute and a copy queue beside its direct
  one, and takes more memory from the program's allocator when it is
  made, for the lists and batches each frame runs on them. A frame's
  work on the compute and copy queues starts only once the frame
  before it has finished
  ([#79](https://github.com/Rawframe-Project/maul-rhi/pull/79)).

### Fixed

- `tools/mrhi_dxil.py` no longer refuses HLSL that steps a loop
  variable in the loop's body and then reads the stepped value; only a
  read after a step in a loop's continue block is refused
  ([#82](https://github.com/Rawframe-Project/maul-rhi/pull/82)).

## [0.2.1](https://github.com/Rawframe-Project/maul-rhi/compare/v0.2.0...v0.2.1) (2026-10-25)

### Fixed

- D3D12: after a native pass, a dispatch or draw whose pipeline came
  from the same shader container as one used before the native pass
  ran with no root signature set. The debug layer reported it, and a
  GPU could run the work with whatever arguments it found. Such passes
  now set their root signature again
  ([#78](https://github.com/Rawframe-Project/maul-rhi/pull/78)).

## [0.2.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.1.0...v0.2.0) (2026-10-24)

The core now tells a driver which passes of other classes each pass
must follow, the first step to running async compute and transfer
passes on queues of their own. Drivers built outside the tree must be
rebuilt. A buffer read in two states after a write now takes the
barrier it was missing, which can change how many barriers a frame
needs.

### Added

- `waitFor` in the driver interface: for each pass, the passes of other
  classes it must follow, worked out from every resource use in the
  frame, so a driver can run async compute and transfer passes on
  queues of their own
  ([#66](https://github.com/Rawframe-Project/maul-rhi/pull/66)).
- `frames.md` says how to time compute and copy work: in a
  graphics-class pass, as async compute and transfer passes take no
  timestamps yet
  ([#36](https://github.com/Rawframe-Project/maul-rhi/pull/36)).

### Changed

- **Breaking, for drivers built outside the tree:** the driver
  interface is SPI version 7, and a table of version 6 is refused with
  `mrhi_errorVersion`. `mrhiDriverPass` gains
  `waitFor[MRHI_PASS_CLASSES]`: by class, the latest pass of that class
  the pass must follow, a null id for none and always for its own
  class. A driver that runs every pass on one queue in the frame's
  order may ignore it, as every driver in the tree does. Drivers are
  admitted on `conformance/mustpass/spi-7.txt`, which adds
  `hazards.pass_classes` and `hazards.read_states` to the cases of
  version 6, and may now be handed barriers between two read states of
  a buffer ([#66](https://github.com/Rawframe-Project/maul-rhi/pull/66),
  [#69](https://github.com/Rawframe-Project/maul-rhi/pull/69),
  [#71](https://github.com/Rawframe-Project/maul-rhi/pull/71)).
- **Breaking:** a buffer read in a second read state now takes a
  barrier from the first. Before, the second read could miss the last write, and a later
  write could overtake the first read. `mrhiGetFrameBarriers` lists
  these barriers, and each counts against `frameBarriers`, so a frame
  near that limit can now fail `mrhiCompileFrame` with
  `mrhi_errorCapacity`. Raise `frameBarriers` in the device def by the
  number of state changes between reads of your buffers
  ([#71](https://github.com/Rawframe-Project/maul-rhi/pull/71)).
- A device takes about 415 KB more from the program's allocator when it
  is made, at the default limits, to track which passes of other classes
  each pass follows
  ([#66](https://github.com/Rawframe-Project/maul-rhi/pull/66)).
- The library is built with `-fno-math-errno`, so `sqrt` is one
  rounded instruction on every target, never a C library call
  ([#49](https://github.com/Rawframe-Project/maul-rhi/pull/49),
  [#55](https://github.com/Rawframe-Project/maul-rhi/pull/55)).
- Debug and sanitizer builds trap on a broken internal invariant of the
  frame graph, the heaps, shader containers and the Vulkan driver's
  submissions; Release builds are unchanged
  ([#39](https://github.com/Rawframe-Project/maul-rhi/pull/39),
  [#66](https://github.com/Rawframe-Project/maul-rhi/pull/66),
  [#69](https://github.com/Rawframe-Project/maul-rhi/pull/69)).

### Fixed

- Vulkan: after a frame failed to record, such as a native pass whose
  next command buffer failed to begin, the next frame wrote timestamps
  and queries into query sets it had not reset, and the failed command
  buffer was still ended. A failed begin or end now stops the recording,
  and every recording resets its query sets
  ([#69](https://github.com/Rawframe-Project/maul-rhi/pull/69)).

## [0.1.0](https://github.com/Rawframe-Project/maul-rhi/compare/v0.0.1...v0.1.0) (2026-10-24)

Bad data from content is now refused apart from bugs in the calling
code. A damaged shader, or one that does not fit a pipeline, returns
the new `mrhi_errorFormat` and counts no misuse, so the misuse count
keeps showing only bugs in the program.

### Added

- `mrhi_errorFormat`: the data is malformed or does not contain what
  was asked for. It counts no misuse; every `mrhi_errorInvalid` still
  counts one. Diagnostic records name the check for both
  ([#22](https://github.com/Rawframe-Project/maul-rhi/pull/22)).

### Changed

- **Breaking:** `mrhiCreateShader` refuses a damaged container with
  `mrhi_errorFormat` instead of `mrhi_errorInvalid`. NULL or misaligned
  bytes stay `mrhi_errorInvalid`
  ([#22](https://github.com/Rawframe-Project/maul-rhi/pull/22)).
- **Breaking:** compute and graphics pipeline creation refuse with
  `mrhi_errorFormat` an entry the shader lacks, a constant id or value
  its reflection does not take, a required constant left unset, and
  more constant values than the shader has constants. A NULL entry,
  NULL values with a count and a constant given twice stay
  `mrhi_errorInvalid`
  ([#22](https://github.com/Rawframe-Project/maul-rhi/pull/22)).
- **Breaking:** graphics pipeline creation refuses with
  `mrhi_errorFormat` state the shader's reflection does not take:
  vertex inputs, fragment outputs and targets, the stage interface,
  fragment depth and the written sample mask. Dual-source blending
  whose fragment entry has no second source is `mrhi_errorFormat` too,
  where it was `mrhi_errorUnsupported`. A def with both a bug and such
  state returns `mrhi_errorInvalid` and counts the bug
  ([#27](https://github.com/Rawframe-Project/maul-rhi/pull/27)).
- **Breaking for drivers built outside the tree:** the driver
  interface is SPI version 6, and `mrhiParseContainer` returns
  `mrhi_errorFormat` for a damaged container. Drivers are admitted on
  `conformance/mustpass/spi-6.txt`, which holds the same cases as
  version 5 ([#22](https://github.com/Rawframe-Project/maul-rhi/pull/22)).

## [0.0.1](https://github.com/Rawframe-Project/maul-rhi/releases/tag/v0.0.1) (2026-10-23)

The first release: one GPU API over Vulkan, Direct3D 12, Metal and
WebGPU, with every call checked by WebGPU's rules on every driver.

### Added

- Instances, adapter searches and devices that grant exactly the
  features and limits a program asks for, above a floor every adapter
  meets; format capabilities per adapter.
- Buffers, textures, views, samplers and query sets, with
  generation-checked ids and all memory taken from the program's
  allocator when an instance or device is made.
- Shader containers made offline with SPIR-V, WGSL, DXIL and Metal
  code beside one reflection, read as hostile input, and the tools to
  cook them (`tools/mrhi_container.py`, `mrhi_msl.py`, `mrhi_dxil.py`).
- Compute and graphics pipelines made asynchronously, specialization
  constants, and pipeline caches checked before use.
- The frame graph: transient and imported resources, passes with
  declared accesses, culling, barriers planned per mip, layer and plane,
  transient memory aliased by lifetime, and a readable plan.
- Recording on several threads at once: binding tables, the root
  block, draws, indexed, indirect and counted multi-draw indirect draws,
  dispatches, copies, buffer clears, uploads, readbacks, debug groups,
  occlusion and timestamp queries, and pipeline statistics on Vulkan
  and Direct3D 12.
- Bindless heaps and sealed resources on Vulkan and Direct3D 12;
  multiview on Vulkan, Direct3D 12 and Metal.
- Surfaces from Win32, Wayland, XCB, Android, `CAMetalLayer` and canvas
  handles, with HDR formats where the platform has them, presented at
  submission; the WebGPU driver also runs in a worker.
- Device loss answered for every request and reported, and a simulated
  loss for testing recovery.
- Diagnostics naming the check behind every refused call, a validation
  layer that checks the driver beneath the library, and debug labels a
  build can compile out.
- OpenXR's Vulkan instance, device and swapchain images adopted, and
  native passes for vendor upscalers on Vulkan, Direct3D 12 and Metal.
- Drivers built outside the library against the installed driver
  interface, admitted by the conformance suite's mustpass list.
- A test driver without a GPU for programs' own tests.
- Support for Linux, Android, Windows, macOS, iOS and the web, with
  Emscripten or Clang's `wasm32-wasi`.
