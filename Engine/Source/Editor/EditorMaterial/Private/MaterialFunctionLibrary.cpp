#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialFunctionLibrary.h"

#include "EditorMaterialLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialFunctionLibraryTags.h>
#include <MaterialSchema/MaterialGraphTypes.h>
#include <MaterialSchema/MaterialPinType.h>
#include <Object/NativeClass.h>

namespace rocks::editor {

namespace {

static_assert(material::MaterialPinTypeCount <= 64, "function input types do not fit in a mask");

// 분류가 없는 함수의 분류다(UE "UncategorizedMaterialFunction"). 항목 글은 StringView라 번역 문구를
// 담지 못한다(노드 이름·분류와 같은 원문이다).
constexpr StringView UncategorizedFunction = "Uncategorized";
constexpr StringView FunctionToolTipLocation = "Location: ";
constexpr StringView FunctionPathSeparator = "/";

constexpr uint64 FunctionInputBit(material::MaterialPinType type) noexcept {
    return uint64{1} << static_cast<uint32>(type);
}

} // namespace

Result<void> MaterialFunctionLibrary::CollectCallers(Array<AssetId>& out) const noexcept {
    if (edited_.IsNull()) {
        return Result<void>::Success();
    }

    if (auto added = out.TryPushBack(edited_); !added) {
        return added;
    }

    const TypeId function = ObjectTypeIdOf<MaterialFunction>();
    const TypeId instance = ObjectTypeIdOf<MaterialFunctionInstance>();
    Array<const AssetIndexEntry*> referencers(allocator_);
    for (usize at = 0; at < out.Size(); ++at) {
        referencers.Clear();
        if (auto listed = index_.Referencers(out[at], AllDependencyKinds, referencers); !listed) {
            return listed;
        }

        for (const AssetIndexEntry* entry : referencers) {
            // 머티리얼은 부를 수 없다.
            if ((entry->type != function && entry->type != instance) || out.Contains(entry->id)) {
                continue;
            }

            if (auto added = out.TryPushBack(AssetId(entry->id)); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<bool> MaterialFunctionLibrary::Refresh() noexcept {
    Array<AssetId> callers(allocator_);
    if (auto collected = CollectCallers(callers); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    Array<Item> next(allocator_);
    const TypeId function = ObjectTypeIdOf<MaterialFunction>();
    for (usize index = 0; index < index_.Count(); ++index) {
        const AssetIndexEntry& entry = index_.At(index);
        // 같은 id가 둘이면 어느 함수를 부를지 정할 수 없다.
        if (entry.type != function || entry.duplicateId || callers.Contains(entry.id)) {
            continue;
        }

        if (auto added = AddFunction(entry, next); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    if (next == items_) {
        return Result<bool>::Success(false);
    }

    previous_ = Move(items_);
    items_ = Move(next);
    return Result<bool>::Success(true);
}

Result<void> MaterialFunctionLibrary::AddFunction(const AssetIndexEntry& entry,
                                                  Array<Item>& out) const noexcept {
    bool listed = false;
    bool hasOutput = false;
    uint64 inputs = 0;
    StringView caption;
    StringView description;
    for (const PackageTag& tag : entry.tags) {
        const StringView key = tag.key.View();
        if (key == MaterialFunctionLibraryTagKey) {
            listed = true;
        } else if (key == MaterialFunctionCaptionTagKey) {
            caption = tag.value.View();
        } else if (key == MaterialFunctionDescriptionTagKey) {
            description = tag.value.View();
        } else if (key == MaterialFunctionOutputTagKey) {
            hasOutput = true;
        } else if (key == MaterialFunctionInputTagKey) {
            // 모르는 이름은 더 새 판이 남긴 타입이다. 그 입력으로는 고르지 않는다.
            if (const auto type = material::FindMaterialPinType(tag.value.View())) {
                inputs |= FunctionInputBit(*type);
            }
        }
    }

    if (!listed) {
        return Result<void>::Success();
    }

    bool categorized = false;
    for (const PackageTag& tag : entry.tags) {
        if (tag.key.View() != MaterialFunctionCategoryTagKey) {
            continue;
        }

        categorized = true;
        if (auto added =
                AddItem(entry, tag.value.View(), caption, description, inputs, hasOutput, out);
            !added) {
            return added;
        }
    }

    return categorized ? Result<void>::Success()
                       : AddItem(entry, UncategorizedFunction, caption, description, inputs,
                                 hasOutput, out);
}

Result<void> MaterialFunctionLibrary::AddItem(const AssetIndexEntry& entry, StringView category,
                                              StringView caption, StringView description,
                                              uint64 inputs, bool hasOutput,
                                              Array<Item>& out) const noexcept {
    // 논리 경로 "/Game/Dir/Name"을 폴더 "Game/Dir"과 이름으로 나눈다.
    const StringView path = entry.path.View();
    const usize separator = path.Find(FunctionPathSeparator, StringComparison::CaseSensitive,
                                      StringSearchDirection::FromEnd);
    if (separator == StringView::NotFound || separator == 0) {
        // 한 항목 때문에 목록 전체를 잃지 않는다. 색인이 바뀔 때마다 다시 읽으므로 한 번만 남긴다.
        for (const AssetId& logged : loggedFolderless_) {
            if (logged == entry.id) {
                return Result<void>::Success();
            }
        }

        Log::Warning(LogEditorMaterial,
                     "The material function '{Path}' has no folder; it is not listed", path);
        return loggedFolderless_.TryPushBack(entry.id);
    }

    const StringView folder = path.SliceBytes(1, separator - 1);
    const StringView assetName = path.SliceBytes(separator + 1, path.ByteCount() - separator - 1);
    Item item(allocator_);
    item.asset = entry.id;
    item.inputs = inputs;
    item.hasOutput = hasOutput;
    Result<void> written = item.category.TryAssign(category);
    if (written) {
        written = item.name.TryAssign(caption.IsEmpty() ? assetName : caption);
    }

    if (written) {
        written = item.toolTip.TryAppend(FunctionToolTipLocation);
    }

    if (written) {
        written = item.toolTip.TryAppend(folder);
    }

    if (written && !description.IsEmpty()) {
        written = item.toolTip.TryAppend("\n");
        if (written) {
            written = item.toolTip.TryAppend(description);
        }
    }

    if (!written) {
        return written;
    }

    return out.TryPushBack(Move(item));
}

Result<void> MaterialFunctionLibrary::AppendItem(const Item& item, Name callType,
                                                 Array<nodegraph::GraphActionEntry>& out) noexcept {
    nodegraph::GraphActionEntry entry;
    entry.kind = nodegraph::GraphActionKind::NodeType;
    entry.displayName = item.name.View();
    entry.category = item.category.View();
    entry.tooltip = item.toolTip.View();
    entry.nodeType = callType;
    entry.hostItem = item.asset.value;
    entry.order = static_cast<uint32>(out.Size());
    return out.TryPushBack(entry);
}

Result<void>
MaterialFunctionLibrary::AppendAll(Name callType,
                                   Array<nodegraph::GraphActionEntry>& out) const noexcept {
    for (const Item& item : items_) {
        if (auto added = AppendItem(item, callType, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void>
MaterialFunctionLibrary::AppendConnectable(Name callType, nodegraph::PinTypeId pinType,
                                           nodegraph::PinDirection direction,
                                           Array<nodegraph::GraphActionEntry>& out) const noexcept {
    // 핀과 이을 수 있는 입력 타입이다(출력 핀에서 끌 때).
    uint64 accepted = 0;
    for (uint32 type = 0; type < material::MaterialPinTypeCount; ++type) {
        const auto input = static_cast<material::MaterialPinType>(type);
        if (material::CanConnectMaterialPinTypes(pinType, ToPinTypeId(input))) {
            accepted |= FunctionInputBit(input);
        }
    }

    const bool fromOutput = direction == nodegraph::PinDirection::Output;
    for (const Item& item : items_) {
        // 출력의 타입은 번역 때 정해지므로 출력이 있으면 어느 입력과도 잇는다.
        if (fromOutput ? (item.inputs & accepted) == 0 : !item.hasOutput) {
            continue;
        }

        if (auto added = AppendItem(item, callType, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
