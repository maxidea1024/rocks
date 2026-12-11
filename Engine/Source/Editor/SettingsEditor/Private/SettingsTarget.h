#pragma once

#include "SettingsContainer.h"

#include <Config/ConfigContext.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Platform/File.h>

namespace rocks::editor {

// 맨 위 필드 하나의 쓰기다: 필드 도구 이름과 그 값의 compact JSON 글자.
struct SettingsFieldText {
    StringView field{};
    StringView value{};
};

// 층 쓰기 한 번의 결과다. shadowed는 더 강한 층에 가려 값이 바뀌지 않은 필드 수(진단 WeakWrite —
// 31.4 세부 3)다. saveError는 사용자 파일 저장 실패(값은 Sync했다 — None이면 저장했다)다.
struct SettingsWriteResult {
    uint32 shadowed = 0;
    ErrorCode saveError = ErrorCode::None;
};

// 설정 화면의 층별 쓰기다(Docs/Design/RocksStrata 31장 STD130·STD131·STD132·STD133, 31.4 세부
// 3·4·10). Editor Preferences는 사용자 층(`AddLayerText(User, UserChangeTag)` → Sync →
// SaveUserConfig), Project Settings는 프로젝트 층 파일
// `<Project>/Config/<Branch>.json5`(Json5Edit로 멤버 글자만 고침 → ReplaceLayerText → 원자 교체 →
// Sync)다. 되돌리기는 그 층에서 필드를 지운다 (사용자: ClearPath → Sync → 저장, 프로젝트:
// Json5RemoveMember로 같은 길). 실패는 이 객체가 기록한다(LogSettingsEditor). 소유 스레드 전용이다.
//
// 사용 예:
//   SettingsTarget target(allocator, config, platform::PhysicalFileSystem());
//   target.Prepare();
//   const SettingsFieldText fields[] = {{"gridSize", "16"}};
//   auto written = target.Write(SettingsContainer::EditorPreferences, "Editor", "Grid", fields);
class SettingsTarget {
public:
    // 프로젝트 설정 파일 하나의 읽기 상한이다(사람이 고치는 설정 파일 — 넘으면 CapacityExceeded).
    static constexpr uint64 MaxProjectFileBytes = uint64{4} << 20;

    SettingsTarget(Allocator& allocator, config::ConfigContext& config,
                   platform::FileSystem& files) noexcept;

    // 쓸 층을 정한다: 사용자 층 폴더(UserConfigDirectory — Unsupported면 없음)와 프로젝트
    // 폴더(ProjectDirectory — 비면 없음). 오류: 그 밖의 UserConfigDirectory 오류·할당 실패.
    Result<void> Prepare() noexcept;

    // container의 층에 쓸 수 있는지다(Prepare 뒤).
    bool CanWrite(SettingsContainer container) const noexcept;

    // container·branch의 저장 파일 경로다(31.4 세부 8). 층이 없으면 NotFound.
    Result<void> FilePath(SettingsContainer container, StringView branch,
                          String& out) const noexcept;

    // 쓰기에 쓰는 파일 시스템이다(절 머리가 저장 파일이 있는지 본다 — 31.4 세부 8).
    platform::FileSystem& Files() const noexcept {
        return files_;
    }

    // 필드 값들을 container 층의 branch 섹션에 쓰고 Sync·저장한다. 오류: 층 없음 PermissionDenied,
    // 층 입력 거부(InvalidArgument — 진단), 파일 읽기·쓰기 오류(FileErrorCode). 층 입력 거부·
    // 프로젝트 파일 쓰기 실패면 config 값은 그대로다. 사용자 파일 저장 실패는 성공으로 돌려주고
    // saveError에 싣는다(Sync한 메모리 값은 남는다 — 다음 저장이 다시 쓴다).
    Result<SettingsWriteResult> Write(SettingsContainer container, StringView branch,
                                      StringView section,
                                      Span<const SettingsFieldText> fields) noexcept;

    // 필드들을 container 층에서 지우고 Sync·저장한다(아래 층 값이 드러난다). 오류는 Write와 같다.
    Result<void> Clear(SettingsContainer container, StringView branch, StringView section,
                       Span<const StringView> fields) noexcept;

private:
    Result<SettingsWriteResult> WriteUser(StringView branch, StringView section,
                                          Span<const SettingsFieldText> fields) noexcept;
    Result<SettingsWriteResult> WriteProject(StringView branch, StringView section,
                                             Span<const SettingsFieldText> fields,
                                             Span<const StringView> removed) noexcept;
    // Sync하고 그 Sync가 남긴 WeakWrite 진단 수를 센다(from은 Sync 전 진단 수).
    Result<uint32> SyncAndCountShadowed(usize from) noexcept;
    Result<void> SaveUser() noexcept;

    Allocator& allocator_;
    config::ConfigContext& config_;
    platform::FileSystem& files_;
    String projectConfig_;
    bool userLayer_ = false;
};

} // namespace rocks::editor
