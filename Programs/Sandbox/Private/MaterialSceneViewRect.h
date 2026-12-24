#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RenderView.h>

#include "MaterialSceneDecals.h"

// 장면 VR(원점이 아닌 view 사각형 — Docs/Design/Renderer 53.12절 FU12)이다. 카메라 하나를 view
// 넷으로 그린다. 렌더 경로 둘 × 사각형 자리 둘(딱 맞는 버퍼의 원점, 큰 버퍼의 안쪽)이다. 자리만
// 다른 두 view는 사각형 안의 색과 깊이가 같아야 하고, 두 경로의 색은 25.5절 허용 오차 안에서 같아야
// 한다.
namespace sandbox {

enum class ViewRectObject : rocks::uint8 {
    // 화면을 채우는 앞벽이다(M_LitConstant).
    Wall,
    // 벽에 그림자를 드리운다(M_LitConstant).
    Box,
    // 뒤에서 보는 양면 판이다(M_LitTwoSided — plane 메시).
    BackPanel,
    // 앞면에서 10 cm 뒤의 깊이를 쓰는 판이다(M_LitPdo).
    OffsetPanel,
    // primitive alpha holdout 판이다(M_UnlitConstant).
    HoldoutPanel,
    // holdout 판의 오른쪽 반을 덮는다(M_TranslucentAfterMotionBlur — plane 메시).
    AfterMotionBlurPanel,
    // M_TranslucentAfterDof(plane 메시)다.
    AfterDofPanel,
    Count
};

inline constexpr rocks::uint32 ViewRectObjectCount =
    static_cast<rocks::uint32>(ViewRectObject::Count);

enum class ViewRectFrame : rocks::uint8 {
    Perspective,
    Orthographic,
    // TAA MainUpsampling이다. 첫 프레임은 이력이 없고 다음 프레임은 있다.
    TemporalStart,
    TemporalContinue,
    Count
};

inline constexpr rocks::uint32 ViewRectFrameCount =
    static_cast<rocks::uint32>(ViewRectFrame::Count);

// view 번호는 경로 × 2 + 자리다. 경로 0은 Deferred, 자리 0은 원점이다.
inline constexpr rocks::uint32 ViewRectViewCount = 4;

constexpr bool ViewRectIsTemporal(ViewRectFrame frame) noexcept {
    return frame == ViewRectFrame::TemporalStart || frame == ViewRectFrame::TemporalContinue;
}

constexpr bool ViewRectUsesPlane(ViewRectObject object) noexcept {
    return object == ViewRectObject::BackPanel || object == ViewRectObject::AfterMotionBlurPanel ||
           object == ViewRectObject::AfterDofPanel;
}

rocks::render::ViewDesc MakeViewRectView(rocks::uint32 view, ViewRectFrame frame) noexcept;
rocks::Mat4d ViewRectTransform(ViewRectObject object) noexcept;
rocks::uint32 ViewRectInstanceFlags(ViewRectObject object) noexcept;

inline constexpr rocks::uint32 ViewRectLightCount = 2;
rocks::render::RenderLightDesc ViewRectLight(rocks::uint32 light) noexcept;

// view 하나의 readback이다. color는 TAA 프레임이면 분리 반투명까지 합성한 출력(출력 크기, 원점),
// 아니면 장면 색(버퍼 크기)이다. depth는 D32Float(또는 D24S8이면 24 bit 정수) 버퍼 크기,
// gbufferA는 Deferred view의 버퍼 크기 RGB10A2다.
struct ViewRectImage {
    explicit ViewRectImage(rocks::Allocator& allocator) noexcept
        : color(allocator), depth(allocator), gbufferA(allocator) {
    }

    rocks::Array<rocks::uint8> color;
    rocks::Array<rocks::uint8> depth;
    rocks::Array<rocks::uint8> gbufferA;
};

struct ViewRectImages {
    explicit ViewRectImages(rocks::Allocator& allocator) noexcept
        : views{ViewRectImage(allocator), ViewRectImage(allocator), ViewRectImage(allocator),
                ViewRectImage(allocator)} {
        static_assert(ViewRectViewCount == 4, "ViewRectImages initializes one image per view");
    }

    ViewRectImage views[ViewRectViewCount];
    bool floatDepth = true;
};

// holdoutEmissive는 AfterMotionBlur 판의 선형 emissive다(시험 머티리얼 원본의 값, opacity 0.5).
void CheckViewRectScene(ViewRectFrame frame, const ViewRectImages& images,
                        const rocks::render::RenderView (&views)[ViewRectViewCount],
                        const rocks::Vec3d& holdoutEmissive, DecalCheck check) noexcept;

} // namespace sandbox
