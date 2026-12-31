#pragma once

#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <World/Component.h>

namespace rocks::world_fixture {

// 두 멤버를 함께 보는 검증 hook(low ≤ high)이 있는 struct와 그것을 담은 Component다
// (Docs/Design/ReflectionExtensions.ko.md 28.6절 B9n6 — 멤버를 하나씩 쓰면 올바른 새 값도 중간에
// 거부되는 경우의 prefab 시험).
ROCKS_STRUCT()
struct PrefabRange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() int32 low = 0;
    ROCKS_PROPERTY() int32 high = 0;

    static Result<void> Validate(const PrefabRange& value) noexcept {
        return value.low <= value.high ? Result<void>::Success()
                                       : Result<void>::Failure(ErrorCode::InvalidArgument);
    }
};

ROCKS_CLASS()
class PrefabRangeComponent final : public Component {
    ROCKS_GENERATED_BODY()

public:
    using Component::Component;

    ROCKS_PROPERTY(Notify) PrefabRange range;
};

} // namespace rocks::world_fixture
