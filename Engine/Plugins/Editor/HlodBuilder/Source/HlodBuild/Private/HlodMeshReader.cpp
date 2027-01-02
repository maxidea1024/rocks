#include <HlodBuild/HlodMeshReader.h>

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/OpenedPackages.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/ObjectRegistry.h>

namespace rocks {

namespace {

// 에디터 객체가 든 패키지의 에셋이다. 없으면 빈 값이다.
AssetId OwnerAsset(const EditorPackageSet& packages, ObjectHandle outermost) noexcept {
    const EditorPackageInfo* info = packages.FindByPackage(outermost);
    return info != nullptr ? info->id : AssetId{};
}

} // namespace

HlodMeshReader::HlodMeshReader(Allocator& allocator, EditorPackageSet& packages) noexcept
    : allocator_(allocator), packages_(packages), rows_(allocator) {
}

usize HlodMeshReader::LowerBound(const AssetId& mesh) const noexcept {
    usize first = 0;
    usize count = rows_.Size();
    while (count > 0) {
        const usize half = count / 2;
        if (GuidLess(rows_[first + half].mesh.value, mesh.value)) {
            first += half + 1;
            count -= half + 1;
        } else {
            count = half;
        }
    }

    return first;
}

const HlodMeshReader::MeshRow* HlodMeshReader::FindRow(const AssetId& mesh) const noexcept {
    const usize at = LowerBound(mesh);
    return at < rows_.Size() && rows_[at].mesh == mesh ? &rows_[at] : nullptr;
}

Span<const AssetId> HlodMeshReader::SlotMaterials(const AssetId& mesh) const noexcept {
    const MeshRow* row = FindRow(mesh);
    return row != nullptr ? row->materials.View() : Span<const AssetId>{};
}

bool HlodMeshReader::UsesPolyte(const AssetId& mesh) const noexcept {
    const MeshRow* row = FindRow(mesh);
    return row != nullptr && row->usesPolyte;
}

bool HlodMeshReader::Find(const AssetId& asset, ComponentBounds& local) noexcept {
    const MeshRow* row = FindRow(asset);
    if (row == nullptr) {
        return false;
    }

    local = row->bounds;
    return true;
}

Result<void> HlodMeshReader::Read(const AssetId& mesh) noexcept {
    if (FindRow(mesh) != nullptr) {
        return Result<void>::Success();
    }

    MeshRow row(allocator_);
    row.mesh = mesh;
    OpenedPackages opened(allocator_, packages_);
    if (auto begun = opened.Begin(); !begun) {
        return begun;
    }

    if (auto read = ReadSlots(row); !read) {
        return read;
    }

    if (auto read = ReadBounds(row); !read) {
        return read;
    }

    return rows_.TryInsert(Move(row), LowerBound(mesh));
}

Result<void> HlodMeshReader::ReadSlots(MeshRow& row) noexcept {
    auto package = packages_.Open(row.mesh);
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    ObjectRegistry& registry = packages_.Registry();
    const ObjectAccessContext& access = packages_.Access();
    auto object = registry.FindChild(access, package.Value(), "");
    if (!object) {
        return Result<void>::Failure(object.Error());
    }

    auto mesh = registry.Resolve<StaticMesh>(access, object.Value());
    auto value = mesh ? mesh.Value().Get() : Result<StaticMesh*>::Failure(mesh.Error());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    row.usesPolyte = value.Value()->virtualGeometry.enabled;
    const auto& slots = value.Value()->materialSlots;
    for (usize slot = 0; slot < slots.Size(); ++slot) {
        const ObjectHandle material = slots[slot].material.Handle();
        AssetId asset;
        if (!material.IsNull()) {
            auto outermost = registry.GetOutermost(access, material);
            if (!outermost) {
                return Result<void>::Failure(outermost.Error());
            }

            asset = OwnerAsset(packages_, outermost.Value());
        }

        if (auto added = row.materials.TryPushBack(asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> HlodMeshReader::ReadBounds(MeshRow& row) noexcept {
    AssetBoundsReader reader(allocator_);
    (void)reader.Find(row.mesh, row.bounds);
    if (auto read = reader.Read(packages_, packages_.Hooks()); !read) {
        return read;
    }

    return reader.Find(row.mesh, row.bounds) ? Result<void>::Success()
                                             : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace rocks
