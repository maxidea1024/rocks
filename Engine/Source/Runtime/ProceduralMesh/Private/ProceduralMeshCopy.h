#pragma once

#include <Collision/CollisionProfileTable.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {
class PrimitiveComponent;
}

namespace rocks::detail {

// 컴포넌트의 충돌 설정(profile 이름과 실효 값) 사본이다. 두 컴포넌트를 함께 빌릴 수 없으므로 값을
// 옮긴다.
class CollisionCopy {
public:
    explicit CollisionCopy(Allocator& allocator) noexcept : profile_(allocator) {
    }

    // 오류: 충돌 값의 해석 실패(PrimitiveComponent::ResolveOwnCollision), 할당 실패.
    Result<void> Read(const PrimitiveComponent& from) noexcept;
    // profile 이름을 먼저 쓰고, 실효 값이 다르면 다른 칸만 고친다. 오류: PrimitiveComponent의 충돌
    // setter와 같다.
    Result<void> Write(PrimitiveComponent& to) const noexcept;

private:
    String profile_;
    ResolvedCollision values_;
};

} // namespace rocks::detail
