#include "pch.h"
#include "SimIsolation.h"
#include "ClipSpeed.h"
#include "AmmoUtils.h"
#include "AnimGraphRE.h"
#include "WeightScaling.h"
#include "AttachmentScaling.h"
#include "MathUtils.h"
#include "SpecialScaling.h"
#include "FatigueSystem.h"
#include "MovementScaling.h"
#include "AnimEventHook.h"
#include "CameraHooks.h"
#include "Flinch.h"
#include "ReloadADSHold.h"
#include "SharedTuning.h"
#include "InputBlockHooks.h"
#include "FireDeviationHook.h"
#include "Misc.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace ClipSpeed
{
	// Forward-declared for TickTrackedClip below; defined further down.
	void RestoreAllOriginals(RE::hkbBehaviorGraph* a_graph);
}

namespace
{
	using namespace ClipSpeed;  // tuning constants + TuningParams now live in ClipSpeed.h

	// ---- driver state -------------------------------------------------------
	// One instance per draw/sheathe/chamber/reload, driven by TickTrackedClip below.
	struct TrackedClip
	{
		bool  active{ false };
		bool  foundOnce{ false };
		float timer{ 0.0f };
		float lostTimer{ 0.0f };
		float duration{ -1.0f };
	};

	TrackedClip s_draw{};
	TrackedClip s_sheathe{};
	TrackedClip s_chamber{};
	TrackedClip s_reload{};

	std::unordered_map<RE::hkbClipGenerator*, float> s_originalSpeeds;

	std::unordered_map<RE::hkbClipGenerator*, RE::hkbVariableBindingSet*> s_originalBindings;

	// Dynamic transition window (Hill midpoint K)
	float s_rampWindow{ 0.1f };

	// Randomized speed dips (see ARCHITECTURE.md#ClipSpeed). The array bound is the fixed capacity, which the
	// dip-count tunables are clamped to via their .max (see ClipSpeed.h).
	struct SpeedDip { float center; float width; float depth; };
	struct SpeedDipState { int count{ 0 }; SpeedDip dips[kChamberDipCapacity]{}; };
	SpeedDipState s_chamberDips{};

	// Shared by draw and sheathe (mutually exclusive, one dip pool) — no reversals here.
	struct DrawDipState { int count{ 0 }; SpeedDip dips[kDrawDipCapacity]{}; };
	DrawDipState s_drawDips{};

	std::mt19937 s_dipRng{ std::random_device{}() };

	// Per-pool simulate-toggle context for RollDips — see that function's own comment for why
	// each term needs an independent pressure override rather than one shared override.
	struct DipSimFlags
	{
		bool calmWidth = false, stressedWidth = false;
		bool calmDepth = false, stressedDepth = false;
		bool edgePlacement = false;
	};

	// Chambering "Simulate" button state — see ClipSpeed::SimulateChamberFiring.
	bool s_chamberFireRefundPending = false;
	RE::BGSEquipIndex s_chamberFireEquipIndex{};
	std::uint32_t s_chamberFireOriginalAmmo = 0; // magazine count immediately before this press
	std::uint64_t s_chamberFireStartCount = 0;   // FireDeviationHook::GetFireCount() snapshot before requesting the shot
	float s_chamberFireTimeout = 0.0f;
	constexpr float kChamberFireTimeoutSec = 1.0f;

	// "Play Drawing Animation" state: uses the same synthetic-input pipeline as SimulateChamberFiring, with a snapshot
	// of weaponState and a timeout to confirm the transition. See ARCHITECTURE.md#ClipSpeed.
	bool s_playDrawPending = false;
	float s_playDrawTimeout = 0.0f;
	constexpr float kPlayDrawTimeoutSec = 1.0f;

	// Auto-expiring Notice timers for the three action buttons, so a stale error doesn't outlive its cause.
	// <0 = no countdown. See ARCHITECTURE.md#ClipSpeed.
	float s_chamberFiringNoticeTimer = -1.0f;
	float s_playDrawNoticeTimer = -1.0f;
	float s_playSheatheNoticeTimer = -1.0f;
	constexpr float kNoticeDisplaySec = 5.0f;

	// Ammo helpers shared with ADS Reloading's simulated reload. SetCurrentAmmoCount is NOT a raw
	// write — see AmmoUtils.h and ARCHITECTURE.md#ClipSpeed.
	using AmmoUtils::GetCurrentAmmoCount;
	using AmmoUtils::SetCurrentAmmoCount;
	using AmmoUtils::FindEquippedWeapon;

	// Chamber reversal ("fumble-and-redo") — see ARCHITECTURE.md#ClipSpeed.
	struct ChamberReversalPoint { float triggerProgress; bool armed; };
	struct ChamberReversalState
	{
		std::vector<ChamberReversalPoint> points;
		bool  rolled{ false };
		bool  active{ false };
		float timer{ 0.0f };
		float duration{ 0.0f };
		float speedMult{ 0.0f };
		float dipWidth{ 0.02f };
		float dipDepth{ 0.0f };
		bool  hasFired{ false };
	};
	ChamberReversalState s_chamberReversal{};

	// See ClipSpeed::ShouldSuppressCasingEject / ARCHITECTURE.md#ClipSpeed.
	bool s_chamberHasEjected{ false };

	const char* Safe(const char* a_str) { return a_str ? a_str : "<null>"; }

	bool LooksLikePtr(std::uintptr_t p)
	{
		return p >= 0x10000 && p < 0x00007FFFFFFFFFFFull && (p & 0x7) == 0;
	}

	bool ContainsCI(const char* a_hay, const char* a_needle)
	{
		if (!a_hay || !a_needle) {
			return false;
		}
		std::string h{ a_hay };
		std::string n{ a_needle };
		for (auto& c : h) { c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
		for (auto& c : n) { c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
		return h.find(n) != std::string::npos;
	}

	bool ShouldExcludeClip(const char* a_name)
	{
		if (!a_name) return true;
		return ContainsCI(a_name, "Idle") || 
		       ContainsCI(a_name, "Wobble") || 
		       ContainsCI(a_name, "Motion") || 
		       ContainsCI(a_name, "Sway") || 
		       ContainsCI(a_name, "Jump") || 
		       ContainsCI(a_name, "Fall") || 
		       ContainsCI(a_name, "Land") || 
		       ContainsCI(a_name, "Attack") || 
		       ContainsCI(a_name, "Bash");
	}

	// Visits every active clip generator on a_graph — see ARCHITECTURE.md#ClipSpeed.
	template <class Fn>
	void ForEachActiveClip(RE::hkbBehaviorGraph* a_graph, Fn&& a_fn)
	{
		if (!a_graph || !a_graph->activeNodes) {
			return;
		}
		struct HkArrayRaw
		{
			void**       data;
			std::int32_t size;
			std::int32_t capacityAndFlags;
		};
		auto& arr = *reinterpret_cast<HkArrayRaw*>(a_graph->activeNodes);
		if (!arr.data || arr.size <= 0) {
			return;
		}

		const auto clipVtbl = RE::VTABLE::hkbClipGenerator[0].address();
		constexpr std::uintptr_t kNodeCloneOffset = 0x08;

		for (std::int32_t i = 0; i < arr.size; ++i) {
			auto* info = reinterpret_cast<std::uint8_t*>(arr.data[i]);
			if (!info) {
				continue;
			}
			const auto clone = *reinterpret_cast<std::uintptr_t*>(info + kNodeCloneOffset);
			if (!LooksLikePtr(clone)) {
				continue;
			}
			if (*reinterpret_cast<std::uintptr_t*>(clone) != clipVtbl) {
				continue;
			}
			a_fn(reinterpret_cast<RE::hkbClipGenerator*>(clone), i);
		}
	}

	// Same traversal as ForEachActiveClip, matching hkbStateMachine clones. See ARCHITECTURE.md#Fidgets.
	template <class Fn>
	void ForEachActiveStateMachine(RE::hkbBehaviorGraph* a_graph, Fn&& a_fn)
	{
		if (!a_graph || !a_graph->activeNodes) {
			return;
		}
		struct HkArrayRaw
		{
			void**       data;
			std::int32_t size;
			std::int32_t capacityAndFlags;
		};
		auto& arr = *reinterpret_cast<HkArrayRaw*>(a_graph->activeNodes);
		if (!arr.data || arr.size <= 0) {
			return;
		}

		const auto smVtbl = RE::VTABLE::hkbStateMachine[0].address();
		constexpr std::uintptr_t kNodeCloneOffset = 0x08;

		for (std::int32_t i = 0; i < arr.size; ++i) {
			auto* info = reinterpret_cast<std::uint8_t*>(arr.data[i]);
			if (!info) {
				continue;
			}
			const auto clone = *reinterpret_cast<std::uintptr_t*>(info + kNodeCloneOffset);
			if (!LooksLikePtr(clone)) {
				continue;
			}
			if (*reinterpret_cast<std::uintptr_t*>(clone) != smVtbl) {
				continue;
			}
			a_fn(reinterpret_cast<RE::hkbStateMachine*>(clone), i);
		}
	}

	RE::hkbBehaviorGraph* GetPlayerActiveBehaviorGraph()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player) {
			return nullptr;
		}
		RE::BSTSmartPointer<RE::BSAnimationGraphManager> manager;
		auto* holder = static_cast<RE::IAnimationGraphManagerHolder*>(player);
		if (!holder->GetAnimationGraphManagerImpl(manager) || !manager) {
			return nullptr;
		}
		auto* bshkb = manager->GetActiveGraph();
		return bshkb ? bshkb->GetBehaviorGraph() : nullptr;
	}

	// First active single-play clip whose animation is a weapon equip/draw.
	RE::hkbClipGenerator* FindEquipClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && ContainsCI(clip->animationName.data(), "Equip")) {
				found = clip;
			}
		});
		return found;
	}

	// First active single-play clip whose animation is a weapon sheathe/unequip.
	RE::hkbClipGenerator* FindSheatheClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && ContainsCI(clip->animationName.data(), "Unequip")) {
				found = clip;
			}
		});
		return found;
	}

	bool IsChamberClip(const char* a_name)
	{
		if (!a_name) return false;
		// Excludes "Reload" on purpose — chamber and reload are unrelated clips (see IsReloadClip).
		return ContainsCI(a_name, "Bolt") && !ContainsCI(a_name, "Reload");
	}

	// First active single-play clip whose animation is a weapon chamber/cycle.
	RE::hkbClipGenerator* FindChamberClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && IsChamberClip(clip->animationName.data())) {
				found = clip;
			}
		});
		return found;
	}

	bool IsReloadClip(const char* a_name)
	{
		if (!a_name) return false;
		return ContainsCI(a_name, "Reload"); // confirmed in-game named e.g. "WPNReloadTactical.hkt"
	}

	// First active single-play clip whose animation is a magazine reload.
	RE::hkbClipGenerator* FindReloadClip(RE::hkbBehaviorGraph* a_graph)
	{
		RE::hkbClipGenerator* found = nullptr;
		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* clip, std::int32_t) {
			if (found) {
				return;
			}
			if (clip->mode == 0 && IsReloadClip(clip->animationName.data())) {
				found = clip;
			}
		});
		return found;
	}

	// Sigmoid (Hill Equation) ramp with emergent window (K).
	// speed = MinSpeed + (1.0 - MinSpeed) * (p^3 / (K^3 + p^3))
	float ComputeSpeed(float p, const TuningParams& t)
	{
		if (p <= 0.0f) return t.minSpeed;

		const float p3 = p * p * p;
		const float k3 = s_rampWindow * s_rampWindow * s_rampWindow;
		const float s = p3 / (k3 + p3);

		return std::clamp(t.minSpeed + (1.0f - t.minSpeed) * s, t.minSpeed, 1.0f);
	}

	// Dips reach this many widths (sigma) to each side before they're ~13% of their depth; anything closer overlaps.
	constexpr float kDipReach = 2.0f;

	// Generic dip roll/apply shared by chamber and draw/sheathe. Calm/Stressed sims override width and depth separately;
	// Edge-Placement bypasses the RNG for a repeatable demo. See ARCHITECTURE.md#ClipSpeed.
	template <class State>
	void RollDips(State& a_state, int a_maxCount, float a_baseChance, float a_maxChance,
		float a_minWidth, float a_maxWidth, float a_minDepth, float a_maxDepth,
		float a_edgeMargin, const DipSimFlags& a_sim)
	{
		a_state = {};
		const float livePressure = std::clamp(Flinch::GetCombatPressure(), 0.0f, 1.0f);
		const bool forceDeterministic = a_sim.edgePlacement;

		float width, depth;
		if (forceDeterministic) {
			// Edge-Placement demos a positional constraint, so use the midpoint of the width/depth range instead
			// of live combat pressure (which made the demo invisible). See ARCHITECTURE.md#ClipSpeed.
			width = (a_minWidth + a_maxWidth) * 0.5f;
			depth = (a_minDepth + a_maxDepth) * 0.5f;
		} else {
			const float pressureForWidth = a_sim.stressedWidth ? 1.0f : (a_sim.calmWidth ? 0.0f : livePressure);
			const float pressureForDepth = a_sim.stressedDepth ? 1.0f : (a_sim.calmDepth ? 0.0f : livePressure);
			width = std::lerp(a_minWidth, a_maxWidth, pressureForWidth);
			depth = std::lerp(a_minDepth, a_maxDepth, pressureForDepth);
		}
		// No per-term toggle governs the count/probability roll itself (matches the template —
		// only Width/Depth/Duration/Speed rows get Calm/Stressed toggles) — always live pressure.
		const float chance = std::lerp(a_baseChance, a_maxChance, livePressure);

		const bool previewingWidthOrDepth = a_sim.calmWidth || a_sim.stressedWidth || a_sim.calmDepth || a_sim.stressedDepth;

		int count;
		if (forceDeterministic) {
			count = 2; // the demo needs exactly 2 dips to show both edges
		} else if (previewingWidthOrDepth) {
			count = 2; // a width/depth preview still wants at least one visible dip
		} else {
			std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
			count = 0;
			for (int i = 0; i < a_maxCount; ++i) {
				if (chanceDist(s_dipRng) >= chance * std::pow(0.5f, static_cast<float>(i))) {
					break;
				}
				++count;
			}
		}
		count = std::min(count, a_maxCount);
		if (count <= 0) {
			return;
		}

		if (a_sim.edgePlacement) {
			// Alternates edges so a forced 2-dip preview shows both boundaries at once.
			for (int i = 0; i < count; ++i) {
				const float center = (i % 2 == 0) ? a_edgeMargin : (1.0f - a_edgeMargin);
				a_state.dips[a_state.count++] = { center, width, depth };
			}
			return;
		}

		// Dips share one width per cycle, so the no-overlap distance is two dips' reach. See ARCHITECTURE.md#ClipSpeed.
		const float spacing = kDipReach * 2.0f * width;

		std::uniform_real_distribution<float> posDist(a_edgeMargin, 1.0f - a_edgeMargin);
		for (int i = 0; i < count; ++i) {
			// A dip with no free spot is dropped rather than placed on top of another.
			for (int attempt = 0; attempt < 24; ++attempt) {
				const float center = posDist(s_dipRng);
				bool tooClose = false;
				for (int j = 0; j < a_state.count; ++j) {
					if (std::abs(center - a_state.dips[j].center) < spacing) {
						tooClose = true;
						break;
					}
				}
				if (!tooClose) {
					a_state.dips[a_state.count++] = { center, width, depth };
					break;
				}
			}
		}
	}

	// Depth reduces a nominal 1.0 reference, not a_speed, then combines multiplicatively; subtracting from the ramped
	// speed could freeze playback. See ARCHITECTURE.md#ClipSpeed.
	template <class State>
	float DipAmount(const State& a_state, float a_p)
	{
		float dipAmount = 0.0f;
		for (int i = 0; i < a_state.count; ++i) {
			const auto& d = a_state.dips[i];
			const float diff = (a_p - d.center) / d.width;
			dipAmount += d.depth * std::exp(-0.5f * diff * diff);
		}
		return dipAmount;
	}

	template <class State>
	float ApplyDips(const State& a_state, float a_speed, float a_p)
	{
		return a_speed * std::clamp(1.0f - DipAmount(a_state, a_p), kDipSpeedFloor, 1.0f);
	}

	// Rolls this chamber cycle's dip count/positions — see ARCHITECTURE.md#ClipSpeed.
	void RollChamberDips()
	{
		if (!kChamberDipEnabled) {
			s_chamberDips = {};
			return;
		}
		const DipSimFlags sim{
			.calmWidth = kSimChamberDipCalmWidth, .stressedWidth = kSimChamberDipStressedWidth,
			.calmDepth = kSimChamberDipCalmDepth, .stressedDepth = kSimChamberDipStressedDepth,
			.edgePlacement = kSimChamberDipEdgePlacement,
		};
		RollDips(s_chamberDips, kChamberDipMaxCount, kChamberDipBaseChance, kChamberDipMaxChance,
			kChamberDipMinWidth, kChamberDipMaxWidth, kChamberDipMinDepth, kChamberDipMaxDepth,
			kChamberDipEdgeMargin, sim);
	}

	// Rolls draw/sheathe dip count and positions. Shares kChamberDipEnabled as its master gate (one menu toggle
	// governs both pools). See ARCHITECTURE.md#ClipSpeed.
	void RollDrawDips()
	{
		if (!kChamberDipEnabled) {
			s_drawDips = {};
			return;
		}
		const DipSimFlags sim{
			.calmWidth = kSimDrawDipCalmWidth, .stressedWidth = kSimDrawDipStressedWidth,
			.calmDepth = kSimDrawDipCalmDepth, .stressedDepth = kSimDrawDipStressedDepth,
			.edgePlacement = kSimDrawDipEdgePlacement,
		};
		RollDips(s_drawDips, kDrawDipMaxCount, kDrawDipBaseChance, kDrawDipMaxChance,
			kDrawDipMinWidth, kDrawDipMaxWidth, kDrawDipMinDepth, kDrawDipMaxDepth,
			kDrawDipEdgeMargin, sim);
	}

	float ApplyDrawDips(float speed, float p) { return ApplyDips(s_drawDips, speed, p); }

	// Interior annotation progresses for the active chamber clip — see ARCHITECTURE.md#ClipSpeed.
	std::vector<float> ReadChamberInteriorAnnotationProgresses(RE::hkbClipGenerator* a_clip, float a_duration)
	{
		if (!a_clip || a_duration <= 0.01f) {
			return {};
		}
		auto* arr = a_clip->triggers._ptr;
		if (!LooksLikePtr(reinterpret_cast<std::uintptr_t>(arr))) {
			return {};
		}
		auto* data = arr->triggersData;
		const auto count = arr->triggersSize;
		if (!LooksLikePtr(reinterpret_cast<std::uintptr_t>(data)) || count <= 0 || count > 64) {
			return {};
		}

		std::vector<float> times;
		times.reserve(count);
		for (std::int32_t i = 0; i < count; ++i) {
			const auto& trig = data[i];
			if (!trig.isAnnotation) {
				continue;
			}
			float t = trig.relativeToEndOfClip ? (a_duration + trig.localTime) : trig.localTime;
			if (!std::isfinite(t)) {
				continue;
			}
			times.push_back(std::clamp(t, 0.0f, a_duration));
		}
		if (times.size() < 3) {
			return {};
		}

		std::sort(times.begin(), times.end());

		std::vector<float> progresses;
		progresses.reserve(times.size() - 2);
		for (std::size_t i = 1; i + 1 < times.size(); ++i) {
			const float p = std::clamp(times[i] / a_duration, 0.0f, 1.0f);
			// Fixed window, see ARCHITECTURE.md#ClipSpeed.
			if (p < 0.30f || p > 0.70f) {
				continue;
			}
			progresses.push_back(p);
		}
		return progresses;
	}

	void SeparateDipsFromReversals();

	// Rolls this cycle's reversal points once the clip/duration are known — see ARCHITECTURE.md#ClipSpeed.
	void EnsureChamberReversalsRolled(RE::hkbBehaviorGraph* a_graph)
	{
		if (s_chamberReversal.rolled) {
			return;
		}
		if (!kChamberDipEnabled) {
			s_chamberReversal.rolled = true;
			return;
		}
		auto* clip = FindChamberClip(a_graph);
		if (!clip || s_chamber.duration <= 0.01f) {
			return;  // retry next tick
		}
		s_chamberReversal.rolled = true;

		auto progresses = ReadChamberInteriorAnnotationProgresses(clip, s_chamber.duration);
		if (progresses.empty()) {
			return;
		}

		const float livePressure = std::clamp(Flinch::GetCombatPressure(), 0.0f, 1.0f);
		const float chance = std::lerp(kChamberReversalBaseChance, kChamberReversalMaxChance, livePressure);

		// Same per-term independent-pressure-override treatment as RollDips — see that function's
		// own comment for why. See ARCHITECTURE.md#ClipSpeed.
		const float pressureForDuration = kSimChamberReversalStressedDuration ? 1.0f
			: (kSimChamberReversalCalmDuration ? 0.0f : livePressure);
		const float pressureForSpeed = kSimChamberReversalStressedSpeed ? 1.0f
			: (kSimChamberReversalCalmSpeed ? 0.0f : livePressure);
		s_chamberReversal.duration = std::lerp(kChamberReversalMinDuration, kChamberReversalMaxDuration, pressureForDuration);
		s_chamberReversal.speedMult = std::lerp(kChamberReversalMinSpeedMult, kChamberReversalMaxSpeedMult, pressureForSpeed);

		const float pressureForDipWidth = kSimChamberReversalDipStressedWidth ? 1.0f
			: (kSimChamberReversalDipCalmWidth ? 0.0f : livePressure);
		const float pressureForDipDepth = kSimChamberReversalDipStressedDepth ? 1.0f
			: (kSimChamberReversalDipCalmDepth ? 0.0f : livePressure);
		s_chamberReversal.dipWidth = std::lerp(kChamberReversalDipMinWidth, kChamberReversalDipMaxWidth, pressureForDipWidth);
		s_chamberReversal.dipDepth = std::lerp(kChamberReversalDipMinDepth, kChamberReversalDipMaxDepth, pressureForDipDepth);

		// Previewing duration/speed/dip force-arms every point so the demo definitely fires, instead
		// of leaving it to the probability roll.
		const bool forceArmed = kSimChamberReversalCalmDuration || kSimChamberReversalStressedDuration ||
			kSimChamberReversalCalmSpeed || kSimChamberReversalStressedSpeed ||
			kSimChamberReversalDipCalmWidth || kSimChamberReversalDipStressedWidth ||
			kSimChamberReversalDipCalmDepth || kSimChamberReversalDipStressedDepth;

		std::uniform_real_distribution<float> chanceDist(0.0f, 1.0f);
		s_chamberReversal.points.reserve(progresses.size());
		for (float p : progresses) {
			const bool armed = forceArmed || (chanceDist(s_dipRng) < chance);
			s_chamberReversal.points.push_back({ p, armed });
		}
		SeparateDipsFromReversals();
	}

	// "Stuck" slowdown centered on each still-armed reversal point; same depth convention as ApplyDips. Since p only
	// approaches a point from below, this is the half-Gaussian leading into the reversal. Combined with the standard
	// chamber dips by max(); standard dips are kept clear of armed points at roll time (SeparateDipsFromReversals), so the
	// two never meaningfully overlap. See ARCHITECTURE.md#ClipSpeed. a_rampSpeed is the undipped ramp speed.
	float ApplyChamberDipsWithReversalApproach(float a_rampSpeed, float a_p)
	{
		float amount = DipAmount(s_chamberDips, a_p);
		if (!s_chamberReversal.hasFired) {
			const float width = std::max(s_chamberReversal.dipWidth, 0.0001f);
			for (const auto& pt : s_chamberReversal.points) {
				if (!pt.armed) {
					continue;
				}
				const float diff = (a_p - pt.triggerProgress) / width;
				amount = std::max(amount, s_chamberReversal.dipDepth * std::exp(-0.5f * diff * diff));
			}
		}
		return a_rampSpeed * std::clamp(1.0f - amount, kDipSpeedFloor, 1.0f);
	}

	// Moves (or drops, if nowhere fits) any standard chamber dip within kDipReach sigma-widths (each side) of an armed
	// reversal point so the two curves can't overlap. Skipped while the edge-placement demo is on, which needs its
	// forced positions. See ARCHITECTURE.md#ClipSpeed.
	void SeparateDipsFromReversals()
	{
		if (kSimChamberDipEdgePlacement) {
			return;
		}
		const float revWidth = s_chamberReversal.dipWidth;
		// Progress covered by the rewind itself: the clip must not land inside a standard dip either.
		const float rewindSpan = s_chamber.duration > 0.01f
			? std::abs(s_chamberReversal.speedMult) * s_chamberReversal.duration / s_chamber.duration : 0.0f;
		auto clearOfReversals = [&](float a_center, float a_width) {
			const float reach = kDipReach * (a_width + revWidth);
			for (const auto& pt : s_chamberReversal.points) {
				if (pt.armed && a_center > pt.triggerProgress - rewindSpan - reach && a_center < pt.triggerProgress + reach) {
					return false;
				}
			}
			return true;
		};

		const float margin = kChamberDipEdgeMargin;
		std::uniform_real_distribution<float> posDist(margin, 1.0f - margin);
		bool dropped[kChamberDipCapacity]{};
		// Spacing is checked against every other surviving dip (earlier moved ones and later unmoved ones alike).
		auto spacedFromOthers = [&](int a_self, float a_center) {
			for (int j = 0; j < s_chamberDips.count; ++j) {
				if (j != a_self && !dropped[j] && std::abs(a_center - s_chamberDips.dips[j].center) <
					kDipReach * 2.0f * s_chamberDips.dips[j].width) {
					return false;
				}
			}
			return true;
		};
		for (int i = 0; i < s_chamberDips.count; ++i) {
			auto& dip = s_chamberDips.dips[i];
			if (clearOfReversals(dip.center, dip.width)) {
				continue;
			}
			bool moved = false;
			for (int attempt = 0; !moved && attempt < 24; ++attempt) {
				const float c = posDist(s_dipRng);
				if (clearOfReversals(c, dip.width) && spacedFromOthers(i, c)) {
					dip.center = c;
					moved = true;
				}
			}
			dropped[i] = !moved;
		}
		int kept = 0;
		for (int i = 0; i < s_chamberDips.count; ++i) {
			if (!dropped[i]) {
				s_chamberDips.dips[kept++] = s_chamberDips.dips[i];
			}
		}
		s_chamberDips.count = kept;
	}

	// Overrides a_speed with a brief backward-playing multiplier once an armed point's trigger
	// progress is crossed. At most one reversal fires per cycle — see ARCHITECTURE.md#ClipSpeed.
	float ApplyChamberReversal(float a_speed, float a_p, float a_dt)
	{
		if (!s_chamberReversal.active && !s_chamberReversal.hasFired) {
			for (auto& pt : s_chamberReversal.points) {
				if (pt.armed && a_p >= pt.triggerProgress) {
					pt.armed = false;
					s_chamberReversal.active = true;
					s_chamberReversal.timer = 0.0f;
					s_chamberReversal.hasFired = true;
					for (auto& other : s_chamberReversal.points) {
						other.armed = false;
					}
					break;
				}
			}
		}
		if (s_chamberReversal.active) {
			s_chamberReversal.timer += a_dt;
			if (s_chamberReversal.timer >= s_chamberReversal.duration) {
				s_chamberReversal.active = false;
				return a_speed;
			}
			return s_chamberReversal.speedMult;
		}
		return ApplyChamberDipsWithReversalApproach(a_speed, a_p);
	}

	// clip+0xD0 -> +0x38 -> +0x18 -> hkaAnimation+0x14. Every hop guarded; -1 on anything unexpected.
	float ReadClipDuration(RE::hkbClipGenerator* a_clip)
	{
		const auto base = reinterpret_cast<std::uintptr_t>(a_clip);
		const auto ctrl = *reinterpret_cast<std::uintptr_t*>(base + 0xD0);
		if (!LooksLikePtr(ctrl)) return -1.0f;
		const auto bind = *reinterpret_cast<std::uintptr_t*>(ctrl + 0x38);
		if (!LooksLikePtr(bind)) return -1.0f;
		const auto anim = *reinterpret_cast<std::uintptr_t*>(bind + 0x18);
		if (!LooksLikePtr(anim)) return -1.0f;
		const float dur = *reinterpret_cast<float*>(anim + 0x14);
		return (dur > 0.01f && dur < 30.0f) ? dur : -1.0f;
	}

	// True unless a_clip's local time is already parked at/near its own end — see ARCHITECTURE.md#ClipSpeed.
	bool IsFreshClipActivation(RE::hkbClipGenerator* a_clip)
	{
		if (!a_clip) {
			return false;
		}
		const float duration = ReadClipDuration(a_clip);
		if (duration <= 0.01f) {
			return false;
		}
		return a_clip->GetLocalTimeRaw_0x140() < duration * 0.95f;
	}

	// Shared formula, given already-isolated effective inputs — see UpdateChamberRampWindow/
	// UpdateDrawRampWindow for where ground-truth isolation is actually applied.
	float ComputeRampWindowFromInputs(const TuningParams& t, float a_weaponLerp, float a_armLerp,
		float a_strBonus, float a_apRatio, float a_armCond, float a_speedFactor,
		bool a_crouching, bool a_inPowerArmor, float a_combatPressure)
	{
		const float crouchBonus = a_crouching ? t.crouchWindowBonus : 0.0f;
		const float powerArmorBonus = a_inPowerArmor ? t.powerArmorWindowBonus : 0.0f;

		// The "Window" (K) emerges naturally from the sum of physical factors.
		float window = t.baseWindow
		             + (a_weaponLerp * t.weightWindowPenalty)
		             + (a_armLerp * t.armWeightWindowPenalty)
		             + (a_speedFactor * t.moveWindowPenalty)
		             + ((1.0f - a_apRatio) * t.fatigueWindowPenalty)
		             + ((1.0f - a_armCond) * t.armConditionWindowPenalty)
		             - (a_strBonus * t.strengthWindowBonus)
		             - crouchBonus
		             - powerArmorBonus
		             + (a_combatPressure * t.combatPressureWindowPenalty);

		return std::max(0.001f, window); // reload never calls this — flat penalty instead
	}

	// Calculates the Chambering window (K) with the ground-truth isolation pattern: while any Scaling simulate toggle
	// is on, the other terms read neutral. See ARCHITECTURE.md#ClipSpeed.
	void UpdateChamberRampWindow(const TuningParams& t)
	{
		const bool anyScalingSim = kSimChamberWeightPenalty || kSimChamberArmWeightPenalty ||
			kSimChamberFatiguePenalty || kSimChamberStrengthBonus || kSimChamberMoveSpeedPenalty ||
			kSimChamberCrouchBonus || kSimChamberPowerArmorBonus || kSimChamberArmConditionPenalty ||
			kSimChamberCombatPressurePenalty;

		const float weaponLerp = SimIsolation::Lerp(kSimChamberWeightPenalty, anyScalingSim, std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.0f, 1.0f));
		const float armLerp = SimIsolation::Lerp(kSimChamberArmWeightPenalty, anyScalingSim, std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.0f, 1.0f));
		const float apRatio = SimIsolation::Factor(kSimChamberFatiguePenalty, anyScalingSim, FatigueSystem::GetAPRatio());
		const float strBonus = SimIsolation::Lerp(kSimChamberStrengthBonus, anyScalingSim, SpecialScaling::GetStrengthLerp());
		const float speedFactor = SimIsolation::Lerp(kSimChamberMoveSpeedPenalty, anyScalingSim, std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f));
		const bool crouching = kSimChamberCrouchBonus || (!anyScalingSim && MovementScaling::IsCrouching());
		const bool inPowerArmor = kSimChamberPowerArmorBonus || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
		const float armCond = SimIsolation::Factor(kSimChamberArmConditionPenalty, anyScalingSim, FatigueSystem::GetArmConditionFactor());
		const float combatPressure = SimIsolation::Lerp(kSimChamberCombatPressurePenalty, anyScalingSim, Flinch::GetCombatPressure());

		s_rampWindow = ComputeRampWindowFromInputs(t, weaponLerp, armLerp, strBonus, apRatio,
			armCond, speedFactor, crouching, inPowerArmor, combatPressure);
	}

	// Same as UpdateChamberRampWindow, bound to the Drawing/Sheathing Scaling toggles instead.
	void UpdateDrawRampWindow(const TuningParams& t)
	{
		const bool anyScalingSim = kSimDrawWeightPenalty || kSimDrawArmWeightPenalty ||
			kSimDrawFatiguePenalty || kSimDrawStrengthBonus || kSimDrawMoveSpeedPenalty ||
			kSimDrawCrouchBonus || kSimDrawPowerArmorBonus || kSimDrawArmConditionPenalty ||
			kSimDrawCombatPressurePenalty;

		const float weaponLerp = SimIsolation::Lerp(kSimDrawWeightPenalty, anyScalingSim, std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.0f, 1.0f));
		const float armLerp = SimIsolation::Lerp(kSimDrawArmWeightPenalty, anyScalingSim, std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.0f, 1.0f));
		const float apRatio = SimIsolation::Factor(kSimDrawFatiguePenalty, anyScalingSim, FatigueSystem::GetAPRatio());
		const float strBonus = SimIsolation::Lerp(kSimDrawStrengthBonus, anyScalingSim, SpecialScaling::GetStrengthLerp());
		const float speedFactor = SimIsolation::Lerp(kSimDrawMoveSpeedPenalty, anyScalingSim, std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f));
		const bool crouching = kSimDrawCrouchBonus || (!anyScalingSim && MovementScaling::IsCrouching());
		const bool inPowerArmor = kSimDrawPowerArmorBonus || (!anyScalingSim && SpecialScaling::IsInPowerArmor());
		const float armCond = SimIsolation::Factor(kSimDrawArmConditionPenalty, anyScalingSim, FatigueSystem::GetArmConditionFactor());
		const float combatPressure = SimIsolation::Lerp(kSimDrawCombatPressurePenalty, anyScalingSim, Flinch::GetCombatPressure());

		s_rampWindow = ComputeRampWindowFromInputs(t, weaponLerp, armLerp, strBonus, apRatio,
			armCond, speedFactor, crouching, inPowerArmor, combatPressure);
	}

	// kADSReloadSpeedPenalty + zoom-scaled kADSReloadZoomSpeedPenalty, summed (not multiplied).
	float ComputeADSReloadSpeedMult()
	{
		const float mag = (std::max)(CameraHooks::GetCurrentZoomMagnification(), 1.0f);
		const float zoomBlend = (std::clamp)(
			(mag - 1.0f) / (SharedTuning::kMaxZoomMagnification - 1.0f), 0.0f, 1.0f);
		const float totalPenalty = kADSReloadSpeedPenalty + kADSReloadZoomSpeedPenalty * zoomBlend;
		return (std::max)(0.0f, 1.0f - totalPenalty);
	}

	// Drives one tracked clip's find -> duration-probe -> ramp/apply -> terminate state machine for
	// a single Tick. See ARCHITECTURE.md#ClipSpeed for what each parameter captures per instance.
	template <class FindFn, class ApplySpeedFn, class OnEndFn>
	void TickTrackedClip(TrackedClip& a_c, RE::hkbBehaviorGraph* a_graph, float a_dt,
		bool a_incrementTimerAlways, float a_findGraceSec,
		FindFn&& a_findClip, ApplySpeedFn&& a_applySpeed, OnEndFn&& a_onEnd)
	{
		if (a_incrementTimerAlways) {
			a_c.timer += a_dt;
		}

		auto* clip = a_findClip(a_graph);

		if (!clip && !a_c.foundOnce) {
			if (!a_incrementTimerAlways) {
				a_c.timer += a_dt;
			}
			if (a_c.timer > a_findGraceSec) {
				a_onEnd(a_graph);
				a_c.active = false;
			}
			return;
		}

		if (clip && a_c.duration <= 0.0f) {
			const float d = ReadClipDuration(clip);
			if (d > 0.01f) {
				a_c.duration = d;
				a_c.foundOnce = true;
			} else {
				a_onEnd(a_graph);
				a_c.active = false;
				return;
			}
		}

		if (!a_c.active) {
			return;
		}

		if (!clip && a_c.foundOnce) {
			if (a_graph) {
				RestoreAllOriginals(a_graph);
			}
			a_c.lostTimer += a_dt;
			if (a_c.lostTimer > 0.01f) {
				a_onEnd(a_graph);
				a_c.active = false;
			}
			return;
		}

		a_c.lostTimer = 0.0f;
		const float p = std::clamp(clip->GetLocalTimeRaw_0x140() / a_c.duration, 0.0f, 1.0f);
		const float speed = a_applySpeed(p);

		ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
			if (!ShouldExcludeClip(a_node->animationName.data())) {
				if (s_originalSpeeds.find(a_node) == s_originalSpeeds.end()) {
					s_originalSpeeds[a_node] = a_node->playbackSpeed;
					s_originalBindings[a_node] = a_node->variableBindingSet._ptr;
					a_node->variableBindingSet._ptr = nullptr;
				}
				a_node->playbackSpeed = s_originalSpeeds[a_node] * speed;
			}
		});

		if (p >= 1.0f) {
			a_onEnd(a_graph);
			a_c.active = false;
		}
	}
}

namespace
{
	bool IsSystemOn() { return ClipSpeed::kEnabled && Misc::kModEnabled; }
}

namespace ClipSpeed
{
	TuningParams BuildChamberTuning()
	{
		return TuningParams{
			.minSpeed = kChamberMinSpeed.value,
			.baseWindow = kChamberBaseWindow.value,
			.weightWindowPenalty = kChamberWeightWindowPenalty.value,
			.armWeightWindowPenalty = kChamberArmWeightWindowPenalty.value,
			.moveWindowPenalty = kChamberMoveWindowPenalty.value,
			.fatigueWindowPenalty = kChamberFatigueWindowPenalty.value,
			.armConditionWindowPenalty = kChamberArmConditionWindowPenalty.value,
			.strengthWindowBonus = kChamberStrengthWindowBonus.value,
			.crouchWindowBonus = kChamberCrouchWindowBonus.value,
			.combatPressureWindowPenalty = kChamberCombatPressureWindowPenalty.value,
			.powerArmorWindowBonus = kChamberPowerArmorWindowBonus.value,
		};
	}

	TuningParams BuildDrawTuning()
	{
		return TuningParams{
			.minSpeed = kDrawMinSpeed.value,
			.baseWindow = kDrawBaseWindow.value,
			.weightWindowPenalty = kDrawWeightWindowPenalty.value,
			.armWeightWindowPenalty = kDrawArmWeightWindowPenalty.value,
			.moveWindowPenalty = kDrawMoveWindowPenalty.value,
			.fatigueWindowPenalty = kDrawFatigueWindowPenalty.value,
			.armConditionWindowPenalty = kDrawArmConditionWindowPenalty.value,
			.strengthWindowBonus = kDrawStrengthWindowBonus.value,
			.crouchWindowBonus = kDrawCrouchWindowBonus.value,
			.combatPressureWindowPenalty = kDrawCombatPressureWindowPenalty.value,
			.powerArmorWindowBonus = kDrawPowerArmorWindowBonus.value,
		};
	}

	// Plays the real sheathe animation via the engine event, like PutUrGunIn; not a synthetic ReadyWeapon input, which is
	// overloaded with activation logic. See ARCHITECTURE.md#ClipSpeed.
	void SimulateSheathe()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || player->weaponState == RE::WEAPON_STATE::kSheathed) {
			kSimPlaySheathe.SetNotice(TunableRegistry::Severity::kError, "Weapon already sheathed.");
			kSimPlaySheatheDips.SetNotice(TunableRegistry::Severity::kError, "Weapon already sheathed.");
			s_playSheatheNoticeTimer = kNoticeDisplaySec;
			return;
		}
		kSimPlaySheathe.ClearNotice();
		kSimPlaySheatheDips.ClearNotice();
		s_playSheatheNoticeTimer = -1.0f;
		player->NotifyAnimationGraphImpl("Unequip");
	}

	// Plays the real draw animation via a synthetic ReadyWeapon press, the lever vanilla uses to draw a holstered weapon.
	// EquipObject was tried and failed; see ARCHITECTURE.md#ClipSpeed for the history.
	void SimulateDraw()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		if (!player || player->weaponState != RE::WEAPON_STATE::kSheathed) {
			kSimPlayDraw.SetNotice(TunableRegistry::Severity::kError, "Weapon already drawn.");
			kSimPlayDrawDips.SetNotice(TunableRegistry::Severity::kError, "Weapon already drawn.");
			s_playDrawNoticeTimer = kNoticeDisplaySec;
			return;
		}
		RE::BGSObjectInstance item{};
		RE::BGSEquipIndex equipIndex{};
		if (!FindEquippedWeapon(player, item, equipIndex)) {
			kSimPlayDraw.SetNotice(TunableRegistry::Severity::kError, "No weapon equipped to draw.");
			kSimPlayDrawDips.SetNotice(TunableRegistry::Severity::kError, "No weapon equipped to draw.");
			s_playDrawNoticeTimer = kNoticeDisplaySec;
			return;
		}
		kSimPlayDraw.ClearNotice();
		kSimPlayDrawDips.ClearNotice();
		s_playDrawNoticeTimer = -1.0f;
		s_playDrawPending = true;
		s_playDrawTimeout = 0.0f;
		InputBlockHooks::RequestSyntheticReadyWeaponPress();
	}

	// Fires a real shot to play the chambering animation, then Tick() gives 1 round back to the inventory and tops the
	// magazine back to its pre-press count. See ARCHITECTURE.md#ClipSpeed.
	void SimulateChamberFiring()
	{
		auto* player = RE::PlayerCharacter::GetSingleton();
		RE::BGSObjectInstance item{};
		RE::BGSEquipIndex equipIndex{};
		if (!player || !player->currentProcess || !FindEquippedWeapon(player, item, equipIndex)) {
			kSimChamberFiring.SetNotice(TunableRegistry::Severity::kError, "No weapon equipped to simulate chambering with.");
			kSimChamberFiringDips.SetNotice(TunableRegistry::Severity::kError, "No weapon equipped to simulate chambering with.");
			s_chamberFiringNoticeTimer = kNoticeDisplaySec;
			return;
		}
		kSimChamberFiring.ClearNotice();
		kSimChamberFiringDips.ClearNotice();
		s_chamberFiringNoticeTimer = -1.0f;

		auto* process = player->currentProcess;
		const std::uint32_t originalAmmo = GetCurrentAmmoCount(process, equipIndex);
		if (originalAmmo == 0) {
			// Tops the magazine off from inventory so a shot can fire without a chambered round; Tick() always restores
			// the magazine to originalAmmo afterward.
			SetCurrentAmmoCount(process, equipIndex, 1);
		}

		s_chamberFireEquipIndex = equipIndex;
		s_chamberFireOriginalAmmo = originalAmmo;
		s_chamberFireStartCount = FireDeviationHook::GetFireCount();
		s_chamberFireRefundPending = true;
		s_chamberFireTimeout = 0.0f;

		InputBlockHooks::RequestSyntheticFirePress();
	}

	void RestoreAllOriginals(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			ForEachActiveClip(a_graph, [&](RE::hkbClipGenerator* a_node, std::int32_t) {
				if (s_originalSpeeds.find(a_node) != s_originalSpeeds.end()) {
					a_node->playbackSpeed = s_originalSpeeds[a_node];
				}
				if (s_originalBindings.find(a_node) != s_originalBindings.end()) {
					a_node->variableBindingSet._ptr = s_originalBindings[a_node];
				}
			});
		}
		s_originalSpeeds.clear();
		s_originalBindings.clear();
	}

	void EndChamberActive(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			RestoreAllOriginals(a_graph);
		}
		s_chamber.active = false;
		s_chamberDips = {};
		s_chamberReversal = {};
		s_chamberHasEjected = false;
		AnimEventHook::SetReloading(false);
	}

	void EndReloadActive(RE::hkbBehaviorGraph* a_graph)
	{
		if (a_graph) {
			RestoreAllOriginals(a_graph);
		}
		s_reload.active = false;
		AnimEventHook::SetReloading(false);
	}

	void OnBeginDraw()
	{
		if (!IsSystemOn()) {
			return;
		}

		OnSheatheInterrupt();
		OnChamberInterrupt();

		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		UpdateDrawRampWindow(BuildDrawTuning());
		RollDrawDips();

		s_draw = TrackedClip{};
		s_draw.active = true;
	}

	void OnDrawInterrupt()
	{
		if (!s_draw.active) {
			return;
		}
		RestoreAllOriginals(GetPlayerActiveBehaviorGraph());
		s_draw.active = false;
		s_drawDips = {};
	}

	void OnBeginSheathe()
	{
		if (!IsSystemOn()) {
			return;
		}

		OnDrawInterrupt();
		OnChamberInterrupt();

		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		UpdateDrawRampWindow(BuildDrawTuning());
		RollDrawDips();

		s_sheathe = TrackedClip{};
		s_sheathe.active = true;
	}

	void OnSheatheInterrupt()
	{
		if (!s_sheathe.active) {
			return;
		}
		RestoreAllOriginals(GetPlayerActiveBehaviorGraph());
		s_sheathe.active = false;
		s_drawDips = {};
	}

	void OnBeginChamber()
	{
		if (!IsSystemOn()) {
			return;
		}

		OnDrawInterrupt();
		OnSheatheInterrupt();

		WeightScaling::ForceRefresh();
		AttachmentScaling::ForceRefresh();
		UpdateChamberRampWindow(BuildChamberTuning());
		RollChamberDips();
		s_chamberReversal = ChamberReversalState{};
		// s_chamberHasEjected intentionally not reset here — see ShouldSuppressCasingEject.

		s_chamber = TrackedClip{};
		s_chamber.active = true;
	}

	void OnChamberInterrupt()
	{
		if (!s_chamber.active) {
			return;
		}
		// Ignored if the chamber clip is still actually playing — see ARCHITECTURE.md#ClipSpeed.
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (graph && FindChamberClip(graph)) {
			return;
		}
		EndChamberActive(graph);
	}

	bool IsChamberActive() { return s_chamber.active; }

	bool ShouldSuppressCasingEject()
	{
		// Live probe, not s_chamber.active — see ARCHITECTURE.md#ClipSpeed.
		if (!IsSystemOn()) {
			s_chamberHasEjected = false;
			return false;
		}
		auto* graph = GetPlayerActiveBehaviorGraph();
		auto* clip = graph ? FindChamberClip(graph) : nullptr;

		bool result;
		if (!clip) {
			result = false;
		} else if (s_chamberHasEjected) {
			result = true;
		} else {
			s_chamberHasEjected = true;
			result = false;
		}
		return result;
	}
	bool IsDrawActive() { return s_draw.active; }
	bool IsSheatheActive() { return s_sheathe.active; }

	void OnBeginReload()
	{
		if (!IsSystemOn()) {
			return;
		}

		OnDrawInterrupt();
		OnSheatheInterrupt();
		// Doesn't touch chamber tracking — reload uses a flat penalty, not the ramp.

		s_reload = TrackedClip{};
		s_reload.active = true;
	}

	void OnReloadInterrupt()
	{
		if (!s_reload.active) {
			return;
		}
		EndReloadActive(GetPlayerActiveBehaviorGraph());
	}

	bool IsReloadActive() { return s_reload.active; }

	// See ARCHITECTURE.md#Fidgets.
	bool IsIdleFidgetAvailable()
	{
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (!graph) {
			return false;
		}
		bool found = false;
		ForEachActiveStateMachine(graph, [&](RE::hkbStateMachine* a_sm, std::int32_t) {
			const char* name = a_sm->name.data();
			if (ContainsCI(name, "WPNIdleReady02 StateMachine") || ContainsCI(name, "WPNIdleReady StateMachine")) {
				found = true;
			}
		});
		return found;
	}

	bool ResetIdleRoundRobin()
	{
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (!graph) {
			return false;
		}
		RE::hkbStateMachine* target = nullptr;
		ForEachActiveStateMachine(graph, [&](RE::hkbStateMachine* a_sm, std::int32_t) {
			if (!target && ContainsCI(a_sm->name.data(), "WPNIdleReady02 StateMachine")) {
				target = a_sm;
			}
		});
		if (!target) {
			return false;
		}

		// Custom weapon graphs may have no state 0; forcing it then crashes in updateSync. See ARCHITECTURE.md#Fidgets.
		using GetStateIndex_t = std::int32_t(RE::hkbStateMachine*, std::int32_t);
		REL::Relocation<GetStateIndex_t> getStateIndex{ REL::ID(648725) };
		if (getStateIndex(target, 0) < 0) {
			return false;
		}

		// Engine setter hkbStateMachine::setCurrentStateID(int); state 0 is WPNIdleReady03, a stop with a fidgetStart transition.
		using SetCurrentStateID_t = void(RE::hkbStateMachine*, std::int32_t);
		REL::Relocation<SetCurrentStateID_t> setCurrentStateID{ REL::ID(656742) };
		setCurrentStateID(target, 0);
		return true;
	}

	// Restores any modified playback speed and clears tracking, so Is*Active() never reads stale.
	void Shutdown()
	{
		if (!s_draw.active && !s_sheathe.active && !s_chamber.active && !s_reload.active) {
			return;
		}
		auto* g = GetPlayerActiveBehaviorGraph();
		RestoreAllOriginals(g);
		s_draw.active = false;
		s_sheathe.active = false;
		s_drawDips = {};
		if (s_chamber.active) {
			EndChamberActive(g);
		}
		if (s_reload.active) {
			EndReloadActive(g);
		}
	}

	void Tick(float a_dt)
	{
		// Chambering ammo refund runs before the kEnabled early-return so ammo is always given back; the "no chambering
		// animation" notice stays gated on kEnabled. See ARCHITECTURE.md#ClipSpeed.
		if (s_chamberFireRefundPending) {
			s_chamberFireTimeout += a_dt;
			// Confirmed via the engine launch hook (FireDeviationHook): the synthetic press can silently fail, and then
			// refunding would be a gain, not a refund.
			const bool shotFired = FireDeviationHook::GetFireCount() != s_chamberFireStartCount;
			if (IsChamberActive() || s_chamberFireTimeout >= kChamberFireTimeoutSec) {
				if (auto* player = RE::PlayerCharacter::GetSingleton(); player && player->currentProcess) {
					if (shotFired) {
						// Refund in two steps so the magazine is topped back up, not just the pool: first give 1 round to the inventory
						// pool, then restore the magazine. See ARCHITECTURE.md#ClipSpeed.
						if (auto* ammo = player->currentProcess->GetCurrentAmmo(s_chamberFireEquipIndex)) {
							player->AddObjectToContainer(ammo, RE::BSTSmartPointer<RE::ExtraDataList>{}, 1, nullptr, static_cast<RE::ITEM_REMOVE_REASON>(0));
						}
						// 2. Top the magazine back to its pre-press count; this pulls the round just given back, so the net change is zero.
						SetCurrentAmmoCount(player->currentProcess, s_chamberFireEquipIndex, s_chamberFireOriginalAmmo);
					} else if (s_chamberFireOriginalAmmo == 0) {
						// No shot fired: reverse the pre-fire 0->1 top-up exactly (not a give-back), so the magazine ends at its
						// original state.
						SetCurrentAmmoCount(player->currentProcess, s_chamberFireEquipIndex, 0);
					}
				}
				// Not gated on kEnabled: whether a shot fired is unrelated to the speed-modulation toggle, and gating hid a real
				// failure. Only the IsChamberActive() branch below stays gated.
				if (!shotFired) {
					kSimChamberFiring.SetNotice(TunableRegistry::Severity::kError, "The weapon did not fire.");
					kSimChamberFiringDips.SetNotice(TunableRegistry::Severity::kError, "The weapon did not fire.");
					s_chamberFiringNoticeTimer = kNoticeDisplaySec;
				} else if (kEnabled && !IsChamberActive()) {
					kSimChamberFiring.SetNotice(TunableRegistry::Severity::kError, "This weapon has no chambering animation to demo.");
					kSimChamberFiringDips.SetNotice(TunableRegistry::Severity::kError, "This weapon has no chambering animation to demo.");
					s_chamberFiringNoticeTimer = kNoticeDisplaySec;
				}
				s_chamberFireRefundPending = false;
			}
		}

		// "Play Drawing Animation" — confirms the synthetic ReadyWeapon press actually drew the
		// weapon. See ARCHITECTURE.md#ClipSpeed.
		if (s_playDrawPending) {
			s_playDrawTimeout += a_dt;
			auto* player = RE::PlayerCharacter::GetSingleton();
			const bool drew = player && player->weaponState != RE::WEAPON_STATE::kSheathed;
			if (drew || s_playDrawTimeout >= kPlayDrawTimeoutSec) {
				if (!drew) {
					kSimPlayDraw.SetNotice(TunableRegistry::Severity::kError, "The weapon did not draw.");
					kSimPlayDrawDips.SetNotice(TunableRegistry::Severity::kError, "The weapon did not draw.");
					s_playDrawNoticeTimer = kNoticeDisplaySec;
				}
				s_playDrawPending = false;
			}
		}

		// Auto-expire the three action buttons' error Notices after kNoticeDisplaySec, so a stale error doesn't linger.
		// See ARCHITECTURE.md#ClipSpeed.
		if (s_chamberFiringNoticeTimer >= 0.0f) {
			s_chamberFiringNoticeTimer -= a_dt;
			if (s_chamberFiringNoticeTimer < 0.0f) {
				kSimChamberFiring.ClearNotice();
				kSimChamberFiringDips.ClearNotice();
			}
		}
		if (s_playDrawNoticeTimer >= 0.0f) {
			s_playDrawNoticeTimer -= a_dt;
			if (s_playDrawNoticeTimer < 0.0f) {
				kSimPlayDraw.ClearNotice();
				kSimPlayDrawDips.ClearNotice();
			}
		}
		if (s_playSheatheNoticeTimer >= 0.0f) {
			s_playSheatheNoticeTimer -= a_dt;
			if (s_playSheatheNoticeTimer < 0.0f) {
				kSimPlaySheathe.ClearNotice();
				kSimPlaySheatheDips.ClearNotice();
			}
		}

		if (!kEnabled) {
			Shutdown(); // disabled mid-cycle
			return;
		}

		// Self-start detection — probes for a live clip directly instead of trusting an event; see
		// ARCHITECTURE.md#ClipSpeed. Only runs while fully idle, so it can't retrigger mid-cycle.
		auto* graph = GetPlayerActiveBehaviorGraph();
		if (!s_draw.active && !s_sheathe.active && !s_chamber.active && !s_reload.active) {
			if (!graph) {
				return;
			}
			// Skips a clip already parked at its own end — see IsFreshClipActivation.
			if (auto* eq = FindEquipClip(graph); eq && IsFreshClipActivation(eq)) {
				OnBeginDraw();
			} else if (auto* ch = FindChamberClip(graph); ch && IsFreshClipActivation(ch)) {
				OnBeginChamber();
			} else {
				return;
			}
		}

		if (!graph) {
			s_draw.active = false;
			s_sheathe.active = false;
			s_drawDips = {};
			if (s_chamber.active) {
				EndChamberActive(nullptr);
			}
			if (s_reload.active) {
				EndReloadActive(nullptr);
			}
			return;
		}

		if (s_draw.active) {
			TickTrackedClip(s_draw, graph, a_dt,
				/*incrementTimerAlways=*/false, 0.01f,
				FindEquipClip,
				[&](float p) {
					const TuningParams t = BuildDrawTuning();
					UpdateDrawRampWindow(t);
					return ApplyDrawDips(ComputeSpeed(p, t), p);
				},
				[](RE::hkbBehaviorGraph* a_g) { RestoreAllOriginals(a_g); s_drawDips = {}; });
		}

		if (s_sheathe.active) {
			// Sheathe deliberately shares the draw tuning/ramp — same physical motion, opposite direction.
			TickTrackedClip(s_sheathe, graph, a_dt,
				/*incrementTimerAlways=*/false, 0.01f,
				FindSheatheClip,
				[&](float p) {
					const TuningParams t = BuildDrawTuning();
					UpdateDrawRampWindow(t);
					return ApplyDrawDips(ComputeSpeed(p, t), p);
				},
				[](RE::hkbBehaviorGraph* a_g) { RestoreAllOriginals(a_g); s_drawDips = {}; });
		}

		if (s_chamber.active) {
			TickTrackedClip(s_chamber, graph, a_dt,
				/*incrementTimerAlways=*/true, 0.50f,
				FindChamberClip,
				[&](float p) {
					const TuningParams t = BuildChamberTuning();
					UpdateChamberRampWindow(t);
					EnsureChamberReversalsRolled(graph);
					return ApplyChamberReversal(ComputeSpeed(p, t), p, a_dt);
				},
				[](RE::hkbBehaviorGraph* a_g) { EndChamberActive(a_g); });
		}

		if (s_reload.active) {
			TickTrackedClip(s_reload, graph, a_dt,
				/*incrementTimerAlways=*/true, 0.50f,
				FindReloadClip,
				// localTime only drives termination/overlay display — reload does not ramp.
				[](float) { return ReloadADSHold::IsActive() ? ComputeADSReloadSpeedMult() : 1.0f; },
				[](RE::hkbBehaviorGraph* a_g) { EndReloadActive(a_g); });
		}
	}

#ifdef GUNSAREHEAVY_OVERLAY
	DebugData GetDebugData()
	{
		float drawP = 0.f;
		float drawMult = 1.f;
		if (s_draw.active && s_draw.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindEquipClip(graph);
				if (clip) {
					drawP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_draw.duration, 0.f, 1.f);
					drawMult = ApplyDrawDips(ComputeSpeed(drawP, BuildDrawTuning()), drawP);
				}
			}
		}

		float sheatheP = 0.f;
		float sheatheMult = 1.f;
		if (s_sheathe.active && s_sheathe.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindSheatheClip(graph);
				if (clip) {
					sheatheP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_sheathe.duration, 0.f, 1.f);
					sheatheMult = ApplyDrawDips(ComputeSpeed(sheatheP, BuildDrawTuning()), sheatheP);
				}
			}
		}

		float chamberP = 0.f;
		float chamberMult = 1.f;
		if (s_chamber.active && s_chamber.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindChamberClip(graph);
				if (clip) {
					chamberP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_chamber.duration, 0.f, 1.f);
					chamberMult = ApplyChamberDipsWithReversalApproach(
						ComputeSpeed(chamberP, BuildChamberTuning()), chamberP);
					// Read-only — must not call ApplyChamberReversal (mutates the shared timer).
					if (s_chamberReversal.active) {
						chamberMult = s_chamberReversal.speedMult;
					}
				}
			}
		}

		float reloadP = 0.f;
		if (s_reload.active && s_reload.duration > 0.01f) {
			auto* graph = GetPlayerActiveBehaviorGraph();
			if (graph) {
				auto* clip = FindReloadClip(graph);
				if (clip) {
					reloadP = std::clamp(clip->GetLocalTimeRaw_0x140() / s_reload.duration, 0.f, 1.f);
				}
			}
		}
		const float reloadMult = (s_reload.active && ReloadADSHold::IsActive()) ? ComputeADSReloadSpeedMult() : 1.f;

		const float weaponLerp = std::clamp(WeightScaling::GetWeaponWeightLerp(), 0.0f, 1.0f);
		const float armLerp    = std::clamp(WeightScaling::GetArmArmorWeightLerp(), 0.0f, 1.0f);
		const float strBonus   = SpecialScaling::GetStrengthLerp(); // [0..1]
		const float apRatio    = FatigueSystem::GetAPRatio();       // [0..1]
		const float armCond    = FatigueSystem::GetArmConditionFactor(); // [0..1]
		const float speedFactor = std::clamp(MovementScaling::GetSpeedFactor(), 0.0f, 1.0f);
		const bool  crouchActive = MovementScaling::IsCrouching();
		const float combatPressure = Flinch::GetCombatPressure();
		const bool  inPowerArmor = SpecialScaling::IsInPowerArmor();

		const bool adsReloadActive = ReloadADSHold::IsActive() && s_reload.active;
		const float adsReloadSpeedMult = adsReloadActive ? ComputeADSReloadSpeedMult() : 1.0f;

		DebugData d{
			.drawActive = s_draw.active,
			.drawFound = s_draw.foundOnce,
			.drawTimer = s_draw.timer,
			.drawDuration = s_draw.duration,
			.drawProgress = drawP,
			.drawSpeedMult = drawMult,
			.sheatheActive = s_sheathe.active,
			.sheatheFound = s_sheathe.foundOnce,
			.sheatheTimer = s_sheathe.timer,
			.sheatheDuration = s_sheathe.duration,
			.sheatheProgress = sheatheP,
			.sheatheSpeedMult = sheatheMult,
			.drawDipCount = s_drawDips.count,
			.chamberActive = s_chamber.active,
			.chamberFound = s_chamber.foundOnce,
			.chamberTimer = s_chamber.timer,
			.chamberDuration = s_chamber.duration,
			.chamberProgress = chamberP,
			.chamberSpeedMult = chamberMult,
			.chamberDipCount = s_chamberDips.count,
			.chamberReversalActive = s_chamberReversal.active,
			.reloadActive = s_reload.active,
			.reloadFound = s_reload.foundOnce,
			.reloadTimer = s_reload.timer,
			.reloadDuration = s_reload.duration,
			.reloadProgress = reloadP,
			.reloadSpeedMult = reloadMult,
			.rampWindowK = s_rampWindow,
			.rampMinSpeed = s_chamber.active ? kChamberMinSpeed.value : kDrawMinSpeed.value,
			.weaponWeightLerp = weaponLerp,
			.armArmorWeightLerp = armLerp,
			.strengthBonus = strBonus,
			.apRatio = apRatio,
			.armCondition = armCond,
			.speedFactor = speedFactor,
			.crouchActive = crouchActive,
			.combatPressure = combatPressure,
			.inPowerArmor = inPowerArmor,
			.adsReloadActive = adsReloadActive,
			.adsReloadSpeedMult = adsReloadSpeedMult
		};
		for (int i = 0; i < s_chamberDips.count; ++i) {
			d.chamberDipCenter[i] = s_chamberDips.dips[i].center;
			d.chamberDipWidth[i]  = s_chamberDips.dips[i].width;
			d.chamberDipDepth[i]  = s_chamberDips.dips[i].depth;
		}
		for (int i = 0; i < s_drawDips.count; ++i) {
			d.drawDipCenter[i] = s_drawDips.dips[i].center;
			d.drawDipWidth[i]  = s_drawDips.dips[i].width;
			d.drawDipDepth[i]  = s_drawDips.dips[i].depth;
		}
		d.chamberReversalPointProgress.reserve(s_chamberReversal.points.size());
		d.chamberReversalPointArmed.reserve(s_chamberReversal.points.size());
		for (const auto& pt : s_chamberReversal.points) {
			d.chamberReversalPointProgress.push_back(pt.triggerProgress);
			d.chamberReversalPointArmed.push_back(pt.armed);
		}
		return d;
	}
#endif
}
