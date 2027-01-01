#include "FoliageActorUpdate.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"
#include "../Transactions/FoliageEditorSink.h"
#include "FoliageActorTraitsReader.h"

#include <Core/Error.h>
#include <FoliageTools/Actors/FoliageActorEdits.h>
#include <FoliageTools/Actors/FoliageActorTraits.h>

namespace rocks {

Result<usize> UpdateFoliageActors(World& world, FoliageEditorSink& sink,
                                  const SoftObjectRef<FoliageType>& type,
                                  const FoliageOpenType& source) noexcept {
    using Out = Result<usize>;
    const auto traits = ReadFoliageActorTraits(source);
    if (!traits) {
        return Out::Failure(traits.Error());
    }

    // 빈 되돌리기를 열지 않게 먼저 센다.
    auto stale = CountStaleFoliageActors(world, type, traits.Value());
    if (!stale || stale.Value() == 0) {
        return stale;
    }

    if (auto begun = sink.Begin(FoliageActorUpdateTitle); !begun) {
        return Out::Failure(begun.Error());
    }

    auto renewed = RespawnFoliageActors(world, type, traits.Value(), sink);
    sink.End(renewed && renewed.Value() > 0);
    return renewed;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
