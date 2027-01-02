#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

#include "VirtualShadowMaskPages.h"
#include "VirtualShadowMaskReceiver.h"
#include "VirtualShadowMaskWorld.h"

namespace sandbox {

// 가상 그림자 시각화의 기대값이 장면에서 얻는 것이다: 화소가 어느 광원을 보이고, 그 광원의 어느
// 페이지를 읽는가. 방향광과 지역 광원의 시험 장면이 저마다 구현한다. 광원 번호의 뜻은 구현마다
// 다르다.
//
// 사용 예:
//   const auto choice = source.Choose(pixel, surface);
//   if (choice.found && !choice.uncertain) {
//       const auto reading = source.Read(choice.light, surface);
//   }
class VirtualShadowVisualizeSource {
public:
    struct Choice {
        bool found = false;
        // 판정이 숫자의 오차로 갈리는 화소다. 견주지 않는다.
        bool uncertain = false;
        rocks::uint32 light = 0;
    };

    struct Reading {
        // 맵 밖이거나 페이지가 없으면 거짓이다.
        bool found = false;
        // 화소가 원하는 페이지다.
        rocks::uint32 map = 0;
        rocks::uint32 mip = 0;
        rocks::IntVec2 page;
        // 실제로 읽는 단계(clipmap 단계 번호나 mip), 성겨진 수, 그 페이지와 그 안의 자리(texel)다.
        rocks::uint32 level = 0;
        rocks::uint32 coarser = 0;
        rocks::IntVec2 readPage;
        rocks::Vec2d texelInPage;
    };

    virtual ~VirtualShadowVisualizeSource() = default;

    virtual const VirtualShadowMaskWorld& World() const noexcept = 0;
    virtual const VirtualShadowMaskPages& Pages() const noexcept = 0;
    virtual Choice Choose(const rocks::IntVec2& pixel,
                          const VirtualShadowMaskReceiver::Surface& surface) const noexcept = 0;
    virtual Reading Read(rocks::uint32 light,
                         const VirtualShadowMaskReceiver::Surface& surface) const noexcept = 0;
};

} // namespace sandbox
