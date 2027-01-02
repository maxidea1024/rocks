#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Containers/HashMap.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/ObjectOrigin.h>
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

usize ScriptRuntime::RegenerationMarkers() const noexcept {
    usize markers = 0;
    instances_.ForEach([&](const uint64&, const InstanceState& state) noexcept {
        if (state.regenerating) {
            ++markers;
        }
    });
    for (usize index = 0; index < classes_.Size(); ++index) {
        if (classes_[index]->captureDeferred) {
            ++markers;
        }
    }

    return markers;
}

void ScriptRuntime::DropRegeneration(detail::ScriptRegeneration& work) noexcept {
    for (detail::ScriptRegenerationItem& item : work.items) {
        session_.ReleaseSavedValues(item.saved);
        if (InstanceState* state = instances_.Find(item.vm)) {
            state->regenerating = false;
        }

        for (detail::ScriptRegenerationPart& part : item.parts) {
            session_.ReleaseSavedValues(part.saved);
            InstanceState* const state = part.script ? instances_.Find(part.vm) : nullptr;
            if (state != nullptr) {
                state->regenerating = false;
            }
        }
    }

    work.items.Clear();
    if (regenerationHandler_ != nullptr) {
        regenerationHandler_->Reset();
    }
}

void ScriptRuntime::ClearRegenerationOutcome() noexcept {
    regenerationPairs_.Clear();
    regenerationEnded_.Clear();
    regenerationIncomplete_ = false;
}

void ScriptRuntime::ClearReloadOutcome() noexcept {
    ClearRegenerationOutcome();
    revisedTypes_.Clear();
}

void ScriptRuntime::RecordRegenerationOutcome(const detail::ScriptRegeneration& work) noexcept {
    ClearRegenerationOutcome();
    usize count = 0;
    for (const detail::ScriptRegenerationItem& item : work.items) {
        count += 1 + item.parts.Size();
    }

    if (!regenerationPairs_.TryReserve(count) || !regenerationEnded_.TryReserve(count)) {
        ClearRegenerationOutcome();
        regenerationIncomplete_ = true;
        Log::Error(LogScriptRegenerate,
                   "The old and new handles of {Count} regenerated Sparks objects could not be "
                   "recorded (OutOfMemory); reload observers get an incomplete regeneration "
                   "outcome",
                   count);
        return;
    }

    // 생성 끝 뒤라 fresh가 최종이다(잃은 뿌리는 lose가 뿌리·부분의 fresh를 비웠다).
    for (const detail::ScriptRegenerationItem& item : work.items) {
        const bool made = !item.fresh.IsNull();
        if (made) {
            static_cast<void>(regenerationPairs_.TryPushBack(
                ScriptRegenerationPair{item.old, item.fresh})); // 예약
        } else {
            static_cast<void>(regenerationEnded_.TryPushBack(item.old)); // 예약
        }

        for (const detail::ScriptRegenerationPart& part : item.parts) {
            if (made && !part.fresh.IsNull()) {
                static_cast<void>(regenerationPairs_.TryPushBack(
                    ScriptRegenerationPair{part.old, part.fresh})); // 예약
            } else {
                static_cast<void>(regenerationEnded_.TryPushBack(part.old)); // 예약
            }
        }
    }
}

Result<ObjectHandle> ScriptRuntime::RegenerationRoot(ObjectHandle object) noexcept {
    ObjectRegistry& registry = host_.Registry();
    ObjectHandle at = object;
    while (true) {
        auto origin = registry.GetOrigin(host_.Access(), at);
        if (!origin) {
            return Result<ObjectHandle>::Failure(origin.Error());
        }

        if (origin.Value() != ObjectOrigin::ClassSubobject) {
            return Result<ObjectHandle>::Success(at);
        }

        auto outer = registry.GetOuter(host_.Access(), at);
        if (!outer) {
            return Result<ObjectHandle>::Failure(outer.Error());
        }

        if (outer.Value().IsNull()) {
            return Result<ObjectHandle>::Success(at);
        }

        at = outer.Value();
    }
}

Result<void> ScriptRuntime::ListRegenerationParts(detail::ScriptRegenerationItem& item) noexcept {
    // 너비 우선: 뿌리 아래를 먼저 담고 담은 부분마다 그 아래를 잇는다.
    if (auto appended = AppendDeclaredParts(item, item.old, detail::NoRegenerationParent);
        !appended) {
        return appended;
    }

    return ExpandRegenerationParts(item, 0);
}

Result<void> ScriptRuntime::ExpandRegenerationParts(detail::ScriptRegenerationItem& item,
                                                    usize cursor) noexcept {
    for (; cursor < item.parts.Size(); ++cursor) {
        const ObjectHandle owner = item.parts[cursor].old;
        if (auto appended = AppendDeclaredParts(item, owner, static_cast<uint32>(cursor));
            !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptRuntime::AppendDeclaredParts(detail::ScriptRegenerationItem& item,
                                                ObjectHandle owner, uint32 parent) noexcept {
    ObjectRegistry& registry = host_.Registry();
    DeclaredSubobjectValue declared[MaxClassSubobjects];
    auto read = registry.ReadDeclaredSubobjects(host_.Access(), owner, declared);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    for (usize index = 0; index < read.Value(); ++index) {
        if (declared[index].object.IsNull()) {
            continue;
        }

        auto type = registry.AcquireType(host_.Access(), declared[index].object);
        auto encoded = host_.ToVm(declared[index].object);
        if (!type || !encoded) {
            return Result<void>::Failure(!type ? type.Error() : encoded.Error());
        }

        detail::ScriptRegenerationPart part(*allocator_);
        part.parent = parent;
        part.id = declared[index].id;
        part.type = type.Value().Id();
        part.old = declared[index].object;
        part.vm = encoded.Value();
        InstanceState* const state = instances_.Find(part.vm);
        part.script = state != nullptr;
        if (!item.parts.TryPushBack(Move(part))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (state != nullptr) {
            state->regenerating = true;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptRuntime::AbsorbRuntimeParts(detail::ScriptRegeneration& work,
                                               StringBuilderBase& reason) noexcept {
    if (regenerationHandler_ == nullptr) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = host_.Registry();
    Array<ObjectHandle> runtime(*allocator_);
    // 다른 item의 부분으로 옮긴 item 표지다(끝에 집합에서 뺀다).
    Array<uint8> absorbed(*allocator_);
    if (!absorbed.TryResize(work.items.Size())) {
        reason.Append("the regeneration set could not be extended with run-time components "
                      "(OutOfMemory)");
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& mark : absorbed) {
        mark = 0;
    }

    // 옛 객체 → item 자리다(부분마다 item 전체를 훑지 않는다 — 32.64절 c5c4-D4).
    HashMap<ObjectHandle, usize> roots(*allocator_);
    if (!roots.Reserve(work.items.Size())) {
        reason.Append("the regeneration set could not be extended with run-time components "
                      "(OutOfMemory)");
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < work.items.Size(); ++at) {
        if (!roots.Insert(work.items[at].old, at)) {
            reason.Append("the regeneration set could not be extended with run-time components "
                          "(OutOfMemory)");
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    const auto failed = [&](const detail::ScriptRegenerationItem& item, const char* step,
                            ErrorCode error) noexcept {
        reason.AppendFormat("the components added at run time to a Sparks object of class '{}' "
                            "could not be {} for regeneration ({})",
                            item.record != nullptr ? item.record->name.View() : StringView("?"),
                            step, ErrorCodeName(error));
        return Result<void>::Failure(error);
    };
    for (usize at = 0; at < work.items.Size(); ++at) {
        if (absorbed[at] != 0) {
            continue;
        }

        runtime.Clear();
        if (auto listed = regenerationHandler_->ListRuntimeParts(work.items[at].old, runtime);
            !listed) {
            return failed(work.items[at], "listed", listed.Error());
        }

        for (const ObjectHandle old : runtime) {
            // 자기 클래스가 바뀌어 단독 뿌리였던 component는 소유 Actor의 부분으로 옮긴다.
            if (const usize* other = roots.Find(old); other != nullptr && *other != at) {
                absorbed[*other] = 1;
            }

            auto type = registry.AcquireType(host_.Access(), old);
            auto encoded = host_.ToVm(old);
            if (!type || !encoded) {
                return failed(work.items[at], "read", !type ? type.Error() : encoded.Error());
            }

            detail::ScriptRegenerationPart part(*allocator_);
            part.type = type.Value().Id();
            part.old = old;
            part.vm = encoded.Value();
            part.runtime = true;
            InstanceState* const state = instances_.Find(part.vm);
            part.script = state != nullptr;
            const usize first = work.items[at].parts.Size();
            if (!work.items[at].parts.TryPushBack(Move(part))) {
                return failed(work.items[at], "listed", ErrorCode::OutOfMemory);
            }

            if (state != nullptr) {
                state->regenerating = true;
            }

            if (auto expanded = ExpandRegenerationParts(work.items[at], first); !expanded) {
                return failed(work.items[at], "listed", expanded.Error());
            }
        }
    }

    // 만든 객체가 같은 묶음에 있는 것은 그 새 객체가 만든다. 여기서도 만들면 둘이 된다.
    for (detail::ScriptRegenerationItem& item : work.items) {
        // component도 답이 있으므로(그 Actor) 자식 Actor에서 시작한 것만 뜻이 있다. component
        // 하나만 다시 만들 때 Actor가 묶음에 있으면 위에서 이미 부분으로 옮겼다.
        for (ObjectHandle maker = regenerationHandler_->MakerOf(item.old);
             !maker.IsNull() && !item.madeByOther; maker = regenerationHandler_->MakerOf(maker)) {
            item.madeByOther = roots.Find(maker) != nullptr;
        }
    }

    // 옮긴 item을 뒤에서부터 뺀다(그 부분의 표지는 새 부분 목록이 다시 켰다).
    for (usize at = work.items.Size(); at > 0; --at) {
        if (absorbed[at - 1] != 0) {
            static_cast<void>(work.items.TryRemoveAt(at - 1)); // 줄이기는 실패하지 않는다
        }
    }

    return Result<void>::Success();
}

void ScriptRuntime::CarryRegenerationParts(detail::ScriptRegenerationItem& item,
                                           Array<ScriptRegenerationPair>& pairs,
                                           sparks::VmRestoreReport& values, uint32& dropped,
                                           uint32& lostParts) noexcept {
    ObjectRegistry& registry = host_.Registry();
    DeclaredSubobjectValue declared[MaxClassSubobjects];
    // 부분의 보관 값을 잃는다: 보관 필드 수를 잃은 값으로 센다(32장 32.74절 c5e6-D2 — 복원이 중간에
    // 실패해 앞서 쓴 칸이 남아도 무엇을 썼는지 보장하지 않으므로 모두 잃은 수다).
    const auto partLost = [&](const detail::ScriptRegenerationPart& part, uint32 savedFields,
                              const char* step, ErrorCode error) noexcept {
        values.lost += savedFields;
        Log::Error(LogScriptRegenerate,
                   "The script values of declared component #{Part} of a regenerated Sparks "
                   "object of class {Class} were lost: {Step} failed ({Error})",
                   part.old.slot,
                   item.record != nullptr ? item.record->name.View() : StringView("?"), step,
                   error == ErrorCode::None ? StringView("script fault")
                                            : StringView(ErrorCodeName(error)));
    };
    for (detail::ScriptRegenerationPart& part : item.parts) {
        part.fresh = ObjectHandle{};
        part.lost = false;
        const uint32 savedFields = static_cast<uint32>(part.saved.fields.Size());
        const bool parentLost =
            part.parent != detail::NoRegenerationParent && item.parts[part.parent].lost;
        const ObjectHandle owner = part.parent == detail::NoRegenerationParent
                                       ? item.fresh
                                       : item.parts[part.parent].fresh;
        if (part.runtime) {
            // 실행 중 부분은 처리기가 새 뿌리에 다시 만든 객체가 짝이다(32.62절 c5c3-D6).
            part.fresh =
                owner.IsNull() ? ObjectHandle{} : regenerationHandler_->FreshRuntimePart(part.old);
        } else {
            // 새 owner의 같은 SubobjectGuid·같은 타입 subobject가 짝이다(c5-D4).
            auto read = owner.IsNull()
                            ? Result<usize>::Success(0)
                            : registry.ReadDeclaredSubobjects(host_.Access(), owner, declared);
            for (usize index = 0; read && index < read.Value() && part.fresh.IsNull(); ++index) {
                if (declared[index].id != part.id || declared[index].object.IsNull()) {
                    continue;
                }

                auto type = registry.AcquireType(host_.Access(), declared[index].object);
                if (type && type.Value().Id() == part.type) {
                    part.fresh = declared[index].object;
                }
            }
        }

        if (part.fresh.IsNull()) {
            // 실행 중 부분은 처리기가 늘 다시 만들므로 없으면 실패다. 부모 부분을 실패로 잃은
            // 부분도 그렇다. 그 밖(새 revision이 지운 `let`·바뀐 타입)만 의도한 버림이다(c6a-D6).
            if (part.runtime || parentLost) {
                part.lost = true;
                ++lostParts;
                values.lost += part.script ? savedFields : 0;
                Log::Error(LogScriptRegenerate,
                           "Declared component #{Part} of a regenerated Sparks object of class "
                           "{Class} was lost: {Reason}; its {Fields} script values were lost",
                           part.old.slot,
                           item.record != nullptr ? item.record->name.View() : StringView("?"),
                           parentLost ? StringView("its parent part was lost")
                                      : StringView("it could not be made again"),
                           part.script ? savedFields : 0);
                session_.ReleaseSavedValues(part.saved);
                continue;
            }

            session_.ReleaseSavedValues(part.saved);
            ++dropped;
            continue;
        }

        static_cast<void>(pairs.TryPushBack(ScriptRegenerationPair{part.old, part.fresh})); // 예약
        if (!part.script) {
            continue;
        }

        auto encoded = host_.ToVm(part.fresh);
        const uint32 instance = encoded ? session_.Find(encoded.Value()) : sparks::NoBytecodeIndex;
        InstanceState* const state = encoded ? instances_.Find(encoded.Value()) : nullptr;
        if (instance == sparks::NoBytecodeIndex || state == nullptr) {
            session_.ReleaseSavedValues(part.saved);
            partLost(part, savedFields, "finding the new script instance",
                     encoded ? ErrorCode::NotFound : encoded.Error());
            continue;
        }

        if (!state->record->captured) {
            auto ran = session_.RunInit(instance);
            if (!ran || ran.Value().outcome == sparks::VmOutcome::Faulted) {
                session_.ReleaseSavedValues(part.saved);
                partLost(part, savedFields, "running the field initializers",
                         ran ? ErrorCode::None : ran.Error());
                continue;
            }
        }

        state->initialized = true;
        sparks::VmRestoreReport restored;
        auto written = session_.RestoreInstanceValues(instance, part.saved, restored);
        session_.ReleaseSavedValues(part.saved);
        if (!written) {
            partLost(part, savedFields, "restoring the script values", written.Error());
            continue;
        }

        RegenerateAddValues(values, restored);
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

        // 선언 subobject 부분 중 이 runtime의 Sparks instance도 담는다(32.47절 c5-D4).
        for (detail::ScriptRegenerationPart& part : item.parts) {
            const uint32 at = part.script ? session_.Find(part.vm) : sparks::NoBytecodeIndex;
            if (!part.script) {
                continue;
            }

            auto kept = at != sparks::NoBytecodeIndex
                            ? session_.SaveInstanceValues(at, part.saved)
                            : Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!kept) {
                reason.AppendFormat("the script values of a declared component of a Sparks object "
                                    "of class '{}' could not be kept for regeneration ({})",
                                    item.record->name.View(), ErrorCodeName(kept.Error()));
                DropRegeneration(work);
                return kept;
            }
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

        for (const detail::ScriptRegenerationPart& part : item.parts) {
            if (part.script && (instances_.Find(part.vm) != nullptr ||
                                session_.Find(part.vm) != sparks::NoBytecodeIndex)) {
                ForgetInstance(part.vm);
            }
        }
    }

    return Result<void>::Success();
}

void ScriptRuntime::FinishRegeneration(detail::ScriptRegeneration& work,
                                       ScriptReloadReport* report) noexcept {
    uint32 made = 0;
    uint32 lost = 0;
    uint32 carried = 0;
    uint32 dropped = 0;
    uint32 lostParts = 0;
    sparks::VmRestoreReport values;
    usize partCount = 0;
    for (const detail::ScriptRegenerationItem& item : work.items) {
        partCount += item.parts.Size();
    }

    Array<ScriptRegenerationPair> pairs(*allocator_);
    const bool room = static_cast<bool>(pairs.TryReserve(work.items.Size() + partCount));
    // 객체 하나를 잃는다(만든 새 객체는 버린다 — 그 선언 subobject도 함께 끝난다).
    const auto lose = [&](detail::ScriptRegenerationItem& item, const char* step, ErrorCode error,
                          bool discard) noexcept {
        RegenerateLogLost(item.record, item.old, step, error);
        for (detail::ScriptRegenerationPart& part : item.parts) {
            session_.ReleaseSavedValues(part.saved);
            part.fresh = ObjectHandle{};
        }

        if (discard && !item.fresh.IsNull()) {
            regenerationHandler_->Discard(item.fresh);
        }

        item.fresh = ObjectHandle{};
        ++lost;
    };

    // 객체마다 만들고 VM 값을 되쓴다(c4-D5 6).
    for (detail::ScriptRegenerationItem& item : work.items) {
        if (item.madeByOther) {
            // 새 부모가 클래스 기본값으로 만든다. 옛 값은 옮기지 않는다.
            session_.ReleaseSavedValues(item.saved);
            for (detail::ScriptRegenerationPart& part : item.parts) {
                session_.ReleaseSavedValues(part.saved);
            }

            continue;
        }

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
        CarryRegenerationParts(item, pairs, values, dropped, lostParts);
    }

    // 엔진 상태(엔진 필드·owner·부착 등)를 되쓴다. 실패한 객체는 버리고 쌍에서 뺀다. 필드 수는 생성
    // 끝에 센다 — 잃은 새 객체에 쓴 필드는 잃은 수다(32.56절 c5b2-D3).
    ScriptRegenerationRestoreReport restoredFields;
    const auto countFields = [&restoredFields](const detail::ScriptRegenerationItem& item,
                                               bool made) noexcept {
        restoredFields.fields += made ? item.fields.fields : 0;
        restoredFields.droppedFields += item.fields.droppedFields;
        restoredFields.lostFields += item.fields.lostFields + (made ? 0 : item.fields.fields);
    };
    for (detail::ScriptRegenerationItem& item : work.items) {
        if (item.fresh.IsNull()) {
            continue;
        }

        if (auto restored =
                regenerationHandler_->Restore(item.old, item.fresh, pairs.View(), item.fields);
            !restored) {
            countFields(item, false);
            lose(item, "restoring its engine state", restored.Error(), true);
        }
    }

    pairs.Clear();
    Array<sparks::VmObjectRemap> remaps(*allocator_);
    bool remapFull = static_cast<bool>(remaps.TryReserve(work.items.Size() + partCount));
    const auto remap = [&](uint64 from, ObjectHandle fresh) noexcept {
        auto encoded = host_.ToVm(fresh);
        if (remapFull && encoded) {
            static_cast<void>(remaps.TryPushBack(sparks::VmObjectRemap{from, encoded.Value()}));
        } else {
            remapFull = false;
        }
    };
    for (const detail::ScriptRegenerationItem& item : work.items) {
        if (item.fresh.IsNull()) {
            continue;
        }

        static_cast<void>(pairs.TryPushBack(ScriptRegenerationPair{item.old, item.fresh}));
        remap(item.vm, item.fresh);
        // 짝 지은 선언 subobject(32.47절 c5-D5 — 엔진 component도 VM Ref 값이 가리킬 수 있다).
        for (const detail::ScriptRegenerationPart& part : item.parts) {
            if (part.fresh.IsNull()) {
                continue;
            }

            static_cast<void>(pairs.TryPushBack(ScriptRegenerationPair{part.old, part.fresh}));
            remap(part.vm, part.fresh);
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

    // 반사 밖 native handle은 처리기가 옮긴다(32.63절 c5d-D3). 쌍이 비어도(묶음을
    // 모두 잃음) 부른다 — 장부 밖 listener가 끝난 객체를 가린다(32.80절 c6c-D5).
    regenerationHandler_->ReplaceHandles(pairs.View());

    if (!pairs.IsEmpty()) {
        Result<void> remapped = Result<void>::Failure(ErrorCode::OutOfMemory);
        if (remapFull) {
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
    // 처리기가 나중이라 한 객체(예: LevelScript)는 둘째 번에 끝낸다(42장 ls3-D4 — 각 번 안은
    // 묶음 순서). 판정은 끝내기 전에 모두 해 둔다(앞 객체의 hook이 판정을 바꾸지 않게).
    for (detail::ScriptRegenerationItem& item : work.items) {
        item.finishLast = !item.fresh.IsNull() && regenerationHandler_->FinishesLast(item.fresh);
    }

    constexpr bool FinishPasses[] = {false, true};
    for (const bool lastPass : FinishPasses) {
        for (detail::ScriptRegenerationItem& item : work.items) {
            if (item.fresh.IsNull() || item.finishLast != lastPass) {
                continue;
            }

            // 끝내기 전에 짝 수를 센다(실패한 Finish가 새 객체와 그 부분을 정리하고 lose가 지운다).
            uint32 parts = 0;
            for (const detail::ScriptRegenerationPart& part : item.parts) {
                parts += part.fresh.IsNull() ? 0 : 1;
            }

            if (auto finished = regenerationHandler_->Finish(item.fresh); !finished) {
                countFields(item, false);
                lose(item, "finishing the new object", finished.Error(), false);
                continue;
            }

            countFields(item, true);
            ++made;
            carried += parts;
        }
    }

    RecordRegenerationOutcome(work);
    regenerationHandler_->Reset();
    work.items.Clear();
    work.ended = false;
    if (report != nullptr) {
        report->regenerated = made;
        report->regenerationLost = lost;
        report->regenerationValues = values;
        report->regeneratedParts = carried;
        report->regenerationDroppedParts = dropped;
        report->regenerationLostParts = lostParts;
        report->regenerationFields = restoredFields.fields;
        report->regenerationFieldsDropped = restoredFields.droppedFields;
        report->regenerationFieldsLost = restoredFields.lostFields;
        return;
    }

    Log::Warning(LogScriptRegenerate,
                 "A refused Sparks reload had already ended the objects to regenerate; {Made} were "
                 "made again with the previous revision and {Lost} were lost ({Dropped} declared "
                 "components dropped, {LostParts} lost)",
                 made, lost, dropped, lostParts);
}

} // namespace rocks
