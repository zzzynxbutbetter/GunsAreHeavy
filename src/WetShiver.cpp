#include "pch.h"
#include "WetShiver.h"
#include "SkyShim.h"
#include "SpecialScaling.h"
#include "MathUtils.h"
#ifdef GUNSAREHEAVY_OVERLAY
#include "WeightScaling.h"
#include "MovementScaling.h"
#include "ProximityBrace.h"
#include "FatigueSystem.h"
#include "Flinch.h"
#endif

#include <algorithm>
#include <cstring>
#include <excpt.h>
#include <optional>

namespace
{
	using namespace WetShiver;

	// -------------------------------------------------------
	//  Live state (also the serialized payload)
	// -------------------------------------------------------
	// "Grace" model via a single "soak" integrator per source, in [0, maxGrace]. soak rises while
	// active (exposed / in water) and falls while inactive (sheltered / dry). The accumulate and decay
	// thresholds sit at OPPOSITE ends of the range with a hold zone between them: accumulation begins
	// only when soak reaches maxGrace (the top), decay only when soak reaches 0 (the bottom). So
	// switching behaviour always requires traversing up to a full grace from wherever soak currently
	// is — there is no near-instant transition at an intermediate value. Because a brief opposite blip
	// only moves soak by its own short duration, rapid toggling cannot shortcut the grace (it actually
	// works against the player), while a genuinely brief interruption of a settled phase resumes
	// quickly (soak barely moved). While in the hold zone, the envelope HOLDS.
	struct State
	{
		float rainEnv = 0.f;                          // [0,1] rain envelope
		float rainSoak = 0.f;                         // [0,grace]; ==grace accumulate, ==0 decay
		float waterEnv = 0.f;                         // [0,1] water envelope
		float waterSoak = 0.f;                        // [0,grace]
	};

	static State s_state{};

	// -------------------------------------------------------
	//  Weather DATA flags (WTHR record). weatherData[11] holds the weather-type
	//  flags byte; bit 0x04 is the "rainy" classification (confirmed vs F4-RainSplashes).
	// -------------------------------------------------------
	constexpr std::int8_t  kWeatherFlagRainy      = 0x04;
	constexpr std::size_t  kWeatherDataTypeOffset = 11;

	// -------------------------------------------------------
	//  Detection
	// -------------------------------------------------------

	// Rainy weather is active and the exterior sky is being rendered at the player. This is
	// deliberately NOT gated on the parent cell being exterior: mods like "Real Interiors" render
	// exterior weather (rain through open ceilings) inside interior cells. Sky mode captures the real
	// condition — kFull means the exterior sky + precipitation are active here regardless of the
	// cell's interior flag, while a normal enclosed interior reports kInterior/kNone and is excluded.
	// (kFull stays true even under a roof, so this alone doesn't account for cover — see IsSheltered().)
	[[nodiscard]] bool IsRainyWeatherActive()
	{
		auto* sky = RE::Sky::GetSingleton();
		if (!sky || sky->GetMode() != RE::Sky::Mode::kFull) return false;

		const auto* weather = sky->GetCurrentWeather();
		if (!weather) return false;

		return (weather->weatherData[kWeatherDataTypeOffset] & kWeatherFlagRainy) != 0;
	}

	// -------------------------------------------------------
	//  Shelter (acoustic-space "fake interior") detection
	// -------------------------------------------------------
	// A "fake interior" is a BGSAcousticSpace placed as a reference over an exterior building. Being
	// inside its trigger volume is how the audio engine switches to interior reverb / attenuates
	// weather — our shelter signal (no raycasting). Sky mode stays kFull under such cover, which is why
	// weather alone can't detect it.
	//
	// We test the ACTUAL oriented box (or sphere) of the trigger primitive. The primitive lives in the
	// ref's ExtraPrimitive extra data, which CommonLibF4 doesn't wrap; rather than call the virtual
	// BGSPrimitive::IsInside on a possibly-wrong pointer (which crashed), we resolve the BGSPrimitive
	// via SEH-guarded reads that CANNOT fault, validate it (type + finite radii), then do the
	// containment math ourselves from the ref's world transform. If it can't be resolved we fall back
	// to the ref's 3D bounding sphere / a fixed radius.

	// SEH-guarded raw read — returns false instead of faulting on unmapped/garbage memory.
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

	// BGSPrimitive fields we need (layout: +0x08 type, +0x0C radii[3], +0x18 node).
	struct PrimData { std::int32_t type; float rx, ry, rz; };  // read from prim + 0x08

	// Resolve the ref's trigger BGSPrimitive from ExtraPrimitive. The BGSPrimitive* sits at a small
	// offset inside the extra; probe candidates and accept the first that reads back as a plausible
	// primitive. All reads are SEH-guarded, so a wrong offset can never crash.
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

	// Extract the reference's world placement (center/rotation/scale) for its trigger volume.
	// world.rotate is the reference's world orientation (WORLD->LOCAL when used via MatVecMul).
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

	// Origin used for the inside-volume test: the player's CAMERA position (so shelter matches the
	// viewpoint / eye height, not the feet, which can sit below a volume's vertical extent).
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

	// Player-in-volume test using the shared ShelterVolume geometry (so the wireframe drawn in the
	// overlay is exactly the boundary tested here).
	[[nodiscard]] bool ContainmentTest(const WetShiver::ShelterVolume& a_v, const RE::NiPoint3& a_world)
	{
		const RE::NiPoint3 rel{ a_world.x - a_v.center.x, a_world.y - a_v.center.y, a_world.z - a_v.center.z };
		if (a_v.type == 2) {  // sphere — rx is the radius
			const float r = a_v.rx * a_v.scale;
			return (rel.x * rel.x + rel.y * rel.y + rel.z * rel.z) <= r * r;
		}
		const float invScale = (a_v.scale != 0.f) ? (1.0f / a_v.scale) : 1.0f;
		// world.rotate maps WORLD -> LOCAL via MatVecMul in this codebase (see MathUtils comments),
		// so world->local is the un-transposed multiply.
		const RE::NiPoint3 local = MathUtils::MatVecMul(a_v.rotate, rel);
		return std::abs(local.x * invScale) <= a_v.rx
		    && std::abs(local.y * invScale) <= a_v.ry
		    && std::abs(local.z * invScale) <= a_v.rz;
	}

	// Build the shelter volume (geometry + inside flag) for a sheltering ASPC ref. Returns nullopt if
	// the ref's trigger primitive can't be resolved — such refs contribute no shelter signal.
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
	// Volume RESOLUTION (cell scan + primitive resolution) is the expensive part and only needs to
	// track which acoustic spaces are nearby, which doesn't change fast — refresh every 5s. The
	// CONTAINMENT test against the cached volumes is cheap (pure math against a short list) and
	// tracks the player's actual position, so it refreshes more often on its own faster timer.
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

	// Rebuilds the cached shelter-volume list from a fresh cell scan (expensive: reference
	// iteration + primitive resolution). Does NOT need to be precise about containment — the
	// cheap RefreshContainment() pass re-tests these volumes against the player's live position
	// on its own, faster timer, so a stale volume LIST (not stale containment) is all a 5s
	// refresh risks, and the player can't outrun which acoustic spaces are nearby that fast.
	void ScanShelterVolumes()
	{
		ClearShelterDebug();
		s_shelterVolumes.clear();

		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) return;

		const RE::NiPoint3 pos = GetTestOrigin();  // camera position, not the feet

		// Acoustic-space markers can be PERSISTENT (worldspace persistent cell) or placed in the
		// current exterior cell, so scan both; a distance cull keeps only nearby ones.
		auto scanCell = [&](RE::TESObjectCELL* a_cell) {
			if (!a_cell) return;
			for (auto& refPtr : a_cell->references) {
				auto* ref = refPtr.get();
				if (!ref) continue;

				auto* base = ref->GetObjectReference();
				if (!base || !base->Is(RE::ENUM_FORM_ID::kASPC)) continue;

				auto* aspc = base->As<RE::BGSAcousticSpace>();
				if (!aspc) continue;

				// Distance cull: persistent cells hold markers for the WHOLE worldspace; only ones near
				// the camera can shelter the player. Also stops far markers cluttering the wireframe.
				const float ddx = pos.x - ref->data.location.x;
				const float ddy = pos.y - ref->data.location.y;
				const float ddz = pos.z - ref->data.location.z;
				const float dist = std::sqrt(ddx * ddx + ddy * ddy + ddz * ddz);
				if (dist > kShelterScanRadius) continue;

				++s_dbgAspcCount;

				// Only acoustic spaces that shelter from weather count as cover.
				if (!aspc->isInterior && aspc->weatherAttenMillibels == 0) continue;

				const auto vol = BuildVolume(ref, pos);
				if (!vol) continue;  // trigger primitive couldn't be resolved — no shelter signal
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
			// Acoustic volumes can be persistent OR non-persistent refs placed in ANY loaded exterior
			// cell (not just the player's), which is why "pop-in" happened. Scan the worldspace's
			// persistent cell plus every cell in its cell map — unloaded cells have empty reference
			// arrays (skipped cheaply), and the per-ref distance cull keeps the real work local.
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

	// Re-tests the cached shelter volumes against the player's CURRENT position. Pure math over a
	// short list — no cell/reference work — so this can run far more often than the scan above.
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
		// Never scan cell references while the world is loading or torn down.
		if (!s_worldReady) {
			s_sheltered = false;
			ClearShelterDebug();
			return;
		}

		// Shelter only matters for rain exposure (IsExposedToRain short-circuits on this already);
		// skip the acoustic-space cell scan entirely when it isn't raining, since accumulation is
		// impossible either way.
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
			s_shelterScanTimer = 5.0f;  // which acoustic spaces are nearby doesn't change fast
			ScanShelterVolumes();
			s_shelterContainTimer = 0.f;  // re-test containment immediately against the fresh list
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
		return IsRainyWeatherActive() && !IsSheltered();
	}

	// Fraction of the character submerged: 0 out of water, up to 1 fully underwater.
	// Doubles as the "in water" gate (frac > 0) and the accumulation-rate scale.
	//
	// bhkCharacterController stores waterHeight/actorHeight in HAVOK units (meters); the ref
	// position (data.location.z) is in GAME units. They must be reconciled before comparing:
	// 1 game unit = 0.0142875 m, so havok -> game is × (1 / 0.0142875) ≈ 69.99. (Confirmed by the
	// reported values: waterHeight 103.6 × 69.99 ≈ 7251, right at the player's feet Z of ~7500.)
	constexpr float kHavokToGame = 1.0f / 0.0142875f;  // ≈ 69.99

	struct WaterSample { float frac; float waterHeightGame; float actorHeightGame; float feetZ; float depth; };

	// Shared by SampleWater() (submersion fraction) and the public TryGetWaterHeightGame() (raw
	// surface height only) — exterior-only cell gate + character-controller waterHeight query,
	// Havok -> game unit conversion, sentinel rejection. Returns false (no valid height) if the
	// player is missing, interior, or has no resolvable water body nearby.
	[[nodiscard]] bool TryGetRawWaterHeightGame(RE::PlayerCharacter* a_player, float& a_outHeightGame)
	{
		a_outHeightGame = 0.f;
		if (!a_player) return false;

		// Water shiver is EXTERIOR-only. Interior "water" is placed water objects, not a cell water
		// plane (the cell's water height stays 0), so submersion can't be determined reliably there —
		// skip it entirely. Rain shiver is unaffected (it keys off Sky mode, not the cell).
		if (auto* cell = a_player->GetParentCell(); !cell || cell->IsInterior()) return false;

		auto* proc = a_player->currentProcess;
		if (!proc || !proc->middleHigh) return false;

		auto* cc = proc->middleHigh->charController.get();
		if (!cc) return false;

		const float actorHeightGame = cc->actorHeight * kHavokToGame;
		if (actorHeightGame <= 1.0f) return false;  // degenerate/uninitialized height

		// Water surface from the character controller (Havok -> game units); tracks the local water
		// body including while fully submerged. A huge magnitude value = no water here.
		const float ccWaterRaw = cc->waterHeight;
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

		// Clamp to [0,1]: fully underwater / deep diving saturates at 1.
		s.frac = std::clamp(s.depth / s.actorHeightGame, 0.f, 1.f);
		return s;
	}

	[[nodiscard]] float GetSubmersionFraction() { return SampleWater().frac; }

	// -------------------------------------------------------
	//  Grace-gated envelope update (shared by rain and water)
	// -------------------------------------------------------
	// soak rises while active, falls while inactive (clamped to [0, maxGrace]). Accumulate only once
	// soak reaches maxGrace (the top of the range); decay only once soak reaches 0 (the bottom);
	// otherwise hold. See the State comment for why the split thresholds close the toggle exploit and
	// avoid instant transitions at intermediate soak.
	void TickGrace(float& a_env, float& a_soak, bool a_active, float a_dt,
	               float a_rampUpSeconds, float a_cooldownSeconds, float a_maxGrace, float a_accumScale)
	{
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

	// -------------------------------------------------------
	//  Serialization
	// -------------------------------------------------------
	constexpr std::uint32_t kSerUID        = 'WSHV';  // unique co-save owner id
	constexpr std::uint32_t kRecordType    = 'WSHV';  // record tag
	constexpr std::uint32_t kRecordVersion = 5;       // bumped: waterCooldownDur removed (fixed constant now)

	void SaveCallback(const F4SE::SerializationInterface* a_intfc)
	{
		if (!a_intfc->OpenRecord(kRecordType, kRecordVersion)) {
			F4SE::log::warn("WetShiver: OpenRecord failed on save");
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
				s_state.rainSoak         = std::clamp(s_state.rainSoak, 0.f, kRainGraceSeconds);
				s_state.waterEnv         = std::clamp(s_state.waterEnv, 0.f, 1.f);
				s_state.waterSoak        = std::clamp(s_state.waterSoak, 0.f, kWaterGraceSeconds);
				F4SE::log::info("WetShiver: restored (rainEnv={:.3f}, waterEnv={:.3f})",
					s_state.rainEnv, s_state.waterEnv);
			} else {
				// Wrong size/version (e.g. an older save) — keep defaults.
				F4SE::log::warn("WetShiver: skipping record (read={} expected={} version={})",
					read, sizeof(blob), version);
			}
		}
	}

	void RevertCallback(const F4SE::SerializationInterface*)
	{
		s_state = State{};
	}
}

// ============================================================
//  Public API
// ============================================================

void WetShiver::Install()
{
	F4SE::log::info("WetShiver::Install — enabled={}", kEnabled);
}

bool WetShiver::TryGetWaterHeightGame(float& outHeightGame)
{
	if (!kEnabled) return false;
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
		F4SE::log::error("WetShiver::InitSerialization — null serialization interface; "
		                 "rain cool-down will not persist across saves");
		return;
	}
	// SetUniqueID is non-const only because it routes through the non-const GetProxy() overload; it
	// does not mutate the interface object, so the const_cast is the standard F4SE idiom here.
	const_cast<F4SE::SerializationInterface*>(a_intfc)->SetUniqueID(kSerUID);
	a_intfc->SetRevertCallback(RevertCallback);
	a_intfc->SetSaveCallback(SaveCallback);
	a_intfc->SetLoadCallback(LoadCallback);
	F4SE::log::info("WetShiver::InitSerialization — co-save callbacks registered");
}

void WetShiver::Tick(float a_dt)
{
	if (!kEnabled || a_dt <= 0.f) return;

	// Refresh the (throttled) acoustic-space shelter cache used by IsExposedToRain().
	UpdateShelterCache(a_dt);

	// Power armor gates ALL accumulation; existing envelopes still cool down (treated as inactive).
	const bool canAccumulate = !SpecialScaling::IsInPowerArmor();

	// ---- Rain ----
	const bool rainActive = canAccumulate && IsExposedToRain();
	TickGrace(s_state.rainEnv, s_state.rainSoak, rainActive, a_dt,
	          kRainRampToMaxSeconds, kRainCooldownSeconds, kRainGraceSeconds, 1.0f);

	// ---- Water ----
	const float frac = GetSubmersionFraction();
	const bool  waterActive = canAccumulate && frac > 0.f;
	TickGrace(s_state.waterEnv, s_state.waterSoak, waterActive, a_dt,
	          kWaterRampToMaxSeconds, kWaterCooldownSeconds, kWaterGraceSeconds, frac);
}

float WetShiver::GetShiverAmp01()
{
	if (!kEnabled) return 0.f;

	// Aquaboy/Aquagirl: mask the output only — envelopes keep accumulating/decaying underneath
	// (see WetShiver.h class comment) but never surface while the perk is owned.
	if (SpecialScaling::HasAquaticBreathingPerk()) return 0.f;

	// Linear saturation -> magnitude: the envelope IS the amplitude fraction (no easing curve).
	const float endScale = 1.0f - SpecialScaling::GetEnduranceLerp() * kEnduranceReliefFrac;
	const float rainMag  = s_state.rainEnv * endScale;
	const float waterMag = s_state.waterEnv * endScale;

	return std::clamp(std::max(rainMag, waterMag), 0.f, 1.f);
}

#ifdef GUNSAREHEAVY_OVERLAY
WetShiver::DebugData WetShiver::GetDebugData()
{
	DebugData d;
	d.enabled             = kEnabled;
	d.hasAquaticBreathing = SpecialScaling::HasAquaticBreathingPerk();
	d.rainWeatherActive = IsRainyWeatherActive();
	d.rainCovered       = IsSheltered();
	d.rainExposed       = d.rainWeatherActive && !d.rainCovered;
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

	const WaterSample ws = SampleWater();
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
	d.rainAccumRemain = std::max(0.f, kRainGraceSeconds - s_state.rainSoak);  // exposure to accumulate
	d.rainDecayRemain = std::max(0.f, s_state.rainSoak);                      // shelter to decay
	d.rainPhase       = phaseOf(d.rainActive, d.rainEnv, d.rainSoak, kRainGraceSeconds);

	d.waterEnv         = s_state.waterEnv;
	d.waterActive      = d.inWater && !d.inPowerArmor;
	d.waterSoak        = s_state.waterSoak;
	d.waterAccumRemain = std::max(0.f, kWaterGraceSeconds - s_state.waterSoak);
	d.waterDecayRemain = std::max(0.f, s_state.waterSoak);
	d.waterPhase       = phaseOf(d.waterActive, d.waterEnv, d.waterSoak, kWaterGraceSeconds);

	d.enduranceScale = 1.0f - SpecialScaling::GetEnduranceLerp() * kEnduranceReliefFrac;
	d.rainMag        = s_state.rainEnv;
	d.waterMag       = s_state.waterEnv * d.enduranceScale;
	d.shiverAmp01    = GetShiverAmp01();

	// Mirrors the presentation-layer scaling AdrenalineJitter.cpp applies to shiverAmp — recomputed
	// live here purely for display, same pattern AdrenalineJitter::GetDebugData() already uses for
	// its own adrenAmp factor breakdown. Weight/brace use WetShiver's own independent fracs (not
	// AdrenalineJitter's shared weightFactor/raw brace buff) — see kShiverWeaponWeightBonusFrac etc.
	const float weaponLerp = WeightScaling::GetWeaponWeightLerp();
	const float armLerp    = WeightScaling::GetArmArmorWeightLerp();
	d.shiverWeightFactor = (1.0f - kShiverWeaponWeightBonusFrac * weaponLerp) * (1.0f - kShiverArmArmorWeightBonusFrac * armLerp);
	d.shiverMovementFactor = 1.0f + MovementScaling::GetSpeedFactor() * kShiverMovementPenaltyFrac;
	d.shiverCrouchFactor   = 1.0f - kShiverCrouchBonusFrac * MovementScaling::GetCrouchBlend();
	d.shiverBraceFactor    = 1.0f - ProximityBrace::GetStabilityBuff(ProximityBrace::SystemType::kShiver);
	d.shiverArmConditionFactor = 1.0f + kShiverArmConditionPenaltyFrac_Max * (1.0f - FatigueSystem::GetArmConditionFactor());
	d.shiverCombatPressureFactor = 1.0f - kShiverCombatPressureSuppressionFrac_Max * Flinch::GetCombatPressure();
	d.shiverFatigueFactor    = 1.0f + kShiverFatiguePenaltyFrac_Max * (1.0f - FatigueSystem::GetStabilityFactor());
	d.shiverPowerArmorFactor = SpecialScaling::IsInPowerArmor() ? (1.0f - kShiverPowerArmorBonusFrac) : 1.0f;
	d.shiverScaledAmp      = d.shiverAmp01 * kMaxShiverAmp
	                        * d.shiverWeightFactor * d.shiverMovementFactor * d.shiverCrouchFactor * d.shiverBraceFactor
	                        * d.shiverArmConditionFactor * d.shiverCombatPressureFactor
	                        * d.shiverFatigueFactor * d.shiverPowerArmorFactor;
	return d;
}

const std::vector<WetShiver::ShelterVolume>& WetShiver::GetShelterVolumes()
{
	return s_shelterVolumes;
}
#endif
