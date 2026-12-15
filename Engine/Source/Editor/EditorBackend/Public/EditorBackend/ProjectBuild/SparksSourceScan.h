#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// Sparks 패키지 기술자 파일 이름과 원천 확장자다(ScriptRuntime 33장 d-D1).
inline constexpr StringView SparksPackageFileName = "SparksPackage.json5";
inline constexpr StringView SparksSourceExtension = ".spark";
// 훑는 경로의 byte 상한(NUL 포함)이다.
inline constexpr usize SparksSourceScanPathBytes = 4096;

// 프로젝트 Sparks 원천 훑기 결과다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.93절 f-D1 — 목록
// 없음·오래됨 판정).
struct SparksSourceScan {
    // `SparksPackage.json5` 파일 수다(0이면 Sparks 패키지 없는 프로젝트).
    uint32 packages = 0;
    // `.spark` 파일 수다.
    uint32 sources = 0;
    // 위 두 종류 파일의 가장 늦은 수정 시각이다(platform FileInfo::modifiedTicks 단위 — 없으면 0).
    int64 newestModifiedTicks = 0;
    // 원천 파일마다 (프로젝트 기준 상대 경로 — 구분자 '/', 크기, 수정 시각)의 BLAKE3 앞 8 byte를
    // 더한 합이다(열거 순서와 무관 — 32.97절 b-D3). 저장 감시의 확인(Overflow 등)이 지난 compile
    // 때와 비교한다.
    uint64 fingerprint = 0;

    // 같은 원천 상태인지다(packages·sources·fingerprint — 가장 늦은 시각은 fingerprint에 든다).
    bool SameSources(const SparksSourceScan& other) const noexcept {
        return packages == other.packages && sources == other.sources &&
               fingerprint == other.fingerprint;
    }
};

// 파일 이름(경로 없이)이 Sparks 원천인지다: `SparksPackage.json5`(ASCII 대소문자 무시 —
// Rocks.Build가 File.Exists로 찾는다) 또는 `.spark`로 끝나고 그보다 긴 이름(대소문자 구분 —
// SparksTools Workspace와 같다). 훑기와 저장 감시가 같이 쓴다(32.97절 b-D3).
ROCKS_EDITORBACKEND_API bool IsSparksSourceFileName(StringView name) noexcept;

// 프로젝트 기준 상대 경로(구분자 '/'·'\\')가 Sparks 원천 훑기·감시에서 빠지는지다(Rocks.Build
// GameProjectLayout.IsExcluded와 같은 규칙): 어느 깊이든 점으로 시작하는 폴더 이름(한 글자 "."
// 제외) 아래, 최상위 `out`·`Saved`·`Intermediate`(ASCII 대소문자 무시) 아래와 그 폴더 자신이다.
// directory는 relative의 마지막 성분이 폴더인지다(파일 이름의 점은 보지 않는다).
ROCKS_EDITORBACKEND_API bool IsSparksExcludedPath(StringView relative, bool directory) noexcept;

// projectDirectory 아래를 훑어 out을 채운다. 빠지는 경로(IsSparksExcludedPath)와 링크(symlink·
// junction — 도구도 따라가지 않는다)로는 내려가지 않는다. 할당하지 않는다(경로 칸 하나).
// 오류: 빈 경로 InvalidArgument, 경로가 SparksSourceScanPathBytes를 넘으면 CapacityExceeded,
// 폴더 열거 실패는 그 FileStatus의 오류(projectDirectory가 없으면 NotFound). 실패하면 out은 0이다.
//
// 사용 예(Tryout 시작):
//   SparksSourceScan scan;
//   if (auto scanned = ScanSparksSources(platform::PhysicalFileSystem(), project, scan); !scanned)
//   { ... }
ROCKS_EDITORBACKEND_API Result<void> ScanSparksSources(platform::FileSystem& files,
                                                       StringView projectDirectory,
                                                       SparksSourceScan& out) noexcept;

// 원천 폴더 알림이다(relativeFolder는 프로젝트 기준 상대 경로 — 구분자 '/', 프로젝트 폴더 자신은
// 빈 문자열, 호출 동안만 유효).
using SparksSourceFolderVisitor = void (*)(StringView relativeFolder, void* context) noexcept;

// 위와 같고, 원천 파일이 하나라도 든 폴더마다 visitor를 한 번 부른다(저장 감시가 지운 폴더가
// 원천을 품었는지 본다 — 32.98절 c-D8). 실패해도 그 앞의 폴더는 이미 알렸다.
ROCKS_EDITORBACKEND_API Result<void>
ScanSparksSources(platform::FileSystem& files, StringView projectDirectory, SparksSourceScan& out,
                  SparksSourceFolderVisitor visitor, void* context) noexcept;

} // namespace rocks::editor
