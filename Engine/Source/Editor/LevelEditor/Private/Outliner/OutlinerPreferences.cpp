#include "OutlinerPreferences.h"

#include <LevelEditor/OutlinerUserSettings.generated.h>

namespace rocks::editor {

namespace {

constexpr StringView HideEmptyFoldersTarget = "Editor.Outliner.hideEmptyFolders";

} // namespace

Result<void> OutlinerPreferences::SetHideEmptyFolders(bool hide) noexcept {
    if (Values().hideEmptyFolders == hide) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.hideEmptyFolders = hide;
        return Result<void>::Success();
    }

    return writer_.Write(HideEmptyFoldersTarget, hide ? "true" : "false");
}

Result<void> OutlinerPreferences::Attach(config::ConfigContext& config,
                                         platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<OutlinerUserSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const OutlinerUserSettings*>(value.Value());
    return Result<void>::Success();
}

void OutlinerPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
