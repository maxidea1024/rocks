#include "DapServer.h"

#include <Base/NumericLimits.h>
#include <Core/Error.h>
#include <Core/Move.h>

// 디버그 어댑터의 붙기다(Docs/Design/SparksDebugger.ko.md 6.1절·6.4절).
namespace rocks::sparks::tools::detail {

namespace {

constexpr uint32 DapConnectMilliseconds = 5'000;
constexpr StringView NoFolders = "'workspaceFolders' must list the folders of the Sparks sources";

} // namespace

bool DapServer::ReadFolders(JsonValue request, JsonValue arguments) noexcept {
    const JsonValue folders =
        arguments.IsValid() ? arguments.Find("workspaceFolders") : JsonValue();
    if (!folders.IsValid() || !folders.IsArray() || folders.Size() == 0) {
        Fail(request, NoFolders);
        return false;
    }

    sources_.ClearFolders();
    for (usize index = 0; index < folders.Size(); ++index) {
        const JsonValue folder = folders.At(index);
        if (!folder.IsString() || !sources_.AddRoot(folder.GetString())) {
            Fail(request, NoFolders);
            return false;
        }
    }

    bool added = true;
    for (const StringView folder : schemas_) {
        added = added && sources_.AddSchema(folder);
    }

    const JsonValue schemas = arguments.Find("schemas");
    const bool listed = schemas.IsValid() && schemas.IsArray();
    for (usize index = 0; listed && index < schemas.Size(); ++index) {
        const JsonValue folder = schemas.At(index);
        added = added && folder.IsString() && sources_.AddSchema(folder.GetString());
    }

    if (!added) {
        Fail(request, "'schemas' must list the folders of the engine binding schemas");
        return false;
    }

    // 다른 process의 세션도 같은 원문을 본다.
    StringBuilder<512> text(allocator_);
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    out.Object().Key("workspaceFolders").Value(folders);
    if (listed) {
        out.Key("schemas").Value(schemas);
    }

    out.End();
    if (!writer.Finish() || text.HasFailed() || !attachFolders_.TryAssign(text.View())) {
        Fail(request, "out of memory");
        return false;
    }

    return true;
}

uint64 DapServer::ChooseProcess(JsonValue request, bool all) noexcept {
    Array<DebugProcess> list(allocator_);
    if (auto listed = processes_.List(list); !listed) {
        Fail(request, ErrorCodeName(listed.Error()));
        return 0;
    }

    if (list.IsEmpty()) {
        Fail(request, "No running program accepts the Sparks debugger; start Rocks Strata or a "
                      "game with 'script.debug' first");
        return 0;
    }

    usize usable = 0;
    uint32 first = 0;
    for (const DebugProcess& process : list) {
        if (process.problem.IsEmpty()) {
            first = usable == 0 ? process.id : first;
            ++usable;
        }
    }

    if (usable == 1 || (all && usable != 0)) {
        return first;
    }

    StringBuilder<512> text(allocator_);
    text.Append(usable == 0 ? "No program can be debugged now:"
                            : "Several programs accept the Sparks debugger; choose one with "
                              "'processId':");
    bool separate = false;
    for (const DebugProcess& process : list) {
        text.Append(separate ? ", " : " ");
        separate = true;
        DapAppendProcess(text, process);
        if (!process.problem.IsEmpty()) {
            text.AppendFormat(" - {}", process.problem.View());
        }
    }

    Fail(request, text.View());
    return 0;
}

bool DapServer::Link(JsonValue request, uint64 process, DebugLinkPeer& game) noexcept {
    const auto connected =
        process <= NumericLimits<uint32>::Max()
            ? link_.Connect(static_cast<uint32>(process), DapConnectMilliseconds, game)
            : Result<void>::Failure(ErrorCode::NotFound);
    if (!connected) {
        StringBuilder<256> text(allocator_);
        if (!game.error.IsEmpty()) {
            text.Append(game.error.View());
        } else if (connected.Error() == ErrorCode::NotFound) {
            text.AppendFormat("Process {} does not accept the Sparks debugger", process);
        } else if (connected.Error() == ErrorCode::Busy) {
            text.AppendFormat("Process {} does not answer", process);
        } else {
            text.AppendFormat("Process {} could not be attached ({})", process,
                              ErrorCodeName(connected.Error()));
        }

        Fail(request, text.View());
        return false;
    }

    {
        platform::LockGuard lock(mutex_);
        // 붙는 동안 떠나겠다고 했으면 곧 disconnect를 처리한다.
        linked_ = !leaving_;
    }

    if (gameReader_.Start(&ReadGame, this) != platform::ThreadStatus::Success) {
        CloseLink();
        Fail(request, "The connection could not be read");
        return false;
    }

    return true;
}

void DapServer::Attach(JsonValue request, JsonValue arguments) noexcept {
    if (attached_) {
        Fail(request, "A program is already attached");
        return;
    }

    if (!ReadFolders(request, arguments)) {
        return;
    }

    const bool all = DapFlag(arguments, "allProcesses", false);
    uint64 process = DapWhole(arguments, "processId", 0);
    if (process != 0 && all) {
        Fail(request, "'processId' and 'allProcesses' cannot be used together");
        return;
    }

    if (process == 0) {
        process = ChooseProcess(request, all);
        if (process == 0) {
            return;
        }
    }

    DebugLinkPeer game(allocator_);
    if (!Link(request, process, game)) {
        return;
    }

    attached_ = true;
    RefreshSources();
    Respond(request);
    SendEvent("process", [&](LspOut& out) noexcept {
        out.Key("name").Text(game.project.IsEmpty() ? game.kind.View() : game.project.View());
        out.Key("systemProcessId").Number(static_cast<int64>(process));
        out.Key("isLocalProcess").Flag(true).Key("startMethod").Text("attach");
    });
    StringBuilder<256> text(allocator_);
    text.AppendFormat("Attached to {} (project {}, process {})", game.kind.View(),
                      game.project.View(), process);
    Console(text.View());
    // 편집기는 이 알림을 받고 breakpoint를 보낸다.
    SendEvent("initialized", [](LspOut&) noexcept {});
    if (all && !startsSessions_) {
        Console("This editor cannot start more sessions; only this program is debugged");
    } else if (all) {
        FollowProcesses(static_cast<uint32>(process));
    }
}

void DapServer::FollowProcesses(uint32 own) noexcept {
    auto made = UniquePtr<DapProcessFollower>::TryMake(
        allocator_, allocator_, processes_,
        [](void* context) noexcept { static_cast<DapServer*>(context)->Push(ItemKind::Look, {}); },
        this);
    if (!made) {
        NoteNotFollowing(made.Error());
        return;
    }

    follower_ = Move(made.Value());
    if (auto started = follower_->Start(own); !started) {
        follower_.Reset();
        NoteNotFollowing(started.Error());
    }
}

void DapServer::NoteNotFollowing(ErrorCode code) noexcept {
    StringBuilder<256> text(allocator_);
    text.AppendFormat("New programs are not looked for any more ({})", ErrorCodeName(code));
    Console(text.View());
}

void DapServer::AddSessions() noexcept {
    // 게임이 끝난 뒤에 꺼낸 알림이다.
    if (!follower_) {
        return;
    }

    Array<DapFollowStep> steps(allocator_);
    const auto taken = follower_->Take(steps);
    for (const DapFollowStep& step : steps) {
        if (!step.gaveUp) {
            StartSession(step.process);
            continue;
        }

        StringBuilder<256> text(allocator_);
        text.Append("No session could be attached to ");
        DapAppendProcess(text, step.process);
        text.Append("; it is not tried again");
        Console(text.View());
    }

    if (!taken) {
        follower_.Reset();
        NoteNotFollowing(taken.Error());
    }
}

void DapServer::StartSession(const DebugProcess& process) noexcept {
    JsonDocument folders(allocator_);
    if (!folders.Parse(attachFolders_.View()).Succeeded()) {
        writeFailed_ = true;
        return;
    }

    StringBuilder<256> name(allocator_);
    DapAppendProcess(name, process);
    StringBuilder<> text(allocator_);
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    out.Object().Key("seq").Number(++sequence_).Key("type").Text("request");
    out.Key("command").Text("startDebugging").Key("arguments").Object();
    out.Key("request").Text("attach").Key("configuration").Object();
    out.Key("name").Text(name.View()).Key("processId").Number(process.id);
    const JsonValue root = folders.Root();
    for (usize at = 0; at < root.Size(); ++at) {
        out.Key(root.KeyAt(at)).Value(root.ValueAt(at));
    }

    out.End().End().End();
    WriteMessage(text, writer.Finish());
}

void DapServer::HandleResponse(JsonValue response) noexcept {
    if (DapFlag(response, "success", false)) {
        return;
    }

    StringBuilder<256> text(allocator_);
    text.AppendFormat("The editor could not start a session for another program: {}",
                      DapText(response, "message"));
    Console(text.View());
}

} // namespace rocks::sparks::tools::detail
