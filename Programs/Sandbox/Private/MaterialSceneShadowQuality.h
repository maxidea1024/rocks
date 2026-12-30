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
// - 라이트맵이 없는 물체는 Stationary 광원의 그림자를 어느 쪽이 구운 물체이든 받는다(30.6.6절
// RS7e2c). 구운 mask를 읽지 못하는 형식에서는 장면 전체 그림자로 같은 답이다.
// - Stationary spot은 구운 물체와 움직이는 물체의 그림자를 따로 걸러 곱한다. 비스듬한 벽은 PCF 폭
// 안에서 스스로 조금 가려지므로, 한 번에 거른 그림자가 아니라 상자만의 가시도 × 벽만의 가시도다.
// 구운 mask를 읽지 못하는 경로(OpenGL ES의 Deferred)는 장면 전체를 한 번에 거르므로 나누지 않은
// 그림자와 같다.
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
    // CSM이 없는 Stationary 태양이 움직이는 상자의 그림자를 구운 벽에 드리운다.
    StationaryObject,
    // 같은 태양이 구운 상자의 그림자를 움직이는 벽에 드리운다.
    StationaryPreshadow,
    // spot으로 바꾼다. 그림자 없음, 나누지 않은 그림자, 상자만 드리운 그림자, 벽만 드리운 그림자,
    // 구운 상자와 움직이는 벽, 움직이는 상자와 구운 벽이다.
    SpotUnshadowed,
    SpotWhole,
    SpotBoxOnly,
    SpotWallOnly,
    SpotBakedBox,
    SpotMovingBox,
    Count
};

inline constexpr rocks::uint32 ShadowQualityFrameCount =
    static_cast<rocks::uint32>(ShadowQualityFrame::Count);
// 태양이 비추는 앞 프레임 수다.
inline constexpr rocks::uint32 ShadowQualitySunFrameCount =
    static_cast<rocks::uint32>(ShadowQualityFrame::SpotUnshadowed);

rocks::render::ViewDesc MakeShadowQualityView(rocks::render::RenderPath path) noexcept;
rocks::render::RenderLightDesc ShadowQualityLight(ShadowQualityFrame frame) noexcept;
// 상자와 벽(cube mesh, 한 변 100 cm)의 local → world와 인스턴스 플래그다.
rocks::Mat4d ShadowQualityBoxTransform() noexcept;
rocks::Mat4d ShadowQualityWallTransform() noexcept;
rocks::uint32 ShadowQualityBoxFlags(ShadowQualityFrame frame) noexcept;
rocks::uint32 ShadowQualityWallFlags(ShadowQualityFrame frame) noexcept;
rocks::render::RendererSystemSettings ShadowQualitySettings(ShadowQualityFrame frame) noexcept;

using ShadowQualityCheck = void (*)(bool, const char*) noexcept;

// images는 프레임마다 장면 색(RGBA16F, ShadowQualitySceneSize)이다. readsStaticShadows는 그린
// 경로가 구운 그림자 mask를 읽는지다(ReadsStaticShadows).
void CheckShadowQualityScene(const rocks::Array<rocks::Array<rocks::uint8>>& images,
                             bool readsStaticShadows, ShadowQualityCheck check) noexcept;

} // namespace sandbox
