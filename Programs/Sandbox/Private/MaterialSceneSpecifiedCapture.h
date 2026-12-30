#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/RenderReflectionCaptureDesc.h>
#include <RenderData/ViewDesc.h>

#include "MaterialSceneDecals.h"

// 장면 SC(지정 cube 반사 capture의 준비·거부·배열 키움 — Docs/Design/Renderer 53.12절 FU12)다. 원점
// 카메라가 왼쪽과 오른쪽 벽을 보고, 벽마다 반사 capture 하나가 비춘다. cube는 한 가지 색이라 벽의
// 색이 cube 색을 그대로 따른다. 마지막 프레임은 방향 광원을 켜고 장면을 찍는 capture로 바꿔, face에
// 찍힌 벽의 색을 fully-rough 식과 대조한다.
namespace sandbox {

inline constexpr rocks::IntVec2 SpecifiedCaptureSceneSize(64, 64);

enum class SpecifiedCaptureFrame : rocks::uint8 {
    // 왼쪽 capture만 있다.
    LeftOnly,
    // 오른쪽 capture를 더한다. cube에는 아직 장치 텍스처가 없다.
    RightNotReady,
    // 오른쪽 cube가 준비된다. 장면은 바꾸지 않는다.
    RightReady,
    // 왼쪽 capture의 cube 자리에 면이 하나뿐인 2D 텍스처를 준다.
    LeftRejected,
    // 왼쪽 capture가 장면을 찍는다.
    SceneFaces,
    Count
};

inline constexpr rocks::uint32 SpecifiedCaptureFrameCount =
    static_cast<rocks::uint32>(SpecifiedCaptureFrame::Count);

// 0은 왼쪽, 1은 오른쪽이다.
inline constexpr rocks::uint32 SpecifiedCaptureSideCount = 2;
inline constexpr rocks::uint32 SpecifiedCaptureCubeSize = 8;
inline constexpr rocks::uint32 SpecifiedCaptureCubeMips = 1;

// cube 색이다.
rocks::Vec3 SpecifiedCaptureColor(rocks::uint32 side) noexcept;
rocks::render::ViewDesc MakeSpecifiedCaptureView(rocks::render::RenderPath path) noexcept;
// 벽(cube 메시 — M_LitConstant)이다.
rocks::Mat4d SpecifiedCaptureWall(rocks::uint32 side) noexcept;
// cubemap은 호출자가 채운다. LeftRejected의 왼쪽은 cube가 아니라 2D 텍스처다.
rocks::render::RenderReflectionCaptureDesc
SpecifiedCaptureDesc(rocks::uint32 side, SpecifiedCaptureFrame frame) noexcept;
rocks::render::RenderLightDesc SpecifiedCaptureLight() noexcept;

struct SpecifiedCaptureImages {
    explicit SpecifiedCaptureImages(rocks::Allocator& allocator) noexcept
        : frames(allocator), faces(allocator) {
    }

    // 프레임마다 장면 색(RGBA16F)이다.
    rocks::Array<rocks::Array<rocks::uint8>> frames;
    // 마지막 프레임에 찍은 face 여섯(RGBA16F, 필터 전)과 한 변이다.
    rocks::Array<rocks::uint8> faces;
    rocks::uint32 faceSize = 0;
};

void CheckSpecifiedCaptureScene(const SpecifiedCaptureImages& images, DecalCheck check) noexcept;

} // namespace sandbox
