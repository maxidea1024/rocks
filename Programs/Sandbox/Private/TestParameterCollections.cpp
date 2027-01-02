#include "TestParameterCollections.h"

#include <Core/Move.h>
#include <Core/Result.h>
#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <Material/ParameterCollectionFlatten.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <Object/ObjectRegistry.h>
#include <stdio.h>

namespace sandbox {

using namespace rocks;

TestParameterCollections::TestParameterCollections(Allocator& allocator) noexcept
    : allocator_(allocator), collections_(allocator), defaults_(allocator), ranges_(allocator) {
}

bool TestParameterCollections::Add(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   uint32 material, Span<const ObjectHandle> collections) noexcept {
    if (collections.IsEmpty()) {
        return true;
    }

    const usize begin = defaults_.Size();
    for (const ObjectHandle& object : collections) {
        usize index = 0;
        if (!FindOrFlatten(registry, access, object, index)) {
            return false;
        }

        const TestParameterCollection& collection = collections_[index];
        if (!defaults_.TryPushBack(material::MaterialCollectionValues{
                collection.asset, collection.layout, collection.values.View()})) {
            return false;
        }
    }

    return ranges_.TryPushBack(Range{material, begin, collections.Size()}).IsOk();
}

bool TestParameterCollections::FindOrFlatten(ObjectRegistry& registry,
                                             const ObjectAccessContext& access, ObjectHandle object,
                                             usize& index) noexcept {
    auto resolved = registry.Resolve<ParameterCollection>(access, object);
    auto value =
        resolved ? resolved.Value().Get() : Result<ParameterCollection*>::Failure(resolved.Error());
    if (!value) {
        printf("    a parameter collection failed to resolve (%s)\n", ErrorCodeName(value.Error()));
        return false;
    }

    const AssetId asset = value.Value()->Id();
    for (index = 0; index < collections_.Size(); ++index) {
        if (collections_[index].asset == asset) {
            return true;
        }
    }

    FlattenedParameterCollection flat(allocator_);
    if (auto flattened = FlattenParameterCollection(registry, access, object, flat); !flattened) {
        printf("    a parameter collection failed to flatten (%s)\n",
               ErrorCodeName(flattened.Error()));
        return false;
    }

    TestParameterCollection collection(allocator_);
    collection.asset = asset;
    collection.layout =
        material::MaterialCollectionSignature(flat.entries.View(), flat.vectors.Size());
    collection.entries = Move(flat.entries);
    collection.values = Move(flat.vectors);
    return collections_.TryPushBack(Move(collection)).IsOk();
}

Span<const material::MaterialCollectionValues>
TestParameterCollections::DefaultsOf(uint32 material) const noexcept {
    for (const Range& range : ranges_) {
        if (range.material == material) {
            return defaults_.View().Slice(range.begin, range.count);
        }
    }

    return Span<const material::MaterialCollectionValues>();
}

const TestParameterCollection*
TestParameterCollections::FindByParameter(const Guid& parameter) const noexcept {
    for (const TestParameterCollection& collection : collections_) {
        for (const material::MaterialCollectionEntry& entry : collection.entries) {
            if (entry.parameterId == parameter) {
                return &collection;
            }
        }
    }

    return nullptr;
}

} // namespace sandbox
