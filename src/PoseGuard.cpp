#include "pch.h"
#include "PoseGuard.h"
#include "InertiaUpdate.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cmath>

namespace
{
	constexpr std::array<const char*, static_cast<std::size_t>(PoseGuard::Source::kCount)> kSourceNames{
		"engine camera (before mod)", "camera", "stance proxy", "procedural pose", "FOV"
	};

	// A persistent bad input would otherwise reset the mod every frame.
	constexpr auto kRecoveryInterval = std::chrono::seconds(1);

	std::array<std::atomic<bool>, static_cast<std::size_t>(PoseGuard::Source::kCount)> s_logged{};
	std::atomic<bool> s_snapshotRequested{ false };
	std::chrono::steady_clock::time_point s_lastRecovery{};  // game thread only
}

bool PoseGuard::IsSane(float a_value, float a_limit)
{
	return std::isfinite(a_value) && std::abs(a_value) <= a_limit;
}

bool PoseGuard::IsSane(const RE::NiPoint3& a_value, float a_limit)
{
	return IsSane(a_value.x, a_limit) && IsSane(a_value.y, a_limit) && IsSane(a_value.z, a_limit);
}

bool PoseGuard::IsSane(const RE::NiMatrix3& a_value)
{
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			// A rotation's entries never exceed 1; the margin covers accumulated float error.
			if (!IsSane(a_value.entry[i].pt[j], 2.0f)) return false;
		}
	}
	return true;
}

void PoseGuard::Report(Source a_source, const std::string& a_detail)
{
	const auto index = static_cast<std::size_t>(a_source);
	if (kDiagnosticLogging.value && !s_logged[index].exchange(true)) {
		F4SE::log::warn("[PoseGuard] invalid {}: {}", kSourceNames[index], a_detail);
	}

	const auto now = std::chrono::steady_clock::now();
	if (now - s_lastRecovery >= kRecoveryInterval) {
		s_lastRecovery = now;
		InertiaUpdate::RequestFullReset();
	}
}

void PoseGuard::Rearm()
{
	for (auto& logged : s_logged) logged = false;
}

void PoseGuard::RequestSnapshot()
{
	if (kDiagnosticLogging.value) s_snapshotRequested = true;
}

bool PoseGuard::ConsumeSnapshotRequest()
{
	return s_snapshotRequested.exchange(false);
}

std::string PoseGuard::Format(const RE::NiPoint3& a_value)
{
	return fmt::format("({:.3f}, {:.3f}, {:.3f})", a_value.x, a_value.y, a_value.z);
}

std::string PoseGuard::Format(const RE::NiMatrix3& a_value)
{
	const auto& e = a_value.entry;
	return fmt::format("[{:.3f} {:.3f} {:.3f} | {:.3f} {:.3f} {:.3f} | {:.3f} {:.3f} {:.3f}]",
		e[0].pt[0], e[0].pt[1], e[0].pt[2], e[1].pt[0], e[1].pt[1], e[1].pt[2], e[2].pt[0], e[2].pt[1], e[2].pt[2]);
}
