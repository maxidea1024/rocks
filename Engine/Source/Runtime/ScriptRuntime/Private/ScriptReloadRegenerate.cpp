#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include "ScriptClasses.h"
#include "ScriptRegenerationWork.h"

// R3 재생성의 시작과 끝이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.40절 c4-D5·c4-D6,
// 32.42절 c4b-D2·c4b-D3·c4b-D6): 옛 객체를 처리기로 기록·끝내기 전에 VM 값을 담고, 확정 뒤(또는
// 거부 정리 뒤 옛 revision으로) 새 객체를 만들어 값·부착을 되쓰고 참조를 옮긴 뒤 생성을 끝낸다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptRegenerate{"ScriptRuntime"};

// 객체 하나를 잃었다는 원인 로그다(옛 객체 번호 — Entity는 World 처리기가 안다). error가 None이면
// 그 단계의 스크립트 fault다.
void RegenerateLogLost(const detail::ScriptClassRecord* record, ObjectHandle old, const char* step,
                       ErrorCode error) noexcept {
    if (error == ErrorCode::None) {
        Log::Error(LogScriptRegenerate,
                   "A Sparks object of class {Class} (object #{Object}) was lost while it was "
                   "regenerated: {Step} raised a script fault",
                   record != nullptr ? record->name.View() : StringView("?"), old.slot, step);
        return;
    }

    Log::Error(LogScriptRegenerate,
               "A Sparks object of class {Class} (object #{Object}) was lost while it was "
               "regenerated: {Step} failed ({Error})",
               record != nullptr ? record->name.View() : StringView("?"), old.slot, step,
               ErrorCodeName(error));
}

void RegenerateAddValues(sparks::VmRestoreReport& total,
                         const sparks::VmRestoreReport& part) noexcept {
    total.moved += part.moved;
    total.converted += part.converted;
    total.lost += part.lost;
    total.held += part.held;
    total.unmatched += part.unmatched;
}

} // namespace

void ScriptRuntime::DropRegeneration(detail::ScriptRegeneration& work) noexcept {
    for (detail::ScriptRegenerationItem& item : work.items) {
        session_.ReleaseSavedValues(item.saved);
        if (InstanceState* state = instances_.Find(item.vm)) {
            state->regenerating = false;
        }
    }

    work.items.Clear();
    if (regenerationHandler_ != nullptr) {
        regenerationHandler_->Reset();
    }
}

Result<void> ScriptRuntime::BeginRegeneration(detail::ScriptRegeneration& work,
                                              StringBuilderBase& reason) noexcept {
    Array<ObjectHandle> objects(*allocator_);
    if (!objects.TryReserve(work.items.Size())) {
        DropRegeneration(work);
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const detail::ScriptRegenerationItem& item : work.items) {
        static_cast<void>(objects.TryPushBack(item.old)); // 예약했다
    }

    if (auto captured = regenerationHandler_->Capture(objects.View()); !captured) {
        reason.AppendFormat("the objects of a Sparks class whose base class or engine layout "
                            "changed could not be recorded for regeneration ({})",
                            ErrorCodeName(captured.Error()));
        DropRegeneration(work);
        return captured;
    }

    for (detail::ScriptRegenerationItem& item : work.items) {
        const uint32 instance = session_.Find(item.vm);
        auto saved = instance != sparks::NoBytecodeIndex
                         ? session_.SaveInstanceValues(instance, item.saved)
                         : Result<void>::Failure(ErrorCode::InvalidArgument);
        if (!saved) {
            reason.AppendFormat("the script values of a Sparks object of class '{}' could not be "
                                "kept for regeneration ({})",
                                item.record->name.View(), ErrorCodeName(saved.Error()));
            DropRegeneration(work);
            return saved;
        }
    }

    ending_ = work.frozen.View();
    auto ended = regenerationHandler_->End(objects.View());
    ending_ = Span<const detail::ScriptClassRecord* const>();
    if (!ended) {
        reason.AppendFormat("the objects to regenerate could not be ended ({})",
                            ErrorCodeName(ended.Error()));
        DropRegeneration(work);
        return ended;
    }

    // 종료가 Destroy hook으로 이미 뗐을 수 있다. 남은 것은 GC 회수 전에 뗀다(회수의 release는 할
    // 일이 없다 — 32.42절).
    work.ended = true;
    for (const detail::ScriptRegenerationItem& item : work.items) {
        if (instances_.Find(item.vm) != nullptr ||
            session_.Find(item.vm) != sparks::NoBytecodeIndex) {
            ForgetInstance(item.vm);
        }
    }

    return Result<void>::Success();
}

void ScriptRuntime::FinishRegeneration(detail::ScriptRegeneration& work,
                                       ScriptReloadReport* report) noexcept {
    uint32 made = 0;
    uint32 lost = 0;
    sparks::VmRestoreReport values;
    Array<ScriptRegenerationPair> pairs(*allocator_);
    const bool room = static_cast<bool>(pairs.TryReserve(work.items.Size()));
    // 객체 하나를 잃는다(만든 새 객체는 버린다).
    const auto lose = [&](detail::ScriptRegenerationItem& item, const char* step, ErrorCode error,
                          bool discard) noexcept {
        RegenerateLogLost(item.record, item.old, step, error);
        if (discard && !item.fresh.IsNull()) {
            regenerationHandler_->Discard(item.fresh);
        }

        item.fresh = ObjectHandle{};
        ++lost;
    };

    // 객체마다 만들고 VM 값을 되쓴다(c4-D5 6).
    for (detail::ScriptRegenerationItem& item : work.items) {
        if (!room) {
            session_.ReleaseSavedValues(item.saved);
            lose(item, "reserving the regeneration table", ErrorCode::OutOfMemory, false);
            continue;
        }

        auto spawned = regenerationHandler_->Spawn(item.old);
        if (!spawned) {
            session_.ReleaseSavedValues(item.saved);
            lose(item, "spawning the new object", spawned.Error(), false);
            continue;
        }

        item.fresh = spawned.Value();
        auto encoded = host_.ToVm(item.fresh);
        const uint32 instance = encoded ? session_.Find(encoded.Value()) : sparks::NoBytecodeIndex;
        if (instance == sparks::NoBytecodeIndex) {
            session_.ReleaseSavedValues(item.saved);
            lose(item, "attaching the new script instance",
                 encoded ? ErrorCode::NotFound : encoded.Error(), true);
            continue;
        }

        // 캡처하지 않은 클래스는 `$init`을 먼저 돌리고(새 필드 초기값) 그 위에 값을 되쓴다 —
        // Awake의 Initialize는 다시 돌리지 않는다(32.46절 c4d-D3).
        InstanceState* const state = instances_.Find(encoded.Value());
        if (state != nullptr && !state->record->captured) {
            // fault도 그 객체를 잃는다(보통 생성의 Initialize fault가 생성 실패인 것과 같다 —
            // 32.48절 c4e-D1).
            auto ran = session_.RunInit(instance);
            if (!ran || ran.Value().outcome == sparks::VmOutcome::Faulted) {
                session_.ReleaseSavedValues(item.saved);
                lose(item, "running the field initializers", ran ? ErrorCode::None : ran.Error(),
                     true);
                continue;
            }
        }

        if (state != nullptr) {
            state->initialized = true;
        }

        sparks::VmRestoreReport restored;
        auto written = session_.RestoreInstanceValues(instance, item.saved, restored);
        session_.ReleaseSavedValues(item.saved);
        if (!written) {
            lose(item, "restoring the script values", written.Error(), true);
            continue;
        }

        RegenerateAddValues(values, restored);
        static_cast<void>(pairs.TryPushBack(ScriptRegenerationPair{item.old, item.fresh})); // 예약
    }

    // 엔진 상태(owner·부착 등)를 되쓴다. 실패한 객체는 버리고 쌍에서 뺀다.
    for (detail::ScriptRegenerationItem& item : work.items) {
        if (item.fresh.IsNull()) {
            continue;
        }

        if (auto restored = regenerationHandler_->Restore(item.old, item.fresh, pairs.View());
            !restored) {
            lose(item, "restoring its engine state", restored.Error(), true);
        }
    }

    pairs.Clear();
    Array<sparks::VmObjectRemap> remaps(*allocator_);
    const bool remapRoom = static_cast<bool>(remaps.TryReserve(work.items.Size()));
    for (const detail::ScriptRegenerationItem& item : work.items) {
        if (item.fresh.IsNull()) {
            continue;
        }

        static_cast<void>(pairs.TryPushBack(ScriptRegenerationPair{item.old, item.fresh}));
        auto encoded = host_.ToVm(item.fresh);
        if (remapRoom && encoded) {
            static_cast<void>(remaps.TryPushBack(sparks::VmObjectRemap{item.vm, encoded.Value()}));
        }
    }

    // 참조 교체(c4-D5 6·c4b-D6): 엔진 객체 필드, VM 값, 클래스 기록의 캡처 초기값. 실패는 만든
    // 객체를 둔 채 원인 로그다(옛 객체를 가리키는 참조가 남는다 — 끝난 객체라 stale).
#if ROCKS_WITH_EDITOR_DATA
    if (!pairs.IsEmpty()) {
        Array<ObjectReplacement> replacements(*allocator_);
        Result<void> replaced = Result<void>::Failure(ErrorCode::OutOfMemory);
        if (replacements.TryReserve(pairs.Size())) {
            for (const ScriptRegenerationPair& pair : pairs) {
                static_cast<void>(
                    replacements.TryPushBack(ObjectReplacement{pair.old, pair.fresh})); // 예약
            }

            ReferenceReplaceOutcome outcome;
            replaced = ReplaceReferences(host_.Registry(), host_.Access(), replacements.View(),
                                         nullptr, nullptr, outcome);
        }

        if (!replaced) {
            Log::Error(LogScriptRegenerate,
                       "Engine references to regenerated Sparks objects were not moved to the new "
                       "objects ({Error}); they still point at the ended objects",
                       ErrorCodeName(replaced.Error()));
        }
    }
#endif

    if (!pairs.IsEmpty()) {
        Result<void> remapped = Result<void>::Failure(ErrorCode::OutOfMemory);
        if (remapRoom && remaps.Size() == pairs.Size()) {
            sparks::VmRemapReport remapReport;
            remapped = session_.RemapObjects(remaps.View(), remapReport);
        }

        if (!remapped) {
            Log::Error(LogScriptRegenerate,
                       "Script references to regenerated Sparks objects were not moved to the new "
                       "objects ({Error}); they still point at the ended objects",
                       ErrorCodeName(remapped.Error()));
        }

        for (const UniquePtr<detail::ScriptClassRecord>& record : classes_) {
            if (!record->captured || !remapped) {
                continue;
            }

            if (auto initial = session_.RemapInitialRefValues(record->initial, remaps.View());
                !initial) {
                Log::Error(LogScriptRegenerate,
                           "Sparks class {Class}: captured initial references to regenerated "
                           "objects were not moved ({Error})",
                           record->name.View(), ErrorCodeName(initial.Error()));
            }
        }
    }

    // 생성 끝(Awake·Enable — Start는 다음 시작 단계). 실패하면 처리기가 새 객체를 정리했다.
    for (detail::ScriptRegenerationItem& item : work.items) {
        if (item.fresh.IsNull()) {
            continue;
        }

        if (auto finished = regenerationHandler_->Finish(item.fresh); !finished) {
            lose(item, "finishing the new object", finished.Error(), false);
            continue;
        }

        ++made;
    }

    regenerationHandler_->Reset();
    work.items.Clear();
    work.ended = false;
    if (report != nullptr) {
        report->regenerated = made;
        report->regenerationLost = lost;
        report->regenerationValues = values;
        return;
    }

    Log::Warning(LogScriptRegenerate,
                 "A refused Sparks reload had already ended the objects to regenerate; {Made} were "
                 "made again with the previous revision and {Lost} were lost",
                 made, lost);
}

} // namespace rocks
