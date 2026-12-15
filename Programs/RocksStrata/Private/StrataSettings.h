#pragma once

#include <EditorShellApi/EditorShell.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <HostConfig/HostSettings.h>

namespace rocks::editor {

// Strata 설정 부트의 입력이다(Docs/Design/RocksStrata 30.4절 9 ST7e1). 문자열·목록은 부르는 동안만
// 빌린다(HostSettings가 복사한다).
struct StrataSettingsInput {
    // 사람 없는 실행(self-test·snapshot)이면 참이다 — 봉인 모드라 사용자 층을 읽지 않는다(STD36).
    bool unattended = false;
    // Launch가 푼 프로젝트 폴더·이름이다. 비면 엔진 전용(엔진 층만)이다.
    StringView projectDirectory{};
    StringView projectName{};
    // Strata 인자(`--set=<대상>=<값>`을 Session 층으로 넣는다)다.
    Span<const StringView> arguments{};
    // 경로 문자열을 짓는 할당자다(필수 — 부르는 동안만 쓴다).
    Allocator* allocator = nullptr;
    // 프로세스 모듈 로더다(필수 — 모든 모듈의 설정 등록).
    ModuleLoader* modules = nullptr;
    // 거짓이면 둘째 호스트 문맥이다(HostSettingsOptions::processDefault — Tryout 설정 문맥, 39장
    // STD218).
    bool processDefault = true;
    // 사람 실행의 설정 파일 hot reload를 켤지다(Tryout 설정 문맥은 끈다 — Play 때 고정, 39.6절 7).
    bool hotReload = true;
    // 명령줄 `--set` 앞에 넣는 Session 층 대입이다(셸이 Tryout 문맥에 주는 값 — ScriptRuntime 35장
    // 32.93절 f-D1, 봉인 전이라 부팅 값도 보인다). 사람이 준 `--set`이 이긴다.
    Span<const ShellSettingAssignment> sessionAssignments{};
};

// Strata의 설정 문맥을 세운다: Initialize(엔진 폴더 FindEngineDirectory, 프로젝트 폴더·이름, 사람
// 실행이면 사용자 층 뿌리 UserDataDirectory, Saved 폴더는 프로젝트 — 없으면 엔진 — 아래) → 층 파일
// → 명령줄 → 시작 완료. 실패는 HostSettings가 진단과 함께 기록하고(엔진 폴더·사용자 폴더를 찾지
// 못한 것은 여기서 Error) 거짓이다. 호출자는 다시 기록하지 않고 시작을 멈춘다(조용히 설정 없이 가지
// 않는다). settings는 셸보다 오래 산다.
//
// 사용 예(Strata Run):
//   rocks::HostSettings settings(allocator);
//   if (!BootStrataSettings(settings, {.unattended = selfTest, .projectDirectory = dir, ...})) {
//       return SettingsFailed;
//   }
bool BootStrataSettings(HostSettings& settings, const StrataSettingsInput& input) noexcept;

// Tryout 설정 문맥을 세운다(EditorShellArgs::bootTryoutSettings — 39장 STD218). state는 셸 부트에
// 준 StrataSettingsInput이고, 같은 입력에 processDefault·hotReload를 거짓으로, 셸이 준
// assignments를 sessionAssignments로 바꿔 BootStrataSettings를 부른다. state가 null이면 Error와
// 거짓이다.
//
// 사용 예(Strata Run):
//   args.bootTryoutSettings = &BootStrataTryoutSettings;
//   args.bootTryoutState = &settingsInput;   // 셸이 끝날 때까지 산다
bool BootStrataTryoutSettings(HostSettings& settings,
                              Span<const ShellSettingAssignment> assignments, void* state) noexcept;

} // namespace rocks::editor
