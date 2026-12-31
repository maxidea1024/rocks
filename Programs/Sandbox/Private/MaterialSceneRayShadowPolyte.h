#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// Polyte로 그린 표면이 대체 메시와 어긋날 때의 광선 추적 그림자다(Docs/Design/RayScene 7.3.1절).
// 장면 RS가 함께 돌린다. 구 넷과, 첫 구에 박은 보통 상자를 방향광 하나가 비춘다. 앞의 세 구는
// 광선이 닿는 대체 메시를 그린 구보다 크게 만들어, 고정 거리로는 구가 자기를 가린다. 넷째 구는 두
// 메시가 같다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId RayShadowPolyteSceneId{88, 1, 0};
inline constexpr rocks::IntVec2 RayShadowPolyteSceneSize{320, 96};

// 물체다. Cube만 보통 메시다.
enum class RayShadowPolyteObject : rocks::uint8 {
    Lit,
    Subsurface,
    TwoSided,
    Exact,
    Cube,
    Count
};

inline constexpr rocks::uint32 RayShadowPolyteObjects =
    static_cast<rocks::uint32>(RayShadowPolyteObject::Count);

// 대체 메시의 구는 이만큼 크다. 그린 구의 반지름은 메시 안에서 100 cm이므로 오차는 3 cm다.
inline constexpr float RayShadowPolyteFallbackScale = 1.03f;
inline constexpr float RayShadowPolyteFallbackError = 3.0f;

// 읽어 둘 화면이다. 이 차례로 한 프레임씩 그린다.
enum class RayShadowPolyteImage : rocks::uint8 {
    // 광원이 없다.
    Unlit,
    Unshadowed,
    // 배율 0(고정 거리)과 기본 배율이다.
    Fixed,
    Widened,
    // 상한이 고정 거리보다 작다. Fixed와 같아야 한다.
    Capped,
    // 뒷면이 막지 않는 설정이다. 배율이 있든 없든 같아야 한다.
    OneSidedFixed,
    OneSided,
    // 거친 cluster로 그린다. 넷째 구도 대체 메시와 어긋난다.
    CoarseUnshadowed,
    CoarseFixed,
    CoarseWidened,
    Count
};

rocks::Mat4d RayShadowPolyteTransform(RayShadowPolyteObject object) noexcept;
rocks::render::RenderLightDesc RayShadowPolyteLight(RayShadowPolyteImage image) noexcept;
rocks::render::RendererSystemSettings RayShadowPolyteSettings(RayShadowPolyteImage image) noexcept;
rocks::render::ViewDesc MakeRayShadowPolyteView() noexcept;

// 장면 색(RGBA16Float, 줄 사이 빈 곳 없음)들이다.
struct RayShadowPolyteImages {
    explicit RayShadowPolyteImages(rocks::Allocator& allocator) noexcept
        : images{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                 rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator)} {
    }

    rocks::Array<rocks::uint8>& Of(RayShadowPolyteImage image) noexcept {
        return images[static_cast<rocks::usize>(image)];
    }

    const rocks::Array<rocks::uint8>& Of(RayShadowPolyteImage image) const noexcept {
        return images[static_cast<rocks::usize>(image)];
    }

    rocks::Array<rocks::uint8> images[static_cast<rocks::usize>(RayShadowPolyteImage::Count)];
};

using RayShadowPolyteCheckFn = void (*)(bool, const char*) noexcept;

// 화면들을 식으로 구한 답과 견준다. keepsNearLimit이 거짓이면 광선의 가장 짧은 거리에 기대는
// 확인(늘린 거리에서 구가 밝다)은 하지 않고 까닭을 적는다.
void CheckRayShadowPolyteScene(const RayShadowPolyteImages& images, bool keepsNearLimit,
                               RayShadowPolyteCheckFn check) noexcept;

} // namespace sandbox
