# Flycast names for the copied gateway

`../picoppp.cpp` and `../dns.cpp` are Flycast's gateway files, compiled almost unchanged with this
folder on their include path. Copied from Flycast (commit 3ca60892cc2d852cec41a49f9398ec0cf22ed15b,
GPL-2.0 or later): `net_platform.h`, `netservice.h`, `picoppp.h`, `util/tsqueue.h`,
`util/shared_this.h`. Written for dream-recomp (stand-ins for Flycast's core): `types.h`,
`cfg/option.h`, `emulator.h`, `oslib/oslib.h`, `hw/bba/bba.h`, `miniupnp.h` (Flycast's own no-UPnP
stub). Their definitions live in `../flycast_shims.cpp`.
