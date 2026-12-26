# Open questions: the Galaxy S10's camera and flashlight

For `drivers/board/s10_torch.c`, `drivers/board/s10_camera.c` and `components/camera`. What the old iOS port showed on the
phone is said as such.

## cameracaptured

- Proven, from the crash stacks of a boot of the S10: the abort (`functionGraphs[0].nodes[0].name cannot be nil`) comes from
  `FigCapturePreloadShaders`, CoreImage building a stitched Metal function through our Metal driver. `inject_capture.c` leaves
  that preload out. With it the daemon stays up, on this port as on the old one.
- The cause under it is open: a function of CoreImage's has no name in our Metal driver. A filter that needs the same graph
  at capture time (portrait, a photographic style) would meet it again.

## Flashlight

- The registers, the currents and the button worked on the old port. Control Center's button needs the loader's `torch=3`
  here; not tried.
- No time limit and no temperature check, at up to 100 mA.

## Rear camera (S5K2L4)

- Seen on the phone under this kernel (iOS 27.2, `s10_cam=2` with the loader's `cam=5`): a live preview in the Camera app,
  upright and in colour, at 18 to 26 pictures a second, out of focus as the lens was not driven yet.
- Taken from the Galaxy S9+'s port (danstronics, iOS 27), where each was seen on the phone, and not seen here: a graph slower
  than the camera has pictures left out, the configuration iOS sets before a second photograph, the empty sensor
  calibrations, the silence at the start of a film. A photograph there also came as a burst of five for the fusion node;
  here the fusion scheme is held at 2, which should not ask for one.
- Video recording: iOS asks for HEVC of the whole picture, from a software encoder that will not keep up. The S9+ makes it
  H.264 at 1280x720. To do with the hardware encoder when there is one.
- The ring is mapped cached and flushed before each read; the old port's was ordinary kernel memory. A picture with stale
  stripes of 64 bytes would mean that this does not hold in the loader's window.
- Black level 64: assumed, as on the old port. No colour matrix (`fw/camera-s5k2l4.isp` does not exist): colours will be off.
- The sensor runs at 2016x1512, so a photo is that picture enlarged to 4032x3024 (camera_device.c), not 12 megapixels.
  Its 12 megapixel mode needs the sensor stopped and started again around each photo, over a slow bus, and 24 MB a frame.
- In the dark (from 4x of gain) a photo is four frames made one (`isp_merge()`): tried on made-up frames only.
- An exposure takes effect some two frames after it is written, and the frames say it after two old and two new frame times:
  Samsung's sources give no exact figure for this sensor. Said at once, as it was, the exposure's control swung without end in
  a simulation where the delay was three frames; whether the phone's picture did is not known.
- The CPU copies and packs each frame. The old port measured about 48 ms of CPU a frame for its whole chain; not measured here.
- The lens (AK7374, `s10_cam_focus=1`): never addressed on a phone, by either port. Address, bus, product, first position and
  the sleep before the first move are Samsung's (fimc-is-actuator-ak737x.c, the device tree). The walk back to 0 before its
  supply goes is ours: Samsung puts it to sleep where it is. The search goes from 8 to 384 of its 511; the module's own far
  and near ends are in its EEPROM and are said in the log ("the lens as calibrated"), and should replace those two once it is
  known whether they count 511 or 1023.
- CMU_TOP's ISPPRE bus is put back at the stop, which the old port did not do: a second start is untried.
- Filming is a slideshow on boot-hw52: one image stays for seconds, and the log has 400 frames in for 162 pictures given over
  14 s. The film's sound is noisy, while Voice Memos records clean. Neither cause is known.
- Only the preview's scaler is turned by us since f5395930. iOS' rotation and crop (the buffer's FinalCropRect) hold again for
  films and for the apps' video. From the disassembly; a film that fails with -21774 would mean that rectangle is not sound.
- Colours, left there (26 December 2026). What the code has: no colour matrix and no lens shading without the tuning file
  (never committed), Bayer order GRBG, black 64, white balance gains held to 0.5-4 and near 1 in the logs (R 1.0-1.14,
  B 1.03), sRGB's curve in buffers tagged 709 for the transfer and 601 for the matrix. Not checked: that the matrix and the
  range computed are the ones tagged, the Bayer order against Samsung's sources, and why the gains stay near 1.
- The tele (S5K3M3), the ultra-wide (S5K3P9) and the front sensor are not driven.
