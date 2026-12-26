#pragma once

#include <Base/TypeTraits.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <GameplayDebugger/GameplayDebuggerCategory.h>
#include <Input/InputEvent.h>

namespace rocks {

// 숫자 키 자리를 정하지 않은 항목이다. 빈 자리를 받는다.
inline constexpr int32 GameplayDebuggerAnySlot = -1;
// 정할 수 있는 자리의 수다(열 자리씩 열 줄).
inline constexpr int32 GameplayDebuggerMaxSlots = 100;

// 항목이 받는 키다. shift, control, alt가 다르면 다른 키다.
struct GameplayDebuggerKey {
    input::Key key = input::Key::None;
    bool shift = false;
    bool control = false;
    bool alt = false;
    // 하는 일이다. 콘솔 명령 game.debugger.list가 보인다. 영어 정적 문자열이다.
    StringView help;
};

// 항목 하나의 설명이다(Docs/Design/GameplayDebugger 1.3절). name과 keys는 정적 수명이어야 한다.
struct GameplayDebuggerCategoryType {
    // 화면, 명령, 사용자 설정에 쓰는 이름이다. 영어 글자, 숫자, 밑줄이다.
    StringView name;
    Result<UniquePtr<GameplayDebuggerCategory>> (*create)(Allocator&) noexcept = nullptr;
    // 숫자 키 자리다. 0부터이고 열을 넘으면 다음 줄이다. 다른 항목이 먼저 쓴 자리면 빈 자리를 준다.
    int32 slot = GameplayDebuggerAnySlot;
    // 디버거를 처음 켤 때 켜져 있다. 사용자가 바꾼 상태가 이보다 먼저다.
    bool enabledByDefault = true;
    // 대상이 있을 때만 모으고 보인다.
    bool needsTarget = true;
    // 이름 줄을 보인다.
    bool showsName = true;
    // 다시 모으는 간격이다(실제 시간). 0이면 매 프레임이다.
    uint32 intervalMilliseconds = 0;
    Span<const GameplayDebuggerKey> keys;
};

// Category를 만드는 설명이다. Category는 기본 생성자나 Allocator&를 받는 생성자를 가진다.
//
// 사용 예:
//   GameplayDebuggerCategoryType type = MakeGameplayDebuggerCategoryType<HealthCategory>("Health");
//   type.slot = 5;
template <class Category>
GameplayDebuggerCategoryType MakeGameplayDebuggerCategoryType(StringView name) noexcept {
    static_assert(IsBaseOfV<GameplayDebuggerCategory, Category>);
    using Made = Result<UniquePtr<GameplayDebuggerCategory>>;
    GameplayDebuggerCategoryType type;
    type.name = name;
    type.create = [](Allocator& allocator) noexcept -> Made {
        auto made = [&]() noexcept {
            if constexpr (requires { Category(allocator); }) {
                return UniquePtr<Category>::TryMake(allocator, allocator);
            } else {
                return UniquePtr<Category>::TryMake(allocator);
            }
        }();
        return made ? Made::Success(UniquePtr<GameplayDebuggerCategory>(Move(made.Value())))
                    : Made::Failure(made.Error());
    };
    return type;
}

} // namespace rocks
