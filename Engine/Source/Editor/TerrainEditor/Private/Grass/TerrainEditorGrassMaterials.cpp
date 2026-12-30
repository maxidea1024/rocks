// 편집 World의 grass 머티리얼 읽기(Docs/Design/Terrain 6.8.2절, TND32).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorAssetOpen.h"
#include "../TerrainEditorLog.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <MaterialCook/MaterialCookGatherContext.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <TerrainEditor/Grass/TerrainEditorGrassMaterials.h>
#include <TerrainTools/Cook/TerrainGrassMaterialAssets.h>

namespace rocks {

namespace {

// 열린 패키지의 내용이 index가 본 파일과 다른지다. 여는 동안의 재구성만 있었던 패키지는 다시 열어도
// 같은 값이라 저장한 것과 같게 본다.
bool HasUnsavedGrassMaterial(const EditorPackageInfo& package,
                             const AssetIndexEntry* entry) noexcept {
    return package.unsaved || package.missing ||
           (package.dirty && package.generation != package.openGeneration) ||
           (entry != nullptr && !(package.fingerprint.digest == entry->fingerprint.digest));
}

// 저장한 머티리얼을 열어 grass 정보를 읽는다.
Result<TerrainGrassMaterial> ReadSavedGrassMaterial(editor::EditorWorldServices& services,
                                                    const AssetId& material) noexcept {
    using Read = Result<TerrainGrassMaterial>;
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    if (!nodes) {
        return Read::Failure(nodes.Error());
    }

    auto opened = TerrainEditorOpenAsset(services, material);
    if (!opened) {
        return Read::Failure(opened.Error());
    }

    EditorPackageSet& packages = *opened.Value().set;
    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    return TerrainGrassMaterial::Read(
        {&packages.Registry(), packages.Access(), &opener, nodes.Value().Get()},
        opened.Value().representative);
}

} // namespace

TerrainEditorGrassMaterials::TerrainEditorGrassMaterials(
    editor::EditorWorldServices& services) noexcept
    : services_(services) {
}

TerrainEditorGrassMaterials::~TerrainEditorGrassMaterials() = default;

TerrainEditorGrassMaterials::Dependency
TerrainEditorGrassMaterials::StateOf(const EditorPackageSet& packages, const AssetIndex& index,
                                     const AssetId& asset) noexcept {
    Dependency state;
    state.asset = asset;
    auto entry = index.FindById(asset);
    if (entry) {
        state.isIndexed = true;
        state.digest = entry.Value()->fingerprint.digest;
    }

    const EditorPackageInfo* package = packages.Find(asset);
    state.isUnsaved =
        package != nullptr && HasUnsavedGrassMaterial(*package, entry ? entry.Value() : nullptr);
    return state;
}

uint64 TerrainEditorGrassMaterials::Refresh() noexcept {
    const EditorPackageSet* packages = services_.AssetPackages();
    const AssetIndex* index = packages != nullptr ? packages->Index() : nullptr;
    if (index == nullptr) {
        Clear();
        return revision_;
    }

    for (usize at = known_.Size(); at-- > 0;) {
        bool isSame = true;
        for (const Dependency& dependency : known_[at].dependencies) {
            const Dependency now = StateOf(*packages, *index, dependency.asset);
            isSame = isSame && now.isIndexed == dependency.isIndexed &&
                     now.digest == dependency.digest && now.isUnsaved == dependency.isUnsaved;
        }

        if (!isSame) {
            (void)known_.TryRemoveAtSwap(at);
            ++revision_;
        }
    }

    return revision_;
}

void TerrainEditorGrassMaterials::Clear() noexcept {
    if (!known_.IsEmpty()) {
        known_.Clear();
        ++revision_;
    }
}

Result<const TerrainGrassMaterial*>
TerrainEditorGrassMaterials::Find(const AssetId& material) noexcept {
    using Found = Result<const TerrainGrassMaterial*>;
    if (material.IsNull()) {
        return Found::Success(nullptr);
    }

    for (const Known& known : known_) {
        if (known.material == material) {
            return known.error == ErrorCode::None ? Found::Success(known.grass.Get())
                                                  : Found::Failure(known.error);
        }
    }

    // 기억하지 못한 실패는 번호를 키워, 부르는 쪽이 다음에 다시 묻게 한다.
    const EditorPackageSet* packages = services_.AssetPackages();
    const AssetIndex* index = packages != nullptr ? packages->Index() : nullptr;
    if (index == nullptr) {
        ++revision_;
        return Found::Failure(ErrorCode::NotReady);
    }

    Known made;
    made.material = material;
    if (auto read = Read(*packages, *index, made); !read) {
        ++revision_;
        return Found::Failure(read.Error());
    }

    if (auto added = known_.TryPushBack(Move(made)); !added) {
        ++revision_;
        return Found::Failure(added.Error());
    }

    const Known& added = known_.Last();
    return added.error == ErrorCode::None ? Found::Success(added.grass.Get())
                                          : Found::Failure(added.error);
}

Result<void> TerrainEditorGrassMaterials::Read(const EditorPackageSet& packages,
                                               const AssetIndex& index, Known& made) noexcept {
    Array<AssetId> assets(TerrainAllocator());
    if (auto collected = CollectTerrainGrassMaterialAssets(index, made.material, assets);
        !collected) {
        return collected;
    }

    bool isUnsaved = false;
    for (const AssetId& asset : assets) {
        const Dependency state = StateOf(packages, index, asset);
        isUnsaved = isUnsaved || state.isUnsaved;
        if (auto added = made.dependencies.TryPushBack(state); !added) {
            return added;
        }
    }

    if (isUnsaved) {
        made.error = ErrorCode::NotReady;
        return Result<void>::Success();
    }

    auto entry = index.FindById(made.material);
    if (entry ? !IsTerrainGrassMaterial(*entry.Value()) : entry.Error() == ErrorCode::NotFound) {
        return Result<void>::Success();
    }

    auto grass = entry ? ReadSavedGrassMaterial(services_, made.material)
                       : Result<TerrainGrassMaterial>::Failure(entry.Error());
    if (!grass) {
        if (grass.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(grass.Error());
        }

        Log::Error(LogTerrainEditor,
                   "The grass of terrain material {Asset} could not be read; its grass maps are "
                   "not updated: {Error}",
                   made.material, ErrorCodeName(grass.Error()));
        made.error = grass.Error();
        return Result<void>::Success();
    }

    auto kept = UniquePtr<TerrainGrassMaterial>::TryMake(TerrainAllocator(), Move(grass.Value()));
    if (!kept) {
        return Result<void>::Failure(kept.Error());
    }

    made.grass = Move(kept.Value());
    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
