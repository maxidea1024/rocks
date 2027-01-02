#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/VirtualShadowMapList.h>
#include <Renderer/VirtualShadowScreen.h>

namespace sandbox {

// 화면의 화소 하나다. 위치는 카메라에서 잰 값(cm)이다.
struct VirtualShadowRequestPixel {
    rocks::Vec3d position;
    rocks::Vec3d normal;
    rocks::uint32 shadingModel = 0;
    bool layered = false;
    // 장면 위의 물 표면이다. 광선 추적 광원의 페이지도 요청한다.
    bool water = false;
    // 화면 화소 하나가 그 깊이에서 덮는 폭(cm)이다.
    double pixelSize = 0.0;
    // 이 화소가 맡는 이웃 페이지의 방향(−1 또는 1)이다.
    rocks::Vec2d side;
    // 화소 넷 가운데 페이지를 요청하는 하나다. 나머지는 방향광의 받는 곳 mask만 켠다.
    bool representative = true;
};

// 화면을 비추는 광원 하나다.
struct VirtualShadowRequestLight {
    rocks::render::RenderLightDesc desc;
    // 맵 목록의 첫 맵 번호다. shadowed가 거짓이면 쓰지 않는다.
    rocks::uint32 firstMap = 0;
    // 셰이더가 광원 데이터에서 읽는 번호다(VirtualShadowMapList::FirstReadMap).
    rocks::uint32 firstReadMap = 0;
    bool shadowed = false;
};

// 화소들이 요청해야 할 가상 그림자 페이지와 받는 곳 mask를 CPU의 식(Renderer/VirtualShadowDetail.h,
// VirtualShadowProjection.h)으로 구해 GPU의 요청과 견준다. GPU는 float로 계산하므로 경계에 아주
// 가까운 화소는 어느 쪽이어도 맞다. 그래서 "꼭 있어야 하는 것"과 "있어도 되는 것"을 따로 모은다.
//
// 사용 예:
//   VirtualShadowRequestExpectation expected(allocator);
//   (void)expected.Begin(maps, VirtualShadowScreenOf(view, settings), false);
//   for (화소와 광원마다) { expected.Add(pixel, light); }
//   const auto difference = expected.CompareRequests(gpuRequests);
class VirtualShadowRequestExpectation {
public:
    // 어긋난 칸의 수다.
    struct Difference {
        rocks::uint32 missing = 0;
        rocks::uint32 unexpected = 0;
        // GPU가 요청한 칸(mask는 켠 bit)의 수와, 그 가운데 어느 쪽이어도 되는 것의 수다.
        rocks::uint32 marked = 0;
        rocks::uint32 uncertain = 0;
    };

    explicit VirtualShadowRequestExpectation(rocks::Allocator& allocator) noexcept;

    // maps는 CompareMask까지 살아 있어야 한다. includeCoarseOnly는
    // VirtualShadowRequestInputs::includeCoarseOnly다. 오류: OutOfMemory.
    rocks::Result<void> Begin(const rocks::render::VirtualShadowMapList& maps,
                              const rocks::render::VirtualShadowScreen& screen,
                              bool includeCoarseOnly) noexcept;

    void Add(const VirtualShadowRequestPixel& pixel,
             const VirtualShadowRequestLight& light) noexcept;

    // 표의 칸 수(요청 버퍼의 uint 수)다.
    rocks::uint32 Cells() const noexcept {
        return static_cast<rocks::uint32>(requests_.Size());
    }

    // requests는 요청 버퍼, flags는 플래그 버퍼의 내용이다. flags는 FinishView가 없는 페이지의 칸을
    // 옮기기 전의 것이다.
    Difference CompareRequests(rocks::Span<const rocks::uint32> requests) const noexcept;
    Difference CompareMask(rocks::Span<const rocks::uint32> flags) const noexcept;

private:
    // 화소가 읽는 자리의 후보다.
    struct Place {
        rocks::uint32 map = 0;
        rocks::uint32 mip = 0;
        // 그 mip의 texel이다.
        rocks::Vec2d texel;
    };

    // 셰이더가 float로 정하는 판정이다.
    enum class Answer : rocks::uint8 {
        No,
        Either,
        Yes
    };

    struct MaskCell {
        rocks::uint32 required = 0;
        rocks::uint32 allowed = 0;
    };

    // 후보는 단계나 mip 둘 × 면 셋까지다.
    static constexpr rocks::uint32 MaxPlaces = 8;

    static Answer AnswerOf(double margin, double tolerance) noexcept;
    static Answer Both(Answer a, Answer b) noexcept;
    static Answer Receives(const VirtualShadowRequestPixel& pixel, const rocks::Vec3d& toLight,
                           const rocks::render::RenderLightDesc& light) noexcept;

    Answer FindPlaces(const VirtualShadowRequestPixel& pixel,
                      const VirtualShadowRequestLight& light) noexcept;
    Answer AddPlace(rocks::uint32 map, const VirtualShadowRequestPixel& pixel) noexcept;
    void PushPlace(rocks::uint32 map, rocks::uint32 mip, const rocks::Vec2d& texel) noexcept;
    void MarkPage(const Place& place, const rocks::Vec2d& texel, bool certain) noexcept;
    void MarkMask(const Place& place, bool thick, bool certain) noexcept;
    void MarkMaskCells(const rocks::render::VirtualShadowMap& map, const rocks::Vec2d& texel,
                       double radius, bool certain) noexcept;

    const rocks::render::VirtualShadowMapList* maps_ = nullptr;
    rocks::render::VirtualShadowScreen screen_;
    bool includeCoarseOnly_ = false;
    Place places_[MaxPlaces];
    rocks::uint32 placeCount_ = 0;
    // 칸마다의 bit다: 0 = 꼭 있어야 한다, 1 = 있어도 된다.
    rocks::Array<rocks::uint8> requests_;
    // 플래그 버퍼와 같은 자리다.
    rocks::Array<MaskCell> mask_;
};

} // namespace sandbox
