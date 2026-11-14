#pragma once

#ifndef NOMINMAX
#define NOMINMAX // Windows.h's min/max macros break std::min/std::max in every includer
#endif
#include <Windows.h> // GetAsyncKeyState
#include "TunableRegistry.h"

// Shared matching for Kind::kKey hotkey tunables (a keyboard VK, or kMouseButtonCodeBase + n for a
// mouse button, -1 = unbound) and their paired kModifier tunable. See ARCHITECTURE.md#CQBAiming.
namespace HotkeyBinding
{
	inline bool IsMouse(int a_code)
	{
		return a_code >= TunableRegistry::kMouseButtonCodeBase;
	}

	inline std::int32_t MouseIndex(int a_code)
	{
		return static_cast<std::int32_t>(a_code - TunableRegistry::kMouseButtonCodeBase);
	}

	// -1 never matches: several of this mod's own synthetic keyboard events deliberately use
	// idCode = -1, so an unbound hotkey must not react to them.
	inline bool MatchesEvent(const RE::ButtonEvent* a_event, int a_code)
	{
		if (a_code == -1) {
			return false;
		}
		if (a_event->device == RE::INPUT_DEVICE::kKeyboard) {
			return !IsMouse(a_code) && a_event->idCode == a_code;
		}
		if (a_event->device == RE::INPUT_DEVICE::kMouse) {
			return IsMouse(a_code) && a_event->idCode == MouseIndex(a_code);
		}
		return false;
	}

	// Reads live physical state (GetAsyncKeyState), so modifier order doesn't matter. The stored value is the left-side
	// VK of a Shift/Ctrl/Alt pair; the right side is one past it.
	inline bool IsModifierHeld(int a_modifier)
	{
		if (a_modifier == TunableRegistry::kModifierNone) {
			return true;
		}
		return (GetAsyncKeyState(a_modifier) & 0x8000) || (GetAsyncKeyState(a_modifier + 1) & 0x8000);
	}
}
