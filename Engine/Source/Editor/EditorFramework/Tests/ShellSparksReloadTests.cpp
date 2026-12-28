#include "../../EditorBackend/Tests/TryoutSessionTestSupport.h"
#include "../Private/Shell/ShellSparksReload.h"

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <HostConfig/HostSettings.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include <ScriptWorld/ScriptSession.h>
#include <TestSupport/Test.h>

// 셸 Sparks 반영 시험이다(Docs/Design/ScriptRuntime/35-EI6f.ko.md 32.98절 c-D2·c-D3): 저장 compile
// 결과가 실패 알림·재시작 알림·ReloadProgram으로 이어지고, 적용 결과는 관찰자 한 칸을 거쳐 셸
// Tick(Flush)에 알림 하나가 된다. Tryout 세션은 EditorBackend 세션 시험 재료로 실제로 연다.
#if ROCKS_WITH_EDITOR_DATA
namespace shell_sparks_reload_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::tryout_session_test;
using asset_test::AssetEnv;

namespace {

// 받은 알림 부제의 byte 칸이다.
constexpr usize ReloadNoticeDetailBytes = 160;
// 세션 시험의 세션 번호다.
constexpr uint32 ReloadSessionId = 31;

// 받은 알림이다(마지막 하나와 수).
struct ReloadNotices {
    static void Record(const SparksReloadNotice& notice, void* state) noexcept {
        auto& self = *static_cast<ReloadNotices*>(state);
        ++self.count;
        self.key = notice.text->Key();
        self.failure = notice.failure;
        self.restart = notice.restart;
        const usize bytes = notice.detail.ByteCount() < ReloadNoticeDetailBytes - 1
                                ? notice.detail.ByteCount()
                                : ReloadNoticeDetailBytes - 1;
        for (usize at = 0; at < bytes; ++at) {
            self.detail[at] = notice.detail.Data()[at];
        }

        self.detailBytes = bytes;
    }

    StringView Detail() const noexcept {
        return StringView(detail, detailBytes);
    }

    uint32 count = 0;
    StringView key;
    bool failure = false;
    bool restart = false;
    char detail[ReloadNoticeDetailBytes]{};
    usize detailBytes = 0;
};

// 목록 파일 내용을 바꾼다.
bool RewriteReloadProgram(const TryoutSparksProgram& program, StringView content) noexcept {
    platform::File list;
    return list.Open(platform::PhysicalFileSystem(), program.file, program.fileBytes,
                     platform::FileOpenMode::CreateAlways) &&
           list.WriteAll(content.Data(), content.ByteCount()).status && list.Close();
}

} // namespace

// compile 결과(c-D2): 실패는 세션과 상관없이 실패 알림이다. 취소·돌지 않음과 세션 없음·Running
// 아님은 할 일이 없다.
TEST(ShellSparksReload_CompileResults) {
    SystemAllocator allocator;
    ReloadNotices notices;
    ShellSparksReload reload(allocator, &ReloadNotices::Record, &notices);
    CHECK(!reload.OnCompileFinished(ProjectRebuildState::Failed));
    CHECK(notices.count == 1);
    CHECK(notices.key == "Shell.Tryout.SparksCompileFailed");
    CHECK(notices.failure);
    CHECK(!notices.restart);
    CHECK(notices.Detail().IsEmpty());

    CHECK(!reload.OnCompileFinished(ProjectRebuildState::Cancelled));
    CHECK(!reload.OnCompileFinished(ProjectRebuildState::Idle));
    CHECK(reload.OnCompileFinished(ProjectRebuildState::Succeeded));
    TryoutSession idle(allocator);
    reload.ReloadGame(0, idle);
    CHECK(!reload.HasPendingResult());
    CHECK(notices.count == 1);
    reload.Flush();
    CHECK(notices.count == 1);
}

// 관찰자 한 칸(c-D3): 마지막 결과만 Flush에 알린다. 적용은 요약, Unsupported는 재시작, 그 밖의
// 거부는 원인 부제 실패다. 세션을 놓으면 칸을 비운다.
TEST(ShellSparksReload_ObserverQueuesLastResult) {
    SystemAllocator allocator;
    ReloadNotices notices;
    ShellSparksReload reload(allocator, &ReloadNotices::Record, &notices);
    ScriptSessionReload rejected;
    rejected.error = ErrorCode::InvalidArgument;
    rejected.reason = "class Hero changed a field type";
    ScriptSessionReload applied;
    applied.report.modules = 1;
    applied.report.typeRevisions = 2;
    applied.report.replacedObjects = 3;
    applied.report.regenerated = 4;
    applied.report.regenerationLost = 5;

    CHECK(!reload.HasPendingResult());
    reload.NoteReload(0, rejected);
    reload.NoteReload(0, applied);
    CHECK(reload.HasPendingResult());
    CHECK(notices.count == 0);
    reload.Flush();
    CHECK(!reload.HasPendingResult());
    CHECK(notices.count == 1);
    CHECK(notices.key == "Shell.Tryout.SparksReloaded");
    CHECK(!notices.failure);
    CHECK(notices.Detail() ==
          "1 modules, 2 class revisions, 3 objects replaced, 4 regenerated, 5 lost");
    reload.Flush();
    CHECK(notices.count == 1);

    // 원인 문자열은 칸이 사본을 쥔다(관찰자 호출 뒤 원본이 바뀌어도 그대로).
    char reason[] = "module Lib was removed";
    ScriptSessionReload unsupported;
    unsupported.error = ErrorCode::Unsupported;
    unsupported.reason = StringView(reason);
    reload.NoteReload(0, unsupported);
    reason[0] = 'X';
    reload.Flush();
    CHECK(notices.count == 2);
    CHECK(notices.key == "Shell.Tryout.SparksRestart");
    CHECK(notices.restart);
    CHECK(!notices.failure);
    CHECK(notices.Detail() == "module Lib was removed");

    reload.NoteReload(0, rejected);
    reload.Flush();
    CHECK(notices.count == 3);
    CHECK(notices.key == "Shell.Tryout.SparksReloadRejected");
    CHECK(notices.failure);
    CHECK(notices.Detail() == "class Hero changed a field type");

    // 세션을 놓으면 남은 적용 결과를 알린다(32.101절 N1). 재시작은 알리지 않는다(세션이 끝났다).
    reload.NoteReload(0, applied);
    reload.OnSessionEnded();
    CHECK(!reload.HasPendingResult());
    CHECK(notices.count == 4);
    CHECK(notices.key == "Shell.Tryout.SparksReloaded");
    reload.NoteReload(0, unsupported);
    reload.OnSessionEnded();
    CHECK(!reload.HasPendingResult());
    reload.Flush();
    CHECK(notices.count == 4);

    // 바뀐 모듈이 없는 적용은 알리지 않는다(32.101절 N4).
    ScriptSessionReload unchanged;
    reload.NoteReload(0, unchanged);
    reload.Flush();
    CHECK(!reload.HasPendingResult());
    CHECK(notices.count == 4);
}

// 플레이어가 여럿이면 알림은 하나다(Docs/Design/RocksStrata 57.4절 9): 실패, 재시작, 적용 순서로
// 이긴다. 적용만 있으면 객체 수를 더한다.
TEST(ShellSparksReload_OneNoticeForEveryPlayer) {
    SystemAllocator allocator;
    ReloadNotices notices;
    ShellSparksReload reload(allocator, &ReloadNotices::Record, &notices);
    ScriptSessionReload applied;
    applied.report.modules = 1;
    applied.report.typeRevisions = 2;
    applied.report.replacedObjects = 3;
    ScriptSessionReload restarts;
    restarts.error = ErrorCode::Unsupported;
    restarts.reason = "module Lib was removed";
    ScriptSessionReload rejected;
    rejected.error = ErrorCode::InvalidArgument;
    rejected.reason = "class Hero changed a field type";

    reload.NoteReload(0, applied);
    reload.NoteReload(2, applied);
    reload.Flush();
    CHECK(notices.count == 1 && notices.key == "Shell.Tryout.SparksReloaded");
    CHECK(notices.Detail() ==
          "1 modules, 2 class revisions, 6 objects replaced, 0 regenerated, 0 lost");

    reload.NoteReload(0, applied);
    reload.NoteReload(1, restarts);
    reload.Flush();
    CHECK(notices.count == 2 && notices.key == "Shell.Tryout.SparksRestart" && notices.restart);
    CHECK(notices.Detail() == "module Lib was removed");

    reload.NoteReload(0, restarts);
    reload.NoteReload(1, rejected);
    reload.NoteReload(2, applied);
    reload.Flush();
    CHECK(notices.count == 3 && notices.key == "Shell.Tryout.SparksReloadRejected");
    CHECK(notices.failure && notices.Detail() == "class Hero changed a field type");
    reload.Flush();
    CHECK(notices.count == 3 && !reload.HasPendingResult());

    // 새 compile이 끝나면 앞 결과를 먼저 알린다.
    reload.NoteReload(1, applied);
    CHECK(reload.OnCompileFinished(ProjectRebuildState::Succeeded));
    CHECK(notices.count == 4 && !reload.HasPendingResult());
}

// 실제 Tryout 세션(c-D2·c-D3): 스크립트 없이 시작한 세션은 재시작 알림이다. 모듈 없는 목록은
// ReloadProgram이 Unsupported라 재시작 알림, 읽지 못하는 목록은 앞 프로그램을 유지하고 실패
// 알림이다. 세션이 Running이 아니면 할 일이 없다.
TEST(ShellSparksReload_TryoutSession) {
    AssetEnv env;
    REQUIRE(env.Ready());
    EditScene scene(env);
    REQUIRE(scene.ready);
    EngineGroupHold group;
    REQUIRE(group.held);
    TryoutSparksProgram program("reload", EmptySparksProgram);
    REQUIRE(program.written);

    HostSettings settings(env.allocator);
    HostSettingsOptions options;
    options.modules = &test::ProcessModules();
    options.processDefault = false;
    REQUIRE(settings.Initialize(options));
    REQUIRE(settings.Context().AddAssignment(config::ConfigLayer::Session, "shell-sparks-reload",
                                             "script.program_file", program.File()));
    REQUIRE(settings.CompleteStartup());

    ReloadNotices notices;
    // 세션 ScriptSession의 관찰자가 가리키므로 세션보다 먼저 만든다.
    ShellSparksReload reload(env.allocator, &ReloadNotices::Record, &notices);
    const EngineSubsystemType engineSubsystems[] = {ScriptGameSubsystem::Type()};
    TryoutSession session(env.allocator);
    TryoutStartArgs args = SessionArgs(ReloadSessionId);
    args.settings = &settings.Context();
    args.subsystems = Span<const EngineSubsystemType>(engineSubsystems);
    args.game.moduleSubsystems = true;
    TryoutLevelBody body(env.allocator);
    REQUIRE(scene.Copy(body));
    REQUIRE(session.Start(Move(args), Move(body)));
    REQUIRE(session.State() == TryoutState::Running);

    const auto compiled = [&reload, &session]() noexcept {
        CHECK(reload.OnCompileFinished(ProjectRebuildState::Succeeded));
        reload.ReloadGame(0, session);
        reload.Flush();
    };
    reload.OnSessionStarted(0, session, false);
    compiled();
    CHECK(notices.count == 1);
    CHECK(notices.key == "Shell.Tryout.SparksRestart");
    CHECK(notices.restart);
    CHECK(notices.Detail() == "Tryout started without Sparks scripts");

    reload.OnSessionStarted(0, session, true);
    compiled();
    CHECK(notices.count == 2);
    CHECK(notices.key == "Shell.Tryout.SparksRestart");
    CHECK(notices.Detail() == "the Sparks program has no modules");

    // 세션이 적용한 결과는 관찰자가 그 플레이어의 칸에 넣는다. 바뀐 모듈이 없으면 알리지 않는다.
    auto scripts = session.FindEngineSubsystem<ScriptGameSubsystem>();
    REQUIRE(scripts);
    reload.OnSessionStarted(2, session, true);
    REQUIRE(scripts.Value()->Session().RequestReload({}, sparks::VmReloadExecutions::Cancel));
    CHECK(!reload.HasPendingResult());
    REQUIRE(session.Step());
    CHECK(reload.HasPendingResult());
    reload.Flush();
    CHECK(!reload.HasPendingResult() && notices.count == 2);
    reload.OnSessionStarted(0, session, true);

    REQUIRE(RewriteReloadProgram(program, BrokenSparksProgram));
    compiled();
    CHECK(notices.count == 3);
    CHECK(notices.key == "Shell.Tryout.SparksReloadFailed");
    CHECK(notices.failure);
    CHECK(!notices.restart);
    CHECK(!notices.Detail().IsEmpty());
    REQUIRE(session.Step());
    reload.Flush();
    CHECK(notices.count == 3);

    session.RequestStop();
    REQUIRE(session.Step());
    CHECK(session.State() == TryoutState::Stopped);
    compiled();
    CHECK(notices.count == 3);
    reload.OnSessionEnded();
}

} // namespace shell_sparks_reload_tests_file
#endif
