# Xiaomi 14T N12A display profile for Plasma Mobile

The EFI DRM output on the tested phone provided no EDID. KWin assumed
sRGB and passed the RGB values of ordinary SDR content through unchanged.
On a panel with a wider gamut this can make colors look too saturated.

`degas-n12a-p3.icc` describes the panel using P3 primaries, a D65 white
point and KWin's SDR gamma of 2.2. The N12A panel data from nyx specifies
`MTK_DRM_COLOR_MODE_DISPLAY_P3`. [Xiaomi's specifications](https://www.mi.com/global/product/xiaomi-14t/specs/)
also list a P3 gamut. This profile estimates the panel response. Measuring
the actual output of an individual unit requires a colorimeter.

## Apply the profile

Run these commands from this directory in the phone's Plasma session.
Check the output name and the current profile first. The tested phone
used `Unknown-1` with the sRGB source and no assigned profile.

```sh
kscreen-doctor -o
profile="$HOME/.local/share/color/icc/degas-n12a-p3.icc"
install -Dm0644 degas-n12a-p3.icc "$profile"
kscreen-doctor "output.Unknown-1.iccprofile.$profile" output.Unknown-1.colorProfileSource.ICC
kscreen-doctor -o
```

KWin saves the selection in `~/.config/kwinoutputconfig.json`. Apply
the profile only to the display. Keep the original profiles of images
and documents. The setting leaves the refresh rate and scale unchanged.

To return to the default sRGB source, run

```sh
kscreen-doctor output.Unknown-1.colorProfileSource.sRGB
```

## Rebuild on the host

The checked-in profile was generated with Little CMS 2.20. The ICC header
includes a creation time and a profile ID that depends on it. Compare
the tag table and payload starting at byte offset 128.

```sh
work=$(mktemp -d)
cc -O2 -Wall -Wextra generate.c -o "$work/generate" -llcms2
"$work/generate" "$work/rebuilt.icc"
cmp -i 128 degas-n12a-p3.icc "$work/rebuilt.icc"
```

SHA-256 of the file tested on the phone
`ba3df7d1da12c91fe2d8b94cd4457a5f310c5196e7d804c5319f8172e4dc6912`.

## Device checks on 2026-12-12

The generator contains two KWin 6.8.4 workarounds. An identity MHC2
transform allows KWin to omit a redundant gamma conversion. Adjusting
the input white y by −0.000002 before ICC encoding avoided an extra
full-screen pass caused by rounding. Retest both after KWin upgrades.
The profile is intended for SDR with night light off. Other brightness
settings and HDR were outside this test.

On Fedora 45 the active DRM framebuffer was sampled at the centers of
12 solid color patches. Red changed from (255, 0, 0) to (233, 54, 40).
Black, mid-gray and white stayed unchanged. Every channel was within
two 8-bit levels of the calculated value. All 12 patches gave the same
results after locking and unlocking the phone.

A separate full-screen EGL animation at 1220×2712 and 120 Hz averaged
120.10 FPS over 3600 presentations. The 95th percentile frame interval
was 8.339 ms. Six of 3599 intervals exceeded 12.5 ms. The display driver
reported zero transfer errors.
