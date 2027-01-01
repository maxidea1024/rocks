#pragma once

#include "VirtualShadowPageCheck.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>

namespace sandbox {

// 같은 페이지를 두 방식으로 그린 풀을 texel마다 견준다. 앞의 방식으로 그린 프레임에 Begin을 부르고
// VisitPages에 넘긴 뒤, 뒤의 방식으로 그린 프레임마다 BeginOther를 부르고 다시 넘긴다. 두 프레임의
// 맵과 요청이 같아야 한다(VirtualShadowTestStage::HoldMarks).
//
// 사용 예:
//   match.Begin();       stage.VisitPages(match);   // 하드웨어로 그린 프레임
//   match.BeginOther();  stage.VisitPages(match);   // compute로 그린 프레임
//   ok = match.IsComplete() && match.Different() <= match.Covered() / 5000;
class VirtualShadowPoolMatch final : public VirtualShadowPageCheck {
public:
    explicit VirtualShadowPoolMatch(rocks::Allocator& allocator) noexcept
        : pages_(allocator), words_(allocator) {
    }

    // 이제 오는 페이지를 기억한다. 앞서 기억한 것은 버린다.
    void Begin() noexcept;
    // 이제 오는 페이지를 기억한 것과 견준다.
    void BeginOther() noexcept;

    void Check(const VirtualShadowTestPage& page) noexcept override;

    // 기억한 페이지가 같은 차례로 모두 왔는가다. 할당에 실패했어도 거짓이다.
    bool IsComplete() const noexcept {
        return compares_ && !failed_ && next_ == pages_.Size();
    }

    // 두 방식 가운데 하나라도 덮은 texel의 수다.
    rocks::uint32 Covered() const noexcept {
        return covered_;
    }

    // 한쪽만 덮었거나 깊이가 정한 오차를 넘게 다른 texel의 수다.
    rocks::uint32 Different() const noexcept {
        return different_;
    }

private:
    // 풀에서 읽은 페이지의 이름이다.
    struct Page {
        rocks::int32 level = 0;
        rocks::uint32 mip = 0;
        rocks::uint32 layer = 0;
        rocks::IntVec2 page;
    };

    void Remember(const VirtualShadowTestPage& page) noexcept;

    rocks::Array<Page> pages_;
    // 페이지마다 VirtualShadowPageTexels의 제곱 개다.
    rocks::Array<rocks::uint32> words_;
    rocks::usize next_ = 0;
    rocks::uint32 covered_ = 0;
    rocks::uint32 different_ = 0;
    bool compares_ = false;
    bool failed_ = false;
};

} // namespace sandbox
