#ifdef GUNSAREHEAVY_OVERLAY

#include "pch.h"
#include "DebugOverlay.h"
#include "FireDeviationHook.h"
#include "InertiaUpdate.h"
#include "CameraHooks.h"
#include "MathUtils.h"
#include "ProximityLower.h"
#include "SprintSpeedModulation.h"
#include "FatigueOscillator.h"
#include "InstabilityLayer.h"
#include "FatigueSystem.h"
#include "LimbPainOverride.h"
#include "VignetteOverlay.h"
#include "SharedTuning.h"
#include "JumpImpulse.h"
#include "ProcRecoil.h"
#include "AdrenalineJitter.h"
#include "WetShiver.h"
#include "CrouchLower.h"
#include "CQBAiming.h"
#include "WaterRaise.h"
#include "PitchLeveling.h"
#include "LeanPositioning.h"
#include "LookInertia.h"
#include "RelaxedLower.h"
#include "SpeedLower.h"
#include "StrafeRoll.h"
#include "SprintTransition.h"
#include "ReloadADSHold.h"
#include "InputBlockHooks.h"
#include "AnimEventHook.h"
#include "WeaponDrift.h"
#include "ClipSpeed.h"
#include "ProximityBrace.h"
#include "Flinch.h"
#include "WeightScaling.h"
#include "AttachmentScaling.h"
#include "MovementScaling.h"
#include "SpecialScaling.h"
#include "ViewmodelDoFShader.h"
#include "FovSmoothing.h"
#include "TransitionTuning.h"
#include "MathUtils.h"

#include <d3d11.h>
#include <wrl/client.h>
#include <windowsx.h>
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "imgui_impl_win32.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

namespace
{
    // ── State ────────────────────────────────────────────────────────────────
    static bool s_visible     = false;
    static bool s_initialized = false;

    static Microsoft::WRL::ComPtr<IDXGISwapChain>      s_swapChain;
    static Microsoft::WRL::ComPtr<ID3D11Device>        s_device;
    static Microsoft::WRL::ComPtr<ID3D11DeviceContext> s_context;
    static HWND   s_hwnd         = nullptr;
    static WNDPROC s_origWndProc = nullptr;

    using FnCreateDeviceAndSwapChain = HRESULT(__stdcall*)(
        IDXGIAdapter*, D3D_DRIVER_TYPE, HMODULE, UINT,
        const D3D_FEATURE_LEVEL*, UINT, UINT,
        const DXGI_SWAP_CHAIN_DESC*,
        IDXGISwapChain**, ID3D11Device**,
        D3D_FEATURE_LEVEL*, ID3D11DeviceContext**);

    using FnPresent = HRESULT(__stdcall*)(IDXGISwapChain*, UINT, UINT);

    static FnCreateDeviceAndSwapChain s_origCreate  = nullptr;
    static FnPresent                  s_origPresent = nullptr;

    // ── Helpers ──────────────────────────────────────────────────────────────

    static float ToDeg(float rad) noexcept { return rad * (MathUtils::RAD_TO_DEG); }

    // Azimuth and elevation of a world-space vector (Bethesda convention: Y forward, Z up).
    static void WorldVecToAngles(float dx, float dy, float dz, float& outAzDeg, float& outElDeg)
    {
        const float horiz = std::sqrt(dx * dx + dy * dy);
        outAzDeg = ToDeg(std::atan2(dx, dy));
        outElDeg = ToDeg(std::atan2(-dz, horiz));
    }

    // Projects a world-space point to screen pixels; false if behind the camera.
    static bool WorldToScreen(
        const RE::NiPoint3& worldPos,
        const RE::NiPoint3& camPos,
        float fwdX, float fwdY, float fwdZ,   // camera forward (normalized)
        float rightX, float rightY, float rightZ, // camera right (rightZ nonzero once the camera rolls)
        float upX, float upY, float upZ,       // camera up
        float fovYRad,
        float screenW, float screenH,
        ImVec2& outPx)
    {
        const float dx = worldPos.x - camPos.x;
        const float dy = worldPos.y - camPos.y;
        const float dz = worldPos.z - camPos.z;

        const float depth  = fwdX*dx   + fwdY*dy   + fwdZ*dz;
        const float rightC = rightX*dx + rightY*dy + rightZ*dz;
        const float upC    = upX*dx    + upY*dy    + upZ*dz;

        if (depth <= 0.f) return false;

        const float aspect      = screenW / screenH;
        const float tanHalfFovY = std::tan(fovYRad * 0.5f);

        const float ndcX =  rightC / (depth * aspect * tanHalfFovY);
        const float ndcY = -upC    / (depth * tanHalfFovY);          // screen Y is down

        outPx.x = (ndcX + 1.f) * 0.5f * screenW;
        outPx.y = (ndcY + 1.f) * 0.5f * screenH;
        return true;
    }

    // ── WndProc subclass ─────────────────────────────────────────────────────
    LRESULT WINAPI HookedWndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
    {
        if (msg == WM_KEYDOWN && (lParam & 0x40000000) == 0 && wParam == VK_HOME) {
            s_visible = !s_visible;
        }

        if (s_visible) {
            ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam);
        }

        return CallWindowProcA(s_origWndProc, hWnd, msg, wParam, lParam);
    }

    static float s_worldFovDeg = 60.f;  // manual override; only used if the live camera FOV can't be read yet
    static bool  s_drawReticle  = true;
    static bool  s_drawOverhead = true;
    static bool  s_drawProximityRaycast = true;
    static bool  s_drawFlinchOverlays = true;
    static bool  s_drawShelterVolumes = true;

    // Live vertical FOV (tracks ADS/scope zoom); falls back to the manual slider if unresolved.
    static float GetEffectiveWorldFovDeg()
    {
        const float liveFovRad = CameraHooks::GetCurrentVerticalFovRad();
        if (liveFovRad > 0.001f) return ToDeg(liveFovRad);
        return s_worldFovDeg;
    }

    // White circle = barrel world position. Orange dot = current bullet direction at barrel
    // depth (overlaps white when tracking is perfect). Green dot = zero-deviation reference.
    void DrawDeviationReticle()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cam    = RE::PlayerCamera::GetSingleton();
        if (!player || !cam || !cam->cameraRoot) return;

        const RE::NiPoint3 muzOff = CameraHooks::GetMuzzleCamRelRenderPos();
        if (muzOff.x == FLT_MAX) return;

        // Must project against the actual rendered camera basis (not an idealized yaw/pitch-only
        // camera) since muzOff already bakes in every rotation the mod applies to it.
        RE::NiPoint3 camPos, fwd, right, up;
        CameraHooks::GetRenderCameraTransform(camPos, fwd, right, up);
        if (MathUtils::LenSq(fwd) < 1e-6f) return; // no Camera bone resolved yet

        const float fwdX = fwd.x, fwdY = fwd.y, fwdZ = fwd.z;
        const float rightX = right.x, rightY = right.y, rightZ = right.z;
        const float upX = up.x, upY = up.y, upZ = up.z;

        const float fovRad = GetEffectiveWorldFovDeg() * (MathUtils::DEG_TO_RAD);

        const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const float  sw = displaySize.x, sh = displaySize.y;
        ImDrawList*  dl = ImGui::GetForegroundDrawList();

        const RE::NiPoint3 barrelPos{
            camPos.x + muzOff.x,
            camPos.y + muzOff.y,
            camPos.z + muzOff.z,
        };

        ImVec2 barrelPx;
        if (!WorldToScreen(barrelPos, camPos, fwdX, fwdY, fwdZ, rightX, rightY, rightZ, upX, upY, upZ, fovRad, sw, sh, barrelPx))
            return;

        const float barrelDepth = fwdX*muzOff.x + fwdY*muzOff.y + fwdZ*muzOff.z;
        if (barrelDepth < 12.f) return; // near-camera perspective blowup; overhead diagram covers this case

        auto RayToBarrelDepth = [&](float dx, float dy, float dz, ImVec2& outPx) -> bool {
            const float depthComp = fwdX*dx + fwdY*dy + fwdZ*dz;
            if (depthComp < 0.001f) return false;
            const float t = barrelDepth / depthComp;
            const RE::NiPoint3 hitPos{ camPos.x + dx*t, camPos.y + dy*t, camPos.z + dz*t };
            return WorldToScreen(hitPos, camPos, fwdX, fwdY, fwdZ, rightX, rightY, rightZ, upX, upY, upZ, fovRad, sw, sh, outPx);
        };

        // Green dot: straight-forward shot at barrel depth (always near screen center).
        {
            ImVec2 fwdPx;
            if (RayToBarrelDepth(fwdX, fwdY, fwdZ, fwdPx))
                dl->AddCircleFilled(fwdPx, 4.f, IM_COL32(80, 220, 80, 180));
        }

        // Orange dot: applies deviationRotate directly to the render camera's own local axes
        // (node frame X=Fwd/Y=Up/Z=Right) rather than composing onto player->data.angle and
        // reprojecting — keeps it consistent with the render-relative white/green dots in
        // Bodycam mode too, where the render camera diverges from data.angle. Display-only; does
        // not affect FireDeviationHook's real ballistics.
        {
            RE::NiMatrix3 deviationRotate;
            InertiaUpdate::GetTotalDeviationMatrix(deviationRotate);
            const RE::NiPoint3 devLocal = MathUtils::MatVecMul(deviationRotate, RE::NiPoint3{ 1.f, 0.f, 0.f });
            const float bDirX = devLocal.x * fwdX + devLocal.y * upX + devLocal.z * rightX;
            const float bDirY = devLocal.x * fwdY + devLocal.y * upY + devLocal.z * rightY;
            const float bDirZ = devLocal.x * fwdZ + devLocal.y * upZ + devLocal.z * rightZ;
            ImVec2 aimPx;
            if (RayToBarrelDepth(bDirX, bDirY, bDirZ, aimPx))
                dl->AddCircleFilled(aimPx, 5.f, IM_COL32(255, 160, 0, 220));
        }

        // White circle: barrel position — drawn last so it sits on top.
        dl->AddCircle(barrelPx, 6.f, IM_COL32(255, 255, 255, 220), 12, 2.f);
    }

    void DrawProximityRaycastOverlay()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cam    = RE::PlayerCamera::GetSingleton();
        if (!player || !cam || !cam->cameraRoot) return;

        const auto pd = ProximityLower::GetDebugData();

        const float az    = player->data.angle.z;
        const float ax    = player->data.angle.x;
        const float cosAx = std::cos(ax);
        const float sinAx = std::sin(ax);
        const float fwdX  =  std::sin(az) * cosAx;
        const float fwdY  =  std::cos(az) * cosAx;
        const float fwdZ  = -sinAx;
        const float rightX =  std::cos(az);
        const float rightY = -std::sin(az);
        const float upX   =  std::sin(az) * sinAx;
        const float upY   =  std::cos(az) * sinAx;
        const float upZ   =  cosAx;

        const RE::NiPoint3 camPos = cam->cameraRoot->world.translate;
        const float fovRad = GetEffectiveWorldFovDeg() * (MathUtils::DEG_TO_RAD);

        const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const float  sw = displaySize.x, sh = displaySize.y;
        ImDrawList*  dl = ImGui::GetForegroundDrawList();

        // Choose color and label based on hit type
        ImU32 color = IM_COL32(150, 150, 150, 150); // default no hit
        const char* label = "Raycast: No Hit (Max 250u)";
        char labelBuf[128];

        bool hasHit = pd.ray.hasHit || pd.npcFound;
        float hitDist = pd.npcFound ? pd.npcDistance : pd.ray.hitDist;

        // Compute end point in world space
        RE::NiPoint3 endPos;
        if (hasHit) {
            endPos.x = pd.ray.rayOrigin.x + pd.ray.dirX * hitDist;
            endPos.y = pd.ray.rayOrigin.y + pd.ray.dirY * hitDist;
            endPos.z = pd.ray.rayOrigin.z + pd.ray.dirZ * hitDist;
        } else {
            endPos.x = pd.ray.rayOrigin.x + pd.ray.dirX * pd.ray.kMaxDist;
            endPos.y = pd.ray.rayOrigin.y + pd.ray.dirY * pd.ray.kMaxDist;
            endPos.z = pd.ray.rayOrigin.z + pd.ray.dirZ * pd.ray.kMaxDist;
        }

        ImVec2 hitPx;
        bool onScreen = WorldToScreen(endPos, camPos, fwdX, fwdY, fwdZ, rightX, rightY, 0.f, upX, upY, upZ, fovRad, sw, sh, hitPx);
        if (!onScreen) return;

        if (pd.npcFound) {
            if (pd.npcIsFriendly) {
                color = IM_COL32(0, 180, 255, 255); // Friendly: Cyan/Blue
                std::snprintf(labelBuf, sizeof(labelBuf), "Raycast Hit NPC: Friendly (Dist: %.1fu)", pd.npcDistance);
            } else {
                color = IM_COL32(50, 220, 50, 255); // Neutral: Green
                std::snprintf(labelBuf, sizeof(labelBuf), "Raycast Hit NPC: Neutral (Dist: %.1fu)", pd.npcDistance);
            }
            label = labelBuf;
        } else if (pd.ray.hasHit) {
            color = IM_COL32(255, 80, 80, 255); // Environment: Red
            std::snprintf(labelBuf, sizeof(labelBuf), "Raycast Hit Env (Dist: %.1fu)", pd.ray.hitDist);
            label = labelBuf;
        }

        // Draw reticle circle
        dl->AddCircle(hitPx, 8.f, color, 16, 2.f);
        dl->AddCircleFilled(hitPx, 2.f, color);

        // Draw text label
        dl->AddText(ImVec2(hitPx.x + 15.f, hitPx.y - 6.f), color, label);
    }

    void DrawFlinchOverlays()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cam    = RE::PlayerCamera::GetSingleton();
        if (!player || !cam || !cam->cameraRoot) return;

        const auto fd = Flinch::GetDebugData();

        const float az    = player->data.angle.z;
        const float ax    = player->data.angle.x;
        const float cosAx = std::cos(ax);
        const float sinAx = std::sin(ax);
        const float fwdX  =  std::sin(az) * cosAx;
        const float fwdY  =  std::cos(az) * cosAx;
        const float fwdZ  = -sinAx;
        const float rightX =  std::cos(az);
        const float rightY = -std::sin(az);
        const float rightZ = 0.f; 
        const float upX   =  std::sin(az) * sinAx;
        const float upY   =  std::cos(az) * sinAx;
        const float upZ   =  cosAx;

        const RE::NiPoint3 camPos = cam->cameraRoot->world.translate;
        const float fovRad = GetEffectiveWorldFovDeg() * (MathUtils::DEG_TO_RAD);

        const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
        const float  sw = displaySize.x, sh = displaySize.y;
        ImDrawList*  dl = ImGui::GetForegroundDrawList();

        // 1. Draw active projectiles
        for (const auto& proj : fd.projectiles) {
            ImVec2 projPx;
            if (WorldToScreen(proj.pos, camPos, fwdX, fwdY, fwdZ, rightX, rightY, rightZ, upX, upY, upZ, fovRad, sw, sh, projPx)) {
                ImU32 color = IM_COL32(150, 150, 150, 150); // Gray out of range
                const char* typeName = "Proj";
                
                if (proj.isGrenade) {
                    color = IM_COL32(255, 140, 0, 255); // Orange
                    typeName = "Grenade";
                } else if (proj.isBeam) {
                    color = proj.inRange ? IM_COL32(0, 255, 255, 255) : IM_COL32(100, 200, 200, 150); // Cyan for beam
                    typeName = "Beam";
                } else { // Missile
                    color = proj.inRange ? IM_COL32(255, 50, 50, 255) : IM_COL32(150, 150, 150, 150); // Red if in range
                    typeName = "Missile";
                }

                // Draw target reticle crosshair
                dl->AddCircle(projPx, 6.f, color, 12, 1.5f);
                dl->AddLine(ImVec2(projPx.x - 10.f, projPx.y), ImVec2(projPx.x + 10.f, projPx.y), color, 1.0f);
                dl->AddLine(ImVec2(projPx.x, projPx.y - 10.f), ImVec2(projPx.x, projPx.y + 10.f), color, 1.0f);

                char buf[64];
                if (!proj.isBeam) {
                    std::snprintf(buf, sizeof(buf), "%s (%.1fu, %.0f u/s)", typeName, proj.distanceToPlayer, proj.speed);
                } else {
                    std::snprintf(buf, sizeof(buf), "%s (%.1fu)", typeName, proj.distanceToPlayer);
                }
                dl->AddText(ImVec2(projPx.x + 12.f, projPx.y - 6.f), color, buf);
            }
        }

        // 2. Draw active explosions (concentric blast spheres)
        for (const auto& expl : fd.explosions) {
            ImVec2 centerPx;
            if (WorldToScreen(expl.pos, camPos, fwdX, fwdY, fwdZ, rightX, rightY, rightZ, upX, upY, upZ, fovRad, sw, sh, centerPx)) {
                auto DrawClippedCircle = [&](float worldRadius, ImU32 color, float thickness) {
                    constexpr int numSegments = 32;
                    ImVec2 lastPx;
                    bool lastValid = false;

                    for (int i = 0; i <= numSegments; ++i) {
                        float theta = (i % numSegments) * (2.f * MathUtils::PI / numSegments);
                        RE::NiPoint3 worldPt = expl.pos;
                        worldPt.x += (rightX * std::cos(theta) + upX * std::sin(theta)) * worldRadius;
                        worldPt.y += (rightY * std::cos(theta) + upY * std::sin(theta)) * worldRadius;
                        worldPt.z += (rightZ * std::cos(theta) + upZ * std::sin(theta)) * worldRadius;

                        // Terrain occlusion check: clip point if below ground level
                        if (worldPt.z < expl.groundZ) {
                            lastValid = false;
                            continue;
                        }

                        ImVec2 curPx;
                        if (WorldToScreen(worldPt, camPos, fwdX, fwdY, fwdZ, rightX, rightY, rightZ, upX, upY, upZ, fovRad, sw, sh, curPx)) {
                            if (lastValid && i > 0) {
                                dl->AddLine(lastPx, curPx, color, thickness);
                            }
                            lastPx = curPx;
                            lastValid = true;
                        } else {
                            lastValid = false;
                        }
                    }
                };

                // Regular Blast Radius: Solid red circle
                if (expl.radius > 1.f) {
                    DrawClippedCircle(expl.radius, IM_COL32(255, 50, 50, 200), 2.f);
                }
                
                // Multiplied Flinch Radius: Solid silver circle
                if (expl.maxDist > 1.f) {
                    DrawClippedCircle(expl.maxDist, IM_COL32(200, 200, 200, 180), 1.f);
                }

                // Min Radius (1600u): Solid yellow circle
                DrawClippedCircle(1600.f, IM_COL32(255, 220, 0, 150), 1.f);

                // Explosion center dot
                dl->AddCircleFilled(centerPx, 4.f, IM_COL32(255, 255, 0, 255));

                char buf[128];
                std::snprintf(buf, sizeof(buf), "Explosion (Force: %.0f | Dist: %.0fu | Cover: %.1f%%)",
                    expl.force, expl.distanceToPlayer, (1.f - expl.occlusion) * 100.f);
                dl->AddText(ImVec2(centerPx.x + 10.f, centerPx.y - 6.f), IM_COL32(255, 220, 0, 255), buf);
            }
        }
    }

    // ── WetShiver fake-interior (acoustic-space) volumes ──────────────────────
    // Draws the actual trigger volume WetShiver tests for shelter, as a pink wireframe (hot pink
    // when the player is inside it). Box = 12 edges of the oriented box; sphere = 3 world-axis rings.
    void DrawWetShiverVolumes()
    {
        const auto& vols = WetShiver::GetShelterVolumes();
        if (vols.empty()) return;

        auto* player = RE::PlayerCharacter::GetSingleton();
        auto* cam    = RE::PlayerCamera::GetSingleton();
        if (!player || !cam || !cam->cameraRoot) return;

        const float az = player->data.angle.z;
        const float ax = player->data.angle.x;
        const float cosAx = std::cos(ax), sinAx = std::sin(ax);
        const float fwdX =  std::sin(az) * cosAx, fwdY = std::cos(az) * cosAx, fwdZ = -sinAx;
        const float rightX = std::cos(az), rightY = -std::sin(az), rightZ = 0.f;
        const float upX = std::sin(az) * sinAx, upY = std::cos(az) * sinAx, upZ = cosAx;

        const RE::NiPoint3 camPos = cam->cameraRoot->world.translate;
        const float fovRad = GetEffectiveWorldFovDeg() * (MathUtils::DEG_TO_RAD);
        const ImVec2 ds = ImGui::GetIO().DisplaySize;
        const float  sw = ds.x, sh = ds.y;
        ImDrawList*  dl = ImGui::GetForegroundDrawList();

        auto project = [&](const RE::NiPoint3& w, ImVec2& out) -> bool {
            return WorldToScreen(w, camPos, fwdX, fwdY, fwdZ, rightX, rightY, rightZ, upX, upY, upZ, fovRad, sw, sh, out);
        };

        for (const auto& v : vols) {
            const ImU32 color = v.inside ? IM_COL32(255, 105, 180, 255)   // hot pink — inside
                                         : IM_COL32(255, 105, 180, 130);  // dim pink — outside

            if (v.type == 2) {
                // Sphere: three world-axis rings at the containment radius.
                const float r = v.rx * v.scale;
                auto drawRing = [&](int axis) {
                    constexpr int N = 32;
                    ImVec2 last{}; bool lastOk = false;
                    for (int i = 0; i <= N; ++i) {
                        const float t = (i % N) * (2.f * MathUtils::PI / N);
                        const float c = std::cos(t) * r, s = std::sin(t) * r;
                        RE::NiPoint3 w = v.center;
                        if      (axis == 0) { w.x += c; w.y += s; }  // XY
                        else if (axis == 1) { w.y += c; w.z += s; }  // YZ
                        else                { w.x += c; w.z += s; }  // XZ
                        ImVec2 px; const bool ok = project(w, px);
                        if (ok && lastOk) dl->AddLine(last, px, color, 1.5f);
                        last = px; lastOk = ok;
                    }
                };
                drawRing(0); drawRing(1); drawRing(2);
            } else {
                // Oriented box: worldCorner = center + scale * (rotate * (±rx, ±ry, ±rz)).
                RE::NiPoint3 corners[8];
                int idx = 0;
                for (int sx = -1; sx <= 1; sx += 2)
                for (int sy = -1; sy <= 1; sy += 2)
                for (int sz = -1; sz <= 1; sz += 2) {
                    const RE::NiPoint3 localCorner{ sx * v.rx, sy * v.ry, sz * v.rz };
                    // world.rotate is WORLD->LOCAL via MatVecMul, so local->world uses the transpose.
                    const RE::NiPoint3 wr = MathUtils::MatVecMul(MathUtils::MatTranspose(v.rotate), localCorner);
                    corners[idx++] = { v.center.x + wr.x * v.scale,
                                       v.center.y + wr.y * v.scale,
                                       v.center.z + wr.z * v.scale };
                }
                // Corner index bits: bit2=sx, bit1=sy, bit0=sz. Edges connect corners differing in one bit.
                static const int edges[12][2] = {
                    {0,1},{0,2},{0,4},{1,3},{1,5},{2,3},{2,6},{3,7},{4,5},{4,6},{5,7},{6,7}
                };
                ImVec2 px[8];
                bool   ok[8];
                for (int i = 0; i < 8; ++i) ok[i] = project(corners[i], px[i]);
                for (const auto& e : edges) {
                    if (ok[e[0]] && ok[e[1]]) dl->AddLine(px[e[0]], px[e[1]], color, 1.5f);
                }
            }
        }
    }

    // ── Overhead (top-down) barrel-origin diagram ─────────────────────────────
    void DrawOverheadDiagram()
    {
        auto* player = RE::PlayerCharacter::GetSingleton();
        if (!player) return;

        const RE::NiPoint3 muzOff = CameraHooks::GetMuzzleCamRelRenderPos();
        const bool hasMuz = muzOff.x != FLT_MAX;

        const float az = player->data.angle.z;
        const float ax = player->data.angle.x;
        const float cosAx = std::cos(ax), sinAx = std::sin(ax);
        const float fwdX =  std::sin(az) * cosAx, fwdY = std::cos(az) * cosAx, fwdZ = -sinAx;
        const float rightX = std::cos(az), rightY = -std::sin(az);
        const float upX = std::sin(az) * sinAx, upY = std::cos(az) * sinAx, upZ = cosAx;

        const float depth   = hasMuz ? (fwdX*muzOff.x + fwdY*muzOff.y + fwdZ*muzOff.z) : 0.f;
        const float lateral = hasMuz ? (rightX*muzOff.x + rightY*muzOff.y)             : 0.f;
        const float height  = hasMuz ? (upX*muzOff.x + upY*muzOff.y + upZ*muzOff.z)    : 0.f;

        const float  boxW = 150.f, boxH = 150.f;
        ImVec2 tl = ImGui::GetCursorScreenPos();
        ImVec2 br = { tl.x + boxW, tl.y + boxH };
        ImDrawList* dl = ImGui::GetWindowDrawList();

        dl->AddRectFilled(tl, br, IM_COL32(20, 20, 20, 255));
        dl->AddRect(tl, br, IM_COL32(100, 100, 100, 255));

        const ImVec2 camPx = { (tl.x + br.x) * 0.5f, br.y - 15.f };
        const float  range = 120.f;
        const float  scale = (boxH - 30.f) / range;

        dl->AddLine(camPx, { camPx.x, tl.y + 8.f }, IM_COL32(90, 90, 90, 200));
        for (float r = 30.f; r <= range; r += 30.f) {
            const float y = camPx.y - r * scale;
            dl->AddLine({ tl.x + 4.f, y }, { br.x - 4.f, y }, IM_COL32(60, 60, 60, 150));
        }
        dl->AddCircleFilled(camPx, 4.f, IM_COL32(120, 180, 255, 255));

        if (hasMuz) {
            ImVec2 p = { camPx.x + lateral * scale, camPx.y - depth * scale };
            p.x = std::clamp(p.x, tl.x + 2.f, br.x - 2.f);
            p.y = std::clamp(p.y, tl.y + 2.f, br.y - 2.f);
            dl->AddLine(camPx, p, IM_COL32(255, 160, 0, 120));
            dl->AddCircleFilled(p, 5.f, IM_COL32(255, 160, 0, 255));
        }

        dl->AddText({ tl.x + 5.f, tl.y + 3.f }, IM_COL32(255, 255, 255, 220), "Overhead: barrel origin");
        char buf[96];
        std::snprintf(buf, sizeof(buf), "depth %.1f  lat %.1f  up %.1f", depth, lateral, height);
        dl->AddText({ tl.x + 5.f, br.y - 16.f }, IM_COL32(255, 200, 120, 230), buf);

        ImGui::Dummy(ImVec2(boxW, boxH));
    }

    // ── Draw ─────────────────────────────────────────────────────────────────
    void DrawOverlay()
    {
        if (!s_visible)
            return;

        if (s_drawReticle) {
            DrawDeviationReticle();
        }

        if (s_drawProximityRaycast) {
            DrawProximityRaycastOverlay();
        }

        if (s_drawFlinchOverlays) {
            DrawFlinchOverlays();
        }

        if (s_drawShelterVolumes) {
            DrawWetShiverVolumes();
        }

        ImGui::SetNextWindowSize(ImVec2(480, 560), ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
        ImGui::Begin("GunsAreHeavy Debugger", &s_visible,
            ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings);

        ImGui::TextDisabled("Press HOME to toggle debug overlay");
        ImGui::Separator();

        // ── General Live Stats ───────────────────────────────────────────────
        auto* cam = RE::PlayerCamera::GetSingleton();
        auto* player = RE::PlayerCharacter::GetSingleton();
        const RE::NiPoint3 camPos = (cam && cam->cameraRoot)
            ? cam->cameraRoot->world.translate
            : RE::NiPoint3{ 0, 0, 0 };

        ImGui::Text("Camera Pos:     (%.1f, %.1f, %.1f)", camPos.x, camPos.y, camPos.z);

        if (player) {
            const float az = player->data.angle.z;
            const float ax = player->data.angle.x;
            ImGui::Text("Player Aim:     az %.3f (%.1f°) | el %.3f (%.1f°)",
                az, ToDeg(az), ax, ToDeg(ax));
        }

        RE::NiPoint3 procTrans;
        RE::NiMatrix3 procRot;
        InertiaUpdate::GetProceduralTransform(procTrans, procRot);
        ImGui::Text("Proc Translate: (%.2f, %.2f, %.2f)", procTrans.x, procTrans.y, procTrans.z);

        ImGui::Separator();
        ImGui::Spacing();

        static int s_selectedSystemIndex = 0;
        const char* systems[] = {
            "Adrenaline Jitter",
            "ADS Follower Gate",
            "Clip Speed",
            "CQB Aiming",
            "Crouch Lower",
            "Fatigue Oscillator",
            "Fatigue System",
            "Fire Deviation",
            "Flinch",
            "FOV Smoothing",
            "Inertia & Springs",
            "Instability Layer",
            "Jump Impulse",
            "Lean Positioning",
            "Look Inertia",
            "Movement Scaling",
            "Pitch Leveling",
            "Procedural Recoil",
            "Proximity Brace",
            "Proximity Lower",
            "Relaxed Lower",
            "Reload ADS Hold",
            "SPECIAL Scaling",
            "Speed Lower",
            "Sprint Modulation",
            "Sprint Transition",
            "Strafe Roll",
            "Viewmodel DoF Shader",
            "Water Raise",
            "Weapon Drift",
            "Weight Scaling",
            "Wet Shiver"
        };

        ImGui::Combo("Active System Debug", &s_selectedSystemIndex, systems, IM_ARRAYSIZE(systems), IM_ARRAYSIZE(systems));
        ImGui::Separator();
        ImGui::Spacing();

        if (s_selectedSystemIndex == 10) {
                const auto data = InertiaUpdate::GetDebugData();

                // Rolling history buffers
                static float adsTransX[128] = { 0.f }, adsTransY[128] = { 0.f }, adsTransZ[128] = { 0.f };
                static float adsRotR[128] = { 0.f }, adsRotP[128] = { 0.f }, adsRotY[128] = { 0.f };
                static float stanceTransX[128] = { 0.f }, stanceTransY[128] = { 0.f }, stanceTransZ[128] = { 0.f };
                static float stanceRotR[128] = { 0.f }, stanceRotP[128] = { 0.f }, stanceRotY[128] = { 0.f };
                static int historyIdx = 0;

                // Save to circular buffers
                adsTransX[historyIdx] = data.adsTrans.offset.x;
                adsTransY[historyIdx] = data.adsTrans.offset.y;
                adsTransZ[historyIdx] = data.adsTrans.offset.z;
                adsRotR[historyIdx]   = data.adsRot.offset.x;
                adsRotP[historyIdx]   = data.adsRot.offset.y;
                adsRotY[historyIdx]   = data.adsRot.offset.z;

                stanceTransX[historyIdx] = data.stanceTrans.offset.x;
                stanceTransY[historyIdx] = data.stanceTrans.offset.y;
                stanceTransZ[historyIdx] = data.stanceTrans.offset.z;
                stanceRotR[historyIdx]   = data.stanceRot.offset.x;
                stanceRotP[historyIdx]   = data.stanceRot.offset.y;
                stanceRotY[historyIdx]   = data.stanceRot.offset.z;

                historyIdx = (historyIdx + 1) % 128;

                auto DrawDeflectionBar = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                auto PlotSpringColumns = [&](const char* title, const float* bufX, const float* bufY, const float* bufZ, float limit) {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), title);
                    float tempX[128], tempY[128], tempZ[128];
                    for (int i = 0; i < 128; ++i) {
                        int idx = (historyIdx + i) % 128;
                        tempX[i] = bufX[idx];
                        tempY[i] = bufY[idx];
                        tempZ[i] = bufZ[idx];
                    }
                    ImGui::Columns(3, nullptr, false);
                    ImGui::PlotLines("##X", tempX, 128, 0, "X Offset", -limit, limit, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Y", tempY, 128, 0, "Y Offset", -limit, limit, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Z", tempZ, 128, 0, "Z Offset", -limit, limit, ImVec2(0, 35));
                    ImGui::Columns(1);
                };

                auto PlotSpringRotColumns = [&](const char* title, const float* bufR, const float* bufP, const float* bufY, float limitRad) {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), title);
                    float tempR[128], tempP[128], tempY[128];
                    const float radToDeg = MathUtils::RAD_TO_DEG;
                    float limitDeg = limitRad * radToDeg;
                    for (int i = 0; i < 128; ++i) {
                        int idx = (historyIdx + i) % 128;
                        tempR[i] = bufR[idx] * radToDeg;
                        tempP[i] = bufP[idx] * radToDeg;
                        tempY[i] = bufY[idx] * radToDeg;
                    }
                    ImGui::Columns(3, nullptr, false);
                    ImGui::PlotLines("##Roll", tempR, 128, 0, "Roll (Deg)", -limitDeg, limitDeg, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Pitch", tempP, 128, 0, "Pitch (Deg)", -limitDeg, limitDeg, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Yaw", tempY, 128, 0, "Yaw (Deg)", -limitDeg, limitDeg, ImVec2(0, 35));
                    ImGui::Columns(1);
                };

                // ── ADS Springs ──
                if (ImGui::CollapsingHeader("ADS Springs", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Text("Base Stiffness (K): %.1f | Damping (zeta): %.2f", data.adsTrans.stiffness, data.adsTrans.dampingMult);
                    ImGui::Text("Effective Stiffness (K): %.2f (Multiplier: %.3f)", data.adsTrans.stiffness * data.adsScale.kScale, data.adsScale.kScale);
                    ImGui::Text("  ↳ Scaling: Weight: %.2fx | Stat (Str): %.2fx | Fatigue: %.2fx | Arm: %.2fx",
                        data.adsScale.weightMult, data.adsScale.statMult, data.adsScale.fatigueMult, data.adsScale.condMult);
                    ImGui::Text("Trans Vel: (%.2f, %.2f, %.2f) | Rot Vel: (%.2f, %.2f, %.2f)",
                        data.adsTrans.velocity.x, data.adsTrans.velocity.y, data.adsTrans.velocity.z,
                        data.adsRot.velocity.x, data.adsRot.velocity.y, data.adsRot.velocity.z);
                    
                    ImGui::Spacing();
                    DrawDeflectionBar("Trans X (Horizontal)", data.adsTrans.offset.x, data.adsTrans.maxOffset);
                    DrawDeflectionBar("Trans Y (Forward)   ", data.adsTrans.offset.y, data.adsTrans.maxOffset);
                    DrawDeflectionBar("Trans Z (Vertical)  ", data.adsTrans.offset.z, data.adsTrans.maxOffset);
                    DrawDeflectionBar("Rot Roll (Tilt)     ", data.adsRot.offset.x, data.adsRot.maxOffset);
                    DrawDeflectionBar("Rot Pitch (Up/Down) ", data.adsRot.offset.y, data.adsRot.maxOffset);
                    DrawDeflectionBar("Rot Yaw (Left/Right)", data.adsRot.offset.z, data.adsRot.maxOffset);
                    
                    ImGui::Spacing();
                    PlotSpringColumns("Translation Spring Oscilloscope", adsTransX, adsTransY, adsTransZ, data.adsTrans.maxOffset);
                    PlotSpringRotColumns("Rotation Spring Oscilloscope", adsRotR, adsRotP, adsRotY, data.adsRot.maxOffset);
                }

                ImGui::Spacing();

                // ── Stance Springs ──
                if (ImGui::CollapsingHeader("Stance Springs", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::Text("Base Stiffness (K): %.1f | Damping (zeta): %.2f", data.stanceTrans.stiffness, data.stanceTrans.dampingMult);
                    ImGui::Text("Effective Stiffness (K): %.2f (Multiplier: %.3f)", data.stanceTrans.stiffness * data.stanceScale.kScale, data.stanceScale.kScale);
                    ImGui::Text("  ↳ Scaling: Weight: %.2fx | Stat (Agi): %.2fx | Fatigue: %.2fx | Leg: %.2fx | Move: %.2fx",
                        data.stanceScale.weightMult, data.stanceScale.statMult, data.stanceScale.fatigueMult, data.stanceScale.condMult, data.stanceScale.moveMult);
                    ImGui::Text("Trans Vel: (%.2f, %.2f, %.2f) | Rot Vel: (%.2f, %.2f, %.2f)",
                        data.stanceTrans.velocity.x, data.stanceTrans.velocity.y, data.stanceTrans.velocity.z,
                        data.stanceRot.velocity.x, data.stanceRot.velocity.y, data.stanceRot.velocity.z);
                    
                    ImGui::Spacing();
                    DrawDeflectionBar("Trans X (Horizontal)", data.stanceTrans.offset.x, data.stanceTrans.maxOffset);
                    DrawDeflectionBar("Trans Y (Forward)   ", data.stanceTrans.offset.y, data.stanceTrans.maxOffset);
                    DrawDeflectionBar("Trans Z (Vertical)  ", data.stanceTrans.offset.z, data.stanceTrans.maxOffset);
                    DrawDeflectionBar("Rot Roll (Tilt)     ", data.stanceRot.offset.x, data.stanceRot.maxOffset);
                    DrawDeflectionBar("Rot Pitch (Up/Down) ", data.stanceRot.offset.y, data.stanceRot.maxOffset);
                    DrawDeflectionBar("Rot Yaw (Left/Right)", data.stanceRot.offset.z, data.stanceRot.maxOffset);
                    
                    ImGui::Spacing();
                    PlotSpringColumns("Translation Spring Oscilloscope", stanceTransX, stanceTransY, stanceTransZ, data.stanceTrans.maxOffset);
                    PlotSpringRotColumns("Rotation Spring Oscilloscope", stanceRotR, stanceRotP, stanceRotY, data.stanceRot.maxOffset);
                }

            }

            // ── Jump Impulse ──────────────────────────────────────────────────
            if (s_selectedSystemIndex == 12) {
                ImGui::Checkbox("Jump Impulse Enabled", &JumpImpulse::kEnabled);
                ImGui::Separator();

                const auto jmp = JumpImpulse::GetDebugData();

                // Rolling history buffers
                static float jmpTransHistory[128] = { 0.f };
                static float jmpRotHistory[128] = { 0.f };
                static int jmpHistoryIdx = 0;

                // Save to circular buffers
                jmpTransHistory[jmpHistoryIdx] = jmp.transOffset;
                jmpRotHistory[jmpHistoryIdx]   = jmp.rotOffset;
                jmpHistoryIdx = (jmpHistoryIdx + 1) % 128;

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring State & Physics:");
                ImGui::Text("  Base Stiffness (K): %.1f", jmp.baseK);
                ImGui::Text("  Effective K:        %.2f", jmp.effectiveK);
                ImGui::Text("    Weight:          %.3fx", jmp.weightKMult);
                ImGui::Text("    Strength:        %.3fx", jmp.strKMult);
                ImGui::Text("    Arm Condition:   %.3fx", jmp.armCondKMult);
                ImGui::Text("    Movement:        %.3fx", jmp.moveKMult);
                ImGui::Text("    Fatigue:         %.3fx", jmp.fatigueKMult);
                ImGui::Text("    Power Armor:     %.3fx", jmp.powerArmorKMult);
                ImGui::Text("    Combat Pressure: %.3fx", jmp.combatPressureKMult);
                ImGui::Text("  Damping (C):        %.2f", jmp.effectiveC);
                ImGui::Text("  Impulse Mult:       %.3fx", jmp.impulseMult);
                ImGui::Text("    Weight:          %.3fx", jmp.weightImpulseMult);
                ImGui::Text("    Movement:        %.3fx", jmp.moveImpulseMult);
                ImGui::Text("    Fatigue:         %.3fx", jmp.fatigueImpulseMult);
                ImGui::Text("    Arm Condition:   %.3fx", jmp.armCondImpulseMult);
                ImGui::Text("    Strength:        %.3fx", jmp.strImpulseMult);
                ImGui::Text("    Power Armor:     %.3fx", jmp.powerArmorImpulseMult);
                ImGui::Text("    Combat Pressure: %.3fx", jmp.combatPressureImpulseMult);
                ImGui::Spacing();

                // Deflection Bars — scaled against the REAL live kMaxTransZ/kMaxRotRad (via
                // DebugData), not a hardcoded duplicate that can drift out of sync with the source.
                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                DrawDeflectionBarLocal("Translation Z Offset", jmp.transOffset, jmp.maxTransZ);
                DrawDeflectionBarLocal("Rotation Pitch Offset", jmp.rotOffset, jmp.maxRotRad);
                ImGui::Spacing();

                // Oscilloscope Plots
                float tempTrans[128], tempRot[128];
                for (int i = 0; i < 128; ++i) {
                    int idx = (jmpHistoryIdx + i) % 128;
                    tempTrans[i] = jmpTransHistory[idx];
                    tempRot[i]   = jmpRotHistory[idx] * (MathUtils::RAD_TO_DEG); // plot in degrees
                }

                const float jmpMaxRotDeg = jmp.maxRotRad * (MathUtils::RAD_TO_DEG);
                ImGui::Columns(2, nullptr, false);
                ImGui::PlotLines("##JmpTrans", tempTrans, 128, 0, "Trans Z (Units)", -jmp.maxTransZ, jmp.maxTransZ, ImVec2(0, 45));
                ImGui::NextColumn();
                ImGui::PlotLines("##JmpRot", tempRot, 128, 0, "Rot Pitch (Deg)", -jmpMaxRotDeg, jmpMaxRotDeg, ImVec2(0, 45));
                ImGui::Columns(1);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Camera Projections:");
                ImGui::Text("  World-Down Vector: (%.3f, %.3f, %.3f)", jmp.worldDownInScreen.x, jmp.worldDownInScreen.y, jmp.worldDownInScreen.z);
                ImGui::Text("  Pitch Scale (Z):   %.3f", jmp.pitchScale);
                ImGui::Text("  Applied Pitch:     %.4f r (%.2f°)", jmp.appliedPitch, jmp.appliedPitch * (MathUtils::RAD_TO_DEG));
                ImGui::Text("  Applied Translate: (%.2f, %.2f, %.2f)", jmp.appliedTrans.x, jmp.appliedTrans.y, jmp.appliedTrans.z);

            }

            // ── Procedural Recoil ──────────────────────────────────────────────
            if (s_selectedSystemIndex == 17) {
                ImGui::Checkbox("Procedural Recoil Enabled", &ProcRecoil::kEnabled);
                ImGui::Separator();

                const auto pr = ProcRecoil::GetDebugData();
                const auto inert = InertiaUpdate::GetDebugData();

                // Rolling history buffers for recoil spring
                static float recoilPitchHist[128] = { 0.f }, recoilYawHist[128] = { 0.f };
                static float recoilTransXHist[128] = { 0.f }, recoilTransZHist[128] = { 0.f };
                static int recoilHistoryIdx = 0;

                // Save to circular buffers
                recoilPitchHist[recoilHistoryIdx] = inert.recoilRot.offset.x;
                recoilYawHist[recoilHistoryIdx] = inert.recoilRot.offset.y;
                recoilTransXHist[recoilHistoryIdx] = inert.recoilTrans.offset.x;
                recoilTransZHist[recoilHistoryIdx] = inert.recoilTrans.offset.z;
                recoilHistoryIdx = (recoilHistoryIdx + 1) % 128;

                // ── Section 1: Recoil Spring Debug ──
                // NOTE: this spring no longer drives screen-space translation — its offset is read
                // directly as a rotation drive by InertiaUpdate::ComputeOrbitedRotationNoJitter
                // (×-0.015 to radians), using the same channel convention as kFlinch_Rot/
                // kExplosion_Rot: x=Pitch, y=Yaw, z=Roll (unused here). Values below are raw spring
                // units, not game-unit displacement.
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Recoil Spring Physics (kRecoil_Rot, x=Pitch/y=Yaw):");
                ImGui::Text("  Base Stiffness (K): %.1f | Damping (zeta): %.2f", inert.recoilRot.stiffness, inert.recoilRot.dampingMult);
                ImGui::Text("  Effective K Mult:  %.3fx", inert.recoilScale.kScale);
                ImGui::Text("    Weight:          %.3fx", inert.recoilScale.weightMult);
                ImGui::Text("    Strength:        %.3fx", inert.recoilScale.statMult);
                ImGui::Text("    Fatigue:         %.3fx", inert.recoilScale.fatigueMult);
                ImGui::Text("    Arm Condition:   %.3fx", inert.recoilScale.condMult);
                ImGui::Text("    Movement:        %.3fx", inert.recoilScale.moveMult);
                ImGui::Text("    Crouch:          %.3fx", inert.recoilScale.crouchMult);
                ImGui::Text("    Combat Pressure: %.3fx", inert.recoilScale.combatPressureMult);
                ImGui::Text("    Power Armor:     %.3fx", inert.recoilScale.paMult);
                ImGui::Text("  Spring Offset:     (Pitch %.3f, Yaw %.3f, Roll 0.00)", inert.recoilRot.offset.x, inert.recoilRot.offset.y);
                ImGui::Text("  Spring Velocity:   (Pitch %.2f, Yaw %.2f, Roll 0.00)", inert.recoilRot.velocity.x, inert.recoilRot.velocity.y);
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                DrawDeflectionBarLocal("Recoil Pitch (vertical kick)  ", inert.recoilRot.offset.x, inert.recoilRot.maxOffset);
                DrawDeflectionBarLocal("Recoil Yaw (horizontal kick)  ", inert.recoilRot.offset.y, inert.recoilRot.maxOffset);
                ImGui::Spacing();

                // Plot spring waveforms
                float tempPitch[128], tempYaw[128];
                for (int i = 0; i < 128; ++i) {
                    int idx = (recoilHistoryIdx + i) % 128;
                    tempPitch[i] = recoilPitchHist[idx];
                    tempYaw[i] = recoilYawHist[idx];
                }
                ImGui::Columns(2, nullptr, false);
                ImGui::PlotLines("##RecoilPitch", tempPitch, 128, 0, "Offset Pitch", -inert.recoilRot.maxOffset, inert.recoilRot.maxOffset, ImVec2(0, 40));
                ImGui::NextColumn();
                ImGui::PlotLines("##RecoilYaw", tempYaw, 128, 0, "Offset Yaw", -inert.recoilRot.maxOffset, inert.recoilRot.maxOffset, ImVec2(0, 40));
                ImGui::Columns(1);
                ImGui::Spacing();

                // Translation channel (kRecoil_Trans) — automatic fire only; stays at rest and
                // shows "N/A (semi-auto)" on semi-auto weapons since it's never fed an impulse.
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Recoil Spring Physics (kRecoil_Trans, screen-space, automatic-only):");
                ImGui::Text("  Stiffness (K):     %.1f | Damping (zeta): %.2f | Max: %.1fu", inert.recoilTrans.stiffness, inert.recoilTrans.dampingMult, inert.recoilTrans.maxOffset);
                if (pr.isAutomatic) {
                    ImGui::Text("  Spring Offset:     (%.3f, 0.00, %.3f)", inert.recoilTrans.offset.x, inert.recoilTrans.offset.z);
                    ImGui::Text("  Spring Velocity:   (%.2f, 0.00, %.2f)", inert.recoilTrans.velocity.x, inert.recoilTrans.velocity.z);
                    ImGui::Text("  Last Applied:      (%.3f, 0.00, %.3f)  [max %.1f, %.1f]", pr.lastTransX, pr.lastTransZ, pr.maxKickTransX, pr.maxKickTransZ);
                    ImGui::Spacing();

                    DrawDeflectionBarLocal("Recoil X (horizontal kick)    ", inert.recoilTrans.offset.x, inert.recoilTrans.maxOffset);
                    DrawDeflectionBarLocal("Recoil Z (vertical kick)      ", inert.recoilTrans.offset.z, inert.recoilTrans.maxOffset);
                    ImGui::Spacing();

                    // Plot spring waveforms
                    float tempTransX[128], tempTransZ[128];
                    for (int i = 0; i < 128; ++i) {
                        int idx = (recoilHistoryIdx + i) % 128;
                        tempTransX[i] = recoilTransXHist[idx];
                        tempTransZ[i] = recoilTransZHist[idx];
                    }
                    ImGui::Columns(2, nullptr, false);
                    ImGui::PlotLines("##RecoilTransX", tempTransX, 128, 0, "Offset X", -inert.recoilTrans.maxOffset, inert.recoilTrans.maxOffset, ImVec2(0, 40));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##RecoilTransZ", tempTransZ, 128, 0, "Offset Z", -inert.recoilTrans.maxOffset, inert.recoilTrans.maxOffset, ImVec2(0, 40));
                    ImGui::Columns(1);
                } else {
                    ImGui::TextDisabled("  N/A (semi-auto — translation only applies to automatic fire)");
                }
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Fire Mode & Accumulation Curve ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Fire Mode & Accumulation Curve:");
                
                if (pr.isAutomatic) {
                    ImGui::Text("  Active Fire Mode:  "); ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Automatic");
                    ImGui::Text("  Burst Accumulator: %.2f / 1.00", pr.recoilAccumulation);
                    ImGui::Text("  Decay Rate:        %.2f / s", pr.accumDecay);
                    ImGui::Text("  Rise Per Shot:     +%.2f base x %.3f accum-rise x %.3f attachment = +%.2f actual",
                        pr.accumRise, pr.accumRiseMult, pr.attachmentAccumScale,
                        pr.accumRise * pr.accumRiseMult * pr.attachmentAccumScale);
                    ImGui::Text("    Accum Rise Mult: %.3fx (fatigue/strength/crouch/power-armor ONLY — not weight/movement/brace)", pr.accumRiseMult);
                    ImGui::Text("      Fatigue:      %.3fx", pr.accumFatigueMult);
                    ImGui::Text("      Strength:     %.3fx", pr.accumStrMult);
                    ImGui::Text("      Crouch:       %.3fx", pr.accumCrouchMult);
                    ImGui::Text("      Power Armor:  %.3fx", pr.accumPowerArmorMult);
                    ImGui::Text("    ↳ Attachment Accum Scale: %.3fx (AimModelRecoilShotsForRunaway ratio, inverse — better attachments slow the rise)",
                        pr.attachmentAccumScale);
                    ImGui::Text("  Curve Min Scale:   %.2f (impulse fraction on shot #1)", pr.accumMinScale);
                    ImGui::Text("  Curve Exponent:    %.2f (>1 slow start/fast finish, <1 fast start/plateau)", pr.accumCurve);
                } else {
                    ImGui::Text("  Active Fire Mode:  "); ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Semi-Automatic (Flat mult active)");
                }
                ImGui::Spacing();

                if (pr.isAutomatic) {
                    ImGui::Text("Accumulation Curve Visualization (y = minScale + (1-minScale) * x^curve):");
                    // Draw visual curve
                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(240.f, 80.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    
                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(80, 80, 80, 255));

                    const int num_points = 50;
                    ImVec2 points[num_points];
                    for (int i = 0; i < num_points; ++i) {
                        float x = (float)i / (float)(num_points - 1);
                        float y = pr.accumMinScale + (1.0f - pr.accumMinScale) * std::pow(x, pr.accumCurve);
                        points[i] = ImVec2(canvas_pos.x + x * canvas_size.x, canvas_pos.y + (1.0f - y) * canvas_size.y);
                    }
                    for (int i = 0; i < num_points - 1; ++i) {
                        draw_list->AddLine(points[i], points[i+1], IM_COL32(0, 192, 255, 255), 2.0f);
                    }

                    // Dot representing current position
                    float curX = pr.recoilAccumulation;
                    float curY = pr.accumMinScale + (1.0f - pr.accumMinScale) * std::pow(curX, pr.accumCurve);
                    ImVec2 curPos = ImVec2(canvas_pos.x + curX * canvas_size.x, canvas_pos.y + (1.0f - curY) * canvas_size.y);
                    draw_list->AddCircleFilled(curPos, 4.5f, IM_COL32(255, 80, 80, 255));
                    draw_list->AddCircle(curPos, 6.0f, IM_COL32(255, 255, 255, 255), 12, 1.5f);

                    ImGui::Dummy(canvas_size);
                    ImGui::Spacing();
                }
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2.5: Attachment-Based Recoil Scaling ──
                // Raw AimModel deltas the equipped instance's patched BGSAimModel carries vs. the
                // base form's — mirrors WeightScaling's "Raw Weight Inputs" section so this scaling
                // mechanic is inspectable the same way weight/armor scaling is.
                {
                    const auto ad = AttachmentScaling::GetDebugData();
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Attachment Recoil Scaling (Equipped Instance vs. Base AimModel):");
                    ImGui::Text("  AimModelRecoilMaxDegPerShot:   Base %.4f -> Instance %.4f", ad.baseMaxDegPerShot, ad.instMaxDegPerShot);
                    ImGui::Text("  AimModelRecoilMinDegPerShot:   Base %.4f -> Instance %.4f", ad.baseMinDegPerShot, ad.instMinDegPerShot);
                    ImGui::Text("  AimModelRecoilShotsForRunaway: Base %u -> Instance %u", ad.baseShotsForRunaway, ad.instShotsForRunaway);
                    ImGui::Spacing();

                    auto DrawAttachmentScaleRow = [](const char* label, float scale) {
                        const float norm = std::clamp(
                            (scale - AttachmentScaling::kAttachmentScaleMin) /
                                (AttachmentScaling::kAttachmentScaleMax - AttachmentScaling::kAttachmentScaleMin),
                            0.f, 1.f);
                        char buf[64];
                        std::snprintf(buf, sizeof(buf), "%s: %.3fx", label, scale);
                        ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                    };
                    DrawAttachmentScaleRow("Recoil Impulse Scale (Max/Min avg, feeds Control Scale)", ad.recoilImpulseScale);
                    DrawAttachmentScaleRow("Recoil Accum Scale (inverse ShotsForRunaway, feeds Rise/Shot)", ad.recoilAccumScale);
                    ImGui::Spacing();

                    if (ImGui::Button("Force Attachment Scaling Refresh")) {
                        AttachmentScaling::ForceRefresh();
                    }
                }
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Last Shot Impulse Matrix & Sway/Variance Breakdown ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Last Shot Recoil Scale Matrix:");
                
                ImGui::Text("  Recoil Scale:      %.4f", pr.lastRecoilScale);
                ImGui::Text("    ↳ Weight Scale:    %.3fx", pr.weightRecoilScale);
                ImGui::Text("    ↳ Speed Penalty:   %.3fx", pr.speedRecoilPenalty);
                ImGui::Text("    ↳ Stance Scale:    %.3fx (Crouching benefit)", pr.stanceMult);
                ImGui::Text("    ↳ Fatigue Scale:   %.3fx (Stability penalty, frac=%.2f)", pr.stabilityMult, pr.fatiguePenaltyFrac);
                ImGui::Text("    ↳ Arm Cond Scale:  %.3fx (frac=%.2f)", pr.armCondMult, pr.armConditionPenaltyFrac);
                ImGui::Text("    ↳ Combat Pressure: %.3fx", pr.combatPressureMult);
                ImGui::Text("    ↳ Power Armor:     %.3fx", pr.powerArmorMult);
                ImGui::Text("    ↳ Bracing Buff:    %.3fx", pr.braceMult);
                ImGui::Text("    ↳ Attachment Scale:%.3fx (AimModelRecoilMax/MinDegPerShot ratio vs. base form)", pr.attachmentImpulseScale);
                ImGui::Text("    = Control Scale:   %.4fx (feeds impulse magnitude only — NOT accumulation rise, see above)", pr.controlScale);

                if (pr.isAutomatic) {
                    ImGui::Text("    ↳ Fire Mode Mult: %.3fx (Automatic accumulation)", pr.fireModeMult);
                } else {
                    ImGui::Text("    ↳ Fire Mode Mult: "); ImGui::SameLine();
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "%.3fx (Semi-Auto Override, kSemiAutoRecoilScale=%.2f)", pr.fireModeMult, pr.semiAutoRecoilScale);
                }
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Last Shot Sway vs. RNG Variance Details:");
                
                ImGui::Columns(2, nullptr, false);
                ImGui::SetColumnWidth(0, 180.f);

                // Draw 2D Scatter Plot of the last 10 shot impulses
                {
                    ImVec2 scatter_pos = ImGui::GetCursorScreenPos();
                    ImVec2 scatter_size = ImVec2(160.f, 160.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    
                    // Draw background box
                    draw_list->AddRectFilled(scatter_pos, ImVec2(scatter_pos.x + scatter_size.x, scatter_pos.y + scatter_size.y), IM_COL32(25, 25, 25, 255));
                    draw_list->AddRect(scatter_pos, ImVec2(scatter_pos.x + scatter_size.x, scatter_pos.y + scatter_size.y), IM_COL32(70, 70, 70, 255));
                    
                    // Draw crosshair axes (Origin)
                    ImVec2 center = ImVec2(scatter_pos.x + scatter_size.x * 0.5f, scatter_pos.y + scatter_size.y * 0.5f);
                    draw_list->AddLine(ImVec2(scatter_pos.x, center.y), ImVec2(scatter_pos.x + scatter_size.x, center.y), IM_COL32(50, 50, 50, 255), 1.0f);
                    draw_list->AddLine(ImVec2(center.x, scatter_pos.y), ImVec2(center.x, scatter_pos.y + scatter_size.y), IM_COL32(50, 50, 50, 255), 1.0f);

                    // Auto-scale to the largest magnitude actually present in the visible history,
                    // so shots stay distinguishable relative to each other instead of a fixed range
                    // (previously 35.0f, tuned for the old kMaxKickX/Z=14/20 translation impulses —
                    // kMaxKickYaw/Pitch are 250/400 now, so every shot used to clamp to the edge).
                    // Floor avoids a degenerate/div-by-zero scale when no shots are in the buffer yet.
                    float max_impulse_range = 1.f;
                    for (const auto& s : pr.shotHistory) {
                        // Parenthesized to dodge the Windows.h max() macro (this file pulls in
                        // d3d11.h/windowsx.h without NOMINMAX).
                        max_impulse_range = (std::max)(max_impulse_range, std::abs(s.yaw));
                        max_impulse_range = (std::max)(max_impulse_range, std::abs(s.pitch));
                    }
                    const float scale_factor = (scatter_size.x * 0.5f) / max_impulse_range;

                    // Draw shots from oldest (index 9) to newest (index 0)
                    for (int i = 9; i >= 0; --i) {
                        const auto& shot = pr.shotHistory[i];
                        if (shot.yaw == 0.f && shot.pitch == 0.f) {
                            continue;
                        }

                        // Calculate position: positive yaw is right, positive pitch (up) is screen-negative Y
                        ImVec2 shot_pos = ImVec2(center.x + shot.yaw * scale_factor, center.y - shot.pitch * scale_factor);
                        
                        shot_pos.x = std::clamp(shot_pos.x, scatter_pos.x + 2.f, scatter_pos.x + scatter_size.x - 2.f);
                        shot_pos.y = std::clamp(shot_pos.y, scatter_pos.y + 2.f, scatter_pos.y + scatter_size.y - 2.f);
                        
                        int alpha = static_cast<int>(255.f * (1.0f - (static_cast<float>(i) * 0.09f)));
                        alpha = std::clamp(alpha, 25, 255);
                        
                        // Vector line from origin to shot
                        draw_list->AddLine(center, shot_pos, IM_COL32(0, 192, 255, static_cast<int>(alpha * 0.4f)), 1.5f);

                        // Shot dot
                        ImU32 dot_col = (i == 0) ? IM_COL32(255, 80, 80, alpha) : IM_COL32(255, 160, 60, alpha);
                        float dot_radius = (i == 0) ? 4.5f : 3.0f;
                        draw_list->AddCircleFilled(shot_pos, dot_radius, dot_col);
                        if (i == 0) {
                            draw_list->AddCircle(shot_pos, 6.0f, IM_COL32(255, 255, 255, alpha), 12, 1.2f);
                        }
                    }
                    
                    ImGui::Dummy(scatter_size);
                    ImGui::TextDisabled("Axis range: +/-%.1f (auto-scaled to largest recent shot)", max_impulse_range);
                }

                ImGui::NextColumn();
                
                ImGui::Text("Yaw Kick (horizontal, max %.0f):", pr.maxKickYaw);
                ImGui::Text("  Sway:    %+.3f", pr.lastSwayYaw);
                ImGui::Text("  RNG:     %+.3f", pr.lastRngYaw);
                ImGui::Text("  Raw:     %+.3f", pr.lastSwayYaw + pr.lastRngYaw);
                ImGui::Text("  Applied: %+.3f (%.0f%% of max)", pr.lastYawImpulse, pr.maxKickYaw > 0.f ? std::abs(pr.lastYawImpulse) / pr.maxKickYaw * 100.f : 0.f);
                ImGui::Spacing();

                ImGui::Text("Pitch Kick (vertical/muzzle rise, max %.0f):", pr.maxKickPitch);
                ImGui::Text("  Sway:    %+.3f", pr.lastSwayPitch);
                ImGui::Text("  RNG:     %+.3f", pr.lastRngPitch);
                ImGui::Text("  Raw:     %+.3f", pr.lastSwayPitch + pr.lastRngPitch);
                ImGui::Text("  Applied: %+.3f (%.0f%% of max)", pr.lastPitchImpulse, pr.maxKickPitch > 0.f ? std::abs(pr.lastPitchImpulse) / pr.maxKickPitch * 100.f : 0.f);
                ImGui::Spacing();

                ImGui::Text("Sway/RNG Blend: influence=%.2f, variance=%.2f (sum should be ~1.0)", pr.swayInfluence, pr.recoilVariance);

                ImGui::Columns(1);

            }

            // ── Adrenaline Jitter ────────────────────────────────────────────
            if (s_selectedSystemIndex == 0) {
                ImGui::Checkbox("Adrenaline Jitter Enabled", &AdrenalineJitter::kEnabled);
                ImGui::Separator();

                const auto aj = AdrenalineJitter::GetDebugData();

                // Rolling history buffers
                static float jitterHistRoll[128] = { 0.f }, jitterHistPitch[128] = { 0.f }, jitterHistYaw[128] = { 0.f };
                static int jitterHistIdx = 0;

                const float radToDeg = MathUtils::RAD_TO_DEG;

                jitterHistRoll[jitterHistIdx] = aj.roll * radToDeg;
                jitterHistPitch[jitterHistIdx] = aj.pitch * radToDeg;
                jitterHistYaw[jitterHistIdx] = aj.yaw * radToDeg;
                jitterHistIdx = (jitterHistIdx + 1) % 128;

                // 2D Path history
                static float jitterPathX[32] = { 0.f }, jitterPathY[32] = { 0.f };
                static int jitterPathIdx = 0;

                jitterPathX[jitterPathIdx] = aj.yaw * radToDeg;
                jitterPathY[jitterPathIdx] = aj.pitch * radToDeg;
                jitterPathIdx = (jitterPathIdx + 1) % 32;

                // ── Section 1: Adrenaline Rank & Status ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "ESP & Adrenaline Status:");
                
                ImGui::Text("  ESP Status:        "); ImGui::SameLine();
                if (aj.espFound) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "AdrenalineRedone.esp FOUND");
                } else {
                    ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "AdrenalineRedone.esp NOT FOUND (Jitter Disabled)");
                }

                ImGui::Text("  Adrenaline Rank:   Rank %d / 10", aj.adrenalineRank);
                ImGui::ProgressBar(static_cast<float>(aj.adrenalineRank) / 10.f, ImVec2(-1.f, 15.f));
                ImGui::Spacing();

                // ── Section 2: Firing Suppression Telemetry ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Firing Suppression Telemetry:");
                ImGui::Text("  Suppression Mult:  %.3fx (Timer: %.2fs / %.2fs)", aj.suppressMult, aj.suppressTimer, aj.suppressDuration);
                
                float suppressProgress = aj.suppressDuration > 0.f ? std::clamp(aj.suppressTimer / aj.suppressDuration, 0.f, 1.f) : 0.f;
                ImGui::ProgressBar(suppressProgress, ImVec2(-1.f, 12.f), aj.suppressTimer > 0.f ? "Suppressed" : "Inactive");
                ImGui::Spacing();

                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: 2D Jitter Path Visualizer & Scaling Breakdown ──
                ImGui::Columns(2, nullptr, false);
                ImGui::SetColumnWidth(0, 180.f);

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "2D Jitter Path Trail:");
                {
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(160.f, 160.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();

                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(25, 25, 25, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));

                    // Crosshair
                    ImVec2 center = ImVec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
                    draw->AddLine(ImVec2(pos.x, center.y), ImVec2(pos.x + size.x, center.y), IM_COL32(50, 50, 50, 255), 1.0f);
                    draw->AddLine(ImVec2(center.x, pos.y), ImVec2(center.x, pos.y + size.y), IM_COL32(50, 50, 50, 255), 1.0f);

                    // Scale factor: max displacement yaw is 0.17 deg. Let's fit 0.30 deg.
                    const float max_range_deg = 0.30f;
                    const float scale = (size.x * 0.5f) / max_range_deg;

                    // Draw path connection lines
                    for (int i = 31; i > 0; --i) {
                        int idx1 = (jitterPathIdx - i + 32) % 32;
                        int idx2 = (jitterPathIdx - i + 1 + 32) % 32;
                        
                        float x1 = jitterPathX[idx1];
                        float y1 = jitterPathY[idx1];
                        float x2 = jitterPathX[idx2];
                        float y2 = jitterPathY[idx2];

                        ImVec2 p1 = ImVec2(center.x + x1 * scale, center.y - y1 * scale);
                        ImVec2 p2 = ImVec2(center.x + x2 * scale, center.y - y2 * scale);

                        int alpha = static_cast<int>(255.f * (1.0f - (static_cast<float>(i) * 0.03f)));
                        alpha = std::clamp(alpha, 15, 255);

                        draw->AddLine(p1, p2, IM_COL32(0, 192, 255, static_cast<int>(alpha * 0.4f)), 1.5f);
                    }

                    // Draw current dot
                    int cur_idx = (jitterPathIdx - 1 + 32) % 32;
                    float cur_x = jitterPathX[cur_idx];
                    float cur_y = jitterPathY[cur_idx];
                    ImVec2 cur_pos = ImVec2(center.x + cur_x * scale, center.y - cur_y * scale);
                    draw->AddCircleFilled(cur_pos, 4.f, IM_COL32(255, 80, 80, 255));
                    draw->AddCircle(cur_pos, 6.f, IM_COL32(255, 255, 255, 255), 12, 1.2f);

                    ImGui::Dummy(size);
                }

                ImGui::NextColumn();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Composite Amplitude Scaling:");
                ImGui::Text("  Bell Curve Mult:   %.3fx", aj.bellFactor);
                ImGui::Text("  Weight Scale Mult: %.3fx", aj.weightFactor);
                ImGui::Text("  Movement Boost:    %.3fx", aj.movementFactor);
                ImGui::Text("  Perception Factor: %.3fx", aj.percFactor);
                ImGui::Text("  Crouch Dampener:   %.3fx", aj.crouchFactor);
                ImGui::Text("  Proximity Bracing: %.3fx", aj.braceFactor);
                ImGui::Text("  Arm Condition Mult:%.3fx", aj.armConditionFactor);
                ImGui::Text("  Combat Pressure:   %.3fx", aj.combatPressureFactor);
                ImGui::Text("  Fatigue Mult:      %.3fx", aj.fatigueFactor);
                ImGui::Spacing();
                ImGui::Text("  COMPOSITE AMPLITUDE SCALAR:");
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "  ↳ %.5f", aj.ampScale);
                ImGui::Text("  COMPOSITE FREQUENCY SCALAR:");
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "  ↳ %.5f", aj.freqScale);

                ImGui::Columns(1);
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 4: Oscilloscopes ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Roll, Pitch, and Yaw Oscilloscopes (Angle Displacements in Degrees):");

                auto PlotTimeline = [](const char* name, const float* hist, int histIdx, float maxVal) {
                    float temp[128];
                    for (int i = 0; i < 128; ++i) {
                        temp[i] = hist[(histIdx + i) % 128];
                    }
                    ImGui::PlotLines(name, temp, 128, 0, nullptr, -maxVal, maxVal, ImVec2(-1, 35));
                };

                // Displayed max / plot bounds track the real kMaxRoll/Pitch/Yaw constants (via
                // DebugData) instead of a hardcoded duplicate; 1.2x headroom preserves the original
                // margin above the base amplitude (actual displacement is further scaled by ampScale).
                const float ajRadToDeg = MathUtils::RAD_TO_DEG;
                ImGui::Text("Roll Displacement (Max: ±%.3f°) | Freq: %.3f Hz (Period: %.2fs)", aj.maxRoll * ajRadToDeg, aj.rollFreq, 1.f / aj.rollFreq);
                PlotTimeline("##JitterRoll", jitterHistRoll, jitterHistIdx, aj.maxRoll * ajRadToDeg * 1.2f);
                ImGui::Text("Pitch Displacement (Max: ±%.3f°) | Freq: %.3f Hz (Period: %.2fs)", aj.maxPitch * ajRadToDeg, aj.pitchFreq, 1.f / aj.pitchFreq);
                PlotTimeline("##JitterPitch", jitterHistPitch, jitterHistIdx, aj.maxPitch * ajRadToDeg * 1.2f);
                ImGui::Text("Yaw Displacement (Max: ±%.3f°) | Freq: %.3f Hz (Period: %.2fs)", aj.maxYaw * ajRadToDeg, aj.yawFreq, 1.f / aj.yawFreq);
                PlotTimeline("##JitterYaw", jitterHistYaw, jitterHistIdx, aj.maxYaw * ajRadToDeg * 1.2f);

            }

            // ── Proximity Lower ──────────────────────────────────────────────
            if (s_selectedSystemIndex == 19) {
                ImGui::Checkbox("Proximity Lower Enabled", &ProximityLower::kEnabled);
                ImGui::TextDisabled("  Also controls LoweringBlock's vanilla-lowering suppression (mirrors this toggle)");
                ImGui::Checkbox("Use Pistol-Specific Pose", &ProximityLower::kUsePistolPose);
                ImGui::Separator();

                const auto pd = ProximityLower::GetDebugData();

                ImGui::Text("isPistolEquipped: %s", pd.isPistolEquipped ? "true" : "false");

                // Rolling history buffers
                static float proxHistLowerFactor[128] = { 0.f };
                static int proxHistIdx = 0;

                proxHistLowerFactor[proxHistIdx] = pd.lowerFactor;
                proxHistIdx = (proxHistIdx + 1) % 128;

                ImGui::Checkbox("Draw Raycast Overlay on Screen", &s_drawProximityRaycast);
                ImGui::Spacing();

                // ── Section 1: Proximity Systems & Target ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Proximity Scaling & Dominance:");
                
                ImGui::Text("  Dominant Mode:     "); ImGui::SameLine();
                if (pd.npcDominant) {
                    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "NPC Proximity");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Standard Raycast");
                }

                ImGui::Text("  Lower Target:      %.3f", pd.target);
                
                ImGui::Text("  Fast Raise State:  "); ImGui::SameLine();
                if (pd.fastRaiseActive) {
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.f, 1.0f), "Active (Hard Suppression)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Environment Proximity vs NPC ──
                ImGui::Columns(2, nullptr, false);
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Standard Proximity:");
                if (pd.ray.hasHit) {
                    ImGui::Text("  Hit Distance:  %.1fu", pd.ray.hitDist);
                    ImGui::Text("  Target Factor: %.3f", pd.proxFactor);
                } else {
                    ImGui::TextDisabled("  Hit Distance:  No Hit");
                    ImGui::Text("  Target Factor: 0.000");
                }
                ImGui::Text("  Ground/Water Excluded: "); ImGui::SameLine();
                if (pd.ray.groundWaterExcluded) {
                    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "Yes (WaterRaise active)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Text("  Ground/Water Excluded (steep pitch): "); ImGui::SameLine();
                if (pd.ray.groundWaterExcludedByPitch) {
                    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "Yes");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }

                ImGui::NextColumn();
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "NPC Proximity:");
                if (pd.npcFound) {
                    ImGui::Text("  NPC Distance:  %.1fu", pd.npcDistance);
                    ImGui::Text("  NPC Type:      %s", pd.npcIsFriendly ? "Friendly" : (pd.npcIsNeutral ? "Neutral" : "Hostile"));
                    ImGui::Text("  Target Factor: %.3f", pd.npcFactor);
                } else {
                    ImGui::TextDisabled("  NPC Target:    None");
                    ImGui::Text("  Target Factor: 0.000");
                }
                ImGui::Columns(1);

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Power Curve Graph ──
                if (pd.npcDominant) {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Proximity Power Curve Graph (NPC Mode, 300u to 600u):");
                } else {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Proximity Power Curve Graph (Env Mode, 25u to 250u):");
                }
                {
                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(240.f, 80.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    
                    // Background
                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(80, 80, 80, 255));

                    // Draw curve line
                    const int num_points = 50;
                    ImVec2 points[num_points];
                    for (int i = 0; i < num_points; ++i) {
                        float x = (float)i / (float)(num_points - 1);
                        float y = std::pow(1.0f - x, pd.powerCurveExponent);
                        points[i] = ImVec2(canvas_pos.x + x * canvas_size.x, canvas_pos.y + (1.0f - y) * canvas_size.y);
                    }
                    for (int i = 0; i < num_points - 1; ++i) {
                        draw_list->AddLine(points[i], points[i+1], IM_COL32(0, 192, 255, 255), 2.0f);
                    }

                    // Dot representing current position
                    float minD = pd.npcDominant ? 300.f : 25.f;
                    float maxD = pd.npcDominant ? 600.f : 250.f;
                    float curD = pd.npcDominant ? pd.npcDistance : (pd.ray.hasHit ? pd.ray.hitDist : pd.ray.kMaxDist);
                    float curX = std::clamp((curD - minD) / (maxD - minD), 0.f, 1.f);
                    float curY = std::pow(1.0f - curX, pd.powerCurveExponent);
                    
                    ImVec2 curPos = ImVec2(canvas_pos.x + curX * canvas_size.x, canvas_pos.y + (1.0f - curY) * canvas_size.y);
                    draw_list->AddCircleFilled(curPos, 4.5f, IM_COL32(255, 80, 80, 255));
                    draw_list->AddCircle(curPos, 6.0f, IM_COL32(255, 255, 255, 255), 12, 1.5f);

                    ImGui::Dummy(canvas_size);
                    ImGui::Spacing();
                }

                // ── Section 4: Spring Physics & Deflection ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & deflection offsets:");
                ImGui::Text("  Stiffness (K):     %.2f | Damping (C): %.2f", pd.stiffnessK, pd.dampingC);
                ImGui::Text("  Lower Velocity:    %.3f", pd.lowerVelocity);
                ImGui::Text("  Fidget Speed:      %.3f | Armed: %s", pd.fidgetSpeed, pd.fidgetWasMoving ? "yes" : "no");
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                // Real applied value = lowerFactor * maxXxx (matches ProximityLower::GetNodeContribution
                // exactly), scaled against the live constants (via DebugData) instead of a hardcoded
                // duplicate that can drift out of sync with the source.
                const float pdRadToDeg = MathUtils::RAD_TO_DEG;
                DrawDeflectionBarLocal("Trans X (Lateral Shift) ", pd.lowerFactor * pd.maxTranslateX, std::abs(pd.maxTranslateX));
                DrawDeflectionBarLocal("Trans Y (Depth Shift)   ", pd.lowerFactor * pd.maxTranslateY, std::abs(pd.maxTranslateY));
                DrawDeflectionBarLocal("Trans Z (Vertical Lower)", pd.lowerFactor * pd.maxTranslateZ, std::abs(pd.maxTranslateZ));
                DrawDeflectionBarLocal("Rot Roll (Roll Cant)    ", pd.lowerFactor * pd.maxRollAngle * pdRadToDeg, std::abs(pd.maxRollAngle) * pdRadToDeg);
                DrawDeflectionBarLocal("Rot Pitch (Pitch Angle) ", pd.lowerFactor * pd.maxPitchAngle * pdRadToDeg, std::abs(pd.maxPitchAngle) * pdRadToDeg);
                DrawDeflectionBarLocal("Rot Yaw (Yaw Cant Angle)", pd.lowerFactor * pd.maxYawAngle * pdRadToDeg, std::abs(pd.maxYawAngle) * pdRadToDeg);
                ImGui::Spacing();

                // ── Section 5: Timeline Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Lower Factor timeline:");
                float tempFact[128];
                for (int i = 0; i < 128; ++i) {
                    tempFact[i] = proxHistLowerFactor[(proxHistIdx + i) % 128];
                }
                ImGui::PlotLines("##LowerFactorPlot", tempFact, 128, 0, "Lower factor", -0.1f, 1.1f, ImVec2(-1, 50));

            }

            // ── Proximity Brace ──────────────────────────────────────────────
            if (s_selectedSystemIndex == 18) {
                ImGui::Checkbox("Proximity Brace Enabled", &ProximityBrace::kEnabled);
                ImGui::Separator();

                const auto pb = ProximityBrace::GetDebugData();

                // ── Section 1: State & Stability Buffs ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Bracing Status & Active Scaling Buffs:");
                
                ImGui::Text("  ADS Active:        "); ImGui::SameLine();
                if (pb.adsActive) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Active (Tracing environment)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive (Stability buffs decaying)");
                }

                auto BraceName = [](ProximityBrace::BraceType t) {
                    switch (t) {
                    case ProximityBrace::BraceType::kLedge:    return "Ledge Support";
                    case ProximityBrace::BraceType::kCorner:   return "Corner Support";
                    case ProximityBrace::BraceType::kWall:     return "Wall Support";
                    case ProximityBrace::BraceType::kWallBack: return "Back Wall Support";
                    default:                                   return "None";
                    }
                };
                
                ImGui::Text("  Active Brace:      "); ImGui::SameLine();
                if (pb.activeBrace != ProximityBrace::BraceType::kNone) {
                    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), BraceName(pb.activeBrace));
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "None");
                }

                ImGui::Text("  Trace Index:       Slot %d / 8 (Warmup slots: %d)", pb.slotIndex, pb.warmupSlots);
                ImGui::Spacing();

                auto DrawBuffBarLocal = [](const char* name, float val) {
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.1f%% stability buff", name, val * 100.f);
                    ImGui::ProgressBar(val, ImVec2(-1.f, 15.f), buf);
                };

                DrawBuffBarLocal("Recoil Control Buff ", pb.recoilBuff);
                DrawBuffBarLocal("Sway Stability Buff ", pb.swayBuff);
                DrawBuffBarLocal("Adrenaline Jitter Buff", pb.jitterBuff);
                DrawBuffBarLocal("Flinch Dampening Buff ", pb.flinchBuff);
                DrawBuffBarLocal("Wet Shiver Buff      ", pb.shiverBuff);
                ImGui::Spacing();

                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Custom Diagrams ──
                ImGui::Columns(2, nullptr, false);
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Overhead Proximity Probes:");
                {
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(180.f, 180.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();

                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));

                    ImVec2 center = ImVec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
                    const float scale = 1.1f; // pixels per unit

                    // Rings representing 40u and 65u
                    draw->AddCircle(center, 40.f * scale, IM_COL32(70, 70, 70, 150), 32, 1.f);
                    draw->AddCircle(center, 65.f * scale, IM_COL32(90, 90, 90, 150), 32, 1.f);
                    draw->AddText(ImVec2(center.x + 40.f * scale + 2.f, center.y - 12.f), IM_COL32(120, 120, 120, 180), "40u");
                    draw->AddText(ImVec2(center.x + 65.f * scale + 2.f, center.y - 12.f), IM_COL32(150, 150, 150, 180), "65u");

                    // Player triangle (facing UP on screen)
                    ImVec2 p1 = ImVec2(center.x, center.y - 8.f);
                    ImVec2 p2 = ImVec2(center.x - 5.f, center.y + 5.f);
                    ImVec2 p3 = ImVec2(center.x + 5.f, center.y + 5.f);
                    draw->AddTriangleFilled(p1, p2, p3, IM_COL32(120, 180, 255, 255));

                    // Draw 5 horizontal rays: Left-45 (0), Right-45 (1), Left-90 (2), Right-90 (3), Back-180 (4)
                    struct RayDef {
                        float dx, dy;
                        float limit;
                    };
                    const float k45 = 0.70710678f;
                    RayDef rays[5] = {
                        { -k45, -k45, 65.f }, // Left-45
                        {  k45, -k45, 65.f }, // Right-45
                        { -1.f,   0.f, 40.f }, // Left-90
                        {  1.f,   0.f, 40.f }, // Right-90
                        {  0.f,   1.f, 40.f }  // Back-180
                    };

                    for (int i = 0; i < 5; ++i) {
                        const auto& slot = pb.slots[i];
                        const auto& r = rays[i];
                        if (slot.hit) {
                            ImVec2 end = ImVec2(center.x + r.dx * slot.dist * scale, center.y + r.dy * slot.dist * scale);
                            draw->AddLine(center, end, IM_COL32(255, 80, 80, 255), 1.5f);
                            draw->AddCircleFilled(end, 3.5f, IM_COL32(255, 80, 80, 255));
                        } else {
                            ImVec2 end = ImVec2(center.x + r.dx * r.limit * scale, center.y + r.dy * r.limit * scale);
                            draw->AddLine(center, end, IM_COL32(100, 100, 100, 120), 1.f);
                            draw->AddCircle(end, 2.5f, IM_COL32(100, 100, 100, 120), 8, 1.f);
                        }
                    }

                    ImGui::Dummy(size);
                    ImGui::Spacing();
                    
                    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Horizontal Probes:");
                    ImGui::Text("  Left-45°:  %s", pb.slots[0].hit ? (std::string("Hit ") + std::to_string((int)pb.slots[0].dist) + "u").c_str() : "No Hit");
                    ImGui::Text("  Right-45°: %s", pb.slots[1].hit ? (std::string("Hit ") + std::to_string((int)pb.slots[1].dist) + "u").c_str() : "No Hit");
                    ImGui::Text("  Left-90°:  %s", pb.slots[2].hit ? (std::string("Hit ") + std::to_string((int)pb.slots[2].dist) + "u").c_str() : "No Hit");
                    ImGui::Text("  Right-90°: %s", pb.slots[3].hit ? (std::string("Hit ") + std::to_string((int)pb.slots[3].dist) + "u").c_str() : "No Hit");
                    ImGui::Text("  Back-180°: %s", pb.slots[4].hit ? (std::string("Hit ") + std::to_string((int)pb.slots[4].dist) + "u").c_str() : "No Hit");
                }

                ImGui::NextColumn();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Side-View Ledge Probes:");
                {
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(180.f, 180.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();

                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));

                    // Player body line
                    draw->AddLine(ImVec2(pos.x + 30.f, pos.y + 20.f), ImVec2(pos.x + 30.f, pos.y + 160.f), IM_COL32(120, 180, 255, 100), 3.f);
                    draw->AddCircleFilled(ImVec2(pos.x + 30.f, pos.y + 20.f), 6.f, IM_COL32(120, 180, 255, 255)); // Head

                    const float scale = 1.8f;
                    const auto& ledgeSlot = pb.slots[5];
                    const bool faceHit = (ledgeSlot.dist < pb.ledgeFaceDist + 1.f);

                    // 1. Phase 1: Weapon-height Front Face (Height Offset pb.ledgeHeightOffset down, Length pb.ledgeFaceDist)
                    ImVec2 faceStart = ImVec2(pos.x + 30.f, pos.y + 20.f + pb.ledgeHeightOffset * scale);
                    if (faceHit) {
                        float hitPx = ledgeSlot.dist * scale;
                        ImVec2 faceEnd = ImVec2(faceStart.x + hitPx, faceStart.y);
                        draw->AddLine(faceStart, faceEnd, IM_COL32(50, 220, 50, 230), 1.5f);
                        draw->AddCircleFilled(faceEnd, 3.5f, IM_COL32(50, 220, 50, 255));
                        
                        // 2. Phase 2: Eye-level Forward Clear (Length pb.fwdDist)
                        ImVec2 clearStart = ImVec2(pos.x + 30.f, pos.y + 20.f);
                        ImVec2 clearEnd = ImVec2(pos.x + 30.f + pb.fwdDist * scale, pos.y + 20.f);
                        ImU32 clearCol = pb.ledgeClearPassed ? IM_COL32(50, 220, 50, 230) : IM_COL32(255, 80, 80, 200);
                        draw->AddLine(clearStart, clearEnd, clearCol, 1.5f);
                        draw->AddText(ImVec2(clearStart.x + 5.f, clearStart.y - 12.f), IM_COL32(180, 180, 180, 200), "Clear Probe");

                        // 3. Phase 3: Downward support drop confirm (Overshoot from eye level, length ledgeHeightOffset)
                        bool drawDefaultWall = true;
                        if (pb.ledgeClearPassed) {
                            ImVec2 dropStart = ImVec2(faceStart.x + (ledgeSlot.dist + pb.ledgeProbeOvershoot) * scale, clearStart.y);
                            float dropLen = ledgeSlot.hit ? pb.ledgeDropHitDist : pb.ledgeHeightOffset;
                            ImVec2 dropEnd = ImVec2(dropStart.x, clearStart.y + dropLen * scale);
                            ImU32 dropCol = ledgeSlot.hit ? IM_COL32(50, 220, 50, 230) : IM_COL32(255, 80, 80, 200);
                            draw->AddLine(dropStart, dropEnd, dropCol, 1.5f);
                            draw->AddCircleFilled(dropEnd, 3.5f, dropCol);

                            if (ledgeSlot.hit) {
                                drawDefaultWall = false;
                                ImVec2 ledgeCorner = ImVec2(faceEnd.x, dropEnd.y);
                                
                                // Draw Ledge Front Face geometry block (ends at the actual top surface height)
                                draw->AddLine(ledgeCorner, ImVec2(faceEnd.x, pos.y + 160.f), IM_COL32(0, 192, 255, 200), 2.5f);
                                
                                // Top surface of the ledge block (perpendicular to where the down probe ends)
                                draw->AddLine(ledgeCorner, ImVec2(pos.x + 170.f, ledgeCorner.y), IM_COL32(0, 192, 255, 200), 2.5f);
                                draw->AddRectFilled(ledgeCorner, ImVec2(pos.x + 170.f, pos.y + 160.f), IM_COL32(0, 192, 255, 40));
                            }
                        }

                        if (drawDefaultWall) {
                            // Draw Ledge Front Face vertical wall from weapon/face height down
                            draw->AddLine(faceEnd, ImVec2(faceEnd.x, pos.y + 160.f), IM_COL32(0, 192, 255, 200), 2.5f);
                        }
                    } else {
                        ImVec2 faceEnd = ImVec2(faceStart.x + pb.ledgeFaceDist * scale, faceStart.y);
                        draw->AddLine(faceStart, faceEnd, IM_COL32(150, 150, 150, 120), 1.f);
                        draw->AddCircle(faceEnd, 2.5f, IM_COL32(150, 150, 150, 120), 8, 1.f);
                    }

                    ImGui::Dummy(size);
                    ImGui::Spacing();
                    
                    ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Ledge Verification:");
                    if (faceHit) {
                        ImGui::Text("  Face Probe:   %.1fu (max %.0fu)", ledgeSlot.dist, pb.ledgeFaceDist);
                        
                        if (pb.ledgeClearPassed) {
                            ImGui::Text("  Clear Probe:  Clear (max %.0fu)", pb.fwdDist);
                            
                            if (ledgeSlot.hit) {
                                ImGui::Text("  Drop Confirm: Confirmed");
                                ImGui::Text("  Drop Dist:    %.1fu (max %.0fu)", pb.ledgeDropHitDist, pb.ledgeHeightOffset);
                            } else {
                                ImGui::Text("  Drop Confirm: Failed (Air/Gap)");
                                ImGui::Text("  Drop Dist:    Missed (max %.0fu)", pb.ledgeHeightOffset);
                            }
                        } else {
                            ImGui::Text("  Clear Probe:  Blocked (max %.0fu)", pb.fwdDist);
                            ImGui::Text("  Drop Confirm: Not Cast");
                            ImGui::Text("  Drop Dist:    Not Cast");
                        }
                    } else {
                        ImGui::Text("  Face Probe:   Missed (max %.0fu)", pb.ledgeFaceDist);
                        ImGui::Text("  Clear Probe:  Not Cast");
                        ImGui::Text("  Drop Confirm: Not Cast");
                        ImGui::Text("  Drop Dist:    Not Cast");
                    }
                }
                ImGui::Columns(1);

            }

            // ── Relaxed Lower ────────────────────────────────────────────────
            if (s_selectedSystemIndex == 20) {
                ImGui::Checkbox("Relaxed Lower Enabled", &RelaxedLower::kEnabled);
                ImGui::TextDisabled("  IsGatingADS() is hard-gated false while disabled (ADS never blocked)");
                ImGui::Separator();

                const auto rl = RelaxedLower::GetDebugData();

                // Rolling history buffers
                static float rlFactor[128] = { 0.f };
                static float rlTransX[128] = { 0.f }, rlTransY[128] = { 0.f }, rlTransZ[128] = { 0.f };
                static float rlRotR[128] = { 0.f }, rlRotP[128] = { 0.f }, rlRotY[128] = { 0.f };
                static int rlHistoryIdx = 0;

                // Save to circular buffers
                rlFactor[rlHistoryIdx] = rl.lowerFactor;
                rlTransX[rlHistoryIdx] = rl.transOffset.x;
                rlTransY[rlHistoryIdx] = rl.transOffset.y;
                rlTransZ[rlHistoryIdx] = rl.transOffset.z;
                rlRotR[rlHistoryIdx]   = rl.rotOffset.x;
                rlRotP[rlHistoryIdx]   = rl.rotOffset.y;
                rlRotY[rlHistoryIdx]   = rl.rotOffset.z;

                rlHistoryIdx = (rlHistoryIdx + 1) % 128;

                // ── Section 1: Transition Tracker State ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Transition Tracker State:");
                
                ImGui::Text("  Lowered Status:    "); ImGui::SameLine();
                if (rl.active) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Lowered");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Raised / Ready");
                }
                
                ImGui::Text("  Fast Raise State:  "); ImGui::SameLine();
                if (rl.fastRaiseActive) {
                    ImGui::TextColored(ImVec4(1.f, 0.5f, 0.f, 1.0f), "Active (Hard Raise)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                ImGui::Text("  Transition Timer:  %.2fs", rl.transitionTimer);
                ImGui::Text("  Active Mode:       %s", rl.lowering ? "Lowering (Easing Down)" : (rl.raising ? "Raising (Easing Up)" : "Steady"));
                
                ImGui::Text("  Lower Factor:      %.2f / 1.00", rl.lowerFactor);
                ImGui::ProgressBar(rl.lowerFactor, ImVec2(-1.f, 15.f));
                ImGui::Spacing();

                // Plot lower factor over time
                float tempFactor[128];
                for (int i = 0; i < 128; ++i) {
                    tempFactor[i] = rlFactor[(rlHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##LowerFactorPlot", tempFactor, 128, 0, "Lower Factor Timeline", 0.f, 1.f, ImVec2(-1, 35));
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Spring Physics & Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & Offsets (kLower/kRaise):");
                ImGui::Text("  Stiffness (K):     %.2f | Damping (C): %.2f", rl.stiffnessK, rl.dampingC);
                ImGui::Text("  Trans Vel:         (%.2f, %.2f, %.2f) | Rot Vel: (%.2f, %.2f, %.2f)",
                    rl.transVelocity.x, rl.transVelocity.y, rl.transVelocity.z,
                    rl.rotVelocity.x, rl.rotVelocity.y, rl.rotVelocity.z);
                ImGui::Text("  Fidget Speed:      %.3f | Armed: %s", rl.fidgetSpeed, rl.fidgetWasMoving ? "yes" : "no");
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                // Scaled against the real ClampLen bounds (via DebugData) instead of an arbitrary
                // hardcoded display range — the old 50.0f made this bar always look near-empty since
                // the real clamp (maxTransLen) is only 1.0 game unit.
                DrawDeflectionBarLocal("Trans X (Forward)  ", rl.transOffset.x, rl.maxTransLen);
                DrawDeflectionBarLocal("Trans Y (Right)    ", rl.transOffset.y, rl.maxTransLen);
                DrawDeflectionBarLocal("Trans Z (Up)       ", rl.transOffset.z, rl.maxTransLen);
                DrawDeflectionBarLocal("Rot Roll (Tilt)    ", rl.rotOffset.x, rl.maxRotLen);
                DrawDeflectionBarLocal("Rot Pitch (Up/Down)", rl.rotOffset.y, rl.maxRotLen);
                DrawDeflectionBarLocal("Rot Yaw (Left/Right)", rl.rotOffset.z, rl.maxRotLen);
                ImGui::Spacing();

                // Plot spring oscilloscope
                auto PlotSpringColumns = [&](const char* title, const float* bufX, const float* bufY, const float* bufZ, float limit) {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), title);
                    float tempX[128], tempY[128], tempZ[128];
                    for (int i = 0; i < 128; ++i) {
                        int idx = (rlHistoryIdx + i) % 128;
                        tempX[i] = bufX[idx];
                        tempY[i] = bufY[idx];
                        tempZ[i] = bufZ[idx];
                    }
                    ImGui::Columns(3, nullptr, false);
                    ImGui::PlotLines("##X", tempX, 128, 0, "X Offset", -limit, limit, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Y", tempY, 128, 0, "Y Offset", -limit, limit, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Z", tempZ, 128, 0, "Z Offset", -limit, limit, ImVec2(0, 35));
                    ImGui::Columns(1);
                };

                auto PlotSpringRotColumns = [&](const char* title, const float* bufR, const float* bufP, const float* bufY, float limitRad) {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), title);
                    float tempR[128], tempP[128], tempY[128];
                    const float radToDeg = MathUtils::RAD_TO_DEG;
                    float limitDeg = limitRad * radToDeg;
                    for (int i = 0; i < 128; ++i) {
                        int idx = (rlHistoryIdx + i) % 128;
                        tempR[i] = bufR[idx] * radToDeg;
                        tempP[i] = bufP[idx] * radToDeg;
                        tempY[i] = bufY[idx] * radToDeg;
                    }
                    ImGui::Columns(3, nullptr, false);
                    ImGui::PlotLines("##Roll", tempR, 128, 0, "Roll (Deg)", -limitDeg, limitDeg, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Pitch", tempP, 128, 0, "Pitch (Deg)", -limitDeg, limitDeg, ImVec2(0, 35));
                    ImGui::NextColumn();
                    ImGui::PlotLines("##Yaw", tempY, 128, 0, "Yaw (Deg)", -limitDeg, limitDeg, ImVec2(0, 35));
                    ImGui::Columns(1);
                };

                PlotSpringColumns("Translation Follower Oscilloscope", rlTransX, rlTransY, rlTransZ, rl.maxTransLen);
                PlotSpringRotColumns("Rotation Follower Oscilloscope", rlRotR, rlRotP, rlRotY, rl.maxRotLen);
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Stiffness Scaling Matrix ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Stiffness (K) Scaling Matrix:");
                ImGui::Text("  Weight Mult:       %.3fx (Weapon + Arm Armor)", rl.weightMult);
                ImGui::Text("  Stat Mult:         %.3fx (SPECIAL Strength)", rl.statMult);
                ImGui::Text("  Fatigue Mult:      %.3fx (Stamina penalty)", rl.fatigueMult);
                ImGui::Text("  Limb Cond Mult:    %.3fx (Arm/Leg health)", rl.armCondMult);
                ImGui::Text("  Speed penalty:     %.3fx", rl.moveMult);
                ImGui::Text("  Crouch bonus:      %.3fx", rl.crouchMult);
                ImGui::Text("  Power Armor Mult:  %.3fx", rl.powerArmorMult);
                ImGui::Text("  Combat Pressure:   %.3fx", rl.combatPressureMult);

            }

            // ── Speed Lower ──────────────────────────────────────────────────
            if (s_selectedSystemIndex == 23) {
                ImGui::Checkbox("Speed Lower Enabled", &SpeedLower::kEnabled);
                ImGui::Checkbox("Use Pistol-Specific Pose", &SpeedLower::kUsePistolPose);
                ImGui::Separator();

                const auto sl = SpeedLower::GetDebugData();

                ImGui::Text("isPistolEquipped: %s", sl.isPistolEquipped ? "true" : "false");

                // Rolling history buffers
                static float slFactor[128] = { 0.f };
                static float slLateral[128] = { 0.f };
                static int slHistoryIdx = 0;

                // Save to circular buffers
                slFactor[slHistoryIdx]  = sl.lowerFactor;
                slLateral[slHistoryIdx] = sl.strafeLateralFactor;
                slHistoryIdx = (slHistoryIdx + 1) % 128;

                // ── Section 1: Movement & Ready Metrics ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Movement & Ready Metrics:");
                
                ImGui::Text("  Smoothed Speed:    %.2f units/s", sl.smoothedSpeed);
                ImGui::Text("  Speed curve fact:  %.3f", sl.speedFactor);
                ImGui::Text("  Magnitude Mult:    %.3f", sl.magMult);
                
                ImGui::Text("  Fast Raise State:  "); ImGui::SameLine();
                if (sl.fastRaiseActive) {
                    ImGui::TextColored(ImVec4(1.f, 0.5f, 0.f, 1.0f), "Active (Hard Raise)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                ImGui::Text("  Ready target:      %.3f", sl.target);
                ImGui::Text("  Lower factor:      %.3f / 1.000", sl.lowerFactor);
                ImGui::ProgressBar(sl.lowerFactor, ImVec2(-1.f, 15.f));
                ImGui::Spacing();

                // ── Section 2: Spring Physics & deflection bars ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & Deflections:");
                ImGui::Text("  Stiffness (K):     %.2f | Damping (C): %.2f", sl.stiffnessK, sl.dampingC);
                ImGui::Text("  Weight Mult:       %.3fx (Weapon + Arm Armor)", sl.weightMult);
                ImGui::Text("  Stat Mult:         %.3fx (SPECIAL Strength)", sl.statMult);
                ImGui::Text("  Fatigue Mult:      %.3fx (Stamina penalty)", sl.fatigueMult);
                ImGui::Text("  Limb Cond Mult:    %.3fx (Arm health)", sl.armCondMult);
                ImGui::Text("  Crouch bonus:      %.3fx", sl.crouchMult);
                ImGui::Text("  Combat Pressure:   %.3fx", sl.combatPressureMult);
                ImGui::Text("  Power Armor Mult:  %.3fx", sl.powerArmorMult);
                ImGui::Text("  Lower Vel:         %.3f | Strafe Vel:  %.3f", sl.lowerVelocity, sl.strafeLateralVelocity);
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                // Scaled against the real live constants (via DebugData) instead of hardcoded
                // duplicates that can drift out of sync with the source.
                DrawDeflectionBarLocal("Trans X (Lateral Strafe)", sl.strafeLateralFactor, sl.maxStrafeLateral);
                DrawDeflectionBarLocal("Trans Y (Depth Shift)   ", sl.lowerFactor * sl.maxTranslateY, std::abs(sl.maxTranslateY));
                DrawDeflectionBarLocal("Trans Z (Vertical Lower)", sl.lowerFactor * sl.maxTranslateVert, std::abs(sl.maxTranslateVert));
                DrawDeflectionBarLocal("Rot Roll (Tilt Angle)  ", sl.lowerFactor * sl.maxRollAngle, std::abs(sl.maxRollAngle));
                DrawDeflectionBarLocal("Rot Pitch (Pitch Angle)", sl.lowerFactor * sl.maxPitchAngle, std::abs(sl.maxPitchAngle));
                DrawDeflectionBarLocal("Rot Yaw (Left/Right)   ", sl.lowerFactor * sl.maxYawAngle, std::abs(sl.maxYawAngle));
                ImGui::Spacing();

                // ── Section 3: Oscilloscopes ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Ready & Strafe Timelines:");
                
                float tempFact[128], tempLat[128];
                for (int i = 0; i < 128; ++i) {
                    int idx = (slHistoryIdx + i) % 128;
                    tempFact[i] = slFactor[idx];
                    tempLat[i]  = slLateral[idx];
                }

                ImGui::Columns(2, nullptr, false);
                ImGui::PlotLines("##LowerFactor", tempFact, 128, 0, "Lower factor", -0.1f, 1.1f, ImVec2(0, 40));
                ImGui::NextColumn();
                ImGui::PlotLines("##StrafeLateral", tempLat, 128, 0, "Strafe Lateral", -sl.maxStrafeLateral, sl.maxStrafeLateral, ImVec2(0, 40));
                ImGui::Columns(1);

            }

            // ── Strafe Roll ──────────────────────────────────────────────────
            if (s_selectedSystemIndex == 26) {
                ImGui::Checkbox("Strafe Roll Enabled", &StrafeRoll::kEnabled);
                ImGui::Separator();

                const auto sr = StrafeRoll::GetDebugData();

                // Rolling history buffer (Roll angle in degrees)
                static float srHistory[128] = { 0.f };
                static int srHistoryIdx = 0;

                const float radToDeg = MathUtils::RAD_TO_DEG;
                srHistory[srHistoryIdx] = sr.rollAngle * radToDeg;
                srHistoryIdx = (srHistoryIdx + 1) % 128;

                // ── Section 1: Strafe & Roll Metrics ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Strafe & Roll Metrics:");
                
                ImGui::Text("  Strafe Dir (Factor): %+.3f (Left < 0, Right > 0)", sr.rawStrafeFactor);
                ImGui::Text("  Magnitude Mult:      %.3f", sr.magMult);
                ImGui::Text("  Combined Target:     %+.3f", sr.target);
                ImGui::Text("  Smooth Roll Factor:  %+.3f", sr.rollFactor);
                
                // Bidirectional progress bar for roll factor
                float normFactor = std::clamp((sr.rollFactor + 1.5f) / 3.0f, 0.f, 1.f);
                char factorBuf[64];
                std::snprintf(factorBuf, sizeof(factorBuf), "Factor: %+.3f / 1.500", sr.rollFactor);
                ImGui::ProgressBar(normFactor, ImVec2(-1.f, 15.f), factorBuf);
                ImGui::Spacing();

                // ── Section 2: Spring Physics & Deflection ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & Deflection:");
                ImGui::Text("  Stiffness (K):       %.2f | Damping (C): %.2f", sr.stiffnessK, sr.dampingC);
                ImGui::Text("  Roll Velocity:       %.3f rad/s", sr.rollVelocity);
                ImGui::Text("  Max Roll Angle:      %.4f rad (%.2f°)", sr.maxRollAngle, sr.maxRollAngle * radToDeg);
                ImGui::Text("  Current Roll Angle:  %+.4f rad (%+.2f°)", sr.rollAngle, sr.rollAngle * radToDeg);
                
                // Bidirectional progress bar for roll angle (limit maxRollAngle * 1.5f)
                float maxDeg = sr.maxRollAngle * radToDeg * 1.5f;
                float curDeg = sr.rollAngle * radToDeg;
                float normAngle = std::clamp((curDeg + maxDeg) / (2.f * maxDeg), 0.f, 1.f);
                char angleBuf[64];
                std::snprintf(angleBuf, sizeof(angleBuf), "Roll: %+.2f° / %.2f°", curDeg, sr.maxRollAngle * radToDeg);
                ImGui::ProgressBar(normAngle, ImVec2(-1.f, 15.f), angleBuf);
                ImGui::Spacing();

                // ── Section 3: ADS Path Blend ──
                // The total roll above is split between two composition paths (see
                // StrafeRoll::GetNodeContribution): the orbit-pivot path (pivots around the live
                // Weapon node -- correct hip-fire look, but drifts the camera laterally off the
                // weapon's sights) and the legacy camera-local path (pure roll, no drift, needed
                // to keep iron sights aligned in ADS). sr.adsBlend is a critically-damped 0..1
                // spring toward RaiseSuppression::IsADSActive(), so the split eases rather than
                // snapping when ADS toggles.
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "ADS Path Blend (Orbit -> Legacy):");
                ImGui::Text("  ADS Blend:            %.3f (0 = orbit/hip-fire, 1 = legacy/ADS)", sr.adsBlend);
                {
                    const float orbitDeg  = curDeg * (1.f - sr.adsBlend);
                    const float legacyDeg = curDeg * sr.adsBlend;
                    ImGui::Text("  Orbit-Path Share:     %+.2f° (weapon-pivot orbit)", orbitDeg);
                    ImGui::Text("  Legacy-Path Share:    %+.2f° (camera-local, ADS-safe)", legacyDeg);
                }
                char blendBuf[64];
                std::snprintf(blendBuf, sizeof(blendBuf), "ADS Blend: %.2f", sr.adsBlend);
                ImGui::ProgressBar(sr.adsBlend, ImVec2(-1.f, 15.f), blendBuf);
                ImGui::Spacing();

                // ── Section 4: Timeline Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Camera Roll (Tilt) Timeline:");
                
                float tempFact[128];
                for (int i = 0; i < 128; ++i) {
                    tempFact[i] = srHistory[(srHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##CameraRollPlot", tempFact, 128, 0, "Roll Tilt (Degrees)", -maxDeg, maxDeg, ImVec2(-1, 50));

            }

            // ── Crouch Lower ─────────────────────────────────────────────────
            if (s_selectedSystemIndex == 4) {
                ImGui::Checkbox("Crouch Lower Enabled", &CrouchLower::kEnabled);
                ImGui::Separator();

                const auto cl = CrouchLower::GetDebugData();

                // Rolling history buffer
                static float clFactor[128] = { 0.f };
                static int clHistoryIdx = 0;

                clFactor[clHistoryIdx] = cl.crouchFactor;
                clHistoryIdx = (clHistoryIdx + 1) % 128;

                // ── Section 1: Sneak & Ready Metrics ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Sneak & Ready Metrics:");
                
                ImGui::Text("  Sneak Status:      "); ImGui::SameLine();
                if (cl.isCrouching) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Crouching (Sneaking)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Standing");
                }
                
                ImGui::Text("  Magnitude Mult:    %.3f", cl.magMult);
                
                ImGui::Text("  Fast Raise State:  "); ImGui::SameLine();
                if (cl.fastRaiseActive) {
                    ImGui::TextColored(ImVec4(1.f, 0.5f, 0.f, 1.0f), "Active (Hard Raise)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                ImGui::Text("  Ready target:      %.3f", cl.target);
                ImGui::Text("  Lower factor:      %.3f / 1.000", cl.crouchFactor);
                ImGui::ProgressBar(cl.crouchFactor, ImVec2(-1.f, 15.f));
                ImGui::Spacing();

                // ── Section 2: Spring Physics & deflection bars ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & Deflections:");
                ImGui::Text("  Stiffness (K):     %.2f | Damping (C): %.2f", cl.stiffnessK, cl.dampingC);
                ImGui::Text("  Weight Mult:       %.3fx (Weapon + Arm Armor)", cl.weightMult);
                ImGui::Text("  Stat Mult:         %.3fx (SPECIAL Strength)", cl.statMult);
                ImGui::Text("  Fatigue Mult:      %.3fx (Stamina penalty)", cl.fatigueMult);
                ImGui::Text("  Limb Cond Mult:    %.3fx (Arm health)", cl.armCondMult);
                ImGui::Text("  Speed penalty:     %.3fx", cl.moveMult);
                ImGui::Text("  Combat Pressure:   %.3fx", cl.combatPressureMult);
                ImGui::Text("  Power Armor Mult:  %.3fx", cl.powerArmorMult);
                ImGui::Text("  Crouch Velocity:   %.3f", cl.crouchVelocity);
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                // Scaled against the real live constants (via DebugData) instead of hardcoded
                // duplicates that can drift out of sync with the source.
                DrawDeflectionBarLocal("Trans X (Lateral Cant)  ", cl.crouchFactor * cl.maxTranslateX, std::abs(cl.maxTranslateX));
                DrawDeflectionBarLocal("Trans Y (Depth Shift)    ", cl.crouchFactor * cl.maxTranslateY, std::abs(cl.maxTranslateY));
                DrawDeflectionBarLocal("Trans Z (Vertical Lower) ", cl.crouchFactor * cl.maxTranslateVert, std::abs(cl.maxTranslateVert));
                DrawDeflectionBarLocal("Rot Roll (Tilt Angle)    ", cl.crouchFactor * cl.maxRollAngle, std::abs(cl.maxRollAngle));
                DrawDeflectionBarLocal("Rot Pitch (Pitch Angle)  ", cl.crouchFactor * cl.maxPitchAngle, std::abs(cl.maxPitchAngle));
                DrawDeflectionBarLocal("Rot Yaw (Yaw Cant Angle) ", cl.crouchFactor * cl.maxYawAngle, std::abs(cl.maxYawAngle));
                ImGui::Spacing();

                // ── Section 3: Timeline Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Crouch Ready timeline:");
                
                float tempFact[128];
                for (int i = 0; i < 128; ++i) {
                    tempFact[i] = clFactor[(clHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##CrouchFactorPlot", tempFact, 128, 0, "Lower Factor", -0.1f, 1.1f, ImVec2(-1, 50));

            }

            // ── Water Raise ──────────────────────────────────────────────────
            if (s_selectedSystemIndex == 28) {
                ImGui::Checkbox("Water Raise Enabled", &WaterRaise::kEnabled);
                ImGui::Separator();

                const auto wr = WaterRaise::GetDebugData();

                // Rolling history buffers
                static float wrFactor[128] = { 0.f };
                static float wrLevelFactor[128] = { 0.f };
                static int wrHistoryIdx = 0;

                wrFactor[wrHistoryIdx] = wr.raiseFactor;
                wrLevelFactor[wrHistoryIdx] = wr.levelFactor;
                wrHistoryIdx = (wrHistoryIdx + 1) % 128;

                ImGui::Text("  Water Nearby: "); ImGui::SameLine();
                if (wr.haveWater) {
                    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "Yes (height %.2f)", wr.waterHeightGame);
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Text("  Clearance Target: %.2f", WaterRaise::kMuzzleClearanceTarget);

                // Same condition ProximityLower::DoRaycast() uses to suppress ground/water hits —
                // mirrored here (also shown on the Proximity Lower tab) so it's visible from
                // either tab without switching. Keep this expression identical to DoRaycast()'s
                // suppressGroundWater if that logic ever changes.
                const bool proxRaycastConditioning = WaterRaise::IsMuzzleUnderClearance() || WaterRaise::IsActive();
                ImGui::Text("  Proximity Raycast Conditioning: "); ImGui::SameLine();
                if (proxRaycastConditioning) {
                    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "Active");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }
                ImGui::Spacing();

                // ── Node vs Muzzle metrics (side by side via SameLine, not Columns — Columns'
                // 50/50 split fought with the plot below it and forced the whole window wider than
                // necessary). One line each: World Z + Clearance, then Status (folds "resolved" into
                // "No data" rather than a separate line). ──
                const float metricsColWidth = (std::max)(220.f, ImGui::GetContentRegionAvail().x * 0.5f);

                auto DrawSignalStatus = [](bool have, float clearance) {
                    ImGui::Text("  Status: "); ImGui::SameLine();
                    if (!have) {
                        ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No data");
                    } else if (clearance >= WaterRaise::kMuzzleClearanceTarget) {
                        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Above target");
                    } else {
                        ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Below target");
                    }
                };

                ImGui::BeginGroup();
                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Weapon Node (gates Z Offset):");
                ImGui::Text("  World Z %.2f | Clearance %.2f", wr.nodeWorldZ, wr.nodeClearance);
                DrawSignalStatus(wr.haveNode, wr.nodeClearance);
                ImGui::EndGroup();

                ImGui::SameLine(metricsColWidth);

                ImGui::BeginGroup();
                ImGui::TextColored(ImVec4(0.9f, 0.9f, 1.0f, 1.0f), "Muzzle (drives Leveling):");
                ImGui::Text("  World Z %.2f | Clearance %.2f", wr.muzzleWorldZ, wr.clearance);
                DrawSignalStatus(wr.haveMuzzle, wr.clearance);
                ImGui::EndGroup();

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Side-View: Node / Muzzle / Water:");
                {
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    // Full available width instead of a fixed pixel size — a fixed width previously
                    // fought the column split and forced the window wider than necessary to avoid
                    // the plot overlapping the text next to it, even with unused space to its right.
                    ImVec2 size = ImVec2((std::max)(260.f, ImGui::GetContentRegionAvail().x), 160.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();

                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));

                    const float scale = 2.0f; // pixels per game unit
                    const ImVec2 origin = ImVec2(pos.x + 35.f, pos.y + size.y * 0.5f); // Weapon node anchor

                    if (wr.haveNode && wr.haveWater) {
                        // Water shading — fills everything below the water surface line.
                        const float waterRelZ = wr.waterHeightGame - wr.nodeWorldZ;
                        const float waterY = std::clamp(origin.y - waterRelZ * scale, pos.y, pos.y + size.y);
                        draw->AddRectFilled(ImVec2(pos.x, waterY), ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 100, 200, 60));

                        // Clearance target line — solid white, full width.
                        const float targetRelZ = (wr.waterHeightGame + WaterRaise::kMuzzleClearanceTarget) - wr.nodeWorldZ;
                        const float targetY = std::clamp(origin.y - targetRelZ * scale, pos.y, pos.y + size.y);
                        draw->AddLine(ImVec2(pos.x, targetY), ImVec2(pos.x + size.x, targetY), IM_COL32(255, 255, 255, 220), 1.5f);
                        draw->AddText(ImVec2(pos.x + 4.f, targetY - 14.f), IM_COL32(255, 255, 255, 180), "Target");

                        // Node — red filled dot, diagram origin.
                        draw->AddCircleFilled(origin, 4.5f, IM_COL32(255, 70, 70, 255));
                        draw->AddText(ImVec2(origin.x - 10.f, origin.y + 8.f), IM_COL32(255, 120, 120, 220), "Node");

                        if (wr.haveMuzzle) {
                            const float muzzleRelZ = wr.muzzleWorldZ - wr.nodeWorldZ;
                            const ImVec2 muzzlePt(
                                std::clamp(origin.x + wr.nodeMuzzleHorizDist * scale, pos.x, pos.x + size.x),
                                std::clamp(origin.y - muzzleRelZ * scale, pos.y, pos.y + size.y));

                            draw->AddLine(origin, muzzlePt, IM_COL32(200, 200, 200, 200), 1.5f);
                            draw->AddCircle(muzzlePt, 4.5f, IM_COL32(255, 255, 255, 255), 16, 2.f); // hollow
                            draw->AddText(ImVec2(muzzlePt.x + 6.f, muzzlePt.y - 6.f), IM_COL32(230, 230, 230, 220), "Muzzle");
                        }
                    } else {
                        draw->AddText(ImVec2(pos.x + 10.f, pos.y + size.y * 0.5f - 8.f), IM_COL32(150, 150, 150, 200), "No node/water data");
                    }

                    ImGui::Dummy(size);
                }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Spring Physics: one shared spring, two channels (Z offset, leveling) ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics:");
                ImGui::Text("  Stiffness (K) %.2f | Damping (C) %.2f (shared by both channels)", wr.stiffnessK, wr.dampingC);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.4f, 1.0f), "Z Offset (node-gated):");
                ImGui::Text("  Target %.2f | Value %.2f | Velocity %.3f", wr.zTarget, wr.raiseZ, wr.raiseZVelocity);
                ImGui::Text("  Raise Factor %.3f / 1.000 (raiseZ / %.1f)", wr.raiseFactor, WaterRaise::kRaiseZFullPoseRange);
                ImGui::ProgressBar(wr.raiseFactor, ImVec2(-1.f, 15.f));
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.9f, 0.9f, 1.0f, 1.0f), "Leveling (muzzle-driven, capped at level):");
                ImGui::Text("  Target %.3f | Value %.3f | Velocity %.3f", wr.levelFactorTarget, wr.levelFactor, wr.levelFactorVelocity);
                ImGui::ProgressBar(wr.levelFactor, ImVec2(-1.f, 15.f));
                ImGui::Text("  Down Pitch %.2f deg | Applied Correction %.2f deg",
                    wr.downPitch * MathUtils::RAD_TO_DEG, wr.downPitch * wr.levelFactor * MathUtils::RAD_TO_DEG);
                ImGui::Spacing();

                // ── Deflection bars for the remaining 4 DOF ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Remaining Pose Deflections (raiseFactor-scaled):");
                auto DrawDeflectionBarLocalWR = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                DrawDeflectionBarLocalWR("Trans X                  ", wr.raiseFactor * wr.maxTranslateX, std::abs(wr.maxTranslateX));
                DrawDeflectionBarLocalWR("Trans Y                  ", wr.raiseFactor * wr.maxTranslateY, std::abs(wr.maxTranslateY));
                DrawDeflectionBarLocalWR("Rot Roll                 ", wr.raiseFactor * wr.maxRollAngle, std::abs(wr.maxRollAngle));
                DrawDeflectionBarLocalWR("Rot Yaw                  ", wr.raiseFactor * wr.maxYawAngle, std::abs(wr.maxYawAngle));
                ImGui::Spacing();

                // ── Timeline Oscilloscopes ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Raise Factor timeline:");
                float tempFactWR[128];
                for (int i = 0; i < 128; ++i) {
                    tempFactWR[i] = wrFactor[(wrHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##WaterRaiseFactorPlot", tempFactWR, 128, 0, "Raise Factor", -0.1f, 1.1f, ImVec2(-1, 50));

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Level Factor timeline:");
                float tempLevelWR[128];
                for (int i = 0; i < 128; ++i) {
                    tempLevelWR[i] = wrLevelFactor[(wrHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##WaterRaiseLevelFactorPlot", tempLevelWR, 128, 0, "Level Factor", -0.1f, 1.1f, ImVec2(-1, 50));
            }

            // ── Pitch Leveling ───────────────────────────────────────────────
            if (s_selectedSystemIndex == 16) {
                ImGui::Checkbox("Pitch Leveling Enabled", &PitchLeveling::kEnabled);
                ImGui::Separator();

                const auto pl = PitchLeveling::GetDebugData();

                static float plBlendHistory[128] = { 0.f };
                static int plHistoryIdx = 0;
                plBlendHistory[plHistoryIdx] = pl.levelBlend;
                plHistoryIdx = (plHistoryIdx + 1) % 128;

                ImGui::Text("  Suppressed (ADS): "); ImGui::SameLine();
                if (pl.suppressedADS) {
                    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Yes");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Text("  Suppressed (Movement - strafe reversal / crouch): "); ImGui::SameLine();
                if (pl.suppressedMovement) {
                    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Yes");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Text("  Suppressed (Firing): "); ImGui::SameLine();
                if (pl.suppressedFire) {
                    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Yes");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Text("  Suppressed (Water - WaterRaise correction >= candidate): "); ImGui::SameLine();
                if (pl.suppressedWater) {
                    ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Yes");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Text("  Excludes Ground/Water Raycast (ProximityLower, steep pitch): "); ImGui::SameLine();
                if (PitchLeveling::ShouldExcludeGroundFromProximity()) {
                    ImGui::TextColored(ImVec4(0.2f, 0.6f, 1.0f, 1.0f), "Yes");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Camera Pitch:");
                ImGui::Text("  Live %.2f deg | Window +/-%.1f deg | Max +/-%.1f deg",
                    pl.cameraPitchDeg, pl.windowDeg, pl.maxPitchDeg);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics:");
                ImGui::Text("  Stiffness (K) %.2f | Damping (C) %.2f", pl.stiffnessK, pl.dampingC);
                ImGui::Text("  Ramp Target %.3f | Level Blend %.3f | Velocity %.3f",
                    pl.rampTarget, pl.levelBlend, pl.levelBlendVelocity);
                ImGui::ProgressBar(pl.levelBlend, ImVec2(-1.f, 15.f));
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.9f, 0.9f, 1.0f, 1.0f), "Applied Correction (capped by Min Follow Frac):");
                ImGui::Text("  Min Follow Frac %.2f | Applied Correction %.2f deg", pl.minFollowFrac, pl.appliedCorrectionDeg);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Level Blend timeline:");
                float tempBlendPL[128];
                for (int i = 0; i < 128; ++i) {
                    tempBlendPL[i] = plBlendHistory[(plHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##PitchLevelBlendPlot", tempBlendPL, 128, 0, "Level Blend", -0.1f, 1.1f, ImVec2(-1, 50));
            }

            // ── Lean Positioning ─────────────────────────────────────────────
            if (s_selectedSystemIndex == 13) {
                ImGui::Checkbox("Lean Positioning Enabled", &LeanPositioning::kEnabled);
                ImGui::Separator();

                const auto lp = LeanPositioning::GetDebugData();

                // Rolling history buffer
                static float lpFactor[128] = { 0.f };
                static int lpHistoryIdx = 0;

                lpFactor[lpHistoryIdx] = lp.factor;
                lpHistoryIdx = (lpHistoryIdx + 1) % 128;

                const float radToDeg = MathUtils::RAD_TO_DEG;

                // ── Section 1: Leaning & Fade Metrics ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Leaning & Fade Metrics:");
                
                ImGui::Text("  Camera Lean Roll:  %+.2f° (Limit: %.1f°)", lp.currentLeanRoll * radToDeg, lp.leanMaxRad * radToDeg);
                ImGui::Text("  Target Factor:     %+.3f (Left < 0, Right > 0)", lp.target);
                
                // Bidirectional progress bar for springOffset
                float normSpring = std::clamp((lp.springOffset + 1.1f) / 2.2f, 0.f, 1.f);
                char springBuf[64];
                std::snprintf(springBuf, sizeof(springBuf), "Spring Offset: %+.3f", lp.springOffset);
                ImGui::ProgressBar(normSpring, ImVec2(-1.f, 15.f), springBuf);
                ImGui::Spacing();

                ImGui::Text("  Proximity Fade:    %.3f (Active when too close to obstacles)", lp.proxFade);
                ImGui::Text("  Relaxed Lower Fade: %.3f (Active when gun lowered)", lp.relaxedFade);
                
                // Bidirectional progress bar for final factor
                float normFactor = std::clamp((lp.factor + 1.1f) / 2.2f, 0.f, 1.f);
                char factorBuf[64];
                std::snprintf(factorBuf, sizeof(factorBuf), "Final Factor: %+.3f", lp.factor);
                ImGui::ProgressBar(normFactor, ImVec2(-1.f, 15.f), factorBuf);
                ImGui::Spacing();

                // ── Section 2: Spring Physics & Deflection ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & deflection offsets:");
                ImGui::Text("  Stiffness (K):     %.2f | Damping (C): %.2f", lp.stiffnessK, lp.dampingC);
                ImGui::Text("  Lean Velocity:     %.3f", lp.springVelocity);
                ImGui::Text("  Fidget Speed:      %.3f | Armed: %s", lp.leanSpeed, lp.fidgetWasMoving ? "yes" : "no");
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                // Scaled against the real live constants (via DebugData) instead of hardcoded
                // duplicates — Right/Left are exact negatives by design, see LeanPositioning.h.
                DrawDeflectionBarLocal("Trans X (Lateral Shift) ", lp.factor * lp.maxTransX, std::abs(lp.maxTransX));
                DrawDeflectionBarLocal("Trans Y (Depth Shift)   ", lp.factor * lp.maxTransY, std::abs(lp.maxTransY));
                DrawDeflectionBarLocal("Trans Z (Vertical Lower)", lp.factor * lp.maxTransZ, std::abs(lp.maxTransZ));
                DrawDeflectionBarLocal("Rot Roll (Cant Angle)   ", lp.factor * lp.maxRollAngle * radToDeg, std::abs(lp.maxRollAngle) * radToDeg);
                DrawDeflectionBarLocal("Rot Pitch (Pitch Angle) ", lp.factor * lp.maxPitchAngle * radToDeg, std::abs(lp.maxPitchAngle) * radToDeg);
                DrawDeflectionBarLocal("Rot Yaw (Yaw Cant Angle)", lp.factor * lp.maxYawAngle * radToDeg, std::abs(lp.maxYawAngle) * radToDeg);
                ImGui::Spacing();

                // ── Section 3: Timeline Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Final Lean Cant timeline:");
                
                float tempFact[128];
                for (int i = 0; i < 128; ++i) {
                    tempFact[i] = lpFactor[(lpHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##LeanFactorPlot", tempFact, 128, 0, "Lean factor", -1.1f, 1.1f, ImVec2(-1, 50));

            }

            // ── Look Inertia ─────────────────────────────────────────────────
            if (s_selectedSystemIndex == 14) {
                ImGui::Checkbox("Look Inertia Enabled", &LookInertia::kEnabled);
                ImGui::Separator();

                const auto li = LookInertia::GetDebugData();

                // Rolling history buffers (degrees)
                static float liYawRot[128] = { 0.f }, liPitchRot[128] = { 0.f };
                static int liHistoryIdx = 0;

                const float radToDeg = MathUtils::RAD_TO_DEG;

                liYawRot[liHistoryIdx]     = li.yawRotOffset * radToDeg;
                liPitchRot[liHistoryIdx]   = li.pitchRotOffset * radToDeg;
                liHistoryIdx = (liHistoryIdx + 1) % 128;

                ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "Mode: %s",
                    li.mode == LookInertia::Mode::kBodycam ? "Bodycam (world lags, viewmodel locked)" : "Conventional (viewmodel lags)");
                ImGui::Spacing();

                // ── Section 1: Sampled Look Velocity ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Sampled Look Velocity:");
                ImGui::Text("  Yaw Vel (raw):    %+.3f rad/s | (smoothed): %+.3f rad/s", li.yawVelRaw, li.yawVelSmoothed);
                ImGui::Text("  Pitch Vel (raw):  %+.3f rad/s | (smoothed): %+.3f rad/s", li.pitchVelRaw, li.pitchVelSmoothed);
                ImGui::Spacing();

                // ── Section 2: Spring Physics & Scaling ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics & Scaling:");
                const bool liStatIsAgility = li.mode == LookInertia::Mode::kBodycam;
                ImGui::Text("  Magnitude Mult (total): %.3fx", li.magnitudeMult);
                ImGui::Text("    Weight:          %.3fx", li.weightMult);
                ImGui::Text("    %s:             %.3fx", liStatIsAgility ? "Agility" : "Strength", li.statMult);
                ImGui::Text("    Fatigue:         %.3fx", li.fatigueMult);
                ImGui::Text("    Arm Condition:   %.3fx", li.condMult);
                ImGui::Text("    Movement:        %.3fx", li.moveMult);
                ImGui::Text("    Crouch:          %.3fx", li.crouchMult);
                ImGui::Text("    Combat Pressure: %.3fx", li.combatPressureMult);
                ImGui::Text("    Power Armor:     %.3fx", li.powerArmorMult);
                ImGui::Text("    ADS:             %.3fx", li.adsMult);
                ImGui::Text("  Effective Stiffness (K): %.2f | Damping (C): %.2f  [Yaw]", li.stiffnessK, li.dampingC);
                ImGui::Text("  Effective Stiffness (K): %.2f | Damping (C): %.2f  [Pitch]", li.pitchStiffnessK, li.pitchDampingC);
                if (li.mode == LookInertia::Mode::kBodycam) {
                    ImGui::Text("  Effective Stiffness (K): %.2f | Damping (C): %.2f  [Roll]", li.rollStiffnessK, li.rollDampingC);
                }
                ImGui::Text("  Stiffness Mult (total): %.3fx", li.stiffnessScale);
                ImGui::Text("    Weight:          %.3fx", li.stiffnessWeightMult);
                ImGui::Text("    %s:             %.3fx", liStatIsAgility ? "Agility" : "Strength", li.stiffnessStatMult);
                ImGui::Text("    Fatigue:         %.3fx", li.stiffnessFatigueMult);
                ImGui::Text("    Arm Condition:   %.3fx", li.stiffnessCondMult);
                ImGui::Text("    Movement:        %.3fx", li.stiffnessMoveMult);
                ImGui::Text("    Crouch:          %.3fx", li.stiffnessCrouchMult);
                ImGui::Text("    Combat Pressure: %.3fx", li.stiffnessCombatPressureMult);
                ImGui::Text("    Power Armor:     %.3fx", li.stiffnessPowerArmorMult);
                if (li.mode == LookInertia::Mode::kBodycam) {
                    ImGui::Text("    Velocity (lerp %.2f): %.3fx  [yaw/pitch only, not roll]", li.velocityLerp, li.stiffnessVelocityMult);
                }
                ImGui::Text("  Fidget Speed:      %.3f rad/s | Armed: %s", li.fidgetSpeed, li.fidgetWasMoving ? "yes" : "no");
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                    float norm = (maxOffset > 0.f) ? std::clamp((offset + maxOffset) / (2.f * maxOffset), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.3f / %.3f", label, offset, maxOffset);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };

                LookInertia::Mode liMode = LookInertia::GetMode();
                const bool liIsBodycam = liMode == LookInertia::Mode::kBodycam;

                DrawDeflectionBarLocal("Rot Yaw (deg)    ", li.yawRotOffset * radToDeg, li.maxAngle * radToDeg);
                DrawDeflectionBarLocal("Rot Pitch (deg)  ", li.pitchRotOffset * radToDeg, li.maxAngle * radToDeg);
                if (liIsBodycam) {
                    const auto liParamsForRoll = LookInertia::GetParams();
                    DrawDeflectionBarLocal("Rot Roll (deg)   ", li.rollRotOffset * radToDeg, liParamsForRoll.maxRollAngle * radToDeg);
                }
                ImGui::Spacing();

                if (li.bodycamInADSEnabled && !liIsBodycam) {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "ADS Bodycam Blend:");
                    ImGui::Text("  Blend Weight: %.3f", li.bodycamBlendWeight);
                    ImGui::ProgressBar(li.bodycamBlendWeight, ImVec2(-1.f, 15.f));
                    ImGui::Text("  Bodycam-sim offsets (yaw/pitch/roll): %+.3f / %+.3f / %+.3f deg",
                        li.adsBodycamYawOffset * radToDeg, li.adsBodycamPitchOffset * radToDeg, li.adsBodycamRollOffset * radToDeg);
                    ImGui::Spacing();
                }

                // ── Section 2a: Mode ──
                bool liModeChanged = false;
                if (ImGui::RadioButton("Conventional", liMode == LookInertia::Mode::kConventional)) {
                    LookInertia::SetMode(LookInertia::Mode::kConventional);
                    liModeChanged = true;
                }
                ImGui::SameLine();
                if (ImGui::RadioButton("Bodycam", liMode == LookInertia::Mode::kBodycam)) {
                    LookInertia::SetMode(LookInertia::Mode::kBodycam);
                    liModeChanged = true;
                }
                ImGui::Spacing();

                bool liBodycamInADS = LookInertia::GetBodycamInADS();
                ImGui::BeginDisabled(liIsBodycam); // no-op when base mode is already Bodycam
                if (ImGui::Checkbox("Use Bodycam feel while ADS (Conventional base mode only)", &liBodycamInADS)) {
                    LookInertia::SetBodycamInADS(liBodycamInADS);
                }
                ImGui::EndDisabled();
                if (liIsBodycam) {
                    ImGui::TextDisabled("  (no-op: base mode is already Bodycam)");
                }
                ImGui::Spacing();

                // ── Section 2b: Live Tuning ──
                if (ImGui::CollapsingHeader("Tuning (live, no rebuild needed)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    static LookInertia::Params s_liParams = LookInertia::GetParams();
                    static bool s_liParamsInit = false;
                    if (!s_liParamsInit || liModeChanged) {
                        s_liParams = LookInertia::GetParams();
                        s_liParamsInit = true;
                    }

                    // Degree-facing slider for a radian-backed field — routes through the same
                    // MathUtils::DegToRad/RadToDeg conversion used by every degree-authored tuning
                    // constant elsewhere, instead of ImGui::SliderAngle's own separate internal
                    // deg/rad math.
                    auto DegSlider = [](const char* label, float* radValue, float minDeg, float maxDeg) {
                        float deg = MathUtils::RadToDeg(*radValue);
                        const bool changed = ImGui::SliderFloat(label, &deg, minDeg, maxDeg, "%.2f deg");
                        if (changed) *radValue = MathUtils::DegToRad(deg);
                        return changed;
                    };

                    bool changed = false;
                    if (!liIsBodycam) {
                        changed |= DegSlider("Rot Gain (deg per rad/s)", &s_liParams.rotGain, 0.f, 60.f);
                    }
                    changed |= DegSlider("Max Angle", &s_liParams.maxAngle, 0.f, 45.f);
                    changed |= ImGui::SliderFloat("Yaw Spring Stiffness (K)", &s_liParams.springK, 1.f, 1000.f, "%.1f");
                    changed |= ImGui::SliderFloat("Yaw Damping (zeta)", &s_liParams.dampingMult, 0.1f, 3.f, "%.2f");
                    changed |= ImGui::SliderFloat("Pitch Spring Stiffness (K)", &s_liParams.pitchSpringK, 1.f, 1000.f, "%.1f");
                    changed |= ImGui::SliderFloat("Pitch Damping (zeta)", &s_liParams.pitchDampingMult, 0.1f, 3.f, "%.2f");
                    changed |= ImGui::SliderFloat("Max Angular Velocity (rad/s)", &s_liParams.maxAngularVelocity, 1.f, 60.f, "%.1f");
                    changed |= ImGui::SliderFloat("Velocity Smoothing Tau (s)", &s_liParams.velocitySmoothingTau, 0.001f, 0.5f, "%.3f");
                    if (liIsBodycam) {
                        changed |= ImGui::SliderFloat("Input Delay (s)", &s_liParams.inputDelay, 0.f, 0.5f, "%.3f");
                        changed |= DegSlider("Roll Gain (deg per rad/s)", &s_liParams.rollGain, 0.f, 60.f);
                        changed |= DegSlider("Max Roll Angle", &s_liParams.maxRollAngle, 0.f, 45.f);
                        changed |= ImGui::SliderFloat("Roll Spring Stiffness (K)", &s_liParams.rollSpringK, 1.f, 1000.f, "%.1f");
                        changed |= ImGui::SliderFloat("Roll Damping (zeta)", &s_liParams.rollDampingMult, 0.1f, 3.f, "%.2f");
                        changed |= ImGui::SliderFloat("Viewmodel Smoothing K (jitter filter)", &s_liParams.viewmodelSmoothingK, 10.f, 2000.f, "%.0f");
                        changed |= ImGui::SliderFloat("Stiff Velocity Curve Exponent (yaw/pitch only)", &s_liParams.stiffVelocityCurveExp, 0.2f, 6.f, "%.2f");
                        changed |= ImGui::SliderFloat("Velocity Stiffness Ref Speed (rad/s)", &s_liParams.velocityStiffnessRefSpeed, 0.5f, 20.f, "%.2f");
                        changed |= ImGui::SliderFloat("Velocity Stiffness Floor", &s_liParams.velocityStiffnessFloor, 0.001f, 0.5f, "%.3f");
                        changed |= ImGui::SliderFloat("Velocity Stiffness Attack Tau (s)", &s_liParams.velocityStiffnessAttackTau, 0.005f, 0.3f, "%.3f");
                        changed |= ImGui::SliderFloat("Velocity Stiffness Release Tau (s)", &s_liParams.velocityStiffnessReleaseTau, 0.01f, 0.5f, "%.3f");
                    }
                    ImGui::Spacing();
                    ImGui::TextDisabled("Magnitude scaling (independent from stiffness below):");
                    changed |= ImGui::SliderFloat("Mag Weight Penalty Frac", &s_liParams.magWeightPenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Mag Fatigue Penalty Frac", &s_liParams.magFatiguePenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Mag Arm Condition Penalty Frac", &s_liParams.magArmConditionPenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat(liIsBodycam ? "Mag Agility Bonus Frac" : "Mag Strength Bonus Frac", &s_liParams.magStatBonusFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Mag Move Penalty Frac", &s_liParams.magMovePenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Mag Crouch Bonus Frac", &s_liParams.magCrouchBonusFrac, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat(liIsBodycam ? "Mag Combat Pressure Bonus Frac" : "Mag Combat Pressure Penalty Frac", &s_liParams.magCombatPressureFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Mag Power Armor Bonus Frac", &s_liParams.magPowerArmorBonusFrac, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("ADS Mult", &s_liParams.adsMult, 0.f, 1.f, "%.2f");

                    ImGui::Spacing();
                    ImGui::TextDisabled("Stiffness scaling (independent from magnitude above):");
                    changed |= ImGui::SliderFloat("Stiff Weight Penalty Frac", &s_liParams.stiffWeightPenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Stiff Fatigue Penalty Frac", &s_liParams.stiffFatiguePenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Stiff Arm Condition Penalty Frac", &s_liParams.stiffArmConditionPenaltyFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat(liIsBodycam ? "Stiff Agility Bonus Frac" : "Stiff Strength Bonus Frac", &s_liParams.stiffStatBonusFrac, 0.f, 2.f, "%.2f");
                    changed |= ImGui::SliderFloat("Stiff Move Penalty Frac", &s_liParams.stiffMovePenaltyFrac, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Stiff Crouch Bonus Frac", &s_liParams.stiffCrouchBonusFrac, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat(liIsBodycam ? "Stiff Combat Pressure Bonus Frac" : "Stiff Combat Pressure Penalty Frac", &s_liParams.stiffCombatPressureFrac, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Stiff Power Armor Bonus Frac", &s_liParams.stiffPowerArmorBonusFrac, 0.f, 1.f, "%.2f");

                    if (changed) {
                        LookInertia::SetParams(s_liParams);
                    }

                    if (ImGui::Button("Reset to Defaults")) {
                        LookInertia::SetMode(LookInertia::GetMode());
                        s_liParams = LookInertia::GetParams();
                    }
                }
                ImGui::Spacing();

                // ── Section 3: Timeline Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Rotation Lag Timeline:");
                float tempYawRot[128], tempPitchRot[128];
                for (int i = 0; i < 128; ++i) {
                    tempYawRot[i]   = liYawRot[(liHistoryIdx + i) % 128];
                    tempPitchRot[i] = liPitchRot[(liHistoryIdx + i) % 128];
                }
                float maxDeg = li.maxAngle * radToDeg;
                ImGui::Columns(2, nullptr, false);
                ImGui::PlotLines("##LookYawRotPlot", tempYawRot, 128, 0, liIsBodycam ? "Yaw+Roll (deg)" : "Yaw (deg)", -maxDeg, maxDeg, ImVec2(-1, 40));
                ImGui::NextColumn();
                ImGui::PlotLines("##LookPitchRotPlot", tempPitchRot, 128, 0, "Pitch (deg)", -maxDeg, maxDeg, ImVec2(-1, 40));
                ImGui::Columns(1);
            }

            // ── Weapon Drift ─────────────────────────────────────────────────
            if (s_selectedSystemIndex == 29) {
                ImGui::Checkbox("Weapon Drift Enabled", &WeaponDrift::kEnabled);
                ImGui::Separator();

                const auto wd = WeaponDrift::GetDebugData();

                // Rolling waveform history buffers (normalized to max value)
                static float driftHistX[128] = { 0.f }, driftHistY[128] = { 0.f }, driftHistZ[128] = { 0.f };
                static float driftHistR[128] = { 0.f }, driftHistP[128] = { 0.f }, driftHistYaw[128] = { 0.f };
                static int driftHistIdx = 0;

                driftHistX[driftHistIdx] = wd.x.maxVal > 0.f ? wd.x.currentVal / wd.x.maxVal : 0.f;
                driftHistY[driftHistIdx] = wd.y.maxVal > 0.f ? wd.y.currentVal / wd.y.maxVal : 0.f;
                driftHistZ[driftHistIdx] = wd.z.maxVal > 0.f ? wd.z.currentVal / wd.z.maxVal : 0.f;
                driftHistR[driftHistIdx] = wd.roll.maxVal > 0.f ? wd.roll.currentVal / wd.roll.maxVal : 0.f;
                driftHistP[driftHistIdx] = wd.pitch.maxVal > 0.f ? wd.pitch.currentVal / wd.pitch.maxVal : 0.f;
                driftHistYaw[driftHistIdx] = wd.yaw.maxVal > 0.f ? wd.yaw.currentVal / wd.yaw.maxVal : 0.f;
                driftHistIdx = (driftHistIdx + 1) % 128;

                const float radToDeg = MathUtils::RAD_TO_DEG;

                auto DrawSlideGauge = [](const char* name, float val, float maxVal, ImU32 col, bool vertical) {
                    ImGui::Text("%s: %.3f / %.3f", name, val, maxVal);
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = vertical ? ImVec2(40.f, 80.f) : ImVec2(180.f, 30.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    
                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));
                    
                    // Nominal line (Center)
                    if (vertical) {
                        float mid_y = pos.y + size.y * 0.5f;
                        draw->AddLine(ImVec2(pos.x, mid_y), ImVec2(pos.x + size.x, mid_y), IM_COL32(90, 90, 90, 255), 1.0f);
                        
                        // Value dot
                        float norm = maxVal > 0.f ? std::clamp(val / maxVal, -1.f, 1.f) : 0.f;
                        float cur_y = mid_y - norm * (size.y * 0.5f - 4.f);
                        draw->AddCircleFilled(ImVec2(pos.x + size.x * 0.5f, cur_y), 4.5f, col);
                    } else {
                        float mid_x = pos.x + size.x * 0.5f;
                        draw->AddLine(ImVec2(mid_x, pos.y), ImVec2(mid_x, pos.y + size.y), IM_COL32(90, 90, 90, 255), 1.0f);
                        
                        // Value dot
                        float norm = maxVal > 0.f ? std::clamp(val / maxVal, -1.f, 1.f) : 0.f;
                        float cur_x = mid_x + norm * (size.x * 0.5f - 4.f);
                        draw->AddCircleFilled(ImVec2(cur_x, pos.y + size.y * 0.5f), 4.5f, col);
                    }
                    ImGui::Dummy(size);
                };

                auto DrawDialGauge = [](const char* name, float angleRad, float maxAngleRad) {
                    float angleDeg = angleRad * (MathUtils::RAD_TO_DEG);
                    float maxDeg = maxAngleRad * (MathUtils::RAD_TO_DEG);
                    ImGui::Text("%s: %.2f° / %.2f°", name, angleDeg, maxDeg);
                    
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(80.f, 80.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    
                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));
                    
                    ImVec2 center = ImVec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
                    float radius = size.x * 0.4f;
                    
                    // Dial outline
                    draw->AddCircle(center, radius, IM_COL32(80, 80, 80, 255), 32, 1.0f);
                    
                    // Center tick
                    draw->AddCircleFilled(center, 2.f, IM_COL32(150, 150, 150, 255));

                    // Needle pointer (Angle displacement theta)
                    float s = std::sin(angleRad);
                    float c = std::cos(angleRad);
                    ImVec2 needle = ImVec2(center.x + radius * s, center.y - radius * c);
                    draw->AddLine(center, needle, IM_COL32(0, 192, 255, 255), 2.0f);
                    
                    ImGui::Dummy(size);
                };

                auto DrawArcGauge = [](const char* name, float angleRad, float maxAngleRad, bool vertical) {
                    float angleDeg = angleRad * (MathUtils::RAD_TO_DEG);
                    float maxDeg = maxAngleRad * (MathUtils::RAD_TO_DEG);
                    ImGui::Text("%s: %.2f° / %.2f°", name, angleDeg, maxDeg);
                    
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(80.f, 80.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();
                    
                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));
                    
                    ImVec2 center = ImVec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
                    float radius = size.x * 0.4f;

                    // Draw reference arc
                    if (vertical) {
                        draw->AddLine(ImVec2(center.x, center.y - radius), ImVec2(center.x, center.y + radius), IM_COL32(60, 60, 60, 255), 1.0f);
                        
                        float norm = maxAngleRad > 0.f ? std::clamp(angleRad / maxAngleRad, -1.f, 1.f) : 0.f;
                        float cur_y = center.y - norm * radius;
                        draw->AddTriangleFilled(
                            ImVec2(center.x - 6.f, cur_y),
                            ImVec2(center.x + 6.f, cur_y),
                            ImVec2(center.x, cur_y - 8.f * (norm >= 0.f ? 1.f : -1.f)),
                            IM_COL32(0, 192, 255, 255));
                    } else {
                        draw->AddLine(ImVec2(center.x - radius, center.y), ImVec2(center.x + radius, center.y), IM_COL32(60, 60, 60, 255), 1.0f);
                        
                        float norm = maxAngleRad > 0.f ? std::clamp(angleRad / maxAngleRad, -1.f, 1.f) : 0.f;
                        float cur_x = center.x + norm * radius;
                        draw->AddTriangleFilled(
                            ImVec2(cur_x, center.y - 6.f),
                            ImVec2(cur_x, center.y + 6.f),
                            ImVec2(cur_x + 8.f * (norm >= 0.f ? 1.f : -1.f), center.y),
                            IM_COL32(0, 192, 255, 255));
                    }
                    
                    ImGui::Dummy(size);
                };

                // ── Section 1: ADS Faders & Spawn blend ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Faders & Spawn blend:");
                
                ImGui::Text("  Spawn Blend:       %.3f / 1.000", wd.blendFactor);
                ImGui::ProgressBar(wd.blendFactor, ImVec2(-1.f, 12.f));

                ImGui::Text("  ADS Fade Recovery: %.3f / 1.000 (Timer: %.2fs)", wd.adsFade, wd.adsProgress * 1.5f);
                ImGui::ProgressBar(wd.adsFade, ImVec2(-1.f, 12.f));
                ImGui::Text("  Ramp Fraction:     %.2f%% (Trapezoid ramp width)", wd.rampFraction * 100.f);
                ImGui::Text("  Fidget Cooldown:   %.2fs remaining (shared across all 6 axes)", wd.fidgetCooldownTimer);
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: 6 2D Visual Gauges ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Dynamic 6-Channel Visuals (Deviation from nominal 0):");
                
                ImGui::Columns(2, nullptr, false);
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Translation Displacements (Game Units):");
                
                DrawSlideGauge("Trans X (Lateral)  ", wd.x.currentVal, wd.x.maxVal, IM_COL32(0, 192, 255, 255), false);
                DrawSlideGauge("Trans Y (Depth)    ", wd.y.currentVal, wd.y.maxVal, IM_COL32(0, 255, 120, 255), false);
                DrawSlideGauge("Trans Z (Vertical) ", wd.z.currentVal, wd.z.maxVal, IM_COL32(255, 220, 0, 255), true);
                
                ImGui::NextColumn();
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Rotation Displacements (theta Degrees):");
                
                DrawDialGauge("Rot Roll (Cant Dial)  ", wd.roll.currentVal, wd.roll.maxVal);
                DrawArcGauge("Rot Pitch (Up/Down)  ", wd.pitch.currentVal, wd.pitch.maxVal, true);
                DrawArcGauge("Rot Yaw (Left/Right) ", wd.yaw.currentVal, wd.yaw.maxVal, false);
                
                ImGui::Columns(1);
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: 6-Axis Waveform Oscilloscopes ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "6-Axis Waveform Plots (Trapezoidal rounded corners):");

                auto PlotWaveformRow = [&](const char* label, const float* hist, const WeaponDrift::AxisData& ax, bool isRot) {
                    ImGui::Text("%s:", label);
                    ImGui::Text("  Cycle Time:  %.1fs (%.3f Hz)", 1.f / ax.freq, ax.freq);
                    ImGui::Text("  Target/Timer: %.1fs / %.1fs left", 1.f / ax.targetFreq, ax.timer);
                    
                    float temp[128];
                    for (int i = 0; i < 128; ++i) {
                        temp[i] = hist[(driftHistIdx + i) % 128];
                    }
                    char graphLabel[64];
                    std::snprintf(graphLabel, sizeof(graphLabel), "Offset (Max: %.3f%s)", ax.maxVal * (isRot ? radToDeg : 1.f), isRot ? "°" : "u");
                    ImGui::PlotLines("##Wave", temp, 128, 0, graphLabel, -1.1f, 1.1f, ImVec2(-1, 35));
                    ImGui::Spacing();
                };

                ImGui::Columns(2, nullptr, false);
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Translation Waveforms:");
                PlotWaveformRow("X Axis (Lateral)", driftHistX, wd.x, false);
                PlotWaveformRow("Y Axis (Depth)", driftHistY, wd.y, false);
                PlotWaveformRow("Z Axis (Vertical)", driftHistZ, wd.z, false);

                ImGui::NextColumn();
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Rotation Waveforms:");
                PlotWaveformRow("Roll Axis (Cant)", driftHistR, wd.roll, true);
                PlotWaveformRow("Pitch Axis (Look U/D)", driftHistP, wd.pitch, true);
                PlotWaveformRow("Yaw Axis (Look L/R)", driftHistYaw, wd.yaw, true);
                ImGui::Columns(1);

            }

            // ── Clip Speed ───────────────────────────────────────────────────
            if (s_selectedSystemIndex == 2) {
                ImGui::Checkbox("Clip Speed Enabled", &ClipSpeed::kEnabled);
                ImGui::Separator();

                const auto pd = ClipSpeed::GetDebugData();

                // ── Section 1: Active Animation States ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Havok Playback Speed Modulations:");

                auto DrawClipStateLocal = [](const char* name, bool active, float timer, float duration, float progress, float speedMult) {
                    ImGui::Text("%s:", name); ImGui::SameLine();
                    if (active) {
                        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Active");
                        ImGui::Text("  Time: %.2fs / %.2fs | Speed Mult: %.3fx", timer, duration, speedMult);
                        ImGui::ProgressBar(progress, ImVec2(-1.f, 15.f));
                    } else {
                        ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                    }
                    ImGui::Spacing();
                };

                DrawClipStateLocal("Weapon Draw (Equip)", pd.drawActive, pd.drawTimer, pd.drawDuration, pd.drawProgress, pd.drawSpeedMult);
                DrawClipStateLocal("Weapon Sheathe (Unequip)", pd.sheatheActive, pd.sheatheTimer, pd.sheatheDuration, pd.sheatheProgress, pd.sheatheSpeedMult);
                if (pd.drawActive || pd.sheatheActive) {
                    ImGui::Text("  Draw/Sheathe Dips Active: %d", pd.drawDipCount);
                }
                DrawClipStateLocal("Bolt Cycle (Chambering)", pd.chamberActive, pd.chamberTimer, pd.chamberDuration, pd.chamberProgress, pd.chamberSpeedMult);
                ImGui::Text("  Chamber Dips Active: %d", pd.chamberDipCount);
                {
                    int armedCount = 0;
                    for (bool armed : pd.chamberReversalPointArmed) {
                        armedCount += armed ? 1 : 0;
                    }
                    ImGui::Text("  Chamber Reversal Points: %zu found, %d armed this cycle",
                        pd.chamberReversalPointProgress.size(), armedCount);
                }
                if (pd.chamberReversalActive) {
                    ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "  Chamber Reversal: ACTIVE");
                }
                DrawClipStateLocal("Magazine Reload", pd.reloadActive, pd.reloadTimer, pd.reloadDuration, pd.reloadProgress, pd.reloadSpeedMult);

                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Emergent Window (K) Scaling ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Emergent Window Midpoint (K) Parameters:");

                const bool isChamberOrReload = pd.chamberActive || pd.reloadActive;
                const float wPenalty = 0.15f;
                const float aWeightPenalty = 0.10f;
                const float mPenalty = isChamberOrReload ? 0.125f : 0.20f;
                const float fPenalty = isChamberOrReload ? 0.20f : 0.25f;
                const float aCondPenalty = isChamberOrReload ? 0.25f : 0.30f;
                const float sBonus = isChamberOrReload ? 0.10f : 0.15f;
                const float cBonus = 0.10f;
                const float cpPenalty = isChamberOrReload ? 0.15f : 0.20f;
                const float paBonus = isChamberOrReload ? 0.08f : 0.10f;

                ImGui::Text("  Base Window:        0.010");
                ImGui::Text("  Weapon Weight:      %.3f (Penalty: +%.3f)", pd.weaponWeightLerp, pd.weaponWeightLerp * wPenalty);
                ImGui::Text("  Arm Armor Weight:   %.3f (Penalty: +%.3f)", pd.armArmorWeightLerp, pd.armArmorWeightLerp * aWeightPenalty);
                ImGui::Text("  Movement Speed:     %.3f (Penalty: +%.3f)", pd.speedFactor, pd.speedFactor * mPenalty);
                ImGui::Text("  Fatigue AP Level:   %.3f (Penalty: +%.3f)", pd.apRatio, (1.f - pd.apRatio) * fPenalty);
                ImGui::Text("  Arm Condition:      %.3f (Penalty: +%.3f)", pd.armCondition, (1.f - pd.armCondition) * aCondPenalty);
                ImGui::Text("  Strength Stat:      %.3f (Bonus:   -%.3f)", pd.strengthBonus, pd.strengthBonus * sBonus);
                ImGui::Text("  Crouch State:       %s (Bonus:   -%.3f)", pd.crouchActive ? "Crouching" : "Standing", pd.crouchActive ? cBonus : 0.f);
                ImGui::Text("  Combat Pressure:    %.3f (Penalty: +%.3f)", pd.combatPressure, pd.combatPressure * cpPenalty);
                ImGui::Text("  Power Armor:        %s (Bonus:   -%.3f)", pd.inPowerArmor ? "Yes" : "No", pd.inPowerArmor ? paBonus : 0.f);
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "  Emergent Window (K) [Draw/Sheathe/Chamber only]: %.3f", pd.rampWindowK);
                if (pd.adsReloadActive) {
                    ImGui::TextColored(ImVec4(1.f, 0.7f, 0.3f, 1.0f),
                        "  Magazine Reload Speed Mult: %.3fx (flat, reloading under aim, NOT ramped)", pd.adsReloadSpeedMult);
                } else {
                    ImGui::Text("  Magazine Reload Speed Mult: 1.000x (hip-fire / inactive, flat multiplier not a ramp)");
                }

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Playback Speed Sigmoid Graph ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Sigmoid Playback Speed Ramping (y = Min + (1 - Min)*(p^3/(K^3 + p^3))):");
                {
                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(240.f, 80.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    
                    // Background
                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(80, 80, 80, 255));

                    // Draw curve line
                    const float minSpeed = 0.30f;
                    const float k = pd.rampWindowK;
                    const float k3 = k * k * k;
                    const bool showChamberDips = pd.chamberActive && pd.chamberDipCount > 0;
                    const bool showDrawDips = (pd.drawActive || pd.sheatheActive) && pd.drawDipCount > 0;

                    // Floor reference line — see ARCHITECTURE.md#ClipSpeed.
                    const float floorY = canvas_pos.y + (1.0f - minSpeed) * canvas_size.y;
                    draw_list->AddLine(ImVec2(canvas_pos.x, floorY), ImVec2(canvas_pos.x + canvas_size.x, floorY), IM_COL32(90, 90, 90, 180), 1.0f);

                    // 400 samples so narrow dips render accurately — see ARCHITECTURE.md#ClipSpeed.
                    const int num_points = 400;
                    ImVec2 points[num_points];
                    for (int i = 0; i < num_points; ++i) {
                        float p = (float)i / (float)(num_points - 1);
                        float p3 = p * p * p;
                        float s = p3 / (k3 + p3);
                        float y = minSpeed + (1.0f - minSpeed) * s;
                        y = std::clamp(y, minSpeed, 1.0f);
                        if (showChamberDips || showDrawDips) {
                            const int    dipCount  = showChamberDips ? pd.chamberDipCount : pd.drawDipCount;
                            const float* dipCenter = showChamberDips ? pd.chamberDipCenter : pd.drawDipCenter;
                            const float* dipWidth  = showChamberDips ? pd.chamberDipWidth  : pd.drawDipWidth;
                            const float* dipDepth  = showChamberDips ? pd.chamberDipDepth  : pd.drawDipDepth;
                            float dipAmount = 0.0f;
                            for (int d = 0; d < dipCount; ++d) {
                                float diff = (p - dipCenter[d]) / dipWidth[d];
                                dipAmount += dipDepth[d] * std::exp(-0.5f * diff * diff);
                            }
                            y = y * std::clamp(1.0f - dipAmount, 0.0f, 1.0f);
                        }
                        points[i] = ImVec2(canvas_pos.x + p * canvas_size.x, canvas_pos.y + (1.0f - y) * canvas_size.y);
                    }
                    for (int i = 0; i < num_points - 1; ++i) {
                        draw_list->AddLine(points[i], points[i+1], IM_COL32(0, 192, 255, 255), 2.0f);
                    }

                    // Amber tick = armed this cycle, dim gray = not armed.
                    if (pd.chamberActive) {
                        for (std::size_t i = 0; i < pd.chamberReversalPointProgress.size(); ++i) {
                            const float rp = pd.chamberReversalPointProgress[i];
                            const bool armed = pd.chamberReversalPointArmed[i];
                            const float tickX = canvas_pos.x + rp * canvas_size.x;
                            const ImU32 tickCol = armed ? IM_COL32(255, 170, 0, 230) : IM_COL32(120, 120, 120, 160);
                            draw_list->AddLine(ImVec2(tickX, canvas_pos.y), ImVec2(tickX, canvas_pos.y + 10.f), tickCol, 2.0f);
                        }
                    }

                    // Dot representing current position
                    float curP = 0.f;
                    float curSpeed = minSpeed;
                    if (pd.drawActive) {
                        curP = pd.drawProgress;
                        curSpeed = pd.drawSpeedMult;
                    } else if (pd.sheatheActive) {
                        curP = pd.sheatheProgress;
                        curSpeed = pd.sheatheSpeedMult;
                    } else if (pd.chamberActive) {
                        curP = pd.chamberProgress;
                        curSpeed = pd.chamberSpeedMult;
                    } else if (pd.reloadActive) {
                        curP = pd.reloadProgress;
                        curSpeed = pd.reloadSpeedMult;
                    }

                    ImVec2 curPos = ImVec2(canvas_pos.x + curP * canvas_size.x, canvas_pos.y + (1.0f - curSpeed) * canvas_size.y);

                    draw_list->AddCircleFilled(curPos, 4.5f, IM_COL32(255, 80, 80, 255));
                    draw_list->AddCircle(curPos, 6.0f, IM_COL32(255, 255, 255, 255), 12, 1.5f);

                    ImGui::Dummy(canvas_size);
                    ImGui::Spacing();
                }

            }

            // ── Weight Scaling ───────────────────────────────────────────────
            if (s_selectedSystemIndex == 30) {
                const auto wd = WeightScaling::GetDebugData();

                // ── Section 1: Raw Weight Inputs ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Raw Weight Inputs & Normalized Lerps:");

                auto DrawWeightRow = [](const char* name, float weight, float minW, float maxW, float lerpVal) {
                    ImGui::Text("%s:", name);
                    ImGui::Text("  Current Weight: %.1f lbs | Range: [%.1f, %.1f] lbs", weight, minW, maxW);
                    ImGui::Text("  Normalized Lerp: %.3f", lerpVal);
                    ImGui::ProgressBar(lerpVal, ImVec2(-1.f, 12.f));
                    ImGui::Spacing();
                };

                DrawWeightRow("Equipped Weapon Weight", wd.weaponWeight, wd.weaponWeightMin, wd.weaponWeightMax, wd.weaponWeightLerp);
                DrawWeightRow("Equipped Arm Armor Weight (L/R Arms)", wd.armArmorWeight, wd.armArmorWeightMin, wd.armArmorWeightMax, wd.armArmorWeightLerp);
                DrawWeightRow("Equipped Total Armor Weight", wd.totalArmorWeight, wd.totalArmorWeightMin, wd.totalArmorWeightMax, wd.totalArmorWeightLerp);

                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Mod System Scales ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "System Scaling Multipliers:");

                // 1. ADS AP Drain Scale
                float drainWeapComp = 1.0f + FatigueSystem::kDrainWeaponPenaltyFrac_Heavy * wd.weaponWeightLerp;
                float drainArmorComp = 1.0f + FatigueSystem::kDrainArmorPenaltyFrac_Heavy * wd.totalArmorWeightLerp;
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "ADS AP Drain Scale:");
                ImGui::Text("  Formula: WeaponComp (%.3fx) * TotalArmorComp (%.3fx) * EnduranceScale", drainWeapComp, drainArmorComp);
                ImGui::Text("  Emergent AP Drain Scale: %.3fx", FatigueSystem::GetDrainScale());
                ImGui::Spacing();

                // 2. Inertia & Recoil Impulse Scale
                float impWeapComp = 1.0f + wd.impulseWeaponPenaltyFrac_Heavy * wd.weaponWeightLerp;
                float impArmorComp = 1.0f + wd.impulseArmorPenaltyFrac_Heavy * wd.armArmorWeightLerp;
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Inertia & Recoil Impulse Scale:");
                ImGui::Text("  Formula: WeaponComp (%.3fx) * ArmArmorComp (%.3fx) * StrengthScale", impWeapComp, impArmorComp);
                ImGui::Text("  Emergent Impulse Scale:   %.3fx", wd.impulseScale);
                ImGui::Spacing();

                // 3. Flinch Resistance Scale
                float flinchWeapComp = 1.0f - Flinch::kFlinchWeaponBonusFrac_Heavy * wd.weaponWeightLerp;
                float flinchArmorComp = 1.0f - Flinch::kFlinchArmorBonusFrac_Heavy * wd.armArmorWeightLerp;
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Flinch Impulse Scale:");
                ImGui::Text("  Formula: WeaponComp (%.3fx) * ArmArmorComp (%.3fx)", flinchWeapComp, flinchArmorComp);
                ImGui::Text("  Emergent Flinch Scale:    %.3fx", Flinch::GetFlinchImpulseScale());
                ImGui::Spacing();

                ImGui::Separator();
                ImGui::Spacing();
                
                if (ImGui::Button("Force Inventory Weight Refresh")) {
                    WeightScaling::ForceRefresh();
                    AttachmentScaling::ForceRefresh();
                }

            }

            // ── Movement Scaling ─────────────────────────────────────────────
            if (s_selectedSystemIndex == 15) {
                const auto md = MovementScaling::GetDebugData();

                // ── Section 1: Raw Movement Data ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Raw Movement Data & Speed Factors:");
                
                ImGui::Text("  Horizontal Speed: %.1f u/s (Ref Speed: %.1f u/s)", md.currentSpeed, md.refSpeed);
                ImGui::Text("  Smoothed Speed:   %.1f u/s (opt-in follower; currently used by FatigueOscillator only)", md.smoothedSpeed);
                ImGui::Text("  Speed Factor:     %.3f", md.speedFactor);
                ImGui::ProgressBar((std::min)(1.0f, md.speedFactor), ImVec2(-1.f, 12.f));

                ImGui::Text("  Strafe Factor:    %.3f (Left < 0, Right > 0)", md.strafeFactor);
                // Draw a nice centered slider-like visualization for strafe
                float strafeBarVal = (md.strafeFactor + 1.f) * 0.5f; // Map [-1, 1] to [0, 1]
                ImGui::ProgressBar(std::clamp(strafeBarVal, 0.f, 1.f), ImVec2(-1.f, 12.f),
                    md.strafeFactor >= 0.f ? "Strafe Right" : "Strafe Left");

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Stance & Crouch Telemetry ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Stance & Crouch Telemetry:");
                
                ImGui::Text("  Stance Status:    %s", md.isCrouching ? "Crouched" : "Standing");
                ImGui::Text("  Crouch Blend:     %.3f (0 = standing, 1 = fully crouched)", md.crouchBlend);
                ImGui::ProgressBar(md.crouchBlend, ImVec2(-1.f, 12.f));

                ImGui::Text("  Crouch Multipliers (applied when crouched):");
                ImGui::BulletText("Sway Amplitude:   %.2fx (%.0f%% reduction)", 1.f - FatigueOscillator::kCrouchSwayBonusFrac, FatigueOscillator::kCrouchSwayBonusFrac * 100.f);
                ImGui::BulletText("Recoil Kick:       %.2fx (%.0f%% reduction)", 1.f - ProcRecoil::kCrouchRecoilBonusFrac, ProcRecoil::kCrouchRecoilBonusFrac * 100.f);
                ImGui::BulletText("AP Drain/Regen Rate: %.2fx", FatigueSystem::kCrouchFatigueRateFrac);

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Movement Penalties ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Movement Scaling Penalties:");

                float curSwayPenalty = 1.0f + md.speedFactor * FatigueOscillator::kSwaySpeedPenaltyFrac;
                ImGui::Text("  Sway Speed Penalty:");
                ImGui::Text("    Formula: 1.0 + (Speed / RefSpeed) * PenaltyFrac (%.1fx)", FatigueOscillator::kSwaySpeedPenaltyFrac);
                ImGui::Text("    Current Sway Multiplier: %.3fx", curSwayPenalty);
                ImGui::Spacing();

                float curRecoilPenalty = 1.0f + md.speedFactor * ProcRecoil::kRecoilSpeedPenaltyFrac;
                ImGui::Text("  Recoil Speed Penalty:");
                ImGui::Text("    Formula: 1.0 + (Speed / RefSpeed) * PenaltyFrac (%.1fx)", ProcRecoil::kRecoilSpeedPenaltyFrac);
                ImGui::Text("    Current Recoil Multiplier: %.3fx", curRecoilPenalty);
                ImGui::Spacing();

                ImGui::Text("  Contextual Lowering Exponent:");
                ImGui::BulletText("Power Curve Exponent: %.1f", SpeedLower::kLoweringCurveExp);

            }

            // ── SPECIAL Scaling ──────────────────────────────────────────────
            if (s_selectedSystemIndex == 22) {
                const auto sd = SpecialScaling::GetDebugData();

                // Look Inertia SPECIAL scaling parameters and calculations
                const auto liMode = LookInertia::GetMode();
                const auto liParams = LookInertia::GetParams();
                const float conventionalMagStatBonusFrac = (liMode == LookInertia::Mode::kConventional) ? liParams.magStatBonusFrac : LookInertia::kConventionalDefaults.magStatBonusFrac;
                const float conventionalStiffStatBonusFrac = (liMode == LookInertia::Mode::kConventional) ? liParams.stiffStatBonusFrac : LookInertia::kConventionalDefaults.stiffStatBonusFrac;
                const float bodycamMagStatBonusFrac = (liMode == LookInertia::Mode::kBodycam) ? liParams.magStatBonusFrac : LookInertia::kBodycamDefaults.magStatBonusFrac;
                const float bodycamStiffStatBonusFrac = (liMode == LookInertia::Mode::kBodycam) ? liParams.stiffStatBonusFrac : LookInertia::kBodycamDefaults.stiffStatBonusFrac;

                const float conventionalMagMult = MathUtils::LinearPenaltyKMult(sd.strLerp, conventionalMagStatBonusFrac);
                const float conventionalStiffMult = 1.0f + conventionalStiffStatBonusFrac * sd.strLerp;
                const float bodycamMagMult = MathUtils::LinearPenaltyKMult(sd.agiLerp, bodycamMagStatBonusFrac);
                const float bodycamStiffMult = 1.0f + bodycamStiffStatBonusFrac * sd.agiLerp;

                // ── Section 1: Power Armor & Global Info ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "State & Scaling Constants:");
                ImGui::Text("  Power Armor Status: "); ImGui::SameLine();
                if (sd.inPowerArmor) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "ACTIVE (Strength set to 10+, frames excluded)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }
                ImGui::Text("  Curve Power Exponent: %.2f", sd.globalCurveExp);
                ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "  Formula: Mult = 1.0 - MaxReduction * pow((Stat - 1)/9, %.2f)", sd.globalCurveExp);
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // Helper to plot curves
                auto DrawCurvePlot = [&](const char* label, float currentStat, float exponent, float maxDelta, float currentVal, bool isBonus) {
                    ImGui::BeginGroup();

                    // Title above the graph, with wrap support
                    ImGui::PushTextWrapPos(ImGui::GetCursorPos().x + 240.f);
                    ImGui::TextColored(ImVec4(0.85f, 0.9f, 1.0f, 1.0f), "%s", label);
                    ImGui::PopTextWrapPos();
                    ImGui::Spacing();

                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(240.f, 50.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();

                    // Background
                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(70, 70, 70, 255));

                    // Fixed stat ceiling of 10.f for the horizontal axis
                    float maxStat = 10.f;
                    float statRange = maxStat - 1.f;

                    // Gridlines for Stat levels 5, 10 (if within bounds)
                    if (maxStat >= 5.f) {
                        float x5 = (5.f - 1.f) / statRange;
                        draw_list->AddLine(ImVec2(canvas_pos.x + x5 * canvas_size.x, canvas_pos.y), ImVec2(canvas_pos.x + x5 * canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(50, 50, 50, 120));
                    }
                    if (maxStat >= 10.f) {
                        float x10 = (10.f - 1.f) / statRange;
                        draw_list->AddLine(ImVec2(canvas_pos.x + x10 * canvas_size.x, canvas_pos.y), ImVec2(canvas_pos.x + x10 * canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(90, 90, 90, 120));
                    }

                    // Map Y values to canvas, auto-scaled per curve to its own maxDelta so
                    // small-magnitude curves aren't flattened by a shared fixed-range axis.
                    float pad = (std::max)(0.05f, maxDelta * 0.15f);
                    float yMin = isBonus ? 1.0f - pad : 1.0f - maxDelta - pad;
                    float yMax = isBonus ? 1.0f + maxDelta + pad : 1.0f + pad;

                    auto MapY = [&](float yVal) -> float {
                        float normY = (yVal - yMin) / (yMax - yMin);
                        return canvas_pos.y + (1.0f - normY) * canvas_size.y;
                    };

                    // Draw baseline helper (1.0x multiplier)
                    float baseLineY = MapY(1.0f);
                    draw_list->AddLine(ImVec2(canvas_pos.x, baseLineY), ImVec2(canvas_pos.x + canvas_size.x, baseLineY), IM_COL32(100, 100, 100, 80), 1.f);

                    // Compute points
                    constexpr int num_pts = 40;
                    ImVec2 pts[num_pts];
                    for (int i = 0; i < num_pts; ++i) {
                        float t = (float)i / (float)(num_pts - 1); // 0 to 1
                        float stat = 1.0f + t * statRange;          // 1 to maxStat
                        float x = 0.f;
                        if (stat > 1.f) {
                            x = std::pow((stat - 1.f) / 9.f, exponent);
                        }
                        float yVal = isBonus ? (1.0f + maxDelta * x) : (std::max)(0.10f, 1.0f - maxDelta * x);
                        pts[i] = ImVec2(canvas_pos.x + t * canvas_size.x, MapY(yVal));
                    }

                    // Draw line segments
                    for (int i = 0; i < num_pts - 1; ++i) {
                        draw_list->AddLine(pts[i], pts[i+1], IM_COL32(0, 192, 255, 255), 1.5f);
                    }

                    // Current position dot
                    float curT = std::clamp((currentStat - 1.f) / statRange, 0.f, 1.f);
                    ImVec2 dotPos = ImVec2(canvas_pos.x + curT * canvas_size.x, MapY(currentVal));

                    draw_list->AddCircleFilled(dotPos, 4.f, IM_COL32(255, 80, 80, 255));
                    draw_list->AddCircle(dotPos, 5.5f, IM_COL32(255, 255, 255, 255), 12, 1.2f);

                    ImGui::Dummy(canvas_size);
                    ImGui::Spacing();

                    // Numbers/Metrics under each graph
                    float minVal = isBonus ? 1.0f : (std::max)(0.10f, 1.0f - maxDelta);
                    float maxVal = isBonus ? 1.0f + maxDelta : 1.0f;
                    float percent = isBonus ? (currentVal - 1.0f) * 100.f : (1.0f - currentVal) * 100.f;

                    ImGui::Text("  Multiplier: %.3fx (Range: %.2fx - %.2fx)", currentVal, minVal, maxVal);
                    if (isBonus) {
                        ImGui::Text("  Active Bonus: +%.1f%%", percent);
                    } else {
                        ImGui::Text("  Active Reduction: %.1f%%", percent);
                    }

                    ImGui::EndGroup();
                };

                // Curve spec + 2-column grid layout so each stat section reads as a
                // matrix of plots instead of one long vertical stack.
                struct CurveSpec {
                    std::string label;
                    float maxDelta;
                    float currentVal;
                    bool  isBonus;
                };
                auto DrawCurveGrid = [&](float currentStat, float exponent, std::initializer_list<CurveSpec> curves) {
                    int i = 0;
                    for (const auto& c : curves) {
                        if (i % 2 != 0) {
                            ImGui::SameLine(0.0f, 20.0f);
                        }
                        DrawCurvePlot(c.label.c_str(), currentStat, exponent, c.maxDelta, c.currentVal, c.isBonus);
                        ++i;
                    }
                    ImGui::Spacing();
                };
                auto SectionHeader = [&](const char* label) {
                    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.7f, 0.9f, 1.0f, 1.0f));
                    bool open = ImGui::CollapsingHeader(label, ImGuiTreeNodeFlags_DefaultOpen);
                    ImGui::PopStyleColor();
                    return open;
                };

                // ── Section 2: Strength ──
                const auto strIU  = InertiaUpdate::GetDebugData();
                const auto strRL  = RelaxedLower::GetDebugData();
                const auto strST  = SprintTransition::GetDebugData();
                const auto strFS  = FatigueSystem::GetDebugData();
                if (SectionHeader("STRENGTH (Damps recoil & holds aim steady)")) {
                    ImGui::Text("  Level: %.1f / 10 | Curve Progress: %.3f", sd.strength, sd.strLerp);
                    char liConventionalMagLabel[128];
                    std::snprintf(liConventionalMagLabel, sizeof(liConventionalMagLabel), "Look Inertia Target Magnitude (Conventional) (Max -%.0f%%)", conventionalMagStatBonusFrac * 100.f);
                    char liConventionalStiffLabel[128];
                    std::snprintf(liConventionalStiffLabel, sizeof(liConventionalStiffLabel), "Look Inertia Spring Stiffness (Conventional) (Max +%.0f%%)", conventionalStiffStatBonusFrac * 100.f);

                    DrawCurveGrid(sd.strength, sd.globalCurveExp, {
                        { "Impulse Kick Magnitude (Recoil/Explosion/Jitter) (Max -50%)", sd.strImpulseBonusFrac_Max, sd.impulseMult, false },
                        { "Fatigue Sway Amplitude (Max -60%)", FatigueOscillator::kStrSwayBonusFrac_Max, FatigueOscillator::GetStrengthSwayMult(), false },
                        { "ADS Spring Stiffness (Max +100%)", 1.0f, strIU.adsScale.statMult, true },
                        { "Recoil Spring Stiffness (Max +80%)", 0.8f, strIU.recoilScale.statMult, true },
                        { "Weapon Raise/Lower Stiffness (Max +60%)", 0.6f, strRL.statMult, true },
                        { "Sprint-Exit Recovery Bonus (Max -0.15 K)", 0.15f, 1.0f - strST.exitStrBonus, false },
                        { "Jump Height Bonus (Max +20%)", 0.2f, strFS.strMult, true },
                        { "Draw/Sheathe/Chamber Ramp Window (Max -15%)", 0.15f, 1.0f - 0.15f * sd.strLerp, false },
                        { liConventionalMagLabel, conventionalMagStatBonusFrac, conventionalMagMult, false },
                        { liConventionalStiffLabel, conventionalStiffStatBonusFrac, conventionalStiffMult, true }
                    });
                }

                // ── Section 3: Endurance ──
                if (SectionHeader("ENDURANCE (Reduces AP drain & prolongs aim duration)")) {
                    ImGui::Text("  Level: %.1f / 10 | Curve Progress: %.3f", sd.endurance, sd.endLerp);
                    DrawCurveGrid(sd.endurance, sd.globalCurveExp, {
                        { "AP Fatigue Drain Rate (Max -65%)", FatigueSystem::kEndDrainBonusFrac_Max, (std::max)(SharedTuning::kStatMinMultFloor, 1.0f - FatigueSystem::kEndDrainBonusFrac_Max * sd.endLerp), false },
                        { "AP Sway Delay Onset Curve (Max -35%)", sd.endCurveBonusFrac_Max, sd.curveModifier, false },
                    });
                }

                // ── Section 4: Agility ──
                const auto agiSSM = SprintSpeedModulation::GetDebugData();
                if (SectionHeader("AGILITY (Snappier jump-landing & stance recovery, lowering depth)")) {
                    ImGui::Text("  Level: %.1f / 10 | Curve Progress: %.3f", sd.agility, sd.agiLerp);
                    char liBodycamMagLabel[128];
                    std::snprintf(liBodycamMagLabel, sizeof(liBodycamMagLabel), "Look Inertia Target Magnitude (Bodycam) (Max -%.0f%%)", bodycamMagStatBonusFrac * 100.f);
                    char liBodycamStiffLabel[128];
                    std::snprintf(liBodycamStiffLabel, sizeof(liBodycamStiffLabel), "Look Inertia Spring Stiffness (Bodycam) (Max +%.0f%%)", bodycamStiffStatBonusFrac * 100.f);

                    DrawCurveGrid(sd.agility, sd.globalCurveExp, {
                        { "Weapon Lowering Depth (Crouch/Proximity/Speed/Strafe) (Max -30%)", sd.agiLoweringBonusFrac_Max, sd.loweringMult, false },
                        { "Stance Transition Stiffness (Max +100%)", 1.0f, strIU.stanceScale.statMult, true },
                        { "Sprint Ramp-Up Speed Bonus (Max -0.6s K)", agiSSM.agilityRampBonus_Seconds, 1.0f - agiSSM.agilityRampBonus_Seconds * sd.agiLerp, false },
                        { liBodycamMagLabel, bodycamMagStatBonusFrac, bodycamMagMult, false },
                        { liBodycamStiffLabel, bodycamStiffStatBonusFrac, bodycamStiffMult, true }
                    });
                }

                // ── Section 5: Perception ──
                if (SectionHeader("PERCEPTION (Suppresses flinch from close combat)")) {
                    ImGui::Text("  Level: %.1f / 10 | Curve Progress: %.3f", sd.perception, sd.perLerp);
                    DrawCurveGrid(sd.perception, sd.globalCurveExp, {
                        { "Flinch Impulse Kick (Max -80%)", Flinch::kPerFlinchBonusFrac_Max, Flinch::GetFlinchImpulseMult(), false },
                        { "Flinch Vignette Blur (Max -60%)", Flinch::kPerVignetteBonusFrac_Max, Flinch::GetFlinchVignetteMult(), false },
                    });
                }
            }

            // ── Viewmodel DoF Shader ──
            if (s_selectedSystemIndex == 27) {
                ImGui::Checkbox("Viewmodel DoF Shader Enabled", &ViewmodelDoFShader::kEnabled);
                ImGui::Separator();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Tuning:");
                ImGui::SliderFloat("Global Blur Strength", &ViewmodelDoFShader::kGlobalBlurStrength, 0.0f, 1.0f);
                ImGui::SliderFloat("Blur Radius (UV)", &ViewmodelDoFShader::kBlurRadiusUV, 0.001f, 0.010f, "%.4f");
                ImGui::SliderFloat("Fade Window Center (fraction)", &ViewmodelDoFShader::kFadeWindowCenterFraction, 0.0f, 1.0f);
                ImGui::SliderFloat("Fade Window Width (fraction)", &ViewmodelDoFShader::kFadeWindowWidthFraction, 0.01f, 1.0f);
                ImGui::SliderFloat("Reticle Mask Padding (px)", &ViewmodelDoFShader::kReticleMaskPaddingPx, 0.0f, 12.0f, "%.1f");
                const char* debugModes[] = { "Off", "Mask (solid magenta)", "Fade gradient (red=full blur, blue=sharp/in-focus)", "UI diff mask (white=HUD touched)", "Reticle diff mask (white=reticle touched)" };
                ImGui::Combo("Debug Visualize", &ViewmodelDoFShader::kDebugVisualizeMode, debugModes, IM_ARRAYSIZE(debugModes));

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Behavioral Parity:");
                ImGui::Checkbox("Persistent DoF Enabled", &ViewmodelDoFShader::kPersistentDoFEnabled);
                ImGui::SliderFloat("Combat Pressure Blur Growth", &ViewmodelDoFShader::kCombatPressureBlurGrowth, 0.0f, 2.0f);
                ImGui::SliderFloat("Fire Impulse Strength", &ViewmodelDoFShader::kFireImpulseStrength, 0.0f, 2.0f);
                ImGui::SliderFloat("Impulse Decay Duration (s)", &ViewmodelDoFShader::kImpulseDecayDuration, 0.02f, 3.0f);
                ImGui::SliderFloat("ADS Focus Impulse", &ViewmodelDoFShader::kADSFocusImpulse, 0.0f, 2.0f);
                ImGui::Checkbox("Focus Pulse On ADS Entry", &ViewmodelDoFShader::kFocusPulseOnADSEntry);
                ImGui::Checkbox("Reticle Refocus Enabled", &ViewmodelDoFShader::kReticleRefocusEnabled);
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                const auto sd = ViewmodelDoFShader::GetDebugData();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Pipeline State:");
                auto ShowFlag = [](const char* label, bool ok) {
                    ImGui::Text("  %s:", label); ImGui::SameLine();
                    if (ok) ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "OK");
                    else    ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "NO");
                };
                ShowFlag("Device attached", sd.deviceAttached);
                ShowFlag("Depth buffer captured", sd.depthCaptured);
                ImGui::Text("    DXGI_FORMAT: %d", sd.depthFormat);
                ImGui::Text("    Depth resolution: %dx%d", sd.depthWidth, sd.depthHeight);
                ImGui::Text("    Backbuffer resolution: %dx%d", sd.backbufferWidth, sd.backbufferHeight);
                ImGui::Text("    Depth UV scale (native DRS ratio): (%.4f,%.4f)", sd.depthUVScaleX, sd.depthUVScaleY);
                ShowFlag("Shaders ready", sd.shadersReady);
                if (sd.shadersFailed) {
                    ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "  Shader compile FAILED: %s", sd.lastShaderError.c_str());
                }

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Per-Frame Gate Chain:");
                ShowFlag("In first person", sd.inFirstPerson);
                ShowFlag("ADS active", sd.adsActive);
                ShowFlag("Viewmodel camera frustum valid", sd.frustumValid);
                ShowFlag("HUD menu UI capture this frame", sd.hudMenuCaptured);
                ShowFlag("Reticle node found", sd.reticleNodeFound);
                ShowFlag("Reticle mask captured", sd.reticleMaskCaptured);

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Computed:");
                ImGui::Text("  Raw depth threshold: %.6f", sd.rawDepthThreshold);

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Behavioral State:");
                ShowFlag("Persistent DoF active", sd.persistentActive);
                ImGui::Text("  Ramp factor: %.3f", sd.rampFactor);
                ImGui::Text("  Fire factor: %.3f", sd.fireFactor);
                ImGui::Text("  Focus factor: %.3f", sd.focusFactor);
                ImGui::Text("  Combat pressure: %.3f", sd.combatPressure);
                ImGui::Text("  Radius growth: +%.1f%%", sd.pressureGrowth * 100.0f);
                ImGui::Text("  Effective strength: %.4f", sd.effectiveStrength);
                ImGui::Text("  Effective radius (UV): %.5f", sd.effectiveRadius);
                ImGui::Text("  Effective fade window center: %.3f", sd.effectiveFadeWindowCenter);
                ImGui::Text("  Combat pull: %.3f", sd.combatPull);
                ImGui::Text("  Reticle reveal fraction: %.3f", sd.reticleRevealFraction);

                ImGui::Spacing();
                ImGui::Text("  Drew this frame:"); ImGui::SameLine();
                if (sd.drewThisFrame) ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "YES");
                else                  ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "NO");
            }

            // ── Flinch ───────────────────────────────────────────────────────
            if (s_selectedSystemIndex == 8) {
                ImGui::Checkbox("Flinch Enabled", &Flinch::kEnabled);
                ImGui::Separator();

                const auto pd = Flinch::GetDebugData();
                const auto iuData = InertiaUpdate::GetDebugData();

                // ── Section 1: Combat Pressure & Status ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Flinch Status & Accumulators:");

                ImGui::Text("  Combat Pressure:   %.3f / 1.000", pd.combatPressure);
                ImGui::ProgressBar(pd.combatPressure, ImVec2(-1.f, 12.f));

                // Scaled against the real Flinch::kFlinchVignetteMaxLevel (public constant) instead
                // of a hardcoded duplicate.
                ImGui::Text("  Vignette Blur Lvl: %.3f / %.3f", pd.vignetteLevel, Flinch::kFlinchVignetteMaxLevel);
                ImGui::ProgressBar(pd.vignetteLevel / Flinch::kFlinchVignetteMaxLevel, ImVec2(-1.f, 12.f));

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Vignette Overlay (native Play/Stop state):");
                {
                    const auto vo = VignetteOverlay::GetDebugData();
                    ImGui::Text("  RFCT Resolved:     %s", vo.rfctResolved ? "yes" : "no (GAH_VignetteRfct not found)");
                    ImGui::Text("  Played:            %s", vo.played ? "yes" : "no (native Play() hasn't fired yet)");
                    ImGui::Text("  Shader Prop Cached:%s", vo.shaderPropCached ? " yes" : " no");
                    ImGui::Text("  Last Applied Alpha: %.3f", vo.lastAppliedAlpha);
                    if (vo.nodeLookupFailed) {
                        ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f),
                            "  Node lookup FAILED despite Play() firing — vignette is invisible!");
                    }
                    ImGui::Checkbox("Force Vignette Max Visible (debug)", &VignetteOverlay::kDebugForceMaxVisible);
                }

                ImGui::Spacing();
                ImGui::Text("  Suppression Accum: %.3f / 1.000", pd.flinchAccumulation);
                ImGui::ProgressBar(pd.flinchAccumulation, ImVec2(-1.f, 12.f));
                ImGui::Text("  Accum Rise Mult:   %.3fx (last near-miss event)", pd.accumRiseMult);
                ImGui::Text("  Grenade ADS Blend: %.3f (0=hipfire whoosh, 1=fully ADS-attenuated)", pd.grenadeADSBlend);
                ImGui::Text("  Fidget Speed:      %.3f | Armed: %s", pd.fidgetSpeed, pd.fidgetWasMoving ? "yes" : "no");

                ImGui::Text("  Sprint Block Time: %.2fs remaining", pd.sprintBlockTimer);
                ImGui::Text("  Flinch Direct Hit: %s (Direct Hit processed? %s)",
                    pd.flinchOnDirectHit ? "Counted" : "Bypassed", pd.flinchOnDirectHit ? "Yes" : "No");

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Flinch Spring K-Scale:");
                ImGui::Text("  Effective K Mult:  %.3fx", iuData.flinchScale.kScale);
                ImGui::Text("    Weight:      %.3fx", iuData.flinchScale.weightMult);
                ImGui::Text("    Fatigue:     %.3fx", iuData.flinchScale.fatigueMult);
                ImGui::Text("    Arm:         %.3fx", iuData.flinchScale.condMult);
                ImGui::Text("    Move:        %.3fx", iuData.flinchScale.moveMult);
                ImGui::Text("    Crouch:      %.3fx", iuData.flinchScale.crouchMult);
                ImGui::Text("    Power Armor: %.3fx", iuData.flinchScale.paMult);

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Explosion Spring K-Scale:");
                ImGui::Text("  Effective K Mult:  %.3fx", iuData.explosionScale.kScale);
                ImGui::Text("    Weight:      %.3fx", iuData.explosionScale.weightMult);
                ImGui::Text("    Fatigue:     %.3fx", iuData.explosionScale.fatigueMult);
                ImGui::Text("    Arm:         %.3fx", iuData.explosionScale.condMult);
                ImGui::Text("    Move:        %.3fx", iuData.explosionScale.moveMult);
                ImGui::Text("    Crouch:      %.3fx", iuData.explosionScale.crouchMult);
                ImGui::Text("    Power Armor: %.3fx", iuData.explosionScale.paMult);

                ImGui::Spacing();
                ImGui::Checkbox("Draw Flinch HUD Overlays", &s_drawFlinchOverlays);
                {
                    const float liveFov = CameraHooks::GetCurrentVerticalFovRad();
                    if (liveFov > 0.001f) {
                        ImGui::Text("World FOV (live, vertical): %.1f deg", ToDeg(liveFov));
                    } else {
                        ImGui::TextDisabled("World FOV: camera not resolved yet, using manual override");
                    }
                    ImGui::SliderFloat("World FOV Override", &s_worldFovDeg, 50.f, 120.f, "%.0f deg");
                }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Tracked projectile velocities (for tuning kGrenadeWhooshRefSpeed / kMissileSpeedRef) ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Tracked Projectiles:");
                {
                    bool any = false;
                    for (const auto& proj : pd.projectiles) {
                        if (proj.isBeam) continue;
                        any = true;
                        ImGui::Text("  [%s] FormID %08X: %.1fu away, %.0f u/s%s",
                            proj.isGrenade ? "Grenade" : "Missile",
                            proj.formID, proj.distanceToPlayer, proj.speed,
                            proj.inRange ? "" : " (out of range)");
                    }
                    if (!any) {
                        ImGui::TextDisabled("  None tracked");
                    }
                }
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Diagrams ──
                ImGui::Columns(2, nullptr, false);
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Flinch Vector Direction:");
                {
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(180.f, 180.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();

                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));

                    ImVec2 center = ImVec2(pos.x + size.x * 0.5f, pos.y + size.y * 0.5f);
                    float radarRadius = 70.f;

                    // Radar crosshair
                    draw->AddCircle(center, radarRadius, IM_COL32(60, 60, 60, 255), 32, 1.f);
                    draw->AddLine(ImVec2(center.x - radarRadius, center.y), ImVec2(center.x + radarRadius, center.y), IM_COL32(50, 50, 50, 255));
                    draw->AddLine(ImVec2(center.x, center.y - radarRadius), ImVec2(center.x, center.y + radarRadius), IM_COL32(50, 50, 50, 255));

                    if (pd.hasLastFlinch) {
                        // Flinch direction arrow (negate dx/dz for recoil direction)
                        float dx = -pd.lastFlinchVector.x;
                        float dy = pd.lastFlinchVector.z; // Y is down, Z is up in world, so positive Z = down in screen
                        float len = pd.lastFlinchIntensity * radarRadius;

                        ImVec2 end = ImVec2(center.x + dx * len, center.y + dy * len);
                        draw->AddLine(center, end, IM_COL32(255, 80, 80, 255), 2.5f);
                        draw->AddCircleFilled(end, 4.f, IM_COL32(255, 80, 80, 255));

                        // Arrow head
                        float angle = std::atan2(dy, dx);
                        float arrowSize = 6.f;
                        ImVec2 head1 = ImVec2(end.x - arrowSize * std::cos(angle - 0.5f), end.y - arrowSize * std::sin(angle - 0.5f));
                        ImVec2 head2 = ImVec2(end.x - arrowSize * std::cos(angle + 0.5f), end.y - arrowSize * std::sin(angle + 0.5f));
                        draw->AddTriangleFilled(end, head1, head2, IM_COL32(255, 80, 80, 255));
                    }

                    ImGui::Dummy(size);
                    ImGui::Spacing();
                    if (pd.hasLastFlinch) {
                        ImGui::Text("  Intensity: %.2f", pd.lastFlinchIntensity);
                        ImGui::Text("  Proj Dist: %.1fu", pd.lastFlinchDist);
                        ImGui::Text("  Type:      %s", pd.lastFlinchIsGrenade ? "Grenade" : "Bullet/Missile");
                    } else {
                        ImGui::TextDisabled("  No flinches recorded");
                    }
                    ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f), "  (Magnitude is strength, not dist)");
                }

                ImGui::NextColumn();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Explosion Occlusion:");
                {
                    ImVec2 pos = ImGui::GetCursorScreenPos();
                    ImVec2 size = ImVec2(180.f, 60.f);
                    ImDrawList* draw = ImGui::GetWindowDrawList();

                    // Background
                    draw->AddRectFilled(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(30, 30, 30, 255));
                    draw->AddRect(pos, ImVec2(pos.x + size.x, pos.y + size.y), IM_COL32(70, 70, 70, 255));

                    // Player node (left) and explosion node (right)
                    ImVec2 leftNode = ImVec2(pos.x + 20.f, pos.y + 30.f);
                    ImVec2 rightNode = ImVec2(pos.x + 160.f, pos.y + 30.f);

                    draw->AddCircleFilled(leftNode, 5.f, IM_COL32(120, 180, 255, 255));
                    draw->AddCircleFilled(rightNode, 6.f, IM_COL32(255, 120, 0, 255));

                    float occ = 1.0f;
                    float thick = 0.0f;
                    if (!pd.explosions.empty()) {
                        occ = pd.explosions.back().occlusion;
                        thick = pd.explosions.back().coveredDist;
                    }

                    // Cover block
                    if (occ < 0.99f) {
                        float coverWidth = std::clamp(thick, 15.f, 100.f);
                        ImVec2 blockTL = ImVec2(pos.x + 90.f - coverWidth * 0.5f, pos.y + 15.f);
                        ImVec2 blockBR = ImVec2(pos.x + 90.f + coverWidth * 0.5f, pos.y + 45.f);
                        draw->AddRectFilled(blockTL, blockBR, IM_COL32(100, 100, 100, 255));
                        draw->AddRect(blockTL, blockBR, IM_COL32(150, 150, 150, 255));
                        
                        // Occluded line sections: remain perfectly horizontal at mid-height (y + 30.f)
                        float midY = pos.y + 30.f;
                        draw->AddLine(leftNode, ImVec2(blockTL.x, midY), IM_COL32(50, 255, 50, 255), 1.5f);
                        draw->AddLine(ImVec2(blockBR.x, midY), rightNode, IM_COL32(50, 255, 50, 255), 1.5f);
                    } else {
                        // Clear line of sight
                        draw->AddLine(leftNode, rightNode, IM_COL32(50, 255, 50, 255), 1.5f);
                    }

                    ImGui::Dummy(size);
                    ImGui::Spacing();
                    ImGui::Text("  Transmission:  %.0f%%", occ * 100.f);
                    ImGui::Text("  Cover Blocking: %.0f%%", (1.f - occ) * 100.f);
                    ImGui::Text("  Wall Thickness: %.1fu", thick);
                    if (!pd.explosions.empty()) {
                        ImGui::Text("  Blast Dist:    %.1fu", pd.explosions.back().distanceToPlayer);
                    } else {
                        ImGui::TextDisabled("  No blast active");
                    }
                }
                ImGui::Columns(1);

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Spring Physics Telemetry ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Flinch & Explosion follower Springs:");

                auto DrawSpringRow = [](const char* name, InertiaUpdate::SpringType type) {
                    RE::NiPoint3 offset, velocity;
                    InertiaUpdate::SpringParams params;
                    InertiaUpdate::GetSpringState(type, offset, velocity, params);

                    ImGui::Text("%s:", name);
                    ImGui::Text("  Stiffness K: %.1f | Damping C: %.1f | Max: %.1fu", params.stiffness, params.dampingMult, params.maxOffset);
                    ImGui::Text("  Offset: (%.2f, %.2f, %.2f) | Vel: (%.2f, %.2f, %.2f)",
                        offset.x, offset.y, offset.z, velocity.x, velocity.y, velocity.z);
                    ImGui::Spacing();
                };

                DrawSpringRow("Flinch Rotation", InertiaUpdate::SpringType::kFlinch_Rot);
                DrawSpringRow("Flinch Translation", InertiaUpdate::SpringType::kFlinch_Trans);
                DrawSpringRow("Explosion Rotation", InertiaUpdate::SpringType::kExplosion_Rot);
                DrawSpringRow("Explosion Translation", InertiaUpdate::SpringType::kExplosion_Trans);

            }

            // ── Sprint Transition ────────────────────────────────────────────
            if (s_selectedSystemIndex == 25) {
                ImGui::Checkbox("Sprint Transition Enabled", &SprintTransition::kEnabled);
                ImGui::Separator();

                const auto st = SprintTransition::GetDebugData();

                RE::NiPoint3 stAppliedTrans, stAppliedRot, stAppliedTransVel, stAppliedRotVel;
                InertiaUpdate::GetSprintFollowerState(stAppliedTrans, stAppliedRot, stAppliedTransVel, stAppliedRotVel);

                // Rolling history buffers
                static float stBlendHistory[128] = { 0.f };
                static float stAppliedTransX[128] = { 0.f }, stAppliedTransY[128] = { 0.f }, stAppliedTransZ[128] = { 0.f };
                static float stAppliedRotR[128] = { 0.f }, stAppliedRotP[128] = { 0.f }, stAppliedRotY[128] = { 0.f };
                static int stHistoryIdx = 0;

                // Save active blend to circular buffer
                float activeBlend = st.sprintTracking ? st.sigmoidBlend : (st.sprintExiting ? st.exitBlend : 1.0f);
                stBlendHistory[stHistoryIdx] = activeBlend;
                stAppliedTransX[stHistoryIdx] = stAppliedTrans.x;
                stAppliedTransY[stHistoryIdx] = stAppliedTrans.y;
                stAppliedTransZ[stHistoryIdx] = stAppliedTrans.z;
                stAppliedRotR[stHistoryIdx]   = stAppliedRot.x * MathUtils::RAD_TO_DEG;
                stAppliedRotP[stHistoryIdx]   = stAppliedRot.y * MathUtils::RAD_TO_DEG;
                stAppliedRotY[stHistoryIdx]   = stAppliedRot.z * MathUtils::RAD_TO_DEG;
                stHistoryIdx = (stHistoryIdx + 1) % 128;

                // ── Section 1: Transition State & Timers ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Transition State & Timers:");
                
                ImGui::Text("  Sprint State:      "); ImGui::SameLine();
                if (st.sprintTracking) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Tracking (Sprinting)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Not Sprinting");
                }
                
                ImGui::Text("  Exit State:        "); ImGui::SameLine();
                if (st.sprintExiting) {
                    ImGui::TextColored(ImVec4(1.f, 0.5f, 0.f, 1.0f), "Exiting (Recovering)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                if (st.sprintExitFastSettle) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  Fast Settle Buff:  Active (60%% faster crouch recovery)");
                } else {
                    ImGui::Text("  Fast Settle Buff:  Inactive");
                }

                ImGui::Text("  Airborne Lock:     %s", st.isAirborne ? "Active (Airborne)" : "Inactive (Grounded)");
                ImGui::Text("  Entry Timer:       %.3fs", st.sprintCurveTimer);
                ImGui::Text("  Exit Timer:        %.3fs", st.sprintExitCurveTimer);
                ImGui::Spacing();

                ImGui::Columns(2, nullptr, false);
                
                // --- Column 1: Entry Sigmoid ---
                ImGui::Text("Entry Sigmoid (t_K = %.2fs):", st.entryTotalK);
                ImGui::Text("  Timer: %.3fs | Blend: %.3f", st.sprintCurveTimer, st.sigmoidBlend);
                {
                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(180.f, 80.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    
                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(80, 80, 80, 255));

                    // Plot range: t from 0 to fixed 2.0s
                    const float max_t = 2.0f;
                    const int num_points = 40;
                    ImVec2 points[num_points];
                    for (int i = 0; i < num_points; ++i) {
                        float t = max_t * (float)i / (float)(num_points - 1);
                        float t5 = std::pow(t, 5.f);
                        float k5 = std::pow(st.entryTotalK, 5.f);
                        float s = (t5 + k5 > 0.f) ? t5 / (k5 + t5) : 0.f;
                        float y = std::clamp(0.25f + 0.75f * s, 0.25f, 1.0f);
                        
                        float norm_x = t / max_t;
                        float norm_y = (y - 0.25f) / 0.75f;
                        points[i] = ImVec2(canvas_pos.x + norm_x * canvas_size.x, canvas_pos.y + (1.0f - norm_y) * canvas_size.y);
                    }
                    for (int i = 0; i < num_points - 1; ++i) {
                        draw_list->AddLine(points[i], points[i+1], IM_COL32(0, 192, 255, 255), 2.0f);
                    }

                    // Dot representing current timer position
                    float cur_t = (std::min)(st.sprintCurveTimer, max_t);
                    float cur_t5 = std::pow(cur_t, 5.f);
                    float cur_k5 = std::pow(st.entryTotalK, 5.f);
                    float cur_s = (cur_t5 + cur_k5 > 0.f) ? cur_t5 / (cur_k5 + cur_t5) : 0.f;
                    float cur_y = std::clamp(0.25f + 0.75f * cur_s, 0.25f, 1.0f);
                    
                    float norm_x = cur_t / max_t;
                    float norm_y = (cur_y - 0.25f) / 0.75f;
                    ImVec2 curPos = ImVec2(canvas_pos.x + norm_x * canvas_size.x, canvas_pos.y + (1.0f - norm_y) * canvas_size.y);
                    
                    if (st.sprintTracking) {
                        draw_list->AddCircleFilled(curPos, 4.5f, IM_COL32(255, 80, 80, 255));
                        draw_list->AddCircle(curPos, 6.0f, IM_COL32(255, 255, 255, 255), 12, 1.5f);
                    } else {
                        draw_list->AddCircleFilled(curPos, 3.5f, IM_COL32(150, 150, 150, 255));
                    }
                    ImGui::Dummy(canvas_size);
                }

                ImGui::NextColumn();

                // --- Column 2: Exit Sigmoid ---
                ImGui::Text("Exit Sigmoid (t_K = %.2fs):", st.exitTotalK);
                ImGui::Text("  Timer: %.3fs | Blend: %.3f", st.sprintExitCurveTimer, st.exitBlend);
                {
                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(180.f, 80.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();
                    
                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(80, 80, 80, 255));

                    // Plot range: t from 0 to fixed 2.0s
                    const float max_t = 2.0f;
                    const int num_points = 40;
                    ImVec2 points[num_points];
                    for (int i = 0; i < num_points; ++i) {
                        float t = max_t * (float)i / (float)(num_points - 1);
                        float t5 = std::pow(t, 5.f);
                        float k5 = std::pow(st.exitTotalK, 5.f);
                        float s = (t5 + k5 > 0.f) ? t5 / (k5 + t5) : 0.f;
                        float y = std::clamp(0.25f + 0.75f * s, 0.25f, 1.0f);
                        
                        float norm_x = t / max_t;
                        float norm_y = (y - 0.25f) / 0.75f;
                        points[i] = ImVec2(canvas_pos.x + norm_x * canvas_size.x, canvas_pos.y + (1.0f - norm_y) * canvas_size.y);
                    }
                    for (int i = 0; i < num_points - 1; ++i) {
                        draw_list->AddLine(points[i], points[i+1], IM_COL32(0, 192, 255, 255), 2.0f);
                    }

                    // Dot representing current timer position
                    float cur_t = (std::min)(st.sprintExitCurveTimer, max_t);
                    float cur_t5 = std::pow(cur_t, 5.f);
                    float cur_k5 = std::pow(st.exitTotalK, 5.f);
                    float cur_s = (cur_t5 + cur_k5 > 0.f) ? cur_t5 / (cur_k5 + cur_t5) : 0.f;
                    float cur_y = std::clamp(0.25f + 0.75f * cur_s, 0.25f, 1.0f);
                    
                    float norm_x = cur_t / max_t;
                    float norm_y = (cur_y - 0.25f) / 0.75f;
                    ImVec2 curPos = ImVec2(canvas_pos.x + norm_x * canvas_size.x, canvas_pos.y + (1.0f - norm_y) * canvas_size.y);
                    
                    if (st.sprintExiting) {
                        draw_list->AddCircleFilled(curPos, 4.5f, IM_COL32(255, 80, 80, 255));
                        draw_list->AddCircle(curPos, 6.0f, IM_COL32(255, 255, 255, 255), 12, 1.5f);
                    } else {
                        draw_list->AddCircleFilled(curPos, 3.5f, IM_COL32(150, 150, 150, 255));
                    }
                    ImGui::Dummy(canvas_size);
                }

                ImGui::Columns(1);
                ImGui::Spacing();

                // Plot blend curve over time
                float tempBlend[128];
                for (int i = 0; i < 128; ++i) {
                    tempBlend[i] = stBlendHistory[(stHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##SigmoidBlendPlot", tempBlend, 128, 0, "Active Blend Curve Timeline", 0.f, 1.f, ImVec2(-1, 35));
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Impulse Window K Scaling Matrices ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Impulse Window (K) Scaling Matrices:");
                
                ImGui::Columns(2, nullptr, false);
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Entry Window (Sigmoid K):");
                ImGui::Text("  Base Window:       %.2fs", st.entryBaseWindow);
                ImGui::Text("  Weapon Penalty:    %+.2fs", st.entryWeightPenalty);
                ImGui::Text("  Arm Armor Penalty: %+.2fs", st.entryArmPenalty);
                ImGui::Text("  Fatigue Penalty:   %+.2fs", st.entryFatiguePenalty);
                ImGui::Text("  Arm Cond Penalty:  %+.2fs", st.entryArmConditionPenalty);
                ImGui::Text("  Speed Bonus:       %+.2fs", -st.entrySpeedBonus);
                ImGui::Text("  Strength Bonus:    %+.2fs", -st.entryStrBonus);
                ImGui::Text("  Crouch Penalty:    %+.2fs", st.entryCrouchPenalty);
                ImGui::Text("  Combat Pressure:   %+.2fs", st.entryCombatPressurePenalty);
                ImGui::Text("  Power Armor Bonus: %+.2fs", -st.entryPowerArmorBonus);
                ImGui::Text("  Total Entry Window: %.2fs", st.entryTotalK);

                ImGui::NextColumn();
                ImGui::TextColored(ImVec4(0.3f, 0.8f, 1.0f, 1.0f), "Exit Window (Sigmoid K):");
                ImGui::Text("  Base Window:       %.2fs", st.exitBaseWindow);
                ImGui::Text("  Weapon Penalty:    %+.2fs", st.exitWeightPenalty);
                ImGui::Text("  Arm Armor Penalty: %+.2fs", st.exitArmPenalty);
                ImGui::Text("  Fatigue Penalty:   %+.2fs", st.exitFatiguePenalty);
                ImGui::Text("  Arm Cond Penalty:  %+.2fs", st.exitArmConditionPenalty);
                ImGui::Text("  Strength Bonus:    %+.2fs", -st.exitStrBonus);
                ImGui::Text("  Crouch Penalty:    %+.2fs", st.exitCrouchPenalty);
                ImGui::Text("  Combat Pressure:   %+.2fs", -st.exitCombatPressureBonus);
                ImGui::Text("  Power Armor Bonus: %+.2fs", -st.exitPowerArmorBonus);
                ImGui::Text("  Total Exit Window:  %.2fs", st.exitTotalK);
                ImGui::Columns(1);
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Captured Exit Residual offsets ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Captured Exit Residual Offsets:");
                ImGui::Text("  Captured Translate: (%.3f, %.3f, %.3f) units", 
                    st.exitCapturedOffset.x, st.exitCapturedOffset.y, st.exitCapturedOffset.z);
                ImGui::Text("  Captured Rotate:    (%.2f°, %.2f°, %.2f°)",
                    st.exitCapturedRotOffset.x * (MathUtils::RAD_TO_DEG),
                    st.exitCapturedRotOffset.y * (MathUtils::RAD_TO_DEG),
                    st.exitCapturedRotOffset.z * (MathUtils::RAD_TO_DEG));
                ImGui::Spacing();

                // ── Section 4: Applied Offset ──
                // The literal value written to the weapon node (InertiaUpdate::SetSprintOffset,
                // direct-assignment — no spring integration is involved, see SprintTransition.cpp).
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Applied Offset (written to weapon node):");
                ImGui::Text("  Translate: (%.3f, %.3f, %.3f) units", stAppliedTrans.x, stAppliedTrans.y, stAppliedTrans.z);
                ImGui::Text("  Rotate:    (%.2f°, %.2f°, %.2f°)",
                    stAppliedRot.x * MathUtils::RAD_TO_DEG, stAppliedRot.y * MathUtils::RAD_TO_DEG, stAppliedRot.z * MathUtils::RAD_TO_DEG);
                ImGui::Text("  Raw deviation being negated (entry path): (%.3f, %.3f, %.3f) units",
                    st.lastTransDev.x, st.lastTransDev.y, st.lastTransDev.z);
                {
                    auto PlotAppliedColumns = [&](const char* title, const float* bufX, const float* bufY, const float* bufZ, const char* unit) {
                        ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), title);
                        float tempX[128], tempY[128], tempZ[128];
                        for (int i = 0; i < 128; ++i) {
                            int idx = (stHistoryIdx + i) % 128;
                            tempX[i] = bufX[idx];
                            tempY[i] = bufY[idx];
                            tempZ[i] = bufZ[idx];
                        }
                        ImGui::Columns(3, nullptr, false);
                        char labelX[32], labelY[32], labelZ[32];
                        std::snprintf(labelX, sizeof(labelX), "X (%s)", unit);
                        std::snprintf(labelY, sizeof(labelY), "Y (%s)", unit);
                        std::snprintf(labelZ, sizeof(labelZ), "Z (%s)", unit);
                        ImGui::PlotLines("##X", tempX, 128, 0, labelX, FLT_MAX, FLT_MAX, ImVec2(0, 35));
                        ImGui::NextColumn();
                        ImGui::PlotLines("##Y", tempY, 128, 0, labelY, FLT_MAX, FLT_MAX, ImVec2(0, 35));
                        ImGui::NextColumn();
                        ImGui::PlotLines("##Z", tempZ, 128, 0, labelZ, FLT_MAX, FLT_MAX, ImVec2(0, 35));
                        ImGui::Columns(1);
                    };
                    ImGui::Spacing();
                    PlotAppliedColumns("Applied Translate Oscilloscope", stAppliedTransX, stAppliedTransY, stAppliedTransZ, "units");
                    PlotAppliedColumns("Applied Rotate Oscilloscope", stAppliedRotR, stAppliedRotP, stAppliedRotY, "deg");
                }
            }

            // ── Reload ADS Hold ──────────────────────────────────────────────
            if (s_selectedSystemIndex == 21) {
                ImGui::Checkbox("Reload ADS Hold Enabled", &ReloadADSHold::kEnabled);
                ImGui::Separator();

                const auto rh = ReloadADSHold::GetDebugData();

                // Rolling history buffers
                static float rhNegHistory[128] = { 0.f };
                static float rhHeldTransX[128] = { 0.f }, rhHeldTransY[128] = { 0.f }, rhHeldTransZ[128] = { 0.f };
                static float rhHeldRotR[128] = { 0.f }, rhHeldRotP[128] = { 0.f }, rhHeldRotY[128] = { 0.f };
                static int   rhHistoryIdx = 0;
                float activeNeg = rh.active ? rh.neg : (rh.exiting ? rh.exitNeg : 0.f);
                rhNegHistory[rhHistoryIdx] = activeNeg;
                rhHeldTransX[rhHistoryIdx] = rh.heldOffset.x;
                rhHeldTransY[rhHistoryIdx] = rh.heldOffset.y;
                rhHeldTransZ[rhHistoryIdx] = rh.heldOffset.z;
                rhHeldRotR[rhHistoryIdx]   = rh.heldRotOffset.x * MathUtils::RAD_TO_DEG;
                rhHeldRotP[rhHistoryIdx]   = rh.heldRotOffset.y * MathUtils::RAD_TO_DEG;
                rhHeldRotY[rhHistoryIdx]   = rh.heldRotOffset.z * MathUtils::RAD_TO_DEG;
                rhHistoryIdx = (rhHistoryIdx + 1) % 128;

                // ── Section 1: State & Timers ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Hold State & Timers:");

                ImGui::Text("  Hold State:        "); ImGui::SameLine();
                if (rh.active) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Active (Holding)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                ImGui::Text("  Exit State:        "); ImGui::SameLine();
                if (rh.exiting) {
                    ImGui::TextColored(ImVec4(1.f, 0.5f, 0.f, 1.0f), "Exiting (Fading)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                }

                ImGui::Text("  Suppressed This Reload: "); ImGui::SameLine();
                if (rh.suppressedThisReload) {
                    ImGui::TextColored(ImVec4(1.f, 0.3f, 0.3f, 1.0f), "Yes (player released ADS)");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "No");
                }

                ImGui::Text("  Is Reloading:      %s", AnimEventHook::IsReloading() ? "Yes" : "No");
                ImGui::Text("  ADS Button Held:   %s", InputBlockHooks::IsADSButtonHeld() ? "Yes" : "No");
                ImGui::Text("  Ease Timer:        %.3fs", rh.easeTimer);
                ImGui::Text("  Exit Timer:        %.3fs / %.3fs", rh.exitTimer, rh.exitDurationSec);
                ImGui::Spacing();

                // ── Section 2: Negation Curve ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Negation Curve (rotation only - translation is always 100%):");
                ImGui::Text("  Begin Transition:  %.2fs | Blend Window: %.2fs | Sustain Floor: %.2f",
                    ReloadADSHold::kReloadHold_BeginTransitionSec, ReloadADSHold::kReloadHold_BlendWindowSec,
                    ReloadADSHold::kReloadHold_SustainFrac);
                ImGui::Text("  Current neg (rotation):  %.3f", rh.neg);
                {
                    ImVec2 canvas_pos = ImGui::GetCursorScreenPos();
                    ImVec2 canvas_size = ImVec2(180.f, 80.f);
                    ImDrawList* draw_list = ImGui::GetWindowDrawList();

                    draw_list->AddRectFilled(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(30, 30, 30, 255));
                    draw_list->AddRect(canvas_pos, ImVec2(canvas_pos.x + canvas_size.x, canvas_pos.y + canvas_size.y), IM_COL32(80, 80, 80, 255));

                    // Plot range: t from 0 to fixed 1.0s
                    const float max_t = 1.0f;
                    const float sustain = ReloadADSHold::kReloadHold_SustainFrac;
                    const float beginTransition = ReloadADSHold::kReloadHold_BeginTransitionSec;
                    const float blendWindow = ReloadADSHold::kReloadHold_BlendWindowSec;
                    auto negAt = [&](float t) {
                        float decayElapsed = (std::max)(0.f, t - beginTransition);
                        float decayLinear = blendWindow > 0.f ?
                            std::clamp(decayElapsed / blendWindow, 0.f, 1.f) : 1.f;
                        float decayBlend = MathUtils::SmootherStep01(decayLinear);
                        return 1.0f - decayBlend * (1.0f - sustain);
                    };
                    const int num_points = 40;
                    ImVec2 points[num_points];
                    for (int i = 0; i < num_points; ++i) {
                        float t = max_t * (float)i / (float)(num_points - 1);
                        float neg = negAt(t);

                        float norm_x = t / max_t;
                        float norm_y = neg; // neg is already 0..1
                        points[i] = ImVec2(canvas_pos.x + norm_x * canvas_size.x, canvas_pos.y + (1.0f - norm_y) * canvas_size.y);
                    }
                    for (int i = 0; i < num_points - 1; ++i) {
                        draw_list->AddLine(points[i], points[i+1], IM_COL32(0, 192, 255, 255), 2.0f);
                    }

                    // Dot representing current timer position
                    float cur_t = (std::min)(rh.easeTimer, max_t);
                    float cur_neg = negAt(cur_t);

                    float norm_x = cur_t / max_t;
                    float norm_y = cur_neg;
                    ImVec2 curPos = ImVec2(canvas_pos.x + norm_x * canvas_size.x, canvas_pos.y + (1.0f - norm_y) * canvas_size.y);

                    if (rh.active) {
                        draw_list->AddCircleFilled(curPos, 4.5f, IM_COL32(255, 80, 80, 255));
                        draw_list->AddCircle(curPos, 6.0f, IM_COL32(255, 255, 255, 255), 12, 1.5f);
                    } else {
                        draw_list->AddCircleFilled(curPos, 3.5f, IM_COL32(150, 150, 150, 255));
                    }
                    ImGui::Dummy(canvas_size);
                }
                ImGui::Spacing();

                // Plot active negation fraction over time
                float tempNeg[128];
                for (int i = 0; i < 128; ++i) {
                    tempNeg[i] = rhNegHistory[(rhHistoryIdx + i) % 128];
                }
                ImGui::PlotLines("##ReloadHoldNegPlot", tempNeg, 128, 0, "Active Negation Timeline", 0.f, 1.f, ImVec2(-1, 35));
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 3: Held Offsets ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Live Held Offsets:");
                ImGui::Text("  Translate: (%.3f, %.3f, %.3f) units",
                    rh.heldOffset.x, rh.heldOffset.y, rh.heldOffset.z);
                ImGui::Text("  Rotate:    (%.2f°, %.2f°, %.2f°)",
                    rh.heldRotOffset.x * MathUtils::RAD_TO_DEG,
                    rh.heldRotOffset.y * MathUtils::RAD_TO_DEG,
                    rh.heldRotOffset.z * MathUtils::RAD_TO_DEG);
                {
                    auto PlotHeldColumns = [&](const char* title, const float* bufX, const float* bufY, const float* bufZ, const char* unit) {
                        ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), title);
                        float tempX[128], tempY[128], tempZ[128];
                        for (int i = 0; i < 128; ++i) {
                            int idx = (rhHistoryIdx + i) % 128;
                            tempX[i] = bufX[idx];
                            tempY[i] = bufY[idx];
                            tempZ[i] = bufZ[idx];
                        }
                        ImGui::Columns(3, nullptr, false);
                        char labelX[32], labelY[32], labelZ[32];
                        std::snprintf(labelX, sizeof(labelX), "X (%s)", unit);
                        std::snprintf(labelY, sizeof(labelY), "Y (%s)", unit);
                        std::snprintf(labelZ, sizeof(labelZ), "Z (%s)", unit);
                        ImGui::PlotLines("##X", tempX, 128, 0, labelX, FLT_MAX, FLT_MAX, ImVec2(0, 35));
                        ImGui::NextColumn();
                        ImGui::PlotLines("##Y", tempY, 128, 0, labelY, FLT_MAX, FLT_MAX, ImVec2(0, 35));
                        ImGui::NextColumn();
                        ImGui::PlotLines("##Z", tempZ, 128, 0, labelZ, FLT_MAX, FLT_MAX, ImVec2(0, 35));
                        ImGui::Columns(1);
                    };
                    ImGui::Spacing();
                    PlotHeldColumns("Held Translate Oscilloscope", rhHeldTransX, rhHeldTransY, rhHeldTransZ, "units");
                    PlotHeldColumns("Held Rotate Oscilloscope", rhHeldRotR, rhHeldRotP, rhHeldRotY, "deg");
                }
                ImGui::Spacing();

                // ── Section 4: Captured Exit Residual Offsets ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Captured Exit Residual Offsets:");
                ImGui::Text("  Captured Translate: (%.3f, %.3f, %.3f) units",
                    rh.exitCapturedOffset.x, rh.exitCapturedOffset.y, rh.exitCapturedOffset.z);
                ImGui::Text("  Captured Rotate:    (%.2f°, %.2f°, %.2f°)",
                    rh.exitCapturedRotOffset.x * MathUtils::RAD_TO_DEG,
                    rh.exitCapturedRotOffset.y * MathUtils::RAD_TO_DEG,
                    rh.exitCapturedRotOffset.z * MathUtils::RAD_TO_DEG);
                ImGui::Spacing();

                // ── Section 5: Movement Speed Clamp ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Movement Speed Clamp (ratio-based via MovementData):");
                ImGui::Text("  Last Known Aim Speed Ratio: %.3f", rh.lastKnownAimSpeedRatio);
                ImGui::Text("  Live Base Speed Frac:       %.3f (1.0 = 100%%, tracks MAIM/Sprint modifiers)", rh.liveBaseSpeedFrac);
                ImGui::Text("  Applied Ceiling:            %.2f", rh.appliedCeiling);
                ImGui::Spacing();

                // ── Section 6: Camera Anchor-Swap Compensation ──
                // camComp fixes the viewmodel-slide artifact caused by the engine teleporting the
                // "Camera" bone between the sight/scope anchor and the hipfire anchor on ADS toggle
                // (see ProjectCamDispToScreen / s_frozenCamComp in ReloadADSHold.cpp). This is the
                // one real subsystem behind this feature's translation negation that wasn't
                // previously visible in the overlay.
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Camera Anchor-Swap Compensation:");
                ImGui::Text("  State: "); ImGui::SameLine();
                if (!rh.active && !rh.exiting) {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Inactive");
                } else if (rh.camCompFrozen) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Frozen (blend settled)");
                } else {
                    ImGui::TextColored(ImVec4(1.f, 0.8f, 0.2f, 1.0f), "Live (tracking anchor-swap blend)");
                }
                ImGui::Text("  Screen-space comp: (%.3f, %.3f, %.3f) units", rh.camComp.x, rh.camComp.y, rh.camComp.z);
                ImGui::Text("  World-space vec:   (%.3f, %.3f, %.3f) units (CameraHooks pivot offset, depth-excluded)",
                    rh.camCompWorldVec.x, rh.camCompWorldVec.y, rh.camCompWorldVec.z);
                ImGui::Text("  Post-comp transDev: (%.3f, %.3f, %.3f) units (raw deviation being negated)",
                    rh.lastTransDev.x, rh.lastTransDev.y, rh.lastTransDev.z);
            }

            // ── Sprint Modulation ────────────────────────────────────────────
            if (s_selectedSystemIndex == 24) {
                ImGui::Checkbox("Sprint Speed Modulation Enabled", &SprintSpeedModulation::kEnabled);
                ImGui::Separator();

                const auto ssm = SprintSpeedModulation::GetDebugData();

                if (ssm.prevSprinting) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "Sprinting State:    Sprinting");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "Sprinting State:    Not Sprinting");
                }

                ImGui::Text("Pre-Sprint Speed:   %.1f", ssm.preSprintSpeedMult);
                ImGui::Text("Applied Modifier:   %.3f", ssm.appliedModifier);

                ImGui::Spacing();
                ImGui::Text("Linear Progress:    %.3f", ssm.linearProgress);
                ImGui::ProgressBar(ssm.linearProgress, ImVec2(-1.f, 0.f));
                ImGui::Text("Current Blend (x^4): %.3f", ssm.currentBlend);

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Ramp Scaling Components:");
                ImGui::Text("  Base Ramp Time:    %.2fs", ssm.baseRampTime);

                const float wPenalty = ssm.weaponLerp * ssm.weightRampPenalty_Seconds;
                const float aPenalty = ssm.armorLerp  * ssm.armorRampPenalty_Seconds;
                const float fPenalty = (1.f - ssm.apRatio) * ssm.fatigueRampPenalty_Seconds;
                const float lPenalty = (1.f - ssm.legCond) * ssm.legConditionRampPenalty_Seconds;
                const float aBonus   = ssm.agiLerp    * ssm.agilityRampBonus_Seconds;

                ImGui::Text("  Weapon Wt Penalty: +%.2fs  (%.0f%% weight)", wPenalty, ssm.weaponLerp * 100.f);
                ImGui::Text("  Armor Wt Penalty:  +%.2fs  (%.0f%% weight)", aPenalty, ssm.armorLerp * 100.f);
                ImGui::Text("  Fatigue Penalty:   +%.2fs  (%.0f%% exhausted)", fPenalty, (1.f - ssm.apRatio) * 100.f);
                ImGui::Text("  Leg Cripple Pen:   +%.2fs  (%.0f%% crippled)", lPenalty, (1.f - ssm.legCond) * 100.f);
                ImGui::Text("  Agility Bonus:     -%.2fs  (%.0f%% agility)", aBonus, ssm.agiLerp * 100.f);

                const float cPenalty = ssm.crouchBlend * ssm.crouchRampPenalty_Seconds;
                const float cpPenalty = ssm.combatPressure * ssm.combatPressureRampPenalty_Seconds;
                ImGui::Text("  Crouch Penalty:    +%.2fs  (%.0f%% crouched)", cPenalty, ssm.crouchBlend * 100.f);
                ImGui::Text("  Combat Pressure:   +%.2fs  (%.0f%% pressure)", cpPenalty, ssm.combatPressure * 100.f);
                ImGui::Text("  Power Armor Bonus: %s%.2fs", ssm.inPowerArmor ? "-" : "", ssm.inPowerArmor ? ssm.powerArmorRampBonus_Seconds : 0.f);

                ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.3f, 1.0f), "  Total Ramp Time:   %.2fs (Min: %.2fs)", ssm.rampTime, ssm.minRampTime);

            }

            // ── Fatigue Oscillator ───────────────────────────────────────────
            if (s_selectedSystemIndex == 5) {
                const auto sway = FatigueOscillator::GetDebugData();

                ImGui::Checkbox("Fatigue Oscillator Enabled", &FatigueOscillator::kEnabled);
                if (sway.enabled) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  Feature ENABLED");
                } else {
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.2f, 1.0f), "  Feature DISABLED (kEnabled=false)");
                }
                ImGui::Separator();

                // Rolling Lissajous trail buffer
                static float historyX[128] = { 0.f };
                static float historyY[128] = { 0.f };
                static int historyIdx = 0;

                // Save to rolling buffer (using currentYaw for X, currentPitch for Y)
                historyX[historyIdx] = sway.currentYaw;
                historyY[historyIdx] = sway.currentPitch;
                historyIdx = (historyIdx + 1) % 128;

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Sway Trajectory (Lissajous figure-8):");

                ImDrawList* drawList = ImGui::GetWindowDrawList();
                ImVec2 canvasPos = ImGui::GetCursorScreenPos();
                float canvasSize = 150.f;
                ImVec2 canvasEnd = ImVec2(canvasPos.x + canvasSize, canvasPos.y + canvasSize);

                // Bounding box + background
                drawList->AddRectFilled(canvasPos, canvasEnd, IM_COL32(20, 20, 20, 255));
                drawList->AddRect(canvasPos, canvasEnd, IM_COL32(100, 100, 100, 255));

                // Crosshair lines
                ImVec2 center = ImVec2(canvasPos.x + canvasSize * 0.5f, canvasPos.y + canvasSize * 0.5f);
                drawList->AddLine(ImVec2(canvasPos.x, center.y), ImVec2(canvasEnd.x, center.y), IM_COL32(60, 60, 60, 255));
                drawList->AddLine(ImVec2(center.x, canvasPos.y), ImVec2(center.x, canvasEnd.y), IM_COL32(60, 60, 60, 255));

                // Map to canvas. Scale factor of 0.035 radians corresponds to boundaries.
                const float maxVal = 0.035f;
                auto MapToCanvas = [&](float yaw, float pitch) -> ImVec2 {
                    float normX = yaw / maxVal;
                    float normY = pitch / maxVal;
                    normX = std::clamp(normX, -1.f, 1.f);
                    normY = std::clamp(normY, -1.f, 1.f);
                    return ImVec2(
                        center.x + normX * (canvasSize * 0.5f),
                        center.y - normY * (canvasSize * 0.5f) // invert Y for screen space
                    );
                };

                // Draw historical trail
                for (int i = 0; i < 127; ++i) {
                    int idx1 = (historyIdx + i) % 128;
                    int idx2 = (idx1 + 1) % 128;
                    ImVec2 p1 = MapToCanvas(historyX[idx1], historyY[idx1]);
                    ImVec2 p2 = MapToCanvas(historyX[idx2], historyY[idx2]);
                    float t = (float)i / 127.f;
                    int alpha = static_cast<int>(t * 180.f) + 20;
                    drawList->AddLine(p1, p2, IM_COL32(255, 180, 50, alpha), 1.5f);
                }

                // Draw current position
                ImVec2 currentPos = MapToCanvas(sway.currentYaw, sway.currentPitch);
                drawList->AddCircleFilled(currentPos, 4.f, IM_COL32(255, 100, 0, 255));

                // Reserve canvas space in layout
                ImGui::Dummy(ImVec2(canvasSize, canvasSize));
                ImGui::Spacing();

                // Scrolling breathing waveforms
                static float breathingHistory1[128] = { 0.f };
                static float breathingHistory2[128] = { 0.f };
                static int breathingHistoryIdx = 0;

                breathingHistory1[breathingHistoryIdx] = std::sin(sway.effectivePhase1);
                breathingHistory2[breathingHistoryIdx] = std::sin(sway.effectivePhase2);
                breathingHistoryIdx = (breathingHistoryIdx + 1) % 128;

                float temp1[128];
                float temp2[128];
                for (int i = 0; i < 128; ++i) {
                    temp1[i] = breathingHistory1[(breathingHistoryIdx + i) % 128];
                    temp2[i] = breathingHistory2[(breathingHistoryIdx + i) % 128];
                }

                ImGui::PlotLines("Horiz Wave", temp1, 128, 0, nullptr, -1.f, 1.f, ImVec2(0, 40));
                ImGui::PlotLines("Vert Wave", temp2, 128, 0, nullptr, -1.f, 1.f, ImVec2(0, 40));
                ImGui::Spacing();

                // Detailed Sway Telemetry
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Oscillator States:");
                ImGui::Text("  Freq 1 (Horiz):    %.3f Hz", sway.freq1);
                ImGui::Text("  Freq 2 (Vert):     %.3f Hz", sway.freq2);
                ImGui::Text("  Cycle 1:           %.3f", sway.breathingCycle1);
                ImGui::Text("  Cycle 2:           %.3f", sway.breathingCycle2);

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Sway Amplitude Components:");
                ImGui::Text("  Base Amplitude:    %.4f r (Yaw: %.4f, Pitch: %.4f)", sway.amplitude, sway.currentYaw, sway.currentPitch);
                ImGui::Text("  Decoupled Scale:   %.3f", sway.ampScale);
                ImGui::Text("  Inertia Blend:     %.3f", sway.blendFactor);
                ImGui::Text("  Stance Crouch Mult: %.3f", sway.stanceMult);
                ImGui::Text("  Movement Speed Pen: %.3f", sway.speedPenalty);
                ImGui::Text("  Proximity Brace:   %.3f", sway.braceMult);
                ImGui::Text("  Sway Floor:        %.3f (base %.2f + weight %.3f + arm cond %.3f)",
                    sway.effectiveSwayFloor, FatigueOscillator::kSwayFloor, sway.floorWeightBonus, sway.floorArmCondBonus);
                ImGui::Text("  Combat Pressure:   %.3fx", sway.combatPressureMult);
                ImGui::Text("  Power Armor Mult:  %.3fx", sway.powerArmorMult);
                ImGui::Text("  Sniper Perk Mult:  %.3fx (Rank: %d)", sway.sniperMult, SpecialScaling::GetSniperPerkRank());

                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "External Inputs:");
                ImGui::Text("  AP Ratio:          %.3f", sway.inputApRatio);
                ImGui::Text("  Stability Factor:  %.3f", sway.inputStability);

            }

            // ── Instability Layer ────────────────────────────────────────────
            if (s_selectedSystemIndex == 11) {
                ImGui::Checkbox("Instability Oscillation Enabled", &InstabilityLayer::kEnabled);
                ImGui::Separator();

                const auto il = InstabilityLayer::GetDebugData();
                const float radToDeg = MathUtils::RAD_TO_DEG;

                // ── Section 1: External-Motion Speed Signal ──
                // Source 1 (world-camera swing, CameraHooks::GetWeaponNodeCamRelRenderPos/
                // GetBarrelPoseDeviation — see CameraHooks.cpp's "CAMERA IDENTITY" block) only
                // accumulates while animGateOpen is true (ClipSpeed draw/chamber/reload,
                // RelaxedLower::IsTransitioning, ReloadADSHold::IsActive/IsLingering,
                // SprintTransition::IsTracking, or CameraHooks::IsADSTracking), further gated by
                // stance-transition/fire below. Source 2 (twelve direct-read systems — CQB Aiming,
                // WeaponDrift, SpeedLower, CrouchLower, Flinch, LeanPositioning, LookInertia,
                // PitchLeveling, ProximityLower, JumpImpulse, StrafeRoll, WaterRaise) is ungated and
                // always contributes. See Tick's comment in InstabilityLayer.cpp for the full
                // rationale. Genuine unbounded units (game-units/sec, rad/sec), not a pre-normalized
                // [0,1] fraction, so the ref-speed sliders below have real headroom.
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "External Motion Speed (gated world-camera swing + ungated direct-read systems):");
                ImGui::Text("  Speed Trans:       %.2f u/s", il.externalSpeedTrans);
                ImGui::Text("  Speed Rot:         %.2f deg/s", il.externalSpeedRot * radToDeg);
                if (il.animGateOpen) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  Anim Gate OPEN (ClipSpeed/RelaxedLower/ReloadADSHold/SprintTransition/ADS)");
                } else {
                    ImGui::TextDisabled("  Anim Gate: closed (world-camera source frozen)");
                }
                if (il.stanceTransitionGated) {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "  Stance Transition Active — tracking frozen this frame");
                } else {
                    ImGui::TextDisabled("  Stance Transition: inactive");
                }
                if (il.fireGated) {
                    ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.4f, 1.0f), "  Fire Suppress Active (RaiseSuppression) — tracking frozen this frame");
                } else {
                    ImGui::TextDisabled("  Fire Suppress: inactive");
                }
                ImGui::Spacing();

                // Rolling history buffer for the speed signals
                static float speedTransHist[128] = { 0.f }, speedRotHist[128] = { 0.f };
                static int speedHistIdx = 0;
                speedTransHist[speedHistIdx] = il.externalSpeedTrans;
                speedRotHist[speedHistIdx] = il.externalSpeedRot * radToDeg;
                speedHistIdx = (speedHistIdx + 1) % 128;

                auto PlotTimelineLocal = [](const char* name, const float* hist, int histIdx, float maxVal) {
                    float temp[128];
                    for (int i = 0; i < 128; ++i) {
                        temp[i] = hist[(histIdx + i) % 128];
                    }
                    ImGui::PlotLines(name, temp, 128, 0, nullptr, 0.f, maxVal, ImVec2(-1, 35));
                };
                PlotTimelineLocal("##SpeedTrans", speedTransHist, speedHistIdx, (std::max)(10.f, il.externalSpeedTrans * 1.5f));
                PlotTimelineLocal("##SpeedRot", speedRotHist, speedHistIdx, (std::max)(10.f, il.externalSpeedRot * radToDeg * 1.5f));
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 2: Oscillation ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Oscillation:");
                ImGui::Text("  Amplitude Mult:    %.3f (raw %.3f, smoothed via ampSmoothingTau)", il.ampMult, il.ampMultRaw);
                ImGui::ProgressBar(il.ampMult, ImVec2(-1.f, 12.f));
                ImGui::Text("  Phase 1 / 2:       %.3f / %.3f rad", il.oscPhase1, il.oscPhase2);
                ImGui::Text("  Current R/P/Y:     %.3f / %.3f / %.3f deg", il.currentRoll * radToDeg, il.currentPitch * radToDeg, il.currentYaw * radToDeg);
                ImGui::Spacing();

                // ── Section 2b: Player-State Scaling ──
                // Contributor mult applied multiplicatively to the configured maxOscRollDeg/
                // PitchDeg/YawDeg (magnitudeMult) and ampSmoothingTau (tauMult) — see
                // InstabilityLayer.h's ScalingTuning doc comment. Unclamped against the base.
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Player-State Scaling (magnitude & tau, unclamped against base):");
                ImGui::Text("  Magnitude Mult:    %.3f", il.magnitudeMult);
                ImGui::Text("  Tau Mult:          %.3f", il.tauMult);
                ImGui::Text("  Weapon Weight:     %.3f", il.weaponWeightLerp);
                ImGui::Text("  Arm Armor Weight:  %.3f", il.armArmorWeightLerp);
                ImGui::Text("  Strength Bonus:    %.3f", il.strengthBonus);
                ImGui::Text("  AP Ratio:          %.3f", il.apRatio);
                ImGui::Text("  Arm Condition:     %.3f", il.armCondition);
                ImGui::Text("  Speed Factor:      %.3f", il.speedFactor);
                ImGui::Text("  Crouch Active:     %s", il.crouchActive ? "true" : "false");
                ImGui::Text("  Combat Pressure:   %.3f", il.combatPressure);
                ImGui::Text("  In Power Armor:    %s", il.inPowerArmor ? "true" : "false");
                ImGui::Spacing();

                // ── Section 3: Live Tuning ──
                if (ImGui::CollapsingHeader("Tuning (live, no rebuild needed)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    static InstabilityLayer::Params s_ilParams = InstabilityLayer::GetParams();
                    static bool s_ilParamsInit = false;
                    if (!s_ilParamsInit) {
                        s_ilParams = InstabilityLayer::GetParams();
                        s_ilParamsInit = true;
                    }

                    bool changed = false;
                    changed |= ImGui::SliderFloat("Max Osc Roll (deg)", &s_ilParams.maxOscRollDeg, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Max Osc Pitch (deg)", &s_ilParams.maxOscPitchDeg, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Max Osc Yaw (deg)", &s_ilParams.maxOscYawDeg, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Osc Freq Primary (Hz)", &s_ilParams.oscFreqPrimary, 0.1f, 3.f, "%.2f");
                    changed |= ImGui::SliderFloat("Osc Freq Secondary (Hz)", &s_ilParams.oscFreqSecond, 0.1f, 3.f, "%.2f");
                    changed |= ImGui::SliderFloat("External Ref Speed Trans (u/s)", &s_ilParams.externalRefSpeedTrans, 1.f, 200.f, "%.1f");
                    {
                        float refRotDeg = s_ilParams.externalRefSpeedRot * radToDeg;
                        if (ImGui::SliderFloat("External Ref Speed Rot (deg/s)", &refRotDeg, 5.f, 500.f, "%.1f")) {
                            s_ilParams.externalRefSpeedRot = MathUtils::DegToRad(refRotDeg);
                            changed = true;
                        }
                    }
                    changed |= ImGui::SliderFloat("Amplitude Smoothing Tau (s)", &s_ilParams.ampSmoothingTau, 0.01f, 1.f, "%.3f");

                    ImGui::Spacing();
                    ImGui::TextDisabled("Per-System Direct-Read Weights (0 = disable that system's contribution here only):");
                    changed |= ImGui::SliderFloat("Weight: CQB Aiming", &s_ilParams.weightCQBAiming, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Weapon Drift", &s_ilParams.weightWeaponDrift, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Flinch", &s_ilParams.weightFlinch, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Flinch Explosion", &s_ilParams.weightFlinchExplosion, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Speed Lower", &s_ilParams.weightSpeedLower, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Crouch Lower", &s_ilParams.weightCrouchLower, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Lean Positioning", &s_ilParams.weightLeanPositioning, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Look Inertia", &s_ilParams.weightLookInertia, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Pitch Leveling", &s_ilParams.weightPitchLeveling, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Proximity Lower", &s_ilParams.weightProximityLower, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Jump Impulse", &s_ilParams.weightJumpImpulse, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Strafe Roll", &s_ilParams.weightStrafeRoll, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Water Raise", &s_ilParams.weightWaterRaise, 0.f, 5.f, "%.2f");

                    ImGui::Spacing();
                    ImGui::TextDisabled("Gate-System Weights (source 1, world-camera swing — largest applicable weight wins when gates overlap):");
                    changed |= ImGui::SliderFloat("Weight: Clip Speed (draw/sheathe)", &s_ilParams.weightClipSpeedDraw, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Clip Speed (chamber)", &s_ilParams.weightClipSpeedChamber, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Clip Speed (reload)", &s_ilParams.weightClipSpeedReload, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Relaxed Lower", &s_ilParams.weightRelaxedLower, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Reload ADS Hold", &s_ilParams.weightReloadADSHold, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: Sprint Transition", &s_ilParams.weightSprintTransition, 0.f, 5.f, "%.2f");
                    changed |= ImGui::SliderFloat("Weight: ADS Follower", &s_ilParams.weightADSFollower, 0.f, 5.f, "%.2f");

                    ImGui::Spacing();
                    ImGui::TextDisabled("Magnitude Scaling (multiplies maxOscRollDeg/PitchDeg/YawDeg):");
                    changed |= ImGui::SliderFloat("Magnitude: Weapon Weight Penalty", &s_ilParams.magnitudeTuning.weaponWeightPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Arm Armor Weight Penalty", &s_ilParams.magnitudeTuning.armWeightPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Move Speed Penalty", &s_ilParams.magnitudeTuning.moveSpeedPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Fatigue Penalty", &s_ilParams.magnitudeTuning.fatiguePenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Arm Condition Penalty", &s_ilParams.magnitudeTuning.armConditionPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Strength Bonus", &s_ilParams.magnitudeTuning.strengthBonus, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Crouch Bonus", &s_ilParams.magnitudeTuning.crouchBonus, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Combat Pressure Penalty", &s_ilParams.magnitudeTuning.combatPressurePenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Magnitude: Power Armor Bonus", &s_ilParams.magnitudeTuning.powerArmorBonus, 0.f, 1.f, "%.2f");

                    ImGui::Spacing();
                    ImGui::TextDisabled("Tau Scaling (multiplies ampSmoothingTau):");
                    changed |= ImGui::SliderFloat("Tau: Weapon Weight Penalty", &s_ilParams.tauTuning.weaponWeightPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Arm Armor Weight Penalty", &s_ilParams.tauTuning.armWeightPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Move Speed Penalty", &s_ilParams.tauTuning.moveSpeedPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Fatigue Penalty", &s_ilParams.tauTuning.fatiguePenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Arm Condition Penalty", &s_ilParams.tauTuning.armConditionPenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Strength Bonus", &s_ilParams.tauTuning.strengthBonus, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Crouch Bonus", &s_ilParams.tauTuning.crouchBonus, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Combat Pressure Penalty", &s_ilParams.tauTuning.combatPressurePenalty, 0.f, 1.f, "%.2f");
                    changed |= ImGui::SliderFloat("Tau: Power Armor Bonus", &s_ilParams.tauTuning.powerArmorBonus, 0.f, 1.f, "%.2f");

                    if (changed) {
                        InstabilityLayer::SetParams(s_ilParams);
                    }

                    if (ImGui::Button("Reset to Defaults")) {
                        s_ilParams = InstabilityLayer::Params{};
                        InstabilityLayer::SetParams(s_ilParams);
                    }
                }
            }

            // ── Fatigue System ───────────────────────────────────────────────
            if (s_selectedSystemIndex == 6) {
                ImGui::Checkbox("Fatigue System Enabled", &FatigueSystem::kEnabled);
                ImGui::TextDisabled("  Only gates AP-cost side effects; scaling factors stay live below regardless");
                ImGui::Separator();

                const auto fs = FatigueSystem::GetDebugData();

                // Section 1: ADS & AP Usage
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "ADS & AP Stamina Management:");
                
                if (fs.adsActive) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  ADS State:         Active");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "  ADS State:         Inactive");
                }
                
                ImGui::Text("  AP Level:          %.1f / %.1f", fs.currentAP, fs.maxAP);
                ImGui::Text("  AP Ratio:          %.3f", fs.apRatio);
                ImGui::ProgressBar(fs.apRatio, ImVec2(-1.f, 0.f));
                ImGui::Spacing();

                if (fs.frozenAP >= 0.f) {
                    ImGui::Text("  Stationary Latch:  %.1f AP (AP Frozen)", fs.frozenAP);
                } else {
                    ImGui::Text("  Stationary Latch:  Inactive");
                }

                ImGui::Text("  Moving AP Drain:   %.3f AP/s", fs.effectiveDrainRate);
                ImGui::Text("  Crouch AP Regen:   %.3f AP/s (Vanilla: %.3f)", fs.activeCrouchRegen, fs.vanillaRegenRate);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Painkiller Override (MAIM Redux):");
                {
                    const auto lpo = LimbPainOverride::GetDebugData();
                    ImGui::Text("  Effect_Painkillers:"); ImGui::SameLine();
                    if (lpo.formResolved) {
                        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "FOUND (MAIM.esp:0xA7) - native MagicTarget::HasEffect check");
                    } else {
                        ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f), "NOT FOUND (Override Disabled)");
                    }

                    if (lpo.active) {
                        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  Painkillers ACTIVE - Arm/Leg condition scaling masked to 100%%");
                    } else {
                        ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "  Painkillers inactive");
                    }
                }
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Handling Factors:");
                ImGui::Text("  Control Factor:    %.3f (Stiffness scaling)", fs.controlFactor);
                ImGui::Text("  Spring Ctrl Fact:  %.3f (Transition scaling)", fs.springControlFactor);
                ImGui::Text("  Stability Factor:  %.3f (Sway/Recoil scaling)", fs.stabilityFactor);
                ImGui::Text("  Arm Health:        %.0f%%", fs.armCondition * 100.f);
                ImGui::Separator();
                ImGui::Spacing();

                // Section 2: Jump Height Scaling
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Jump Height Scaling:");
                
                if (fs.isJumping) {
                    ImGui::TextColored(ImVec4(1.f, 0.5f, 0.f, 1.0f), "  Jump State:        Jumping");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "  Jump State:        Grounded");
                }

                if (fs.baseJumpHeight >= 0.f) {
                    ImGui::Text("  Base Jump Height:  %.3f units", fs.baseJumpHeight);
                    ImGui::Text("  Scald Jump Height: %.3f units", fs.currentJumpHeight);
                } else {
                    ImGui::TextDisabled("  Height Telemetry:  (not captured yet)");
                }
                ImGui::Text("  AP Cost on Jump:   %.2f AP", fs.jumpCost);
                ImGui::Text("  Leg Health:        %.0f%%", fs.legCondition * 100.f);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Jump Multipliers:");
                ImGui::Text("  Weight Penalty:    %.3fx", fs.weightMult);
                ImGui::Text("  Fatigue Penalty:   %.3fx", fs.fatigueMult);
                ImGui::Text("  Strength Bonus:    %.3fx", fs.strMult);
                ImGui::Text("  Speed Bonus:       %.3fx", fs.speedMult);
                ImGui::Text("  Leg Penalty:       %.3fx", fs.legMult);

            }

            // ── Fire Deviation ───────────────────────────────────────────────
            if (s_selectedSystemIndex == 7) {
                ImGui::Checkbox("Show Aim Reticle", &s_drawReticle);
                ImGui::SameLine();
                ImGui::Checkbox("Show Overhead Diagram", &s_drawOverhead);

                {
                    const float liveFov = CameraHooks::GetCurrentVerticalFovRad();
                    if (liveFov > 0.001f) {
                        ImGui::Text("World FOV (live, vertical): %.1f deg", ToDeg(liveFov));
                    } else {
                        ImGui::TextDisabled("World FOV: camera not resolved yet, using manual override");
                    }
                    ImGui::SliderFloat("World FOV Override", &s_worldFovDeg, 50.f, 120.f, "%.0f deg");
                }
                ImGui::Separator();
                ImGui::Spacing();

                if (s_drawOverhead) {
                    ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Overhead Muzzle Origin Diagram:");
                    DrawOverheadDiagram();
                    ImGui::Spacing();
                }

                const RE::NiPoint3 muzOff = CameraHooks::GetMuzzleCamRelRenderPos();
                const bool hasMuz = muzOff.x != FLT_MAX;

                if (hasMuz) {
                    const float wx = camPos.x + muzOff.x;
                    const float wy = camPos.y + muzOff.y;
                    const float wz = camPos.z + muzOff.z;
                    ImGui::Text("Muz Offset:     (%.2f, %.2f, %.2f)", muzOff.x, muzOff.y, muzOff.z);
                    ImGui::Text("Muz World:      (%.1f, %.1f, %.1f)", wx, wy, wz);
                    float az, el;
                    WorldVecToAngles(muzOff.x, muzOff.y, muzOff.z, az, el);
                    ImGui::Text("Cam->Muz Dir:   az %.2f°  el %.2f°", az, el);
                } else {
                    ImGui::TextDisabled("Muz Offset: (no fireNode)");
                }

            }

            // ── Wet Shiver ───────────────────────────────────────────────────
            if (s_selectedSystemIndex == 31) {
                const auto ws = WetShiver::GetDebugData();

                ImGui::Checkbox("Draw fake-interior volumes (pink wireframe)", &s_drawShelterVolumes);
                ImGui::Separator();

                ImGui::Checkbox("Wet Shiver Enabled", &WetShiver::kEnabled);
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Wet Shiver Status:");
                if (ws.enabled) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  Feature ENABLED");
                } else {
                    ImGui::TextColored(ImVec4(1.0f, 0.5f, 0.2f, 1.0f), "  Feature DISABLED (kEnabled=false)");
                }
                if (ws.inPowerArmor) {
                    ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
                        "  In Power Armor - accumulation gated (cool-down only)");
                }
                if (ws.hasAquaticBreathing) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f),
                        "  Aquaboy/Aquagirl owned - output MASKED (envelopes still track underneath)");
                }
                ImGui::Separator();
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Detection:");
                ImGui::Text("  Rainy weather:  %s", ws.rainWeatherActive ? "YES" : "no");
                ImGui::Text("  Under cover:    %s", ws.rainCovered ? "YES" : "no");
                ImGui::Text("  Rain exposed:   %s", ws.rainExposed ? "YES" : "no");
                if (ws.rainWeatherActive) {
                    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                        "    ASPC refs: %d | nearest dist %.0f",
                        ws.aspcRefsInCell, ws.nearestShelterDist);
                    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                        "    prim type=%d radii=(%.0f, %.0f, %.0f)",
                        ws.primType, ws.primRx, ws.primRy, ws.primRz);
                    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                        "    matched: isInterior=%d weatherAtten=%d",
                        ws.matchedInterior ? 1 : 0, ws.matchedAtten);
                    ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                        "    next volume rescan in %.1f s | next containment check in %.1f s",
                        ws.shelterScanRemain, ws.shelterContainRemain);
                } else {
                    ImGui::TextColored(ImVec4(0.5f, 0.5f, 0.5f, 1.0f),
                        "    shelter scan skipped (not raining) — no-op");
                }
                ImGui::Text("  In water:       %s", ws.inWater ? "YES" : "no");
                ImGui::Text("  Submersion:     %.2f", ws.submersionFrac);
                ImGui::Text("    waterH(game): %.1f   feetZ: %.1f", ws.waterHeightGame, ws.feetZ);
                ImGui::Text("    depth(game):  %.1f   actorH(game): %.1f", ws.waterDepthGame, ws.actorHeightGame);
                ImGui::Spacing();

                auto phaseText = [](int p) -> const char* {
                    switch (p) {
                        case 1:  return "ACCUMULATING";
                        case 2:  return "holding (in grace)";
                        case 3:  return "decaying";
                        default: return "idle";
                    }
                };
                auto phaseColor = [](int p) -> ImVec4 {
                    switch (p) {
                        case 1:  return ImVec4(0.3f, 1.0f, 0.3f, 1.0f);  // green
                        case 2:  return ImVec4(1.0f, 0.85f, 0.3f, 1.0f); // yellow
                        case 3:  return ImVec4(0.4f, 0.7f, 1.0f, 1.0f);  // blue
                        default: return ImVec4(0.6f, 0.6f, 0.6f, 1.0f);  // gray
                    }
                };
                // soak bar: [0,maxGrace] shown as 0..1 fill (empty = decay edge, full = accumulate edge).
                auto soakBar = [](float soak, float maxGrace) {
                    const float norm = maxGrace > 0.f ? soak / maxGrace : 0.f;
                    char lbl[32];
                    std::snprintf(lbl, sizeof(lbl), "soak %.1f / %.0f", soak, maxGrace);
                    ImGui::ProgressBar(norm < 0.f ? 0.f : (norm > 1.f ? 1.f : norm), ImVec2(-1, 0), lbl);
                };

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Rain:");
                ImGui::Text("  State:");
                ImGui::SameLine();
                ImGui::TextColored(phaseColor(ws.rainPhase), "%s%s", phaseText(ws.rainPhase),
                    ws.rainActive ? "  [exposed]" : "");
                ImGui::Text("  Soak:");
                ImGui::SameLine();
                soakBar(ws.rainSoak, WetShiver::kRainGraceSeconds);
                if (ws.rainActive)
                    ImGui::Text("  accumulates in %.1f s", ws.rainAccumRemain);
                else
                    ImGui::Text("  decays in %.1f s", ws.rainDecayRemain);
                ImGui::Text("  Envelope:");
                ImGui::SameLine();
                ImGui::ProgressBar(ws.rainEnv, ImVec2(-1, 0));
                ImGui::Text("  Magnitude:      %.3f  (cool-down %.0f s)",
                    ws.rainMag, WetShiver::kRainCooldownSeconds);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Water:");
                ImGui::Text("  State:");
                ImGui::SameLine();
                ImGui::TextColored(phaseColor(ws.waterPhase), "%s%s", phaseText(ws.waterPhase),
                    ws.waterActive ? "  [in water]" : "");
                ImGui::Text("  Soak:");
                ImGui::SameLine();
                soakBar(ws.waterSoak, WetShiver::kWaterGraceSeconds);
                ImGui::Text("  submersion %.2f", ws.submersionFrac);
                if (ws.waterActive)
                    ImGui::Text("  accumulates in %.1f s", ws.waterAccumRemain);
                else
                    ImGui::Text("  decays in %.1f s", ws.waterDecayRemain);
                ImGui::Text("  Envelope:");
                ImGui::SameLine();
                ImGui::ProgressBar(ws.waterEnv, ImVec2(-1, 0));
                ImGui::Text("  Endurance scl:  %.3f", ws.enduranceScale);
                ImGui::Text("  Magnitude:      %.3f  (cool-down %.0f s)",
                    ws.waterMag, WetShiver::kWaterCooldownSeconds);
                ImGui::Spacing();
                ImGui::Separator();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Presentation scaling (applied in AdrenalineJitter):");
                ImGui::Text("  Weight:       %.3f", ws.shiverWeightFactor);
                ImGui::Text("  Movement:     %.3f", ws.shiverMovementFactor);
                ImGui::Text("  Crouch:       %.3f", ws.shiverCrouchFactor);
                ImGui::Text("  Brace:        %.3f", ws.shiverBraceFactor);
                ImGui::Text("  Arm Cond:     %.3f", ws.shiverArmConditionFactor);
                ImGui::Text("  Combat Press: %.3f", ws.shiverCombatPressureFactor);
                ImGui::Text("  Fatigue:      %.3f", ws.shiverFatigueFactor);
                ImGui::Text("  Power Armor:  %.3f", ws.shiverPowerArmorFactor);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.6f, 1.0f),
                    "Final Shiver Amp (max of rain/water): %.3f", ws.shiverAmp01);
                ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.6f, 1.0f),
                    "Scaled contribution to jitter oscillator: %.3f", ws.shiverScaledAmp);

                static float s_wsHist[128] = { 0.f };
                static int   s_wsHistIdx = 0;
                s_wsHist[s_wsHistIdx] = ws.shiverAmp01;
                s_wsHistIdx = (s_wsHistIdx + 1) % IM_ARRAYSIZE(s_wsHist);
                ImGui::PlotLines("##wsamp", s_wsHist, IM_ARRAYSIZE(s_wsHist), s_wsHistIdx,
                    "shiverAmp01", 0.f, 1.f, ImVec2(-1, 60));
            }

            // ── ADS Follower Gate ───────────────────────────────────────────
            if (s_selectedSystemIndex == 1) {
                const auto afd = CameraHooks::GetDebugData();

                ImGui::Checkbox("Log ADS Follower Gate Events", &CameraHooks::kDiagLoggingEnabled);
                ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                    "Edge-triggered only ([ADSFOLLOW...] tags in GunsAreHeavy.log) — no per-frame spam.");
                ImGui::Separator();

                auto gateRow = [](const char* label, bool pass, const char* passText = "OK", const char* failText = "BLOCKING") {
                    ImGui::Text("  %s:", label);
                    ImGui::SameLine(220.f);
                    if (pass) {
                        ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "%s", passText);
                    } else {
                        ImGui::TextColored(ImVec4(1.0f, 0.3f, 0.3f, 1.0f), "%s", failText);
                    }
                };

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "IsADSTracking() sub-gates:");
                gateRow("Not Pipboy Active",     !afd.gatePipboyActive);
                gateRow("Not RelaxedLower-gated", !afd.gateRelaxedLowerGating);
                gateRow("Weapon Drawn",           afd.gateWeaponDrawn);
                gateRow("Not Melee",              !afd.gateMeleeEquipped);
                ImGui::Text("  ADS Active:            %s", afd.gateADSActive ? "yes" : "no");
                ImGui::Text("  Enter-track timer:     %.3fs", afd.adsEnterTimer);
                ImGui::Text("  Exit-track timer:      %.3fs", afd.adsExitTimer);
                gateRow("=> IsADSTracking() result", afd.isADSTrackingResult, "TRACKING", "NOT TRACKING");
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Call-site gates:");
                gateRow("Not Sprint-Tracking",    !afd.gateSprintTracking);
                gateRow("Not ReloadHold Active",  !afd.gateReloadHoldActive);
                gateRow("Not ReloadHold Lingering", !afd.gateReloadHoldLingering);
                gateRow("Not Incapacitated",      !afd.gateIncapacitated);
                ImGui::Spacing();

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Composite result:");
                gateRow("Follower ENGAGED this frame", afd.followerEngaged, "ENGAGED", "dormant");
                ImGui::Text("  Baseline valid:        %s", afd.baselineValid ? "yes" : "no");
                const char* reasonText =
                    afd.lastRejectReason == CameraHooks::DebugData::RejectReason::kTeleport ? "Teleport spike" :
                    afd.lastRejectReason == CameraHooks::DebugData::RejectReason::kRotSpike ? "Rotation spike" :
                    afd.lastRejectReason == CameraHooks::DebugData::RejectReason::kGateClosed ? "Gate closed" :
                    afd.lastRejectReason == CameraHooks::DebugData::RejectReason::kBaselineRecapture ? "Baseline (re)captured" : "None";
                ImGui::Text("  Last baseline-reset reason: %s", reasonText);
                ImGui::Text("  Last delta:     (%.2f, %.2f, %.2f)  | teleport threshold: %.1f (distSq)",
                    afd.lastAdsDelta.x, afd.lastAdsDelta.y, afd.lastAdsDelta.z,
                    TransitionTuning::ADS::kTrackTeleportDistSq);
                ImGui::Text("  Last rot delta: (%.3f, %.3f, %.3f) rad | spike threshold: %.2f rad",
                    afd.lastAdsRotDelta.x, afd.lastAdsRotDelta.y, afd.lastAdsRotDelta.z,
                    TransitionTuning::ADS::kRotSpikeThreshold);
                ImGui::Spacing();
                ImGui::Separator();

                // ── Application-side (downstream of every gate above) ──
                // All 9 gates can be green and "engaged" can be firing every frame while THIS
                // still silently zeroes the follower's actual on-screen output.
                ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.6f, 1.0f), "Application-side (can silently zero output even when all gates above are green):");
                if (afd.outputSuppressed) {
                    ImGui::TextColored(ImVec4(1.0f, 0.2f, 0.2f, 1.0f),
                        "  OUTPUT SUPPRESSED — pipboyFader=%.2f (this zeroes ALL procedural translation AND rotation, not just ADS)",
                        afd.pipboyFader);
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f),
                        "  Caused by Pipboy, OR a 3rd-party \"Explosion Reactions\" mod integration, OR IsIncapacitated() -- see InertiaUpdate::GetPipboyFader.");
                } else {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "  Output NOT suppressed (pipboyFader=%.2f)", afd.pipboyFader);
                }
                ImGui::Text("  Live spring offset (trans): (%.2f, %.2f, %.2f)", afd.springOffsetTrans.x, afd.springOffsetTrans.y, afd.springOffsetTrans.z);
                ImGui::Text("  Live spring offset (rot):   (%.3f, %.3f, %.3f) rad", afd.springOffsetRot.x, afd.springOffsetRot.y, afd.springOffsetRot.z);
                ImGui::Text("  K-scale (decay rate) this frame: %.3f", afd.kScale);
                ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                    "  If gates are green, engaged=true, and spring offset stays ~0 the whole transition, the\n"
                    "  bug is upstream (the raw pose delta being fed in is ~0). If spring offset visibly\n"
                    "  spikes but the camera still doesn't move, look at outputSuppressed above.");
                ImGui::Spacing();
                ImGui::Separator();

                static float afdSpringMagHist[128] = { 0.f };
                static float afdSpringRotMagHist[128] = { 0.f };
                static int   afdSpringHistIdx = 0;
                afdSpringMagHist[afdSpringHistIdx] = std::sqrt(
                    afd.springOffsetTrans.x * afd.springOffsetTrans.x +
                    afd.springOffsetTrans.y * afd.springOffsetTrans.y +
                    afd.springOffsetTrans.z * afd.springOffsetTrans.z);
                afdSpringRotMagHist[afdSpringHistIdx] = std::sqrt(
                    afd.springOffsetRot.x * afd.springOffsetRot.x +
                    afd.springOffsetRot.y * afd.springOffsetRot.y +
                    afd.springOffsetRot.z * afd.springOffsetRot.z);
                afdSpringHistIdx = (afdSpringHistIdx + 1) % IM_ARRAYSIZE(afdSpringMagHist);

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Live spring offset magnitude (the ACTUAL correction being held):");
                ImGui::PlotLines("##afdSpringMag", afdSpringMagHist, IM_ARRAYSIZE(afdSpringMagHist), afdSpringHistIdx,
                    "trans offset (units)", 0.f, 30.f, ImVec2(-1, 45));
                ImGui::PlotLines("##afdSpringRotMag", afdSpringRotMagHist, IM_ARRAYSIZE(afdSpringRotMagHist), afdSpringHistIdx,
                    "rot offset (rad)", 0.f, MathUtils::PI / 8.f, ImVec2(-1, 45));

                static float afdDeltaMagHist[128] = { 0.f };
                static float afdRotMagHist[128] = { 0.f };
                static int   afdHistIdx = 0;
                afdDeltaMagHist[afdHistIdx] = std::sqrt(
                    afd.lastAdsDelta.x * afd.lastAdsDelta.x +
                    afd.lastAdsDelta.y * afd.lastAdsDelta.y +
                    afd.lastAdsDelta.z * afd.lastAdsDelta.z);
                afdRotMagHist[afdHistIdx] = std::sqrt(
                    afd.lastAdsRotDelta.x * afd.lastAdsRotDelta.x +
                    afd.lastAdsRotDelta.y * afd.lastAdsRotDelta.y +
                    afd.lastAdsRotDelta.z * afd.lastAdsRotDelta.z);
                afdHistIdx = (afdHistIdx + 1) % IM_ARRAYSIZE(afdDeltaMagHist);

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Per-frame delta magnitude (for spike-threshold tuning):");
                ImGui::PlotLines("##afdDeltaMag", afdDeltaMagHist, IM_ARRAYSIZE(afdDeltaMagHist), afdHistIdx,
                    "trans delta (units)", 0.f, std::sqrt(TransitionTuning::ADS::kTrackTeleportDistSq), ImVec2(-1, 45));
                ImGui::PlotLines("##afdRotMag", afdRotMagHist, IM_ARRAYSIZE(afdRotMagHist), afdHistIdx,
                    "rot delta (rad)", 0.f, TransitionTuning::ADS::kRotSpikeThreshold, ImVec2(-1, 45));

                // Cross-referenced state from the three systems most likely to disrupt the follower.
                ImGui::Spacing();
                ImGui::Separator();
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Cross-referenced (suspect systems):");
                {
                    const auto rh = ReloadADSHold::GetDebugData();
                    ImGui::Text("  ReloadADSHold: active=%s exiting=%s suppressedThisReload=%s exitTimer=%.2fs",
                        rh.active ? "yes" : "no", rh.exiting ? "yes" : "no",
                        rh.suppressedThisReload ? "yes" : "no", rh.exitTimer);
                }
                {
                    const auto flinch = Flinch::GetDebugData();
                    ImGui::Text("  Flinch: sprintBlockTimer=%.2fs", flinch.sprintBlockTimer);
                }
                {
                    const auto cqb = CQBAiming::GetDebugData();
                    ImGui::Text("  CQBAiming: desiredOn=%s available=%s factor=%.2f",
                        cqb.desiredOn ? "yes" : "no", cqb.available ? "yes" : "no", cqb.factor);
                }
            }

            // ── CQB Aiming ───────────────────────────────────────────────────
            if (s_selectedSystemIndex == 3) {
                ImGui::Checkbox("CQB Aiming Enabled", &CQBAiming::kEnabled);

                bool cqbRemember = CQBAiming::GetRemember();
                if (ImGui::Checkbox("Remember CQB Aim (reengage at sightedStateEnter)", &cqbRemember)) {
                    CQBAiming::SetRemember(cqbRemember);
                }
                ImGui::Separator();

                const auto cqb = CQBAiming::GetDebugData();

                // Rolling history buffers
                static float cqbFactorHist[128] = { 0.f };
                static float cqbVelocityHist[128] = { 0.f };
                static int cqbHistoryIdx = 0;
                cqbFactorHist[cqbHistoryIdx] = cqb.factor;
                cqbVelocityHist[cqbHistoryIdx] = cqb.velocity;
                cqbHistoryIdx = (cqbHistoryIdx + 1) % 128;

                // ── Section 1: State ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "State:");
                ImGui::Text("  Active:    "); ImGui::SameLine();
                if (cqb.active) {
                    ImGui::TextColored(ImVec4(0.2f, 1.0f, 0.2f, 1.0f), "YES");
                } else {
                    ImGui::TextColored(ImVec4(0.8f, 0.8f, 0.8f, 1.0f), "no");
                }
                ImGui::Text("  Available: %s", cqb.available ? "yes" : "no (not ADS / ADS reload / water raise)");
                ImGui::Text("  Desired On (toggle intent): %s", cqb.desiredOn ? "yes" : "no");
                ImGui::Text("  Remember:  %s", cqb.remember ? "yes" : "no");
                ImGui::Spacing();

                // ── Section 2: Spring Physics ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics:");
                ImGui::Text("  Factor:   %.3f / 1.000", cqb.factor);
                ImGui::ProgressBar(cqb.factor, ImVec2(-1.f, 15.f));
                ImGui::Text("  Velocity: %.3f", cqb.velocity);
                ImGui::Text("  Stiffness (K): %.2f | Damping (C): %.2f", cqb.stiffnessK, cqb.dampingC);
                ImGui::Text("  camComp (frozen, screen-space): (%.2f, %.2f, %.2f)",
                    cqb.camCompScreen.x, cqb.camCompScreen.y, cqb.camCompScreen.z);
                ImGui::Spacing();
                ImGui::Text("  Weight Mult:       %.3fx (Weapon + Arm Armor)", cqb.weightMult);
                ImGui::Text("  Stat Mult:         %.3fx (SPECIAL Strength)", cqb.statMult);
                ImGui::Text("  Fatigue Mult:      %.3fx (Stamina penalty)", cqb.fatigueMult);
                ImGui::Text("  Limb Cond Mult:    %.3fx (Arm health)", cqb.armCondMult);
                ImGui::Text("  Speed penalty:     %.3fx", cqb.moveMult);
                ImGui::Text("  Crouch bonus:      %.3fx", cqb.crouchMult);
                ImGui::Text("  Combat Pressure:   %.3fx", cqb.combatPressureMult);
                ImGui::Text("  Power Armor Mult:  %.3fx", cqb.powerArmorMult);
                ImGui::Spacing();

                // ── Section 3: Pose Contribution Deflections ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Pose Contribution (factor-scaled):");
                {
                    const CQBAiming::Params liveParams = CQBAiming::GetParams();
                    auto DrawDeflectionBarLocal = [](const char* label, float offset, float maxOffset) {
                        float norm = (maxOffset != 0.f) ? std::clamp((offset + std::abs(maxOffset)) / (2.f * std::abs(maxOffset)), 0.f, 1.f) : 0.5f;
                        char buf[64];
                        std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, offset, maxOffset);
                        ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                    };
                    DrawDeflectionBarLocal("Trans X (right)  ", cqb.factor * liveParams.translateX, liveParams.translateX);
                    DrawDeflectionBarLocal("Trans Y (fwd)    ", cqb.factor * liveParams.translateY, liveParams.translateY);
                    DrawDeflectionBarLocal("Trans Z (up)     ", cqb.factor * liveParams.translateZ, liveParams.translateZ);
                    DrawDeflectionBarLocal("Rot Roll         ", MathUtils::RadToDeg(cqb.factor * liveParams.rollAngle), MathUtils::RadToDeg(liveParams.rollAngle));
                    DrawDeflectionBarLocal("Rot Pitch        ", MathUtils::RadToDeg(cqb.factor * liveParams.pitchAngle), MathUtils::RadToDeg(liveParams.pitchAngle));
                    DrawDeflectionBarLocal("Rot Yaw          ", MathUtils::RadToDeg(cqb.factor * liveParams.yawAngle), MathUtils::RadToDeg(liveParams.yawAngle));
                }
                ImGui::Spacing();

                // ── Section 4: Timeline Oscilloscope ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Factor / Velocity timeline:");
                {
                    float tempFactor[128], tempVelocity[128];
                    for (int i = 0; i < 128; ++i) {
                        tempFactor[i] = cqbFactorHist[(cqbHistoryIdx + i) % 128];
                        tempVelocity[i] = cqbVelocityHist[(cqbHistoryIdx + i) % 128];
                    }
                    ImGui::PlotLines("##CQBFactorPlot", tempFactor, 128, 0, "Factor", -0.1f, 1.1f, ImVec2(-1, 50));
                    ImGui::PlotLines("##CQBVelocityPlot", tempVelocity, 128, 0, "Velocity", -cqb.stiffnessK * 0.05f, cqb.stiffnessK * 0.05f, ImVec2(-1, 50));
                }
                ImGui::Spacing();

                if (ImGui::CollapsingHeader("Tuning (live, no rebuild needed)", ImGuiTreeNodeFlags_DefaultOpen)) {
                    static CQBAiming::Params s_cqbParams = CQBAiming::GetParams();
                    static bool s_cqbParamsInit = false;
                    if (!s_cqbParamsInit) {
                        s_cqbParams = CQBAiming::GetParams();
                        s_cqbParamsInit = true;
                    }

                    auto DegSlider = [](const char* label, float* radValue, float minDeg, float maxDeg) {
                        float deg = MathUtils::RadToDeg(*radValue);
                        const bool changed = ImGui::SliderFloat(label, &deg, minDeg, maxDeg, "%.2f deg");
                        if (changed) *radValue = MathUtils::DegToRad(deg);
                        return changed;
                    };

                    bool changed = false;
                    ImGui::TextDisabled("Pose offset (reached at factor == 1):");
                    changed |= DegSlider("Roll", &s_cqbParams.rollAngle, -45.f, 45.f);
                    changed |= DegSlider("Pitch", &s_cqbParams.pitchAngle, -45.f, 45.f);
                    changed |= DegSlider("Yaw", &s_cqbParams.yawAngle, -45.f, 45.f);
                    changed |= ImGui::SliderFloat("Translate X (fwd)", &s_cqbParams.translateX, -20.f, 20.f, "%.2f");
                    changed |= ImGui::SliderFloat("Translate Y (right)", &s_cqbParams.translateY, -20.f, 20.f, "%.2f");
                    changed |= ImGui::SliderFloat("Translate Z (up)", &s_cqbParams.translateZ, -20.f, 20.f, "%.2f");
                    ImGui::Spacing();
                    ImGui::TextDisabled("Spring:");
                    changed |= ImGui::SliderFloat("Spring Stiffness (K)", &s_cqbParams.springK, 1.f, 1000.f, "%.1f");
                    changed |= ImGui::SliderFloat("Damping Ratio (zeta)", &s_cqbParams.dampingRatio, 0.1f, 3.f, "%.2f");

                    if (changed) {
                        CQBAiming::SetParams(s_cqbParams);
                    }

                    if (ImGui::Button("Reset to Defaults")) {
                        s_cqbParams = CQBAiming::kDefaults;
                        CQBAiming::SetParams(s_cqbParams);
                    }
                }
            }

            // ── FOV Smoothing ────────────────────────────────────────────────
            if (s_selectedSystemIndex == 9) {
                ImGui::Checkbox("FOV Smoothing Enabled", &FovSmoothing::kEnabled);
                ImGui::Separator();

                const auto fs = FovSmoothing::GetDebugData();
                const float offset = fs.trueTarget - fs.currentFov;

                // Rolling history buffers
                static float s_fovOffsetHist[128] = { 0.f };
                static float s_fovCurHist[128] = { 0.f };
                static float s_fovTgtHist[128] = { 0.f };
                static int   s_fovHistIdx = 0;
                s_fovOffsetHist[s_fovHistIdx] = offset;
                s_fovCurHist[s_fovHistIdx]    = fs.currentFov;
                s_fovTgtHist[s_fovHistIdx]    = fs.trueTarget;
                s_fovHistIdx = (s_fovHistIdx + 1) % IM_ARRAYSIZE(s_fovCurHist);

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "FOV Zoom Spring (own kSpring — independent of the ADS follower):");
                ImGui::Text("  Initialized: %s", fs.initialized ? "yes" : "no");
                ImGui::Text("  CQB hipfire FOV capture: %s (%.2f deg)",
                    fs.hipfireFovValid ? "valid" : "not yet captured", fs.hipfireFovTarget);
                ImGui::Separator();
                ImGui::Spacing();

                // ── Section 1: Spring Physics ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Physics:");
                ImGui::Text("Base Stiffness (K): %.1f | Damping (zeta): %.2f", fs.stiffness, fs.dampingMult);
                ImGui::Text("Effective Stiffness (K): %.2f (Multiplier: %.3f)", fs.effectiveK, fs.kScale);
                ImGui::Text("  ↳ Timeline synced via InertiaUpdate::GetADSKScale() (same as the ADS position/");
                ImGui::Text("    rotation spring); damping ratio (zeta above) is this spring's own");
                ImGui::Text("Damping (C): %.2f", fs.effectiveC);
                ImGui::Text("Velocity: %.4f / %.2f (max)", fs.velocity, fs.maxSpeed);
                ImGui::Spacing();

                // ── Section 2: FOV & Deflection ──
                ImGui::Text("Current FOV (spring):    %.3f", fs.currentFov);
                ImGui::Text("True Target (tracked):   %.3f", fs.trueTarget);
                ImGui::Text("Remaining Error (offset): %.4f / %.2f (max)", offset, fs.maxOffset);
                ImGui::Spacing();

                auto DrawDeflectionBarLocal = [](const char* label, float value, float maxValue) {
                    float norm = (maxValue > 0.f) ? std::clamp((value + maxValue) / (2.f * maxValue), 0.f, 1.f) : 0.5f;
                    char buf[64];
                    std::snprintf(buf, sizeof(buf), "%s: %.2f / %.2f", label, value, maxValue);
                    ImGui::ProgressBar(norm, ImVec2(-1.f, 15.f), buf);
                };
                DrawDeflectionBarLocal("Spring Offset (Target - Current)", offset, fs.maxOffset);
                ImGui::Spacing();

                ImGui::Separator();
                ImGui::Text("cam->fovAdjustCurrent:   %.3f", fs.rawEngineCurrent);
                ImGui::Text("cam->fovAdjustTarget:    %.3f", fs.rawEngineTarget);
                ImGui::TextColored(ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
                    "  (both parked at Current FOV every frame — see FovSmoothing::Tick)");
                ImGui::Spacing();

                ImGui::Text("Zoom Magnification (live frustum): %.2fx", fs.zoomMagnification);
                ImGui::Spacing();

                // ── Section 3: Oscilloscopes ──
                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "Spring Offset Oscilloscope (Target - Current, fixed ±max range):");
                float tempOffset[128];
                for (int i = 0; i < 128; ++i) {
                    tempOffset[i] = s_fovOffsetHist[(s_fovHistIdx + i) % 128];
                }
                ImGui::PlotLines("##fovOffset", tempOffset, 128, 0, "Offset", -fs.maxOffset, fs.maxOffset, ImVec2(-1, 60));
                ImGui::Spacing();

                float tempCur[128], tempTgt[128];
                float loHist = FLT_MAX, hiHist = -FLT_MAX;
                for (int i = 0; i < 128; ++i) {
                    int idx = (s_fovHistIdx + i) % 128;
                    tempCur[i] = s_fovCurHist[idx];
                    tempTgt[i] = s_fovTgtHist[idx];
                    if (tempCur[i] < loHist) loHist = tempCur[i];
                    if (tempTgt[i] < loHist) loHist = tempTgt[i];
                    if (tempCur[i] > hiHist) hiHist = tempCur[i];
                    if (tempTgt[i] > hiHist) hiHist = tempTgt[i];
                }
                if (loHist > hiHist) { loHist = 0.f; hiHist = 1.f; }
                const float pad = (0.05f * (hiHist - loHist) > 0.01f) ? 0.05f * (hiHist - loHist) : 0.01f;

                ImGui::TextColored(ImVec4(0.7f, 0.9f, 1.0f, 1.0f), "FOV Oscilloscope (absolute spring vs. tracked target):");
                ImGui::PlotLines("##fovCur", tempCur, 128, 0, "Current", loHist - pad, hiHist + pad, ImVec2(-1, 60));
                ImGui::PlotLines("##fovTgt", tempTgt, 128, 0, "Target", loHist - pad, hiHist + pad, ImVec2(-1, 60));
            }

        ImGui::End();
    }

    // ── Present hook ─────────────────────────────────────────────────────────
    HRESULT __stdcall HookedPresent(IDXGISwapChain* a_swapChain, UINT a_syncInterval, UINT a_flags)
    {
        if (!s_initialized) {
            s_hwnd = ::GetActiveWindow();

            ImGui::CreateContext();
            ImGuiIO& io = ImGui::GetIO();
            io.IniFilename = nullptr;  // no imgui.ini

            ImGui::StyleColorsDark();
            ImGui_ImplWin32_Init(s_hwnd);
            ImGui_ImplDX11_Init(s_device.Get(), s_context.Get());

            s_origWndProc = reinterpret_cast<WNDPROC>(
                ::SetWindowLongPtrA(s_hwnd, GWLP_WNDPROC,
                    reinterpret_cast<LONG_PTR>(HookedWndProc)));

            s_initialized = true;
            F4SE::log::info("DebugOverlay: ImGui initialized (HOME to toggle)");
        }

        // Hands the device off since only one system may own the device-creation hook — composite
        // the DoF pass before ImGui draws over it. See ViewmodelDoFShader.h.
        ViewmodelDoFShader::AttachExternalDevice(s_device.Get(), s_context.Get(), s_swapChain.Get());
        ViewmodelDoFShader::RenderFrame();

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        DrawOverlay();

        ImGui::Render();
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        return s_origPresent(a_swapChain, a_syncInterval, a_flags);
    }

    // ── D3D11 device creation hook ────────────────────────────────────────────
    HRESULT __stdcall HookedD3D11CreateDeviceAndSwapChain(
        IDXGIAdapter*             a_adapter,
        D3D_DRIVER_TYPE           a_driverType,
        HMODULE                   a_software,
        UINT                      a_flags,
        const D3D_FEATURE_LEVEL*  a_featureLevels,
        UINT                      a_numFeatureLevels,
        UINT                      a_sdkVersion,
        const DXGI_SWAP_CHAIN_DESC* a_swapChainDesc,
        IDXGISwapChain**          a_ppSwapChain,
        ID3D11Device**            a_ppDevice,
        D3D_FEATURE_LEVEL*        a_pFeatureLevel,
        ID3D11DeviceContext**     a_ppImmediateContext)
    {
        const HRESULT hr = s_origCreate(
            a_adapter, a_driverType, a_software, a_flags,
            a_featureLevels, a_numFeatureLevels, a_sdkVersion,
            a_swapChainDesc, a_ppSwapChain, a_ppDevice,
            a_pFeatureLevel, a_ppImmediateContext);

        if (SUCCEEDED(hr) && a_ppSwapChain && a_ppDevice && a_ppImmediateContext) {
            s_swapChain = *a_ppSwapChain;
            s_device    = *a_ppDevice;
            s_context   = *a_ppImmediateContext;

            // Hook Present (vtable slot 8 on IDXGISwapChain)
            void** vtbl = *reinterpret_cast<void***>(s_swapChain.Get());
            s_origPresent = reinterpret_cast<FnPresent>(vtbl[8]);

            DWORD oldProtect;
            ::VirtualProtect(&vtbl[8], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect);
            vtbl[8] = reinterpret_cast<void*>(&HookedPresent);
            ::VirtualProtect(&vtbl[8], sizeof(void*), oldProtect, &oldProtect);

            F4SE::log::info("DebugOverlay: D3D11 device acquired, Present hooked");
        }

        return hr;
    }
}

// ── Public API ────────────────────────────────────────────────────────────────

void DebugOverlay::Install()
{
    // REL::ID(224250) + 0x419 is the call site of D3D11CreateDeviceAndSwapChain
    // inside the game's renderer init function (verified in gunmover for F4 1.10.163).
    // We patch this CALL so we can steal the device/swapchain after creation.
    constexpr REL::ID kD3DCreateCallSite{ 224250 };
    const auto callAddr = REL::Relocation<std::uintptr_t>{ kD3DCreateCallSite }.address() + 0x419;

    F4SE::log::info("DebugOverlay: hooking D3D11CreateDeviceAndSwapChain call at {:016X}", callAddr);

    auto& trampoline = F4SE::GetTrampoline();
    s_origCreate = reinterpret_cast<FnCreateDeviceAndSwapChain>(
        trampoline.write_call<5>(callAddr, &HookedD3D11CreateDeviceAndSwapChain));

    F4SE::log::info("DebugOverlay: D3D hook installed (orig={:016X})",
        reinterpret_cast<std::uintptr_t>(s_origCreate));
}

#endif // GUNSAREHEAVY_OVERLAY
