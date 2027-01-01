# Third-party notices

| Component | Where | Licence | Notes |
|---|---|---|---|
| dream-recomp | `engine/` | GPL-2.0 | phobos665; vendored subtree, changes listed in `docs/engine-changes.md` |
| Flycast (portions, via dream-recomp) | `engine/runtime/src/aica/` and others | GPL-2.0 | flyinghead and contributors; see the engine's ADR 1 |
| Flycast Broadband Adapter (portions) | `engine/runtime/src/net/` (`bba.cpp`, `isp_flash.cpp` rewritten from `core/hw/bba/bba.cpp` and `core/hw/flashrom/nvmem.cpp`; `rtl8139c.cpp/.h` copied) | GPL-2.0 or later | flyinghead; Flycast commit 3ca60892cc2d852cec41a49f9398ec0cf22ed15b (2026-12-12) |
| Flycast network gateway | `engine/runtime/src/net/picoppp.cpp`, `dns.cpp` (copied unchanged), `src/net/flycast/` (`net_platform.h`, `netservice.h`, `picoppp.h`, `util/tsqueue.h`, `util/shared_this.h` copied; the rest written as stand-ins) | GPL-2.0 or later | flyinghead and reicast contributors; Flycast commit 3ca60892cc2d852cec41a49f9398ec0cf22ed15b |
| picoTCP (Flycast's copy) | `engine/third_party/picotcp/` | GPL-2.0 or GPL-3.0 (used under GPL-2.0; `COPYING` kept) | Altran / TASS Belgium NV and contributors; Flycast changes by flyinghead |
| asio (not vendored: fetched at configure time) | build tree `_deps/dream_asio-src` | Boost Software License 1.0 | Christopher M. Kohlhoff; commit d3402006e84efb6114ff93e4f2b8508412ed80d5 |
| QEMU RTL8139 and PCI code (via Flycast) | `engine/runtime/src/net/rtl8139c.cpp`, PCI helpers at the end of `bba.cpp` | MIT-style (notices kept in the files) | Igor Kovalenko, Fabrice Bellard and QEMU contributors |
| libchdr | `engine/third_party/libchdr` (submodule) | BSD-3-Clause | rtissera |
| toml++ | `engine/third_party/tomlplusplus` | MIT | Mark Gillard |
| doctest | `engine/third_party/doctest` | MIT | engine tests only |
| stb_image 2.34 | `engine/third_party/stb/stb_image.h` | MIT or public domain (dual; text at the end of the file) | Sean Barrett and contributors; commit 1da9ade1e66195252114f5da497f244704a6c58d; reads JPEG, BMP and GIF for the picture import where there is no Windows reader (Linux) |
| SDL3 | fetched to `.deps/`, not committed | zlib | libsdl.org; shipped as SDL3.dll in Windows packages |
| RmlUi 6.3 | fetched at configure time (`cmake/DreamcompFrontend.cmake`), not committed | MIT | Michael R. P. Ragazzon and contributors; the launcher UI, statically linked, incl. its SDL3 platform/renderer backends |
| FreeType 2.14.3 | fetched at configure time, not committed | FTL or GPL-2.0 (dual) | The FreeType Project; used under GPL-2.0 (or FTL); statically linked into the launcher |
| Inter 4.1 | downloaded at configure time (SHA-256 checked), shipped in `<exe dir>/frontend/fonts/` | SIL OFL 1.1 | Rasmus Andersson; licence shipped as `Inter-LICENSE.txt` |
| PromptFont 1.10 | downloaded at configure time (SHA-256 checked), shipped in `<exe dir>/frontend/fonts/` | SIL OFL 1.1 | Yukari "Shinmera" Hafner; controller prompt glyphs; licence shipped as `PromptFont-LICENSE.txt` |
| Vulkan loader | system | Apache-2.0 | |
| Widescreen values for some titles | port sources | — | facts taken from Flycast's `core/cheats.cpp` table (GPL-2.0), credited at the use site |
