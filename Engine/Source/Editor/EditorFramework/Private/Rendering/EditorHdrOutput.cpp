#include "EditorHdrOutput.h"

#include <Core/Diagnostics/Log.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <Renderer/RendererSettings.h>
#include <UiCore/Rendering/UiRenderer.h>
#include <UiRender/UiHdrSettings.h>

namespace rocks::editor {

void UpdateEditorHdrOutput(ui::UiRenderer& renderer) noexcept {
    // 에디터 창은 scRGB다(UE). 여러 앱 창과 겹쳐 보일 때 OS 합성이 색을 다시 풀지 않아도 된다.
    const ui::UiHdrOutputSettings settings = ui::ReadUiHdrOutput(
        render::HdrOutputSetting(), render::HdrPaperWhiteSetting(), ui::UiHdrEncoding::ScRgb);
    static bool reported = false;
    if (auto applied = renderer.SetHdrOutput(settings); !applied && !reported) {
        reported = true;
        Log::Warning(LogEditorFramework,
                     "The high dynamic range settings of the editor windows could not be applied: "
                     "{Error}",
                     ErrorCodeName(applied.Error()));
    }
}

} // namespace rocks::editor
