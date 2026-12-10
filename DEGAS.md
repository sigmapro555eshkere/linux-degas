# linux-degas

Linux kernel sources for the Xiaomi 14T (degas, MediaTek MT6897).

The `degas-base` branch contains the Linux 7.3.5 release archive.
The `degas-bringup` branch contains the Xiaomi 14T port on top of that release.

The MediaTek connectivity and modem code in
`drivers/misc/mediatek/{connectivity,eccci,ccci_util,ccmni}` was imported from
the `degas` branch of [nyxianglyph/linux_xiaomi_degas], a fork of
[MT6895-Mainline/linux]. The donor archive identifies commit
`fa3ee90f65ab5748d3698a4b8a150c95a42de6a2`. This tree also includes local
adaptations to those drivers.

See [COPYING](COPYING) and [LICENSES](LICENSES) for the kernel license and
the individual source files for their copyright and license notices.

[nyxianglyph/linux_xiaomi_degas]: https://github.com/nyxianglyph/linux_xiaomi_degas
[MT6895-Mainline/linux]: https://github.com/MT6895-Mainline/linux
