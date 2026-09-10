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
    src/ViewmodelDoFShader.cpp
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
    src/ViewmodelDoFShader.h
)

# ---- Plugin DLL ----
add_library(${PROJECT_NAME} SHARED ${SOURCES} ${HEADERS})

target_include_directories(${PROJECT_NAME} PRIVATE src)

target_link_libraries(${PROJECT_NAME}
    PRIVATE
        CommonLibF4::CommonLibF4
        minhook::minhook
        d3d11
        dxgi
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
endif()

set_target_properties(${PROJECT_NAME} PROPERTIES
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL"
)

# ---- Offline HLSL compile (ViewmodelDoFShader's near-field DoF pass) ----
# Precompiled .cso, not runtime D3DCompile — matches the proven pattern from MagnaScopes
# (a working FO4 D3D11-shader-injection mod in this same engine) and avoids depending on
# d3dcompiler_47.dll being loadable inside the game process at runtime.
file(GLOB _fxc_candidates "C:/Program Files (x86)/Windows Kits/10/bin/*/x64/fxc.exe")
if(_fxc_candidates)
    list(SORT _fxc_candidates)
    list(GET _fxc_candidates -1 FXC_EXECUTABLE) # highest SDK version found
endif()

if(FXC_EXECUTABLE)
    set(VMDOF_HLSL "${CMAKE_SOURCE_DIR}/src/HLSL/ViewmodelDoF.hlsl")
    set(VMDOF_MINMAX_HLSL "${CMAKE_SOURCE_DIR}/src/HLSL/ViewmodelDoFMinMaxReduce.hlsl")
    set(VMDOF_PREP_HLSL "${CMAKE_SOURCE_DIR}/src/HLSL/ViewmodelDoFPrep.hlsl")
    set(VMDOF_DILATE_HLSL "${CMAKE_SOURCE_DIR}/src/HLSL/ViewmodelDoFDilate.hlsl")
    set(VMDOF_HEXBLUR_HLSL "${CMAKE_SOURCE_DIR}/src/HLSL/ViewmodelDoFHexBlur.hlsl")
    set(VMDOF_SCENEMERGE_HLSL "${CMAKE_SOURCE_DIR}/src/HLSL/ViewmodelDoFSceneMerge.hlsl")
    set(VMDOF_SHADER_DIR "${CMAKE_BINARY_DIR}/shaders")
    set(VMDOF_VS_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoF_VS.cso")
    set(VMDOF_PS_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoF_PS.cso")
    set(VMDOF_MINMAX_FIRST_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFMinMaxFirst.cso")
    set(VMDOF_MINMAX_REDUCE_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFMinMaxReduce.cso")
    set(VMDOF_PREP_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFPrep.cso")
    set(VMDOF_DILATEH_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFDilateH.cso")
    set(VMDOF_DILATEV_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFDilateV.cso")
    set(VMDOF_HEXVERTICAL_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFHexVertical.cso")
    set(VMDOF_SCENEMERGE_VS_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFSceneMerge_VS.cso")
    set(VMDOF_SCENEMERGE_PS_CSO "${VMDOF_SHADER_DIR}/ViewmodelDoFSceneMerge_PS.cso")

    add_custom_command(
        OUTPUT "${VMDOF_VS_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T vs_5_0 /E VSMain /Fo "${VMDOF_VS_CSO}" "${VMDOF_HLSL}"
        DEPENDS "${VMDOF_HLSL}"
        COMMENT "Compiling ViewmodelDoF vertex shader (fxc)"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${VMDOF_PS_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E PSMain /Fo "${VMDOF_PS_CSO}" "${VMDOF_HLSL}"
        DEPENDS "${VMDOF_HLSL}"
        COMMENT "Compiling ViewmodelDoF pixel shader (fxc)"
        VERBATIM
    )
    # Min/max depth-reduction passes (ViewmodelDoFShader's fade-window range — see that .cpp's
    # top-of-file comment) — two entry points in one source file, same VS (ViewmodelDoF_VS.cso,
    # reused as-is) drives both.
    add_custom_command(
        OUTPUT "${VMDOF_MINMAX_FIRST_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E PSMain_First /Fo "${VMDOF_MINMAX_FIRST_CSO}" "${VMDOF_MINMAX_HLSL}"
        DEPENDS "${VMDOF_MINMAX_HLSL}"
        COMMENT "Compiling ViewmodelDoF min/max first-pass shader (fxc)"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${VMDOF_MINMAX_REDUCE_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E PSMain_Reduce /Fo "${VMDOF_MINMAX_REDUCE_CSO}" "${VMDOF_MINMAX_HLSL}"
        DEPENDS "${VMDOF_MINMAX_HLSL}"
        COMMENT "Compiling ViewmodelDoF min/max reduce-pass shader (fxc)"
        VERBATIM
    )
    # Hexagonal bokeh blur passes (see that .cpp's EnsureHexBlurTargets and ViewmodelDoFPrep.hlsl/
    # ViewmodelDoFHexBlur.hlsl) — Prep classifies+packs a per-pixel CoC radius, then a single MRT
    # entry point (VerticalDiagonalPS) computes both the vertical and diagonal directional averages
    # in one pass — the "improved 2-pass version" from colinbarrebrisebois.com's "Hexagonal Bokeh
    # Blur Revisited" series (Part 2); the two rhombi are combined inline in the main composite PS.
    # Same shared VS as everything else here.
    add_custom_command(
        OUTPUT "${VMDOF_PREP_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E PSMain /Fo "${VMDOF_PREP_CSO}" "${VMDOF_PREP_HLSL}"
        DEPENDS "${VMDOF_PREP_HLSL}"
        COMMENT "Compiling ViewmodelDoF hex-bokeh prep shader (fxc)"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${VMDOF_DILATEH_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E DilateHPS /Fo "${VMDOF_DILATEH_CSO}" "${VMDOF_DILATE_HLSL}"
        DEPENDS "${VMDOF_DILATE_HLSL}"
        COMMENT "Compiling ViewmodelDoF CoC dilation horizontal-pass shader (fxc)"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${VMDOF_DILATEV_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E DilateVPS /Fo "${VMDOF_DILATEV_CSO}" "${VMDOF_DILATE_HLSL}"
        DEPENDS "${VMDOF_DILATE_HLSL}"
        COMMENT "Compiling ViewmodelDoF CoC dilation vertical-pass shader (fxc)"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${VMDOF_HEXVERTICAL_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E VerticalDiagonalPS /Fo "${VMDOF_HEXVERTICAL_CSO}" "${VMDOF_HEXBLUR_HLSL}"
        DEPENDS "${VMDOF_HEXBLUR_HLSL}"
        COMMENT "Compiling ViewmodelDoF hex-bokeh vertical+diagonal MRT-pass shader (fxc)"
        VERBATIM
    )
    # Pre-tonemap see-through background merge (ViewmodelDoFShader.cpp's MergeSeeThroughBackground) —
    # own VS+PS pair, self-contained (not the shared ViewmodelDoF_VS.cso — different cbuffer/SRV
    # layout).
    add_custom_command(
        OUTPUT "${VMDOF_SCENEMERGE_VS_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T vs_5_0 /E VSMain /Fo "${VMDOF_SCENEMERGE_VS_CSO}" "${VMDOF_SCENEMERGE_HLSL}"
        DEPENDS "${VMDOF_SCENEMERGE_HLSL}"
        COMMENT "Compiling ViewmodelDoF scene-merge vertex shader (fxc)"
        VERBATIM
    )
    add_custom_command(
        OUTPUT "${VMDOF_SCENEMERGE_PS_CSO}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${VMDOF_SHADER_DIR}"
        COMMAND ${FXC_EXECUTABLE} /nologo /T ps_5_0 /E PSMain /Fo "${VMDOF_SCENEMERGE_PS_CSO}" "${VMDOF_SCENEMERGE_HLSL}"
        DEPENDS "${VMDOF_SCENEMERGE_HLSL}"
        COMMENT "Compiling ViewmodelDoF scene-merge pixel shader (fxc)"
        VERBATIM
    )
    add_custom_target(ViewmodelDoFShaders DEPENDS "${VMDOF_VS_CSO}" "${VMDOF_PS_CSO}" "${VMDOF_MINMAX_FIRST_CSO}" "${VMDOF_MINMAX_REDUCE_CSO}" "${VMDOF_PREP_CSO}" "${VMDOF_DILATEH_CSO}" "${VMDOF_DILATEV_CSO}" "${VMDOF_HEXVERTICAL_CSO}" "${VMDOF_SCENEMERGE_VS_CSO}" "${VMDOF_SCENEMERGE_PS_CSO}")
    add_dependencies(${PROJECT_NAME} ViewmodelDoFShaders)

    # Deploy the .cso files as part of the ViewmodelDoFShaders target itself (not the DLL's
    # POST_BUILD) — a POST_BUILD command on ${PROJECT_NAME} only fires when the DLL actually
    # relinks, so a shader-only change (no C++ touched) would recompile the .cso but never
    # redeploy it. Tying the copy to this target's own build step means it fires whenever the
    # .cso outputs are rebuilt, regardless of whether the DLL needs to relink.
    if(DEFINED ENV{XSE_FO4_MODS_PATH})
        set(SHADER_DEPLOY_DIR "$ENV{XSE_FO4_MODS_PATH}/${PROJECT_NAME}/Shaders/${PROJECT_NAME}")
        add_custom_command(TARGET ViewmodelDoFShaders POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E make_directory "${SHADER_DEPLOY_DIR}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_VS_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoF_VS.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_PS_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoF_PS.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_MINMAX_FIRST_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFMinMaxFirst.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_MINMAX_REDUCE_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFMinMaxReduce.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_PREP_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFPrep.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_DILATEH_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFDilateH.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_DILATEV_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFDilateV.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_HEXVERTICAL_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFHexVertical.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_SCENEMERGE_VS_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFSceneMerge_VS.cso"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${VMDOF_SCENEMERGE_PS_CSO}" "${SHADER_DEPLOY_DIR}/ViewmodelDoFSceneMerge_PS.cso"
            COMMENT "Deploying ViewmodelDoF shaders to MO2"
        )
    endif()
else()
    message(WARNING "fxc.exe not found under Windows Kits — ViewmodelDoFShader's .cso files will not be built/deployed")
endif()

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
