#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialHierarchy.h"

#include "../EditorMaterialLog.h"
#include "../Functions/MaterialFunctionInstanceSettings.h"
#include "MaterialInstanceAssets.h"
#include "MaterialInstancePreview.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Material/MaterialInstanceParameters.h>
#include <Material/MaterialInstanceTags.h>
#include <NodeGraph/GraphNameOrder.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace {

Result<void> PushHierarchyItem(const AssetIndexEntry& entry,
                               Array<MaterialHierarchyItem>& out) noexcept {
    MaterialHierarchyItem item(out.GetAllocator());
    item.asset = entry.id;
    item.type = entry.type;
    auto path = ParseLogicalPath(out.GetAllocator(), entry.path.View());
    if (!path && path.Error() == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(path.Error());
    }

    if (auto named = item.name.TryAssign(path ? path.Value().Name() : entry.path.View()); !named) {
        return named;
    }

    return out.TryPushBack(Move(item));
}

// 저장한 파일의 부모다. 태그가 없으면 빈 Optional이다.
Optional<AssetId> SavedParentOf(const AssetIndexEntry& entry) noexcept {
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != MaterialParentTagKey) {
            continue;
        }

        if (const Result<Guid> parsed = TryParseGuid(tag.value.View())) {
            return AssetId{parsed.Value()};
        }
    }

    return {};
}

// 머티리얼과 함수에서 서로 다른 것이다.
struct HierarchyFamily {
    TypeId instanceType{};
    // 인스턴스가 부모를 가리키는 의존의 종류다.
    PackageDependencyKind parentKind = PackageDependencyKind::Hard;
};

HierarchyFamily FamilyOf(TypeId type) noexcept {
    const TypeId functionInstance = ObjectTypeIdOf<MaterialFunctionInstance>();
    const bool isFunction = type == functionInstance || type == ObjectTypeIdOf<MaterialFunction>();
    return isFunction
               ? HierarchyFamily{functionInstance, PackageDependencyKind::Build}
               : HierarchyFamily{ObjectTypeIdOf<MaterialInstance>(), PackageDependencyKind::Hard};
}

// 이미 지나온 에셋인가다(고리를 이룬 사슬).
bool IsInChain(AssetId start, AssetId asset, const Array<MaterialHierarchyItem>& parents) noexcept {
    bool isFound = asset == start;
    for (const MaterialHierarchyItem& item : parents) {
        isFound = isFound || item.asset == asset;
    }

    return isFound;
}

Result<void> AddParents(EditorPackageSet& packages, const AssetIndex& index, AssetId asset,
                        Array<MaterialHierarchyItem>& out) noexcept {
    AssetId at = asset;
    for (usize depth = 0; depth < MaxMaterialInstanceChain; ++depth) {
        const Result<const AssetIndexEntry*> entry = index.FindById(at);
        if (!entry) {
            break;
        }

        // 여는 동안 색인이 바뀔 수 있어 먼저 담는다.
        const TypeId type = entry.Value()->type;
        const bool isInstance = type == FamilyOf(type).instanceType;
        const Result<AssetId> parent = isInstance ? ReadMaterialParentOf(packages, *entry.Value())
                                                  : Result<AssetId>::Success(AssetId{});
        if (!parent) {
            Log::Warning(LogEditorMaterial,
                         "The parent of the instance {Asset} could not be read ({Error})", at,
                         ErrorCodeName(parent.Error()));
        }

        if (!parent || parent.Value().IsNull() || IsInChain(asset, parent.Value(), out)) {
            break;
        }

        at = parent.Value();
        const Result<const AssetIndexEntry*> above = index.FindById(at);
        if (!above) {
            break;
        }

        if (auto added = PushHierarchyItem(*above.Value(), out); !added) {
            return added;
        }
    }

    // 맨 위가 먼저다.
    for (usize low = 0, high = out.Size(); low + 1 < high; ++low, --high) {
        MaterialHierarchyItem moved = Move(out[low]);
        out[low] = Move(out[high - 1]);
        out[high - 1] = Move(moved);
    }

    return Result<void>::Success();
}

// 부모를 읽어 볼 인스턴스인가다. 미리보기 사본과, 파일 없이 만든 파생 에셋(지형의 layer 조합)은
// 사용자가 만든 것이 아니라 뺀다.
bool IsListedInstance(const AssetIndexEntry& entry, TypeId instanceType) noexcept {
    return entry.type == instanceType && entry.copyOf.IsNull() && !entry.derived;
}

} // namespace

Result<void> ReadMaterialInstancesOf(EditorPackageSet& packages, const AssetIndex& index,
                                     AssetId asset, Array<MaterialHierarchyItem>& out) noexcept {
    out.Clear();
    const Result<const AssetIndexEntry*> parentEntry = index.FindById(asset);
    const HierarchyFamily family = FamilyOf(parentEntry ? parentEntry.Value()->type : TypeId{});
    const TypeId instanceType = family.instanceType;
    // 여는 동안 색인이 바뀔 수 있어 id로 옮겨 적는다.
    Array<AssetId> candidates(out.GetAllocator());
    Array<const AssetIndexEntry*> referencers(out.GetAllocator());
    if (auto listed = index.Referencers(asset, DependencyKindBit(family.parentKind), referencers);
        !listed) {
        return listed;
    }

    for (const AssetIndexEntry* entry : referencers) {
        if (!IsListedInstance(*entry, instanceType)) {
            continue;
        }

        if (auto added = candidates.TryPushBack(entry->id); !added) {
            return added;
        }
    }

    // 저장하지 않은 채로 부모를 이 에셋으로 바꾼 인스턴스다.
    for (usize number = 0; number < packages.Count(); ++number) {
        const AssetId id = packages.At(number).id;
        const Result<const AssetIndexEntry*> entry = index.FindById(id);
        if (!entry || !IsListedInstance(*entry.Value(), instanceType) || candidates.Contains(id)) {
            continue;
        }

        if (auto added = candidates.TryPushBack(id); !added) {
            return added;
        }
    }

    for (const AssetId id : candidates) {
        const Result<const AssetIndexEntry*> entry = index.FindById(id);
        if (!entry) {
            continue;
        }

        const Result<AssetId> parent = ReadMaterialParentOf(packages, *entry.Value());
        if (!parent) {
            Log::Warning(LogEditorMaterial,
                         "The parent of the instance {Asset} could not be read ({Error})", id,
                         ErrorCodeName(parent.Error()));
            continue;
        }

        const Result<const AssetIndexEntry*> found = index.FindById(id);
        if (parent.Value() != asset || !found) {
            continue;
        }

        if (auto added = PushHierarchyItem(*found.Value(), out); !added) {
            return added;
        }
    }

    algo::Sort(out.View(),
               [](const MaterialHierarchyItem& left, const MaterialHierarchyItem& right) noexcept {
                   return nodegraph::CompareNameText(left.name.View(), right.name.View()) < 0;
               });
    return Result<void>::Success();
}

Result<AssetId> ReadMaterialParentOf(EditorPackageSet& packages,
                                     const AssetIndexEntry& entry) noexcept {
    if (packages.Find(entry.id) == nullptr) {
        if (const Optional<AssetId> saved = SavedParentOf(entry)) {
            return Result<AssetId>::Success(*saved);
        }
    }

    // 여는 동안 색인이 바뀔 수 있어 먼저 읽는다.
    const bool isFunction = entry.type == ObjectTypeIdOf<MaterialFunctionInstance>();
    const Result<ObjectHandle> object = OpenMaterialAsset(packages, entry.id);
    if (!object) {
        return Result<AssetId>::Failure(object.Error());
    }

    return isFunction ? ReadFunctionInstanceParent(packages, object.Value())
                      : ReadMaterialInstanceParent(packages, object.Value());
}

Result<void> ReadMaterialHierarchy(EditorPackageSet& packages, const AssetIndex& index,
                                   AssetId asset, MaterialHierarchy& out) noexcept {
    out.parents.Clear();
    if (auto added = AddParents(packages, index, asset, out.parents); !added) {
        return added;
    }

    return ReadMaterialInstancesOf(packages, index, asset, out.instances);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
