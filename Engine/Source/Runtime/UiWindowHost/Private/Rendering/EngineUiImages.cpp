#include <UiWindowHost/Rendering/EngineUiImages.h>
#include <UiWindowHost/WindowHostLog.h>

#include <Core/Diagnostics/Log.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <UiRender/GeneratedUiImages.h>

namespace rocks::ui {

namespace {

// 경로 버퍼 크기와 엔진 폴더 기준 아이콘 폴더다.
constexpr usize PathBytes = 1024;
constexpr StringView IconDirectory = "Content/Ui/Icons";

} // namespace

Result<usize> RegisterEngineImageDirectory(VectorImageAtlas& atlas,
                                           StringView relativeDirectory) noexcept {
    char path[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(path, sizeof(path)));
    if (!found) {
        Log::Warning(LogUiWindowHost,
                     "The engine directory was not found; images in {Directory} are not "
                     "registered",
                     relativeDirectory);
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    usize length = found.Value();
    if (length + 1 + relativeDirectory.ByteCount() + 1 > PathBytes) {
        Log::Warning(LogUiWindowHost, "The image directory {Directory} under {Engine} is too long",
                     relativeDirectory, StringView(path, length));
        return Result<usize>::Failure(ErrorCode::Overflow);
    }

    path[length++] = '/';
    for (const char byte : relativeDirectory) {
        path[length++] = byte;
    }

    auto registered =
        atlas.RegisterDirectory(platform::PhysicalFileSystem(), StringView(path, length));
    if (!registered) {
        Log::Warning(LogUiWindowHost, "Images in {Directory} could not be registered: {Error}",
                     StringView(path, length), ErrorCodeName(registered.Error()));
    }

    return registered;
}

Result<usize> RegisterEngineUiImages(VectorImageAtlas& atlas) noexcept {
    auto registered = RegisterEngineImageDirectory(atlas, IconDirectory);
    if (!registered) {
        return registered;
    }

    auto generated = RegisterGeneratedUiImages(atlas);
    if (!generated) {
        Log::Warning(LogUiWindowHost, "Generated engine UI images could not be registered: {Error}",
                     ErrorCodeName(generated.Error()));
        return Result<usize>::Failure(generated.Error());
    }

    return Result<usize>::Success(registered.Value() + generated.Value());
}

} // namespace rocks::ui
