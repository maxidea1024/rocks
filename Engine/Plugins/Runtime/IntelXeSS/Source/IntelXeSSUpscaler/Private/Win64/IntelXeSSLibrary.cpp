#include "IntelXeSSLibrary.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>

#include "IntelXeSSLog.h"

// libxess.dll 적재다(Docs/Design/Renderer 50.8절 UP4b).
namespace rocks::xess {

namespace {

constexpr char LibraryName[] = "libxess.dll";
// 실행 파일 경로 칸이다(폴더 + 구분자 + 라이브러리 이름이 들어가야 한다).
constexpr usize MaxPathBytes = 1024;

// 찾을 export 이름이다(IntelXeSSFunctions 칸 순서와 같다 — Bind가 이 순서로 옮긴다).
constexpr const char* SymbolNames[] = {
    "xessGetVersion",
    "xessIsOptimalDriver",
    "xessGetOptimalInputResolution",
    "xessSetVelocityScale",
    "xessSetExposureMultiplier",
    "xessSetLoggingCallback",
    "xessDestroyContext",
    "xessD3D12CreateContext",
    "xessD3D12Init",
    "xessD3D12Execute",
    "xessVKGetRequiredInstanceExtensions",
    "xessVKGetRequiredDeviceExtensions",
    "xessVKGetRequiredDeviceFeatures",
    "xessVKCreateContext",
    "xessVKInit",
    "xessVKExecute",
};
constexpr usize SymbolCount = sizeof(SymbolNames) / sizeof(SymbolNames[0]);
static_assert(SymbolCount == 16, "SymbolNames follows the IntelXeSSFunctions slots");

// 실행 파일 경로(UTF-8)에서 폴더 길이다(마지막 구분자 앞 — 없으면 0).
usize DirectoryBytes(const char* path, usize bytes) noexcept {
    for (usize index = bytes; index > 0; --index) {
        if (path[index - 1] == '\\' || path[index - 1] == '/') {
            return index - 1;
        }
    }

    return 0;
}

ErrorCode OpenErrorCode(platform::FileCode code) noexcept {
    return code == platform::FileCode::NotFound ? ErrorCode::NotFound : ErrorCode::Unsupported;
}

template <typename Function>
void Assign(Function& slot, void* address) noexcept {
    slot = reinterpret_cast<Function>(address);
}

} // namespace

Result<void> IntelXeSSLibrary::Open() noexcept {
    char path[MaxPathBytes] = {};
    usize pathBytes = 0;
    if (const platform::FileStatus status =
            platform::GetExecutablePath(path, MaxPathBytes, pathBytes);
        !status) {
        Log::Info(LogIntelXeSS,
                  "Intel XeSS is unsupported: the executable path could not be read (file code "
                  "{Code})",
                  static_cast<uint32>(status.code));
        return Result<void>::Failure(ErrorCode::IoError);
    }

    const usize directoryBytes = DirectoryBytes(path, pathBytes);
    const usize nameBytes = sizeof(LibraryName) - 1;
    if (directoryBytes == 0 || directoryBytes + 1 + nameBytes >= MaxPathBytes) {
        Log::Info(LogIntelXeSS, "Intel XeSS is unsupported: the executable folder cannot hold the "
                                "libxess.dll path");
        return Result<void>::Failure(ErrorCode::IoError);
    }

    path[directoryBytes] = '\\';
    platform::MemoryCopy(path + directoryBytes + 1, LibraryName, nameBytes);
    const usize libraryBytes = directoryBytes + 1 + nameBytes;
    path[libraryBytes] = '\0';
    if (const platform::FileStatus status = library_.Open(path, libraryBytes); !status) {
        Log::Info(LogIntelXeSS,
                  "Intel XeSS is unsupported: {Path} could not be loaded (file code {Code}, OS "
                  "error {Native}; run ThirdPartyBootstrap and install the Microsoft Visual C++ "
                  "Redistributable 14.40 or later)",
                  path, static_cast<uint32>(status.code), status.nativeError);
        return Result<void>::Failure(OpenErrorCode(status.code));
    }

    return Result<void>::Success();
}

Result<void> IntelXeSSLibrary::Bind(IntelXeSSFunctions& out) noexcept {
    platform::LockGuard lock(mutex_);
    if (!attempted_) {
        attempted_ = true;
        if (auto opened = Open(); !opened) {
            failure_ = opened.Error();
        }
    }

    if (failure_ != ErrorCode::None) {
        return Result<void>::Failure(failure_);
    }

    platform::DynamicSymbol symbols[SymbolCount];
    for (usize index = 0; index < SymbolCount; ++index) {
        symbols[index].name = SymbolNames[index];
    }

    platform::DynamicLibraryLease lease;
    usize missing = 0;
    if (const platform::FileStatus status = library_.Find(symbols, SymbolCount, lease, &missing);
        !status) {
        // 심볼이 없으면 SDK 판이 다르다(같은 DLL이라 다시 찾아도 같다).
        Log::Info(LogIntelXeSS,
                  "Intel XeSS is unsupported: libxess.dll has no {Symbol} (file code {Code}; "
                  "expected XeSS SDK 3.0.2)",
                  missing < SymbolCount ? SymbolNames[missing] : "symbol",
                  static_cast<uint32>(status.code));
        failure_ = ErrorCode::NotFound;
        return Result<void>::Failure(failure_);
    }

    usize slot = 0;
    Assign(out.getVersion, symbols[slot++].address);
    Assign(out.isOptimalDriver, symbols[slot++].address);
    Assign(out.getOptimalInputResolution, symbols[slot++].address);
    Assign(out.setVelocityScale, symbols[slot++].address);
    Assign(out.setExposureMultiplier, symbols[slot++].address);
    Assign(out.setLoggingCallback, symbols[slot++].address);
    Assign(out.destroyContext, symbols[slot++].address);
    Assign(out.d3d12CreateContext, symbols[slot++].address);
    Assign(out.d3d12Init, symbols[slot++].address);
    Assign(out.d3d12Execute, symbols[slot++].address);
    Assign(out.vkGetRequiredInstanceExtensions, symbols[slot++].address);
    Assign(out.vkGetRequiredDeviceExtensions, symbols[slot++].address);
    Assign(out.vkGetRequiredDeviceFeatures, symbols[slot++].address);
    Assign(out.vkCreateContext, symbols[slot++].address);
    Assign(out.vkInit, symbols[slot++].address);
    Assign(out.vkExecute, symbols[slot++].address);
    out.lease = Move(lease);
    return Result<void>::Success();
}

} // namespace rocks::xess
