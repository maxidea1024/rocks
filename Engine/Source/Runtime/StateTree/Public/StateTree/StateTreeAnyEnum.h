#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Meta/GeneratedType.h>

namespace rocks {

// 등록된 enum 하나의 값이다(UE FStateTreeAnyEnum — Docs/Design/StateTree 11.8절). enum 형식을
// 모르는 노드가 값을 견주거나 점수를 줄 때 쓴다. 둘이 모두 같아야 같은 값이다.
//
// enum 멤버를 이 형식의 입력에 묶을 수 있다. 대상의 enumType이 그 enum이어야 한다(아니면 컴파일
// Error).
//
// 사용 예(노드의 instance data):
//   ROCKS_PROPERTY(Edit, Category = "Input", BindInput) StateTreeAnyEnum mood;
//
// 사용 예(C++에서 채우기 — Mood의 생성 헤더를 포함한 곳):
//   const StateTreeAnyEnum angry = StateTreeAnyEnum::Of(Mood::Angry);
ROCKS_STRUCT(Atomic)
struct StateTreeAnyEnum {
    ROCKS_GENERATED_BODY()

    // 어느 enum인지다(타입 id). 비면 정하지 않았다.
    ROCKS_PROPERTY(Edit, Category = "Enum") Guid enumType;
    // 열거자 값이다. underlying이 uint64면 그 bit를 그대로 담는다.
    ROCKS_PROPERTY(Edit, Category = "Enum") int64 value = 0;

    template <class Enum>
    static StateTreeAnyEnum Of(Enum value) noexcept {
        StateTreeAnyEnum any;
        any.enumType = GeneratedType<Enum>::Id();
        any.value = static_cast<int64>(value);
        return any;
    }

    friend constexpr bool operator==(const StateTreeAnyEnum&,
                                     const StateTreeAnyEnum&) noexcept = default;
};

} // namespace rocks
