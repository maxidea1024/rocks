#pragma once

#include "MaterialSceneVirtualShadowCache.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderLightDesc.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 VS의 화면 마스크 부분이다(Docs/Design/VirtualShadows 10.9절). 그림자 맵 안의 광선으로 만든
// 화면 마스크가 조명까지 맞게 이어졌는지, 식으로 구한 값과 견준다.
//
// 카메라는 바닥을 똑바로 내려다본다. 화면의 오른쪽이 월드의 +Y다. 바닥 위에 뜬 상자는 그림자만
// 드리우고 화면에는 나오지 않는다. 그래서 바닥이 모두 보인다.
//
// 사용 예(부분 하나):
//   VirtualShadowRayImages images(allocator);
//   for (uint32 index = 0; index < VirtualShadowRayImageCount(part); ++index) {
//       const VirtualShadowRayImage image = VirtualShadowRayImageOf(part, index);
//       ... // 광원 image.firstLight부터 image.lightCount개를 image.shadow의 설정으로 그린다
//       images.Add(그린 그림);
//   }
//   CheckVirtualShadowRays(part, images, allocator, &Check);
namespace sandbox {

enum class VirtualShadowRayPart : rocks::uint8 {
    // y < 0인 쪽을 덮은 판의 반그림자다. 판의 가장자리는 y = 0이다.
    Penumbra,
    // 같은 판을 빛이 지나오는 재질의 바닥에 가까이 둔다. 그늘에 지나온 빛이 남는다.
    Transmission,
    // 해 하나와 spot 열일곱이다. 마스크의 자리 열여섯을 넘는다.
    ManyLights,
    // 해의 각반지름 둘로 같은 장면을 그린다. 작은 쪽은 받는 곳 mask로 그릴 것을 거르고, 큰 쪽은
    // 거르지 않는다(10.10절). 기운 바닥, 가는 띠, 그 위의 반투명 판에 상자들의 그림자가 진다.
    ReceiverMask,
    Count
};

inline constexpr rocks::uint32 VirtualShadowRayParts =
    static_cast<rocks::uint32>(VirtualShadowRayPart::Count);

const char* VirtualShadowRayPartName(VirtualShadowRayPart part) noexcept;

// 그림자를 구하는 방법이다.
enum class VirtualShadowRayMethod : rocks::uint8 {
    // 광원의 그림자를 끈다.
    Unshadowed,
    Atlas,
    // 광선 수가 0이다. 마스크 없이 그림자 맵을 한 번 읽는다.
    Once,
    // 기본 설정의 광선이다.
    Rays,
    // 광선과 표본이 32개씩이다. 정의에 가깝다.
    ManyRays
};

// 그림 하나를 그리는 방법이다.
struct VirtualShadowRayImage {
    rocks::uint32 firstLight = 0;
    // 0이면 광원 없이 그린다.
    rocks::uint32 lightCount = 0;
    VirtualShadowRayMethod method = VirtualShadowRayMethod::Unshadowed;
};

// 그림 하나에 있는 광원의 최대 수다.
inline constexpr rocks::uint32 VirtualShadowRayMaxLights = 18;

rocks::uint32 VirtualShadowRayImageCount(VirtualShadowRayPart part) noexcept;
VirtualShadowRayImage VirtualShadowRayImageOf(VirtualShadowRayPart part,
                                              rocks::uint32 index) noexcept;

enum class VirtualShadowRayRole : rocks::uint8 {
    // 그림자를 받는다.
    Floor,
    // 그림자만 드리운다.
    Caster,
    // 빛을 받는 반투명 판이다.
    Translucent
};

// 장면에 놓는 물체 하나다. place는 한 변 100 cm인 cube를 그 물체로 바꾼다.
struct VirtualShadowRayObject {
    rocks::Mat4d place;
    VirtualShadowRayRole role = VirtualShadowRayRole::Floor;
};

inline constexpr rocks::uint32 VirtualShadowRayMaxObjects = 32;

rocks::uint32 VirtualShadowRayObjectCount(VirtualShadowRayPart part) noexcept;
VirtualShadowRayObject VirtualShadowRayObjectOf(VirtualShadowRayPart part,
                                                rocks::uint32 index) noexcept;

rocks::render::RenderLightDesc VirtualShadowRayLight(VirtualShadowRayPart part, rocks::uint32 light,
                                                     VirtualShadowRayMethod method) noexcept;
// image는 그림의 번호다. 그림마다 다른 화면이라 앞 그림의 이력을 받지 않는다.
rocks::render::ViewDesc MakeVirtualShadowRayView(rocks::uint32 image) noexcept;
rocks::render::RendererSystemSettings
VirtualShadowRaySettings(VirtualShadowRayPart part, VirtualShadowRayMethod method) noexcept;

// 부분 하나의 그림들이다. 화소마다 밝기(RGB의 합) 하나만 둔다.
class VirtualShadowRayImages {
public:
    explicit VirtualShadowRayImages(rocks::Allocator& allocator) noexcept : values_(allocator) {
    }

    // 다음 그림을 더한다. 할당하지 못하면 거짓이다.
    bool Add(const VirtualShadowCacheImage& image) noexcept;
    rocks::uint32 Count() const noexcept;
    // index째 그림의 화소 (x, y)에서 광원이 더한 밝기다. 첫 그림(광원 없음)을 뺀 값이다.
    double Light(rocks::uint32 index, rocks::int32 x, rocks::int32 y) const noexcept;

private:
    double At(rocks::uint32 index, rocks::int32 x, rocks::int32 y) const noexcept;

    rocks::Array<float> values_;
};

using VirtualShadowRayCheck = void (*)(bool, const char*) noexcept;

// 부분 하나의 그림들을 견준다. images는 VirtualShadowRayImageOf의 차례로 모두 있어야 한다.
void CheckVirtualShadowRays(VirtualShadowRayPart part, const VirtualShadowRayImages& images,
                            VirtualShadowRayCheck check) noexcept;

} // namespace sandbox
