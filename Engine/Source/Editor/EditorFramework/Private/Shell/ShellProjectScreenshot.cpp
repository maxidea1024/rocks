#include "ShellProjectScreenshot.h"

#include "../Projects/ProjectPicture.h"
#include "ShellLevels.h"

#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellExtensions.h>

#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <UiCore/Rendering/UiRenderer.h>

namespace rocks::editor {

Result<bool> SaveProjectScreenshot(Allocator& allocator, StringView descriptor,
                                   const ProjectScreenshotParts& parts) noexcept {
    if (descriptor.IsEmpty() || !parts.levels.Session().IsOpen()) {
        return Result<bool>::Success(false);
    }

    const ui::UiTextureId target = parts.extensions.ActiveViewportTarget();
    if (target == ui::NoUiTexture) {
        return Result<bool>::Success(false);
    }

    auto own = HasOwnProjectPicture(parts.files, allocator, descriptor);
    if (!own || own.Value()) {
        return own ? Result<bool>::Success(false) : Move(own);
    }

    auto size = parts.renderer.DescribeTexture(target);
    if (!size) {
        return Result<bool>::Failure(size.Error());
    }

    Array<uint8> rgba(allocator);
    if (auto captured = parts.scenes.CaptureRenderTarget(target, rgba); !captured) {
        return Result<bool>::Failure(captured.Error());
    }

    auto written = WriteProjectScreenshot(parts.files, allocator, descriptor, rgba.View(),
                                          size.Value().width, size.Value().height);
    return written ? Result<bool>::Success(true) : Result<bool>::Failure(written.Error());
}

} // namespace rocks::editor
