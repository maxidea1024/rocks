#include "EditorWindowSize.h"

#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Panels/PanelRegistry.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace {

// 작업 영역에서 창이 차지하는 몫이다(UE MainFrameModule.cpp CenterScale 0.65).
constexpr float EditorWindowWorkAreaShare = 0.65f;

} // namespace

Vec2 EditorWindowSizeFor(const IntRect& workArea, float dpiScale) noexcept {
    const float share = EditorWindowWorkAreaShare / dpiScale;
    return {math::Round(static_cast<float>(workArea.max.x - workArea.min.x) * share),
            math::Round(static_cast<float>(workArea.max.y - workArea.min.y) * share)};
}

Vec2 EditorWindowSize(const platform::Window& window) noexcept {
    auto workArea = window.WorkAreaAt({0, 0});
    if (workArea) {
        return EditorWindowSizeFor(workArea.Value(), window.DpiScale());
    }

    if (workArea.Error() != ErrorCode::Unsupported) {
        Log::Warning(LogEditorFramework,
                     "The monitor work area could not be read ({Error}); the window opens at its "
                     "default size",
                     ErrorCodeName(workArea.Error()));
    }

    return PanelDefaultWindowSize;
}

} // namespace rocks::editor
