#pragma once

#include <Core/Delegate.h>
#include <Core/Move.h>

namespace rocks::ui {

struct KeyChord;

} // namespace rocks::ui

namespace rocks::editor {

// 레벨 선택을 다루는 패널이 받지 않은 키를 지금 레벨 viewport에 보내는 길이다(Docs/Design/
// RocksStrata 37장 37.17절 STD276·47.6.1절 12): Inspector의 컴포넌트 트리는 LevelEditor 모듈을
// 모르므로 이 셸 객체로 보낸다. viewport가 받을 명령은 받는 쪽이 고른다(Frame Selected·변환 모드
// 등). 셸 수명 동안 살고 UI 스레드 전용이다.
//
// 사용 예:
//   context.levelKeys->SetReceiver(LevelViewportKeys::Receiver::CreateLambda(...)); // LevelEditor
//   if (levelKeys->Process(key.chord, key.input.repeat)) { return KeyReply::Handled(); }
class LevelViewportKeys final {
public:
    // 키와 반복 여부를 받아 처리했으면 참이다.
    using Receiver = Delegate<bool(const ui::KeyChord&, bool)>;

    LevelViewportKeys() noexcept = default;
    LevelViewportKeys(const LevelViewportKeys&) = delete;
    LevelViewportKeys& operator=(const LevelViewportKeys&) = delete;

    // 받는 쪽을 바꾼다(빈 delegate면 뗀다). 받는 쪽은 자기가 사라지기 전에 뗀다.
    void SetReceiver(Receiver&& receiver) noexcept {
        receiver_ = Move(receiver);
    }

    // 받는 쪽이 없거나 받지 않았으면 거짓이다.
    bool Process(const ui::KeyChord& chord, bool repeat) const noexcept {
        return receiver_.IsBound() && receiver_.Execute(chord, repeat);
    }

private:
    Receiver receiver_;
};

} // namespace rocks::editor
