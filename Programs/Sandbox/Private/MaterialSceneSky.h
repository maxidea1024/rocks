#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>

// 장면 SK(하늘 메시 — Docs/Design/Renderer 53.2절 FU2)다. 원점 카메라가 하늘 돔(cube) 안에서 +X의
// 작은 판을 본다. 대기는 늘 있다.
// - 돔 화소의 안개는 돔까지의 거리와 상관없다(무한히 먼 하늘로 걸린다).
// - 돔이 보이면 대기가 그 화소에 섞이지 않는다.
// - 판의 색은 돔이 있든 없든 같다.
// - 실시간 sky light cube에는 돔만 찍힌다(판은 없다).
namespace sandbox {

inline constexpr rocks::IntVec2 SkySceneSize(64, 64);

enum class SkySceneFrame : rocks::uint8 {
    // 안개가 있고 돔이 100 m에 있다. 실시간 sky light도 이 프레임에 찍는다.
    NearDome,
    // 같은 안개에서 돔만 1 km로 키운다.
    FarDome,
    // 돔을 숨긴다(대기가 하늘을 그린다).
    NoDome,
    // 돔을 다시 보이고 안개를 뺀다.
    NoFog,
    Count
};

inline constexpr rocks::uint32 SkySceneFrameCount =
    static_cast<rocks::uint32>(SkySceneFrame::Count);
inline constexpr rocks::uint32 SkySceneCubeResolution = 32;

rocks::render::ViewDesc MakeSkySceneView(rocks::render::RenderPath path) noexcept;
// 돔(cube mesh, 한 변 100 cm)과 판의 local → world다.
rocks::Mat4d SkySceneDomeTransform(SkySceneFrame frame) noexcept;
rocks::Mat4d SkyScenePlateTransform() noexcept;
rocks::render::RenderSkyLightDesc SkySceneSkyLight() noexcept;

using SkySceneCheck = void (*)(bool, const char*) noexcept;

struct SkySceneImages {
    explicit SkySceneImages(rocks::Allocator& allocator) noexcept
        : frames{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)},
          cube(allocator) {
        static_assert(SkySceneFrameCount == 4, "SkySceneImages initializes one image per frame");
    }

    // 장면 색(RGBA16F, SkySceneSize)이다.
    rocks::Array<rocks::uint8> frames[SkySceneFrameCount];
    // 필터 전 capture cube(RGBA16F, face 여섯)다.
    rocks::Array<rocks::uint8> cube;
};

void CheckSkyScene(const SkySceneImages& images, SkySceneCheck check) noexcept;

} // namespace sandbox
