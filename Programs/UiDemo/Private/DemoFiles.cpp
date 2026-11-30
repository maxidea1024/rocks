#include "DemoFiles.h"

#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <UiRender/GeneratedUiImages.h>
#include <UiRender/VectorImageAtlas.h>

namespace rocks::ui {

namespace {

// 경로 버퍼 byte 수다.
constexpr usize PathBytes = 1024;

// 엔진 폴더 기준 아이콘 폴더다.
constexpr StringView IconDirectory = "Content/Ui/Icons";

} // namespace

Result<void> ReadEngineFile(StringView relative, Array<uint8>& out) noexcept {
    char engine[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const StringView base(engine, found.Value());
    if (base.ByteCount() + 1 + relative.ByteCount() + 1 > PathBytes) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    char path[PathBytes] = {};
    usize length = 0;
    for (char byte : base) {
        path[length++] = byte;
    }

    path[length++] = '/';
    for (char byte : relative) {
        path[length++] = byte;
    }

    platform::File file;
    if (!file.Open(path, platform::FileOpenMode::ReadExisting)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    uint64 size = 0;
    bool ok = static_cast<bool>(file.Size(size)) &&
              static_cast<bool>(out.TryResize(static_cast<usize>(size)));
    if (ok && size != 0) {
        ok = static_cast<bool>(file.ReadExact(out.Data(), static_cast<usize>(size)).status);
    }

    const bool closed = static_cast<bool>(file.Close());
    return ok && closed ? Result<void>::Success()
                        : Result<void>::Failure(ErrorCode::DependencyFailed);
}

Result<usize> RegisterDemoIcons(VectorImageAtlas& atlas) noexcept {
    char engine[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(engine, sizeof(engine)));
    if (!found) {
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const usize base = found.Value();
    constexpr StringView directories[] = {IconDirectory, "../Programs/UiDemo/Content/Icons"};
    usize total = 0;
    for (StringView directory : directories) {
        if (base + 1 + directory.ByteCount() + 1 > PathBytes) {
            return Result<usize>::Failure(ErrorCode::Overflow);
        }
        usize length = base;
        engine[length++] = '/';
        for (char byte : directory) {
            engine[length++] = byte;
        }
        auto registered =
            atlas.RegisterDirectory(platform::PhysicalFileSystem(), StringView(engine, length));
        if (!registered) {
            return registered;
        }
        total += registered.Value();
    }

    // 색상환처럼 화소를 계산하는 엔진 그림도 함께 등록한다(Docs/Design/UiToolkit 25.2절).
    auto generated = RegisterGeneratedUiImages(atlas);
    if (!generated) {
        return Result<usize>::Failure(generated.Error());
    }

    return Result<usize>::Success(total + generated.Value());
}

} // namespace rocks::ui
