#include "FoliageActorTraitsReader.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageTypeOpener.h"

#include <Foliage/FoliageTypeActor.generated.h>
#include <Foliage/FoliageTypeActor.h>
#include <Object/ObjectAccessContext.h>

namespace rocks {

Result<FoliageActorTraits> ReadFoliageActorTraits(const FoliageOpenType& source) noexcept {
    using Out = Result<FoliageActorTraits>;
    FoliageActorTraits traits;
    ObjectAccessScope scope(source.registry->OwnerAccess());
    const auto read = WithOpenFoliageType<FoliageTypeActor>(
        source, [&traits](const FoliageTypeActor& type) noexcept {
            traits = FoliageActorTraits::Of(type);
            return Result<void>::Success();
        });
    return read ? Out::Success(traits) : Out::Failure(read.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
