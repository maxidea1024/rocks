#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/ViewDesc.h>

// 장면 TS(렌더러 전체를 거치는 temporal super resolution — Docs/Design/Renderer 54.2절 TS2)다. 원점
// 카메라가 +X의 검은 배경을 보고, 위쪽에 비스듬한 막대가 멈춰 있고 아래쪽 상자가 프레임마다 +Y로
// 간다. 막대 앞에는 DOF 뒤 반투명 판 둘(오른쪽 Translucent, 왼쪽 Modulate — 54.3절 TS3)이 있다.
// super resolution view는 그 합성을 어댑터에 미룬다. 화면 비율 50%의 두 렌더 경로 결과를 네 배
// 표본을 줄인 기준 view와 대조한다. 알고리즘의 세부는 합성
// 시험(TemporalSuperResolutionSelfTest.h)이 보고, 여기서는 장면의 깊이·velocity·투영· jitter가
// 어댑터까지 바르게 가는지를 본다.
namespace sandbox {

inline constexpr rocks::IntVec2 SuperResolutionSceneSize(192, 96);
inline constexpr rocks::uint32 SuperResolutionSceneFrames = 32;

enum class SuperResolutionSceneView : rocks::uint8 {
    Deferred,
    ForwardPlus,
    // 같은 비율의 내장 TAA다. 결과가 달라야 어댑터가 돈 것이다.
    BuiltIn,
    // Deferred에 재투영 field·이력 되살리기(54.4절)와 가는 물체 판정(54.5절)을 켰다.
    Kept,
    // Kept에 가시화 Overview(54.9절 TS5d)를 켰다. 칸 이름까지 그린다.
    Overview,
    // 화면 비율 200%, AA 없음이다.
    Reference,
    Count
};

inline constexpr rocks::uint32 SuperResolutionSceneViewCount =
    static_cast<rocks::uint32>(SuperResolutionSceneView::Count);

rocks::render::ViewDesc MakeSuperResolutionSceneView(SuperResolutionSceneView kind) noexcept;

// 한 변 100 cm cube의 변환이다: 막대와 step번째 프레임의 상자.
rocks::Mat4d SuperResolutionSceneBar() noexcept;
rocks::Mat4d SuperResolutionSceneBox(rocks::uint32 step) noexcept;
// 반투명 판의 변환이다.
rocks::Mat4d SuperResolutionScenePlate(bool modulate) noexcept;

using SuperResolutionSceneCheck = void (*)(bool, const char*) noexcept;

// images는 SuperResolutionSceneView 순서의 마지막 프레임 표시 색(RGBA8)이다.
void CheckSuperResolutionScene(
    const rocks::Array<rocks::uint8> (&images)[SuperResolutionSceneViewCount],
    SuperResolutionSceneCheck check) noexcept;

} // namespace sandbox
