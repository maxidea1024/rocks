#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <PlantGraphTools/Distribution/PlantPalette.h>
#include <PlantGraphTools/Graph/PlantBodyLayer.h>
#include <PlantGraphTools/Graph/PlantDistributionLayer.h>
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

struct PlantGraftPalette;

class ROCKS_PLANTGRAPHTOOLS_API PlantValue {
public:
    // 빈 값이다.
    PlantValue() noexcept = default;

    // 오류: 할당 실패.
    static Result<PlantValue> FromSeeds(Allocator& allocator, PlantSeeds&& seeds) noexcept;

    // 오류: 규칙을 어긴 뼈대면 InvalidArgument와 fault, 할당 실패(fault는 None).
    static Result<PlantValue> FromSkeleton(Allocator& allocator, PlantSkeleton&& skeleton,
                                           PlantSkeletonFault& fault) noexcept;

    // 오류: 뼈대가 규칙을 어겼으면 InvalidArgument와 fault, 할당 실패(fault는 None).
    static Result<PlantValue> FromBody(Allocator& allocator, PlantBody&& body,
                                       PlantSkeletonFault& fault) noexcept;

    // 오류: 할당 실패.
    static Result<PlantValue> FromPalette(Allocator& allocator, PlantPalette&& palette) noexcept;

    // 오류: 할당 실패.
    static Result<PlantValue> FromGraftPalette(Allocator& allocator,
                                               PlantGraftPalette&& palette) noexcept;

    // 이 값의 나무에 foliage를 단 값이다. 나무는 나눠 쓰고, 앞의 잎은 바꾼다. Is(Mesh)일 때만
    // 부른다. 오류: 할당 실패.
    Result<PlantValue> WithFoliage(Allocator& allocator, PlantFoliage&& foliage) const noexcept;

    // 이 값의 나무에 bones를 단 값이다. 나무와 잎은 나눠 쓰고, 앞의 본은 바꾼다. bones는 이 나무로
    // 만든 것이다. Is(Mesh)일 때만 부른다. 오류: 할당 실패.
    Result<PlantValue> WithBones(Allocator& allocator, PlantBones&& bones) const noexcept;

    // layer는 비지 않았다.
    static PlantValue FromLayer(SharedPtr<const PlantGrowthLayer> layer) noexcept;
    static PlantValue FromLayer(SharedPtr<const PlantBodyLayer> layer) noexcept;
    static PlantValue FromLayer(SharedPtr<const PlantDistributionLayer> layer) noexcept;

    bool IsEmpty() const noexcept {
        return !seeds_ && !grown_ && !built_ && !palette_ && !grafts_ && !layer_ && !bodyLayer_ &&
               !distributionLayer_;
    }

    // 값이 그 핀 형식인지다. 빈 값은 어느 형식도 아니다.
    bool Is(PlantPinType type) const noexcept {
        switch (type) {
        case PlantPinType::Seeds:
            return static_cast<bool>(seeds_);
        case PlantPinType::Skeleton:
            return static_cast<bool>(grown_);
        case PlantPinType::Mesh:
            return static_cast<bool>(built_);
        case PlantPinType::FoliagePalette:
            return static_cast<bool>(palette_);
        case PlantPinType::GraftPalette:
            return static_cast<bool>(grafts_);
        default:
            return (layer_ && layer_->Type() == type) ||
                   (bodyLayer_ && bodyLayer_->Type() == type) ||
                   (distributionLayer_ && distributionLayer_->Type() == type);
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

    // 아래 둘은 Is(Mesh)일 때만 부른다. BodyTree는 Body().skeleton의 관계다.
    const PlantBody& Body() const noexcept {
        return built_->body;
    }

    const PlantSkeletonTree& BodyTree() const noexcept {
        return built_->tree;
    }

    // 나무에 놓은 잎이다. 없으면 null이다. 이 값이 사는 동안 유효하다.
    const PlantFoliage* Foliage() const noexcept {
        return foliage_ ? &*foliage_ : nullptr;
    }

    // 나무의 본이다. 정하지 않았으면 null이다. 이 값이 사는 동안 유효하다.
    const PlantBones* Bones() const noexcept {
        return bones_ ? &*bones_ : nullptr;
    }

    // Is(FoliagePalette)일 때만 부른다.
    const PlantPalette& Palette() const noexcept {
        return *palette_;
    }

    // Is(GraftPalette)일 때만 부른다.
    const PlantGraftPalette& GraftPalette() const noexcept {
        return *grafts_;
    }

    // Is(Grower의 설정 묶음)일 때만 부른다.
    const PlantGrowthLayer& Layer() const noexcept {
        return *layer_;
    }

    // Is(Mesh Builder의 설정 묶음)일 때만 부른다.
    const PlantBodyLayer& BodyLayer() const noexcept {
        return *bodyLayer_;
    }

    // Is(분포 설정 묶음)일 때만 부른다.
    const PlantDistributionLayer& DistributionLayer() const noexcept {
        return *distributionLayer_;
    }

    // 내용이 차지한 바이트다. 다른 값과 나눠 쓰는 것도 센다.
    usize ByteSize() const noexcept;

private:
    struct Grown {
        explicit Grown(Allocator& allocator, PlantSkeleton&& source) noexcept
            : skeleton(Move(source)), tree(allocator) {
        }

        PlantSkeleton skeleton;
        PlantSkeletonTree tree;
    };

    struct Built {
        explicit Built(Allocator& allocator, PlantBody&& source) noexcept
            : body(Move(source)), tree(allocator) {
        }

        PlantBody body;
        PlantSkeletonTree tree;
    };

    SharedPtr<const PlantSeeds> seeds_;
    SharedPtr<const Grown> grown_;
    SharedPtr<const Built> built_;
    SharedPtr<const PlantFoliage> foliage_;
    SharedPtr<const PlantBones> bones_;
    SharedPtr<const PlantPalette> palette_;
    SharedPtr<const PlantGraftPalette> grafts_;
    SharedPtr<const PlantGrowthLayer> layer_;
    SharedPtr<const PlantBodyLayer> bodyLayer_;
    SharedPtr<const PlantDistributionLayer> distributionLayer_;
};

} // namespace rocks::plant
