#include <NetBotTool/NetSweep.h>

#include <Base/InitializerList.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Platform/MachineInfo.h>
#include <Platform/Thread.h>

namespace rocks::net {
namespace {

// 방해받은 실행은 한 번 더 잰다.
constexpr uint32 MaxAttempts = 2;
constexpr uint32 MaxFailedInRow = 3;
constexpr uint32 IdleSeconds = 5;

class Sweep {
public:
    Sweep(const NetSweepDesc& desc, NetSweepSystem& system, NetSweepRecord& record) noexcept
        : desc_(desc), plan_(*desc.plan), system_(system), record_(record) {
    }

    Result<void> Run() noexcept;

private:
    Result<void> Prepare() noexcept;
    Result<void> RunAxis(const NetSweepAxis& axis) noexcept;
    Result<void> RunPoint(const NetSweepAxis* axis, usize index) noexcept;
    Result<void> RunOnce(NetSweepPoint& point, uint32 run, uint32 attempt) noexcept;
    // 마지막 실행으로 점을 정했으면 참이다. 남은 실행은 돌지 않는다.
    bool Settle(NetSweepPoint& point) noexcept;
    Result<void> SettleRuns(NetSweepPoint& point) noexcept;
    Result<void> CheckBuild(NetSweepPoint& point) noexcept;
    Result<void> Skip(const NetSweepAxis& axis, usize first) noexcept;
    Result<void> WriteResults() noexcept;
    Result<void> WriteResult(StringView name, StringView text) noexcept;

    template <class... Args>
    void Say(StringView format, const Args&... args) noexcept {
        StringBuilder<> line(NetAllocator());
        if (line.TryAppendFormat(format, args...)) {
            system_.Say(line.View());
        }
    }

    bool HasEnded() const noexcept {
        return !record_.ended.IsEmpty();
    }

    const NetSweepDesc& desc_;
    const NetSweepPlan& plan_;
    NetSweepSystem& system_;
    NetSweepRecord& record_;
    uint32 failedInRow_ = 0;
};

Result<void> Sweep::Prepare() noexcept {
    platform::FileSystem& files = system_.Files();
    Array<String> names(NetAllocator());
    bool exists = false;
    for (const bool folders : {false, true}) {
        auto listed = folders ? ListDirectoryFolders(files, desc_.output, names, exists)
                              : ListDirectoryFiles(files, desc_.output, "", names, exists);
        if (!listed) {
            return listed;
        }

        if (!names.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    StringBuilder<> points(NetAllocator());
    if (auto written = points.TryAppendFormat("{}/points", desc_.output); !written) {
        return written;
    }

    const StringView path = points.View();
    if (auto made = platform::MakeDirectoryTree(files, path.Data(), path.ByteCount()); !made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    char text[256];
    const usize cpu = platform::ReadCpuName(text, sizeof(text));
    if (auto kept = record_.cpu.TryAssign(StringView(text, cpu)); !kept) {
        return kept;
    }

    const usize os = platform::ReadOsName(text, sizeof(text));
    record_.logicalProcessors = platform::LogicalProcessorCount();
    return record_.os.TryAssign(StringView(text, os));
}

Result<void> Sweep::Run() noexcept {
    if (auto prepared = Prepare(); !prepared) {
        return prepared;
    }

    Say("measuring the idle computer for {} seconds", IdleSeconds);
    record_.idleCpuCores = MeasureIdleCpuCores(system_, IdleSeconds);
    if (auto measured = RunPoint(nullptr, 0); !measured) {
        return measured;
    }

    for (const NetSweepAxis& axis : plan_.axes) {
        if (auto swept = RunAxis(axis); !swept) {
            return swept;
        }
    }

    record_.isFinished = !HasEnded();
    return WriteResults();
}

Result<void> Sweep::RunAxis(const NetSweepAxis& axis) noexcept {
    for (usize index = 0; index < axis.values.Size() && !HasEnded(); ++index) {
        // 기준 점은 여러 축이 함께 쓴다.
        const bool isBase = index == axis.baseIndex;
        if (!isBase) {
            if (auto measured = RunPoint(&axis, index); !measured) {
                return measured;
            }
        }

        const NetSweepPoint& point = isBase ? record_.points[0] : record_.points.Last();
        if (point.verdict == NetSweepVerdict::Limit) {
            return Skip(axis, index + 1);
        }
    }

    return Result<void>::Success();
}

Result<void> Sweep::Skip(const NetSweepAxis& axis, usize first) noexcept {
    // 기준 점은 이미 쟀다.
    const usize next = first == axis.baseIndex ? first + 1 : first;
    return next < axis.values.Size()
               ? record_.skipped.TryPushBack(NetSweepSkipped{.axis = &axis, .first = next})
               : Result<void>::Success();
}

Result<void> Sweep::RunPoint(const NetSweepAxis* axis, usize index) noexcept {
    NetSweepPoint made;
    made.number = static_cast<uint32>(record_.points.Size());
    made.axis = axis;
    made.index = index;
    if (auto valued = TryMakeNetSweepValues(plan_, axis, index, made.values); !valued) {
        return valued;
    }

    if (auto added = record_.points.TryPushBack(Move(made)); !added) {
        return added;
    }

    NetSweepPoint& point = record_.points.Last();
    if (axis != nullptr) {
        Say("point {}: {} = {}", point.number, plan_.base[axis->setting].name, axis->values[index]);
    } else {
        Say("point {}: the base", point.number);
    }

    bool isSettled = false;
    for (uint32 run = 1; run <= plan_.runs && !isSettled; ++run) {
        for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
            if (auto ran = RunOnce(point, run, attempt); !ran) {
                return ran;
            }

            isSettled = Settle(point);
            if (isSettled) {
                if (auto kept = point.why.TryAssign(point.attempts.Last().result.why.View());
                    !kept) {
                    return kept;
                }
            }

            if (point.attempts.Last().result.verdict != NetSweepVerdict::Tainted) {
                break;
            }
        }
    }

    if (!isSettled) {
        if (auto settled = SettleRuns(point); !settled) {
            return settled;
        }
    }

    if (auto checked = CheckBuild(point); !checked) {
        return checked;
    }

    Say("point {}: {}{}{}", point.number, NetSweepVerdictName(point.verdict),
        point.why.IsEmpty() ? StringView() : StringView(", "), point.why.View());
    failedInRow_ = point.verdict == NetSweepVerdict::Failed ? failedInRow_ + 1 : 0;
    Result<void> ended = Result<void>::Success();
    if (point.verdict == NetSweepVerdict::Stopped) {
        ended = record_.ended.TryAppend(point.why.View());
    } else if (!HasEnded() && failedInRow_ == MaxFailedInRow) {
        ended = record_.ended.TryAppendFormat("{} points in a row failed", MaxFailedInRow);
    }

    if (!ended) {
        return ended;
    }

    // 다른 프로그램이 결과 파일을 연 탓에 몇 시간의 측정을 버리지 않는다. 끝에 다시 쓴다.
    auto written = WriteResults();
    if (!written && written.Error() != ErrorCode::OutOfMemory) {
        Say("  the results could not be written yet: {}", ErrorCodeName(written.Error()));
        return Result<void>::Success();
    }

    return written;
}

Result<void> Sweep::RunOnce(NetSweepPoint& point, uint32 run, uint32 attempt) noexcept {
    NetSweepAttempt made;
    made.run = run;
    made.attempt = attempt;
    StringBuilder<> prefix(NetAllocator());
    if (auto written =
            prefix.TryAppendFormat("{}/points/{}-{}-{}", desc_.output, point.number, run, attempt);
        !written) {
        return written;
    }

    const NetSweepRunDesc desc{.plan = &plan_,
                               .values = point.values.View(),
                               .serverProgram = desc_.serverProgram,
                               .botProgram = desc_.botProgram,
                               .filePrefix = prefix.View()};
    if (auto ran = RunNetSweepOnce(desc, system_, made.result); !ran) {
        return ran;
    }

    const NetSweepRunResult& result = made.result;
    if (result.verdict == NetSweepVerdict::Measured) {
        Say("  run {} of {}: {}", run, plan_.runs,
            result.load.IsOver() ? StringView("measured, over the budget")
                                 : StringView("measured"));
    } else {
        Say("  run {} of {}: {}, {}", run, plan_.runs, NetSweepVerdictName(result.verdict),
            result.why.View());
    }

    return point.attempts.TryPushBack(Move(made));
}

bool Sweep::Settle(NetSweepPoint& point) noexcept {
    const NetSweepAttempt& last = point.attempts.Last();
    if (last.IsUsed()) {
        ++point.usedRuns;
        point.overRuns += last.result.load.IsOver() ? 1 : 0;
    }

    if (last.result.verdict == NetSweepVerdict::Measured ||
        last.result.verdict == NetSweepVerdict::Tainted) {
        return false;
    }

    point.verdict = last.result.verdict;
    return true;
}

// 실행을 다 돌고 정하는 것이다.
Result<void> Sweep::SettleRuns(NetSweepPoint& point) noexcept {
    if (point.usedRuns == 0) {
        point.verdict = NetSweepVerdict::Tainted;
        return point.why.TryAssign(point.attempts.Last().result.why.View());
    }

    if (point.overRuns == 0) {
        return Result<void>::Success();
    }

    point.verdict =
        point.overRuns * 2 > point.usedRuns ? NetSweepVerdict::Limit : NetSweepVerdict::Measured;
    usize stage = 0;
    for (const NetSweepAttempt& attempt : point.attempts) {
        if (attempt.IsUsed() && attempt.result.load.IsOver()) {
            stage = attempt.result.load.longestStage;
        }
    }

    StringBuilder<> why(NetAllocator());
    auto written = why.TryAppendFormat("{} of {} runs went over the budget and {} took the longest",
                                       point.overRuns, point.usedRuns, NetStageNames[stage]);
    return written ? point.why.TryAssign(why.View()) : Move(written);
}

// 도는 동안 서버를 새로 빌드하면 앞의 점과 견줄 수 없다.
Result<void> Sweep::CheckBuild(NetSweepPoint& point) noexcept {
    for (const NetSweepAttempt& attempt : point.attempts) {
        const NetSweepRunResult& result = attempt.result;
        if (result.configuration.IsEmpty()) {
            continue; // 지표가 나오기 앞에 끝났다
        }

        if (record_.configuration.IsEmpty()) {
            if (auto kept = record_.configuration.TryAssign(result.configuration.View()); !kept) {
                return kept;
            }

            if (auto kept = record_.build.TryAssign(result.build.View()); !kept) {
                return kept;
            }
        }

        if (record_.build.View() != result.build.View() ||
            record_.configuration.View() != result.configuration.View()) {
            point.verdict = NetSweepVerdict::Failed;
            if (auto kept = point.why.TryAssign("the server is another build than before"); !kept) {
                return kept;
            }

            return record_.ended.TryAppend(point.why.View());
        }
    }

    return Result<void>::Success();
}

Result<void> Sweep::WriteResult(StringView name, StringView text) noexcept {
    auto written = WriteFileAtomically(
        system_.Files(), NetAllocator(), desc_.output, name,
        Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount()));
    return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
}

Result<void> Sweep::WriteResults() noexcept {
    StringBuilder<> text(NetAllocator());
    if (auto made = WriteNetSweepJson(desc_, record_, text); !made) {
        return made;
    }

    if (auto written = WriteResult("result.json", text.View()); !written) {
        return written;
    }

    text.Clear();
    if (auto made = WriteNetSweepTable(desc_, record_, text); !made) {
        return made;
    }

    return WriteResult("result.md", text.View());
}

} // namespace

bool NetSweepRecord::IsClean() const noexcept {
    for (const NetSweepPoint& point : points) {
        if (point.verdict != NetSweepVerdict::Measured && point.verdict != NetSweepVerdict::Limit) {
            return false;
        }
    }

    return isFinished;
}

Result<void> RunNetSweep(const NetSweepDesc& desc, NetSweepSystem& system,
                         NetSweepRecord& record) noexcept {
    Sweep sweep(desc, system, record);
    return sweep.Run();
}

} // namespace rocks::net
