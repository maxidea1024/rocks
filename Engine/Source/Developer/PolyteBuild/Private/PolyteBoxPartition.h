#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>

// 상자들을 가까운 것끼리 묶음으로 가른다(Docs/Design/Polyte 10.3.6절, 10.3.7절). brick을 cluster로,
// voxel cluster를 묶음으로 나눌 때 함께 쓴다.
namespace rocks::polyte_build {

struct PartitionBox {
    Vec3 min{};
    Vec3 max{};
    // 묶음마다 합이 maxWeight를 넘지 않아야 하는 값이다(brick이면 voxel 수).
    uint32 weight = 0;
};

struct BoxPartitionLimits {
    // 묶음 하나의 원소 수다. 원소가 모두 minItems보다 적으면 그대로 한 묶음이다. maxItems는
    // minItems의 두 배보다 작지 않아야 한다.
    uint32 minItems = 1;
    uint32 maxItems = 1;
    uint32 maxWeight = NumericLimits<uint32>::Max();
    // 묶음 하나의 무게 합의 하한이다. 원소 하나의 무게가 maxWeight의 절반을 넘지 않고 이 값이 그
    // 4분의 1을 넘지 않으면 늘 지킬 수 있다.
    uint32 minWeight = 0;
    // 묶음 수의 상한이다.
    uint32 maxParts = NumericLimits<uint32>::Max();
};

struct BoxPartition {
    explicit BoxPartition(Allocator& allocator) noexcept : items(allocator), starts(allocator) {
    }

    uint32 PartCount() const noexcept {
        return starts.IsEmpty() ? 0 : static_cast<uint32>(starts.Size() - 1);
    }

    // 묶음 하나의 원소 번호다. 작은 번호부터다.
    Span<const uint32> Part(uint32 part) const noexcept {
        return items.View().Slice(starts[part], starts[usize{part} + 1] - starts[part]);
    }

    Array<uint32> items;
    // 묶음마다 items 안 시작 자리다(묶음 수 + 1개).
    Array<uint32> starts;
};

// 넓이 휴리스틱(SAH)으로 둘로 가르기를 되풀이한다. 같은 입력이면 결과가 같다. 한도를 지키며 가를 수
// 없으면 거짓이고 out의 내용은 쓸 수 없다. 원소가 없으면 빈 결과로 참이다. 임시 메모리는 out의
// 할당기에서 받는다. 오류: 할당 실패.
//
// 사용 예:
//   BoxPartitionLimits limits;
//   limits.maxItems = 128;
//   BoxPartition parts(allocator);
//   auto split = PartitionBoxes(boxes.View(), limits, parts);
//   if (split && split.Value()) { UseParts(parts); }
ROCKS_POLYTEBUILD_API Result<bool> PartitionBoxes(Span<const PartitionBox> boxes,
                                                  const BoxPartitionLimits& limits,
                                                  BoxPartition& out) noexcept;

} // namespace rocks::polyte_build
