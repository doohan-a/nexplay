# Other people's work in nexplay's packages

nexplay itself is under the [GNU GPL, version 3](LICENSE). Its packages also carry the programs and libraries below, unchanged,
each under its own licence. Not every package has them all: the Windows and 64-bit Linux PC packages have `pi-qemu`, the
others don't.

## Their source

Each entry links to its source. For anything here under the GPL or LGPL, except the Windows build of qemu, whose source is
with its builder (below), nexplay's maintainer will also give anyone who asks a complete copy of the source of the version in
the package, for no more than the cost of sending it, for at least three years from that package's release. To ask, open an
[issue](https://github.com/doohan-a/nexplay/issues) and say which package it is.

The licences' texts: GPL 3 is in [LICENSE](LICENSE); [GPL 2](https://www.gnu.org/licenses/old-licenses/gpl-2.0.html) and
[LGPL 2.1](https://www.gnu.org/licenses/old-licenses/lgpl-2.1.html) are `COPYING` and `COPYING.LIB` in a package's `pi-qemu`.

## SDL2 (Windows and Linux packages, but 32-bit x86)

SDL 2.32.10, zlib licence (`SDL2-LICENSE.txt` in the package). [Source](https://github.com/libsdl-org/SDL/releases/tag/release-2.32.10).
`SDL2.dll` is SDL's own build; the Linux ones are built by `tools/build-sdl2.py`.

## pi-qemu: the small ARM computer for the Pi's programs

nexplay starts it as a separate program.

| What | Licence | Source |
| --- | --- | --- |
| `vmlinuz-lts`: Linux 7.3.9, Alpine Linux's build for armv7 | GPL 2 | [linux-7.3.9.tar.xz](https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.3.9.tar.xz), [Alpine's recipe, patches and settings](https://gitlab.alpinelinux.org/alpine/aports/-/tree/2d07ba48bf5c9436a4dec53ea5cd9b8cbab4c859/main/linux-lts) |
| `lib/`: the GNU C library, Debian's libc6 2.41-12+deb13u6 for armhf | LGPL 2.1 or later (`lib/copyright`) | [Debian's source package](https://snapshot.debian.org/package/glibc/2.41-12%2Bdeb13u6/) |
| `nextpi-arm`: nexplay's own `src/pivm-arm.c` and `src/nextpi.c`, with the musl C library in it | GPL 3; musl: MIT | this repository; [musl](https://musl.libc.org) |

### qemu for Linux (`pi-qemu/host`)

qemu 11.1.4 ([source](https://download.qemu.org/qemu-11.1.4.tar.xz)) and the libraries it loads, as built by Alpine Linux 3.25.
A recipe has the address of the exact source, and any patches.

| Package | Licence | Home | Source |
| --- | --- | --- | --- |
| brotli-libs 1.2.1-r0 | MIT | [home](https://github.com/google/brotli) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/0555dfaca900c89acfda49a7dd7decc547dcd6a6/main/brotli) |
| capstone 5.0.9-r0 | BSD-3-Clause-Clear | [home](https://www.capstone-engine.org) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/c9594a68fc477caf63d30d99855239233d7dcbbe/community/capstone) |
| glib 2.90.2-r0 | LGPL-2.1-or-later | [home](https://developer.gnome.org/glib/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/fa4232ca1f91623a9a0ddc8c22818f2b38c5895d/main/glib) |
| gmp 6.3.0-r4 | LGPL-3.0-or-later OR GPL-2.0-or-later | [home](https://gmplib.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/206e7b39f7884d62a174aba4d33a42454518c1c2/main/gmp) |
| gnutls 3.8.14-r0 | LGPL-2.1-or-later | [home](https://www.gnutls.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/a155eabe6565129438d11a5cc994177350f6e538/main/gnutls) |
| libaio 0.3.113-r3 | LGPL-2.1-or-later | [home](https://codeberg.org/jmoyer/libaio) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/3800d0c70ebf35d7e7aeb9e554a10ef588dc516d/main/libaio) |
| libblkid 2.42.4-r3 | LGPL-2.1-or-later | [home](https://git.kernel.org/cgit/utils/util-linux/util-linux.git) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/087ea48145e24307010ba91f403c5ff8f402568c/main/util-linux) |
| libbpf 1.8.0-r0 | LGPL-2.1-only OR BSD-2-Clause | [home](https://github.com/libbpf/libbpf) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/adc0f75478561a818c7e0d1b79002a7acedf2d2b/main/libbpf) |
| libbz2 1.0.8-r6 | bzip2-1.0.6 | [home](https://sourceware.org/bzip2/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/33283848034c9885d984c8e8697c645c57324938/main/bzip2) |
| libdw 0.195-r0 | GPL-3.0-or-later AND ( GPL-2.0-or-later OR LGPL-3.0-or-later ) | [home](https://sourceware.org/elfutils/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/8f13294206888f3dd44ed74a8eb3dd9934499e81/main/elfutils) |
| libeconf 0.8.8-r0 | MIT | [home](https://github.com/openSUSE/libeconf) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/5eca3b0c3affd6256661bd6c5e1ba83e705b4f9a/main/libeconf) |
| libelf 0.195-r0 | GPL-3.0-or-later AND ( GPL-2.0-or-later OR LGPL-3.0-or-later ) | [home](https://sourceware.org/elfutils/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/8f13294206888f3dd44ed74a8eb3dd9934499e81/main/elfutils) |
| libfdt 1.7.2-r2 | GPL-2.0-or-later OR BSD-2-Clause | [home](https://git.kernel.org/pub/scm/utils/dtc/dtc.git/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/8dd31e9c977074f84553fd6a57f57f609044824b/main/dtc) |
| libffi 3.8.3-r0 | MIT | [home](https://sourceware.org/libffi/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/d99c3fd8c7f7a57b42ca1d1dca5638879aac924c/main/libffi) |
| libgcc 15.2.0-r9 | GPL-2.0-or-later AND LGPL-2.1-or-later | [home](https://gcc.gnu.org) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/21530a8b7b00b34c648a6b3744d461f32203a885/main/gcc) |
| libidn2 2.3.8-r0 | GPL-2.0-or-later OR LGPL-3.0-or-later | [home](https://www.gnu.org/software/libidn#libidn2) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/8240e09aa2fdd8f9979b2016be082273965aff0c/main/libidn2) |
| libintl 1.0-r0 | LGPL-2.1-or-later | [home](https://www.gnu.org/software/gettext/gettext.html) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/a0b12dbf67fb047e79a1b76c6dfe6f2904d0d391/main/gettext) |
| libjpeg-turbo 3.1.3-r0 | BSD-3-Clause AND IJG AND Zlib | [home](https://libjpeg-turbo.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/5fe6bebf850fc964a8525c81548397c39cb6f7cd/main/libjpeg-turbo) |
| libmount 2.42.4-r3 | LGPL-2.1-or-later | [home](https://git.kernel.org/cgit/utils/util-linux/util-linux.git) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/087ea48145e24307010ba91f403c5ff8f402568c/main/util-linux) |
| libpng 1.6.59-r0 | Libpng | [home](http://www.libpng.org) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/a25817f5080047111598530e33f3589ff819d840/main/libpng) |
| libsasl 2.1.28-r9 | BSD-3-Clause-Attribution AND BSD-4-Clause | [home](https://www.cyrusimap.org/sasl/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/fac808c0fddf93e8980ec1f55972e6f69b78ba6f/main/cyrus-sasl) |
| libseccomp 2.6.2-r0 | LGPL-2.1-or-later | [home](https://github.com/seccomp/libseccomp) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/1873f25f664d77b27f5fec97e36e735d41821b31/main/libseccomp) |
| libslirp 4.9.8-r0 | BSD-3-Clause | [home](https://gitlab.freedesktop.org/slirp/libslirp) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/c964aa1a2f253e294b884ad7b95c5c4b899b8c21/community/libslirp) |
| libstdc++ 15.2.0-r9 | GPL-2.0-or-later AND LGPL-2.1-or-later | [home](https://gcc.gnu.org) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/21530a8b7b00b34c648a6b3744d461f32203a885/main/gcc) |
| libtasn1 4.21.0-r1 | LGPL-2.1-or-later | [home](https://www.gnu.org/software/gnutls/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/07f594b86874e6aa9781c35fab4b3481662b7c12/main/libtasn1) |
| libunistring 1.4.2-r0 | GPL-2.0-or-later OR LGPL-3.0-or-later | [home](https://www.gnu.org/software/libunistring/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/30d9f19340385b2cd16eaf1cc6a9a8b30c4afe1c/main/libunistring) |
| liburing 2.15-r0 | LGPL-2.1-or-later OR MIT | [home](https://git.kernel.org/pub/scm/linux/kernel/git/axboe/liburing.git/tree/README) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/7344d017446e17dc6925a188d5ccfedf8f4f4edd/main/liburing) |
| lzo 2.10-r5 | GPL-2.0-or-later | [home](https://www.oberhumer.com/opensource/lzo) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/03fe9a0a61940d07592e897e7a5983e2c7d91fff/main/lzo) |
| musl 1.2.6-r7 | MIT | [home](https://musl.libc.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/68e3a21a1aa6cc7d2b493f6dcf2e3489d85bccac/main/musl) |
| musl-fts 1.2.7-r7 | BSD-3-Clause | [home](https://github.com/void-linux/musl-fts/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/4e8cdf57b4b8e4d2ce691447ea0dc2fcf7c4e281/main/musl-fts) |
| nettle 3.10.2-r0 | GPL-2.0-or-later OR LGPL-3.0-or-later | [home](https://www.lysator.liu.se/~nisse/nettle/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/bf898e6d067c1c0ecc0f5ff39c79fc893399acd8/main/nettle) |
| numactl 2.0.19-r0 | LGPL-2.1-only | [home](https://github.com/numactl/numactl) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/ac972e48bfad3673dd72e92890f04ffd879215be/main/numactl) |
| p11-kit 0.26.2-r1 | BSD-3-Clause | [home](https://p11-glue.freedesktop.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/ee64d9bdc216cf3813c7d3807aedb83f22e4455b/main/p11-kit) |
| pcre2 10.49-r0 | BSD-3-Clause | [home](https://pcre.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/da48785f59e5dda94cfe8e5017f13499dbde6e8d/main/pcre2) |
| pixman 0.46.4-r0 | MIT | [home](https://gitlab.freedesktop.org/pixman) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/9337ac809a431f004386ea3e279e3d55f770e7d3/main/pixman) |
| qemu-system-arm 11.1.4-r0 | GPL-2.0-only AND LGPL-2.1-only | [home](https://qemu.org/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/0c978d6e217d5c67624e21e84224ec356b064679/community/qemu) |
| snappy 1.2.2-r0 | BSD-3-Clause | [home](https://github.com/google/snappy) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/80871bcad6fe1a49274344d6c8ab140ce1bab014/main/snappy) |
| vde2-libs 2.3.3-r7 | GPL | [home](https://github.com/virtualsquare/vde-2) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/835b8a33d3878ce68aa40b865c675dba6f2f91d6/community/vde2) |
| xz-libs 5.8.5-r0 | GPL-2.0-or-later AND 0BSD AND Public-Domain AND LGPL-2.1-or-later | [home](https://tukaani.org/xz/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/9d880e4d52b41141cc81ecd3e4ad39d7eb607923/main/xz) |
| zlib 1.4-r0 | Zlib | [home](https://zlib.net/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/b2950bb0ed4be3c96c018350a4d1848316bf211c/main/zlib) |
| zstd-libs 1.6.0-r1 | BSD-3-Clause OR GPL-2.0-or-later | [home](https://facebook.github.io/zstd/) | [recipe](https://gitlab.alpinelinux.org/alpine/aports/-/tree/feb6f46f38c5a25cb9b9cebb594733e9edea6be1/main/zstd) |

### qemu for Windows (`qemu-system-arm.exe` and the DLLs)

qemu 11.2.0 (v11.2.0-12142-g6a538989ad), GPL 2 and LGPL 2.1, as built by [Stefan Weil](https://qemu.weilnetz.de/w64/). Source:
[his repository](https://github.com/stweil/qemu/tree/ar7), and [qemu's own 11.2.0](https://download.qemu.org/qemu-11.2.0.tar.xz).

The DLLs are libraries from the [MSYS2](https://www.msys2.org) project (clang64); [all their sources](https://repo.msys2.org/mingw/sources/)
are kept there by package name (`mingw-w64-` and the name here).

| Files | Package | Licence | Home |
| --- | --- | --- | --- |
| libaom.dll | aom | BSD-2-Clause | [home](https://aomedia.org/) |
| libatk-1.0-0.dll | at-spi2-core | LGPL-2.1-or-later | [home](https://gnome.pages.gitlab.gnome.org/at-spi2-core/atk/) |
| brlapi-0.8.dll | brltty | LGPL-2.1-or-later | [home](https://brltty.app/) |
| libbrotlicommon.dll, libbrotlidec.dll, libbrotlienc.dll | brotli | MIT | [home](https://github.com/google/brotli) |
| libbz2-1.dll | bzip2 | its own (free) | [home](https://sourceware.org/bzip2/) |
| libcairo-2.dll, libcairo-gobject-2.dll | cairo | LGPL-2.1-or-later OR MPL-1.1 | [home](https://cairographics.org/) |
| libcapstone.dll | capstone | BSD-3-Clause | [home](https://www.capstone-engine.org/) |
| libcurl-4.dll | curl | MIT | [home](https://curl.se/) |
| libsasl2-3.dll | cyrus-sasl | its own (free) | [home](https://www.cyrusimap.org/sasl/) |
| libdav1d-7.dll | dav1d | BSD-2-Clause | [home](https://code.videolan.org/videolan/dav1d) |
| libdb-6.2.dll | db | AGPL-3.0-or-later | [home](https://www.oracle.com/technetwork/database/database-technologies/berkeleydb/overview/index.html) |
| libfdt-1.dll | dtc | GPL-2.0-or-later | [home](https://git.kernel.org/pub/scm/utils/dtc/dtc.git/) |
| libexpat-1.dll | expat | MIT | [home](https://libexpat.github.io/) |
| libfontconfig-1.dll | fontconfig | its own (free) | [home](https://www.freedesktop.org/wiki/Software/fontconfig/) |
| libfreetype-6.dll | freetype | GPL-2.0-or-later OR FTL | [home](https://www.freetype.org/) |
| libfribidi-0.dll | fribidi | LGPL-2.1-or-later | [home](https://github.com/fribidi/fribidi) |
| libgdk_pixbuf-2.0-0.dll | gdk-pixbuf2 | LGPL-2.1-or-later | [home](https://gitlab.gnome.org/GNOME/gdk-pixbuf) |
| libintl-8.dll | gettext | GPL-3.0-or-later AND LGPL-2.1-or-later | [home](https://www.gnu.org/software/gettext/) |
| libgio-2.0-0.dll, libglib-2.0-0.dll, libgmodule-2.0-0.dll, libgobject-2.0-0.dll | glib2 | LGPL-2.1-or-later | [home](https://gitlab.gnome.org/GNOME/glib) |
| libgmp-10.dll | gmp | LGPL-3.0-or-later AND GPL-2.0-or-later | [home](https://gmplib.org/) |
| libgnutls-30.dll | gnutls | GPL-3.0-or-later AND LGPL-2.1-or-later | [home](https://www.gnutls.org/) |
| libgraphite2.dll | graphite2 | LGPL-2.1-or-later | [home](https://github.com/silnrsi/graphite) |
| libgstapp-1.0-0.dll | gst-plugins-base | LGPL-2.1-or-later | [home](https://gstreamer.freedesktop.org/) |
| libgstbase-1.0-0.dll, libgstreamer-1.0-0.dll | gstreamer | LGPL-2.1-or-later | [home](https://gstreamer.freedesktop.org/) |
| libgdk-3-0.dll, libgtk-3-0.dll | gtk3 | LGPL-2.1-or-later | [home](https://www.gtk.org/) |
| libharfbuzz-0.dll | harfbuzz | MIT | [home](https://harfbuzz.github.io/) |
| libhwy.dll | highway | Apache-2.0 | [home](https://github.com/google/highway) |
| libjack64.dll | jack2 | GPL-2.0-or-later AND LGPL-2.1-or-later | [home](https://jackaudio.org/) |
| libjbig-0.dll | jbigkit | GPL-2.0 | [home](https://www.cl.cam.ac.uk/~mgk25/jbigkit/) |
| liblcms2-2.dll | lcms2 | MIT AND GPL-3.0-or-later | [home](https://www.littlecms.com/color-engine/) |
| libLerc.dll | lerc | Apache-2.0 | [home](https://github.com/Esri/lerc) |
| libavif-16.dll | libavif | BSD-2-Clause | [home](https://github.com/AOMediaCodec/libavif) |
| libc++.dll | libc++ | Apache-2.0 WITH LLVM-exception | [home](https://libcxx.llvm.org/) |
| libcacard-0.dll | libcacard | LGPL-2.1-or-later | [home](https://gitlab.freedesktop.org/spice/libcacard) |
| libdatrie-1.dll | libdatrie | LGPL | [home](https://linux.thai.net/projects/datrie) |
| libdeflate.dll | libdeflate | MIT | [home](https://github.com/ebiggers/libdeflate) |
| libepoxy-0.dll | libepoxy | MIT | [home](https://github.com/anholt/libepoxy) |
| libffi-8.dll | libffi | MIT | [home](https://sourceware.org/libffi) |
| libiconv-2.dll | libiconv | LGPL-2.1-or-later AND GPL-3.0-or-later | [home](https://www.gnu.org/software/libiconv/) |
| libidn2-0.dll | libidn2 | GPL-2.0-or-later AND LGPL-3.0-or-later | [home](https://www.gnu.org/software/libidn/#libidn2) |
| libjpeg-8.dll | libjpeg-turbo | BSD-like | [home](https://libjpeg-turbo.virtualgl.org/) |
| libjxl.dll, libjxl_cms.dll | libjxl | BSD-3-Clause | [home](https://jpeg.org/jpegxl/) |
| libnfs-16.dll | libnfs | BSD-2-Clause AND LGPL-2.1-or-later AND GPL-3.0-or-later | [home](https://github.com/sahlberg/libnfs/) |
| libpng16-16.dll | libpng | its own (free) | [home](http://www.libpng.org/pub/png/libpng.html) |
| libpsl-5.dll | libpsl | MIT | [home](https://rockdaboot.github.io/libpsl/) |
| libslirp-0.dll | libslirp | BSD-3-Clause | [home](https://gitlab.freedesktop.org/slirp/libslirp) |
| libssh.dll | libssh | LGPL-2.1-or-later | [home](https://www.libssh.org/) |
| libssh2-1.dll | libssh2 | BSD-3-Clause | [home](https://libssh2.org/) |
| libsystre-0.dll | libsystre | BSD-2-Clause | [home](https://github.com/msys2/MINGW-packages/tree/master/mingw-w64-libsystre) |
| libtasn1-6.dll | libtasn1 | GPL-3.0-or-later AND LGPL-2.1-or-later | [home](https://www.gnu.org/software/libtasn1/) |
| libthai-0.dll | libthai | LGPL-2.1-or-later | [home](https://linux.thai.net/projects/libthai) |
| libtiff-6.dll | libtiff | MIT | [home](https://libtiff.gitlab.io/libtiff/) |
| libtre-5.dll | libtre | BSD | [home](https://github.com/laurikari/tre) |
| libu2f-emu-0.dll | libu2f-emu | GPL-2.0-or-later | [home](https://github.com/Agnoctopus/libu2f-emu) |
| libunistring-5.dll | libunistring | LGPL-3.0-or-later OR GPL-3.0-or-later | [home](https://www.gnu.org/software/libunistring) |
| libusb-1.0.dll | libusb | LGPL-2.1 | [home](https://libusb.info/) |
| libsharpyuv-0.dll, libwebp-7.dll, libwebpdemux-2.dll | libwebp | BSD-3-Clause | [home](https://developers.google.com/speed/webp/) |
| libwinpthread-1.dll | winpthreads | MIT AND BSD-3-Clause | [home](https://www.mingw-w64.org/) |
| libyuv.dll | libyuv | BSD-3-Clause | [home](https://chromium.googlesource.com/libyuv/libyuv) |
| liblz4.dll | lz4 | BSD-2-Clause AND GPL-2.0-or-later | [home](https://lz4.github.io/lz4/) |
| liblzo2-2.dll | lzo2 | GPL-2.0-or-later | [home](https://www.oberhumer.com/opensource/lzo) |
| libncursesw6.dll | ncurses | MIT | [home](https://www.gnu.org/software/ncurses/) |
| libhogweed-7.dll, libnettle-9.dll | nettle | GPL-2.0-or-later AND LGPL-3.0-or-later | [home](https://www.lysator.liu.se/~nisse/nettle) |
| libnspr4.dll, libplc4.dll, libplds4.dll | nspr | MPL-2.0 | [home](https://developer.mozilla.org/en-US/docs/Mozilla/Projects/NSPR) |
| nss3.dll, nssutil3.dll | nss | MPL-2.0 | [home](https://firefox-source-docs.mozilla.org/security/nss/index.html) |
| libcrypto-4-x64.dll, libssl-4-x64.dll | openssl | Apache-2.0 | [home](https://openssl-library.org) |
| libopus-0.dll | opus | BSD-3-Clause | [home](https://www.opus-codec.org/) |
| liborc-0.4-0.dll | orc | its own (free) | [home](https://gitlab.freedesktop.org/gstreamer/orc) |
| libp11-kit-0.dll | p11-kit | BSD-3-Clause | [home](https://p11-glue.freedesktop.org/p11-kit.html) |
| libpango-1.0-0.dll, libpangocairo-1.0-0.dll, libpangoft2-1.0-0.dll, libpangowin32-1.0-0.dll | pango | LGPL-2.1 | [home](https://www.pango.org/) |
| libpcre2-8-0.dll | pcre2 | BSD-3-Clause | [home](https://pcre.org/) |
| libpixman-1-0.dll | pixman | MIT | [home](https://gitlab.freedesktop.org/pixman/pixman) |
| librav1e.dll | rav1e | BSD-2-Clause | [home](https://github.com/xiph/rav1e/) |
| SDL2.dll | sdl2-compat | Zlib | [home](https://github.com/libsdl-org/sdl2-compat) |
| SDL2_image.dll | sdl2-image | Zlib | [home](https://github.com/libsdl-org/SDL_image) |
| SDL3.dll | sdl3 | Zlib | [home](https://libsdl.org/) |
| libsnappy.dll | snappy | BSD-3-Clause | [home](https://github.com/google/snappy) |
| libspice-server-1.dll | spice | LGPL-2.1-or-later | [home](https://www.spice-space.org/) |
| libSvtAv1Enc-4.dll | svt-av1 | BSD-3-Clause-Clear | [home](https://github.com/AOMediaCodec/SVT-AV1) |
| libusbredirparser-1.dll | usbredir | GPL-2.0-or-later AND LGPL-2.1-or-later | [home](https://www.spice-space.org/usbredir.html) |
| libvirglrenderer-1.dll | virglrenderer | MIT | [home](https://docs.mesa3d.org/drivers/virgl/) |
| liblzma-5.dll | xz | 0BSD AND LGPL-2.1-or-later AND GPL-2.0-or-later | [home](https://tukaani.org/xz) |
| libz-1.dll, zlib1.dll | zlib | Zlib | [home](https://www.zlib.net/) |
| libzstd.dll | zstd | BSD-3-Clause OR GPL-2.0-or-later | [home](https://facebook.github.io/zstd/) |

## The THESpectrum package

| What | Licence | Source |
| --- | --- | --- |
| `sunxi-fel.exe`: linux-sunxi's sunxi-tools 1.4.2 | GPL 2 | [sunxi-tools](https://github.com/linux-sunxi/sunxi-tools/tree/v1.4.2), and in the package (`fel/source`) |
| libusb 1.0.30, in it | LGPL 2.1 | [libusb](https://github.com/libusb/libusb/releases/tag/v1.0.30), and in the package (`fel/source`) |
| `mii.ko`, `usbnet.ko`, `cdc_ether.ko`: Linux 3.4.39's drivers | GPL 2 | [Allwinner's kernel](https://github.com/allwinner-zh/linux-3.4-sunxi), and in the package (`net-source`) |

What its scripts fetch from elsewhere is listed in the package's `fel/THIRD-PARTY.txt`.
