#pragma once

#include "DebuggerKeys.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <GameplayDebugger/GameplayDebuggerCategoryType.h>
#include <Input/InputState.h>

namespace rocks::detail {

enum class DebuggerRequestKind : uint8 {
    // 켜고 끈다. 켜면 보고 있는 Pawn을 고른다.
    Toggle,
    // 켜고 끈다. 켜면 자기 Pawn을 고른다.
    ToggleOwn,
    // 보고 있는 Pawn을 고른다. 누르고 있는 동안 매 프레임 온다.
    SelectViewed,
    // 자기 Pawn을 고른다.
    SelectOwn,
    NextRow,
    PreviousRow,
    // 자유 카메라를 켜고 끈다.
    ToggleCamera,
    // 게임 UI를 숨기고 보인다.
    ToggleGameUi,
    // 지금 줄의 index번째 항목을 켜고 끈다.
    Slot,
    // index번째 DebuggerKeyBinding의 키를 눌렀다.
    CategoryKey
};

struct DebuggerRequest {
    DebuggerRequestKind kind = DebuggerRequestKind::Toggle;
    usize index = 0;
};

// 항목이 받는 키 하나다.
struct DebuggerKeyBinding {
    GameplayDebuggerKey key;
    // 항목의 번호와, 그 항목의 설명에서 이 키의 번호다.
    usize category = 0;
    usize keyIndex = 0;
    // 항목이 켜져 있다.
    bool isEnabled = false;
};

// 플레이어 하나의 입력을 디버거의 요청으로 바꾼다(Docs/Design/GameplayDebugger 3.4절). 누름을 받은
// 키는 뗄 때까지 게임에 숨긴다. 디버거를 켜기 전에 게임이 누름을 받은 키는 게임 것이다.
//
// 사용 예:
//   keys.Read(input, now, holdSeconds, isActive, bindings);
//   for (const DebuggerRequest& request : keys.Requests()) { ... }
//   keys.ClearRequests();
class ROCKS_GAMEPLAYDEBUGGER_API DebuggerInput {
public:
    explicit DebuggerInput(Allocator& allocator) noexcept;

    void SetKeys(const DebuggerKeys& keys) noexcept {
        keys_ = keys;
    }

    // 한 프레임의 입력을 읽고 받은 키를 input에서 숨긴다. now는 실제 시간(초)이다. 켜는 키를
    // holdSeconds 이상 누르고 있으면 고르기다. isActive가 거짓이면 켜는 키만 받는다.
    void Read(input::InputState& input, double now, double holdSeconds, bool isActive,
              Span<const DebuggerKeyBinding> bindings) noexcept;

    // ClearRequests 뒤에 받은 요청이다. 받은 차례다.
    Span<const DebuggerRequest> Requests() const noexcept {
        return requests_.View();
    }

    void ClearRequests() noexcept {
        requests_.Clear();
    }

private:
    void ReadActivation(const input::InputState& input, double now, double holdSeconds) noexcept;
    void ReadRest(const input::InputState& input, Span<const DebuggerKeyBinding> bindings) noexcept;
    // 이번 프레임에 눌렸고 아직 받지 않은 키면 받는다. 받았으면 참이다.
    bool Take(const input::InputState& input, input::Key key) noexcept;
    void Push(DebuggerRequestKind kind, usize index = 0) noexcept;

    DebuggerKeys keys_;
    Array<DebuggerRequest> requests_;
    // 누름을 받아 뗄 때까지 숨기는 키다.
    Array<input::Key> taken_;
    // 켜는 키를 누르고 있다.
    bool holding_ = false;
    // 그 누름이 고르기가 됐다.
    bool selecting_ = false;
    double pressedAt_ = 0.0;
};

} // namespace rocks::detail
