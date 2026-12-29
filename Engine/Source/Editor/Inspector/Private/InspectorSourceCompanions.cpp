#include "InspectorLog.h"
#include "InspectorSource.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <ToolElements/PropertyGrid/PropertyGridItem.h>

// 행의 짝이다(Docs/Design/RocksStrata 29.8절 ST6d23 STD418).
namespace rocks::editor {

Result<void> InspectorSource::SetCompanion(uint64 key,
                                           UniquePtr<InspectorRowCompanion> companion) noexcept {
    const InspectorNode* node = table_.Find(key);
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!companion) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Companion(key) != nullptr) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    return companions_.TryPushBack({.key = key,
                                    .type = node->value,
                                    .place = ElementPlace(*node),
                                    .companion = Move(companion)});
}

InspectorRowCompanion* InspectorSource::Companion(uint64 key) const noexcept {
    for (const RowCompanion& entry : companions_) {
        if (entry.key == key) {
            return entry.companion.Get();
        }
    }

    return nullptr;
}

bool InspectorSource::ShowsSameTargets(const InspectorTargets& targets) const noexcept {
    if (document_ == nullptr || targets.document != document_ ||
        targets.objects.Size() != targets_.Size()) {
        return false;
    }

    for (usize index = 0; index < targets_.Size(); ++index) {
        if (targets.objects[index] != targets_[index]) {
            return false;
        }
    }

    return true;
}

uint64 InspectorSource::ElementPlace(const InspectorNode& row) const noexcept {
    uint64 place = 0;
    const InspectorNode* node = &row;
    while (node != nullptr) {
        const InspectorNode* container = ContainerOf(*node);
        const ValueKind kind =
            container != nullptr ? container->field->value.kind : ValueKind::StaticArray;
        if (kind == ValueKind::Set || kind == ValueKind::Map) {
            const Span<const uint8> wire = table_.LastKey(*node).wire;
            place =
                HashCombine(place, HashStringBytes(StringView(
                                       reinterpret_cast<const char*>(wire.Data()), wire.Size())));
        } else if (kind != ValueKind::StaticArray) {
            place = HashCombine(place, container->count);
        }

        for (usize index = 0;
             node->pathCustom != InspectorNoCustom && index < table_.pathArrays.Size(); ++index) {
            const InspectorPathArray& array = table_.pathArrays[index];
            if (array.custom == node->pathCustom) {
                place = HashCombine(place, array.counts);
            }
        }

        node = node->parent != InspectorNoNode ? &table_.nodes[node->parent] : nullptr;
    }

    return place;
}

void InspectorSource::DropCompanions() noexcept {
    // 부수는 동안 이 목록을 다시 볼 수 있어 먼저 비운다.
    const Array<RowCompanion> dropped = Move(companions_);
    companions_ = Array<RowCompanion>(allocator_);
}

void InspectorSource::DropLostCompanions() noexcept {
    for (usize index = companions_.Size(); index > 0; --index) {
        if (index > companions_.Size()) {
            continue;
        }

        const RowCompanion& entry = companions_[index - 1];
        const InspectorNode* node = table_.Find(entry.key);
        if (node != nullptr && node->value.kind == entry.type.kind &&
            node->value.type == entry.type.type && ElementPlace(*node) == entry.place) {
            continue;
        }

        const RowCompanion dropped = Move(companions_[index - 1]);
        // 범위 안 번호라 실패하지 않는다.
        (void)companions_.TryRemoveAt(index - 1);
    }
}

void InspectorSource::RefreshCompanions() noexcept {
    for (usize index = 0; index < companions_.Size(); ++index) {
        const uint64 key = companions_[index].key;
        ui::PropertyGridItem item;
        if (key == dragKey_ || !Describe(key, item)) {
            continue;
        }

        const FieldHandle handle(*this, key);
        auto refreshed = companions_[index].companion->Refresh(
            {.handle = handle, .item = item, .allocator = allocator_, .ui = ui_});
        if (!refreshed) {
            const InspectorNode* node = table_.Find(key);
            Log::Warning(LogInspector,
                         "The Inspector could not refresh the parts of {Field} ({Error})",
                         node != nullptr ? node->persistId.View() : StringView(),
                         ErrorCodeName(refreshed.Error()));
        }
    }
}

} // namespace rocks::editor
