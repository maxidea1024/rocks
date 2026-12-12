#include "ShellSelfTestTryout.h"

#include "ShellAssets.h"
#include "ShellCommandSets.h"
#include "ShellLevels.h"
#include "ShellTryout.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Engine/Engine.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor {

namespace {

// 만들 레벨 경로다(다른 self-test 레벨과 겹치지 않는다).
constexpr StringView TryoutSelfTestLevelPath = "/Game/Maps/TryoutSelfTest";
// 레벨에 둘 Actor 수다.
constexpr uint32 TryoutSelfTestActors = 2;
// self-test 프레임 delta(초)다(STD180 — 실제 시간에 기대지 않는다).
constexpr double TryoutSelfTestFrameSeconds = 1.0 / 60.0;
// 한 검사 단계에서 돌릴 셸 프레임 수다(Tick 한 번이면 되지만 RunFrame도 몇 번 돌린다).
constexpr uint32 TryoutSelfTestFrames = 3;

// 셸 프레임을 몇 번 돈다(프레임 갱신이 Tryout Tick을 부른다). 실패는 Error 로그와 거짓이다.
bool StepTryoutFrames(ui::UiWindowSet& windows) noexcept {
    for (uint32 frame = 0; frame < TryoutSelfTestFrames; ++frame) {
        if (auto stepped = windows.Step(); !stepped) {
            Log::Error(LogEditorFramework,
                       "The shell frame failed during the Tryout checks ({Error})",
                       ErrorCodeName(stepped.Error()));
            return false;
        }
    }

    return true;
}

// 레벨에 루트가 있는 빈 Actor 하나를 Spawn한다(Outliner self-test와 같은 명령 경로).
bool SpawnTryoutActor(EditorLevelSession& level, uint64& requestId) noexcept {
    const auto header = [&level, &requestId]() noexcept {
        WorldDocument& document = *level.Document();
        return CommandHeader{.requestId = ++requestId,
                             .document = document.Id(),
                             .expectedRevision = document.Revision()};
    };
    SpawnParams params;
    params.level = level.Level();
    const CommandResult spawned =
        level.StructureCommands().SpawnActor(header(), ObjectTypeIdOf<Actor>(), params);
    if (spawned.status != CommandStatus::Success) {
        return false;
    }

    const CommandResult rooted = level.StructureCommands().AddComponent(
        header(), spawned.created, ObjectTypeIdOf<SceneComponent>());
    return rooted.status == CommandStatus::Success;
}

} // namespace

bool RunTryoutSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                       ShellLevels& levels, ShellTryout& tryout) noexcept {
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell self-test check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };
    const SharedPtr<const ui::CommandList> commands = tryout.CommandList();
    if (!expect(commands.Get() != nullptr, "the Tryout commands exist")) {
        return false;
    }

    // 레벨이 없으면 둘 다 꺼져 있고 Esc는 처리되지 않는다(초점 경로·다른 명령이 받는다).
    expect(!tryout.CanPlay() && !tryout.CanStop() && tryout.Session() == nullptr,
           "Play and Stop are disabled without a level");
    expect(!commands->Process(PlayWorldStopChord, false),
           "Escape passes through when no Tryout session runs");

    tryout.SetFixedFrameDelta(TryoutSelfTestFrameSeconds);
    EditorLevelSession& level = levels.Session();
    AssetOperationReport report(allocator);
    AssetDiagnostic failure;
    if (!expect(assets.Session().CreateLevel(TryoutSelfTestLevelPath, report).IsOk(),
                "the Tryout self-test level is created") ||
        !expect(level.Open(report.id, &failure).IsOk() && level.Document() != nullptr,
                "the Tryout self-test level opens")) {
        return false;
    }

    uint64 requestId = 0;
    bool spawned = true;
    for (uint32 index = 0; index < TryoutSelfTestActors; ++index) {
        spawned = spawned && SpawnTryoutActor(level, requestId);
    }

    expect(spawned, "the Tryout self-test actors are spawned");

    // Play(Alt+P)는 표시만 하고 다음 셸 프레임이 시작한다(STD179).
    expect(tryout.CanPlay() && commands->Process(PlayWorldPlayChord, false) &&
               tryout.Session() == nullptr && !tryout.CanPlay(),
           "Alt+P requests Play and the session starts on the next frame");
    const bool played = StepTryoutFrames(windows);
    TryoutSession* session = tryout.Session();
    expect(played && session != nullptr && session->State() == TryoutState::Running &&
               session->GetEngine() != nullptr && session->Frames() > 0,
           "the Tryout session runs after Play");
    expect(session != nullptr && session->Adoption().adopted.actors == TryoutSelfTestActors,
           "the Tryout world adopted the level actors");
    expect(!tryout.CanPlay() && tryout.CanStop(), "Stop is enabled and Play is disabled in Tryout");

    // Stop(Esc)도 표시만 하고 다음 프레임이 끝낸다.
    expect(commands->Process(PlayWorldStopChord, false), "Escape stops the Tryout session");
    const bool stopped = StepTryoutFrames(windows);
    expect(stopped && tryout.Session() == nullptr && tryout.CanPlay() && !tryout.CanStop(),
           "the Tryout session ends after Stop and Play is enabled again");

    // 레벨을 닫으면 세션이 끝난다(35.5절 6).
    tryout.RequestPlay();
    const bool replayed = StepTryoutFrames(windows);
    expect(replayed && tryout.Session() != nullptr && tryout.CanStop(),
           "Play starts a second Tryout session");
    expect(level.Close(true).IsOk(), "the Tryout self-test level closes");
    const bool closed = StepTryoutFrames(windows);
    expect(closed && tryout.Session() == nullptr && !tryout.CanPlay() && !tryout.CanStop(),
           "closing the level ends the Tryout session");
    tryout.SetFixedFrameDelta(0.0);
    return passed;
}

} // namespace rocks::editor
