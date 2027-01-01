// 패널의 명령을 undo 하나로 하는 순서(Docs/Design/Terrain 8.10.4절, 8.11.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainEditRunner.h"
#include "TerrainEditText.h"
#include "TerrainLayerBlock.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

namespace rocks {

TerrainEditRunner::TerrainEditRunner(TerrainToolTarget& target, const Messages& messages,
                                     Calls&& calls) noexcept
    : target_(target), messages_(messages), calls_(Move(calls)) {
}

bool TerrainEditRunner::Begin() noexcept {
    notice_ = {};
    if (const TerrainEditBlock block = calls_.begin.Execute(); block != TerrainEditBlock::None) {
        return End(Refuse(TerrainEditBlockText(block)));
    }

    // 무엇을 만들기 전에 본다. 그러지 않으면 넣지 못한 것이 남는다.
    if (target_.History().IsOpen()) {
        return End(Refuse(messages_.busy()));
    }

    if (const TerrainEditBlock owner = TerrainOwnerBlock(target_);
        owner != TerrainEditBlock::None) {
        return End(Refuse(TerrainEditBlockText(owner)));
    }

    return true;
}

bool TerrainEditRunner::End(bool changed) noexcept {
    calls_.end.Execute();
    return changed;
}

bool TerrainEditRunner::Run(StringView title, const TerrainToolTransaction::Edit& edit) noexcept {
    TerrainToolTransaction transaction(target_, title);
    if (auto done = transaction.Run(edit); !done) {
        transaction.Cancel();
        return Fail(title, done.Error());
    }

    transaction.Close();
    return true;
}

bool TerrainEditRunner::Refuse(Text&& message) noexcept {
    Note(ui::NoticeKind::Warning, Move(message));
    return false;
}

bool TerrainEditRunner::Fail(StringView what, ErrorCode error, Text&& message) noexcept {
    Log::Error(LogTerrainEditor, "\"{Title}\" failed and changed nothing: {Error}", what,
               ErrorCodeName(error));
    Note(ui::NoticeKind::Error, message.IsEmpty() ? messages_.failed() : Move(message));
    return false;
}

void TerrainEditRunner::Note(ui::NoticeKind kind, Text&& message) noexcept {
    notice_ = TerrainEditNotice{.kind = kind, .message = Move(message)};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
