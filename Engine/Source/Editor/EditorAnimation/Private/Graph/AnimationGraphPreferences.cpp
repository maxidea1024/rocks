#include "AnimationGraphPreferences.h"

#include <Core/Text/StringView.h>
#include <EditorAnimation/AnimationGraphUserSettings.generated.h>

namespace rocks::editor {

namespace animation_graph_preferences {

// 설정 필드의 사용자 층 경로다(AnimationGraphUserSettings의 Settings 지정자, 필드 이름과 같다).
constexpr StringView WatchSelectedNodesTarget = "Editor.AnimationGraph.watchSelectedNodes";

} // namespace animation_graph_preferences

Result<void> AnimationGraphPreferences::SetWatchesSelectedNodes(bool watches) noexcept {
    if (Values().watchSelectedNodes == watches) {
        return Result<void>::Success();
    }

    if (!writer_.IsAttached()) {
        own_.watchSelectedNodes = watches;
        return Result<void>::Success();
    }

    return writer_.Write(animation_graph_preferences::WatchSelectedNodesTarget,
                         watches ? StringView("true") : StringView("false"));
}

Result<void> AnimationGraphPreferences::Attach(config::ConfigContext& config,
                                               platform::FileSystem& files) noexcept {
    auto value = writer_.Attach(config, files, GeneratedType<AnimationGraphUserSettings>::Id());
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    attached_ = static_cast<const AnimationGraphUserSettings*>(value.Value());
    return Result<void>::Success();
}

void AnimationGraphPreferences::Detach() noexcept {
    if (attached_ != nullptr) {
        own_ = *attached_;
    }

    writer_.Detach();
    attached_ = nullptr;
}

} // namespace rocks::editor
