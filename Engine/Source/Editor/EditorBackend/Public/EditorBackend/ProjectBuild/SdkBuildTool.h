#pragma once

#include <Base/Compiler.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// 설치 SDK의 빌드 도구 위치다(Docs/Design/RocksStrata 30.4절 7 ST7d2). FindSdkBuildTool이 채운다.
struct SdkBuildTool {
    // 경로 칸의 byte 수(NUL 포함)다.
    static constexpr usize PathBytes = 4096;

    // 빌드 도구 실행 파일(<SDK>/Tools/Rocks.Build.Cli/Rocks.Build.Cli[.exe])과 SDK 뿌리다.
    StringView Tool() const noexcept {
        return StringView(tool, toolBytes);
    }

    StringView SdkRoot() const noexcept {
        return StringView(sdkRoot, sdkRootBytes);
    }

    char tool[PathBytes]{};
    usize toolBytes = 0;
    char sdkRoot[PathBytes]{};
    usize sdkRootBytes = 0;
};

// SDK manifest 파일 이름과 SDK 뿌리 기준 빌드 도구 경로다(Rocks.Build InstalledSdk와 같다).
inline constexpr StringView SdkManifestFileName = "rocks-sdk.json";
inline constexpr StringView SdkBuildToolPath = ROCKS_PLATFORM_WINDOWS
                                                   ? "Tools/Rocks.Build.Cli/Rocks.Build.Cli.exe"
                                                   : "Tools/Rocks.Build.Cli/Rocks.Build.Cli";

// executablePath(이 실행 파일의 절대 경로)의 폴더부터 위로 올라가며 SDK manifest를 가진 첫 폴더(SDK
// 뿌리)를 찾고, 그 빌드 도구를 out에 쓴다. 구분자는 '/'·'\\' 모두 받는다. SDK 뿌리는 받은 경로의
// 앞부분 그대로이고 그 뒤는 '/'로 잇는다.
// 오류: 폴더 없는 이름이면 InvalidArgument, SDK manifest가 위쪽에 없으면 NotFound(엔진 저장소에서
// 빌드한 실행 파일), manifest는 있는데 도구가 없으면 CorruptData(SDK 손상), 경로가 칸보다 길면
// CapacityExceeded, 그 밖은 파일 오류(FileErrorCode). 실패하면 out의 byte 수는 0이다.
//
// 사용 예(Strata — 다시 빌드 단추):
//   SdkBuildTool tool;
//   if (auto found = FindSdkBuildTool(executablePath, tool); !found) {
//       // 다시 빌드를 끄고 까닭을 보인다
//   }
ROCKS_EDITORBACKEND_API Result<void> FindSdkBuildTool(StringView executablePath,
                                                      SdkBuildTool& out) noexcept;

} // namespace rocks::editor
