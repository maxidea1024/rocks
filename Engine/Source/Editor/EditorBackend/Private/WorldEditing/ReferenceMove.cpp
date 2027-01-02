#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ReferenceMove.h"

#include "../Transactions/TransactionCapture.h"
#include "DuplicateEntityIds.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Object/DetachedPath.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/EntityRemap.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::editor::detail {

ReferenceMove::ReferenceMove(TransactionHistory& history, World& world) noexcept
    : history_(history), world_(world), allocator_(history.GetAllocator()),
      attachParent_(LedgerFieldOf<SceneComponent>("attachParent")), edits_(allocator_),
      receipt_(allocator_) {
}

Result<void> ReferenceMove::Refuse(ReferenceMoveRefusal refusal, ObjectHandle owner) noexcept {
    refusal_ = refusal;
    blocked_ = owner;
    return Result<void>::Failure(ErrorCode::Unsupported);
}

ObjectHandle ReferenceMove::LevelOf(ObjectHandle object) const noexcept {
    // 하위 객체는 World에 레코드가 없으므로 바깥 객체를 따라 올라간다.
    for (ObjectHandle at = object; !at.IsNull();) {
        if (const ObjectHandle actor = world_.GetOwningActor(at); !actor.IsNull()) {
            auto level =
                world_.With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
            return level ? level.Value() : ObjectHandle{};
        }

        if (world_.Objects().Resolve<Level>(world_.Access(), at)) {
            return at;
        }

        auto outer = world_.Objects().GetOuter(world_.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    return ObjectHandle{};
}

bool ReferenceMove::IsReadOnly(ObjectHandle object) const noexcept {
    const ObjectHandle level = LevelOf(object);
    PackageDirtyState state;
    return !level.IsNull() && history_.FindPackageState(level, state) && state.readOnly;
}

bool ReferenceMove::MovesStrong(void* user, const StrongReferenceField& entry) noexcept {
    const auto& self = *static_cast<const ReferenceMove*>(user);
    return !self.ledger_.Contains(entry.field) && RootOf(self.doomed_, entry.owner) == OutsideRoots;
}

bool ReferenceMove::MovesWeak(void* user, ObjectHandle owner, Guid field) noexcept {
    const auto& self = *static_cast<const ReferenceMove*>(user);
    if (field == self.attachParent_ || RootOf(self.doomed_, owner) != OutsideRoots) {
        return false;
    }

    auto type = self.world_.Objects().AcquireType(self.world_.Access(), owner);
    if (!type) {
        return false;
    }

    for (const FieldSchema& each : type.Value().Schema().fields) {
        if (each.id == field) {
            return IsCapturedField(each);
        }
    }

    return false;
}

Result<void> ReferenceMove::CheckStrong(Span<const ObjectHandle> targets) noexcept {
    Array<StrongReferenceField> found(allocator_);
    if (auto collected = CollectStrongReferrers(world_.Objects(), world_.Access(), targets, found);
        !collected) {
        return collected;
    }

    for (const StrongReferenceField& entry : found) {
        if (!MovesStrong(this, entry)) {
            continue;
        }

        if (entry.shape == UndoReferenceShape::None) {
            return Refuse(ReferenceMoveRefusal::FixedReference, entry.owner);
        }

        if (IsReadOnly(entry.owner)) {
            return Refuse(ReferenceMoveRefusal::ReadOnlyLevel, entry.owner);
        }
    }

    return Result<void>::Success();
}

Result<void> ReferenceMove::PrepareEntityIds(const DuplicateEntityIds& ids) noexcept {
    ObjectRegistry& registry = world_.Objects();
    const ObjectAccessContext& access = world_.Access();
    Array<ObjectHandle> objects(allocator_);
    if (auto listed = registry.CollectObjects(access, objects); !listed) {
        return listed;
    }

    // weak를 바꾼 값이 앞에 있다. 같은 필드면 그 상자를 마저 바꾼다.
    const usize weakCount = edits_.Size();
    HashMap<TypeId, bool> holders(allocator_);
    Array<EntityRemap> table(allocator_);
    ObjectHandle tableLevel{};
    for (const ObjectHandle object : objects) {
        if (RootOf(doomed_, object) != OutsideRoots) {
            continue;
        }

        auto type = registry.AcquireType(access, object);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        const bool* known = holders.Find(type.Value().Id());
        const bool holds = known != nullptr ? *known : MayHoldSoftEntityIds(type.Value());
        if (known == nullptr) {
            if (auto added = holders.Insert(type.Value().Id(), holds); !added) {
                return Result<void>::Failure(added.Error());
            }
        }

        if (!holds) {
            continue;
        }

        // Level의 배치 기록은 저장할 때 객체에서 다시 뜬다.
        const ObjectHandle level = LevelOf(object);
        if (level.IsNull() || level == object) {
            continue;
        }

        if (!(level == tableLevel)) {
            if (auto made = ids.MakeTable(level, table); !made) {
                return made;
            }

            tableLevel = level;
        }

        const Span<const FieldSchema> fields = type.Value().Schema().fields;
        for (usize index = 0; index < fields.Size(); ++index) {
            if (!IsCapturedField(fields[index])) {
                continue;
            }

            auto count =
                CountEntityIds(registry, access, object, type.Value(), index, table.View());
            if (!count) {
                return Result<void>::Failure(count.Error());
            }

            if (count.Value() == 0) {
                continue;
            }

            FieldValueEdit* edit = nullptr;
            for (usize weak = 0; weak < weakCount && edit == nullptr; ++weak) {
                if (edits_[weak].owner == object && edits_[weak].field == fields[index].id) {
                    edit = &edits_[weak];
                }
            }

            if (edit == nullptr) {
                FieldValueEdit made;
                made.owner = object;
                made.field = fields[index].id;
                auto box = UniquePtr<DetachedValue>::TryMake(registry.ObjectAllocator(),
                                                             registry.ObjectAllocator());
                if (!box) {
                    return Result<void>::Failure(box.Error());
                }

                made.box = rocks::Move(box.Value());
                auto captured = CaptureUndoValue(registry, access, object, made.field, *made.box);
                if (!captured) {
                    if (captured.Error() == ErrorCode::Unsupported) {
                        return Refuse(ReferenceMoveRefusal::FixedReference, object);
                    }

                    return captured;
                }

                if (auto pushed = edits_.TryPushBack(rocks::Move(made)); !pushed) {
                    return pushed;
                }

                edit = &edits_[edits_.Size() - 1];
            }

            auto changed =
                RemapEntityIds(registry, access, type.Value(), index, *edit->box, table.View());
            if (!changed) {
                return Result<void>::Failure(changed.Error());
            }

            edit->count += static_cast<uint32>(changed.Value());
        }
    }

    return Result<void>::Success();
}

Result<void> ReferenceMove::PrepareValues(Span<const ObjectReplacement> table,
                                          const DuplicateEntityIds& ids) noexcept {
    edits_.Clear();
    bool unsupported = false;
    if (auto collected = CollectWeakEdits(world_.Objects(), world_.Access(), table, &MovesWeak,
                                          this, edits_, unsupported);
        !collected) {
        return collected;
    }

    if (unsupported) {
        return Refuse(ReferenceMoveRefusal::FixedReference, ObjectHandle{});
    }

    if (auto prepared = PrepareEntityIds(ids); !prepared) {
        return prepared;
    }

    for (const FieldValueEdit& edit : edits_) {
        if (IsReadOnly(edit.owner)) {
            return Refuse(ReferenceMoveRefusal::ReadOnlyLevel, edit.owner);
        }
    }

    // SwapRecorded는 owner마다 연속인 목록을 받는다.
    algo::Sort(edits_.View(), [](const FieldValueEdit& left, const FieldValueEdit& right) noexcept {
        return ObjectHandleLess(left.owner, right.owner);
    });
    return Result<void>::Success();
}

Result<void> ReferenceMove::Check(Span<const RootNode> doomed,
                                  const DuplicateEntityIds& ids) noexcept {
    refusal_ = ReferenceMoveRefusal::None;
    blocked_ = ObjectHandle{};
    doomed_ = doomed;
    Array<ObjectHandle> targets(allocator_);
    Array<ObjectReplacement> same(allocator_);
    Result<void> checked = targets.TryReserve(doomed.Size());
    if (checked) {
        checked = same.TryReserve(doomed.Size());
    }

    if (checked) {
        for (const RootNode& node : doomed) {
            (void)targets.TryPushBack(node.handle); // 예약했다
            (void)same.TryPushBack(ObjectReplacement{node.handle, node.handle});
        }

        checked = CheckStrong(targets.View());
    }

    if (checked) {
        checked = PrepareValues(same.View(), ids);
    }

    edits_.Clear();
    doomed_ = {};
    return checked;
}

Result<void> ReferenceMove::Move(Span<const RootNode> doomed, Span<const ObjectReplacement> pairs,
                                 const DuplicateEntityIds& ids) noexcept {
    if (valuesMoved_ || receipt_.Count() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ObjectReplacement> table(allocator_);
    Array<ObjectHandle> targets(allocator_);
    if (!table.TryAppend(pairs) || !targets.TryReserve(pairs.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    algo::Sort(table.View(),
               [](const ObjectReplacement& left, const ObjectReplacement& right) noexcept {
                   return ObjectHandleLess(left.from, right.from);
               });
    for (usize index = 0; index < table.Size(); ++index) {
        if (RootOf(doomed, table[index].from) == OutsideRoots ||
            (index > 0 && table[index - 1].from == table[index].from)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)targets.TryPushBack(table[index].from); // 예약했다
    }

    refusal_ = ReferenceMoveRefusal::None;
    blocked_ = ObjectHandle{};
    doomed_ = doomed;
    // 쓸 것을 모두 준비한 뒤에 쓴다.
    Result<void> moved = CheckStrong(targets.View());
    if (moved) {
        moved = PrepareValues(table.View(), ids);
    }

    if (moved && !targets.IsEmpty()) {
        auto cut = history_.CutStrongReferences(targets.View(), &MovesStrong, nullptr, this,
                                                &receipt_, table.View());
        moved = cut ? Result<void>::Success() : Result<void>::Failure(cut.Error());
    }

    doomed_ = {};
    if (!moved) {
        edits_.Clear();
        return moved;
    }

    if (auto written = history_.SwapRecorded(edits_.View()); !written) {
        edits_.Clear();
        (void)Revert();
        return written;
    }

    valuesMoved_ = true;
    return Result<void>::Success();
}

Result<void> ReferenceMove::Revert() noexcept {
    Result<void> reverted = Result<void>::Success();
    if (valuesMoved_) {
        reverted = history_.SwapRecorded(edits_.View());
        valuesMoved_ = false;
        edits_.Clear();
    }

    if (receipt_.Count() != 0) {
        if (auto restored = history_.RevertCut(receipt_); !restored) {
            Log::Error(LogEditorBackend,
                       "Moved references could not be restored ({Error}); they stay moved and "
                       "recorded in the transaction",
                       ErrorCodeName(restored.Error()));
            return restored;
        }
    }

    return reverted;
}

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
