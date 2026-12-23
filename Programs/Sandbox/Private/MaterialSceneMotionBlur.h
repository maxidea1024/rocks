#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>

// 장면 MB(렌더러가 그리는 motion blur와 움직임 가시화 — Docs/Design/Renderer 51.6.7절 PP3c·51.6.8절
// PP3d·PP3e)다. 원점 카메라가 +X를 보는 검은 하늘 앞을 빛나는 상자 하나가 프레임마다 +Y로 같은
// 거리를 간다. 흐림 view는 옆 가장자리만 번지고, motion blur 가시화는 상자를 velocity가 있는 색으로
// 칠하고, 재투영 가시화는 상자의 이전 색이 velocity로 꼭 겹친다(이전 프레임 색이 이력으로
// 이어진다). 렌즈 왜곡 view(51.7.5절 PP4c)는 흐림 없는 화면을 Panini 투영으로 옮긴 것과 같다.
namespace sandbox {

inline constexpr rocks::IntVec2 MotionBlurSceneSize(192, 96);
// 이력은 둘째 프레임부터 있다. 마지막 프레임을 읽는다.
inline constexpr rocks::uint32 MotionBlurSceneFrames = 3;

enum class MotionBlurSceneView : rocks::uint8 {
    Off,
    Blur,
    ForwardBlur,
    VisualizeMotionBlur,
    VisualizeReprojection,
    LensDistortion,
    Count
};

inline constexpr rocks::uint32 MotionBlurSceneViewCount =
    static_cast<rocks::uint32>(MotionBlurSceneView::Count);

rocks::render::ViewDesc MakeMotionBlurSceneView(MotionBlurSceneView kind) noexcept;

// step번째 프레임의 상자 앞면(법선 −X) 가운데와 반변(cm, 정육면체)이다.
rocks::Vec3d MotionBlurSceneBoxFront(rocks::uint32 step) noexcept;
inline constexpr double MotionBlurSceneBoxHalf = 50.0;

using MotionBlurSceneCheck = void (*)(bool, const char*) noexcept;

// images는 MotionBlurSceneView 순서의 마지막 프레임 표시 색(RGBA8, MotionBlurSceneSize)이다.
void CheckMotionBlurScene(const rocks::Array<rocks::uint8> (&images)[MotionBlurSceneViewCount],
                          rocks::uint32 samples, MotionBlurSceneCheck check) noexcept;

} // namespace sandbox
