#pragma once

#include <Core/Containers/Array.h>

#include "BakeShadowContext.h"

namespace rocks::ignis {

// 가림 광선을 모아 BakeMaxRayBatch개씩 백엔드에 묻고, 넣은 순서대로 답을 돌려준다. Tag는 광선이
// 어디에 속하는지 부르는 쪽이 붙이는 값이다.
//
// 예:
//   BakeOccluderBatch<uint32> batch(context);
//   batch.Add(ray, texel, [&](uint32 at, float distance) noexcept { ... });
//   batch.Flush([&](uint32 at, float distance) noexcept { ... });
template <class Tag>
class BakeOccluderBatch {
public:
    explicit BakeOccluderBatch(const BakeShadowContext& context) noexcept
        : context_(&context), rays_(context.Memory()), tags_(context.Memory()),
          distances_(context.Memory()) {
    }

    // answer(tag, 거리)를 부르는 때는 묶음이 찼을 때와 Flush다.
    template <class Answer>
    ErrorCode Add(const BakeRay& ray, const Tag& tag, const Answer& answer) noexcept {
        if (!rays_.TryPushBack(ray) || !tags_.TryPushBack(tag)) {
            return ErrorCode::OutOfMemory;
        }

        return rays_.Size() < BakeMaxRayBatch ? ErrorCode::None : Flush(answer);
    }

    template <class Answer>
    ErrorCode Flush(const Answer& answer) noexcept {
        if (rays_.IsEmpty()) {
            return ErrorCode::None;
        }

        if (!distances_.TryResize(rays_.Size())) {
            return ErrorCode::OutOfMemory;
        }

        auto traced = context_->Backend().TraceOccluders(
            rays_.View(), Span<float>(distances_.Data(), distances_.Size()), context_->Cancel());
        if (!traced) {
            return traced.Error();
        }

        for (usize index = 0; index < tags_.Size(); ++index) {
            answer(tags_[index], distances_[index]);
        }

        rays_.Clear();
        tags_.Clear();
        return ErrorCode::None;
    }

private:
    const BakeShadowContext* context_;
    Array<BakeRay> rays_;
    Array<Tag> tags_;
    Array<float> distances_;
};

} // namespace rocks::ignis
