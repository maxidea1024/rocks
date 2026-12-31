#include "FoliageUnrecordedSink.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageChangeStep.h"

#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <World/World.h>

namespace rocks {

bool FoliageUnrecordedSink::CanEdit(World& world, ObjectHandle level) noexcept {
    return level == world.PersistentLevel();
}

Result<void> FoliageUnrecordedSink::Prepare(World& world, Array<FoliageBlockChange>&& changes,
                                            Array<FoliageBaseChange>&& bases) noexcept {
    // 단계는 어느 패키지가 바뀌었는지 묻는 데만 쓰고 버린다.
    auto step = FoliageChangeStep::Make(world, Move(changes), Move(bases));
    if (!step) {
        return Result<void>::Failure(step.Error());
    }

    history_.MarkStepPackages(*step.Value());
    return Result<void>::Success();
}

void FoliageUnrecordedSink::Record(World&) noexcept {
    history_.NoteUnrecorded();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
