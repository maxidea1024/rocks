#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <PoseRetarget/RetargetOverride.h>

namespace rocks {

class ObjectRegistry;

// 프로필의 값을 써 넣을 step 정의의 사본이다(Docs/Design/PoseRetarget 5.2절 RTD21). 공개하지 않는
// 객체라 에셋에 보이지 않고, 이 객체와 함께 사라진다. 있는 동안 Registry는 Collect를 하지 않는다.
class RetargetStepCopy {
public:
    // 값을 쓰지 못한 까닭이다.
    enum class Problem : uint8 {
        None,
        // settings.chains에 그 사슬의 줄이 없다.
        UnknownChain,
        // 정의에 없는 칸이다.
        UnknownField,
        // 바꿀 수 없는 칸이다.
        LockedField,
        // 그 칸의 값으로 읽지 못하거나, 구조체의 검증 hook이 거절했다.
        InvalidValue,
    };

    RetargetStepCopy(ObjectRegistry& assets, const ObjectAccessContext& access,
                     Allocator& allocator) noexcept
        : transaction_(assets, access), allocator_(allocator) {
    }

    // asset 안에 step의 사본을 만든다. 한 번만 부른다. 참조는 같은 객체를 가리킨다. 오류: step을
    // 읽지 못함, step이 지운 객체를 가리킴, OutOfMemory.
    Result<void> Make(ObjectHandle asset, ObjectHandle step) noexcept;

    // 오류: OutOfMemory 같은 이어 갈 수 없는 실패. 그 뒤에는 사본을 쓰지 않는다.
    Result<Problem> Apply(const RetargetOverride& change) noexcept;

    template <class T>
    Result<T*> Get() noexcept {
        return transaction_.Get<T>(copy_);
    }

private:
    Result<Problem> Write(StringView path, StringView value) noexcept;
    // chain의 줄의 번호다. 없으면 IndexNone이다.
    Result<usize> FindRow(Name chain) noexcept;

    ConstructionContext transaction_;
    Allocator& allocator_;
    TypeLease type_;
    ObjectHandle copy_;
};

} // namespace rocks
