#include <Renderer/SceneParameterCollections.h>

#include <Core/Hash/TypeHash.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <Renderer/RenderMaterialTable.h>

// 장면이 가진 파라미터 컬렉션 값이다(Docs/Design/MaterialSystem 9.9절).
namespace rocks::render {

SceneParameterCollections::SceneParameterCollections(Allocator& allocator) noexcept
    : allocator_(&allocator), collections_(allocator) {
}

RenderMaterialCollectionValues* SceneParameterCollections::FindAsset(AssetId collection) noexcept {
    for (RenderMaterialCollectionValues& row : collections_) {
        if (row.collection == collection) {
            return &row;
        }
    }

    return nullptr;
}

Result<void>
SceneParameterCollections::Reserve(Span<const RenderParameterCollectionUpdate> updates) noexcept {
    for (const RenderParameterCollectionUpdate& update : updates) {
        if (update.collection.IsNull()) {
            continue;
        }

        RenderMaterialCollectionValues* row = FindAsset(update.collection);
        if (row == nullptr) {
            // 배치가 빈 행은 어떤 머티리얼과도 맞지 않는다. 적용하지 못해도 값으로 읽히지 않는다.
            auto added = collections_.TryEmplaceBack(*allocator_);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            row = added.Value();
            row->collection = update.collection;
        }

        if (auto reserved = row->values.TryEnsureCapacity(update.values.Size()); !reserved) {
            return reserved;
        }
    }

    return Result<void>::Success();
}

void SceneParameterCollections::Apply(
    Span<const RenderParameterCollectionUpdate> updates) noexcept {
    for (const RenderParameterCollectionUpdate& update : updates) {
        RenderMaterialCollectionValues* const row = FindAsset(update.collection);
        if (row == nullptr) {
            continue;
        }

        bool isSame = row->layout == update.layout && row->values.Size() == update.values.Size();
        for (usize index = 0; isSame && index < update.values.Size(); ++index) {
            isSame = row->values[index] == update.values[index];
        }

        if (isSame) {
            continue;
        }

        row->layout = update.layout;
        row->values.Clear();
        // 자리는 Reserve가 마련했다.
        (void)row->values.TryAppend(update.values);
        row->revision = ++revision_;
    }
}

const RenderMaterialCollectionValues*
SceneParameterCollections::Find(AssetId collection, ContentHash layout) const noexcept {
    for (const RenderMaterialCollectionValues& row : collections_) {
        if (row.collection == collection) {
            return row.revision != 0 && row.layout == layout ? &row : nullptr;
        }
    }

    return nullptr;
}

bool SceneParameterCollections::HasChanged(const RenderMaterial& material) const noexcept {
    if (!HasChanged() || material.artifact == nullptr) {
        return false;
    }

    for (uint32 slot = 0; slot < material.artifact->collections.Size(); ++slot) {
        const RenderMaterialCollectionValues* const read = MaterialCollectionAt(material, slot);
        if (read == nullptr) {
            continue;
        }

        // 배치가 달라져 기본값으로 돌아간 것도 바뀐 것이다.
        for (const RenderMaterialCollectionValues& row : collections_) {
            if (row.collection == read->collection && row.revision > seenRevision_) {
                return true;
            }
        }
    }

    return false;
}

uint64 SceneParameterCollections::MixRevision(const RenderMaterial& material,
                                              uint64 materialRevision) const noexcept {
    if (revision_ == 0 || material.artifact == nullptr) {
        return materialRevision;
    }

    uint64 mixed = materialRevision;
    for (uint32 slot = 0; slot < material.artifact->collections.Size(); ++slot) {
        const RenderMaterialCollectionValues* const read = MaterialCollectionAt(material, slot);
        if (read == nullptr) {
            continue;
        }

        if (const RenderMaterialCollectionValues* const row = Find(read->collection, read->layout);
            row != nullptr) {
            mixed = HashCombine(mixed, row->revision);
        }
    }

    return mixed;
}

} // namespace rocks::render
