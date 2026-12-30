#pragma once

#include <Base/Types.h>

namespace rocks::render {

// 화면이 요청한 Polyte page가 자리보다 많으면 화질을 낮추는 배율이다(Docs/Design/Polyte 4.5절, UE
// FQualityScalingManager). 배율은 모서리 길이의 한계(maxPixelsPerEdge)를 나눈다.
//
// 사용 예(요청 한 번마다):
//   settings.streamingQuality = quality.Update(requestedPages, poolPages);
class ROCKS_RENDERER_API PolyteStreamingQuality {
public:
    // 요청 한 번의 page 수로 배율을 고친다. 자리가 0이면 넘친 것으로 본다. 결과는 1.0(제 화질)부터
    // 0.3까지다.
    float Update(uint32 requestedPages, uint32 poolPages) noexcept;

    float Scale() const noexcept {
        return scale_;
    }

    // 낮춘 채로 이어진 요청 수다.
    uint32 ReducedUpdates() const noexcept {
        return reducedUpdates_;
    }

    void Reset() noexcept {
        *this = PolyteStreamingQuality{};
    }

private:
    float scale_ = 1.0f;
    uint32 overUpdates_ = 0;
    uint32 underUpdates_ = 0;
    uint32 reducedUpdates_ = 0;
};

} // namespace rocks::render
