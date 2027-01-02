#include "DeleteRecorded.h"

#include "ChildActorEdits.h"
#include "PlacedPrefabRecord.h"
#include "ReservedRecord.h"
#include "RootNodes.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Meta/TypeSchema.h>
#include <Object/TypeLease.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// World 장부 간선 필드 수다(Level actors·spawnedActors·levelScript, Actor
// components·rootComponent).
constexpr usize LedgerFieldCount = 5;

// 삭제 거르기 문맥이다(CutStrongReferences의 user).
struct DeleteContext {
    Span<const RootNode> nodes{};
    usize roots = 0;
    Guid ledger[LedgerFieldCount] = {};
};

// T의 필드 ID다(실효 이름 — ROCKS_PROPERTY(Name="…") 또는 멤버 이름으로 찾는다). 장부 필드가
// 없어지면 거르기가 조용히 빠지므로 계약 위반이다.
template <class T>
Guid FieldIdOf(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == StringView(name)) {
            return field.id;
        }
    }

    platform::Fatal("A world ledger field of the structural edit filter is missing");
}

// 항목 거르기다(참이면 끊는다): World 장부 간선은 구조 기록의 위치가 맡으므로 빼고, 루트가 하나면
// 부분 트리 안 owner의 참조는 모두 같은 루트 안이라 뺀다(스냅샷이 담는다). 루트가 여럿이면 안쪽
// owner의 항목도 남겨 간선 거르기가 루트 사이만 끊는다 — 그 owner의 기록할 수 없는 모양(None)은
// 어느 루트를 가리키는지 알 수 없어 남아 Unsupported가 된다.
bool CutsField(void* user, const StrongReferenceField& entry) noexcept {
    const auto& context = *static_cast<const DeleteContext*>(user);
    for (const Guid& ledger : context.ledger) {
        if (entry.field == ledger) {
            return false;
        }
    }

    return !(context.roots == 1 && RootOf(context.nodes, entry.owner) != OutsideRoots);
}

// 간선 거르기다: owner와 대상이 같은 삭제 루트 안이면 남긴다(바깥 owner·다른 루트 사이는 끊는다).
bool CutsEdge(void* user, ObjectHandle owner, ObjectHandle target) noexcept {
    const auto& context = *static_cast<const DeleteContext*>(user);
    return RootOf(context.nodes, owner) != RootOf(context.nodes, target);
}

// Actor 삭제의 떼기다(UE UWorld::DestroyActor — KeepWorld, 17.11절 c3): 삭제 노드가 같은 루트 밖
// 부모(바깥 또는 다른 삭제 루트)에 붙어 있으면 떼고, 삭제 집합 밖 자식을 뗀다. 지우는
// ChildActorComponent가 만든 자식 Actor는 떼지 않는다. 컴포넌트와 함께 없어지고 undo가 컴포넌트를
// 되살리면 새로 만들어진다.
Result<void> DetachForActorDelete(World& world, const DeleteContext& context,
                                  AttachRecord& attachments, Allocator& allocator) noexcept {
    Array<ObjectHandle> children(allocator);
    for (const RootNode& node : context.nodes) {
        if (auto moved = MoveGuestsToMount(world, node.handle, allocator); !moved) {
            return moved;
        }

        auto parent = ReadHierarchy(world, node.handle, children);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

        if (!parent.Value().IsNull() && RootOf(context.nodes, parent.Value()) != node.root) {
            if (auto detached = attachments.Detach(node.handle, AttachmentRule::KeepWorld);
                !detached) {
                return Result<void>::Failure(detached.Error());
            }
        }

        for (const ObjectHandle child : children) {
            if (RootOf(context.nodes, child) != OutsideRoots ||
                RootOf(context.nodes, ChildMountOf(world, child)) != OutsideRoots) {
                continue;
            }

            if (auto detached = attachments.Detach(child, AttachmentRule::KeepWorld); !detached) {
                return Result<void>::Failure(detached.Error());
            }
        }
    }

    return Result<void>::Success();
}

// component 타입이 편집 전용인지다(UE IsEditorOnly — 승격에서 뒤로 미룬다).
bool IsEditorOnlyType(World& world, ObjectHandle component) noexcept {
    auto flagged = world.With<Object>(component, [](Object& value) noexcept {
        const TypeLease type = value.GetType();
        return HasFlag(type.Schema().flags, TypeFlags::EditorOnly);
    });
    return flagged && flagged.Value();
}

} // namespace

Result<ObjectHandle> ReadHierarchy(World& world, ObjectHandle node,
                                   Array<ObjectHandle>& children) noexcept {
    children.Clear();
    return world.With<SceneComponent>(node, [&children](SceneComponent& scene) noexcept {
        if (auto copied = children.TryAppend(scene.Children()); !copied) {
            return Result<ObjectHandle>::Failure(copied.Error());
        }

        return Result<ObjectHandle>::Success(scene.Parent());
    });
}

Result<void> PromoteForComponentDelete(World& world, Span<const ObjectHandle> components,
                                       AttachRecord& attachments, Allocator& allocator) noexcept {
    Array<ObjectHandle> children(allocator);
    for (const ObjectHandle component : components) {
        if (auto moved = MoveGuestsToMount(world, component, allocator); !moved) {
            return moved;
        }

        auto parent = ReadHierarchy(world, component, children);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

        // 이 컴포넌트가 만든 자식 Actor는 함께 없어진다. 승격하면 나머지가 거기에 붙는다.
        usize kept = 0;
        for (const ObjectHandle child : children) {
            if (ChildMountOf(world, child) != component) {
                children[kept++] = child;
            }
        }

        // 줄이기라 실패하지 않는다.
        (void)children.TryResize(kept);
        if (parent.Value().IsNull()) {
            for (const ObjectHandle child : children) {
                if (auto detached = attachments.Detach(child, AttachmentRule::KeepWorld);
                    !detached) {
                    return Result<void>::Failure(detached.Error());
                }
            }

            continue;
        }

        // 부모 목록 안 자리다(승격한 자식을 여기에 넣는다 — UE AttachChildren.Insert). 목록에
        // 자신이 없으면 World 계층이 어긋났다 — 끝에 붙이지 않고 InvalidArgument다.
        auto slot =
            world.With<SceneComponent>(parent.Value(), [component](SceneComponent& scene) noexcept {
                const Span<const ObjectHandle> siblings = scene.Children();
                for (usize index = 0; index < siblings.Size(); ++index) {
                    if (siblings[index] == component) {
                        return Result<usize>::Success(index);
                    }
                }

                return Result<usize>::Failure(ErrorCode::InvalidArgument);
            });
        if (!slot) {
            Log::Error(LogEditorBackend,
                       "Scene component #{Slot} is missing from the children of its parent "
                       "({Error}); it is not deleted",
                       component.slot, ErrorCodeName(slot.Error()));
            return Result<void>::Failure(slot.Error());
        }

        if (auto detached = attachments.Detach(component, AttachmentRule::KeepWorld); !detached) {
            return Result<void>::Failure(detached.Error());
        }

        if (children.IsEmpty()) {
            continue;
        }

        ObjectHandle promoted = children[0];
        for (const ObjectHandle child : children) {
            if (!IsEditorOnlyType(world, child)) {
                promoted = child;
                break;
            }
        }

        if (auto moved =
                attachments.Attach(promoted, parent.Value(), AttachmentRules::KeepWorldTransform(),
                                   StringView(), slot.Value());
            !moved) {
            return Result<void>::Failure(moved.Error());
        }

        for (const ObjectHandle child : children) {
            if (child == promoted) {
                continue;
            }

            if (auto attached = attachments.Attach(
                    child, promoted, AttachmentRules::KeepWorldTransform(), StringView());
                !attached) {
                return Result<void>::Failure(attached.Error());
            }
        }
    }

    return Result<void>::Success();
}

namespace {

// 삭제 한 번이 하는 일이다. 보통 Actor의 기록과 인스턴스의 기록을 함께 쥐고, 기록하지 못하면 둘 다
// 되돌린다.
class RecordedDelete {
public:
    RecordedDelete(TransactionHistory& history, World& world, SubtreeRecord::Roots kind) noexcept
        : history_(history), world_(world), kind_(kind), allocator_(history.GetAllocator()),
          nodes_(allocator_), doomed_(allocator_), receipt_(allocator_), rootSlot_(history),
          instanceSlot_(history) {
    }

    RecordedDelete(const RecordedDelete&) = delete;
    RecordedDelete& operator=(const RecordedDelete&) = delete;

    Result<void> Run(Span<const ObjectHandle> roots,
                     Span<const PlacedPrefabTarget> instances) noexcept;

private:
    // 삭제 집합(노드 → 루트 번호)을 만든다. 한 인스턴스의 모든 루트는 번호가 같다. 다르면 인스턴스
    // 안의 참조까지 끊는다.
    Result<void> Collect(Span<const ObjectHandle> roots,
                         Span<const PlacedPrefabTarget> instances) noexcept;
    Result<void> NumberNodes(usize start, usize root) noexcept;
    // 기록 자리를 잡고 기록을 만든다.
    Result<void> MakeRecords(Span<const ObjectHandle> roots,
                             Span<const PlacedPrefabTarget> instances) noexcept;
    Result<void> DetachNeighbors(Span<const ObjectHandle> roots) noexcept;
    // 부착과 끊은 참조를 되돌리고 error를 돌려준다. 지운 것이 없을 때 부른다.
    Result<void> Fail(ErrorCode error) noexcept;
    // 지운 것을 모두 되살린 뒤 Fail이다. 아직 아무것도 기록하지 않았을 때 부른다.
    Result<void> RollBack(ErrorCode error) noexcept;
    Result<void> RecordSteps() noexcept;
    // 보통 Actor는 기록했고 인스턴스는 기록하지 못했다. 인스턴스만 되살린다.
    Result<void> KeepRootsOnly(ErrorCode error) noexcept;

    // 뗀 부착을 쥐는 기록이다. 보통 Actor의 기록이 있으면 그것이다. undo가 나중에 적용하므로 그때
    // 인스턴스도 살아 있다.
    AttachRecord* Attachments() noexcept {
        if (roots_ != nullptr) {
            return &roots_->Attachments();
        }

        return instances_ != nullptr ? &instances_->Attachments() : nullptr;
    }

    TransactionHistory& history_;
    World& world_;
    SubtreeRecord::Roots kind_;
    Allocator& allocator_;
    Array<ObjectHandle> nodes_;
    Array<RootNode> doomed_;
    DeleteContext context_;
    CutReceipt receipt_;
    ReservedRecord rootSlot_;
    ReservedRecord instanceSlot_;
    // 기록부가 받으면 비고, 받지 않으면 그대로 남는다.
    UniquePtr<StructuralStep> rootStep_;
    UniquePtr<StructuralStep> instanceStep_;
    // 위 단계를 가리킨다.
    SubtreeRecord* roots_ = nullptr;
    PlacedPrefabRecord* instances_ = nullptr;
};

Result<void> RecordedDelete::NumberNodes(usize start, usize root) noexcept {
    if (auto reserved = doomed_.TryReserve(nodes_.Size()); !reserved) {
        return reserved;
    }

    for (usize index = start; index < nodes_.Size(); ++index) {
        (void)doomed_.TryPushBack(RootNode{nodes_[index], static_cast<uint32>(root)});
    }

    return Result<void>::Success();
}

Result<void> RecordedDelete::Collect(Span<const ObjectHandle> roots,
                                     Span<const PlacedPrefabTarget> instances) noexcept {
    for (usize root = 0; root < roots.Size(); ++root) {
        const usize start = nodes_.Size();
        if (auto collected = world_.CollectSubtree(roots[root], nodes_); !collected) {
            return collected;
        }

        if (auto numbered = NumberNodes(start, root); !numbered) {
            return numbered;
        }
    }

    const PlacedPrefabServices services = FindPlacedPrefabServices(world_);
    if (!instances.IsEmpty() && !services.IsValid()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    for (usize index = 0; index < instances.Size(); ++index) {
        const usize start = nodes_.Size();
        if (auto listed = AppendInstanceNodes(world_, *services.prefabs, instances[index], nodes_);
            !listed) {
            return listed;
        }

        if (auto numbered = NumberNodes(start, roots.Size() + index); !numbered) {
            return numbered;
        }
    }

    algo::Sort(doomed_.View(), [](const RootNode& left, const RootNode& right) noexcept {
        return ObjectHandleLess(left.handle, right.handle);
    });
    context_.nodes = doomed_.View();
    context_.roots = roots.Size() + instances.Size();
    context_.ledger[0] = FieldIdOf<Level>("actors");
    context_.ledger[1] = FieldIdOf<Actor>("components");
    context_.ledger[2] = FieldIdOf<Actor>("rootComponent");
    context_.ledger[3] = FieldIdOf<Level>("levelScript");
    context_.ledger[4] = FieldIdOf<Level>("spawnedActors");
    return Result<void>::Success();
}

Result<void> RecordedDelete::MakeRecords(Span<const ObjectHandle> roots,
                                         Span<const PlacedPrefabTarget> instances) noexcept {
    if (!roots.IsEmpty()) {
        if (auto reserved = rootSlot_.Reserve(); !reserved) {
            return reserved;
        }

        auto made = UniquePtr<SubtreeRecord>::TryMake(allocator_, allocator_, world_,
                                                      SubtreeRecord::Kind::Destroy, kind_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        roots_ = made.Value().Get();
        rootStep_ = Move(made.Value());
        for (const ObjectHandle root : roots) {
            if (auto added = roots_->AddRoot(root); !added) {
                return added;
            }
        }
    }

    if (instances.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto reserved = instanceSlot_.Reserve(); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<PlacedPrefabRecord>::TryMake(allocator_, allocator_, world_,
                                                       FindPlacedPrefabServices(world_),
                                                       PlacedPrefabRecord::Kind::Remove);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    instances_ = made.Value().Get();
    instanceStep_ = Move(made.Value());
    if (roots_ != nullptr) {
        auto late = SharedPtr<LateEventBindings>::TryMake(allocator_, allocator_);
        if (!late) {
            return Result<void>::Failure(late.Error());
        }

        roots_->ShareLateEvents(late.Value());
        instances_->ShareLateEvents(late.Value());
    }

    for (const PlacedPrefabTarget& target : instances) {
        if (auto added = instances_->Add(target); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> RecordedDelete::DetachNeighbors(Span<const ObjectHandle> roots) noexcept {
    switch (kind_) {
    case SubtreeRecord::Roots::Actor:
    case SubtreeRecord::Roots::LevelScript:
        return DetachForActorDelete(world_, context_, *Attachments(), allocator_);
    case SubtreeRecord::Roots::Component:
        return PromoteForComponentDelete(world_, roots, *Attachments(), allocator_);
    case SubtreeRecord::Roots::Subobject:
        // 일반 하위 객체는 부착이 없다(40.13절 1).
        break;
    }

    return Result<void>::Success();
}

Result<void> RecordedDelete::Fail(ErrorCode error) noexcept {
    if (AttachRecord* attachments = Attachments(); attachments != nullptr) {
        (void)attachments->MoveAll(false);
    }

    if (auto reverted = history_.RevertCut(receipt_); !reverted) {
        Log::Error(LogEditorBackend,
                   "References cut for a failed delete could not be restored ({Error}); "
                   "they stay cut and recorded in the transaction",
                   ErrorCodeName(reverted.Error()));
    }

    return Result<void>::Failure(error);
}

Result<void> RecordedDelete::RollBack(ErrorCode error) noexcept {
    // 기록의 고정(끊기 기록 등)이 지운 노드를 쥐면 회수되지 않아 되살리지 못한다 — 이 단계가 덮는
    // 고정을 놓고 되살린 뒤 기록부 전체를 다시 고정한다. 아직 기록부에 없는 두 단계는 서로의 고정도
    // 놓는다.
    if (roots_ != nullptr) {
        history_.ReleaseCoveredPins(*roots_);
    }

    if (instances_ != nullptr) {
        history_.ReleaseCoveredPins(*instances_);
    }

    if (roots_ != nullptr && instances_ != nullptr) {
        roots_->ReleaseCoveredPins(*instances_);
        instances_->ReleaseCoveredPins(*roots_);
    }

    // undo와 같은 차례다. 부착을 쥔 보통 Actor의 기록이 나중이다.
    ErrorCode restoreError = ErrorCode::None;
    if (instances_ != nullptr) {
        const Result<void> restored = instances_->RestoreAll();
        restoreError = restored ? ErrorCode::None : restored.Error();
    }

    if (roots_ != nullptr) {
        const Result<void> restored = roots_->RestoreAll();
        if (!restored && restoreError == ErrorCode::None) {
            restoreError = restored.Error();
        }
    }

    if (restoreError != ErrorCode::None) {
        Log::Error(LogEditorBackend,
                   "Some objects deleted by an unrecorded delete could not be restored "
                   "({Error}); they stay deleted and cannot be undone",
                   ErrorCodeName(restoreError));
    }

    auto failed = Fail(error);
    history_.RefreshAllPins();
    // 되살리기·되돌리기가 다 되지 않았을 수 있다 — 기록 없이 바뀐 것으로 알리고 패키지를 dirty로
    // 둔다(18.7절, 19.3절).
    if (roots_ != nullptr) {
        history_.MarkStepPackages(*roots_);
    }

    if (instances_ != nullptr) {
        history_.MarkStepPackages(*instances_);
    }

    history_.NoteUnrecorded();
    return failed;
}

Result<void> RecordedDelete::KeepRootsOnly(ErrorCode error) noexcept {
    // 기록한 삭제는 기록부의 것이라 여기서 되돌리지 않는다. 끊은 참조도 그 Transaction의 undo가
    // 되돌린다.
    history_.ReleaseCoveredPins(*instances_);
    if (auto restored = instances_->RestoreAll(); !restored) {
        Log::Error(LogEditorBackend,
                   "Some prefab instances deleted by an unrecorded delete could not be restored "
                   "({Error}); they stay deleted and cannot be undone",
                   ErrorCodeName(restored.Error()));
    }

    history_.RefreshAllPins();
    history_.MarkStepPackages(*instances_);
    history_.NoteUnrecorded();
    return Result<void>::Failure(error);
}

Result<void> RecordedDelete::RecordSteps() noexcept {
    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2 재검토) — 지운 것을
    // 되살리고 부착·끊기를 되돌린다(되살리지 못한 루트는 기록 없이 지워진 채다).
    const auto warn = [](ErrorCode error) noexcept {
        Log::Error(LogEditorBackend,
                   "Deleting objects could not be recorded ({Error}); the deleted objects are "
                   "restored",
                   ErrorCodeName(error));
    };

    if (rootStep_.Get() != nullptr) {
        if (auto recorded = rootSlot_.Record(rootStep_); !recorded) {
            warn(recorded.Error());
            return RollBack(recorded.Error());
        }
    }

    if (instanceStep_.Get() != nullptr) {
        if (auto recorded = instanceSlot_.Record(instanceStep_); !recorded) {
            warn(recorded.Error());
            return roots_ != nullptr ? KeepRootsOnly(recorded.Error()) : RollBack(recorded.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> RecordedDelete::Run(Span<const ObjectHandle> roots,
                                 Span<const PlacedPrefabTarget> instances) noexcept {
    if (auto collected = Collect(roots, instances); !collected) {
        return collected;
    }

    // 1단계: 들어오는 강한 참조와 루트 사이 참조를 끊어 기록한다(17.3절). 아무것도 지우지 못하면
    // 부착을 되돌리고 영수증으로 끊기를 되돌린다(끊기만 담은 Transaction이 남지 않게 — 17.11절 c2
    // 리뷰). 펼치지 못한 배치만 지우면 끊을 것이 없다.
    if (!nodes_.IsEmpty()) {
        if (auto cut = history_.CutStrongReferences(nodes_.View(), &CutsField, &CutsEdge, &context_,
                                                    &receipt_);
            !cut) {
            return Result<void>::Failure(cut.Error());
        }
    }

    // 기록 자리 확보 → 2단계 떼기·승격 → 3–5단계 모두 스냅샷 → 모두 파괴 → 정리 → 기록(회수).
    if (auto made = MakeRecords(roots, instances); !made) {
        return Fail(made.Error());
    }

    if (auto detached = DetachNeighbors(roots); !detached) {
        return Fail(detached.Error());
    }

    // 회수는 기록이 기록부 전체의 덮인 고정(끊긴 대상)을 놓은 뒤다(RecordStructural이 Finish를
    // 부른다).
    ErrorCode removeError = ErrorCode::None;
    if (roots_ != nullptr) {
        const Result<void> removed = roots_->Detach();
        removeError = removed ? ErrorCode::None : removed.Error();
        if (!removed && !roots_->AnyAbsent()) {
            return Fail(removeError);
        }
    }

    if (instances_ != nullptr) {
        // 섞인 목록은 모두 지우거나 아무것도 지우지 않는다.
        if (removeError != ErrorCode::None) {
            return RollBack(removeError);
        }

        if (auto removed = instances_->RemoveAll(); !removed) {
            return RollBack(removed.Error());
        }
    } else if (removeError != ErrorCode::None) {
        // 보통 Actor만이면 일부가 실패해도 지운 것은 기록한다. 남은 루트로 가는 참조만 되돌리면
        // 같은 필드가 지운 루트도 가리켜 owner 원자 되쓰기가 실패한다 — 끊긴 채 기록에
        // 남기고(undo가 되돌린다) 알린다.
        Log::Error(LogEditorBackend,
                   "Some objects could not be deleted ({Error}); references to them stay cut and "
                   "recorded in the transaction (undo restores them)",
                   ErrorCodeName(removeError));
    }

    if (auto recorded = RecordSteps(); !recorded) {
        return recorded;
    }

    return removeError == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(removeError);
}

} // namespace

void MarkAttachmentNeighbors(TransactionHistory& history, World& world,
                             Span<const ObjectHandle> actors) noexcept {
    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> nodes(allocator);
    Array<ObjectHandle> children(allocator);
    for (const ObjectHandle actor : actors) {
        nodes.Clear();
        if (auto collected = world.CollectSubtree(actor, nodes); !collected) {
            Log::Warning(LogEditorBackend,
                         "Attachment neighbours of actor #{Slot} could not be listed ({Error}); "
                         "their packages are not marked dirty",
                         actor.slot, ErrorCodeName(collected.Error()));
            continue;
        }

        for (const ObjectHandle node : nodes) {
            auto parent = ReadHierarchy(world, node, children);
            if (!parent) {
                continue;
            }

            if (!parent.Value().IsNull()) {
                const ObjectHandle one[] = {parent.Value()};
                history.MarkPackages(one);
            }

            history.MarkPackages(children.View());
        }
    }
}

Result<void> DeleteRecorded(TransactionHistory& history, World& world,
                            Span<const ObjectHandle> roots, SubtreeRecord::Roots kind,
                            Span<const PlacedPrefabTarget> instances) noexcept {
    return RecordedDelete(history, world, kind).Run(roots, instances);
}

} // namespace rocks::editor::detail
