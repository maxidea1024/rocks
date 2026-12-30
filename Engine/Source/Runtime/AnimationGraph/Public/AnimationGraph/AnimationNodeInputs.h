#pragma once

#include <Base/Types.h>
#include <Core/TypeKey.h>

namespace rocks {

// 컴포넌트가 노드에 주는 값의 목록이다(AnimationGraphEvaluation::inputs —
// Docs/Design/AnimationGraph 22.2절). 타입마다 하나다. 그래프는 값의 타입을 모르고 전하기만 한다.
// 할당하지 않는다.
//
// 포인터는 Evaluate 한 번 동안만 유효하다. 노드는 담아 두지 않는다. 다른 모듈이 읽는 타입에는
// ROCKS_DECLARE_NATIVE_TYPE_KEY가 있어야 한다.
//
//   inputs.Add(ikGoals);                                               // 컴포넌트
//   const IkGoalInput* goals = context.Options().inputs.Find<IkGoalInput>();   // 노드
//   if (goals != nullptr) { ... }                                      // 없는 것은 오류가 아니다
class AnimationNodeInputs {
public:
    static constexpr uint32 MaxInputs = 8;

    // 이미 같은 타입이 있거나 자리가 없으면 거짓이고 목록은 그대로다.
    template <class T>
    bool Add(const T& value) noexcept {
        const void* const key = TypeKeyOf<T>();
        if (count_ == MaxInputs || FindValue(key) != nullptr) {
            return false;
        }

        entries_[count_++] = Entry{key, &value};
        return true;
    }

    // 임시 객체는 평가하기 전에 사라진다.
    template <class T>
    bool Add(const T&& value) noexcept = delete;

    // 없으면 nullptr이다.
    template <class T>
    const T* Find() const noexcept {
        return static_cast<const T*>(FindValue(TypeKeyOf<T>()));
    }

    uint32 Count() const noexcept {
        return count_;
    }

private:
    struct Entry {
        const void* key = nullptr;
        const void* value = nullptr;
    };

    const void* FindValue(const void* key) const noexcept {
        for (uint32 index = 0; index < count_; ++index) {
            if (entries_[index].key == key) {
                return entries_[index].value;
            }
        }

        return nullptr;
    }

    Entry entries_[MaxInputs];
    uint32 count_ = 0;
};

} // namespace rocks
