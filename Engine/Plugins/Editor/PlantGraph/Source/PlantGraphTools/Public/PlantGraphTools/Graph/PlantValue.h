#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <PlantGraphTools/Graph/PlantGrowthLayer.h>
#include <PlantGraphTools/Graph/PlantPinType.h>
#include <PlantGraphTools/Seeds/PlantSeeds.h>
#include <PlantGraphTools/Skeleton/PlantSkeleton.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonFault.h>
#include <PlantGraphTools/Skeleton/PlantSkeletonTree.h>

// 식물 그래프의 노드가 낸 값이다(Docs/Design/Foliage 15.5절). 바뀌지 않으며 복사하면 내용을 나눠
// 쓴다.
//
// 뼈대는 규칙 검사를 지난 것만 값이 되고, 검사하며 만든 관계를 함께 지닌다. 그래서 받는 노드는 다시
// 검사하지 않는다.
//
// 사용 예:
//   PlantSkeletonFault fault = PlantSkeletonFault::None;
//   auto value = PlantValue::FromSkeleton(allocator, Move(skeleton), fault);
//   if (!value) { ... }
//   Use(value.Value().Skeleton(), value.Value().Tree());
//
// 스레드: 여러 스레드가 함께 읽을 수 있다. 수명: allocator는 마지막 복사본보다 오래 산다.
namespace rocks::plant {

class ROCKS_PLANTGRAPHTOOLS_API PlantValue {
public:
    // 빈 값이다.
    PlantValue() noexcept = default;

    // 오류: 할당 실패.
    static Result<PlantValue> FromSeeds(Allocator& allocator, PlantSeeds&& seeds) noexcept;

    // 오류: 규칙을 어긴 뼈대면 InvalidArgument와 fault, 할당 실패(fault는 None).
    static Result<PlantValue> FromSkeleton(Allocator& allocator, PlantSkeleton&& skeleton,
                                           PlantSkeletonFault& fault) noexcept;

    // layer는 비지 않았다.
    static PlantValue FromLayer(SharedPtr<const PlantGrowthLayer> layer) noexcept;

    bool IsEmpty() const noexcept {
        return !seeds_ && !grown_ && !layer_;
    }

    // 값이 그 핀 형식인지다. 빈 값은 어느 형식도 아니다.
    bool Is(PlantPinType type) const noexcept {
        switch (type) {
        case PlantPinType::Seeds:
            return static_cast<bool>(seeds_);
        case PlantPinType::Skeleton:
            return static_cast<bool>(grown_);
        default:
            return layer_ && layer_->Type() == type;
        }
    }

    // Is(Seeds)일 때만 부른다.
    const PlantSeeds& Seeds() const noexcept {
        return *seeds_;
    }

    // 아래 둘은 Is(Skeleton)일 때만 부른다.
    const PlantSkeleton& Skeleton() const noexcept {
        return grown_->skeleton;
    }

    const PlantSkeletonTree& Tree() const noexcept {
        return grown_->tree;
    }

    // Is(설정 묶음)일 때만 부른다.
    const PlantGrowthLayer& Layer() const noexcept {
        return *layer_;
    }

    // 내용이 차지한 바이트다.
    usize ByteSize() const noexcept;

private:
    struct Grown {
        explicit Grown(Allocator& allocator, PlantSkeleton&& source) noexcept
            : skeleton(Move(source)), tree(allocator) {
        }

        PlantSkeleton skeleton;
        PlantSkeletonTree tree;
    };

    SharedPtr<const PlantSeeds> seeds_;
    SharedPtr<const Grown> grown_;
    SharedPtr<const PlantGrowthLayer> layer_;
};

} // namespace rocks::plant
