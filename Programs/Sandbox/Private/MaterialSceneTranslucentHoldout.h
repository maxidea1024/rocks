#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

// 장면 TH(반투명 holdout — Docs/Design/Renderer 46.7절 HO4, 소비자 판은 46.8절 HO5)다. 카메라
// (x 100)가 +X를 본다. x 600에 Unlit 상수 큐브(반 변 60 cm, M_UnlitConstant)가 있고, 그 앞
// x 400·z 40에 반투명 큐브(반 변 40 cm — 아래쪽은 큐브, 위쪽은 하늘에 걸친다)가 있다. 배경은
// 하늘(깊이 0, 장면 색 clear (0, 0, 0, 1))이다. 물 판(W0)은 반투명 없이 뒤 큐브를 M_Water로 바꾼다.
// 전파를 켠 Forward+·Deferred view 둘의 장면 색을 읽는다.
namespace sandbox {

// 판이다(46.7절 시험 R0·T0–T4, 46.8절 시험 T5·T6·W0 순).
enum class TranslucentHoldoutSceneMode : rocks::uint8 {
    // R0: 반투명 없음(분류 기준 — 큐브 a 0, 하늘 a 1).
    Opaque,
    // T0: 반투명 큐브 M_Translucent(holdout 없음).
    Translucent,
    // T1: T0 + 반투명 인스턴스 holdout(렌더러 지원 켬).
    TranslucentHoldout,
    // T2: 반투명 큐브 M_AlphaHoldout(holdout 플래그 없음, 지원 켬).
    AlphaHoldoutBlend,
    // T3: T2에서 지원 끔.
    AlphaHoldoutBlendUnsupported,
    // T4: T1에서 지원 끔.
    TranslucentHoldoutUnsupported,
    // T5: 반투명 큐브 M_RefractionIor(opacity 0, IOR 1.33) + holdout 인스턴스, view 분리 반투명 켬
    // (굴절 분리 합성판 경로).
    RefractionHoldout,
    // T6: 반투명 큐브 M_TranslucentAfterDof(색·opacity는 M_Translucent와 같다) + holdout 인스턴스.
    AfterDofHoldout,
    // W0: 반투명 없음, 뒤 큐브 M_Water + holdout 인스턴스.
    WaterHoldout
};

inline constexpr rocks::uint32 TranslucentHoldoutSceneRunCount = 9;
inline constexpr rocks::uint32 TranslucentHoldoutSceneViewCount = 2;
// 두 반투명 머티리얼의 opacity다(M_Translucent·M_AlphaHoldout 원본).
inline constexpr double TranslucentHoldoutSceneOpacity = 0.35;

constexpr rocks::uint32 TranslucentHoldoutSceneModeIndex(
    TranslucentHoldoutSceneMode mode) noexcept {
    return static_cast<rocks::uint32>(mode);
}

// 판에 반투명 큐브가 있는가다.
constexpr bool TranslucentHoldoutSceneHasTranslucent(TranslucentHoldoutSceneMode mode) noexcept {
    return mode != TranslucentHoldoutSceneMode::Opaque &&
           mode != TranslucentHoldoutSceneMode::WaterHoldout;
}

// view 분리 반투명을 켜는가다(굴절 분리 합성판 경로 — T5).
constexpr bool TranslucentHoldoutSceneSeparated(TranslucentHoldoutSceneMode mode) noexcept {
    return mode == TranslucentHoldoutSceneMode::RefractionHoldout;
}

// 뒤 큐브가 M_Water holdout 인스턴스인가다(W0 — 아니면 M_UnlitConstant).
constexpr bool TranslucentHoldoutSceneWater(TranslucentHoldoutSceneMode mode) noexcept {
    return mode == TranslucentHoldoutSceneMode::WaterHoldout;
}

// 반투명 큐브가 M_AlphaHoldout인가다(아니면 M_Translucent).
constexpr bool TranslucentHoldoutSceneAlphaHoldoutBlend(TranslucentHoldoutSceneMode mode) noexcept {
    return mode == TranslucentHoldoutSceneMode::AlphaHoldoutBlend ||
           mode == TranslucentHoldoutSceneMode::AlphaHoldoutBlendUnsupported;
}

// 반투명 인스턴스에 holdout 플래그를 다는가다.
constexpr bool TranslucentHoldoutSceneInstanceHoldout(TranslucentHoldoutSceneMode mode) noexcept {
    return mode == TranslucentHoldoutSceneMode::TranslucentHoldout ||
           mode == TranslucentHoldoutSceneMode::TranslucentHoldoutUnsupported ||
           mode == TranslucentHoldoutSceneMode::RefractionHoldout ||
           mode == TranslucentHoldoutSceneMode::AfterDofHoldout;
}

// 렌더러 holdout 지원(render.deferred.support_primitive_alpha_holdout)을 켜는가다.
constexpr bool TranslucentHoldoutSceneSupport(TranslucentHoldoutSceneMode mode) noexcept {
    return mode != TranslucentHoldoutSceneMode::AlphaHoldoutBlendUnsupported &&
           mode != TranslucentHoldoutSceneMode::TranslucentHoldoutUnsupported;
}

// 판 readback이다: 두 view(Forward+·Deferred) 장면 색(RGBA16Float)이다.
struct TranslucentHoldoutSceneReadback {
    explicit TranslucentHoldoutSceneReadback(rocks::Allocator& allocator) noexcept
        : colors{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    bool present = false;
    TranslucentHoldoutSceneMode mode = TranslucentHoldoutSceneMode::Opaque;
    rocks::IntVec2 size;
    rocks::Array<rocks::uint8> colors[TranslucentHoldoutSceneViewCount];
};

using TranslucentHoldoutSceneCheck = void (*)(bool, const char*) noexcept;

// 판 열을 46.7절 시험대로 대조한다(runs는 모드 값 순). 픽셀은 R0 알파(큐브 0·하늘 1)와 T0 RGB가
// R0과 다른가(반투명 덮음)로 넷으로 나누고, 이웃 8 픽셀이 같은 분류가 아닌 픽셀은 뺀다.
void CheckTranslucentHoldoutScene(
    const char* label,
    const TranslucentHoldoutSceneReadback (&runs)[TranslucentHoldoutSceneRunCount],
    TranslucentHoldoutSceneCheck check) noexcept;

} // namespace sandbox
