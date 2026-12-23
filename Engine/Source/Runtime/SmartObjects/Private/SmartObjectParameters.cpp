#include "SmartObjectsLog.h"

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <PropertyBinding/PropertyBagOverrides.h>
#include <SmartObjects/SmartObjectDefinition.generated.h>
#include <SmartObjects/SmartObjectDefinition.h>
#include <SmartObjects/SmartObjectDefinitionParameters.h>
#include <SmartObjects/SmartObjectTemplate.h>

// 컴포넌트가 바꾼 매개변수 값이다(Docs/Design/SmartObject 7.3절).
namespace rocks {

Result<void>
SmartObjectDefinitionParameters::TryAssign(const SmartObjectDefinitionParameters& other,
                                           Allocator& allocator) noexcept {
    auto cloned = other.values.TryClone(allocator);
    if (!cloned) {
        return Result<void>::Failure(cloned.Error());
    }

    Array<Guid> ids(allocator);
    if (auto copied = ids.TryAppend(other.overrides.View()); !copied) {
        return copied;
    }

    values = Move(cloned.Value());
    overrides = Move(ids);
    return Result<void>::Success();
}

Result<PropertyBag> MergeSmartObjectParameters(ObjectRegistry& assets,
                                               const ObjectAccessContext& access,
                                               ObjectHandle definition,
                                               const SmartObjectDefinitionParameters& changes,
                                               Allocator& allocator) noexcept {
    using Merged = Result<PropertyBag>;
    auto borrowed = assets.Resolve<SmartObjectDefinition>(access, definition);
    if (!borrowed) {
        return Merged::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Merged::Failure(data.Error());
    }

    if (changes.overrides.IsEmpty()) {
        return data.Value()->parameters.TryClone(allocator);
    }

    auto kept = changes.values.TryClone(allocator);
    if (!kept) {
        return kept;
    }

    Array<Guid> skipped(allocator);
    if (auto selected =
            PropertyBagOverrides::Keep(assets.Types(), kept.Value(), changes.overrides.View(),
                                       data.Value()->parameters, skipped, allocator);
        !selected) {
        return Merged::Failure(selected.Error());
    }

    auto merged =
        PropertyBagOverrides::Merge(kept.Value(), data.Value()->parameters, skipped, allocator);
    if (merged) {
        for (const Guid& id : skipped) {
            Log::Warning(LogSmartObjects,
                         "Smart Object ({Asset}) parameter {Id} does not match the given values. "
                         "The default value is used",
                         data.Value()->Id(), id);
        }
    }

    return merged;
}

} // namespace rocks
