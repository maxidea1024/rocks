#include <ScriptRuntime/ScriptRuntime.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include "ScriptClasses.h"

// R2 제자리 migration의 값 타입 쪽이다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.15절
// b4b-D3–D6 — EI6b4b2): 등록 서명이 바뀐 모듈의 Sparks enum·struct 선언 중 바뀐·새 것과 그것을
// 담는 struct를 TypeRegistry revision(새 선언은 등록)으로 준비하고, 적용 뒤 지금 기록을 바꾸고
// 없어진 선언을 지운다. 옛 기록은 그 revision이 회수될 때 놓는다.
namespace rocks {

namespace {

constexpr LogCategory LogScriptReloadValues{"ScriptRuntime"};

Guid ValuesGuidOf(const sparks::BytecodeStableId& id) noexcept {
    return Guid{id.high, id.low};
}

bool ValuesDeclared(const sparks::BytecodeType& type) noexcept {
    return (type.flags & sparks::BytecodeTypeDeclared) != 0 && !type.id.IsZero() &&
           (type.kind == sparks::BytecodeTypeKind::Struct ||
            type.kind == sparks::BytecodeTypeKind::Enum);
}

// module에서 id를 선언한 TYPE 항목이다(없으면 null).
const sparks::BytecodeType* ValuesFind(const sparks::BytecodeModule& module, Guid id) noexcept {
    for (const sparks::BytecodeType& type : module.types) {
        if (ValuesDeclared(type) && ValuesGuidOf(type.id) == id) {
            return &type;
        }
    }

    return nullptr;
}

} // namespace

Result<void> ScriptRuntime::StageValueTypes(Span<const uint8> r2,
                                            Span<sparks::VmLinkedModule* const> linkedFor,
                                            detail::ScriptValueRevision& revision,
                                            StringBuilderBase& reason) noexcept {
    using Out = Result<void>;
    const usize count = modules_.Size();
    const auto removedId = [&](const detail::ScriptValueRevision::Removed& entry) noexcept {
        return entry.isEnum ? enums_[entry.slot]->id : structs_[entry.slot]->id;
    };
    const auto revised = [&](const ValueType& value) noexcept {
        if (value.kind != ValueKind::Struct && value.kind != ValueKind::Enum) {
            return false;
        }

        if (revision.Has(value.type)) {
            return true;
        }

        for (const detail::ScriptValueRevision::Removed& entry : revision.removed) {
            if (removedId(entry) == value.type) {
                return true;
            }
        }

        return false;
    };
    // id 기록이 있는 모듈 번호다(registeredModules_의 끝 자리 범위).
    const auto moduleOf = [&](usize slot, bool isEnum) noexcept {
        usize module = 0;
        while (module + 1 < count && (isEnum ? registeredModules_[module].enumEnd
                                             : registeredModules_[module].structEnd) <= slot) {
            ++module;
        }

        return module;
    };

    // 바뀐·새 선언(b4b-D3 1): R2 모듈에서 선언 서명이 다르거나 지금 bytecode에 없는 것이다. 지금
    // 선언 중 새 bytecode에 없는 것은 지운다(기록이 있을 때만 — 건너뛴 선언은 기록이 없다).
    Array<uint8> before(*allocator_);
    Array<uint8> after(*allocator_);
    for (usize at = 0; at < count; ++at) {
        if (r2[at] == 0) {
            continue;
        }

        const sparks::BytecodeModule& now = modules_[at]->Module();
        const sparks::BytecodeModule& next = linkedFor[at]->Module();
        for (const sparks::BytecodeType& type : next.types) {
            if (!ValuesDeclared(type)) {
                continue;
            }

            const sparks::BytecodeType* prior = ValuesFind(now, ValuesGuidOf(type.id));
            bool changed = prior == nullptr;
            if (!changed) {
                before.Clear();
                after.Clear();
                if (!detail::AppendDeclaredTypeSignature(before, now, *prior) ||
                    !detail::AppendDeclaredTypeSignature(after, next, type)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }

                changed = before.Size() != after.Size() ||
                          !platform::MemoryEquals(before.Data(), after.Data(), before.Size());
            }

            if (changed && !revision.targets.TryPushBack(ValuesGuidOf(type.id))) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const sparks::BytecodeType& type : now.types) {
            if (!ValuesDeclared(type) || ValuesFind(next, ValuesGuidOf(type.id)) != nullptr) {
                continue;
            }

            const Guid id = ValuesGuidOf(type.id);
            const bool isEnum = type.kind == sparks::BytecodeTypeKind::Enum;
            const usize size = isEnum ? enums_.Size() : structs_.Size();
            for (usize slot = 0; slot < size; ++slot) {
                if ((isEnum ? enums_[slot]->id : structs_[slot]->id) != id) {
                    continue;
                }

                // lead는 해제할 등록의 보유 기록을 쥔다(32.22절 b5-D4 — 합류는 lead가 해제한다).
                detail::ScriptValueRevision::Removed entry;
                entry.slot = slot;
                entry.isEnum = isEnum;
                entry.joined = revision.Joins(at);
                if (!entry.joined && !FindHolder(id,
                                                 isEnum ? detail::ScriptHolderKind::Enum
                                                        : detail::ScriptHolderKind::Struct,
                                                 entry.holder)) {
                    reason.AppendFormat("Sparks {} '{}': no runtime holds its type registration",
                                        isEnum ? "enum" : "struct",
                                        isEnum ? enums_[slot]->toolName.View()
                                               : structs_[slot]->toolName.View());
                    return Out::Failure(ErrorCode::InvalidArgument);
                }

                if (!revision.removed.TryPushBack(entry)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    // 지울 모듈(32.26절 b6-D3)의 선언 enum·struct는 모두 없어진다 — 담는 쪽이 먼저 풀리게 struct를
    // 등록 역순으로, 다음 enum을 역순으로 둔다(lead가 해제한다 — 32.22절 b5-D3).
    for (usize at = 0; at < count; ++at) {
        if (!revision.Drops(at)) {
            continue;
        }

        for (uint32 pass = 0; pass < 2; ++pass) {
            const bool isEnum = pass == 1;
            const usize begin = at == 0  ? 0
                                : isEnum ? registeredModules_[at - 1].enumEnd
                                         : registeredModules_[at - 1].structEnd;
            const usize end =
                isEnum ? registeredModules_[at].enumEnd : registeredModules_[at].structEnd;
            for (usize slot = end; slot > begin; --slot) {
                detail::ScriptValueRevision::Removed entry;
                entry.slot = slot - 1;
                entry.isEnum = isEnum;
                entry.joined = revision.Joins(at);
                const TypeId id = isEnum ? enums_[entry.slot]->id : structs_[entry.slot]->id;
                if (!entry.joined && !FindHolder(id,
                                                 isEnum ? detail::ScriptHolderKind::Enum
                                                        : detail::ScriptHolderKind::Struct,
                                                 entry.holder)) {
                    reason.AppendFormat("Sparks {} '{}': no runtime holds its type registration",
                                        isEnum ? "enum" : "struct",
                                        isEnum ? enums_[entry.slot]->toolName.View()
                                               : structs_[entry.slot]->toolName.View());
                    return Out::Failure(ErrorCode::InvalidArgument);
                }

                if (!revision.removed.TryPushBack(entry)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    // 담는 struct(b4b-D3 2): 바뀐·없어진 값 타입을 멤버 값·원소·키로 담는 struct도 새 revision이다
    // (그 값 연산·배치가 멤버 타입 revision을 쥔다) — 고정점까지. 없어지는 struct는 빼고 본다.
    const auto removedStruct = [&](TypeId id) noexcept {
        for (const detail::ScriptValueRevision::Removed& entry : revision.removed) {
            if (!entry.isEnum && structs_[entry.slot]->id == id) {
                return true;
            }
        }

        return false;
    };
    bool grew = true;
    while (grew) {
        grew = false;
        for (const UniquePtr<detail::ScriptStructRecord>& record : structs_) {
            if (revision.Has(record->id) || removedStruct(record->id)) {
                continue;
            }

            bool uses = false;
            for (const FieldSchema& field : record->fields) {
                uses = uses || revised(field.value) || revised(field.element) || revised(field.key);
            }

            if (uses) {
                if (!revision.targets.TryPushBack(record->id)) {
                    return Out::Failure(ErrorCode::OutOfMemory);
                }

                grew = true;
            }
        }
    }

    if (revision.targets.IsEmpty() && revision.removed.IsEmpty()) {
        return Out::Success();
    }

    // 준비할 모듈(b4b-D3 3): 선언이 있는 모듈은 다시 빌드됐어야 하고 등록을 혼자 써야 한다.
    Array<uint8> staging(*allocator_);
    if (!staging.TryResize(count)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (usize at = 0; at < count; ++at) {
        staging[at] = 0;
        if (r2[at] == 0) {
            continue;
        }

        for (const sparks::BytecodeType& type : linkedFor[at]->Module().types) {
            if (ValuesDeclared(type) && revision.Has(ValuesGuidOf(type.id))) {
                staging[at] = 1;
            }
        }
    }

    for (usize slot = 0; slot < structs_.Size(); ++slot) {
        const detail::ScriptStructRecord& record = *structs_[slot];
        if (!revision.Has(record.id)) {
            continue;
        }

        const usize module = moduleOf(slot, false);
        if (linkedFor[module] == nullptr) {
            reason.AppendFormat("Sparks struct '{}' holds a changed Sparks type but its module was "
                                "not rebuilt",
                                record.toolName.View());
            return Out::Failure(ErrorCode::Unsupported);
        }

        staging[module] = 1;
    }

    // 함께 쓰는 등록은 공유 요청만 바꾼다(32.22절 b5-D1 — 모든 runtime을 한꺼번에).
    for (usize at = 0; at < count && revision.chain == nullptr; ++at) {
        const RegisteredModule& entry = registeredModules_[at];
        if (staging[at] != 0 && entry.shared != nullptr &&
            (entry.shared->providers > 1 || entry.shared->HasOrphans())) {
            reason.AppendFormat("'{}' is loaded by another runtime on the shared type registry; "
                                "reload every runtime with ScriptTypeShare::ReloadModules",
                                entry.shared->path.View());
            return Out::Failure(ErrorCode::Unsupported);
        }
    }

    // revision 모드 등록(b4b-D3 4): 모듈 순(멤버 타입 모듈이 먼저)으로 enum 다음 struct다.
    valueRevision_ = &revision;
    for (usize at = 0; at < count; ++at) {
        if (staging[at] == 0) {
            continue;
        }

        revision.module = at;
        if (auto staged = detail::StageScriptValueTypes(*this, *linkedFor[at], reason); !staged) {
            valueRevision_ = nullptr;
            UndoValueTypes(revision);
            return staged;
        }
    }

    valueRevision_ = nullptr;
    return Out::Success();
}

void ScriptRuntime::UndoValueTypes(detail::ScriptValueRevision& revision) noexcept {
    // 등록 역순(b4b-D6): 담는 struct가 먼저 풀려 멤버 revision의 lease·의존이 남지 않는다. 기록은
    // 되돌린 곧바로 놓는다(그 lease가 다음 멤버 되돌리기를 막지 않게).
    for (usize at = revision.values.Size(); at > 0; --at) {
        detail::ScriptStagedValue& staged = revision.values[at - 1];
        const bool isEnum = staged.enumRecord.Get() != nullptr;
        const TypeId id = isEnum ? staged.enumRecord->id : staged.structRecord->id;
        const StringView name =
            isEnum ? staged.enumRecord->toolName.View() : staged.structRecord->toolName.View();
        if (!isEnum) {
            detail::ReleaseScriptStructSelfLeases(*staged.structRecord);
            host_.RestoreStructLayout(id, staged.superseded);
        }

        if (staged.joined) {
            // 합류(32.22절 b5-D3): TypeRegistry는 lead가 되돌린다(이 runtime이 먼저 풀려 lease가
            // 남지 않는다).
        } else if (staged.slot == detail::ScriptStagedValue::NoSlot) {
            if (auto removed = types_->Unregister(staged.token); !removed) {
                Log::Error(LogScriptReloadValues,
                           "Sparks type {Type}: rollback of its reload registration failed "
                           "({Error})",
                           name, ErrorCodeName(removed.Error()));
                platform::Fatal("Rollback of a Sparks value type added by a reload failed");
            }
        } else {
            auto back = types_->RevertRevision(staged.token, staged.previousLease);
            if (!back) {
                Log::Error(LogScriptReloadValues,
                           "Sparks type {Type}: rollback of its type revision failed ({Error})",
                           name, ErrorCodeName(back.Error()));
                platform::Fatal("Rollback of a Sparks value type revision failed");
            }

            *staged.holder.token = back.Value();
        }

        staged.previousLease = TypeLease{};
        staged.enumRecord.Reset();
        staged.structRecord.Reset();
    }

    revision.values.Clear();
}

bool ScriptRuntime::ReserveValueTypes(const detail::ScriptValueRevision& revision) noexcept {
    usize enums = 0;
    usize structs = 0;
    usize orphans = 0; // retired로 옮길 고아 보유 기록(32.22절 b5-D4)
    for (const detail::ScriptStagedValue& staged : revision.values) {
        enums += staged.enumRecord.Get() != nullptr ? 1 : 0;
        structs += staged.structRecord.Get() != nullptr ? 1 : 0;
        orphans += staged.holder.orphanModule != nullptr ? 1 : 0;
    }

    for (const detail::ScriptValueRevision::Removed& entry : revision.removed) {
        orphans += entry.holder.orphanModule != nullptr ? 1 : 0;
    }

    return enums_.TryReserve(enums_.Size() + enums) &&
           structs_.TryReserve(structs_.Size() + structs) &&
           retiredValues_.TryReserve(retiredValues_.Size() + revision.values.Size() +
                                     revision.removed.Size() + orphans);
}

void ScriptRuntime::CommitValueTypes(detail::ScriptValueRevision& revision) noexcept {
    // 바뀐 선언(b4b-D4 1): 옛 기록을 retired로 옮긴다(자기 lease·기본 이미지를 놓아 옛 revision이
    // 회수될 수 있게 — 배치는 기록을 놓을 때 은퇴한다). 자리는 비워 두고 아래에서 줄인다. 합류는 옛
    // revision 번호를 lead가 남긴 사슬에서 읽고, lead는 등록 보유 기록을 넘겨받는다(32.22절 b5-D4).
    for (detail::ScriptStagedValue& staged : revision.values) {
        if (staged.slot == detail::ScriptStagedValue::NoSlot) {
            continue;
        }

        const bool isEnum = staged.enumRecord.Get() != nullptr;
        RetiredValue retired;
        if (staged.joined) {
            const TypeId id = isEnum ? enums_[staged.slot]->id : structs_[staged.slot]->id;
            if (revision.chain == nullptr || !revision.chain->PreviousOf(id, retired.revision)) {
                platform::Fatal("A joined Sparks value type has no revision from its lead runtime");
            }
        } else {
            retired.revision = staged.previousLease.Revision();
            AdoptHolder(staged.holder,
                        isEnum ? detail::ScriptHolderKind::Enum : detail::ScriptHolderKind::Struct,
                        retired.revision);
        }

        if (isEnum) {
            retired.id = enums_[staged.slot]->id;
            retired.enumRecord = Move(enums_[staged.slot]);
        } else {
            detail::ScriptStructRecord& old = *structs_[staged.slot];
            detail::ReleaseScriptStructSelfLeases(old);
            if (old.hostLayout != ScriptHost::NoStructLayout) {
                host_.ReleaseStructImagesAt(old.hostLayout);
            }

            retired.id = old.id;
            retired.structRecord = Move(structs_[staged.slot]);
        }

        staged.previousLease = TypeLease{};
        static_cast<void>(retiredValues_.TryPushBack(Move(retired))); // 예약했다
    }

    // 없어진 선언(b4b-D4 2): 해제한다. Busy(옛 revision이 아직 쥔다)는 원인을 남기고 프레임 끝에
    // 다시 해제한다.
    for (const detail::ScriptValueRevision::Removed& entry : revision.removed) {
        RetiredValue retired;
        TypeRegistrationToken token{};
        StringView name;
        if (entry.isEnum) {
            retired.id = enums_[entry.slot]->id;
            token = enums_[entry.slot]->token;
            name = enums_[entry.slot]->toolName.View();
        } else {
            detail::ScriptStructRecord& old = *structs_[entry.slot];
            detail::ReleaseScriptStructSelfLeases(old);
            if (old.hostLayout != ScriptHost::NoStructLayout) {
                host_.ReleaseStructImagesAt(old.hostLayout);
            }

            retired.id = old.id;
            token = old.token;
            name = old.toolName.View();
        }

        if (auto lease = types_->AcquireValueType(retired.id,
                                                  entry.isEnum ? TypeKind::Enum : TypeKind::Struct);
            lease) {
            retired.revision = lease.Value().Revision();
        }

        // 합류는 해제하지 않는다(lead가 바깥에서 나중에 해제한다 — 32.22절 b5-D3). lead는 보유
        // 기록의 token을 자기 retired 기록에 두고 그 기록을 넘겨받는다(b5-D4). 해제는 끝 정리가
        // 한다 (32.26절 — 그것을 쓰는 옛 클래스 기록·revision이 먼저 풀린다, 남으면 원인 로그와
        // 프레임 끝 재시도).
        if (!entry.joined) {
            token = *entry.holder.token;
            retired.unregister = true;
            AdoptHolder(entry.holder,
                        entry.isEnum ? detail::ScriptHolderKind::Enum
                                     : detail::ScriptHolderKind::Struct,
                        retired.revision);
            if (entry.isEnum) {
                enums_[entry.slot]->token = token;
            } else {
                structs_[entry.slot]->token = token;
            }
        }

        if (entry.isEnum) {
            retired.enumRecord = Move(enums_[entry.slot]);
        } else {
            retired.structRecord = Move(structs_[entry.slot]);
        }

        static_cast<void>(retiredValues_.TryPushBack(Move(retired))); // 예약했다
    }

    // 빈 자리를 줄인다(모듈 끝 자리도 당긴다).
    for (usize at = structs_.Size(); at > 0; --at) {
        if (structs_[at - 1].Get() != nullptr) {
            continue;
        }

        static_cast<void>(structs_.TryRemoveAt(at - 1));
        for (RegisteredModule& entry : registeredModules_) {
            if (entry.structEnd >= at) {
                --entry.structEnd;
            }
        }
    }

    for (usize at = enums_.Size(); at > 0; --at) {
        if (enums_[at - 1].Get() != nullptr) {
            continue;
        }

        static_cast<void>(enums_.TryRemoveAt(at - 1));
        for (RegisteredModule& entry : registeredModules_) {
            if (entry.enumEnd >= at) {
                --entry.enumEnd;
            }
        }
    }

    // 새 기록(b4b-D4 3): 모듈 범위 끝에 등록 순으로 넣는다(멤버 타입이 앞 — 모듈을 떠날 때 역순으로
    // 해제한다). 바뀌지 않은 선언은 바뀐 타입을 담지 않으므로 앞에 남아도 된다.
    for (detail::ScriptStagedValue& staged : revision.values) {
        const usize module = staged.module;
        if (staged.enumRecord.Get() != nullptr) {
            const usize position = registeredModules_[module].enumEnd;
            static_cast<void>(enums_.TryInsert(Move(staged.enumRecord), position)); // 예약했다
            for (usize later = module; later < registeredModules_.Size(); ++later) {
                ++registeredModules_[later].enumEnd;
            }

            continue;
        }

        const usize position = registeredModules_[module].structEnd;
        static_cast<void>(structs_.TryInsert(Move(staged.structRecord), position)); // 예약했다
        for (usize later = module; later < registeredModules_.Size(); ++later) {
            ++registeredModules_[later].structEnd;
        }
    }

    revision.values.Clear();
}

void ScriptRuntime::ReleaseRetiredValues() noexcept {
    // 옛 struct 기록을 놓으면 그 멤버 lease가 돌아가 멤버 revision도 회수될 수 있다 — 놓은 것이
    // 없을 때까지 회수와 놓기를 되풀이한다(b4b-D5).
    bool released = true;
    while (released && !retiredValues_.IsEmpty()) {
        released = false;
        static_cast<void>(types_->CollectRetired());
        for (usize at = retiredValues_.Size(); at > 0; --at) {
            RetiredValue& retired = retiredValues_[at - 1];
            if (retired.unregister) {
                const TypeRegistrationToken token = retired.enumRecord.Get() != nullptr
                                                        ? retired.enumRecord->token
                                                        : retired.structRecord->token;
                if (!types_->Unregister(token)) {
                    continue;
                }

                // 해제가 담긴 타입의 해제를 풀 수 있다 — 한 번 더 돈다.
                retired.unregister = false;
                released = true;
            }

            if (types_->HasRevision(retired.id, retired.revision)) {
                continue;
            }

            if (retired.structRecord.Get() != nullptr &&
                retired.structRecord->hostLayout != ScriptHost::NoStructLayout) {
                host_.ReleaseStructImagesAt(retired.structRecord->hostLayout);
                host_.RetireStructLayoutAt(retired.structRecord->hostLayout);
            }

            static_cast<void>(retiredValues_.TryRemoveAt(at - 1));
            released = true;
        }
    }
}

void ScriptRuntime::LogHeldRetiredValues() const noexcept {
    for (const RetiredValue& retired : retiredValues_) {
        if (!retired.unregister) {
            continue;
        }

        Log::Error(LogScriptReloadValues,
                   "Sparks type {Type} was removed by a reload but the type registry still holds "
                   "it after the reload settled; it is unregistered at a later frame end",
                   retired.enumRecord.Get() != nullptr ? retired.enumRecord->toolName.View()
                                                       : retired.structRecord->toolName.View());
    }
}

bool ScriptRuntime::UsesRevisedValueTypes(
    const detail::ScriptClassRecord& record,
    const detail::ScriptValueRevision& revision) const noexcept {
    const auto revised = [&](const ValueType& value) noexcept {
        if (value.kind != ValueKind::Struct && value.kind != ValueKind::Enum) {
            return false;
        }

        if (revision.Has(value.type)) {
            return true;
        }

        for (const detail::ScriptValueRevision::Removed& entry : revision.removed) {
            if ((entry.isEnum ? enums_[entry.slot]->id : structs_[entry.slot]->id) == value.type) {
                return true;
            }
        }

        return false;
    };
    for (const FieldSchema& field : record.fields) {
        if (revised(field.value) || revised(field.element) || revised(field.key)) {
            return true;
        }
    }

    for (const UniquePtr<detail::ScriptEventRecord>& event : record.events) {
        for (const ParameterSchema& parameter : event->parameters) {
            if (revised(parameter.value) || revised(parameter.element) || revised(parameter.key)) {
                return true;
            }
        }
    }

    return false;
}

} // namespace rocks
