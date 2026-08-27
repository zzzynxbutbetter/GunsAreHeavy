#pragma once

#include <algorithm>
#include <cmath>

// ---- GunsAreHeavy Tuning Constant Naming Convention ----
// _PenaltyFrac / _BonusFrac classify by GAMEPLAY OUTCOME for the player, not by whether the
// raw formula adds or subtracts. Ask "does turning this UP make the affected thing better or
// worse to play with" — not "does the multiplier rise above or fall below 1.0":
//   _PenaltyFrac : turning this up makes the outcome WORSE for the player. Covers both
//                  "increases a bad quantity" (more sway, more recoil kick, more AP drain,
//                  longer transition time) AND "reduces a good quantity" (less spring
//                  stiffness/snappiness, less jump height). Check the formula comment on each
//                  constant to see which shape applies — do not assume result = 1 - frac*x.
//   _BonusFrac   : turning this up makes the outcome BETTER for the player. Covers both
//                  "reduces a bad quantity" (less flinch, less jitter, less sway) AND
//                  "increases a good quantity" (more stiffness, more jump height).
// A constant whose driver affects two opposing outcomes at once (e.g. a single "crouch AP flow
// rate" that both throttles drain AND throttles bonus-regen) is neither — name it neutrally
// (e.g. _RateFrac) and document both effects in its comment; forcing it into Penalty/Bonus would
// be misleading either way.
// _Seconds     : additive, in-game seconds, always used as a direct addend/subtrahend (no scaling).
//                Adding time to a transition/ramp window is a _Penalty (slower response); the
//                _Bonus variant is SUBTRACTED from the window (faster response).
// _CurveExp    : exponent fed to std::pow() to reshape a [0,1] curve; <1 = front-loaded/diminishing,
//                >1 = back-loaded/accelerating. Never a multiplier, never Penalty/Bonus.
// Every _PenaltyFrac/_BonusFrac constant must carry a one-line comment stating its exact formula
// (e.g. "result = 1.0f - frac * armCond") since the suffix alone no longer implies the sign.

namespace MathUtils
{
	template<typename F>
	inline void ExecuteSubsteps(float a_dt, F&& a_func) noexcept
	{
		constexpr float kMaxSubstep = 1.f / 60.f;
		const int numSteps = std::clamp(static_cast<int>(std::ceil(a_dt / kMaxSubstep)), 1, 4);
		const float stepDt = a_dt / static_cast<float>(numSteps);
		for (int i = 0; i < numSteps; ++i) {
			a_func(stepDt);
		}
	}

	static constexpr float PI = 3.14159265358979323846f;

	static constexpr float DEG_TO_RAD = PI / 180.0f;
	static constexpr float RAD_TO_DEG = 180.0f / PI;

	inline constexpr float DegToRad(float deg) noexcept { return deg * DEG_TO_RAD; }
	inline constexpr float RadToDeg(float rad) noexcept { return rad * RAD_TO_DEG; }

	// Critical-damping coefficient C for a spring of stiffness k at damping ratio `ratio`
	// (C = 2 * ratio * sqrt(k)). ratio == 1 is critically damped, > 1 over-damped, < 1 bouncy.
	// The ratio is always supplied by the caller's own per-feature constant — there is no shared
	// default, so that every feature's damping stays independently tunable.
	inline float CriticalDamping(float k, float ratio) noexcept
	{
		return 2.0f * ratio * std::sqrt(k);
	}

	inline RE::NiMatrix3 GetCameraRotationMatrix(float roll, float pitch, float yaw) noexcept
	{
		const float cx = std::cos(roll), sx = std::sin(roll);
		const float cy = std::cos(yaw),  sy = std::sin(yaw);
		const float cz = std::cos(pitch),   sz = std::sin(pitch);

		RE::NiMatrix3 m;
		// R = Rz(pitch) * Rx(roll) * Ry(yaw)
		m.entry[0].pt[0] = cz * cy - sz * sx * sy;
		m.entry[0].pt[1] = -sz * cx;
		m.entry[0].pt[2] = cz * sy + sz * sx * cy;

		m.entry[1].pt[0] = sz * cy + cz * sx * sy;
		m.entry[1].pt[1] = cz * cx;
		m.entry[1].pt[2] = sz * sy - cz * sx * cy;

		m.entry[2].pt[0] = -cx * sy;
		m.entry[2].pt[1] = sx;
		m.entry[2].pt[2] = cx * cy;
		return m;
	}

	inline void GetEulerAngles(const RE::NiMatrix3& m, float& roll, float& pitch, float& yaw) noexcept
	{
		// Decompose matrix R = Rz(pitch) * Rx(roll) * Ry(yaw)
		// m21 = sin(roll)
		roll = std::asin(std::clamp(m.entry[2].pt[1], -1.0f, 1.0f));

		if (std::abs(m.entry[2].pt[1]) < 0.99999f) {
			// m01 = -sz * cx,  m11 = cz * cx
			pitch = std::atan2(-m.entry[0].pt[1], m.entry[1].pt[1]);
			// m20 = -cx * sy,  m22 = cx * cy
			yaw = std::atan2(-m.entry[2].pt[0], m.entry[2].pt[2]);
		}
		else {
			// Gimbal lock
			pitch = 0.f;
			yaw = std::atan2(m.entry[0].pt[2], m.entry[0].pt[0]);
		}
	}

	// NiMatrix3 has no operator* — multiply manually (row-major, 3×3, pt[3] is padding).
	inline RE::NiMatrix3 MatMul(const RE::NiMatrix3& a, const RE::NiMatrix3& b) noexcept
	{
		RE::NiMatrix3 c;
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				c.entry[i].pt[j] =
					a.entry[i].pt[0] * b.entry[0].pt[j] +
					a.entry[i].pt[1] * b.entry[1].pt[j] +
					a.entry[i].pt[2] * b.entry[2].pt[j];
		return c;
	}

	inline RE::NiMatrix3 MatTranspose(const RE::NiMatrix3& a) noexcept
	{
		RE::NiMatrix3 c;
		for (int i = 0; i < 3; ++i)
			for (int j = 0; j < 3; ++j)
				c.entry[i].pt[j] = a.entry[j].pt[i];
		return c;
	}

	inline RE::NiPoint3 MatVecMul(const RE::NiMatrix3& a, const RE::NiPoint3& v) noexcept
	{
		return {
			a.entry[0].pt[0] * v.x + a.entry[0].pt[1] * v.y + a.entry[0].pt[2] * v.z,
			a.entry[1].pt[0] * v.x + a.entry[1].pt[1] * v.y + a.entry[1].pt[2] * v.z,
			a.entry[2].pt[0] * v.x + a.entry[2].pt[1] * v.y + a.entry[2].pt[2] * v.z
		};
	}

	inline RE::NiPoint3 VecMatMul(const RE::NiPoint3& v, const RE::NiMatrix3& a) noexcept
	{
		return {
			v.x * a.entry[0].pt[0] + v.y * a.entry[1].pt[0] + v.z * a.entry[2].pt[0],
			v.x * a.entry[0].pt[1] + v.y * a.entry[1].pt[1] + v.z * a.entry[2].pt[1],
			v.x * a.entry[0].pt[2] + v.y * a.entry[1].pt[2] + v.z * a.entry[2].pt[2]
		};
	}

	inline float Dot(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
	{
		return a.x * b.x + a.y * b.y + a.z * b.z;
	}

	// Composes a camera-relative deviation (localDeviation, node convention X=Fwd/Y=Up/Z=Right —
	// same as GetCameraRotationMatrix's output) with the shot's actual base world aim angles
	// (Bethesda convention: baseXAngle = pitch/elevation, baseZAngle = yaw/azimuth; forward =
	// (sin(az)*cos(el), cos(az)*cos(el), -sin(el)), same formula as DebugOverlay's
	// WorldVecToAngles/its inverse) to produce the correctly-composed new world aim angles.
	//
	// Naively adding localDeviation's decomposed roll/pitch components directly onto
	// baseXAngle/baseZAngle (the previous approach in InertiaUpdate::GetTotalDeviation and
	// DebugOverlay's orange-dot reticle) is only a first-order approximation valid when the
	// camera is looking roughly level. As baseXAngle approaches vertical (±90°), a fixed
	// camera-relative "yaw" (barrel left/right on screen) increasingly diverges from a matching
	// world-yaw change — the same effect that makes longitude lines swing wildly near Earth's
	// poles. This function instead rotates the actual local forward vector using the camera's
	// real basis at the base angle, then re-extracts world angles from the resulting 3D
	// direction, which stays exactly correct at any pitch (confirmed: reported drift was
	// yaw-only, worsening smoothly with pitch magnitude and independent of heading — exactly
	// this effect, not a decomposition singularity).
	inline void ComposeWorldAimAngles(float baseXAngle, float baseZAngle, const RE::NiMatrix3& localDeviation,
		float& outXAngle, float& outZAngle) noexcept
	{
		const float cx = std::cos(baseXAngle), sx = std::sin(baseXAngle);
		const float cz = std::cos(baseZAngle), sz = std::sin(baseZAngle);

		// Camera's actual local axes expressed in world coords (no roll — matches the engine's
		// own actor-angle convention, which has no bank/tilt term).
		const RE::NiPoint3 fwd0{ sz * cx, cz * cx, -sx };
		const RE::NiPoint3 right0{ cz, -sz, 0.f };
		const RE::NiPoint3 up0{ sz * sx, cz * sx, cx };

		// Deviated local barrel direction (node frame: X=Fwd, Y=Up, Z=Right) — apply the
		// deviation to the neutral local-forward unit vector.
		const RE::NiPoint3 barrelLocal = MatVecMul(localDeviation, RE::NiPoint3{ 1.f, 0.f, 0.f });

		// Local -> world using the camera's real basis (not a linear angle add).
		const RE::NiPoint3 barrelWorld{
			barrelLocal.x * fwd0.x + barrelLocal.y * up0.x + barrelLocal.z * right0.x,
			barrelLocal.x * fwd0.y + barrelLocal.y * up0.y + barrelLocal.z * right0.y,
			barrelLocal.x * fwd0.z + barrelLocal.y * up0.z + barrelLocal.z * right0.z
		};

		const float horiz = std::sqrt(barrelWorld.x * barrelWorld.x + barrelWorld.y * barrelWorld.y);
		outXAngle = std::atan2(-barrelWorld.z, horiz);
		outZAngle = std::atan2(barrelWorld.x, barrelWorld.y);
	}

	inline float DistSq(const RE::NiPoint3& a, const RE::NiPoint3& b) noexcept
	{
		float dx = a.x - b.x;
		float dy = a.y - b.y;
		float dz = a.z - b.z;
		return dx * dx + dy * dy + dz * dz;
	}

	inline float LenSq(const RE::NiPoint3& v) noexcept
	{
		return v.x * v.x + v.y * v.y + v.z * v.z;
	}

	inline RE::NiPoint3 ClampLen(const RE::NiPoint3& v, float maxLen) noexcept
	{
		const float lsq = LenSq(v);
		if (lsq <= maxLen * maxLen || lsq == 0.f)
			return v;
		const float inv = maxLen / std::sqrt(lsq);
		return { v.x * inv, v.y * inv, v.z * inv };
	}

	inline float NormalizeAngle(float a) noexcept
	{
		while (a > PI) a -= 2.0f * PI;
		while (a < -PI) a += 2.0f * PI;
		return a;
	}

	inline RE::NiPoint3 GetAngleDelta(const RE::NiPoint3& a_current, const RE::NiPoint3& a_old) noexcept
	{
		return {
			NormalizeAngle(a_current.x - a_old.x),
			NormalizeAngle(a_current.y - a_old.y),
			NormalizeAngle(a_current.z - a_old.z)
		};
	}

	inline float Lerp(float a, float b, float t) noexcept
	{
		return a + t * (b - a);
	}

	inline float InverseLerp(float a, float b, float v) noexcept
	{
		return (std::abs(b - a) < 1e-6f) ? 0.0f : std::clamp((v - a) / (b - a), 0.0f, 1.0f);
	}

	inline float SmoothStep01(float x) noexcept
	{
		x = std::clamp(x, 0.0f, 1.0f);
		return x * x * (3.0f - 2.0f * x);
	}

	// Perlin's "smootherstep" — zero 1st AND 2nd derivative at both endpoints (SmoothStep01 only
	// zeroes the 1st derivative; its curvature still jumps from 0 to a peak right at x=0/x=1). Use
	// this instead of SmoothStep01 when the eased segment is stitched onto a flat plateau/hold on
	// either side — matching curvature there is what actually reads as a rounded corner instead of
	// a sharp one; matching velocity alone (SmoothStep01) still leaves a visible kink.
	inline float SmootherStep01(float x) noexcept
	{
		x = std::clamp(x, 0.0f, 1.0f);
		return x * x * x * (x * (x * 6.0f - 15.0f) + 10.0f);
	}

	// Linear falloff: result = max(floor, 1.0f - frac * x). "frac" is the fraction of the base
	// value lost at x=1 (reference speed/weight/etc). Deliberately linear (not a hyperbolic
	// divisor curve) so a config value maps directly and intuitively to "how much is lost at
	// the reference point" — a straight line, not an opaque asymptotic curve.
	inline float LinearPenaltyKMult(float x, float a_penaltyFracAtX1, float a_floor = 0.10f) noexcept
	{
		return (std::max)(a_floor, 1.0f - a_penaltyFracAtX1 * x);
	}

	// Orbits a camera around a world-space pivot so that a rotation delta R — expressed in
	// CAMERA-LOCAL axes, i.e. the small-angle "as if the camera were at identity orientation"
	// convention GetCameraRotationMatrix/InertiaUpdate's springs use throughout this codebase —
	// makes a fixed world point at `pivot` (e.g. the real, unmoved Weapon node) render as
	// spinning about ITSELF rather than arcing/translating across the screen. Degenerates to
	// camera-pivot behavior (position unchanged) when pivot == camPos.
	//
	// R must be CONJUGATED through the camera's current world orientation before it's valid to
	// apply to world-space quantities (the pivot displacement, the camera's own rotation) —
	// applying R directly (naive left-multiply) is heading-dependent, since R's axes are only
	// meaningful relative to the camera's current facing, not fixed world axes.
	//
	// DERIVATION (proven, not empirical): let Rw be the TRUE world-space rotation such that a
	// rigid body fixed at `pivot` with real world orientation L (local-to-world) would, if it
	// genuinely rotated by Rw about its own origin, have world points P -> pivot + Rw*(P - pivot).
	// We want the OLD camera looking at that fictional rotated body to produce the same image as
	// the NEW camera looking at the real, unmoved body. Matching the linear (rotation) and
	// constant (translation) parts of that equality, using engine-convention camRot (world->local
	// via MatVecMul(camRot, v)) and L = camRot^T, gives:
	//   camRot_new = camRot_old * Rw                          (Rw on the RIGHT, local-frame apply)
	//   camPos_new = pivot + Rw^T * (camPos_old - pivot)
	// rotDelta (the actual parameter here) is Rw expressed in CAMERA-LOCAL axes (the small-angle
	// "as if the camera were at identity orientation" convention used throughout this codebase),
	// so Rw itself = camRot_old^T * rotDelta * camRot_old (conjugating a local delta into world
	// space). Substituting into camRot_new above collapses the conjugation and simplifies to
	// exactly camRot_new = MatMul(rotDelta, camRot_old) — a LEFT-multiply with NO transpose. This
	// matches the empirically-validated lag direction, so the rotation term below is correct as
	// written. Substituting the SAME Rw into camPos_new does NOT similarly cancel — it requires
	// MatTranspose(rotDelta), not rotDelta, in the "apply in local frame" step. These two terms
	// needing DIFFERENT transposition is not a bug: do not "simplify" them to match each other
	// without redoing this derivation. Using rotDelta untransposed in BOTH terms was tried and
	// empirically collapsed the orbit into a plain in-place rotation (no visible pivot
	// displacement) — the mismatched position term was canceling the intended displacement rather
	// than producing it.
	//
	// IMPORTANT: `camRot` here is the ENGINE-PROVIDED world.rotate field (e.g.
	// (*s_ptr_1stPersonCamera)->world.rotate), which — per this codebase's own established usage
	// (CameraHooks::GetRenderRotationFromNode is applied directly, with NO transpose, to convert a
	// WORLD vector into LOCAL/screen space: relScreenGame = VecMatMul(fireRelWorld,
	// MatTranspose(fireCamRender)) == MatVecMul(fireCamRender, fireRelWorld)) — maps WORLD -> LOCAL
	// when used directly via MatVecMul(camRot, v). That is the OPPOSITE convention from a
	// self-built matrix like TriggerFlinch's camRot (GetCameraRotationMatrix output used as
	// local-to-world). Do not swap camRot/MatTranspose(camRot) below without re-checking this.
	inline void OrbitAroundPivot(const RE::NiPoint3& camPos, const RE::NiMatrix3& camRot,
		const RE::NiMatrix3& rotDelta, const RE::NiPoint3& pivot,
		RE::NiPoint3& outCamPos, RE::NiMatrix3& outCamRot) noexcept
	{
		outCamRot = MatMul(rotDelta, camRot);

		const RE::NiPoint3 rel = { camPos.x - pivot.x, camPos.y - pivot.y, camPos.z - pivot.z };
		const RE::NiPoint3 relLocal        = MatVecMul(camRot, rel);    // world -> local (engine convention)
		const RE::NiPoint3 rotatedRelLocal = MatVecMul(MatTranspose(rotDelta), relLocal);
		const RE::NiPoint3 rotatedRelWorld = MatVecMul(MatTranspose(camRot), rotatedRelLocal); // local -> world
		outCamPos = { pivot.x + rotatedRelWorld.x, pivot.y + rotatedRelWorld.y, pivot.z + rotatedRelWorld.z };
	}
}

namespace RE
{
	inline NiPoint3 operator+(const NiPoint3& a, const NiPoint3& b) noexcept { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
	inline NiPoint3 operator-(const NiPoint3& a, const NiPoint3& b) noexcept { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
	inline NiPoint3 operator*(const NiPoint3& a, float b) noexcept { return { a.x * b, a.y * b, a.z * b }; }
}
