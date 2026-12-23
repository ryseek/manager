<!-- SPDX-License-Identifier: MPL-2.0 -->
# Shared cluster and head-up display

Native applications declare `--bridge 1.25 --bridge-optional hud`. The
install review includes **send car commands**. This grants display requests
only. MOST and SOME/IP require their own signed policies. The oldest
supported bridge minor stays unchanged. Health checks and the second
process of a screen app with a background service get no HUD descriptor.

Each user launch gets a nonblocking datagram socket on `NBT_HUD_FD=21`.
Use the SDK's `nbt::app::Hud` and keep normal UI working without the
descriptor or when the driver advertises zero features. Manager launches
its own worker executable in a separate display process on demand. The
host restarts a failed or unresponsive process with a delay. A Manager
upgrade or rollback includes the display drivers in the same slot.

## Setup

While parked, open **Settings → Display → HUD / KOMBI**. Leave it off
unless you know the matching layout. For **6WA**, also choose the chassis
under **6WA**. The layout setting only applies to that profile.

| Profile | Native transport | App content |
| --- | --- | --- |
| 6WA (F20, F15, F30) | MOST 82/00 vector terminal | Text, instruments, turn and distance, lines and rectangles |
| 6WB | MOST 82/00 bitmap terminal, 250 × 116 | Maps, graphics and full-colour bitmaps |
| 6WB NBT | MOST 82/02 bitmap terminal, 184 × 89 | Maps, graphics and full-colour bitmaps |
| J29, G30 | KOMBI B006 over SOME/IP | Text, instruments and guidance |
| J29, G30 with PiP | B006 guidance, B009 DisplaySink and Screen | Also maps, graphics and full-colour frames while parked |

Profiles are experimental. A profile identifies the terminal layout.
It does not detect equipment or change vehicle coding. Where the panel
appears depends on iDrive and the car. Select cluster guidance in iDrive
for in-cluster use where available. There is one shared field. Graphics
use the terminal palette on 6WA. Bitmap rendering can reduce horizontal
detail to keep each transfer within 255 segments. Only a matching reply
advances the transfer. MOST is suitable for occasional images. Its throughput depends on terminal acknowledgements.

## PiP on NBT Evo

Use the upstream SDK's `Hud::map` for packed 160 × 96 maps or
`Hud::draw` for a canvas. Check `Hud::features()` regularly. The driver
centres the entire picture with black margins and expands the SDK palette
to the native size. Maps and drawings update at up to five frames per second.
A turn preempts the map and uses the existing guidance driver. Picture
requests carry no navigation direction, road label or trip distance.

| Profile | DisplaySink selection | Native size | HMIEmu result |
| --- | --- | --- | --- |
| G30 | 0, HUD | 277 × 160 | Map, drawing and BGRA frames visible |
| G30 | 1, cluster | 620 × 313 | Map, drawing and BGRA frames visible |
| J29 | 1, cluster | 460 × 237 | Map, drawing and BGRA frames visible, including with HUD navigation enabled |

The Supra J29 profile accepts only cluster PiP. For full-colour video,
send an auto-fit canvas or `Hud::Cluster460x237`. The HUD navigation
preference controls native guidance widgets. A HUD-sized video request
cannot open PiP on this profile or interrupt a native turn.

There is one active destination. The driver accepts only the combinations
above. Changes in selection close the old session and trigger discovery
on a fresh request. Both profiles first check controller 200. J29 only uses an existing
controller. See [the factory evidence and cold-start behavior](pip-evidence.md).
Applications cannot force an output or select a different car profile.

Build the worker with `KOMBI_OUTPUT=pip` (the ARM default) and install
the matching plugin. The platform must provide the dedicated source
address `160.48.199.120` and an 800 × 480 secondary Screen output.
Each display must already have a window manager. Manager never assigns the address. It checks local availability before
offering graphics, then checks the remote sink and Screen on first use.
A failed open temporarily withdraws those features while typed output
remains available.

The emulator runs used a simulated parked-state guard, loopback transport
and a Screen adapter. On the G30 HUD, stock HMIEmu retained part of the last
image after a blank post. The local emulator with its overlay clear fix
showed a clean stop. Hardware cleanup and placement still need bench testing.

## Full-colour frames

Use [the fork SDK](https://github.com/ryseek/sdk/blob/main/docs/api.md#full-colour-hud-frames)
and the same native `hud` grant. Replace the former `kombi-video` declaration
and rebuild. Call `Hud::requestVideo()` once after initialization, wait for
`Hud::Video` in `features()`, submit complete frames with `video()` and
call `clear()` on stop. There is no separate acquire or release. The
scheduler gives video the same priority as maps. A turn can interrupt it.

The default input is a tightly packed 620 × 313 BGRA8 canvas. The renderer
centre-crops and scales it. For one-to-one pixels, use the native size
reported by `videoTarget()` after the receiver opens. A mismatched format
cannot select another sink. Older Managers ignore the opt-in request.
A host only advertises the extended mask to an opted-in SDK.

The matching plugin must report zero speed, Park, idle navigation and
inactive parking sensors. Unknown, stale and pre-launch observations
disable streaming. The display checks the queue roughly every 24 ms
during video, subject to transport and receiver timing. On 6WB a busy
terminal finishes its current transfer before sampling the latest frame.

## Ownership

The host coalesces ordinary requests at five polls per second. An opted-in
video socket wakes the host on input. Only a complete frame replaces the
app's volatile slot. Pause, clear or stop removes the slot. A record
expires 1200 ms after production even if a process dies. Hosts use
checked bridge files in volatile memory, one per app. As with other
bridge records this is cooperative IPC among signed programs on the same
unit. A process with unrestricted filesystem access is outside this model.

The queue holds one replaceable item per publisher. Each poll filters
unsupported requests. From highest to lowest, priority is turns, maps,
instruments, then custom graphics and text together. Equal priorities
rotate in app ID order at four-second intervals. A higher priority or
expiry ends a slice early. An active higher priority can keep the panel
for its full duration. An app cannot assign its own priority. The queue
never replays superseded frames.

Direct cluster writers (KOMBI B006, B009 or MOST 82/00 or 82/02) reserve
the surface for their entire session, including Android Auto. They
receive no shared socket. A single host supervises the display process.
It waits for explicit idle navigation status from iDrive. On takeover
it forgets its drawing state without clearing another owner's route.
Clearing on normal expiry and exit is best effort after connection loss
or a process crash. Verify takeover, cancellation, battery cycling and
terminal placement on each vehicle before relying on output.

## Protocol

`include/nbt/hud_wire.h` defines the complete codec shared with the SDK.
Version 1 has a 113-byte header. All fields are bytes, integers little
endian. The first four bytes are version, kind, detail and reserved zero.
Next come monotonic milliseconds (8), value (4) and a NUL-terminated
UTF-8 label (97) or packed drawing data for kind 7. Unused fields and padding must be zero.

| Kind | Direction | Content |
| --- | --- | --- |
| 0 | client to host, host to renderer | Clear |
| 1 | client to host, host to renderer | Single line |
| 2 | client to host, host to renderer | RPM and gear, with explicit missing values |
| 3 | client to host, host to renderer | Turn, distance in metres and road |
| 4 | host to renderer only | Another writer owns the display |
| 5 | renderer to host, host to client | Feature bits for text, instruments, turns, maps, graphics and video (1, 2, 4, 8, 16, 32). For video the value reports the active format, or zero for auto-fit. |
| 6 | client to host, host to renderer | Header plus one 3840-byte map as described in the SDK |
| 7 | client to host, host to renderer | 1–16 commands in the label field. Detail holds the count. Each command is six bytes, x0, y0, x1, y1, color index 0–3, operation 0 for line or 1 for filled rectangle. Same coordinates as maps. |
| 8 | client to host | One BGRA8 piece. Detail is the format and the value is its byte offset. |
| 9 | client to host | Opt into extended HUD features. No payload. |

Formats 0 through 5 mean auto-fit, 277 × 160, 620 × 313, 460 × 237,
250 × 116 and 184 × 89 respectively. Each datagram carries at most 3840
pixel bytes. The timestamp and format stay constant within a frame.
Offset zero starts a new frame. All other offsets must follow in order.
The last piece must bring the total to exactly width × height × 4 bytes.
The largest allocation for pixels is 776,240 bytes plus one validation
byte. The renderer reads the full record only for the winning publisher.

Unknown versions, kinds, flags, bad lengths, malformed text, future and
expired timestamps are rejected. Extend the feature mask and add a new
kind for new payloads. Keep existing encodings stable. App data never
names a car endpoint, method, hardware handle or filesystem location.
