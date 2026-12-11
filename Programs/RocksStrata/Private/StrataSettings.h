#pragma once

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

} // namespace rocks::editor
