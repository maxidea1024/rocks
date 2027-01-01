#include "BakedMeshWatch.h"

#include "../../Extract/Cache/BakeAssetStamps.h"
#include "../../IgnisAllocator.h"
#include "../../OpenPackages.h"
#include "../../Validity/PassingFailure.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeShapeKey.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <Platform/Clock.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <TargetProfiles/TargetProfile.h>

namespace rocks::bake_session {

namespace BakedMeshWatch_cpp {

namespace {

bool Precedes(const AssetId& left, const AssetId& right) noexcept {
    return GuidLess(left.value, right.value);
}

// 열린 패키지의 메시에서 UV를 정하는 값의 키를 만든다.
Result<ContentHash> ReadUvKey(EditorPackageSet& packages, const TargetProfile& profile,
                              ObjectHandle package) noexcept {
    using Read = Result<ContentHash>;
    ObjectRegistry& registry = packages.Registry();
    const ObjectAccessContext access = packages.Access();
    auto object = registry.FindChild(access, package, "");
    if (!object) {
        return Read::Failure(object.Error());
    }

    auto mesh = registry.Resolve<StaticMesh>(access, object.Value());
    if (!mesh) {
        return Read::Failure(mesh.Error());
    }

    auto value = mesh.Value().Get();
    if (!value) {
        return Read::Failure(value.Error());
    }

    NamePool* names = registry.Names();
    if (names == nullptr) {
        return Read::Failure(ErrorCode::NotReady);
    }

    auto adjustment = FindStaticMeshLodAdjustment(profile, *names, *value.Value());
    return adjustment ? ComputeStaticMeshLightmapUvKey(registry, access, *value.Value(),
                                                       adjustment.Value())
                      : Read::Failure(adjustment.Error());
}

} // namespace

} // namespace BakedMeshWatch_cpp

BakedMeshWatch::BakedMeshWatch() noexcept
    : meshes_(detail::IgnisAllocator()), previews_(detail::IgnisAllocator()) {
}

const BakedMeshWatch::Mesh* BakedMeshWatch::FindMesh(AssetId asset) const noexcept {
    const usize index =
        algo::LowerBound(meshes_.View(), asset, [](const Mesh& mesh, const AssetId& key) noexcept {
            return BakedMeshWatch_cpp::Precedes(mesh.asset, key);
        });
    return index < meshes_.Size() && meshes_[index].asset == asset ? &meshes_[index] : nullptr;
}

Result<void> BakedMeshWatch::Add(uint64 serial, Span<const BakeLightmapMesh> meshes,
                                 const EditorPackageSet& packages,
                                 const bake_extract::BakeAssetStamps* stamps) noexcept {
    using namespace BakedMeshWatch_cpp;
    Preview added(detail::IgnisAllocator());
    added.serial = serial;
    Array<Mesh> merged(detail::IgnisAllocator());
    if (!added.baked.TryAppend(meshes) || !previews_.TryReserve(previews_.Size() + 1) ||
        !merged.TryReserve(meshes_.Size() + meshes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize old = 0;
    for (const BakeLightmapMesh& baked : meshes) {
        for (; old < meshes_.Size() && Precedes(meshes_[old].asset, baked.mesh); ++old) {
            (void)merged.TryPushBack(meshes_[old]);
        }

        // 새 장면이 읽은 값이 더 새것이다.
        if (old < meshes_.Size() && meshes_[old].asset == baked.mesh) {
            ++old;
        }

        Mesh mesh;
        mesh.asset = baked.mesh;
        mesh.uvKey = baked.uvKey;
        const Optional<bake_validity::AssetContentStamp> stamp =
            stamps != nullptr ? stamps->FindContent(packages, baked.mesh)
                              : bake_validity::ReadAssetContentStamp(packages, baked.mesh);
        mesh.hasStamp = stamp.HasValue();
        if (mesh.hasStamp) {
            mesh.stamp = stamp.Value();
        }

        (void)merged.TryPushBack(mesh);
    }

    for (; old < meshes_.Size(); ++old) {
        (void)merged.TryPushBack(meshes_[old]);
    }

    meshes_ = Move(merged);
    next_ = 0;
    for (usize index = previews_.Size(); index > 0; --index) {
        previews_[index - 1].isOutdated = true;
        if (previews_[index - 1].serial == serial) {
            (void)previews_.TryRemoveAt(index - 1, 1);
        }
    }

    (void)previews_.TryPushBack(Move(added));
    return Result<void>::Success();
}

void BakedMeshWatch::Forget(LevelLightingRegistry& registry) noexcept {
    using namespace BakedMeshWatch_cpp;
    const usize count = previews_.Size();
    for (usize index = count; index > 0; --index) {
        if (registry.FindPreview(previews_[index - 1].serial) == nullptr) {
            (void)previews_.TryRemoveAt(index - 1, 1);
        }
    }

    if (previews_.Size() == count) {
        return;
    }

    usize kept = 0;
    for (const Mesh& mesh : meshes_) {
        bool isUsed = false;
        for (const Preview& preview : previews_) {
            const usize at =
                algo::LowerBound(preview.baked.View(), mesh.asset,
                                 [](const BakeLightmapMesh& baked, const AssetId& key) noexcept {
                                     return Precedes(baked.mesh, key);
                                 });
            isUsed = isUsed || (at < preview.baked.Size() && preview.baked[at].mesh == mesh.asset);
        }

        if (isUsed) {
            meshes_[kept] = mesh;
            ++kept;
        }
    }

    (void)meshes_.TryRemoveAt(kept, meshes_.Size() - kept);
    next_ = 0;
}

bool BakedMeshWatch::Check(EditorPackageSet& packages, const TargetProfile& profile,
                           Mesh& mesh) noexcept {
    // 읽기 전의 판이다. 읽는 사이에 바뀌었으면 다음에 다시 읽는다.
    const auto stamp = bake_validity::ReadAssetContentStamp(packages, mesh.asset);
    if (updates_ < mesh.retryAt || (mesh.hasStamp && stamp == mesh.stamp)) {
        return false;
    }

    ContentHash uvKey;
    auto read = detail::ReadPackage(packages, mesh.asset, [&](ObjectHandle package) noexcept {
        auto made = BakedMeshWatch_cpp::ReadUvKey(packages, profile, package);
        uvKey = made ? made.Value() : ContentHash{};
        return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    });
    if (!read && bake_validity::IsPassingFailure(read.Error())) {
        mesh.retryAt = updates_ + RetryUpdates;
        return true;
    }

    const bool isReadable = read.IsOk();
    if (isReadable != mesh.isReadable || !(uvKey == mesh.uvKey)) {
        for (Preview& preview : previews_) {
            preview.isOutdated = true;
        }
    }

    mesh.isReadable = isReadable;
    mesh.uvKey = uvKey;
    mesh.hasStamp = true;
    mesh.stamp = stamp;
    return true;
}

Result<void> BakedMeshWatch::Tell(LevelLightingRegistry& registry,
                                  Preview& preview) const noexcept {
    Array<AssetId> changed(detail::IgnisAllocator());
    for (const BakeLightmapMesh& baked : preview.baked) {
        const Mesh* mesh = FindMesh(baked.mesh);
        if (mesh != nullptr && mesh->isReadable && mesh->uvKey == baked.uvKey) {
            continue;
        }

        if (auto pushed = changed.TryPushBack(baked.mesh); !pushed) {
            return pushed;
        }
    }

    return registry.FindPreview(preview.serial)->SetChangedMeshes(changed.View());
}

uint64 BakedMeshWatch::Update(EditorPackageSet& packages, const TargetProfile& profile,
                              LevelLightingRegistry& registry, usize limit) noexcept {
    ++updates_;
    Forget(registry);
    uint64 elapsed = 0;
    const usize count = math::Min(limit, meshes_.Size());
    for (usize step = 0; step < count && elapsed == 0; ++step) {
        const uint64 start = platform::MonotonicNanoseconds();
        Mesh& mesh = meshes_[next_];
        next_ = (next_ + 1) % meshes_.Size();
        if (Check(packages, profile, mesh)) {
            elapsed = math::Max<uint64>(platform::MonotonicNanoseconds() - start, 1);
        }
    }

    for (Preview& preview : previews_) {
        // 알리지 못하면 다음에 다시 알린다.
        preview.isOutdated = preview.isOutdated && !Tell(registry, preview);
    }

    return elapsed;
}

} // namespace rocks::bake_session
