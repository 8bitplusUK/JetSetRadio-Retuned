// Flycast's own stand-in for builds without miniupnpc (core/network/miniupnp.h, the #else branch):
// no router port mapping. Outtrigger needs none (outbound UDP only).
#pragma once

class MiniUPnP
{
public:
	bool Init() { return true; }
	void Term() {}
	bool AddPortMapping(int port, bool tcp) { return true; }
	bool isInitialized() const { return false; }
};
