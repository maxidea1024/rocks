#include <Plume/PlumeCollectionRead.h>

#include "PlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Plume/PlumeCollectionStore.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeTypeRegistry.h>

// 컬렉션 읽기 풀이다(Docs/Design/Plume/12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md
// 12.12.6절).
namespace rocks {

Result<void> PlumeResolveCollectionReads(const PlumeCompiledSystemData& data,
                                         Span<const SharedPtr<PlumeCollectionStore>> stores,
                                         StringView system,
                                         Array<PlumeCollectionRead>& out) noexcept {
    out.Clear();
    if (stores.Size() != data.collections.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < stores.Size(); ++index) {
        if (!stores[index] || stores[index]->Layout().Asset() != data.collections[index].asset) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (const PlumeCompiledCollectionParameterData& parameter : data.collectionParameters) {
        if (parameter.collection < 0 || static_cast<usize>(parameter.collection) >= stores.Size()) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const PlumeCollectionStore& store = *stores[static_cast<usize>(parameter.collection)];
        const PlumeCollectionLayout& layout = store.Layout();
        const int32 entryIndex = layout.Find(parameter.name.View());
        const PlumeCollectionLayoutEntry* entry =
            entryIndex >= 0 ? &layout.Entries()[static_cast<usize>(entryIndex)] : nullptr;
        if (entry == nullptr || entry->type != parameter.type) {
            Log::Error(LogPlume,
                       "Plume system {System} reads {Name} of type {Type} but parameter collection "
                       "{Namespace} does not declare it; recompile the system",
                       system, parameter.name.View(), PlumeTypeRegistry::Name(parameter.type),
                       layout.Namespace());
            out.Clear();
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        PlumeCollectionRead read;
        read.store = parameter.collection;
        read.type = parameter.type;
        if (entry->objectSlot >= 0) {
            read.form = PlumeCollectionValueForm::Object;
            read.objectSlot = entry->objectSlot;
            const PlumeTypeLayout* typeLayout = PlumeTypeRegistry::Layout(entry->type);
            if (typeLayout != nullptr && typeLayout->typeClass == PlumeTypeClass::DataPort &&
                store.PortRuntimeAt(entry->objectSlot) == nullptr) {
                Log::Error(LogPlume,
                           "Plume system {System} reads data port {Name} of parameter collection "
                           "{Namespace}, but the collection has no port runtime for it",
                           system, parameter.name.View(), layout.Namespace());
                out.Clear();
                return Result<void>::Failure(ErrorCode::CorruptData);
            }
        } else {
            read.offset = entry->offset;
            read.form = entry->type == PlumeTypes::Position ? PlumeCollectionValueForm::Position
                                                            : PlumeCollectionValueForm::Plain;
        }

        if (auto pushed = out.TryPushBack(read); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
