#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <FoliageTools/Stroke/FoliageDirectSink.h>

namespace rocks {

namespace editor {

class TransactionHistory;

} // namespace editor

// 되돌리기에 기록하지 않고 식생을 고치는 sink다. 바뀐 칸의 패키지는 저장할 것으로 표시한다. 기록
// 없이 바뀐 땅에 식생을 맞출 때 쓴다(Docs/Design/Foliage 12.6절).
//
// 사용 예:
//   auto scope = history.BeginUnrecorded();
//   if (!scope) { return; }
//   FoliageUnrecordedSink sink(history);
//   auto edit = FoliageBaseEdit::Begin(world, sink);
//   edit.Value().KeepInCells(); // 앞선 기록이 식생을 찾을 수 있어야 한다
//   ...
//
// 수명: history를 빌린다. 스레드: 게임 스레드 전용이다.
class FoliageUnrecordedSink final : public FoliageDirectSink {
public:
    explicit FoliageUnrecordedSink(editor::TransactionHistory& history) noexcept
        : history_(history) {
    }

    // 편집기가 연 레벨 하나만 고친다(FoliageDefaultLevel).
    bool CanEdit(World& world, ObjectHandle level) noexcept override;
    Result<void> Prepare(World& world, Array<FoliageBlockChange>&& changes,
                         FoliageRowChanges&& rows) noexcept override;
    void Record(World& world) noexcept override;

private:
    editor::TransactionHistory& history_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
