#pragma once

// Commands for The Elder Python Scrolls (SPF): what a script or a tester needs to see and drive Soul Collector without
// the mouse and the keyboard. docs/SPF_BRIDGE.md lists them. Without SPF nobody answers Request() and nothing here runs.

namespace SoulCollector::SpfBridge
{
	void Request();  // kDataLoaded, main thread: asks SPF for its interface
	void OnMessage(SKSE::MessagingInterface::Message* a_msg);  // listener for messages of any plugin
}
