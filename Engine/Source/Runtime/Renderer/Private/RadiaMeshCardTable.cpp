#include <Renderer/RadiaMeshCardTable.h>

#include <Core/Move.h>

namespace rocks::render {

Result<void> RadiaMeshCardTable::Track(uint32 meshIndex, const RenderMeshCardsDesc& desc) noexcept {
    auto made = UniquePtr<RadiaMeshCardSet>::TryMake(*allocator_, *allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    RadiaMeshCardSet& set = *made.Value();
    if (auto copied = set.cards.TryAppend(desc.cards); !copied) {
        return copied;
    }

    set.boundsMin = desc.boundsMin;
    set.boundsMax = desc.boundsMax;
    set.mostlyTwoSided = desc.mostlyTwoSided;
    while (sets_.Size() <= meshIndex) {
        if (auto pushed = sets_.TryPushBack(UniquePtr<RadiaMeshCardSet>()); !pushed) {
            return pushed;
        }
    }

    sets_[meshIndex] = Move(made.Value());
    return Result<void>::Success();
}

void RadiaMeshCardTable::Untrack(uint32 meshIndex) noexcept {
    if (meshIndex < sets_.Size()) {
        sets_[meshIndex] = UniquePtr<RadiaMeshCardSet>();
    }
}

} // namespace rocks::render
