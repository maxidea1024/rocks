#include "ReadMeshShape.h"

#include "IgnisAllocator.h"
#include "OpenPackages.h"
#include "Validity/PassingFailure.h"

#include <AssetCooker/CookProcessor.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <MeshTools/StaticMeshBakeDisplacement.h>
#include <MeshTools/StaticMeshBakeOccluder.h>
#include <Meta/GeneratedType.h>
#include <Texture/Texture.generated.h>

namespace rocks::detail {

namespace ReadMeshShape_cpp {

namespace {

// 모양이 읽는 종류의 참조인지다. 머티리얼은 모양을 바꾸지 않는다.
bool IsShapeReference(const PackageUnresolvedImport& import) noexcept {
    return import.type == GeneratedType<StaticMesh>::Id() ||
           import.type == GeneratedType<Texture2D>::Id();
}

const AssetIndexEntry* FindEntry(const EditorPackageSet& packages, AssetId asset) noexcept {
    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return nullptr;
    }

    auto entry = index->FindById(asset);
    return entry ? entry.Value() : nullptr;
}

// 파일이 있는 다른 에셋을 찾지 못한 참조인지다.
bool HasFile(const EditorPackageSet& packages, const PackageUnresolvedImport& import) noexcept {
    const AssetIndexEntry* entry = FindEntry(packages, import.target);
    return import.code == AssetDiagnosticCode::MissingDependency && entry != nullptr &&
           !entry->derived;
}

// 모양이 읽는 칸의 참조인지다. 자리를 모르면 그렇다고 본다.
bool IsShapeField(const EditorUnresolvedReference& reference) noexcept {
    const StringView location = reference.location.View();
    return location.IsEmpty() || location.StartsWith("assembly") ||
           location.StartsWith("displacementMaps");
}

// 찾지 못한 에셋을 지금 열어, 나중에 다시 읽으면 달라질 수 있는지 본다. 열 수 있으면 참조를 담은
// 메시가 파일이 잠긴 동안에 열린 것이라, 그 메시를 다시 열면 이어진다. 손상된 파일은 고칠 때까지
// 그대로다.
bool MayAppear(EditorPackageSet& packages, AssetId asset) noexcept {
    const Result<void> read = ReadPackage(packages, asset, [&](ObjectHandle package) noexcept {
        auto object = packages.Registry().FindChild(packages.Access(), package, "");
        return object ? Result<void>::Success() : Result<void>::Failure(object.Error());
    });
    return read || bake_validity::IsPassingFailure(read.Error());
}

Result<void> AddAsset(Array<AssetId>& assets, AssetId asset) noexcept {
    for (const AssetId& listed : assets) {
        if (listed == asset) {
            return Result<void>::Success();
        }
    }

    return assets.TryPushBack(asset);
}

// 열 때 찾지 못했고 아직 비어 있는 칸의 에셋이다.
struct BlankAsset {
    AssetId asset;
    // 파일이 있어 열어 볼 수 있다.
    bool hasFile = false;
};

// asset을 열 때 찾지 못한 메시와 텍스처를 dependencies에 더한다. 그 가운데 모양이 읽는 칸이 아직
// 비어 있는 것은 blanks에도 더한다.
Result<void> AddUnresolved(const EditorPackageSet& packages, AssetId asset,
                           Array<AssetId>& dependencies, Array<BlankAsset>& blanks) noexcept {
    const EditorPackageInfo* info = packages.Find(asset);
    if (info == nullptr) {
        return Result<void>::Success();
    }

    bool isLost = false;
    for (const PackageUnresolvedImport& import : info->openUnresolved) {
        if (!IsShapeReference(import)) {
            continue;
        }

        if (auto added = AddAsset(dependencies, import.target); !added) {
            return Result<void>::Failure(added.Error());
        }

        isLost = true;
    }

    if (!isLost) {
        return Result<void>::Success();
    }

    Array<EditorUnresolvedReference> left(IgnisAllocator());
    if (auto listed = packages.ListUnresolved(*info, left); !listed) {
        return Result<void>::Failure(listed.Error());
    }

    for (const EditorUnresolvedReference& reference : left) {
        if (!IsShapeReference(reference.record) || !IsShapeField(reference)) {
            continue;
        }

        const BlankAsset blank{reference.record.target, HasFile(packages, reference.record)};
        if (auto added = blanks.TryPushBack(blank); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 패키지 asset을 쿠킹하는 문맥으로 read(context, opened)를 부르고, 모양이 읽는 참조가 끊겼는지
// 본다. read는 연 에셋의 id를 opened에 더한다.
template <typename Fn>
Result<void> ReadShape(EditorPackageSet& packages, AssetId asset, const TargetProfile* profile,
                       Array<AssetId>& dependencies, Fn&& read) noexcept {
    const EditorPackageInfo* info = packages.Find(asset);
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    uint64 opens = 0;
    EditorDependencyOpener opener(packages, opens);
    CookContext context;
    context.allocator = &IgnisAllocator();
    context.registry = &packages.Registry();
    context.access = packages.Access();
    context.package = info->package;
    context.entry = FindEntry(packages, asset);
    context.index = packages.Index();
    context.profile = profile;
    context.bulkSource = info->store;
    context.dependencies = &opener;

    Array<AssetId> opened(IgnisAllocator());
    const Result<void> result = read(context, opened);
    if (auto listed = dependencies.TryAppend(opened.View()); !listed) {
        return listed;
    }

    if (!result && result.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(result.Error());
    }

    // 읽은 것이 가리키는 참조까지 본다. 끊긴 참조는 비어 있어, 읽기는 그것을 모른다.
    if (auto added = opened.TryPushBack(asset); !added) {
        return added;
    }

    Array<BlankAsset> blanks(IgnisAllocator());
    for (const AssetId& one : opened) {
        if (auto added = AddUnresolved(packages, one, dependencies, blanks); !added) {
            return added;
        }
    }

    for (const BlankAsset& blank : blanks) {
        if (blank.hasFile && MayAppear(packages, blank.asset)) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }
    }

    if (!result) {
        return Result<void>::Failure(result.Error());
    }

    return blanks.IsEmpty() ? Result<void>::Success() : Result<void>::Failure(ErrorCode::NotFound);
}

} // namespace

} // namespace ReadMeshShape_cpp

bool HasDisplacementMaps(const StaticMesh& mesh) noexcept {
    return mesh.assembly.IsEmpty() && !mesh.sourceLods.IsEmpty() && mesh.virtualGeometry.enabled &&
           !mesh.displacementMaps.IsEmpty();
}

Result<void> ReadAssemblyMesh(EditorPackageSet& packages, AssetId asset, ObjectHandle mesh,
                              const TargetProfile& profile, StaticMeshBakeOccluderInput& out,
                              Array<AssetId>& dependencies) noexcept {
    return ReadMeshShape_cpp::ReadShape(packages, asset, &profile, dependencies,
                                        [&](CookContext& context, Array<AssetId>& opened) noexcept {
                                            return ReadStaticMeshBakeOccluder(context, mesh, out,
                                                                              opened);
                                        });
}

Result<void> ReadMeshDisplacement(EditorPackageSet& packages, AssetId asset, ObjectHandle mesh,
                                  StaticMeshBakeDisplacement& out,
                                  Array<AssetId>& dependencies) noexcept {
    return ReadMeshShape_cpp::ReadShape(packages, asset, nullptr, dependencies,
                                        [&](CookContext& context, Array<AssetId>& opened) noexcept {
                                            return ReadStaticMeshBakeDisplacement(context, mesh,
                                                                                  out, opened);
                                        });
}

} // namespace rocks::detail
