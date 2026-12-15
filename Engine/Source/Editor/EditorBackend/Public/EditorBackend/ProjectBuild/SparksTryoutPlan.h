#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class StringBuilderBase;

} // namespace rocks

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

struct SparksSourceScan;

// Tryout을 Sparks 프로그램과 함께 시작할지에 대한 판정이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md
// 32.93절 f-D1). 기록(Info·Warning)과 알림은 부른 쪽(셸)이 이 값으로 고른다.
enum class SparksTryoutState : uint8 {
    // 프로젝트에 Sparks 패키지가 없다 — 스크립트 없이 시작한다(Info).
    NoPackages,
    // 패키지는 있지만 프로그램 목록이 없다 — 스크립트 없이 시작한다(Warning·알림).
    NoProgram,
    // 목록이 있지만 가장 새 원천(`.spark`·`SparksPackage.json5`)보다 오래됐다 — 그 목록으로
    // 시작한다(Warning·알림, EI6f2부터는 compile 먼저).
    Stale,
    // 목록이 있고 원천보다 오래되지 않았다.
    Ready,
};

// PlanSparksTryout이 실패한 단계다(기록 문장을 고른다 — 32.95절 nit).
enum class SparksTryoutStep : uint8 {
    // 원천 훑기(ScanSparksSources).
    Scan,
    // 목록 경로 짓기(SparksProgramFile — 이름·구성이 ASCII가 아니면 InvalidArgument).
    ProgramPath,
};

// 프로젝트의 Sparks 원천을 훑고(ScanSparksSources — known이 있으면 훑지 않고 그 값을 쓴다: 저장
// 감시가 아는 지금 원천 상태, 32.97절 b-D8) 게임 출력 목록 경로(SparksProgramFile)를 확인해
// 판정한다. programFile은 NoProgram·Stale·Ready면 목록 경로, NoPackages면 빈 값이다.
// 목록 Stat이 NotFound 밖의 이유로 실패하면 Ready다(ScriptGameSubsystem의 목록 읽기가 원인과 함께
// 시작을 거부한다 — e-D6).
// 오류: 훑기 실패(ScanSparksSources의 오류 — 프로젝트 폴더가 없으면 NotFound), 경로 짓기 실패
// (SparksProgramFile의 오류). 실패하면 programFile은 빈 값이고 failedStep이 그 단계다(성공이면
// 건드리지 않는다).
//
// 사용 예(Tryout 시작):
//   StringBuilder<1024> programFile(allocator);
//   SparksTryoutStep failed = SparksTryoutStep::Scan;
//   auto plan = PlanSparksTryout(platform::PhysicalFileSystem(), project, name, "Debug", nullptr,
//                                programFile, failed);
//   if (plan && plan.Value() != SparksTryoutState::NoPackages) { ... }
ROCKS_EDITORBACKEND_API Result<SparksTryoutState>
PlanSparksTryout(platform::FileSystem& files, StringView projectDirectory, StringView projectName,
                 StringView configuration, const SparksSourceScan* known,
                 StringBuilderBase& programFile, SparksTryoutStep& failedStep) noexcept;

} // namespace rocks::editor
