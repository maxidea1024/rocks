#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 OS(그림자 품질과 물체별 그림자 — Docs/Design/Renderer 53.3절 FU3)다. 원점 카메라가 +X의
// 벽을 보고, 그 앞의 상자가 45° 아래로 벽에 그림자를 드리운다. 화소마다 품질 0(그림자 없음)
// 프레임으로 나눈 가시도로 대조한다.
// - 품질마다 그림자의 폭은 같고, 가장자리의 중간 값은 품질이 높을수록 넓다(품질 1은 없다).
// - inset 상자의 그림자는 cascade 그림자와 같은 자리에 있고 상자 앞면을 어둡게 하지 않는다.
// - 자기 전용 상자는 벽에 그림자를 드리우지 않는다. 벽도 자기 전용이면 받는다(FUD5).
namespace sandbox {

inline constexpr rocks::IntVec2 ShadowQualitySceneSize(256, 256);

enum class ShadowQualityFrame : rocks::uint8 {
    Quality0,
    Quality1,
    Quality2,
    Quality3,
    Quality5,
    Inset,
    SelfOnly,
    // 상자와 벽이 모두 자기 전용이다.
    SelfOnlyWall,
    Count
};

inline constexpr rocks::uint32 ShadowQualityFrameCount =
    static_cast<rocks::uint32>(ShadowQualityFrame::Count);

rocks::render::ViewDesc MakeShadowQualityView(rocks::render::RenderPath path) noexcept;
rocks::render::RenderLightDesc ShadowQualitySun() noexcept;
// 상자와 벽(cube mesh, 한 변 100 cm)의 local → world와 인스턴스 플래그다.
rocks::Mat4d ShadowQualityBoxTransform() noexcept;
rocks::Mat4d ShadowQualityWallTransform() noexcept;
rocks::uint32 ShadowQualityBoxFlags(ShadowQualityFrame frame) noexcept;
rocks::uint32 ShadowQualityWallFlags(ShadowQualityFrame frame) noexcept;
rocks::render::RendererSystemSettings ShadowQualitySettings(ShadowQualityFrame frame) noexcept;

using ShadowQualityCheck = void (*)(bool, const char*) noexcept;

// images는 프레임마다 장면 색(RGBA16F, ShadowQualitySceneSize)이다.
void CheckShadowQualityScene(const rocks::Array<rocks::Array<rocks::uint8>>& images,
                             ShadowQualityCheck check) noexcept;

} // namespace sandbox
