#include "EditedFontSource.h"

#include "EditorFontLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <UiWindowHost/Text/FontText.h>

// Docs/Design/Font 17.9절.
namespace rocks::editor {

EditedFontSource::EditedFontSource(Allocator& allocator) noexcept
    : allocator_(allocator), rows_(allocator) {
}

EditedFontSource::~EditedFontSource() noexcept = default;

Result<ui::UiFontSourceId> EditedFontSource::Attach(ui::FontText& text) noexcept {
    if (windows_ != 0) {
        if (text_ != &text) {
            return Result<ui::UiFontSourceId>::Failure(ErrorCode::InvalidArgument);
        }

        ++windows_;
        return Result<ui::UiFontSourceId>::Success(id_);
    }

    auto added = text.AddFontSource(*this);
    if (!added) {
        return added;
    }

    text_ = &text;
    id_ = added.Value();
    windows_ = 1;
    return added;
}

void EditedFontSource::Detach() noexcept {
    if (windows_ == 0) {
        Log::Error(LogEditorFont, "The edited font source was detached more often than attached");
        return;
    }

    if (--windows_ != 0) {
        return;
    }

    ui::FontText* const text = text_;
    text_ = nullptr;
    text->RemoveFontSource(id_);
    id_ = ui::UiFontSourceId::None;
}

Result<void> EditedFontSource::SetRow(ui::UiAssetKey key, const text::FontFaceDesc& face) noexcept {
    if (key.IsNull() || !face.data) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindOrAddRow(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Row& row = *found.Value();
    row.isKept = true;
    if (row.state.status == ui::UiAssetStatus::Ready && row.entry[0].face == face) {
        return Result<void>::Success();
    }

    row.entry[0] = {.name = "Regular", .face = face};
    row.spec = {.defaultTypeface = row.entry};
    row.state = {.status = ui::UiAssetStatus::Ready, .spec = &row.spec, .version = ++revision_};
    return Result<void>::Success();
}

void EditedFontSource::RemoveRow(ui::UiAssetKey key) noexcept {
    if (Row* const row = FindRow(key)) {
        row->isKept = false;
        DropIfUnused(key);
    }
}

Result<void> EditedFontSource::Acquire(ui::UiAssetKey key) noexcept {
    // 정하지 않은 key도 받는다. 글꼴이 없는 것은 오류가 아니라 Failed 상태다.
    auto found = FindOrAddRow(key);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    ++found.Value()->uses;
    return Result<void>::Success();
}

void EditedFontSource::Release(ui::UiAssetKey key) noexcept {
    Row* const row = FindRow(key);
    if (row == nullptr || row->uses == 0) {
        Log::Error(LogEditorFont, "An edited font was released more often than it was acquired");
        return;
    }

    --row->uses;
    DropIfUnused(key);
}

ui::UiFontState EditedFontSource::Find(ui::UiAssetKey key) const noexcept {
    const Row* const row = FindRow(key);
    return row != nullptr && row->uses != 0 ? row->state
                                            : ui::UiFontState{.status = ui::UiAssetStatus::Failed};
}

EditedFontSource::Row* EditedFontSource::FindRow(ui::UiAssetKey key) const noexcept {
    for (const UniquePtr<Row>& row : rows_) {
        if (row->key == key) {
            return row.Get();
        }
    }

    return nullptr;
}

Result<EditedFontSource::Row*> EditedFontSource::FindOrAddRow(ui::UiAssetKey key) noexcept {
    if (Row* const row = FindRow(key)) {
        return Result<Row*>::Success(row);
    }

    auto made = UniquePtr<Row>::TryMake(allocator_);
    if (!made) {
        return Result<Row*>::Failure(made.Error());
    }

    Row* const row = made.Value().Get();
    row->key = key;
    row->state.status = ui::UiAssetStatus::Failed;
    if (auto added = rows_.TryPushBack(Move(made.Value())); !added) {
        return Result<Row*>::Failure(added.Error());
    }

    return Result<Row*>::Success(row);
}

void EditedFontSource::DropIfUnused(ui::UiAssetKey key) noexcept {
    for (usize index = 0; index < rows_.Size(); ++index) {
        const Row& row = *rows_[index];
        if (row.key == key && row.uses == 0 && !row.isKept) {
            (void)rows_.TryRemoveAt(index);
            return;
        }
    }
}

} // namespace rocks::editor
