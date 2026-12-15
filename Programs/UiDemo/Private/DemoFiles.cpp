#include "DemoFiles.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Optional.h>
#include <HostConfig/EngineFiles.h>
#include <HostConfig/HostSettings.h>
#include <Platform/File.h>
#include <UiRender/VectorImageAtlas.h>
#include <UiWindowHost/Rendering/EngineUiImages.h>

namespace rocks::ui {

namespace {

// 경로 버퍼 byte 수다.
constexpr usize PathBytes = 1024;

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
    // 엔진 폴더 기준 읽기는 공용 함수다(HostConfig — Docs/Design/RocksStrata 16.4절).
    return rocks::ReadEngineFile(relative, DefaultMaxEngineFileBytes, out);
}

Result<usize> RegisterDemoIcons(VectorImageAtlas& atlas) noexcept {
    // 엔진 공용 그림(아이콘·계산 그림)은 창 호스트가 등록한다(UI 툴킷 33장).
    auto engineImages = RegisterEngineUiImages(atlas);
    if (!engineImages) {
        return engineImages;
    }

    // 데모 아이콘은 저장소 루트 기준이다(26.13 D3).
    char demo[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(demo, sizeof(demo)));
    if (!found) {
        Log::Warning(LogDemoFiles, "The engine directory was not found; icons are not registered");
        return Result<usize>::Failure(ErrorCode::NotFound);
    }

    const Optional<usize> root = ParentLength(demo, found.Value());
    const Optional<usize> demoPath =
        root ? JoinPath(demo, *root, DemoIconDirectory) : Optional<usize>{};
    if (!demoPath) {
        Log::Warning(LogDemoFiles, "The demo icon directory could not be formed from {Engine}",
                     StringView(demo, found.Value()));
        return Result<usize>::Failure(ErrorCode::Overflow);
    }

    const StringView directory(demo, *demoPath);
    auto registered = atlas.RegisterDirectory(platform::PhysicalFileSystem(), directory);
    if (!registered) {
        Log::Warning(LogDemoFiles, "Icons in {Directory} could not be registered: {Error}",
                     directory, ErrorCodeName(registered.Error()));
        return registered;
    }

    return Result<usize>::Success(engineImages.Value() + registered.Value());
}

Result<void> RepositoryPath(StringView relative, String& out) noexcept {
    char path[PathBytes] = {};
    auto found = FindEngineDirectory(Span<char>(path, sizeof(path)));
    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Optional<usize> root = ParentLength(path, found.Value());
    if (!root) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Optional<usize> joined = JoinPath(path, *root, relative);
    if (!joined) {
        return Result<void>::Failure(ErrorCode::Overflow);
    }

    return out.TryAssign(StringView(path, *joined));
}

} // namespace rocks::ui
