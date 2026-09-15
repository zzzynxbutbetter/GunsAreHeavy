#pragma once

namespace CasingEjectGuard
{
	// Hooks TESObjectWEAP::EjectShellCasing to suppress duplicate ejects — see ARCHITECTURE.md#ClipSpeed.
	void Install();
}
