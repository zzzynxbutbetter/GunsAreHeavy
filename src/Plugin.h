#pragma once

namespace Plugin
{
	inline constexpr auto Name    = "GunsAreHeavy"sv;
	inline constexpr auto Version = REL::Version{ 0, 1, 0, 0 };

	// Spaced-out label for UI surfaces (menu-framework section/list names). Name stays the DLL's
	// actual identity (log file, INI file, F4SE plugin info) — this is display-only.
	inline constexpr auto DisplayName = "Guns Are Heavy"sv;
}
