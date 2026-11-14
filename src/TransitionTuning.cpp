#include "pch.h"
#include "TransitionTuning.h"
#include "InputBlockHooks.h"

InertiaUpdate::SpringParams TransitionTuning::ADS::BuildSpringParams()
{
	return InertiaUpdate::SpringParams{
		.stiffness = kSpringStiffness.value,
		.dampingMult = kSpringDampingZeta.value,
		.maxOffset = kSpringMaxOffset.value,
		.maxSpeed = kSpringMaxSpeed.value,
	};
}

InertiaUpdate::SpringParams TransitionTuning::ADS::BuildSpringRotParams()
{
	return InertiaUpdate::SpringParams{
		.stiffness = kSpringRotStiffness.value,
		.dampingMult = kSpringRotDampingZeta.value,
		.maxOffset = MathUtils::PI / kSpringRotMaxOffsetDenom.value,
		.maxSpeed = kSpringRotMaxSpeed.value,
	};
}

InertiaUpdate::SpringParams TransitionTuning::Stance::BuildSpringParams()
{
	return InertiaUpdate::SpringParams{
		.stiffness = kSpringStiffness.value,
		.dampingMult = kSpringDampingZeta.value,
		.maxOffset = kSpringMaxOffset.value,
		.maxSpeed = kSpringMaxSpeed.value,
	};
}

InertiaUpdate::SpringParams TransitionTuning::Stance::BuildSpringRotParams()
{
	return InertiaUpdate::SpringParams{
		.stiffness = kSpringRotStiffness.value,
		.dampingMult = kSpringRotDampingZeta.value,
		.maxOffset = MathUtils::PI / kSpringRotMaxOffsetDenom.value,
		.maxSpeed = kSpringRotMaxSpeed.value,
	};
}

void TransitionTuning::ADS::EngageHoldAim(bool a_engage)
{
	F4SE::log::info("TransitionTuning::ADS::EngageHoldAim({})", a_engage);

	if (a_engage) {
		InputBlockHooks::RequestSyntheticADSHoldPress();
	} else {
		InputBlockHooks::RequestSyntheticADSHoldRelease();
	}
}

void TransitionTuning::Stance::EngageHoldCrouch(bool a_engage)
{
	// Crouch is a real toggle, and player->stance is confirmed accurate as a READ of current real
	// crouch state (every other consumer in this codebase already relies on it) even though it's
	// useless as a WRITE target (see ARCHITECTURE.md#StanceTransitions). So only inject the
	// synthetic toggle when the player's actual current state differs from what's requested —
	// otherwise a redundant injection would toggle them the wrong way.
	auto* player = RE::PlayerCharacter::GetSingleton();
	if (!player) {
		return;
	}
	const bool currentlyCrouched = (player->stance == 1u);
	F4SE::log::info("TransitionTuning::Stance::EngageHoldCrouch({}), currentlyCrouched={}", a_engage, currentlyCrouched);
	if (a_engage != currentlyCrouched) {
		InputBlockHooks::RequestSyntheticSneakToggle();
	}
}
