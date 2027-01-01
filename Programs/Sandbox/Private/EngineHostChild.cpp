#include "EngineHostChild.h"

#include "GraphicsSelfTest.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>

#include <stdio.h>

namespace sandbox {

using namespace rocks;

namespace EngineHostChild_cpp {

namespace {

bool ReadWholeFile(const char* path, Array<uint8>& out) noexcept {
    platform::File file;
    uint64 size = 0;
    return file.Open(path, platform::FileOpenMode::ReadExisting) && file.Size(size) &&
           out.TryResize(static_cast<usize>(size)) && file.ReadExact(out.Data(), out.Size()).status;
}

// 자식이 텍스처 스트리밍을 끄고 돌아야 하는가다. 정한 프레임에 찍거나 카메라를 움직이는 실행은
// 텍스처가 다 올라오기를 기다리지 않으므로, 켜면 찍은 그림이 그때까지 올라온 mip에 달린다
// (Docs/Design/TextureStreaming 5.9.2절). 장면이 준비되기를 기다려 찍는 실행은 스트리밍도 기다린다.
bool NeedsWholeTextures(Span<const platform::ProcessArgument> arguments) noexcept {
    bool captures = false;
    bool waits = false;
    bool moves = false;
    for (const platform::ProcessArgument& argument : arguments) {
        const StringView text(argument.text, argument.bytes);
        captures =
            captures || text == StringView("--capture") || text == StringView("--capture-video");
        waits = waits || text == StringView("--capture-after-scene-ready");
        moves = moves || text == StringView("--camera-path");
    }

    return captures && (!waits || moves);
}

} // namespace

} // namespace EngineHostChild_cpp

ChildRun RunChild(Span<const platform::ProcessArgument> arguments, char* errorText,
                  usize errorCapacity) noexcept {
    using namespace EngineHostChild_cpp;
    ChildRun child;
    platform::ProcessArgument childArguments[MaxChildArguments] = {};
    constexpr usize AddedArguments = 2;
    if (arguments.Size() + AddedArguments > MaxChildArguments) {
        return child;
    }

    usize count = 0;
    for (const platform::ProcessArgument& argument : arguments) {
        childArguments[count++] = argument;
    }

    constexpr StringView HiddenWindow = "--hidden-window";
    childArguments[count++] = {HiddenWindow.Data(), HiddenWindow.ByteCount()};
    if (NeedsWholeTextures(arguments)) {
        constexpr StringView WholeTextures = "--set=render.texture_streaming.enable=false";
        childArguments[count++] = {WholeTextures.Data(), WholeTextures.ByteCount()};
    }

    char executable[4096];
    usize executableBytes = 0;
    if (!platform::GetExecutablePath(executable, sizeof(executable), executableBytes)) {
        return child;
    }

    platform::ProcessStartInfo info;
    info.executable = executable;
    info.executableBytes = executableBytes;
    info.arguments = childArguments;
    info.argumentCount = count;
    info.output = platform::ProcessStreamMode::Null;
    info.error = platform::ProcessStreamMode::Pipe;
    platform::ProcessRunOptions run;
    run.error = errorText;
    run.errorCapacity = errorCapacity;
    run.timeoutMilliseconds = SelfTestTimeoutMilliseconds;
    const platform::ProcessRunResult result = platform::RunProcess(info, run);
    child.unsupported = result.status.code == platform::FileCode::Unsupported;
    child.exited =
        result.status && !result.timedOut && result.exit.kind == platform::ProcessExitKind::Exited;
    child.code = result.exit.code;
    child.isTruncated = result.errorTruncated;
    child.stderrText = StringView(errorText, result.errorBytes);
    // 시간이 다한 것은 자식의 로그에 남지 않으므로 여기서 알린다.
    if (result.timedOut) {
        printf("  [INFO] engine host: a child run was stopped after %u ms (it did not finish)\n",
               SelfTestTimeoutMilliseconds);
    }

    return child;
}

const char* MainScreenGraphics() noexcept {
    return IsWindows ? "d3d12" : IsMac ? "metal" : "vulkan";
}

platform::ProcessArgument MainScreenGraphicsArgument() noexcept {
    constexpr StringView Argument = IsWindows ? "--graphics=d3d12"
                                    : IsMac   ? "--graphics=metal"
                                              : "--graphics=vulkan";
    return {Argument.Data(), Argument.ByteCount()};
}

const char* ListedScreenGraphics(const char* listed) noexcept {
    if (StringView(listed) == StringView("d3d12")) {
        return MainScreenGraphics();
    }

    return IsWindows ? listed : nullptr;
}

const char* ListedScreenSkipReason(const char* listed) noexcept {
    const char* const here = ListedScreenGraphics(listed);
    return here == nullptr                                 ? "not on this platform"
           : !SelfTestRunsScreenGraphics(StringView(here)) ? "not the selected device"
                                                           : nullptr;
}

bool RunsOnMainScreenGraphics(const char* what) noexcept {
    if (SelfTestRunsScreenGraphics(StringView(MainScreenGraphics()))) {
        return true;
    }

    printf("  [NOT RUN] engine host: %s (%s is not the selected device)\n", what,
           MainScreenGraphics());
    return false;
}

ListedScreenRun ResolveListedScreenRun(const char* name, const char* graphics) noexcept {
    constexpr StringView Prefix = "--graphics=";
    ListedScreenRun run;
    const StringView argument(graphics);
    const char* const listed = graphics + Prefix.ByteCount();
    const usize listedBytes = argument.ByteCount() - Prefix.ByteCount();
    const char* const here = ListedScreenGraphics(listed);
    run.skipReason = ListedScreenSkipReason(listed);
    const char* const backend = here != nullptr ? here : listed;
    FixedStringBuilder nameText{Span<char>(run.name)};
    FixedStringBuilder graphicsText{Span<char>(run.graphics)};
    (void)nameText.TryAppendFormat("{}{}", StringView(backend), StringView(name + listedBytes));
    (void)graphicsText.TryAppendFormat("{}{}", Prefix, StringView(backend));
    return run;
}

bool LoadPng(Allocator& allocator, const char* path, raster::DecodeResult& out) noexcept {
    using namespace EngineHostChild_cpp;
    Array<uint8> bytes(allocator);
    return ReadWholeFile(path, bytes) && raster::DecodePng(allocator, bytes.View(), {}, out) &&
           out.image.format == raster::PixelFormat::RGBA8;
}

} // namespace sandbox
