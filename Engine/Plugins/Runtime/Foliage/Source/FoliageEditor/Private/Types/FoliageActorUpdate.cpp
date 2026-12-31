#include "FoliageActorUpdate.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"
#include "../Transactions/FoliageEditorSink.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

Result<usize> UpdateFoliageActors(World& world, FoliageEditorSink& sink,
                                  const SoftObjectRef<FoliageType>& type,
                                  const FoliageOpenType& source) noexcept {
    using Out = Result<usize>;
    ObjectAccessScope scope(source.registry->OwnerAccess());
    usize renewed = 0;
    const auto update = [&](const FoliageTypeActor& value) noexcept -> Result<void> {
        // 빈 되돌리기를 열지 않게 먼저 센다.
        auto stale = CountStaleFoliageActors(world, type, value);
        if (!stale || stale.Value() == 0) {
            return stale ? Result<void>::Success() : Result<void>::Failure(stale.Error());
        }

        if (auto begun = sink.Begin(FoliageActorUpdateTitle); !begun) {
            return begun;
        }

        auto done = RespawnFoliageActors(world, type, value, sink);
        renewed = done ? done.Value() : 0;
        sink.End(renewed > 0);
        return done ? Result<void>::Success() : Result<void>::Failure(done.Error());
    };
    auto updated = WithOpenFoliageType<FoliageTypeActor>(source, update);
    return updated ? Out::Success(renewed) : Out::Failure(updated.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
