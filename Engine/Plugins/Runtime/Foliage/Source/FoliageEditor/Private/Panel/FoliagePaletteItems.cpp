#include "FoliagePaletteItems.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/FoliageToolTypes.h"
#include "FoliageAssetEntry.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>

namespace rocks {

namespace {

// 대소문자를 무시한 이름의 차례다. 같으면 키의 차례라 늘 같은 자리에 있다.
int CompareItems(const FoliagePaletteItem& a, const FoliagePaletteItem& b) noexcept {
    const int names = CompareIgnoringAsciiCase(a.name.View(), b.name.View());
    if (names != 0) {
        return names;
    }

    return a.key < b.key ? -1 : (a.key > b.key ? 1 : 0);
}

// 이름과 클래스, 저장하지 않은 것이 있는지를 채운다. 오류: 할당 실패.
Result<void> DescribeAsset(FoliagePaletteItem& item, editor::EditorAssetSession* assets) noexcept {
    const AssetIndexEntry* const entry = FindFoliageAsset(assets, item.type);
    const EditorPackageInfo* const package =
        assets != nullptr && assets->IsOpen() ? assets->Packages().Find(item.type) : nullptr;
    item.isDirty = package != nullptr && package->dirty;
    if (entry != nullptr) {
        item.assetClass = entry->type;
        return item.name.TryAssign(FoliageAssetName(entry->path.View()));
    }

    // 아직 저장하지 않은 에셋은 색인에 없다.
    item.isBroken |= package == nullptr;
    return package != nullptr ? item.name.TryAssign(FoliageAssetName(package->logicalPath.View()))
                              : Result<void>::Success();
}

} // namespace

Result<void> FoliagePaletteItems::SetSearch(StringView text) noexcept {
    String next(FoliageAllocator());
    if (auto copied = next.TryAssign(text.TrimAscii()); !copied) {
        return copied;
    }

    search_ = Move(next);
    return Result<void>::Success();
}

Result<void> FoliagePaletteItems::Update(const FoliageToolTypes& types,
                                         editor::EditorAssetSession* assets) noexcept {
    Array<FoliagePaletteItem> next(FoliageAllocator());
    usize placed = 0;
    usize stale = 0;
    for (usize index = 0; index < types.Count(); ++index) {
        const FoliageToolType& type = types.At(index);
        placed += type.placed;
        stale += type.staleActors > 0 ? 1 : 0;
        FoliagePaletteItem item;
        item.type = type.type.asset;
        item.placed = type.placed;
        item.staleActors = type.staleActors;
        item.isEnabled = type.isEnabled;
        item.isActor = type.isActor;
        item.isBroken = type.problem != ErrorCode::None && type.problem != ErrorCode::NotReady;
        if (auto described = DescribeAsset(item, assets); !described) {
            return described;
        }

        if (!search_.IsEmpty() && !item.name.View().Contains(search_.View())) {
            continue;
        }

        const auto key = KeyOf(item.type);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        item.key = key.Value();
        if (auto added = next.TryPushBack(Move(item)); !added) {
            return added;
        }
    }

    next.Sort([this](const FoliagePaletteItem& a, const FoliagePaletteItem& b) noexcept {
        return isDescending_ ? CompareItems(b, a) < 0 : CompareItems(a, b) < 0;
    });
    shown_ = Move(next);
    typeCount_ = types.Count();
    placedCount_ = placed;
    staleTypeCount_ = stale;
    return Result<void>::Success();
}

const FoliagePaletteItem* FoliagePaletteItems::Find(uint64 key) const noexcept {
    for (const FoliagePaletteItem& item : shown_) {
        if (item.key == key) {
            return &item;
        }
    }

    return nullptr;
}

const FoliagePaletteItem* FoliagePaletteItems::Find(const AssetId& type) const noexcept {
    for (const FoliagePaletteItem& item : shown_) {
        if (item.type == type) {
            return &item;
        }
    }

    return nullptr;
}

Result<uint64> FoliagePaletteItems::KeyOf(const AssetId& type) noexcept {
    for (usize index = 0; index < known_.Size(); ++index) {
        if (known_[index] == type) {
            return Result<uint64>::Success(index + 1);
        }
    }

    auto added = known_.TryPushBack(type);
    return added ? Result<uint64>::Success(known_.Size()) : Result<uint64>::Failure(added.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
