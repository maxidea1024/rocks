#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// 재임포트 기록에 보존되는 대상 Skeleton의 에셋 ID와 테이크 이름이다. 이름이 비면 테이크가 하나여야
// 한다.
ROCKS_STRUCT()
struct FbxAnimationOptions {
    ROCKS_GENERATED_BODY()

    explicit FbxAnimationOptions(Allocator& allocator) noexcept : take(allocator) {
    }

    ROCKS_PROPERTY() AssetId targetSkeleton;
    ROCKS_PROPERTY() String take;
};

} // namespace rocks
