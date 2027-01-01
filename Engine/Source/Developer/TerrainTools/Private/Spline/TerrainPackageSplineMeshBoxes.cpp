// 에디터 패키지에서 읽는 spline 메시의 상자(Docs/Design/Terrain 8.13.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <MeshTools/StaticMeshBoundsBuild.h>
#include <TargetProfiles/TargetProfile.h>
#include <TerrainTools/Spline/TerrainPackageSplineMeshBoxes.h>
#include <WorldIntegration/Components/StaticMeshLoadInfo.h>

namespace rocks {

namespace {

bool PackageBoxListed(Span<const AssetId> packages, const AssetId& asset) noexcept {
    for (const AssetId& package : packages) {
        if (package == asset) {
            return true;
        }
    }

    return packages.IsEmpty();
}

} // namespace

Result<ComponentBounds>
TerrainPackageSplineMeshBoxes::Find(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    using Out = Result<ComponentBounds>;
    const Entry* found = nullptr;
    for (const Entry& entry : entries_) {
        if (entry.asset == mesh.asset) {
            found = &entry;
            break;
        }
    }

    if (found == nullptr) {
        Entry added;
        added.asset = mesh.asset;
        Measure(added);
        if (auto pushed = entries_.TryPushBack(added); !pushed) {
            return Out::Failure(pushed.Error());
        }

        found = &entries_.Last();
    }

    return found->error == ErrorCode::None ? Out::Success(found->bounds)
                                           : Out::Failure(found->error);
}

bool TerrainPackageSplineMeshBoxes::PackagesChanged(Span<const AssetId> packages) noexcept {
    bool isDropped = false;
    for (usize index = entries_.Size(); index > 0; --index) {
        if (PackageBoxListed(packages, entries_[index - 1].asset)) {
            (void)entries_.TryRemoveAtSwap(index - 1);
            isDropped = true;
        }
    }

    return isDropped;
}

void TerrainPackageSplineMeshBoxes::Retry() noexcept {
    for (usize index = entries_.Size(); index > 0; --index) {
        if (entries_[index - 1].error != ErrorCode::None) {
            (void)entries_.TryRemoveAtSwap(index - 1);
        }
    }
}

void TerrainPackageSplineMeshBoxes::Measure(Entry& entry) noexcept {
    uint64 opens = 0;
    EditorDependencyOpener dependencies(packages_, opens);
    CookContext context;
    context.allocator = &TerrainAllocator();
    context.registry = &packages_.Registry();
    context.access = packages_.Access();
    context.profile = &profile_;
    context.dependencies = &dependencies;
    auto built = BuildStaticMeshBounds(context, entry.asset);
    if (!built) {
        // 읽는 중이라는 답과 섞이지 않게 한다.
        entry.error =
            built.Error() == ErrorCode::NotReady ? ErrorCode::DependencyFailed : built.Error();
        return;
    }

    const MeshBuildBounds& bounds = built.Value();
    entry.bounds =
        StaticMeshComponentBounds(Box<double>(bounds.boxMin, bounds.boxMax), bounds.sphereRadius);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
