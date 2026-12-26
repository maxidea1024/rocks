#include <ScriptWorld/ScriptSession.h>

#include "ScriptSessionCVars.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <World/World.h>

// ScriptSession의 reload 요청·적용이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.4절 a-D6·
// a-D8, 모듈 목록 변경 32.26절 b6-D6): 요청 한 칸을 프레임 끝(묶였으면)이나 BindWorld(묶이지
// 않았으면)가 적용한다.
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

Result<void> ScriptSession::FinishReload(ErrorCode error, const ScriptReloadReport& report,
                                         bool ranRuntime) noexcept {
    lastReload_.error = error;
    lastReload_.report = report;
    lastReload_.reason = error == ErrorCode::None ? StringView() : reloadReason_.View();
    // 재생성 결과는 session 사본으로 쥔다(32장 32.81절 c6c2-D5 — runtime 배열은 이 runtime에 닿는
    // 공유 reload가 비우거나 다시 할당한다). 편집 World에서 아직 drain하지 않은 앞 묶음을 덮으면
    // 원인을 남기고 다음 drain을 incomplete로 둔다(32.118절 S1 — 두 묶음의 사슬은 한 대응표로 풀
    // 수 없다).
    // 앞 표시는 이어받는다(runtime을 돌지 않은 거부가 묶음을 비운 뒤 다음 적용이 와도 — 32.119절).
    const bool overwrites =
        reloadUndrained_ && world_ != nullptr && world_->Kind() == WorldKind::Editor;
    const bool dropped = editDropped_ || overwrites;
    ClearReloadRegeneration();
    editDropped_ = dropped;
    if (overwrites) {
        Log::Error(LogScriptSessionReload,
                   "A Sparks reload replaced the edit changes of an earlier reload before the "
                   "editor drained them; the next drain is incomplete");
    }

    if (ranRuntime && runtime_) {
        const ScriptRegenerationOutcome outcome = runtime_->LastRegeneration();
        if (!reloadPairs_.TryAppend(outcome.pairs) || !reloadEnded_.TryAppend(outcome.ended) ||
            (error == ErrorCode::None && !reloadRevised_.TryAppend(runtime_->LastRevisedTypes()))) {
            reloadPairs_.Clear();
            reloadEnded_.Clear();
            reloadRevised_.Clear();
            lastReload_.regeneration.incomplete = true;
            Log::Error(
                LogScriptSessionReload,
                "The regeneration pairs or revised classes of a Sparks reload could not be copied "
                "(OutOfMemory); reload observers get an incomplete regeneration outcome");
        } else {
            lastReload_.regeneration.incomplete = outcome.incomplete;
        }

        lastReload_.regeneration.pairs = reloadPairs_.View();
        lastReload_.regeneration.ended = reloadEnded_.View();
        lastReload_.revisedTypes = reloadRevised_.View();
        reloadUndrained_ = true;
    }

    if (reloadObserver_ != nullptr) {
        reloadObserver_(reloadObserverContext_, lastReload_);
    }

    return error == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error);
}

void ScriptSession::ClearReloadRegeneration() noexcept {
    reloadPairs_.Clear();
    reloadEnded_.Clear();
    reloadRevised_.Clear();
    reloadUndrained_ = false;
    editDropped_ = false;
#if ROCKS_WITH_EDITOR_DATA
    editPairs_.Clear();
    editEnded_.Clear();
    editRevised_.Clear();
#endif
    lastReload_.regeneration = ScriptRegenerationOutcome{};
    lastReload_.revisedTypes = Span<const TypeId>();
}

#if ROCKS_WITH_EDITOR_DATA

ScriptEditChanges ScriptSession::DrainEditChanges() noexcept {
    editPairs_.Clear();
    editEnded_.Clear();
    editRevised_.Clear();
    bool incomplete = editDropped_;
    editDropped_ = false;
    bool copied = true;
    if (reloadUndrained_) {
        reloadUndrained_ = false;
        incomplete = incomplete || lastReload_.regeneration.incomplete;
        copied = editPairs_.TryReserve(reloadPairs_.Size()) &&
                 editEnded_.TryAppend(reloadEnded_.View()) &&
                 editRevised_.TryAppend(reloadRevised_.View());
        if (copied) {
            // 바로 앞 TryReserve가 자리를 잡아 두었으니 TryPushBack은 실패하지 않는다.
            for (const ScriptRegenerationPair& pair : reloadPairs_) {
                static_cast<void>(editPairs_.TryPushBack(ObjectReplacement{pair.old, pair.fresh}));
            }
        }
    }

    if (runtime_) {
        // 프레임 끝 재시도의 클래스(rm-D2 — R2뿐이라 쌍은 없다). reload 목록과 겹치면 하나로 둔다.
        for (const TypeId type : runtime_->RetriedTypes()) {
            bool seen = false;
            for (const TypeId listed : editRevised_) {
                seen = seen || listed == type;
            }

            copied = copied && (seen || editRevised_.TryPushBack(type));
        }

        incomplete = incomplete || runtime_->RetriedTypesIncomplete();
        runtime_->ClearRetriedTypes();
    }

    if (!copied) {
        editPairs_.Clear();
        editEnded_.Clear();
        editRevised_.Clear();
        incomplete = true;
        Log::Error(
            LogScriptSessionReload,
            "The edit changes of the Sparks session could not be collected (OutOfMemory); the "
            "editor gets an incomplete change set");
    }

    return ScriptEditChanges{editPairs_.View(), editEnded_.View(), editRevised_.View(), incomplete};
}

#endif

Result<void> ScriptSession::ApplyPendingReload() noexcept {
    if (!reloadPending_) {
        return Result<void>::Success();
    }

    reloadPending_ = false;
    Array<const sparks::BytecodeModule*> program = Move(pendingReload_);
    pendingReload_ = Array<const sparks::BytecodeModule*>(*allocator_);
    reloadReason_.Clear();

    const auto reject = [&](ErrorCode error) noexcept {
        Log::Error(LogScriptSessionReload,
                   "Sparks reload rejected ({Error}): {Reason}; previous revision kept",
                   ErrorCodeName(error), reloadReason_.View());
        return FinishReload(error, ScriptReloadReport{}, false);
    };
    const auto outOfMemory = [&]() noexcept {
        reloadReason_.Append("the reload ran out of memory");
        return FinishReload(ErrorCode::OutOfMemory, ScriptReloadReport{}, false);
    };
    // 요청은 프로그램의 모듈 전체다(29장 32.26절 b6-D1): 경로가 없거나 겹치면 거부다.
    for (usize asked = 0; asked < program.Size(); ++asked) {
        const StringView path = SessionReloadPath(*program[asked]);
        if (path.IsEmpty()) {
            reloadReason_.AppendFormat("requested module {} has no path", asked);
            return reject(ErrorCode::InvalidArgument);
        }

        for (usize other = 0; other < asked; ++other) {
            if (SessionReloadPath(*program[other]) == path) {
                reloadReason_.AppendFormat("module '{}' is requested twice", path);
                return reject(ErrorCode::InvalidArgument);
            }
        }
    }

    // 지금 모듈마다 새 bytecode(지울 모듈은 null)와 요청 모듈마다 지금 번호(추가는 NoModule)다.
    constexpr usize NoModule = NumericLimits<usize>::Max();
    Array<const sparks::BytecodeModule*> fresh(*allocator_);
    Array<usize> current(*allocator_);
    if (!fresh.TryResize(modules_.Size()) || !current.TryResize(program.Size())) {
        return outOfMemory();
    }

    for (usize asked = 0; asked < program.Size(); ++asked) {
        current[asked] = NoModule;
    }

    for (usize at = 0; at < modules_.Size(); ++at) {
        const StringView path = SessionReloadPath(*modules_[at]);
        if (path.IsEmpty()) {
            reloadReason_.Append("a session module has no path; a reload matches modules by path");
            return reject(ErrorCode::InvalidArgument);
        }

        fresh[at] = nullptr;
        for (usize asked = 0; asked < program.Size(); ++asked) {
            if (SessionReloadPath(*program[asked]) == path) {
                fresh[at] = program[asked];
                current[asked] = at;
            }
        }
    }

    // 새 목록(b6-D6): runtime에 등록한 남는 모듈(지금 순서) → 묶였으면 추가 모듈(프로그램 순 —
    // runtime이 등록한다) → 등록하지 않은 남는 모듈과, 묶이지 않았으면 추가 모듈(프로그램 순 — 다음
    // 묶기가 import 순으로 등록한다).
    const bool bound = runtime_ && world_ != nullptr;
    Array<const sparks::BytecodeModule*> next(*allocator_);
    // 경계 배열은 적용 뒤 다시 만든다(ResetGroupEnds — 모듈마다 하나 + 꼬리 하나까지).
    if (!next.TryReserve(program.Size()) || !groupEnds_.TryReserve(program.Size() + 1)) {
        return outOfMemory();
    }

    for (usize at = 0; at < registered_; ++at) {
        if (fresh[at] != nullptr) {
            static_cast<void>(next.TryPushBack(fresh[at]));
        }
    }

    const usize kept = next.Size();
    for (usize asked = 0; asked < program.Size() && bound; ++asked) {
        if (current[asked] == NoModule) {
            static_cast<void>(next.TryPushBack(program[asked]));
        }
    }

    const usize registered = runtime_ ? next.Size() : 0;
    for (usize asked = 0; asked < program.Size(); ++asked) {
        const bool tail = current[asked] == NoModule ? !bound : current[asked] >= registered_;
        if (tail) {
            static_cast<void>(next.TryPushBack(program[asked]));
        }
    }

    ScriptReloadReport report;
    if (runtime_) {
        // `@cvar` 거울은 모듈 bytecode를 가리킨다(25.9절 d4-D3) — 새 bytecode 모듈(바뀐·추가)의
        // 변수는 링크 전에 등록하고(같은 이름·종류면 같은 번호), runtime이 거부하면 그 거울을 빼고,
        // 성공하면 옛 bytecode의 거울을 뺀다. 적용은 설정 World가 있을 때다(프레임 끝·BindWorld —
        // 설정 문맥이 없는 World면 RegisterModule이 WrongContext다).
        Array<const sparks::BytecodeModule*> declared(*allocator_);
        const auto undeclare = [&]() noexcept {
            for (const sparks::BytecodeModule* module : declared) {
                cvars_->DropModule(*module);
            }
        };
        if (!declared.TryReserve(registered)) {
            return outOfMemory();
        }

        // 바뀐 등록 모듈(지금 번호 순)과 추가 등록 모듈(새 목록의 kept 뒤)이다.
        for (usize step = 0; step < registered_ + (registered - kept); ++step) {
            const sparks::BytecodeModule* const prior =
                step < registered_ ? modules_[step] : nullptr;
            const sparks::BytecodeModule* const module =
                step < registered_ ? fresh[step] : next[kept + step - registered_];
            if (module == nullptr || module == prior) {
                continue;
            }

            if (auto registeredCVars = cvars_->RegisterModule(*module, reloadReason_);
                !registeredCVars) {
                undeclare();
                return reject(registeredCVars.Error());
            }

            static_cast<void>(declared.TryPushBack(module));
        }

        // 재생성은 World 장부 밖 객체를 다루지 못한다. 준비만 한 스트리밍 셀을 먼저 놓게 한다
        // (Docs/Design/WorldStreaming 4.6절).
        if (world_ != nullptr) {
            if (auto prepared = world_->NotifyRegenerationPrepare(); !prepared) {
                undeclare();
                reloadReason_.Append(
                    "objects prepared outside the World could not be released before the reload");
                return reject(prepared.Error());
            }
        }

        // runtime에 등록한 앞부분만 runtime이 바꾼다(묶이지 않은 동안 더한 뒷부분은 다음 묶기가
        // 새 bytecode로 등록한다). 지금 등록 모듈 중 새 목록에 없는 것은 runtime이 지운다.
        auto applied = runtime_->ReloadModules(next.View().Left(registered), pendingExecutions_,
                                               reloadReason_);
        if (!applied) {
            undeclare();
            return FinishReload(applied.Error(), ScriptReloadReport{}, true);
        }

        report = applied.Value();
        for (usize at = 0; at < registered_ && cvars_; ++at) {
            if (fresh[at] != modules_[at]) {
                cvars_->DropModule(*modules_[at]);
            }
        }
    } else {
        for (usize at = 0; at < modules_.Size(); ++at) {
            report.modules += fresh[at] != nullptr && fresh[at] != modules_[at] ? 1u : 0u;
            report.removedModules += fresh[at] == nullptr ? 1u : 0u;
        }

        for (usize asked = 0; asked < program.Size(); ++asked) {
            report.addedModules += current[asked] == NoModule ? 1u : 0u;
        }
    }

    modules_ = Move(next);
    registered_ = registered;
    ResetGroupEnds();
    return FinishReload(ErrorCode::None, report, runtime_.Get() != nullptr);
}

} // namespace rocks
