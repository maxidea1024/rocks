#include "DemoFiles.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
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
// 저장소 루트(엔진 폴더의 부모) 기준 데모 아이콘 폴더다(Docs/Design/UiToolkit 26.13 D3 — 키는
// UiDemo/로 시작한다).
constexpr StringView DemoIconDirectory = "Programs/UiDemo/Content/Icons";
constexpr LogCategory LogDemoFiles{"UiDemo.Files"};

// base(length 바이트) 뒤에 '/' + relative를 붙인 경로 길이다. 넘치면 비어 있다.
Optional<usize> JoinPath(char* base, usize length, StringView relative) noexcept {
    if (length + 1 + relative.ByteCount() + 1 > PathBytes) {
        return {};
    }

    base[length++] = '/';
    for (char byte : relative) {
        base[length++] = byte;
    }

    return length;
}

// 엔진 폴더 경로에서 부모(저장소 루트) 길이다. 구분자가 없으면 비어 있다.
Optional<usize> ParentLength(const char* path, usize length) noexcept {
    while (length > 0 && (path[length - 1] == '/' || path[length - 1] == '\\')) {
        --length;
    }

    for (usize i = length; i > 0; --i) {
        if (path[i - 1] == '/' || path[i - 1] == '\\') {
            return i - 1;
        }
    }

    return {};
}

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
        Log::Warning(LogDemoFiles, "The engine directory was not found; icons are not registered");
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    // 엔진 공용 아이콘은 엔진 폴더, 데모 아이콘은 저장소 루트 기준이다(26.13 D3).
    char demo[PathBytes] = {};
    for (usize i = 0; i < found.Value(); ++i) {
        demo[i] = engine[i];
    }

    const Optional<usize> root = ParentLength(demo, found.Value());
    const Optional<usize> enginePath = JoinPath(engine, found.Value(), IconDirectory);
    const Optional<usize> demoPath =
        root ? JoinPath(demo, *root, DemoIconDirectory) : Optional<usize>{};
    if (!enginePath || !demoPath) {
        Log::Warning(LogDemoFiles, "The icon directories could not be formed from {Engine}",
                     StringView(engine, found.Value()));
        return Result<usize>::Failure(ErrorCode::Overflow);
    }

    const StringView directories[] = {StringView(engine, *enginePath), StringView(demo, *demoPath)};
    usize total = 0;
    for (StringView directory : directories) {
        auto registered = atlas.RegisterDirectory(platform::PhysicalFileSystem(), directory);
        if (!registered) {
            Log::Warning(LogDemoFiles, "Icons in {Directory} could not be registered: {Error}",
                         directory, ErrorCodeName(registered.Error()));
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
