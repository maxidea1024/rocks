#include <ScriptWorld/ScriptSession.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>

// ScriptSession의 reload 요청·적용이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D6·
// a-D8): 요청 한 칸을 프레임 끝(묶였으면)이나 BindWorld(묶이지 않았으면)가 적용한다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptSessionReload{"ScriptWorld"};

StringView SessionReloadPath(const sparks::BytecodeModule& module) noexcept {
    return module.path != sparks::NoBytecodeIndex ? module.String(module.path) : StringView();
}

} // namespace

Result<void> ScriptSession::RequestReload(Span<const sparks::BytecodeModule* const> modules,
                                          sparks::VmReloadExecutions executions) noexcept {
    bool valid = !modules.IsEmpty();
    for (const sparks::BytecodeModule* module : modules) {
        valid = valid && module != nullptr;
    }

    if (!valid) {
        Log::Error(
            LogScriptSessionReload,
            "Sparks reload request was refused: it needs the whole program (no null module)");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<const sparks::BytecodeModule*> next(*allocator_);
    if (auto copied = next.TryAppend(modules); !copied) {
        return copied;
    }

    pendingReload_ = Move(next);
    pendingExecutions_ = executions;
    reloadPending_ = true;
    return Result<void>::Success();
}

Result<void> ScriptSession::FinishReload(ErrorCode error,
                                         const ScriptReloadReport& report) noexcept {
    lastReload_.error = error;
    lastReload_.report = report;
    lastReload_.reason = error == ErrorCode::None ? StringView() : reloadReason_.View();
    if (reloadObserver_ != nullptr) {
        reloadObserver_(reloadObserverContext_, lastReload_);
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

Result<void> ScriptSession::ApplyPendingReload() noexcept {
    if (!reloadPending_) {
        return Result<void>::Success();
    }

    reloadPending_ = false;
    Array<const sparks::BytecodeModule*> program = Move(pendingReload_);
    pendingReload_ = Array<const sparks::BytecodeModule*>(*allocator_);
    reloadReason_.Clear();

    // 경로마다 요청 모듈을 찾는다(경로 집합이 같아야 한다 — 추가·삭제는 EI6b).
    Array<const sparks::BytecodeModule*> ordered(*allocator_);
    if (!ordered.TryResize(modules_.Size())) {
        reloadReason_.Append("the reload ran out of memory");
        return FinishReload(ErrorCode::OutOfMemory, ScriptReloadReport{});
    }

    bool matched = program.Size() == modules_.Size();
    for (usize at = 0; at < modules_.Size() && matched; ++at) {
        const StringView path = SessionReloadPath(*modules_[at]);
        usize found = 0;
        for (const sparks::BytecodeModule* module : program) {
            if (!path.IsEmpty() && SessionReloadPath(*module) == path) {
                ordered[at] = module;
                ++found;
            }
        }

        matched = found == 1;
    }

    if (!matched) {
        reloadReason_.AppendFormat("the module list changed ({} modules now, {} requested, or a "
                                   "path is missing, repeated or empty)",
                                   modules_.Size(), program.Size());
        Log::Error(LogScriptSessionReload,
                   "Sparks reload rejected (InvalidArgument): {Reason}; previous revision kept",
                   reloadReason_.View());
        return FinishReload(ErrorCode::InvalidArgument, ScriptReloadReport{});
    }

    ScriptReloadReport report;
    if (runtime_) {
        // runtime에 등록한 앞부분만 runtime이 바꾼다(묶이지 않은 동안 더한 뒷부분은 다음 묶기가
        // 새 bytecode로 등록한다).
        auto applied = runtime_->ReloadModules(ordered.View().Left(registered_), pendingExecutions_,
                                               reloadReason_);
        if (!applied) {
            return FinishReload(applied.Error(), ScriptReloadReport{});
        }

        report = applied.Value();
    } else {
        for (usize at = 0; at < modules_.Size(); ++at) {
            report.modules += modules_[at] != ordered[at] ? 1u : 0u;
        }
    }

    for (usize at = 0; at < modules_.Size(); ++at) {
        modules_[at] = ordered[at];
    }

    return FinishReload(ErrorCode::None, report);
}

} // namespace rocks
