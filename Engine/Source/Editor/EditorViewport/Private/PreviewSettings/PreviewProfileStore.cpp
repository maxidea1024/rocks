#include "PreviewProfileStore.h"

#include "PreviewProfileEdits.h"

#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <EditorViewport/AssetPreviewSettings.h>
#include <EditorViewport/PreviewRigState.h>

namespace rocks::editor {

void PreviewProfileStore::Start(OpenHook&& open) noexcept {
    open_ = Move(open);
}

void PreviewProfileStore::Release() noexcept {
    editing_ = nullptr;
    settings_ = nullptr;
    open_ = {};
}

Result<SettingsSectionEditing*>
PreviewProfileStore::Open(config::ConfigContext& settings) noexcept {
    using Opened = Result<SettingsSectionEditing*>;
    if (!open_.IsBound()) {
        return Opened::Failure(ErrorCode::NotReady);
    }

    if (!editing_ || settings_ != &settings) {
        editing_ = nullptr;
        auto opened = open_.Execute(settings);
        if (!opened) {
            return Opened::Failure(opened.Error());
        }

        editing_ = Move(opened.Value());
        settings_ = &settings;
    }

    editing_->Flush();
    return Opened::Success(editing_.Get());
}

Result<void> PreviewProfileStore::StoreRig(config::ConfigContext& settings,
                                           const PreviewRigState& rig) noexcept {
    auto editing = Open(settings);
    if (!editing) {
        return Result<void>::Failure(editing.Error());
    }

    if (auto set = PreviewProfileEdits(allocator_, *editing.Value()).SetRig(rig); !set) {
        return set;
    }

    // 파일 쓰기는 편집을 확정한 뒤의 일이라 SetRig는 그 실패를 모른다.
    const AssetPreviewProfile* saved = ConfiguredPreviewProfile(&settings);
    return saved == nullptr || IsSamePreviewRig(PreviewRigOf(*saved), NormalizePreviewRig(rig))
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::IoError);
}

Result<void> PreviewProfileStore::Select(config::ConfigContext& settings, usize index) noexcept {
    auto editing = Open(settings);
    if (!editing) {
        return Result<void>::Failure(editing.Error());
    }

    if (auto selected = PreviewProfileEdits(allocator_, *editing.Value()).Select(index);
        !selected) {
        return selected;
    }

    const AssetPreviewSettings* saved = FindPreviewSettings(&settings);
    return saved != nullptr && SelectedPreviewProfileIndex(*saved) == index
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::IoError);
}

} // namespace rocks::editor
