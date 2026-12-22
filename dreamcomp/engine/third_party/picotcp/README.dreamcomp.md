# picoTCP (Flycast's copy)

User-mode TCP/IP stack used by the Broadband Adapter gateway (`runtime/src/net/picoppp.cpp`).
Copied from Flycast `core/deps/picotcp` at commit 3ca60892cc2d852cec41a49f9398ec0cf22ed15b
(2026-12-12): Flycast's copy carries its own changes (proxied devices, extended socket calls) that
the gateway needs, and upstream picoTCP is archived. Only the modules Flycast builds are kept, plus
all headers. Licence: GPL-2.0 or GPL-3.0 (COPYING), used here under GPL-2.0. Unmodified.
