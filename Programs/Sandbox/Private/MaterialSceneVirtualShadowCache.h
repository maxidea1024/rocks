#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <RenderData/RenderIds.h>
#include <Renderer/RendererSystemSettings.h>

// 장면 VC(가상 그림자의 캐시 — Docs/Design/VirtualShadows 9.9절)다. 렌더러 둘에 같은 packet을 주고,
// 하나는 지난 프레임의 페이지를 다시 쓰고(캐시 켬) 하나는 프레임마다 모두 다시 그린다(캐시 끔). 두
// 그림이 다르면 캐시가 낡은 그림자를 남긴 것이다.
//
// 장면이 어떻게 바뀌는지는 VirtualShadowCacheWorld가 정한다. 여기에는 설정과 견주는 함수가 있다.
namespace sandbox {

inline constexpr rocks::render::RenderSceneId VirtualShadowCacheSceneId{91, 1, 0};
inline constexpr rocks::IntVec2 VirtualShadowCacheSceneSize{160, 120};

enum class VirtualShadowCachePart : rocks::uint8 {
    // 제자리에서 모양이 변하는 물체가 없다. 방향광은 받는 곳 mask를 쓰지 않는다. 바뀐 물체의
    // 페이지를 버리는 것이 빠지면 가려 줄 것이 없어 바로 보인다.
    Rigid,
    // 스킨 메시, 끄는 거리가 있는 WPO, 그리는 거리가 있는 인스턴스 묶음이 섞인다.
    Mixed,
    Count
};

inline constexpr rocks::uint32 VirtualShadowCacheParts =
    static_cast<rocks::uint32>(VirtualShadowCachePart::Count);

const char* VirtualShadowCachePartName(VirtualShadowCachePart part) noexcept;

// occlusion은 막는 물체 가림이다. 캐시와 함께 켠 쪽을 둘 다 끈 쪽과 견준다.
rocks::render::RendererSystemSettings VirtualShadowCacheSettings(bool cache,
                                                                 bool occlusion) noexcept;

// 장면 색 하나를 화소마다 float 셋(RGB)으로 푼 것이다.
class VirtualShadowCacheImage {
public:
    explicit VirtualShadowCacheImage(rocks::Allocator& allocator) noexcept : values_(allocator) {
    }

    // RGBA16Float(줄 사이 빈 곳 없음)을 읽는다. 크기가 다르거나, 숫자가 아닌 값이 있거나, 할당하지
    // 못하면 거짓이다.
    bool Load(const rocks::Array<rocks::uint8>& pixels) noexcept;

    bool IsEmpty() const noexcept {
        return values_.IsEmpty();
    }

    // 화소 (x, y)의 색이다. channel은 0–2다.
    float At(rocks::int32 x, rocks::int32 y, rocks::uint32 channel) const noexcept;

    // 가장 밝은 값이다.
    float Peak() const noexcept {
        return peak_;
    }

private:
    rocks::Array<float> values_;
    float peak_ = 0.0f;
};

struct VirtualShadowCacheDifference {
    // 어긋난 화소의 수와, 가장 크게 어긋난 화소다.
    rocks::uint32 pixels = 0;
    rocks::IntVec2 worst;
    // 가장 크게 어긋난 정도다. 그림에서 가장 밝은 값이 1이다.
    float largest = 0.0f;
};

// 두 그림에서 어긋난 화소를 센다. 한쪽 화소가 다른 쪽의 3 × 3 이웃의 최솟값과 최댓값 사이에 들면
// 맞다고 본다. 캐시를 켠 쪽은 Polyte의 LOD를 지난 프레임에 골랐을 수 있어 그림자의 가장자리가 한
// 화소까지 다를 수 있다. 양쪽 방향으로 보므로 한쪽에만 있는 그림자는 반드시 걸린다.
VirtualShadowCacheDifference
CompareVirtualShadowCacheImages(const VirtualShadowCacheImage& left,
                                const VirtualShadowCacheImage& right) noexcept;
// 어긋난 화소가 이보다 적어야 같은 그림이다.
inline constexpr rocks::uint32 VirtualShadowCacheMaxWrongPixels = 24;

// 두 그림이 눈에 띄게 다른가다. 장면이 정말 움직였는지 보는 데 쓴다.
bool ChangesVirtualShadowCacheImage(const VirtualShadowCacheImage& before,
                                    const VirtualShadowCacheImage& after) noexcept;

} // namespace sandbox
