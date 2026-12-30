#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/TypeLease.h>

namespace rocks {

// 형식 lease와 그 형식의 값 하나다(Docs/Design/StateTree 3.8절): template instance 기본값 표의
// 항목과 instance data 자리가 쓴다. InstancedStruct와 달리 묶음(PropertyBag)을 담는 struct도
// 받는다(매개변수 자리 StateTreeCompactParameters). 이동 전용이다. 소멸이 값을 소멸·반환하고
// lease를 놓는다.
//
// 사용 예:
//   auto copy = StateTreeInstanceValue::TryMakeCopy(Move(lease), source, allocator);
//   if (!copy) { return Result<void>::Failure(copy.Error()); }
//   int32* value = static_cast<int32*>(copy.Value().Data());
class ROCKS_STATETREE_API StateTreeInstanceValue {
public:
    StateTreeInstanceValue() noexcept = default;
    StateTreeInstanceValue(StateTreeInstanceValue&& other) noexcept;
    StateTreeInstanceValue& operator=(StateTreeInstanceValue&& other) noexcept;
    StateTreeInstanceValue(const StateTreeInstanceValue&) = delete;
    StateTreeInstanceValue& operator=(const StateTreeInstanceValue&) = delete;

    ~StateTreeInstanceValue() noexcept {
        Reset();
    }

    // type(struct)의 기본 값을 allocator로 만든다. 오류: 빈 lease·struct 아님 InvalidArgument,
    // 할당·생성 실패는 그 오류.
    static Result<StateTreeInstanceValue> TryMakeDefault(TypeLease type,
                                                         Allocator& allocator) noexcept;

    // type(struct) 값 source의 깊은 사본을 allocator로 만든다(RuntimeStructOps::copy). 오류: 빈
    // lease·struct 아님 InvalidArgument, 복사 op가 없는 형식 Unsupported, 할당·복사 실패는 그
    // 오류(실패하면 만든 것을 소멸한다).
    static Result<StateTreeInstanceValue> TryMakeCopy(TypeLease type, const void* source,
                                                      Allocator& allocator) noexcept;

    // 같은 형식의 깊은 사본이다(lease 복제 — 오류는 TryMakeCopy와 lease 복제의 것).
    Result<StateTreeInstanceValue> TryClone(Allocator& allocator) const noexcept;

    bool IsEmpty() const noexcept {
        return value_ == nullptr;
    }

    const TypeLease& Type() const noexcept {
        return type_;
    }

    void* Data() noexcept {
        return value_;
    }

    const void* Data() const noexcept {
        return value_;
    }

    // 값을 소멸·반환하고 lease를 놓는다.
    void Reset() noexcept;

private:
    TypeLease type_;
    void* value_ = nullptr;
    Allocator* allocator_ = nullptr;
};

} // namespace rocks
