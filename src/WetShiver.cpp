#include "pch.h"
#include "SimIsolation.h"
#include "WetShiver.h"
#include "SkyShim.h"
#include "SpecialScaling.h"
#include "MathUtils.h"
#include "WeightScaling.h"
#include "MovementScaling.h"
#include "ProximityBrace.h"
#include "FatigueSystem.h"
#include "Flinch.h"

#include <algorithm>
#include <cstring>
#include <excpt.h>
#include <optional>

namespace
{
	using namespace WetShiver;

	// Live state (also the serialized payload): a "soak" integrator per source in [0, maxGrace] implements the grace model.
	// See ARCHITECTURE.md#WetShiver.
	struct State
	{
		float rainEnv = 0.f;                          // [0,1] rain envelope
		float rainSoak = 0.f;                         // [0,grace]; ==grace accumulate, ==0 decay
		float waterEnv = 0.f;                         // [0,1] water envelope
		float waterSoak = 0.f;                        // [0,grace]
	};

	static State s_state{};

	// weatherData[11] bit 0x04 = "rainy" classification (WTHR record).
	constexpr std::int8_t  kWeatherFlagRainy      = 0x04;
	constexpr std::size_t  kWeatherDataTypeOffset = 11;

	// Not gated on the parent cell being exterior — see ARCHITECTURE.md#WetShiver.
	[[nodiscard]] bool IsRainyWeatherActive()
	{
		auto* sky = RE::Sky::GetSingleton();
		if (!sky || sky->GetMode() != RE::Sky::Mode::kFull) return false;

		const auto* weather = sky->GetCurrentWeather();
		if (!weather) return false;

		return (weather->weatherData[kWeatherDataTypeOffset] & kWeatherFlagRainy) != 0;
	}

	// Shelter detection — see ARCHITECTURE.md#WetShiver for why this reads raw offsets instead of
	// calling BGSPrimitive::IsInside.
	static bool SafeReadRaw(const void* a_src, void* a_dst, std::size_t a_n) noexcept
	{
		__try {
			std::memcpy(a_dst, a_src, a_n);
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}
	template <class T>
	[[nodiscard]] bool SafeRead(const void* a_src, T& a_out) noexcept
	{
		return SafeReadRaw(a_src, &a_out, sizeof(T));
	}

	// BGSPrimitive layout: +0x08 type, +0x0C radii[3], +0x18 node.
	struct PrimData { std::int32_t type; float rx, ry, rz; };  // read from prim + 0x08

	// Probes candidate offsets, accepting the first that reads back as a plausible primitive.
	[[nodiscard]] RE::BGSPrimitive* ResolvePrimitive(RE::TESObjectREFR* a_ref, PrimData& a_out)
	{
		auto* extraList = a_ref->extraList.get();
		if (!extraList) return nullptr;
		auto* extra = extraList->GetByType(RE::EXTRA_DATA_TYPE::kPrimitive);
		if (!extra) return nullptr;

		const auto extraAddr = reinterpret_cast<std::uintptr_t>(extra);
		for (const int off : { 0x10, 0x18, 0x20, 0x08 }) {
			RE::BGSPrimitive* cand = nullptr;
			if (!SafeRead(reinterpret_cast<const void*>(extraAddr + off), cand) || !cand) continue;

			PrimData pd{};
			if (!SafeRead(reinterpret_cast<const void*>(reinterpret_cast<std::uintptr_t>(cand) + 0x08), pd)) continue;
			if (pd.type < 1 || pd.type > 5) continue;  // kBox..kEllipsoid
			if (!std::isfinite(pd.rx) || !std::isfinite(pd.ry) || !std::isfinite(pd.rz)) continue;
			if (pd.rx <= 0.f || pd.rx > 1.0e6f) continue;
			a_out = pd;
			return cand;
		}
		return nullptr;
	}

	// world.rotate is WORLD->LOCAL when used via MatVecMul.
	void GetRefTransform(RE::TESObjectREFR* a_ref, RE::NiPoint3& a_center, RE::NiMatrix3& a_rot, float& a_scale)
	{
		a_center = { a_ref->data.location.x, a_ref->data.location.y, a_ref->data.location.z };
		a_rot.MakeIdentity();
		a_scale = 1.f;
		if (auto* node = a_ref->Get3D()) {
			a_center = node->world.translate;
			a_rot    = node->world.rotate;
			a_scale  = (node->world.scale != 0.f) ? node->world.scale : 1.f;
		}
	}

	// Camera position, not feet — feet can sit below a volume's vertical extent.
	[[nodiscard]] RE::NiPoint3 GetTestOrigin()
	{
		if (auto* cam = RE::PlayerCamera::GetSingleton(); cam && cam->cameraRoot) {
			const auto& t = cam->cameraRoot->world.translate;
			if (t.x != 0.f || t.y != 0.f || t.z != 0.f) return { t.x, t.y, t.z };
		}
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			return { player->data.location.x, player->data.location.y, player->data.location.z + 120.f };
		}
		return { 0.f, 0.f, 0.f };
	}

	// Uses the shared ShelterVolume geometry so the debug wireframe matches the boundary tested here.
	[[nodiscard]] bool ContainmentTest(const WetShiver::ShelterVolume& a_v, const RE::NiPoint3& a_world)
	{
		const RE::NiPoint3 rel{ a_world.x - a_v.center.x, a_world.y - a_v.center.y, a_world.z - a_v.center.z };
		if (a_v.type == 2) {  // sphere — rx is the radius
			const float r = a_v.rx * a_v.scale;
			return (rel.x * rel.x + rel.y * rel.y + rel.z * rel.z) <= r * r;
		}
		const float invScale = (a_v.scale != 0.f) ? (1.0f / a_v.scale) : 1.0f;
		const RE::NiPoint3 local = MathUtils::MatVecMul(a_v.rotate, rel); // world->local, un-transposed
		return std::abs(local.x * invScale) <= a_v.rx
		    && std::abs(local.y * invScale) <= a_v.ry
		    && std::abs(local.z * invScale) <= a_v.rz;
	}

	// nullopt if the ref's trigger primitive can't be resolved.
	[[nodiscard]] std::optional<WetShiver::ShelterVolume> BuildVolume(RE::TESObjectREFR* a_ref, const RE::NiPoint3& a_playerPos)
	{
		PrimData pd{};
		if (!ResolvePrimitive(a_ref, pd)) return std::nullopt;

		WetShiver::ShelterVolume v;
		GetRefTransform(a_ref, v.center, v.rotate, v.scale);
		v.type = pd.type;
		v.rx = pd.rx; v.ry = pd.ry; v.rz = pd.rz;

		v.inside = ContainmentTest(v, a_playerPos);
		return v;
	}

	static bool  s_worldReady = false;  // false during load/teardown — suppresses the scan
	static bool  s_sheltered = false;
	// Two-timer split: scan (expensive) vs. containment (cheap) — see ARCHITECTURE.md#WetShiver.
	static float s_shelterScanTimer = 0.f;       // 5.0s: rebuild the cached volume list
	static float s_shelterContainTimer = 0.f;    // 0.5s: re-test cached volumes against player pos
	static std::vector<WetShiver::ShelterVolume> s_shelterVolumes;  // last scan's sheltering volumes
	// debug telemetry (populated by ScanShelterVolumes)
	static int   s_dbgAspcCount = 0;
	static int   s_dbgPrimType = 0;
	static float s_dbgPrimRx = 0.f, s_dbgPrimRy = 0.f, s_dbgPrimRz = 0.f;
	static float s_dbgNearestDist = -1.f;
	static bool  s_dbgMatchedInterior = false;
	static int   s_dbgMatchedAtten = 0;

	void ClearShelterDebug()
	{
		s_dbgAspcCount = 0;
		s_dbgPrimType = 0;
		s_dbgPrimRx = s_dbgPrimRy = s_dbgPrimRz = 0.f;
		s_dbgNearestDist = -1.f;
		s_dbgMatchedInterior = false;
		s_dbgMatchedAtten = 0;
	}

	// Rebuilds the cached shelter-volume list from a fresh cell scan (expensive). Does not need to
	// be precise about containment — RefreshContainment() re-tests on its own faster timer.
	void ScanShelterVolumes()
	{
		ClearShelterDebug();
		s_shelterVolumes.clear();

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		const RE::NiPoint3 pos = GetTestOrigin();

		auto scanCell = [&](RE::TESObjectCELL* a_cell) {
			if (!a_cell) return;
			for (auto& refPtr : a_cell->references) {
				auto* ref = refPtr.get();
				if (!ref) continue;

				auto* base = ref->GetObjectReference();
				if (!base || !base->Is(RE::ENUM_FORM_ID::kASPC)) continue;

				auto* aspc = base->As<RE::BGSAcousticSpace>();
				if (!aspc) continue;

				const float ddx = pos.x - ref->data.location.x;
				const float ddy = pos.y - ref->data.location.y;
				const float ddz = pos.z - ref->data.location.z;
				const float dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
				if (dist > kShelterScanRadius.value) continue;

				++s_dbgAspcCount;

				if (!aspc->isInterior && aspc->weatherAttenMillibels == 0) continue;

				const auto vol = BuildVolume(ref, pos);
				if (!vol) continue;
				s_shelterVolumes.push_back(*vol);

				if (s_dbgNearestDist < 0.f || dist < s_dbgNearestDist) {
					s_dbgNearestDist     = dist;
					s_dbgPrimType        = vol->type;
					s_dbgPrimRx          = vol->rx;
					s_dbgPrimRy          = vol->ry;
					s_dbgPrimRz          = vol->rz;
					s_dbgMatchedInterior = aspc->isInterior;
					s_dbgMatchedAtten    = aspc->weatherAttenMillibels;
				}
			}
		};

		auto* cell = player->GetParentCell();
		if (cell && !cell->IsInterior() && cell->worldSpace) {
			auto* ws = cell->worldSpace;
			auto* persist = ws->persistentCell;
			scanCell(persist);
			for (auto& entry : ws->cellMap) {
				if (auto* c = entry.second; c && c != persist) scanCell(c);
			}
		} else {
			scanCell(cell);  // interior / no worldspace
		}
	}

	// Re-tests the cached shelter volumes against the player's current position. Pure math over a
	// short list, so this can run far more often than the scan above.
	[[nodiscard]] bool RefreshContainment()
	{
		const RE::NiPoint3 pos = GetTestOrigin();
		bool sheltered = false;
		for (auto& v : s_shelterVolumes) {
			v.inside = ContainmentTest(v, pos);
			if (v.inside) sheltered = true;
		}
		return sheltered;
	}

	void UpdateShelterCache(float a_dt)
	{
		if (!s_worldReady) {
			s_sheltered = false;
			ClearShelterDebug();
			return;
		}

		if (!IsRainyWeatherActive()) {
			s_sheltered = false;
			ClearShelterDebug();
			s_shelterVolumes.clear();
			s_shelterScanTimer = 0.f;       // force an immediate scan the moment rain starts
			s_shelterContainTimer = 0.f;
			return;
		}

		s_shelterScanTimer -= a_dt;
		if (s_shelterScanTimer <= 0.f) {
			s_shelterScanTimer = 5.0f;
			ScanShelterVolumes();
			s_shelterContainTimer = 0.f;
		}

		s_shelterContainTimer -= a_dt;
		if (s_shelterContainTimer <= 0.f) {
			s_shelterContainTimer = 0.5f;
			s_sheltered = RefreshContainment();
		}
	}

	[[nodiscard]] bool IsSheltered() { return s_sheltered; }

	[[nodiscard]] bool IsExposedToRain()
	{
		return kSimRain.value || (IsRainyWeatherActive() && !IsSheltered());
	}

	// Havok -> game unit conversion for waterHeight/actorHeight — see ARCHITECTURE.md#WetShiver.
	constexpr float kHavokToGame = 1.0f / 0.0142875f;  // ≈ 69.99

	struct WaterSample { float frac; float waterHeightGame; float actorHeightGame; float feetZ; float depth; };

	// Shared by SampleWater() and the public TryGetWaterHeightGame(). False if no valid water body.
	[[nodiscard]] bool TryGetRawWaterHeightGame(RE::PlayerCharacter* a_player, float& a_outHeightGame)
	{
		a_outHeightGame = 0.f;
		if (!a_player) return false;

		// Exterior-only — see ARCHITECTURE.md#WetShiver.
		if (auto* cell = a_player->GetParentCell(); !cell || cell->IsInterior()) return false;

		auto* proc = a_player->currentProcess;
		if (!proc || !proc->middleHigh) return false;

		auto* cc = proc->middleHigh->charController.get();
		if (!cc) return false;

		const float actorHeightGame = cc->actorHeight * kHavokToGame;
		if (actorHeightGame <= 1.0f) return false;  // degenerate/uninitialized height

		const float ccWaterRaw = cc->waterHeight; // huge magnitude = no water here
		if (ccWaterRaw <= -1.0e30f || ccWaterRaw >= 1.0e30f) return false;

		a_outHeightGame = ccWaterRaw * kHavokToGame;
		return true;
	}

	[[nodiscard]] WaterSample SampleWater()
	{
		WaterSample s{ 0.f, 0.f, 0.f, 0.f, 0.f };

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return s;
		s.feetZ = player->data.location.z;

		if (!TryGetRawWaterHeightGame(player, s.waterHeightGame)) return s;

		auto* proc = player->currentProcess;
		auto* cc = proc && proc->middleHigh ? proc->middleHigh->charController.get() : nullptr;
		if (!cc) return s;
		s.actorHeightGame = cc->actorHeight * kHavokToGame;
		if (s.actorHeightGame <= 1.0f) return s;

		s.depth = s.waterHeightGame - s.feetZ;
		if (s.depth <= 0.f) return s;    // feet above the water surface -> dry
		if (s.depth > 1.0e5f) return s;  // reject absurd sentinel-derived depth

		s.frac = std::clamp(s.depth / s.actorHeightGame, 0.f, 1.f);
		return s;
	}

	[[nodiscard]] float GetSubmersionFraction() { return SampleWater().frac; }

	// Grace-gated envelope update shared by rain and water: soak rises while active and falls while inactive, clamped to
	// [0, maxGrace]. See ARCHITECTURE.md#WetShiver.
	void TickGrace(float& a_env, float& a_soak, bool a_active, float a_dt,
	               float a_rampUpSeconds, float a_cooldownSeconds, float a_maxGrace, float a_accumScale)
	{
		a_soak = std::min(a_soak, a_maxGrace);  // grace slider may have been lowered since last tick
		if (a_active) {
			a_soak = std::min(a_maxGrace, a_soak + a_dt);
			if (a_soak >= a_maxGrace) {
				a_env = std::min(1.0f, a_env + (a_dt / a_rampUpSeconds) * a_accumScale);
			}
		} else {
			a_soak = std::max(0.0f, a_soak - a_dt);
			if (a_soak <= 0.f && a_env > 0.f) {
				a_env = std::max(0.0f, a_env - a_dt / a_cooldownSeconds);
			}
		}
	}

	// Serialization
	constexpr std::uint32_t kSerUID        = 'WSHV';  // unique co-save owner id
	constexpr std::uint32_t kRecordType    = 'WSHV';  // record tag
	constexpr std::uint32_t kRecordVersion = 5;       // bumped: waterCooldownDur removed (fixed constant now)

	void SaveCallback(const F4SE::SerializationInterface* a_intfc)
	{
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion)) {
			return;
		}
		a_intfc->WriteRecordData(&s_state, sizeof(s_state));
	}

	void LoadCallback(const F4SE::SerializationInterface* a_intfc)
	{
		std::uint32_t type = 0, version = 0, length = 0;
		while (a_intfc->GetNextRecordInfo(type, version, length)) {
			if (type != kRecordType) continue;

			State blob{};
			const auto read = a_intfc->ReadRecordData(&blob, sizeof(blob));
			if (read == sizeof(blob) && version == kRecordVersion) {
				s_state = blob;
				// Sanitize the fields that must stay in-range regardless of what was written.
				s_state.rainEnv          = std::clamp(s_state.rainEnv, 0.f, 1.f);
				s_state.rainSoak         = std::clamp(s_state.rainSoak, 0.f, kRainGraceSeconds.value);
				s_state.waterEnv         = std::clamp(s_state.waterEnv, 0.f, 1.f);
				s_state.waterSoak        = std::clamp(s_state.waterSoak, 0.f, kWaterGraceSeconds.value);
			}
			// else: wrong size/version (e.g. an older save) — keep defaults.
		}
	}

	void RevertCallback(const F4SE::SerializationInterface*)
	{
		s_state = State{};
	}
}

// Public API

void WetShiver::Install()
{
	F4SE::log::info("WetShiver::Install - ready");
}

bool WetShiver::TryGetWaterHeightGame(float& outHeightGame)
{
	if (!kEnabled.value) return false;
	return TryGetRawWaterHeightGame(RE::PlayerCharacter::GetSingleton(), outHeightGame);
}

void WetShiver::SetWorldReady(bool a_ready)
{
	s_worldReady = a_ready;
	if (a_ready) {
		s_shelterScanTimer = 3.0f;  // defer first scan so cells/refs fully settle after a load
		s_shelterContainTimer = 3.0f;
	} else {
		s_sheltered = false;    // drop shelter state immediately when the world goes away
	}
}

void WetShiver::InitSerialization(const F4SE::SerializationInterface* a_intfc)
{
	if (!a_intfc) {
		F4SE::log::error("WetShiver::InitSerialization - null serialization interface; "
		                 "rain cool-down will not persist across saves");
		return;
	}
	// SetUniqueID is non-const only because it routes through the non-const GetProxy() overload; it
	// does not mutate the interface object, so the const_cast is the standard F4SE idiom here.
	const_cast<F4SE::SerializationInterface*>(a_intfc)->SetUniqueID(kSerUID);
	a_intfc->SetRevertCallback(RevertCallback);
	a_intfc->SetSaveCallback(SaveCallback);
	a_intfc->SetLoadCallback(LoadCallback);
	F4SE::log::info("WetShiver::InitSerialization - ready");
}

void WetShiver::DryOff()
{
	s_state = State{};
}

void WetShiver::Tick(float a_dt)
{
	// Aquaboy/Aquagirl owners never shiver, so skip the shelter scan and water sampling entirely.
	if (!kEnabled.value || a_dt <= 0.f || SpecialScaling::HasAquaticBreathingPerk()) return;

	UpdateShelterCache(a_dt);

	// Power armor gates ALL accumulation; existing envelopes still cool down (treated as inactive).
	const bool canAccumulate = !SpecialScaling::IsInPowerArmor();

	// ---- Rain ----
	const bool rainActive = canAccumulate && IsExposedToRain();
	TickGrace(s_state.rainEnv, s_state.rainSoak, rainActive, a_dt,
	          kRainRampToMaxSeconds.value, kRainCooldownSeconds.value, kRainGraceSeconds.value, 1.0f);

	// ---- Water ----
	const float frac = kSimWater.value ? 1.0f : GetSubmersionFraction();
	const bool  waterActive = canAccumulate && frac > 0.f;
	TickGrace(s_state.waterEnv, s_state.waterSoak, waterActive, a_dt,
	          kWaterRampToMaxSeconds.value, kWaterCooldownSeconds.value, kWaterGraceSeconds.value, frac);
}

float WetShiver::GetShiverAmp01()
{
	// Simulate Maximum Shiver and Proximity Brace's Simulate Shiver toggles: full amplitude regardless
	// of wetness, enable switch or Aquaboy/Aquagirl, so the scaling/brace reduction is visible.
	if (kSimMaxShiver.value || ProximityBrace::IsSystemSimulated(ProximityBrace::SystemType::kShiver)) return 1.f;

	if (!kEnabled.value) return 0.f;

	// Aquaboy/Aquagirl: output is zero; Tick() also skips updating while the perk is owned.
	if (SpecialScaling::HasAquaticBreathingPerk()) return 0.f;

	// Linear saturation -> magnitude: the envelope IS the amplitude fraction (no easing curve).
	const float endScale = 1.0f - SpecialScaling::GetEnduranceLerp() * kEnduranceReliefFrac.value;
	const float rainMag  = s_state.rainEnv * endScale;
	const float waterMag = s_state.waterEnv * endScale;

	return std::clamp(std::max(rainMag, waterMag), 0.f, 1.f);
}

WetShiver::ShiverScaleBreakdown WetShiver::ComputeShiverScale(float a_weaponLerp, float a_armLerp, float a_armCond, float a_combatPressure)
{
	// Isolation: while ANY Scaling simulate toggle is on, every other factor reads neutral instead of
	// live state, so only the simulated term(s) show. Brace stays live. See ARCHITECTURE.md#WetShiver.
	const bool anySim = kSimWeaponWeightBonus.value || kSimArmArmorWeightBonus.value ||
		kSimMovementSpeedPenalty.value || kSimCrouchBonus.value || kSimArmConditionPenalty.value ||
		kSimCombatPressureBonus.value || kSimFatiguePenalty.value || kSimPowerArmorBonus.value;

	if (kSimWeaponWeightBonus.value) a_weaponLerp = 1.0f;
	else if (anySim) a_weaponLerp = 0.0f;

	if (kSimArmArmorWeightBonus.value) a_armLerp = 1.0f;
	else if (anySim) a_armLerp = 0.0f;

	if (kSimArmConditionPenalty.value) a_armCond = 0.0f;
	else if (anySim) a_armCond = 1.0f;

	if (kSimCombatPressureBonus.value) a_combatPressure = 1.0f;
	else if (anySim) a_combatPressure = 0.0f;

	const float speedFactor = SimIsolation::Lerp(kSimMovementSpeedPenalty.value, anySim, MovementScaling::GetSpeedFactor());
	const float crouchBlend = SimIsolation::Lerp(kSimCrouchBonus.value, anySim, MovementScaling::GetCrouchBlend());
	const float apRatio = SimIsolation::Factor(kSimFatiguePenalty.value, anySim, FatigueSystem::GetAPRatio());
	const bool  inPowerArmor = kSimPowerArmorBonus.value || (!anySim && SpecialScaling::IsInPowerArmor());

	ShiverScaleBreakdown b{};
	b.weightFactor = (1.0f - kShiverWeaponWeightBonusFrac.value * a_weaponLerp) * (1.0f - kShiverArmArmorWeightBonusFrac.value * a_armLerp);
	b.movementFactor = 1.0f + speedFactor * kShiverMovementPenaltyFrac.value;
	b.crouchFactor = 1.0f - kShiverCrouchBonusFrac.value * crouchBlend;
	b.braceFactor = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kShiver);
	b.armConditionFactor = 1.0f + kShiverArmConditionPenaltyFrac_Max.value * (1.0f - a_armCond);
	b.combatPressureFactor = 1.0f - kShiverCombatPressureSuppressionFrac_Max.value * a_combatPressure;
	b.fatigueFactor = 1.0f + kShiverFatiguePenaltyFrac_Max.value * (1.0f - apRatio);
	b.powerArmorFactor = inPowerArmor ? (1.0f - kShiverPowerArmorBonusFrac.value) : 1.0f;
	b.scaledAmp = GetShiverAmp01() * kMaxShiverAmp.value
	            * b.weightFactor * b.movementFactor * b.crouchFactor * b.braceFactor
	            * b.armConditionFactor * b.combatPressureFactor * b.fatigueFactor * b.powerArmorFactor;
	return b;
}

#ifdef GUNSAREHEAVY_OVERLAY
WetShiver::DebugData WetShiver::GetDebugData()
{
	DebugData d;
	d.enabled             = kEnabled.value;
	d.hasAquaticBreathing = SpecialScaling::HasAquaticBreathingPerk();
	d.rainWeatherActive = IsRainyWeatherActive();
	d.rainCovered       = IsSheltered();
	d.rainExposed       = kSimRain.value || (d.rainWeatherActive && !d.rainCovered);
	d.inPowerArmor      = SpecialScaling::IsInPowerArmor();

	d.aspcRefsInCell     = s_dbgAspcCount;
	d.nearestShelterDist = s_dbgNearestDist;
	d.primType           = s_dbgPrimType;
	d.primRx             = s_dbgPrimRx;
	d.primRy             = s_dbgPrimRy;
	d.primRz             = s_dbgPrimRz;
	d.matchedInterior    = s_dbgMatchedInterior;
	d.matchedAtten       = s_dbgMatchedAtten;
	d.shelterScanRemain     = std::max(0.f, s_shelterScanTimer);
	d.shelterContainRemain  = std::max(0.f, s_shelterContainTimer);

	WaterSample ws = SampleWater();
	if (kSimWater.value) ws.frac = 1.0f;
	d.submersionFrac  = ws.frac;
	d.inWater         = ws.frac > 0.f;
	d.waterHeightGame = ws.waterHeightGame;
	d.actorHeightGame = ws.actorHeightGame;
	d.feetZ           = ws.feetZ;
	d.waterDepthGame  = ws.depth;

	auto phaseOf = [](bool active, float env, float soak, float maxGrace) -> int {
		if (active) return (soak >= maxGrace) ? 1 : 2;  // 1 accumulating, 2 holding in accum grace
		if (env <= 0.f) return 0;                       // 0 idle
		return (soak <= 0.f) ? 3 : 2;                   // 3 decaying, 2 holding in decay grace
	};

	d.rainEnv         = s_state.rainEnv;
	d.rainActive      = d.rainExposed && !d.inPowerArmor;
	d.rainSoak        = s_state.rainSoak;
	d.rainAccumRemain = std::max(0.f, kRainGraceSeconds.value - s_state.rainSoak);  // exposure to accumulate
	d.rainDecayRemain = std::max(0.f, s_state.rainSoak);                      // shelter to decay
	d.rainPhase       = phaseOf(d.rainActive, d.rainEnv, d.rainSoak, kRainGraceSeconds.value);

	d.waterEnv         = s_state.waterEnv;
	d.waterActive      = d.inWater && !d.inPowerArmor;
	d.waterSoak        = s_state.waterSoak;
	d.waterAccumRemain = std::max(0.f, kWaterGraceSeconds.value - s_state.waterSoak);
	d.waterDecayRemain = std::max(0.f, s_state.waterSoak);
	d.waterPhase       = phaseOf(d.waterActive, d.waterEnv, d.waterSoak, kWaterGraceSeconds.value);

	d.enduranceScale = 1.0f - SpecialScaling::GetEnduranceLerp() * kEnduranceReliefFrac.value;
	d.rainMag        = s_state.rainEnv;
	d.waterMag       = s_state.waterEnv * d.enduranceScale;
	d.shiverAmp01    = GetShiverAmp01();

	const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
	const float armLerp    = WeightScaling::GetArmArmorWeightLerp();
	const ShiverScaleBreakdown shiver = ComputeShiverScale(weaponLerp, armLerp, FatigueSystem::GetArmConditionFactor(), Flinch::GetCombatPressure());
	d.shiverWeightFactor = shiver.weightFactor;
	d.shiverMovementFactor = shiver.movementFactor;
	d.shiverCrouchFactor   = shiver.crouchFactor;
	d.shiverBraceFactor    = shiver.braceFactor;
	d.shiverArmConditionFactor = shiver.armConditionFactor;
	d.shiverCombatPressureFactor = shiver.combatPressureFactor;
	d.shiverFatigueFactor    = shiver.fatigueFactor;
	d.shiverPowerArmorFactor = shiver.powerArmorFactor;
	d.shiverScaledAmp      = shiver.scaledAmp;
	return d;
}

const std::vector<WetShiver::ShelterVolume>& WetShiver::GetShelterVolumes()
{
	return s_shelterVolumes;
}
#endif
