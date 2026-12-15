#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>

namespace rocks::input {

class ActionNameDictionaryBuilder;

// 액션 이름 사전의 번호다(Docs/Design/InputActions 8.4절). 0은 없음이고, 이름 byte 순으로 1부터
// 붙는다(같은 원천이면 같은 번호).
using ActionNameIndex = uint32;

// 없는 액션 이름 번호다.
inline constexpr ActionNameIndex NoActionName = 0;

// 스크립트가 액션을 가리키는 이름(`Gameplay.Jump`)과 액션 실효 id(2.8절)의 사전이다
// (Docs/Design/InputActions 8절, IA10). ActionNameDictionaryBuilder::TryBuild가 채우고 그 뒤에는
// 바뀌지 않는다. 읽기 전용이라 여러 스레드가 잠금 없이 함께 읽는다. 평가·바인딩은 실효 id를 그대로
// 쓴다 — 사전은 이름 해석만 한다.
//
// 사용 예:
//   const ActionNameIndex jump = dictionary.Find("Gameplay.Jump");
//   if (jump != NoActionName) {
//       bindings.BindAction(dictionary.IdOf(jump), ActionEvent::Triggered, onJump);
//   }
//
// 계약: Name·IdOf의 번호는 Contains여야 한다(범위 밖은 Fatal — 다른 사전의 번호를 섞은 계약
// 위반).
class ROCKS_INPUTACTIONS_API ActionNameDictionary {
public:
    // 빈 사전을 만든다(액션 0개). 저장소는 allocator에서 얻는다.
    explicit ActionNameDictionary(Allocator& allocator) noexcept;
    ActionNameDictionary(ActionNameDictionary&&) noexcept = default;
    ActionNameDictionary& operator=(ActionNameDictionary&&) noexcept = default;
    ActionNameDictionary(const ActionNameDictionary&) = delete;
    ActionNameDictionary& operator=(const ActionNameDictionary&) = delete;
    ~ActionNameDictionary() = default;

    // 액션 수다. 번호는 1..Count()다.
    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

    // index가 이 사전의 번호(1..Count())인지다.
    bool Contains(ActionNameIndex index) const noexcept {
        return index != NoActionName && index <= entries_.Size();
    }

    // 이름의 번호다. 없으면 NoActionName이다(대소문자를 가린다).
    ActionNameIndex Find(StringView name) const noexcept;

    // 실효 id의 번호다. 없거나 빈 Guid면 NoActionName이다.
    ActionNameIndex FindById(const Guid& id) const noexcept;

    // 액션 이름이다(사전이 살아 있는 동안 유효). index는 Contains여야 한다.
    StringView Name(ActionNameIndex index) const noexcept;

    // 액션 실효 id다. index는 Contains여야 한다.
    Guid IdOf(ActionNameIndex index) const noexcept;

private:
    friend class ActionNameDictionaryBuilder;

    struct Entry {
        uint32 nameOffset = 0;
        uint32 nameBytes = 0;
        Guid id;
    };

    const Entry& EntryAt(ActionNameIndex index) const noexcept;
    StringView NameOf(const Entry& entry) const noexcept;

    Array<Entry> entries_;      // 이름 순
    Array<uint32> entriesById_; // entries_ 위치, 실효 id 순
    String text_;               // 이름 글자
};

} // namespace rocks::input

// GameInstance 창이 이 키로 사전을 World 쪽에 내놓는다(Docs/Design/ScriptRuntime/34-EI6e.ko.md e-D3
// — ScriptInput 창 사전 방식이 찾는다). 모듈 사이에 같은 키를 export한다(World/Subsystem.h
// SubsystemKeyOf).
ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::input::ActionNameDictionary, ROCKS_INPUTACTIONS_API)
