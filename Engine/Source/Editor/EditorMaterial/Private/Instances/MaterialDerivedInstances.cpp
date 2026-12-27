#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDerivedInstances.h"

#include "../EditorMaterialLog.h"
#include "../PlatformStats/MaterialPlatformColumn.h"
#include "MaterialHierarchy.h"
#include "MaterialInstanceAssets.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialStaticVariantRule.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

bool HasStaticVariantTag(const AssetIndex& index, AssetId asset) noexcept {
    const Result<const AssetIndexEntry*> entry = index.FindById(asset);
    if (!entry) {
        return false;
    }

    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == MaterialStaticVariantTagKey) {
            return tag.value.View() == MaterialStaticVariantTagValue;
        }
    }

    return false;
}

// 인스턴스가 지금 셰이더를 따로 갖는가다. 열린 것은 객체를 본다.
Result<bool> HasOwnShaders(EditorPackageSet& packages, const AssetIndex& index,
                           AssetId asset) noexcept {
    if (packages.Find(asset) == nullptr) {
        return Result<bool>::Success(HasStaticVariantTag(index, asset));
    }

    const Result<ObjectHandle> object = OpenMaterialAsset(packages, asset);
    if (!object) {
        return Result<bool>::Failure(object.Error());
    }

    auto borrow = packages.Registry().Resolve<MaterialInstance>(packages.Access(), object.Value());
    if (!borrow) {
        return Result<bool>::Failure(borrow.Error());
    }

    const auto instance = borrow.Value().Get();
    return instance ? Result<bool>::Success(HasMaterialStaticVariantOverrides(*instance.Value()))
                    : Result<bool>::Failure(instance.Error());
}

} // namespace

Result<void> ListMaterialDerivedInstances(EditorPackageSet& packages, const AssetIndex& index,
                                          AssetId material, usize limit,
                                          Array<MaterialPlatformSubject>& out) noexcept {
    // 아래를 볼 에셋이다. 본 것도 남겨 두어 자기를 조상으로 둔 사슬에서 멈춘다.
    Array<AssetId> parents(out.GetAllocator());
    if (auto added = parents.TryPushBack(material); !added) {
        return added;
    }

    usize found = 0;
    Array<MaterialHierarchyItem> children(out.GetAllocator());
    for (usize next = 0; next < parents.Size(); ++next) {
        const AssetId parent = parents[next];
        if (auto read = ReadMaterialInstancesOf(packages, index, parent, children); !read) {
            return read;
        }

        for (MaterialHierarchyItem& child : children) {
            if (found == limit) {
                return Result<void>::Success();
            }

            const Result<bool> isOwn = HasOwnShaders(packages, index, child.asset);
            if (!isOwn) {
                Log::Warning(LogEditorMaterial,
                             "The material instance {Asset} could not be read ({Error})",
                             child.asset, ErrorCodeName(isOwn.Error()));
                continue;
            }

            if (!isOwn.Value()) {
                Result<void> kept = parents.Contains(child.asset)
                                        ? Result<void>::Success()
                                        : parents.TryPushBack(child.asset);
                if (!kept) {
                    return kept;
                }

                continue;
            }

            MaterialPlatformSubject subject(out.GetAllocator());
            subject.asset = child.asset;
            subject.name = Move(child.name);
            if (auto added = out.TryPushBack(Move(subject)); !added) {
                return added;
            }

            ++found;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
