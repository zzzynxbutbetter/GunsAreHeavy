#pragma once

// -----------------------------------------------------------------------------
//  SkyShim — minimal accessor for the engine Sky singleton.
//
//  CommonLibF4 (pre-NG) does not wrap RE::Sky, so this shim exposes just the
//  handful of fields WetShiver needs to detect rain exposure. Offsets and the
//  GetSingleton REL::ID are confirmed for Fallout 4 1.10.163 against the
//  shipping F4-RainSplashes F4SE plugin (DCCStudios/F4-RainSplashes).
//
//  Include AFTER pch.h so RE::TESWeather / REL are already defined.
// -----------------------------------------------------------------------------

namespace RE
{
	class Sky
	{
	public:
		enum class Mode : std::uint32_t
		{
			kNone = 0,
			kInterior,     // player is in an interior — no sky
			kSkyDomeOnly,  // exterior sky dome, but not a full outdoor sky (e.g. some transitions)
			kFull,         // full exterior sky — the "outdoors, open to weather" state
			kTotal
		};

		[[nodiscard]] static Sky* GetSingleton()
		{
			using func_t = Sky* (*)();
			static REL::Relocation<func_t> func{ REL::ID(484694) };
			return func();
		}

		[[nodiscard]] Mode GetMode() const
		{
			return static_cast<Mode>(*reinterpret_cast<const std::uint32_t*>(
				reinterpret_cast<std::uintptr_t>(this) + 0x36C));
		}

		[[nodiscard]] TESWeather* GetCurrentWeather() const
		{
			return *reinterpret_cast<TESWeather* const*>(
				reinterpret_cast<std::uintptr_t>(this) + 0x48);
		}

		// Engine's accumulated external wetness (rain buildup, ~[0,1]). Exposed as an optional
		// intensity signal; WetShiver gates purely on the rainy flag but this is available for tuning.
		[[nodiscard]] float GetLastExtWetness() const
		{
			return *reinterpret_cast<const float*>(
				reinterpret_cast<std::uintptr_t>(this) + 0x300);
		}

	private:
		Sky() = delete;
	};
}
