#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>

// 장면 DF(렌더러가 그리는 피사계 심도 — Docs/Design/Renderer 51.5.9절 PP2d)다. 원점 카메라가 +X를
// 보는 검은 하늘에 상자 다섯을 둔다: 초점 면·가까운·먼 불투명 상자와 가까운·먼 AfterDOF 반투명
// 상자다. DOF를 켠 view에서 초점 상자와 가까운 반투명 상자(DOF 뒤에 합성)의 가장자리는 그대로고,
// 나머지 셋(먼 반투명은 DOF 앞으로 옮긴다)의 가장자리는 번진다.
namespace sandbox {

inline constexpr rocks::uint32 DepthOfFieldSceneBoxCount = 5;
inline constexpr rocks::IntVec2 DepthOfFieldSceneSize(192, 96);

struct DepthOfFieldSceneBox {
    const char* name;
    // 앞면(법선 −X)의 가운데와 반변이다(cm, 정육면체).
    rocks::Vec3d front;
    double half;
    bool translucent;
    // DOF가 이 상자의 가장자리를 번지게 하는가다.
    bool blurred;
};

rocks::Span<const DepthOfFieldSceneBox> DepthOfFieldSceneBoxes() noexcept;

// view 종류다. 렌더 경로와 lens만 다르다.
enum class DepthOfFieldSceneView : rocks::uint8 {
    // show flag를 끈 view와, 초점 거리가 없는(기본) lens의 view다. 둘은 같은 그림이다.
    DeferredOff,
    DeferredDefaultLens,
    Deferred,
    DeferredTemporal,
    ForwardOff,
    Forward,
    // DOF 가시화(51.5.11절 PP2f)다. temporal upsampling이라 깊이가 표시 색의 반 크기다.
    DeferredVisualize,
    Count
};

inline constexpr rocks::uint32 DepthOfFieldSceneViewCount =
    static_cast<rocks::uint32>(DepthOfFieldSceneView::Count);

rocks::render::ViewDesc MakeDepthOfFieldSceneView(DepthOfFieldSceneView kind) noexcept;

// DOF 뒤 장면 색이 아니라 표시 색을 읽는 view인가다.
constexpr bool DepthOfFieldSceneReadsDisplay(DepthOfFieldSceneView kind) noexcept {
    return kind == DepthOfFieldSceneView::DeferredVisualize;
}

// 읽은 이미지(DepthOfFieldSceneSize)의 byte 수다: 장면 색은 RGBA16Float, 표시 색은 RGBA8이다.
constexpr rocks::usize DepthOfFieldSceneImageBytes(DepthOfFieldSceneView kind) noexcept {
    return static_cast<rocks::usize>(DepthOfFieldSceneSize.x) *
           static_cast<rocks::usize>(DepthOfFieldSceneSize.y) *
           (DepthOfFieldSceneReadsDisplay(kind) ? 4u : 8u);
}

// 읽은 view 하나다. color는 DOF 뒤 장면 색이거나 표시 색(DepthOfFieldSceneReadsDisplay)이다.
struct DepthOfFieldSceneCapture {
    const rocks::render::RenderView* view = nullptr;
    const rocks::Array<rocks::uint8>* color = nullptr;
};

using DepthOfFieldSceneCheck = void (*)(bool, const char*) noexcept;

// captures는 DepthOfFieldSceneView 순서다.
void CheckDepthOfFieldScene(const DepthOfFieldSceneCapture (&captures)[DepthOfFieldSceneViewCount],
                            rocks::uint32 samples, DepthOfFieldSceneCheck check) noexcept;

} // namespace sandbox
