#include "NvidiaDlssSettings.h"

#include <Config/CVar.h>
#include <Config/CVarAccess.h>
#include <Core/Build/BuildInfo.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Memory.h>
#include <Platform/Process.h>
#include <Platform/Win64/WideString.h>

#include "NvidiaDlssLog.h"

// DLSS 플러그인 부팅 CVar와 NGX 신원이다(Docs/Design/Renderer 50.7절 UP3d).
namespace rocks::dlss {

namespace {

constinit BootCVar<String> ProjectIdVar =
    cvar::Boot("render.dlss.project_id", "")
        .Help("NVIDIA DLSS project id (the id NVIDIA issued, or a GUID). Empty leaves the Dlss "
              "temporal upscaler unsupported. Fixed after startup.");

// 실행 파일 경로(UTF-8)에서 폴더만 남긴다(마지막 구분자 앞 — 없으면 빈 문자열).
usize DirectoryBytes(const char* path, usize bytes) noexcept {
    for (usize index = bytes; index > 0; --index) {
        if (path[index - 1] == '\\' || path[index - 1] == '/') {
            return index - 1;
        }
    }

    return 0;
}

} // namespace

Result<void> RegisterNvidiaDlssSettings(config::ConfigContext& context) noexcept {
    return context.Register(ProjectIdVar);
}

Result<void> ReadNvidiaDlssIdentity(const config::ConfigContext* config,
                                    NvidiaDlssIdentity& out) noexcept {
    out = NvidiaDlssIdentity{};
    if (config == nullptr) {
        Log::Info(LogNvidiaDlss, "NVIDIA DLSS found no host settings; the Dlss temporal upscaler "
                                 "is unsupported");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 모듈 Startup 스레드가 설정에 묶여 있다고 가정하지 않는다(부팅 값은 봉인 뒤 snapshot마다
    // 같다).
    const cvar::SnapshotBinding binding{config->Acquire()};
    const StringView projectId = ProjectIdVar.Get();
    if (projectId.IsEmpty()) {
        Log::Warning(LogNvidiaDlss, "NVIDIA DLSS needs render.dlss.project_id; the Dlss temporal "
                                    "upscaler is unsupported");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (projectId.ByteCount() >= MaxProjectIdBytes) {
        Log::Warning(
            LogNvidiaDlss,
            "NVIDIA DLSS render.dlss.project_id is {Bytes} bytes (at most {Max}); the Dlss "
            "temporal upscaler is unsupported",
            projectId.ByteCount(), MaxProjectIdBytes - 1);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    char path[MaxDataPathUnits] = {};
    usize pathBytes = 0;
    if (const platform::FileStatus status =
            platform::GetExecutablePath(path, MaxDataPathUnits, pathBytes);
        !status) {
        Log::Warning(LogNvidiaDlss,
                     "NVIDIA DLSS could not read the executable path (file code {Code}); the Dlss "
                     "temporal upscaler is unsupported",
                     static_cast<uint32>(status.code));
        return Result<void>::Failure(ErrorCode::IoError);
    }

    const usize directoryBytes = DirectoryBytes(path, pathBytes);
    if (directoryBytes == 0) {
        Log::Warning(LogNvidiaDlss, "NVIDIA DLSS found no folder in the executable path; the Dlss "
                                    "temporal upscaler is unsupported");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (const platform::windows::TextConversion converted = platform::windows::ConvertUtf8ToWide(
            path, directoryBytes, out.dataPath, MaxDataPathUnits,
            platform::windows::TextFit::Exact);
        !converted) {
        Log::Warning(LogNvidiaDlss, "NVIDIA DLSS could not convert the executable folder to "
                                    "UTF-16; the Dlss temporal upscaler is unsupported");
        out = NvidiaDlssIdentity{};
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    platform::MemoryCopy(out.projectId, projectId.Data(), projectId.ByteCount());
    out.projectId[projectId.ByteCount()] = '\0';
    (void)build::CurrentEngineVersion().ToChars(out.engineVersion);
    return Result<void>::Success();
}

} // namespace rocks::dlss
