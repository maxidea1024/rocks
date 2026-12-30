#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 EH(환경 holdout — Docs/Design/Renderer 46.6절 HO3)다. 카메라(x 100)가 +X를 보고, x 500에
// Unlit 상수 큐브(반 변 60 cm) 하나가 있다. 배경은 하늘(깊이 0)이다. 안개 판은 장면 E 안개를 쓰고,
// 대기 판은 장면 E 대기와 대기 광원 둘을 쓴다. Forward+·Deferred view 둘의 장면 색을 읽는다.
namespace sandbox {

// 판이다(46.6절 시험 E0–E5·A0–A3 순).
enum class EnvironmentHoldoutSceneMode : rocks::uint8 {
    // E0: 안개 없음, 전파 켬(큐브 색 기준 — 큐브 a 0, 배경 a 1).
    NoFog,
    // E1: 안개, 전파 끔.
    Fog,
    // E2: E1 + 안개 holdout.
    FogHoldout,
    // E3: 안개, 전파 켬.
    FogPropagate,
    // E4: E3 + 안개 holdout(지원 켬).
    FogPropagateHoldout,
    // E5: E4에서 렌더러 지원 끔.
    FogPropagateUnsupported,
    // A0: 대기, 전파 끔.
    Atmosphere,
    // A1: A0 + 대기 holdout.
    AtmosphereHoldout,
    // A2: 대기, 전파 켬.
    AtmospherePropagate,
    // A3: A2 + 대기 holdout(지원 켬).
    AtmospherePropagateHoldout
};

inline constexpr rocks::uint32 EnvironmentHoldoutSceneRunCount = 10;
inline constexpr rocks::uint32 EnvironmentHoldoutSceneViewCount = 2;

constexpr rocks::uint32 EnvironmentHoldoutSceneModeIndex(
    EnvironmentHoldoutSceneMode mode) noexcept {
    return static_cast<rocks::uint32>(mode);
}

// 판에 height fog가 있는가다.
constexpr bool EnvironmentHoldoutSceneFog(EnvironmentHoldoutSceneMode mode) noexcept {
    using Mode = EnvironmentHoldoutSceneMode;
    const rocks::uint32 index = EnvironmentHoldoutSceneModeIndex(mode);
    return index >= EnvironmentHoldoutSceneModeIndex(Mode::Fog) &&
           index <= EnvironmentHoldoutSceneModeIndex(Mode::FogPropagateUnsupported);
}

// 판에 하늘 대기가 있는가다.
constexpr bool EnvironmentHoldoutSceneAtmosphere(EnvironmentHoldoutSceneMode mode) noexcept {
    return EnvironmentHoldoutSceneModeIndex(mode) >=
           EnvironmentHoldoutSceneModeIndex(EnvironmentHoldoutSceneMode::Atmosphere);
}

// 판의 view가 출력 알파를 전파하는가다.
constexpr bool EnvironmentHoldoutScenePropagate(EnvironmentHoldoutSceneMode mode) noexcept {
    return mode == EnvironmentHoldoutSceneMode::NoFog ||
           mode == EnvironmentHoldoutSceneMode::FogPropagate ||
           mode == EnvironmentHoldoutSceneMode::FogPropagateHoldout ||
           mode == EnvironmentHoldoutSceneMode::FogPropagateUnsupported ||
           mode == EnvironmentHoldoutSceneMode::AtmospherePropagate ||
           mode == EnvironmentHoldoutSceneMode::AtmospherePropagateHoldout;
}

// 판의 안개·대기가 holdout인가다.
constexpr bool EnvironmentHoldoutSceneHoldout(EnvironmentHoldoutSceneMode mode) noexcept {
    return mode == EnvironmentHoldoutSceneMode::FogHoldout ||
           mode == EnvironmentHoldoutSceneMode::FogPropagateHoldout ||
           mode == EnvironmentHoldoutSceneMode::FogPropagateUnsupported ||
           mode == EnvironmentHoldoutSceneMode::AtmosphereHoldout ||
           mode == EnvironmentHoldoutSceneMode::AtmospherePropagateHoldout;
}

// 판의 렌더러가 primitive alpha holdout을 지원하는가다(E5만 끔).
constexpr bool EnvironmentHoldoutSceneSupport(EnvironmentHoldoutSceneMode mode) noexcept {
    return mode != EnvironmentHoldoutSceneMode::FogPropagateUnsupported;
}

// 판 readback이다: 두 view(Forward+·Deferred) 장면 색(RGBA16Float)이다.
struct EnvironmentHoldoutSceneReadback {
    explicit EnvironmentHoldoutSceneReadback(rocks::Allocator& allocator) noexcept
        : colors{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    EnvironmentHoldoutSceneMode mode = EnvironmentHoldoutSceneMode::NoFog;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> colors[EnvironmentHoldoutSceneViewCount];
};

using EnvironmentHoldoutSceneCheck = void (*)(bool, const char*) noexcept;

// 판 열을 46.6절 시험대로 대조한다(runs는 모드 값 순). 큐브·하늘 픽셀은 E0 알파(큐브 0·배경 1)로
// 나누고 이웃 8 픽셀이 같은 쪽이 아닌 경계 픽셀은 뺀다.
void CheckEnvironmentHoldoutScene(
    const char* label,
    const EnvironmentHoldoutSceneReadback (&runs)[EnvironmentHoldoutSceneRunCount],
    EnvironmentHoldoutSceneCheck check) noexcept;

} // namespace sandbox
