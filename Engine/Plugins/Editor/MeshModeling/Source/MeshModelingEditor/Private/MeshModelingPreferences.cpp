#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshModelingPreferences.h"

#include <MeshModelingEditor/MeshModelingUserSettings.generated.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

// 설정 필드의 사용자 층 경로다(MeshModelingUserSettings의 Settings 지정자와 같다).
constexpr StringView EditingToolsTarget = "Editor.MeshModeling.editingTools";

} // namespace

Result<void> MeshModelingPreferences::SetEditingTools(bool on) noexcept {
    if (EditingTools() == on) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.editingTools = on;
        return Result<void>::Success();
    }

    return writer_.Write(EditingToolsTarget, on ? StringView("true") : StringView("false"));
}

Result<void> MeshModelingPreferences::Attach(config::ConfigContext& config) noexcept {
    auto value = writer_.Attach(config, platform::PhysicalFileSystem(),
                                GeneratedType<MeshModelingUserSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const MeshModelingUserSettings*>(value.Value());
    return Result<void>::Success();
}

void MeshModelingPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
