cmake_minimum_required(VERSION 3.21)

project(
    GunsAreHeavy
    VERSION 0.1.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- CommonLibF4 (library only — skip umbrella tools like AddressLibDecoder) ----
add_subdirectory(extern/CommonLibF4/CommonLibF4)

# ---- MinHook (RIP-relative-aware x64 function hooking) ----
find_package(minhook CONFIG REQUIRED)

# ---- Source files ----
set(SOURCES
    src/main.cpp
    src/AnimEventHook.cpp
    src/FatigueOscillator.cpp
    src/WeaponDrift.cpp
    src/FatigueSystem.cpp
    src/FireDeviationHook.cpp
    src/CameraHooks.cpp
    src/SprintSpeedModulation.cpp
    src/InertiaUpdate.cpp
    src/WeightScaling.cpp
    src/AttachmentScaling.cpp
    src/ProcRecoil.cpp
    src/SpeedLower.cpp
    src/CrouchLower.cpp
    src/RaiseSuppression.cpp
    src/SpecialScaling.cpp
    src/MovementScaling.cpp
    src/StrafeRoll.cpp
    src/LoweringBlock.cpp
    src/ProximityLower.cpp
    src/RelaxedLower.cpp
    src/InputBlockHooks.cpp
    src/Flinch.cpp
    src/VignetteOverlay.cpp
    src/FidgetSound.cpp
    src/AdrenalineJitter.cpp
    src/ProximityBrace.cpp
    src/RaycastUtils.cpp
    src/ClipSpeed.cpp
    src/ViewmodelDoF.cpp
    src/SprintTransition.cpp
    src/ReloadADSHold.cpp
    src/JumpImpulse.cpp
    src/LeanPositioning.cpp
    src/LookInertia.cpp
    src/WetShiver.cpp
    src/FovSmoothing.cpp
    src/WaterRaise.cpp
    src/PitchLeveling.cpp
    src/LimbPainOverride.cpp
    src/CQBAiming.cpp
    src/InstabilityLayer.cpp
)

set(HEADERS
    src/pch.h
    src/Plugin.h
    src/MathUtils.h
    src/AnimEventHook.h
    src/FatigueOscillator.h
    src/WeaponDrift.h
    src/FatigueSystem.h
    src/FireDeviationHook.h
    src/CameraHooks.h
    src/SprintSpeedModulation.h
    src/InertiaUpdate.h
    src/WeightScaling.h
    src/AttachmentScaling.h
    src/ProcRecoil.h
    src/SpeedLower.h
    src/CrouchLower.h
    src/RaiseSuppression.h
    src/SpecialScaling.h
    src/MovementScaling.h
    src/StrafeRoll.h
    src/LoweringBlock.h
    src/ProximityLower.h
    src/RelaxedLower.h
    src/SkeletonUtils.h
    src/InputBlockHooks.h
    src/Flinch.h
    src/VignetteOverlay.h
    src/FidgetSound.h
    src/AdrenalineJitter.h
    src/ProximityBrace.h
    src/RaycastUtils.h
    src/ClipSpeed.h
    src/AnimGraphRE.h
    src/ViewmodelDoF.h
    src/SprintTransition.h
    src/ReloadADSHold.h
    src/JumpImpulse.h
    src/LeanPositioning.h
    src/LookInertia.h
    src/WetShiver.h
    src/SkyShim.h
    src/DebugOverlay.h
    src/LimbPainOverride.h
    src/CQBAiming.h
    src/InstabilityLayer.h
)

# ---- Plugin DLL ----
add_library(${PROJECT_NAME} SHARED ${SOURCES} ${HEADERS})

target_include_directories(${PROJECT_NAME} PRIVATE src)

target_link_libraries(${PROJECT_NAME}
    PRIVATE
        CommonLibF4::CommonLibF4
        minhook::minhook
)

target_precompile_headers(${PROJECT_NAME} PRIVATE src/pch.h)

# ---- Debug-only ImGui overlay ----
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    target_compile_definitions(${PROJECT_NAME} PRIVATE GUNSAREHEAVY_OVERLAY)

    target_sources(${PROJECT_NAME} PRIVATE
        src/DebugOverlay.cpp
        src/imgui/imgui.cpp
        src/imgui/imgui_draw.cpp
        src/imgui/imgui_tables.cpp
        src/imgui/imgui_widgets.cpp
        src/imgui/imgui_impl_dx11.cpp
        src/imgui/imgui_impl_win32.cpp
    )

    target_include_directories(${PROJECT_NAME} PRIVATE src/imgui)

    # imgui sources are self-contained — skip the project PCH for them
    set_source_files_properties(
        src/imgui/imgui.cpp
        src/imgui/imgui_draw.cpp
        src/imgui/imgui_tables.cpp
        src/imgui/imgui_widgets.cpp
        src/imgui/imgui_impl_dx11.cpp
        src/imgui/imgui_impl_win32.cpp
        PROPERTIES SKIP_PRECOMPILE_HEADERS ON
    )

    target_link_libraries(${PROJECT_NAME} PRIVATE d3d11 dxgi)
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
)

# ---- Deploy to MO2 ----
# Uses the same env var as the xmake setup: XSE_FO4_MODS_PATH = W:\Mod Organizer 2\Fallout\mods
if(DEFINED ENV{XSE_FO4_MODS_PATH})
    set(DEPLOY_DIR "$ENV{XSE_FO4_MODS_PATH}/${PROJECT_NAME}/F4SE/Plugins")
    add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${DEPLOY_DIR}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:${PROJECT_NAME}>"
            "${DEPLOY_DIR}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
        COMMENT "Deploying ${PROJECT_NAME}.dll to MO2"
    )
endif()
