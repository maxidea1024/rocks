#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPosition.h>
#include <Base/Types.h>
#include <Core/Assert.h>

namespace rocks::animation_composition_detail {

// 재생이 지나간 구간 하나다. 옮긴 것이면 길이가 0일 수 있다.
struct AnimationCompositionPathPiece {
    uint32 section = 0;
    // 타임라인 위치(초)다. 역재생이면 begin > end다.
    float begin = 0.0f;
    float end = 0.0f;
    // 이 구간에서 섹션에 들어갔다고 알렸다.
    bool enters = false;
    // 시간이 흘러 지나간 구간이다. 위치가 바뀌지 않을 만큼 짧으면 길이가 0이어도 참이다.
    bool isPassed = false;
};

// 재생 하나가 최근에 지나간 구간이다(Docs/Design/AnimationComposition 6.12.2절). 구간마다 차례
// 번호가 있고, 따르는 재생은 지난번에 가져간 번호부터 가져간다. 오래된 것은 지운다. 할당하지
// 않는다.
class AnimationCompositionPath {
public:
    static constexpr uint32 Capacity = 64;

    void Add(const AnimationCompositionPathPiece& piece) noexcept {
        pieces_[total_ % Capacity] = piece;
        ++total_;
    }

    // 지금까지의 구간을 다른 메시의 재생이 가져가게 한다. position은 재생의 지금 위치다.
    void Seal(const AnimationCompositionPosition& position) noexcept {
        sealed_ = total_;
        sealedPosition_ = position;
    }

    // 다음에 넣을 구간의 번호다.
    uint64 Total() const noexcept {
        return total_;
    }

    // 확정한 구간의 끝 번호와 그때의 위치다.
    uint64 Sealed() const noexcept {
        return sealed_;
    }

    const AnimationCompositionPosition& SealedPosition() const noexcept {
        return sealedPosition_;
    }

    // 남아 있는 가장 오래된 번호다.
    uint64 Oldest() const noexcept {
        return total_ > Capacity ? total_ - Capacity : 0;
    }

    const AnimationCompositionPathPiece& At(uint64 number) const noexcept {
        ROCKS_ASSERT(number >= Oldest() && number < total_);
        return pieces_[number % Capacity];
    }

private:
    AnimationCompositionPathPiece pieces_[Capacity];
    uint64 total_ = 0;
    uint64 sealed_ = 0;
    AnimationCompositionPosition sealedPosition_;
};

} // namespace rocks::animation_composition_detail
