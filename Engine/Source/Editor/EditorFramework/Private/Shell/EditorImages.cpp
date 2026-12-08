#include "EditorImages.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <UiRender/VectorImageAtlas.h>

namespace rocks::editor {

namespace {

// 엔진 폴더 경로 버퍼 크기다(EngineUiImages와 같다).
constexpr usize EnginePathBytes = 1024;

} // namespace

Result<usize> RegisterEditorImages(ui::VectorImageAtlas& atlas) noexcept {
    char engine[EnginePathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        Log::Warning(LogEditorFramework,
                     "The engine directory was not found; editor images are not registered");
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const usize length = found.Value();
    if (length + 1 + EditorIconDirectory.ByteCount() + 1 > EnginePathBytes) {
        Log::Warning(LogEditorFramework, "The editor image directory under {Engine} is too long",
                     StringView(engine, length));
        return Result<usize>::Failure(ErrorCode::Overflow);
    }

    char path[EnginePathBytes] = {};
    usize at = 0;
    for (usize index = 0; index < length; ++index) {
        path[at++] = engine[index];
    }

    path[at++] = '/';
    for (const char byte : EditorIconDirectory) {
        path[at++] = byte;
    }

    auto registered = atlas.RegisterDirectory(platform::PhysicalFileSystem(), StringView(path, at));
    if (!registered) {
        Log::Warning(LogEditorFramework,
                     "Editor images in {Directory} could not be registered ({Error}); panels show "
                     "no icons",
                     StringView(path, at), ErrorCodeName(registered.Error()));
    }

    return registered;
}

} // namespace rocks::editor
