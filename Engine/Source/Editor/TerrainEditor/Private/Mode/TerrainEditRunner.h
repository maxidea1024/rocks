#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTransaction.h"
#include "TerrainEditBlock.h"
#include "TerrainEditNotice.h"

#include <Core/Delegate.h>
#include <Core/Error.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiFramework/Controls/NoticeKind.h>

namespace rocks {

class TerrainToolTarget;

// 패널의 명령 하나를 레벨 undo 하나로 한다. 칠 layer 목록과 edit layer 목록의 명령이 함께 쓴다
// (Docs/Design/Terrain 8.10.4절, 8.11.2절).
//
// 순서는 Begin, Run, End다. 실패하면 Run이 모두 되돌린다. 하지 못한 까닭은 Notice에 남고, 다음
// 명령의 Begin이 지운다.
//
// 사용 예:
//   if (!runner.Begin()) { return false; }
//   bool changed = false;
//   const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> { ... };
//   const bool done = runner.Run("Delete Layer", TerrainToolTransaction::Edit::CreateLambda(edit));
//   return runner.End(done && changed);
//
// 수명: target이 더 오래 산다. 게임 스레드 전용이다.
class TerrainEditRunner final {
public:
    // 명령을 시작하고 끝내는 쪽(편집 모드)이다.
    struct Calls {
        // 하던 누름을 끝낸다. 결과는 지금 편집할 수 없는 까닭이다. None이 아니면 명령은 그 까닭을
        // 알리고 아무 일도 하지 않는다.
        Delegate<TerrainEditBlock()> begin;
        // 명령이 끝났다. 화면을 다시 그린다.
        Delegate<void()> end;
    };

    // 목록마다 다른 글이다.
    struct Messages {
        // 바꾸지 못했다.
        Text (*failed)() noexcept = nullptr;
        // 다른 편집이 끝나지 않았다.
        Text (*busy)() noexcept = nullptr;
    };

    TerrainEditRunner(TerrainToolTarget& target, const Messages& messages, Calls&& calls) noexcept;

    TerrainEditRunner(const TerrainEditRunner&) = delete;
    TerrainEditRunner& operator=(const TerrainEditRunner&) = delete;

    // 명령 하나의 시작이다. 할 수 없으면 거짓이고 까닭이 Notice에 남는다. 거짓이면 End를 부르지
    // 않는다.
    bool Begin() noexcept;
    // 명령을 끝내고 changed를 그대로 돌려준다.
    bool End(bool changed) noexcept;
    // edit를 Transaction 하나로 한다. title은 undo 메뉴의 이름이고 부르는 동안만 쓴다. 실패하면
    // 되돌리고 알린다.
    bool Run(StringView title, const TerrainToolTransaction::Edit& edit) noexcept;

    // 할 수 없는 까닭을 남기고 거짓을 돌려준다.
    bool Refuse(Text&& message) noexcept;
    // 실패를 로그와 Notice에 남기고 거짓을 돌려준다. message가 비면 messages의 failed다.
    bool Fail(StringView what, ErrorCode error, Text&& message = {}) noexcept;
    void Note(ui::NoticeKind kind, Text&& message) noexcept;

    // 마지막 명령을 하지 못한 까닭이다. 명령은 됐지만 그것이 먼저 끝낸 편집(끌기)을 확정하지
    // 못했으면 그 까닭이다.
    const Optional<TerrainEditNotice>& Notice() const noexcept {
        return notice_;
    }
    void ForgetNotice() noexcept {
        notice_ = {};
    }

private:
    TerrainToolTarget& target_;
    Messages messages_;
    Calls calls_;
    Optional<TerrainEditNotice> notice_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
