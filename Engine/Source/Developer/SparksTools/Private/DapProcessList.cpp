#include "DapProcessList.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Platform/Clock.h>
#include <SparksDebugLink/DebugLinkConnection.h>
#include <SparksDebugLink/DebugLinkServer.h>

#include "LspOut.h"

namespace rocks::sparks::tools::detail {

namespace {

// 게임 하나의 답을 기다리는 시간의 상한이다. 게임이 말없는 연결을 끊는 시간
// (DebugLinkServer::GreetMilliseconds)보다 길어서, 그런 연결 하나가 답을 막지 못한다.
constexpr uint32 DescribeMilliseconds = 2'000;
static_assert(DescribeMilliseconds > DebugLinkServer::GreetMilliseconds);
// 답하지 않은 게임을 다시 묻지 않는 시간이다.
constexpr uint64 SilentNanoseconds = 10'000'000'000;
constexpr StringView NoAnswer = "The program does not answer";

} // namespace

void LocalDebugProcessList::ForgetSilent(const Array<uint32>& processes) noexcept {
    const uint64 now = platform::MonotonicNanoseconds();
    for (usize at = silent_.Size(); at > 0; --at) {
        const Silent& silent = silent_[at - 1];
        bool keep = false;
        for (const uint32 id : processes) {
            keep = keep || (id == silent.process && now < silent.until);
        }

        if (!keep) {
            // 지우기는 할당하지 않고 범위도 맞으므로 실패하지 않는다.
            static_cast<void>(silent_.TryRemoveAt(at - 1, 1));
        }
    }
}

bool LocalDebugProcessList::IsSilent(uint32 process) const noexcept {
    for (const Silent& silent : silent_) {
        if (silent.process == process) {
            return true;
        }
    }

    return false;
}

Result<void> LocalDebugProcessList::List(Array<DebugProcess>& out) noexcept {
    out.Clear();
    Allocator& allocator = out.GetAllocator();
    Array<uint32> processes(allocator);
    if (auto listed = EnumerateDebugProcesses(processes); !listed) {
        return listed;
    }

    ForgetSilent(processes);
    for (const uint32 id : processes) {
        DebugLinkPeer game(allocator);
        const bool silent = IsSilent(id);
        auto described = silent ? Result<void>::Failure(ErrorCode::Busy)
                                : DebugLinkConnection::Describe(id, DescribeMilliseconds, game);
        if (!described && (described.Error() == ErrorCode::NotFound ||
                           described.Error() == ErrorCode::Cancelled)) {
            // 세는 사이에 끝났다.
            continue;
        }

        if (!described && described.Error() == ErrorCode::OutOfMemory) {
            return described;
        }

        StringBuilder<256> problem(allocator);
        if (!described) {
            if (described.Error() == ErrorCode::Busy) {
                problem.Append(NoAnswer);
                const Silent entry{id, platform::MonotonicNanoseconds() + SilentNanoseconds};
                if (!silent && !silent_.TryPushBack(entry)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            } else {
                problem.AppendFormat("The program could not be asked ({})",
                                     ErrorCodeName(described.Error()));
            }
        } else if (!game.error.IsEmpty()) {
            problem.Append(game.error.View());
        } else if (game.version != DebugLinkVersion) {
            problem.AppendFormat("The program speaks debug protocol {} and this debugger speaks {}",
                                 game.version, DebugLinkVersion);
        }

        DebugProcess process(allocator);
        process.id = id;
        process.project = Move(game.project);
        process.kind = Move(game.kind);
        process.debugged = !game.error.IsEmpty();
        if (problem.HasFailed()) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto assigned = process.problem.TryAssign(problem.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = out.TryPushBack(Move(process)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

void DapAppendProcess(StringBuilderBase& text, const DebugProcess& process) noexcept {
    const StringView name =
        process.project.IsEmpty() ? process.kind.View() : process.project.View();
    if (name.IsEmpty()) {
        text.AppendFormat("process {}", process.id);
    } else if (process.project.IsEmpty() || process.kind.IsEmpty()) {
        text.AppendFormat("{} (process {})", name, process.id);
    } else {
        text.AppendFormat("{} ({}, process {})", name, process.kind.View(), process.id);
    }
}

Result<void> DapWriteProcesses(StringBuilderBase& text, const Array<DebugProcess>& list) noexcept {
    JsonWriter writer(text, LspOut::Compact());
    LspOut out(writer);
    out.Array();
    for (const DebugProcess& process : list) {
        out.Object().Key("process").Number(process.id);
        out.Key("project").Text(process.project.View()).Key("kind").Text(process.kind.View());
        if (!process.problem.IsEmpty()) {
            out.Key("problem").Text(process.problem.View());
        }

        out.End();
    }

    out.EndArray();
    return writer.Finish();
}

} // namespace rocks::sparks::tools::detail
