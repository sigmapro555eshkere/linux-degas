# Xiaomi 14T P2 display on Fedora

Use a kernel with `CONFIG_DEGAS_DISP=y`, the EFI DRM driver and
`degas_fps=p2` on the kernel command line. The hardware test used
Plasma Mobile on Wayland, a 1220×2712 output at scale 2 and Mesa 26.3.1
with Zink on PanVK. Check the output in the active session with
`kscreen-doctor -o` and select **120 Hz** in Display Configuration.
The preferred P2 mode in this branch is 144 Hz. KWin can remember a
different mode for the user.

If SDR colors look oversaturated, see the [N12A display profile](color/README.md)
for the tested ICC file, installation and rollback instructions. The
profile can be applied independently of the frame timing settings.

## Enable the pipeline

On the phone, run these commands from this directory. The kernel checks
the P2 panel and requires TE synchronization before enabling the pipeline.
Test the switches in memory first.

```sh
cd /sys/kernel/degas-disp
echo 1 | sudo tee te_sync
echo 1 | sudo tee pipeline
echo 1 | sudo tee pipeline_boost
sudo cat te_sync pipeline pipeline_boost pipeline_stats
cd -
```

For full unscaled primary planes, the driver copies 128 rows at a time
behind both overlay read positions. It waits for the last transfer to
finish before writing the last band. The DRM flip can complete while the
panel transfer is still running. A separate CPU frequency request raises
the minimum on the two faster clusters to 2.2 GHz for bursts of frames.
The request expires after 48 ms without renewal. Sustained animations
can increase power consumption.

The two `degas-display-*.conf` files are optional systemd tmpfiles rules
for `/etc/tmpfiles.d/`. They set the tested TE timing and enable both
switches at startup. The 2000 µs advance only applies at 144 Hz.
The two numbered files are optional KWin service overrides for
`/etc/systemd/user/plasma-kwin_wayland.service.d/`. They set a 9400 µs
safety margin and force a full repaint to avoid stale pixels. Review
existing overrides before installing. The KWin changes take effect
after a new Plasma login.

To return to synchronous transfers, write 0 to `pipeline_boost`, then
to `pipeline`, and remove the installed `degas-display-update.conf`.
Restore any previous KWin overrides separately if required.

## Measure frame delivery

Keep the display unlocked and the test window in front.

* `python3 measure-degas-presentation.py > presentation.log` runs a
  640×800 shared-memory client. The first line summarizes 1200 Wayland
  presentation timestamps after ten warm-up frames. The remaining lines
  contain timestamps, refresh intervals, sequence numbers and flags.
  `late_120hz` counts intervals longer than 12.5 ms.
* Open `scroll.html` in a browser to scroll a local list of 200 cards at
  900 CSS pixels per second. Run `python3 lines.py` in a terminal to
  generate up to 240 lines per second for 25 seconds.
* From a separate SSH session, run `sudo python3 measure-dsi.py --seconds 10`
  during the animation. This counts completed transfers for the entire
  display. Other windows and shell animations count too. The script only
  reads the counters at the boundaries because reading drains the last
  transfer. The counter `gaps12500us` includes intentional pauses.

## Device measurements on 2026-12-12

The phone ran the two display changes on top of `6df2541`. The branch
also contains later TE, preferred-mode and CPU idle defaults. The
combined arm64 kernel passed a Fedora boot test in QEMU. The hardware
results below refer to the earlier test build.

In a local diagnostic run each application used a fresh temporary
profile. The observer requested `wp_presentation` feedback on each
surface commit and numbered each new non-null buffer attachment. The
first confirmed presentation for each attachment on the main surface
counted once. This accounts for clients that commit several times
without attaching new content. The observer ran only in the test
processes and is separate from the shared-memory example above.

Each sample covers ten seconds after startup. The two Firefox trials
used 13 seconds of warm-up. The other rows used seven seconds.
The last column counts transfers over a separately timed interval
of approximately ten seconds.

| Application | Workload | Presented frames | FPS | 95th percentile interval | DSI updates/s |
| --- | --- | ---: | ---: | ---: | ---: |
| Alacritty 0.17.0 | Terminal output | 1198 | 119.8 | 8.35 ms | 119.75 |
| QMLKonsole 26.08.3 | Terminal output | 198 | 19.8 | 58.20 ms | 19.87 |
| Angelfish 26.08.3 | Local scroll | 601 | 60.1 | 24.95 ms | 60.03 |
| Firefox 161.0 | Local scroll, run 1 | 592 | 59.2 | 33.25 ms | 70.49 |
| Firefox 161.0 | Local scroll, run 2 | 609 | 60.9 | 30.34 ms | 70.49 |

The display driver reported zero transfer errors. Alacritty had five
intervals longer than 12.5 ms. A separate 30-second fullscreen EGL
animation reached 120.24 FPS. The app results depend on the workload
and include the cost of the observer.
