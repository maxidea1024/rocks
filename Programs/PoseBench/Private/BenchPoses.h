#pragma once

#include "BenchBody.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>

namespace rocks::pose_bench {

// 몸을 조금씩 움직인 pose 여러 개다. 같은 pose만 풀면 캐시와 분기 예측이 실제보다 잘 맞으므로 돌려
// 가며 쓴다.
class BenchPoses {
public:
    static constexpr uint32 PoseCount = 16;

    explicit BenchPoses(Allocator& allocator) noexcept : local_(allocator), component_(allocator) {
    }

    // 실패는 메모리가 없을 때뿐이다.
    bool Fill(const BenchBody& body, RandomStream& random) noexcept;

    // 부모 기준 변환이다. pose는 PoseCount로 나눈 나머지를 쓴다.
    Span<const Transform3f> Local(uint32 pose) const noexcept {
        return Slice(local_, pose);
    }

    Span<const Transform3f> Component(uint32 pose) const noexcept {
        return Slice(component_, pose);
    }

private:
    static Span<const Transform3f> Slice(const Array<Transform3f>& all, uint32 pose) noexcept {
        return all.View().Slice((pose % PoseCount) * BenchBody::BoneCount, BenchBody::BoneCount);
    }

    Array<Transform3f> local_;
    Array<Transform3f> component_;
};

} // namespace rocks::pose_bench
