#include "ShellTryoutSparks.h"

#include "ShellTryoutSettings.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <EditorBackend/ProjectBuild/SparksTryoutPlan.h>
#include <EditorShellApi/EditorShell.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <ScriptDebug/ScriptDebugSubsystem.h>
#include <ScriptGame/ScriptGameSubsystem.h>

namespace rocks::editor {
namespace {

// Sparks 알림 글이다(f-D1 — 원인 문장은 Output Log에 남고 부제가 경로·원인이다).
constexpr TextLiteral TryoutSparksMissingText =
    Loc("Shell.Tryout.SparksMissing", "Tryout runs without Sparks scripts");
constexpr TextLiteral TryoutSparksStaleText =
    Loc("Shell.Tryout.SparksStale", "The Sparks program is older than its sources");
// 목록 경로를 넣는 부팅 설정 이름이다(ScriptGame e-D6).
constexpr StringView TryoutProgramFileSetting = "script.program_file";

} // namespace

ShellTryoutSparks::ShellTryoutSparks(Allocator& allocator, ShellTryoutScripts scripts,
                                     const SparksSourceScan* known, NotifyFunction notify,
                                     void* notifyState) noexcept
    : material_(scripts), known_(known), notify_(notify), notifyState_(notifyState),
      programFile_(allocator) {
}

bool ShellTryoutSparks::Boot(ShellTryoutSettings& settings) noexcept {
    scripts_ = Plan();
    const ShellSettingAssignment programAssignment{TryoutProgramFileSetting, programFile_.View()};
    if (!settings.Boot(scripts_ ? Span<const ShellSettingAssignment>(&programAssignment, 1)
                                : Span<const ShellSettingAssignment>())) {
        scripts_ = false;
        return false;
    }

    // ScriptGameSubsystem은 엔진 설정 문맥이 필수다(e-D5 — 사람 실행 호스트는 늘 문맥을 준다).
    if (scripts_ && settings.Context() == nullptr) {
        Log::Warning(LogEditorFramework,
                     "Tryout runs without Sparks scripts: Tryout has no settings context");
        Notify(TryoutSparksMissingText, "Tryout has no settings context");
        scripts_ = false;
    }

    return true;
}

Result<void> ShellTryoutSparks::AddEngineSubsystems(Array<EngineSubsystemType>& subsystems,
                                                    bool debugs) const noexcept {
    if (!scripts_) {
        return Result<void>::Success();
    }

    // 뒤의 것은 셸이 연 디버거 채널(ShellSparksDebug)에 세션의 스크립트를 묶는다.
    if (auto added = subsystems.TryPushBack(ScriptGameSubsystem::Type()); !added || !debugs) {
        return added;
    }

    return subsystems.TryPushBack(ScriptDebugSubsystem::Type());
}

bool ShellTryoutSparks::Plan() noexcept {
    programFile_.Clear();
    if (material_.projectDirectory.IsEmpty() || material_.projectName.IsEmpty() ||
        material_.configuration.IsEmpty()) {
        return false;
    }

    SparksTryoutStep failed = SparksTryoutStep::Scan;
    auto plan = PlanSparksTryout(platform::PhysicalFileSystem(), material_.projectDirectory,
                                 material_.projectName, material_.configuration, known_,
                                 programFile_, failed);
    if (!plan) {
        if (failed == SparksTryoutStep::Scan) {
            Log::Warning(LogEditorFramework,
                         "Tryout runs without Sparks scripts: the project sources under {Path} "
                         "could not be scanned ({Error})",
                         material_.projectDirectory, ErrorCodeName(plan.Error()));
        } else if (plan.Error() == ErrorCode::InvalidArgument) {
            // 프로젝트 이름은 ASCII 식별자다(Rocks.Build 기술자 규칙) — 여기 오면 잘못된 재료다.
            Log::Warning(LogEditorFramework,
                         "Tryout runs without Sparks scripts: the program path cannot be made "
                         "from project '{Name}' and configuration '{Configuration}' (both must "
                         "be ASCII)",
                         material_.projectName, material_.configuration);
        } else {
            Log::Warning(LogEditorFramework,
                         "Tryout runs without Sparks scripts: the program path could not be made "
                         "({Error})",
                         ErrorCodeName(plan.Error()));
        }

        Notify(TryoutSparksMissingText, ErrorCodeName(plan.Error()));
        return false;
    }

    switch (plan.Value()) {
    case SparksTryoutState::NoPackages:
        Log::Info(LogEditorFramework,
                  "Tryout runs without Sparks scripts: the project has no Sparks packages");
        return false;
    case SparksTryoutState::NoProgram:
        Log::Warning(LogEditorFramework,
                     "Tryout runs without Sparks scripts: no program at {Path}; build the project "
                     "or save a script",
                     programFile_.View());
        Notify(TryoutSparksMissingText, programFile_.View());
        programFile_.Clear();
        return false;
    case SparksTryoutState::Stale:
        Log::Warning(LogEditorFramework,
                     "The Sparks program is older than its sources; save a script to compile it "
                     "({Path})",
                     programFile_.View());
        Notify(TryoutSparksStaleText, programFile_.View());
        return true;
    case SparksTryoutState::Ready:
        return true;
    }

    return false;
}

void ShellTryoutSparks::Notify(const TextLiteral& text, StringView detail) const noexcept {
    if (notify_ != nullptr) {
        notify_(text, detail, notifyState_);
    }
}

} // namespace rocks::editor
