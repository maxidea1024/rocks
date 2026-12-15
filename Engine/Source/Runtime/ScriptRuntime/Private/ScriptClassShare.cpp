#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include "ScriptClasses.h"

// Sparks 클래스 등록의 되돌림과 떠나기다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.3절 g2-D5,
// 28-EI6-Plan.ko.md 32.22절 b5-D5): 마지막 제공 runtime이면 TypeRegistry에서 풀고(공유 객체가 쥔
// 고아 기록까지), 다른 runtime이 남으면 등록을 쥔 기록(registration)은 공유 객체로 넘기고 나머지
// 기록은 버린다 — 한 모듈의 등록이 공유 R2로 여러 runtime·고아에 나뉠 수 있어 기록마다 본다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptClassLeave{"ScriptRuntime"};

// list에서 id 등록을 쥔 기록을 찾아 out에 둔다(29장 32.22절 b5-D4).
template <typename Record>
bool ShareHolderIn(Array<UniquePtr<Record>>& list, TypeId id,
                   detail::ScriptRegistrationHolder& out) noexcept {
    for (UniquePtr<Record>& record : list) {
        if (record->id == id && record->registration) {
            out.token = &record->token;
            out.registration = &record->registration;
            out.record = record.Get();
            return true;
        }
    }

    return false;
}

// list에서 record를 꺼낸다(없으면 null — 계약 위반).
template <typename Record>
UniquePtr<Record> ShareTakeOrphan(Array<UniquePtr<Record>>& list, const void* record) noexcept {
    for (usize at = 0; at < list.Size(); ++at) {
        if (list[at].Get() == record) {
            UniquePtr<Record> taken = Move(list[at]);
            static_cast<void>(list.TryRemoveAt(at));
            return taken;
        }
    }

    return UniquePtr<Record>();
}

} // namespace

bool ScriptRuntime::FindHolder(TypeId id, detail::ScriptHolderKind kind,
                               detail::ScriptRegistrationHolder& out) noexcept {
    out = detail::ScriptRegistrationHolder{};
    const auto search = [&](ScriptRuntime& runtime) noexcept {
        switch (kind) {
        case detail::ScriptHolderKind::Class:
            return ShareHolderIn(runtime.classes_, id, out);
        case detail::ScriptHolderKind::Struct:
            return ShareHolderIn(runtime.structs_, id, out);
        case detail::ScriptHolderKind::Enum:
            return ShareHolderIn(runtime.enums_, id, out);
        }

        return false;
    };
    if (search(*this)) {
        out.own = true;
        return true;
    }

    for (const ScriptTypeShare::Slot& slot : share_->slots_) {
        if (slot.runtime != nullptr && slot.runtime != this && search(*slot.runtime)) {
            return true;
        }
    }

    for (const UniquePtr<detail::ScriptSharedModule>& module : share_->modules_) {
        bool found = false;
        switch (kind) {
        case detail::ScriptHolderKind::Class:
            found = ShareHolderIn(module->classes, id, out);
            break;
        case detail::ScriptHolderKind::Struct:
            found = ShareHolderIn(module->structs, id, out);
            break;
        case detail::ScriptHolderKind::Enum:
            found = ShareHolderIn(module->enums, id, out);
            break;
        }

        if (found) {
            out.orphanModule = module.Get();
            return true;
        }
    }

    return false;
}

void ScriptRuntime::AdoptHolder(const detail::ScriptRegistrationHolder& holder,
                                detail::ScriptHolderKind kind, uint32 revision) noexcept {
    if (holder.own) {
        return;
    }

    if (holder.orphanModule == nullptr) {
        *holder.registration = false;
        return;
    }

    // 고아 기록은 옛 revision의 함수표 context다 — 그 revision이 회수되면 놓는다. struct의 host
    // 배치는 떠난 runtime의 것이라 이 runtime이 은퇴시키지 않는다(자기 lease는 놓아 회수되게 한다).
    detail::ScriptSharedModule& module = *holder.orphanModule;
    bool taken = false;
    switch (kind) {
    case detail::ScriptHolderKind::Class:
        if (auto record = ShareTakeOrphan(module.classes, holder.record); record) {
            static_cast<void>(retiredClasses_.TryPushBack(
                RetiredClass{Move(record), revision, false})); // 예약했다
            taken = true;
        }

        break;
    case detail::ScriptHolderKind::Struct:
        if (auto record = ShareTakeOrphan(module.structs, holder.record); record) {
            detail::ReleaseScriptStructSelfLeases(*record);
            record->hostLayout = ScriptHost::NoStructLayout;
            RetiredValue retired;
            retired.id = record->id;
            retired.revision = revision;
            retired.structRecord = Move(record);
            static_cast<void>(retiredValues_.TryPushBack(Move(retired))); // 예약했다
            taken = true;
        }

        break;
    case detail::ScriptHolderKind::Enum:
        if (auto record = ShareTakeOrphan(module.enums, holder.record); record) {
            RetiredValue retired;
            retired.id = record->id;
            retired.revision = revision;
            retired.enumRecord = Move(record);
            static_cast<void>(retiredValues_.TryPushBack(Move(retired))); // 예약했다
            taken = true;
        }

        break;
    }

    if (!taken) {
        platform::Fatal("A Sparks orphan registration holder left its shared module");
    }
}

void ScriptRuntime::RollbackEnums(usize first) noexcept {
    TypeRegistry& types = *types_;
    while (enums_.Size() > first) {
        // 방금 등록했고 이 호출의 클래스는 이미 되돌렸다 — 해제 실패는 계약 위반이다. 합류한 기록은
        // 등록을 쥐지 않는다.
        const detail::ScriptEnumRecord& record = *enums_[enums_.Size() - 1];
        if (record.registration) {
            if (auto removed = types.Unregister(record.token); !removed) {
                platform::Fatal("Rollback of a just-registered Sparks enum failed");
            }
        }

        static_cast<void>(enums_.TryRemoveAt(enums_.Size() - 1));
    }
}

void ScriptRuntime::RollbackStructs(usize first) noexcept {
    TypeRegistry& types = *types_;
    while (structs_.Size() > first) {
        detail::ScriptStructRecord& record = *structs_[structs_.Size() - 1];
        // 기본값 그림의 분리 상자와 자기 상자 멤버(XF10c)가 struct lease를 쥔다 — 먼저 놓는다(12절
        // EI2f8e3e2).
        host_.ReleaseStructImages(record.id);
        detail::ReleaseScriptStructSelfLeases(record);
        // 방금 등록했고 이 호출의 클래스는 이미 되돌렸다 — 해제 실패는 계약 위반이다(함수표가
        // 해제될 배치를 가리키게 된다).
        if (record.registration) {
            if (auto removed = types.Unregister(record.token); !removed) {
                platform::Fatal("Rollback of a just-registered Sparks struct failed");
            }
        }

        host_.RetireStructLayout(record.id);
        static_cast<void>(structs_.TryRemoveAt(structs_.Size() - 1));
    }
}

void ScriptRuntime::RollbackClasses(usize first) noexcept {
    TypeRegistry& types = *types_;
    while (classes_.Size() > first) {
        detail::ScriptClassRecord& record = *classes_[classes_.Size() - 1];
        // 방금 등록한 타입이라 객체가 없다(탐침은 회수했다) — 해제가 실패하면 함수표가 해제될
        // 문맥을 가리키게 되므로 계약 위반이다.
        if (record.registration) {
            if (auto removed = types.Unregister(record.token); !removed) {
                platform::Fatal("Rollback of a just-registered Sparks class failed");
            }

            share_->RemoveClass(record.shared);
        }

        shared_[record.shared] = nullptr;
        session_.ReleaseInitialValues(record.initial);
        static_cast<void>(classes_.TryRemoveAt(classes_.Size() - 1));
    }
}

Result<void> ScriptRuntime::UnregisterClasses() noexcept {
    // 회수된 옛 revision 기록(자기 것과 떠난 runtime이 공유 객체에 넘긴 것 — 30장 32.44절 c4c-D5)을
    // 먼저 놓는다: 그것이 쥔 lease가 등록 해제를 막는다(World가 끝나 객체가 회수됐다).
    static_cast<void>(types_->CollectRetired());
    ReleaseRetiredClasses();
    ReleaseRetiredValues();
    // 넣은 모듈의 역순이다(16장 20.3절 g2-D5 — import 순서로 넣었으므로 의존하는 모듈이 먼저).
    while (!registeredModules_.IsEmpty()) {
        if (auto left = LeaveModule(); !left) {
            return left;
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptRuntime::UnregisterOrphans(detail::ScriptSharedModule& module,
                                              uint32 phase) noexcept {
    // 넘길 때 기록의 역순(파생·의존자 먼저)으로 쌓았으므로 앞에서부터 푼다(30장 32.44절 c4c-D6 —
    // 뒤에서 풀면 기반이 파생보다 먼저라 Busy다).
    TypeRegistry& types = *types_;
    if (phase == 0) {
        while (!module.classes.IsEmpty()) {
            const detail::ScriptClassRecord& record = *module.classes[0];
            if (auto removed = types.Unregister(record.token); !removed) {
                return removed;
            }

            share_->RemoveClass(record.shared);
            static_cast<void>(module.classes.TryRemoveAt(0));
        }
    } else if (phase == 1) {
        while (!module.structs.IsEmpty()) {
            detail::ScriptStructRecord& record = *module.structs[0];
            detail::ReleaseScriptStructSelfLeases(record);
            if (auto removed = types.Unregister(record.token); !removed) {
                detail::AcquireScriptStructSelfLeases(types, record);
                Log::Error(LogScriptClassLeave,
                           "Sparks struct {Struct} could not be unregistered ({Error}); something "
                           "still holds it - call UnregisterClasses again after releasing it",
                           record.toolName.View(), ErrorCodeName(removed.Error()));
                return removed;
            }

            static_cast<void>(module.structs.TryRemoveAt(0));
        }
    } else {
        while (!module.enums.IsEmpty()) {
            const detail::ScriptEnumRecord& record = *module.enums[0];
            if (auto removed = types.Unregister(record.token); !removed) {
                Log::Error(LogScriptClassLeave,
                           "Sparks enum {Enum} could not be unregistered ({Error}); something "
                           "still holds it - call UnregisterClasses again after releasing it",
                           record.toolName.View(), ErrorCodeName(removed.Error()));
                return removed;
            }

            static_cast<void>(module.enums.TryRemoveAt(0));
        }
    }

    return Result<void>::Success();
}

Result<void> ScriptRuntime::LeaveModule() noexcept {
    TypeRegistry& types = *types_;
    const usize count = registeredModules_.Size();
    const RegisteredModule range = registeredModules_[count - 1];
    const usize classBegin = count > 1 ? registeredModules_[count - 2].classEnd : 0;
    const usize structBegin = count > 1 ? registeredModules_[count - 2].structEnd : 0;
    const usize enumBegin = count > 1 ? registeredModules_[count - 2].enumEnd : 0;
    detail::ScriptSharedModule* shared = range.shared;
    // 마지막 제공이면 TypeRegistry에서 푼다. 등록이 공유 객체의 고아 기록에도 있을 수 있다(자기
    // 기록을 먼저 버려 그것이 쥔 lease를 놓은 뒤 푼다).
    const bool last = shared == nullptr || shared->providers == 1;
    const bool orphans = last && shared != nullptr;
    // 다른 runtime이 남으면 등록을 쥔 기록을 공유 객체로 넘긴다(함수표 context다).
    usize heldClasses = 0;
    usize heldStructs = 0;
    usize heldEnums = 0;
    for (usize at = classBegin; at < classes_.Size(); ++at) {
        heldClasses += classes_[at]->registration ? 1 : 0;
    }

    for (usize at = structBegin; at < structs_.Size(); ++at) {
        heldStructs += structs_[at]->registration ? 1 : 0;
    }

    for (usize at = enumBegin; at < enums_.Size(); ++at) {
        heldEnums += enums_[at]->registration ? 1 : 0;
    }

    if (!last && (!shared->classes.TryReserve(shared->classes.Size() + heldClasses) ||
                  !shared->structs.TryReserve(shared->structs.Size() + heldStructs) ||
                  !shared->enums.TryReserve(shared->enums.Size() + heldEnums))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    while (classes_.Size() > classBegin) {
        detail::ScriptClassRecord& record = *classes_[classes_.Size() - 1];
        const bool handOff = !last && record.registration;
        if (last && record.registration) {
            if (auto removed = types.Unregister(record.token); !removed) {
                return removed;
            }

            share_->RemoveClass(record.shared);
        }

        shared_[record.shared] = nullptr;
        session_.ReleaseInitialValues(record.initial);
        if (handOff) {
            // 넘긴 기록은 공유 번호로만 dispatch한다 — 이 runtime을 가리키지 않게 한다.
            record.captured = false;
            record.runtime = nullptr;
            for (UniquePtr<detail::ScriptFieldRecord>& field : record.scriptFields) {
                field->runtime = nullptr;
            }

            static_cast<void>(shared->classes.TryPushBack(Move(classes_[classes_.Size() - 1])));
        }

        static_cast<void>(classes_.TryRemoveAt(classes_.Size() - 1));
    }

    if (orphans) {
        if (auto released = UnregisterOrphans(*shared, 0); !released) {
            return released;
        }
    }

    while (structs_.Size() > structBegin) {
        detail::ScriptStructRecord& record = *structs_[structs_.Size() - 1];
        host_.ReleaseStructImages(record.id);
        if (!last && record.registration) {
            // 함수표가 기록의 배치를 쓴다 — 자기 lease는 마지막 해제가 놓는다.
            host_.RetireStructLayout(record.id);
            for (UniquePtr<detail::ScriptFieldRecord>& box : record.boxes) {
                box->runtime = nullptr;
            }

            static_cast<void>(shared->structs.TryPushBack(Move(structs_[structs_.Size() - 1])));
            static_cast<void>(structs_.TryRemoveAt(structs_.Size() - 1));
            continue;
        }

        detail::ReleaseScriptStructSelfLeases(record);
        if (last && record.registration) {
            if (auto removed = types.Unregister(record.token); !removed) {
                // 남는 struct의 자기 상자 변환은 lease를 쓴다 — 되돌린다.
                detail::AcquireScriptStructSelfLeases(types, record);
                Log::Error(LogScriptClassLeave,
                           "Sparks struct {Struct} could not be unregistered ({Error}); something "
                           "still holds it - call UnregisterClasses again after releasing it",
                           record.toolName.View(), ErrorCodeName(removed.Error()));
                return removed;
            }
        }

        host_.RetireStructLayout(record.id);
        static_cast<void>(structs_.TryRemoveAt(structs_.Size() - 1));
    }

    if (orphans) {
        if (auto released = UnregisterOrphans(*shared, 1); !released) {
            return released;
        }
    }

    while (enums_.Size() > enumBegin) {
        const detail::ScriptEnumRecord& record = *enums_[enums_.Size() - 1];
        if (!last && record.registration) {
            static_cast<void>(shared->enums.TryPushBack(Move(enums_[enums_.Size() - 1])));
        } else if (last && record.registration) {
            if (auto removed = types.Unregister(record.token); !removed) {
                Log::Error(LogScriptClassLeave,
                           "Sparks enum {Enum} could not be unregistered ({Error}); something "
                           "still holds it - call UnregisterClasses again after releasing it",
                           record.toolName.View(), ErrorCodeName(removed.Error()));
                return removed;
            }
        }

        static_cast<void>(enums_.TryRemoveAt(enums_.Size() - 1));
    }

    if (orphans) {
        if (auto released = UnregisterOrphans(*shared, 2); !released) {
            return released;
        }
    }

    if (shared != nullptr) {
        if (last) {
            share_->RemoveModule(shared);
        } else {
            --shared->providers;
        }
    }

    static_cast<void>(registeredModules_.TryRemoveAt(count - 1));
    return Result<void>::Success();
}

} // namespace rocks
