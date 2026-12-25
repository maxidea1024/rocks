#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialDependencies.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <MaterialCook/MaterialCookReference.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialTranslationPrepared.h>

namespace rocks::editor {

Result<void> MaterialDependencies::Track(const EditorPackageSet& packages,
                                         const MaterialTranslationPrepared& prepared) noexcept {
    seen_.Clear();
    for (const MaterialCookReference& reference : prepared.Sources().References()) {
        // 역할만 다른 같은 에셋이 잇달아 올 수 있다. 두 번 보아도 답은 같다.
        if (auto stamped = seen_.TryPushBack(StampEditorPackage(packages, reference.asset));
            !stamped) {
            return stamped;
        }
    }

    // 함수 인스턴스의 부모와 컬렉션의 base는 참조 선언에 없다.
    for (const AssetId& base : prepared.Sources().BaseAssets()) {
        if (auto stamped = seen_.TryPushBack(StampEditorPackage(packages, base)); !stamped) {
            return stamped;
        }
    }

    return Result<void>::Success();
}

Result<void> MaterialDependencies::Track(const EditorPackageSet& packages,
                                         Span<const AssetId> assets) noexcept {
    seen_.Clear();
    for (const AssetId& asset : assets) {
        bool isKnown = false;
        for (const EditorPackageStamp& seen : seen_) {
            isKnown = isKnown || seen.id == asset;
        }

        if (isKnown) {
            continue;
        }

        if (auto stamped = seen_.TryPushBack(StampEditorPackage(packages, asset)); !stamped) {
            return stamped;
        }
    }

    return Result<void>::Success();
}

void MaterialDependencies::Refresh(const EditorPackageSet& packages) noexcept {
    for (EditorPackageStamp& seen : seen_) {
        seen = StampEditorPackage(packages, seen.id);
    }
}

bool MaterialDependencies::HasChanges(const EditorPackageSet& packages) const noexcept {
    for (const EditorPackageStamp& seen : seen_) {
        if (!SameEditorPackageContent(seen, StampEditorPackage(packages, seen.id))) {
            return true;
        }
    }

    return false;
}

bool MaterialDependencies::HasChanges(const EditorPackageSet& packages,
                                      const Delegate<bool(AssetId)>& isHeld) const noexcept {
    bool changed = false;
    for (const EditorPackageStamp& seen : seen_) {
        if (SameEditorPackageContent(seen, StampEditorPackage(packages, seen.id))) {
            continue;
        }

        if (isHeld.IsBound() && isHeld.Execute(seen.id)) {
            return false;
        }

        changed = true;
    }

    return changed;
}

bool MaterialDependencies::HasHeld(const Delegate<bool(AssetId)>& isHeld) const noexcept {
    if (!isHeld.IsBound()) {
        return false;
    }

    for (const EditorPackageStamp& seen : seen_) {
        if (isHeld.Execute(seen.id)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
