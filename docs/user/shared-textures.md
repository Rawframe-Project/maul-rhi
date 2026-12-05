# Shared textures

A texture can be shared with a device in another process: an editor that shows a viewport another process renders, a compositor that shows a client's frames. One side makes the texture, the other opens it, and the two take turns on it. Neither side ever waits on the other: a side uses the texture only in its own turn, once the other side's work on it has finished.

The `sharedTextures` feature turns it on. Direct3D 12 grants it on every adapter, sharing through NT handles. Vulkan grants it on an adapter whose driver exports and imports memory and timeline semaphores, through NT handles on Windows and file descriptors elsewhere; a texture is shared only between devices of the same GPU and driver. Metal grants it on macOS, sharing through mach ports of IOSurfaces, and not on iOS. WebGPU has no way to share.

## Making and opening

The maker creates the texture with `mrhi_textureShared` among its usages. Sharing takes a 2D texture of one mip, layer and sample, in `rgba8Unorm`, `rgba8UnormSrgb`, `bgra8Unorm`, `bgra8UnormSrgb` or `rgba16Float`, without view formats and not transient; `mrhiCreateTexture` refuses another shape with `mrhi_errorInvalid` (`mrhi_diagnosticTextureShared`).

`mrhiTexture_ExportShared` describes it in an `mrhiSharedTexture`: plain data naming the driver, the adapter, the format, size and usages, the bytes of its memory, the turn the export was made in, and two handles, to its memory and to its timeline. The handles are new at each export and belong to the program, which moves them into the other process by the platform's means (`DuplicateHandle` on Windows, `SCM_RIGHTS` over a Unix socket, a mach message on macOS, whose send rights it deallocates) and closes its own copies. The maker exports only in its own turn.

The other process passes the description to `mrhiImportSharedTexture` in an `mrhiSharedTextureDef`, and then closes the handles it received. The opened texture is sampled and a copy source on that side, whatever usages the maker gave it. Every field of the description is hostile input: a malformed one, handles that name nothing among them, is `mrhi_errorFormat` (`mrhi_diagnosticSharedTextureDef`) and counts no misuse, since the other process controls it; one of another driver or adapter, past the device's limits or of a format it cannot sample is `mrhi_errorUnsupported`, and handles the platform refuses, or memory other than described, are `mrhi_errorPlatform`.

Each export goes to one process, which opens it once. Every export carries an `id` drawn from the platform's random source, and a device refuses an export it has open already with `mrhi_errorState` (`mrhi_diagnosticSharedOpen`), which counts no misuse either, since the id comes from the other process: two textures of one export would each take the opener's turns, and one could be used while the other has handed the turn back. To show the texture again after a reconnect, export it again, or open the export again once its first texture is destroyed.

## Taking turns

The maker has the first turn. In its turn, a side's frames import the texture with `mrhiImportTexture` and use it as any imported texture, and a frame gives the turn to the other side with `mrhiResource_HandOver`. The turn passes once that frame's work has finished on the GPU, and the texture rests in the sampled state between turns, so the other side's first use sees everything the frame wrote.

`mrhiTexture_IsSharedReady` says, without waiting, whether the texture is this side's to use now: whether its timeline holds exactly the value this side's turn began at. A texture opened again from an export takes up the turn its first texture left, if that turn is still running; once that turn has passed, the texture is never ready. A texture opened while frames of its device are running is ready only once they have finished, since one of them may still hand an earlier texture of the export over. Importing it into a frame when it is not is refused with `mrhi_errorState` (`mrhi_diagnosticSharedTurn`), so no frame ever waits on another process. A frame that imports it and does not hand it over keeps the turn for the next frame; a dropped frame's hand-over changes nothing.

A frame may hand over a texture none of its passes uses. A consumer of a producer faster than itself relies on that: with a ring of three or four textures, the consumer keeps the newest that is ready on its side, draws it, and hands back the others in the same frame without drawing them. The producer then always finds a texture of its own, and the consumer always draws the newest. Two textures are not enough: the producer would wait while the consumer holds one and the other is on its way.

`samples/shared_viewport.c` runs the whole exchange across two processes. It starts itself again as the consumer, moves the handles with `DuplicateHandle`, `SCM_RIGHTS` or a mach message, renders into a ring of three textures, and checks each picture the consumer shows. Its consumer has no message telling it which frame a texture holds, so it reads every texture that has become its own before it draws the newest, and hands the others back one frame later than a program that knows would.

## Lifetime

Either side may destroy its texture at any time; the other side's stays valid. A texture whose other side is gone is never ready again once it has been handed over, and the same holds when the other process exits or loses its device in its turn. The program learns that by its own means, such as the connection it moved the handles over, and destroys the texture.
