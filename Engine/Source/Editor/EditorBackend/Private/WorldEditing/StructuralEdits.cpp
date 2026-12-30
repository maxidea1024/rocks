#include <EditorBackend/WorldEditing/StructuralEdits.h>

#include "AttachRecord.h"
#include "RootRecord.h"
#include "SubtreeRecord.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Meta/TypeSchema.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

namespace {

// 삭제 루트 번호가 없음(삭제 집합 밖)이다.
constexpr uint32 OutsideDelete = NumericLimits<uint32>::Max();

// World 장부 간선 필드 수다(Level actors·levelScript, Actor components·rootComponent).
constexpr usize LedgerFieldCount = 4;

// 삭제 집합의 노드 하나와 그 루트 번호다(handle 순 정렬).
struct DoomedNode {
    ObjectHandle handle{};
    uint32 root = 0;
};

// 삭제 거르기 문맥이다(CutStrongReferences의 user).
struct DeleteContext {
    Span<const DoomedNode> nodes{};
    usize roots = 0;
    Guid ledger[LedgerFieldCount] = {};
};

// handle의 삭제 루트 번호다(밖이면 OutsideDelete).
uint32 RootOf(const DeleteContext& context, ObjectHandle handle) noexcept {
    usize low = 0;
    usize high = context.nodes.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (ObjectHandleLess(context.nodes[middle].handle, handle)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < context.nodes.Size() && context.nodes[low].handle == handle
               ? context.nodes[low].root
               : OutsideDelete;
}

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

    return !(context.roots == 1 && RootOf(context, entry.owner) != OutsideDelete);
}

// 간선 거르기다: owner와 대상이 같은 삭제 루트 안이면 남긴다(바깥 owner·다른 루트 사이는 끊는다).
bool CutsEdge(void* user, ObjectHandle owner, ObjectHandle target) noexcept {
    const auto& context = *static_cast<const DeleteContext*>(user);
    return RootOf(context, owner) != RootOf(context, target);
}

// 진입점이 확보한 기록 칸 하나다. 기록하지 못하고 끝나면 칸을 돌려놓는다(남은 칸이 다음 기록의
// 진입 검사를 건너뛰게 하지 않는다 — 17.11절 c2 재검토 하 2).
class ReservedRecord {
public:
    explicit ReservedRecord(TransactionHistory& history) noexcept : history_(history) {
    }

    ReservedRecord(const ReservedRecord&) = delete;
    ReservedRecord& operator=(const ReservedRecord&) = delete;

    ~ReservedRecord() {
        if (held_) {
            history_.CancelReservation(1);
        }
    }

    Result<void> Reserve() noexcept {
        auto reserved = history_.ReserveStructural();
        held_ = reserved.IsOk();
        return reserved;
    }

    Result<void> Record(UniquePtr<StructuralStep>& step) noexcept {
        auto recorded = history_.RecordStructural(step);
        held_ = held_ && !recorded;
        return recorded;
    }

private:
    TransactionHistory& history_;
    bool held_ = false;
};

// 구조 진입 공통 검사다. 기록할지(열린 Transaction 있음)를 돌려준다.
Result<bool> EnterStructural(TransactionHistory& history, World& world) noexcept {
    if (&history.Registry() != &world.Objects()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (world.Kind() != WorldKind::Editor) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    // Tick·hook 안이면 정리(Settle)를 할 수 없다 — 쓰기 전에 거부한다(17.11절 c2 리뷰).
    if (auto settled = world.CheckSettle(); !settled) {
        return Result<bool>::Failure(settled.Error());
    }

    auto entered = history.CheckStructuralEntry();
    if (entered) {
        return Result<bool>::Success(true);
    }

    if (entered.Error() == ErrorCode::NotFound) {
        return Result<bool>::Success(false);
    }

    return Result<bool>::Failure(entered.Error());
}

// 열린 Transaction 없이 World를 바꾸는 경로의 알림이다: 범위를 벗어날 때 바꾼 것이 있었으면
// TransactionHistory::NoteUnrecorded로 알린다(기록이 없어도 문서 revision이 오르게 —
// Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.3절). 쓰기 직전에 켠다(실패해 바뀐 것이
// 없어도 알림 하나가 더 갈 뿐이다).
struct UnrecordedChange {
    explicit UnrecordedChange(TransactionHistory& owner) noexcept : history(owner) {
    }

    UnrecordedChange(const UnrecordedChange&) = delete;
    UnrecordedChange& operator=(const UnrecordedChange&) = delete;

    ~UnrecordedChange() {
        if (changed) {
            history.NoteUnrecorded();
        }
    }

    TransactionHistory& history;
    bool changed = false;
};

// child가 이 World의 파괴 대기 아닌 SceneComponent인지 본다(부착 진입점 — 아니면 그 오류).
Result<void> CheckLiveScene(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world.With<SceneComponent>(component, [](SceneComponent&) noexcept {});
}

// 일반 하위 객체 삭제 루트 하나를 검사한다(40.13절 1): 부분 트리에 장부 형 노드가 없고 선언
// subobject가 아니며 자리가 Actor 아래다. nodes는 고쳐 쓰는 목록이다.
Result<void> CheckSubobjectRoot(World& world, ObjectHandle object,
                                Array<ObjectHandle>& nodes) noexcept {
    nodes.Clear();
    if (auto collected = world.CollectSubtree(object, nodes); !collected) {
        return collected;
    }

    for (const ObjectHandle node : nodes) {
        auto ledger = detail::IsWorldLedgerObject(world, node);
        if (!ledger) {
            return Result<void>::Failure(ledger.Error());
        }

        if (ledger.Value()) {
            Log::Warning(LogEditorBackend,
                         "Subobject #{Slot} is or contains an actor, component or level (#{Node}); "
                         "delete it with DestroyActorsRecorded or DestroyComponentsRecorded",
                         object.slot, node.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    auto origin = world.Objects().GetOrigin(world.Access(), object);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    if (origin.Value() == ObjectOrigin::ClassSubobject) {
        Log::Warning(LogEditorBackend,
                     "Subobject #{Slot} is declared by its owner's type; only subobjects created "
                     "on the instance can be deleted",
                     object.slot);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return detail::CheckSubobjectPlace(world, object);
}

// object의 Outer 사슬(자신 제외)에 sorted(handle 순) 원소가 있는지다 — 한 삭제 루트가 다른 루트의
// 부분 트리 안이다. Outer를 읽지 못하면 거짓이다(검사가 이미 읽었다).
bool IsNestedIn(World& world, ObjectHandle object, Span<const ObjectHandle> sorted) noexcept {
    auto outer = world.Objects().GetOuter(world.Access(), object);
    while (outer && !outer.Value().IsNull()) {
        if (algo::BinarySearch(sorted, outer.Value(), &ObjectHandleLess) != algo::NotFound) {
            return true;
        }

        outer = world.Objects().GetOuter(world.Access(), outer.Value());
    }

    return false;
}

// roots 부분 트리 밖에서 그 안을 강한 참조로 가리키는 객체가 없는지 본다(기록 없는 일반 하위 객체
// 삭제 — 40.13절 1). 있으면 Warning과 Unsupported, 찾기·할당 오류는 그 오류다.
Result<void> CheckNoOutsideReferrers(Allocator& allocator, World& world,
                                     Span<const ObjectHandle> roots) noexcept {
    Array<ObjectHandle> doomed(allocator);
    for (const ObjectHandle root : roots) {
        if (auto collected = world.CollectSubtree(root, doomed); !collected) {
            return collected;
        }
    }

    algo::Sort(doomed.View(), &ObjectHandleLess);
    Array<StrongReferrer> referrers(allocator);
    if (auto found = world.Objects().FindStrongReferrers(world.Access(), doomed.View(), referrers);
        !found) {
        return found;
    }

    for (const StrongReferrer& referrer : referrers) {
        if (algo::BinarySearch(doomed.View(), referrer.owner, &ObjectHandleLess) ==
            algo::NotFound) {
            Log::Warning(LogEditorBackend,
                         "Object #{Owner} still references a subobject to delete; delete "
                         "referenced subobjects inside a transaction so the references are cut",
                         referrer.owner.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

// Actor에 루트가 없는지다(17.11절 c3 개정 20). Actor를 빌리지 못하면 거짓이다 — 그 오류는 이어지는
// World::AddComponent가 낸다.
bool HasNoRoot(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root && root.Value().IsNull();
}

// component가 SceneComponent인지다(아니면 TypeMismatch로 빌리지 못한다).
bool IsSceneComponent(World& world, ObjectHandle component) noexcept {
    return world.With<SceneComponent>(component, [](SceneComponent&) noexcept {}).IsOk();
}

// Actor 루트를 root로 둔다(null이면 비운다).
Result<void> AssignRoot(World& world, ObjectHandle actor, ObjectHandle root) noexcept {
    return world.With<Actor>(
        actor, [root](Actor& value) noexcept { return value.SetRootComponent(root); });
}

// SceneComponent node의 부모를 돌려주고 자식 목록을 children에 베낀다(SceneComponent가 아니면
// TypeMismatch).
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

// Actor 삭제의 떼기다(UE UWorld::DestroyActor — KeepWorld, 17.11절 c3): 삭제 노드가 같은 루트 밖
// 부모(바깥 또는 다른 삭제 루트)에 붙어 있으면 떼고, 삭제 집합 밖 자식을 뗀다.
Result<void> DetachForActorDelete(World& world, const DeleteContext& context,
                                  detail::AttachRecord& attachments,
                                  Allocator& allocator) noexcept {
    Array<ObjectHandle> children(allocator);
    for (const DoomedNode& node : context.nodes) {
        auto parent = ReadHierarchy(world, node.handle, children);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

        if (!parent.Value().IsNull() && RootOf(context, parent.Value()) != node.root) {
            if (auto detached = attachments.Detach(node.handle, AttachmentRule::KeepWorld);
                !detached) {
                return Result<void>::Failure(detached.Error());
            }
        }

        for (const ObjectHandle child : children) {
            if (RootOf(context, child) != OutsideDelete) {
                continue;
            }

            if (auto detached = attachments.Detach(child, AttachmentRule::KeepWorld); !detached) {
                return Result<void>::Failure(detached.Error());
            }
        }
    }

    return Result<void>::Success();
}

// 기록 밖 Actor 삭제가 바꿀 부착 이웃(지울 부분 트리 노드의 부모·자식)의 패키지를 dirty로
// 둔다(19.3절 — 보수적으로 같은 부분 트리 안 이웃도 넣는다). 할당 실패면 Warning으로 알리고 그
// 이웃을 건너뛴다.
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

// component 타입이 편집 전용인지다(UE IsEditorOnly — 승격에서 뒤로 미룬다).
bool IsEditorOnlyType(World& world, ObjectHandle component) noexcept {
    auto flagged = world.With<Object>(component, [](Object& value) noexcept {
        const TypeLease type = value.GetType();
        return HasFlag(type.Schema().flags, TypeFlags::EditorOnly);
    });
    return flagged && flagged.Value();
}

// Component 삭제의 승격이다(UE USceneComponent::DestroyComponent(true)의 비루트 경로 — 17.11절 c3·
// c3 리뷰): 목록 순서대로 자신을 부모에서 떼고(KeepWorld), EditorOnly 아닌 첫 자식(없으면 첫
// 자식)을 그 부모의 자신이 있던 색인에 붙이고(KeepWorld, socket 없음), 나머지 자식을 승격한 자식
// 아래에 붙인다(KeepWorld). 부모가 없으면 승격하지 않고 모든 자식을 뗀다(UE ensure 실패 —
// ChildToPromote가 null). 뒤 Component의 자식 목록은 앞 처리 뒤의 것이다.
Result<void> PromoteForComponentDelete(World& world, Span<const ObjectHandle> components,
                                       detail::AttachRecord& attachments,
                                       Allocator& allocator) noexcept {
    Array<ObjectHandle> children(allocator);
    for (const ObjectHandle component : components) {
        auto parent = ReadHierarchy(world, component, children);
        if (!parent) {
            if (parent.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(parent.Error());
        }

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

// 기록되는 삭제의 공통 경로다(17.3절 1–5단계, 17.11절 c3 삭제 순서): 삭제 집합 → 끊기(영수증) →
// 확보 → 기록 만들기 → 기록하며 떼기·승격 → 없애기 → 기록(회수). roots는 검증을 마친 루트다.
Result<void> DeleteRecorded(TransactionHistory& history, World& world,
                            Span<const ObjectHandle> roots,
                            detail::SubtreeRecord::Roots kind) noexcept {
    // 삭제 집합(노드 → 루트 번호)이다.
    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> nodes(allocator);
    Array<DoomedNode> doomed(allocator);
    for (usize root = 0; root < roots.Size(); ++root) {
        const usize start = nodes.Size();
        if (auto collected = world.CollectSubtree(roots[root], nodes); !collected) {
            return collected;
        }

        if (auto reserved = doomed.TryReserve(nodes.Size()); !reserved) {
            return reserved;
        }

        for (usize index = start; index < nodes.Size(); ++index) {
            (void)doomed.TryPushBack(DoomedNode{nodes[index], static_cast<uint32>(root)});
        }
    }

    algo::Sort(doomed.View(), [](const DoomedNode& left, const DoomedNode& right) noexcept {
        return ObjectHandleLess(left.handle, right.handle);
    });
    DeleteContext context;
    context.nodes = doomed.View();
    context.roots = roots.Size();
    context.ledger[0] = FieldIdOf<Level>("actors");
    context.ledger[1] = FieldIdOf<Actor>("components");
    context.ledger[2] = FieldIdOf<Actor>("rootComponent");
    context.ledger[3] = FieldIdOf<Level>("levelScript");

    // 1단계: 들어오는 강한 참조와 루트 사이 참조를 끊어 기록한다(17.3절). 아무것도 지우지 못하면
    // 부착을 되돌리고 영수증으로 끊기를 되돌린다(끊기만 담은 Transaction이 남지 않게 — 17.11절 c2
    // 리뷰).
    CutReceipt receipt(allocator);
    if (auto cut =
            history.CutStrongReferences(nodes.View(), &CutsField, &CutsEdge, &context, &receipt);
        !cut) {
        return Result<void>::Failure(cut.Error());
    }

    detail::SubtreeRecord* recordView = nullptr;
    auto fail = [&history, &receipt, &recordView](ErrorCode error) noexcept {
        if (recordView != nullptr) {
            (void)recordView->Attachments().MoveAll(false);
        }

        if (auto reverted = history.RevertCut(receipt); !reverted) {
            Log::Error(LogEditorBackend,
                       "References cut for a failed delete could not be restored ({Error}); "
                       "they stay cut and recorded in the transaction",
                       ErrorCodeName(reverted.Error()));
        }

        return Result<void>::Failure(error);
    };

    // 기록 자리 확보 → 2단계 떼기·승격 → 3–5단계 모두 스냅샷 → 모두 파괴 → 정리 → 기록(회수).
    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        return fail(reserved.Error());
    }

    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(
        allocator, allocator, world, detail::SubtreeRecord::Kind::Destroy, kind);
    if (!made) {
        return fail(made.Error());
    }

    detail::SubtreeRecord& record = *made.Value();
    recordView = &record;
    for (const ObjectHandle root : roots) {
        if (auto added = record.AddRoot(root); !added) {
            return fail(added.Error());
        }
    }

    // 일반 하위 객체는 부착이 없다(40.13절 1).
    Result<void> attached = Result<void>::Success();
    if (kind == detail::SubtreeRecord::Roots::Actor ||
        kind == detail::SubtreeRecord::Roots::LevelScript) {
        attached = DetachForActorDelete(world, context, record.Attachments(), allocator);
    } else if (kind == detail::SubtreeRecord::Roots::Component) {
        attached = PromoteForComponentDelete(world, roots, record.Attachments(), allocator);
    }

    if (!attached) {
        return fail(attached.Error());
    }

    // 파괴 요청이 일부 실패해도 지운 것은 기록한다(남은 루트는 그대로다). 회수는 기록이 기록부
    // 전체의 덮인 고정(끊긴 대상)을 놓은 뒤다(RecordStructural이 Finish를 부른다).
    const Result<void> removed = record.Detach();
    const ErrorCode removeError = removed ? ErrorCode::None : removed.Error();
    if (!removed && !record.AnyAbsent()) {
        return fail(removeError);
    }

    if (!removed) {
        // 남은 루트로 가는 참조만 되돌리면 같은 필드가 지운 루트도 가리켜 owner 원자 되쓰기가
        // 실패한다 — 끊긴 채 기록에 남기고(undo가 되돌린다) 알린다.
        Log::Error(LogEditorBackend,
                   "Some objects could not be deleted ({Error}); references to them stay cut and "
                   "recorded in the transaction (undo restores them)",
                   ErrorCodeName(removeError));
    }

    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2 재검토) — 지운 것을
    // 되살리고 부착·끊기를 되돌린다(되살리지 못한 루트는 기록 없이 지워진 채다).
    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = reservation.Record(step); !recorded) {
        Log::Error(LogEditorBackend,
                   "Deleting objects could not be recorded ({Error}); the deleted objects are "
                   "restored",
                   ErrorCodeName(recorded.Error()));
        // 기록의 고정(끊기 기록 등)이 지운 노드를 쥐면 회수되지 않아 되살리지 못한다 — 이 단계가
        // 덮는 고정을 놓고 되살린 뒤 기록부 전체를 다시 고정한다.
        history.ReleaseCoveredPins(record);
        if (auto restored = record.RestoreAll(); !restored) {
            Log::Error(LogEditorBackend,
                       "Some objects deleted by an unrecorded delete could not be restored "
                       "({Error}); they stay deleted and cannot be undone",
                       ErrorCodeName(restored.Error()));
        }

        auto failed = fail(recorded.Error());
        history.RefreshAllPins();
        // 되살리기·되돌리기가 다 되지 않았을 수 있다 — 기록 없이 바뀐 것으로 알리고 패키지를
        // dirty로 둔다(18.7절, 19.3절).
        history.MarkStepPackages(record);
        history.NoteUnrecorded();
        return failed;
    }

    return removeError == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(removeError);
}

// 부착 하나를 바꾼다(AttachRecorded·DetachRecorded 공통). change가 기록에 항목을 더하며 바꾼다.
template <class Change>
Result<void> ChangeAttachment(TransactionHistory& history, World& world, ObjectHandle child,
                              Change&& change) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (auto live = CheckLiveScene(world, child); !live) {
        return live;
    }

    Allocator& allocator = history.GetAllocator();
    if (!entered.Value()) {
        UnrecordedChange note(history);
        note.changed = true;
        detail::AttachRecord scratch(allocator, world);
        auto changed = change(scratch);
        if (!changed) {
            return Result<void>::Failure(changed.Error());
        }

        note.changed = changed.Value();
        if (changed.Value()) {
            history.MarkStepPackages(scratch);
            // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
            if (!history.IsUnrecordedOpen()) {
                Log::Warning(LogEditorBackend,
                             "Scene component #{Slot} was re-attached outside a transaction; it "
                             "cannot be undone",
                             child.slot);
            }
        }

        return Result<void>::Success();
    }

    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<detail::AttachRecord>::TryMake(allocator, allocator, world);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    detail::AttachRecord& record = *made.Value();
    auto changed = change(record);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    // 이미 그 상태면 기록하지 않는다(확보한 칸은 guard가 돌려놓는다).
    if (!changed.Value()) {
        return Result<void>::Success();
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = reservation.Record(step); !recorded) {
        Log::Warning(LogEditorBackend,
                     "Re-attaching scene component #{Slot} could not be recorded ({Error}); it "
                     "is put back",
                     child.slot, ErrorCodeName(recorded.Error()));
        if (auto restored = record.MoveAll(false); !restored) {
            Log::Error(LogEditorBackend,
                       "Scene component #{Slot} could not be put back ({Error}); its attachment "
                       "stays changed and cannot be undone",
                       child.slot, ErrorCodeName(restored.Error()));
        }

        // 되돌리기가 실패했을 수 있다 — 기록 없이 바뀐 것으로 알리고 패키지를 dirty로 둔다.
        history.MarkStepPackages(record);
        history.NoteUnrecorded();
        return recorded;
    }

    return Result<void>::Success();
}

// 기록하지 않을 만든 Actor를 파괴 요청한다(World::DestroyActor — Component와 Actor 아래 일반 하위
// 객체가 함께 끝난다, 이미 요청됐으면 성공). 지우기 전에 패키지를 찾고(hook·prepare가 바꿨을 수
// 있다 — dirty로 둔다), 지우기가 실패했거나 hook·prepare가 World를 바꿨을 수 있으므로 기록 없이
// 바뀐 것으로 알린다(18.7절). 레벨 스크립트는 Level에서 비운다.
void DeleteUnrecordedActor(TransactionHistory& history, World& world, ObjectHandle actor) noexcept {
    const ObjectHandle spawnedActor[] = {actor};
    history.MarkPackages(spawnedActor);
    Result<void> destroyed = Result<void>::Success();
    const auto level = world.GetActorLevel(actor);
    if (level && world.GetLevelScript(level.Value()) == actor) {
        auto cleared = world.SetLevelScript(level.Value(), {});
        destroyed = cleared ? Move(destroyed) : Result<void>::Failure(cleared.Error());
    } else {
        destroyed = world.DestroyActor(actor);
    }

    if (!destroyed) {
        Log::Error(LogEditorBackend,
                   "Unrecorded actor #{Slot} could not be deleted ({Error}); it stays in the "
                   "world and cannot be undone",
                   actor.slot, ErrorCodeName(destroyed.Error()));
    }

    history.NoteUnrecorded();
}

// SpawnActorDeferred로 만든 actor를 준비 구간에서 prepare로 채우고 FinishSpawning까지 한다. 실패는
// Warning을 남기고 그 오류다. 그때 actor를 지우는 일은 부르는 쪽이 한다.
Result<void> PrepareSpawnedActor(TransactionHistory& history, World& world, ObjectHandle actor,
                                 const SpawnPrepare& prepare) noexcept {
    // 준비 구간 안의 기록 진입·명령은 Busy이고 값 편집은 위반으로 닫기가 Busy다(40.15절 3).
    Result<void> prepared = history.BeginSpawnPrepare();
    if (prepared) {
        prepared = prepare.function(world, actor, prepare.user);
        auto closed = history.EndSpawnPrepare();
        if (prepared && !closed) {
            prepared = Result<void>::Failure(closed.Error());
        }
    }

    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Preparing spawned actor #{Slot} failed ({Error}); the actor is deleted",
                     actor.slot, ErrorCodeName(prepared.Error()));
        return prepared;
    }

    // FinishSpawning이 실패하면 World가 Actor를 정리 대기에 둔다 — 파괴 요청은 이미 요청됐으면
    // 성공이라 같은 정리를 한다(40.15절 4).
    prepared = world.FinishSpawning(actor);
    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Finishing prepared spawned actor #{Slot} failed ({Error}); the actor is "
                     "deleted",
                     actor.slot, ErrorCodeName(prepared.Error()));
    }

    return prepared;
}

// 만든(FinishSpawning까지 끝난) Actor들의 생성을 기록 하나로 남긴다(SpawnActorRecorded 두
// 오버로드와 SpawnActorsRecorded — 17.11절, 40.15절 2 — 와 SetLevelScriptRecorded). roots는 Actor나
// LevelScript다. record가 거짓이면(열린 Transaction 없음) 기록 없이 알린다. 기록하지 못하면 Actor를
// 모두 파괴 요청하고 그 오류다.
Result<void> RecordSpawnedActors(TransactionHistory& history, World& world,
                                 ReservedRecord& reservation, bool record,
                                 Span<const ObjectHandle> actors,
                                 detail::SubtreeRecord::Roots roots) noexcept {
    if (!record) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} actor(s) starting at #{Slot} were spawned outside a transaction; "
                         "they cannot be undone",
                         actors.Size(), actors[0].slot);
        }

        history.MarkPackages(actors);
        history.NoteUnrecorded();
        return Result<void>::Success();
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(
        allocator, allocator, world, detail::SubtreeRecord::Kind::Spawn, roots);
    Result<void> recorded = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    for (usize index = 0; index < actors.Size() && recorded; ++index) {
        recorded = made.Value()->AddRoot(actors[index]);
    }

    if (recorded) {
        recorded = made.Value()->DescribePresent();
    }

    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2 재검토) — 만든
    // Actor를 지운다.
    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Spawning {Count} actor(s) starting at #{Slot} could not be recorded "
                     "({Error}); they are deleted",
                     actors.Size(), actors[0].slot, ErrorCodeName(recorded.Error()));
        for (const ObjectHandle actor : actors) {
            DeleteUnrecordedActor(history, world, actor);
        }
    }

    return recorded;
}

// 기록하지 않을 더한 Component를 파괴 요청한다(이미 요청됐으면 성공). 패키지와 알림은
// DeleteUnrecordedActor와 같다.
void DeleteUnrecordedComponent(TransactionHistory& history, World& world,
                               ObjectHandle component) noexcept {
    const ObjectHandle addedComponent[] = {component};
    history.MarkPackages(addedComponent);
    if (auto destroyed = world.DestroyComponent(component); !destroyed) {
        Log::Error(LogEditorBackend,
                   "Unrecorded component #{Slot} could not be deleted ({Error}); it stays on its "
                   "actor and cannot be undone",
                   component.slot, ErrorCodeName(destroyed.Error()));
    }

    history.NoteUnrecorded();
}

// Component 추가의 기록 자리를 확보한다. 루트 없는 Actor면 새 SceneComponent가 루트가
// 되므로(17.11절 c3 개정 20, UE AddNewSubobject) 그 기록 칸까지 둘이다(SceneComponent가 아니면 둘째
// 칸은 소멸자가 돌려놓는다).
Result<void> ReserveAddedComponent(ReservedRecord& reservation, ReservedRecord& rootReservation,
                                   bool rootless) noexcept {
    if (auto reserved = reservation.Reserve(); !reserved) {
        return reserved;
    }

    return rootless ? rootReservation.Reserve() : Result<void>::Success();
}

// AddComponentDeferred로 더한 component를 준비 구간에서 prepare로 채우고 등록한다. 규칙은
// PrepareSpawnedActor와 같다(40.15절 3).
Result<void> PrepareAddedComponent(TransactionHistory& history, World& world,
                                   ObjectHandle component,
                                   const ComponentPrepare& prepare) noexcept {
    Result<void> prepared = history.BeginSpawnPrepare();
    if (prepared) {
        prepared = prepare.function(world, component, prepare.user);
        auto closed = history.EndSpawnPrepare();
        if (prepared && !closed) {
            prepared = Result<void>::Failure(closed.Error());
        }
    }

    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Preparing added component #{Slot} failed ({Error}); the component is deleted",
                     component.slot, ErrorCodeName(prepared.Error()));
        return prepared;
    }

    prepared = world.FinishAddingComponent(component);
    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Registering prepared component #{Slot} failed ({Error}); the component is "
                     "deleted",
                     component.slot, ErrorCodeName(prepared.Error()));
    }

    return prepared;
}

// 더한 Component 여럿의 추가를 기록 하나로 남긴다(AddComponentsRecorded). 부모 Actor는 모두 루트가
// 있다. record가 거짓이면 기록 없이 알린다. 기록하지 못하면 Component를 모두 파괴 요청하고 그
// 오류다.
Result<void> RecordAddedComponents(TransactionHistory& history, World& world,
                                   ReservedRecord& reservation, bool record,
                                   Span<const ObjectHandle> components) noexcept {
    if (!record) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} component(s) starting at #{Slot} were added outside a "
                         "transaction; they cannot be undone",
                         components.Size(), components[0].slot);
        }

        history.MarkPackages(components);
        history.NoteUnrecorded();
        return Result<void>::Success();
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Spawn,
                                                          detail::SubtreeRecord::Roots::Component);
    Result<void> recorded = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    for (usize index = 0; index < components.Size() && recorded; ++index) {
        recorded = made.Value()->AddRoot(components[index]);
    }

    if (recorded) {
        recorded = made.Value()->DescribePresent();
    }

    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Adding {Count} component(s) starting at #{Slot} could not be recorded "
                     "({Error}); they are deleted",
                     components.Size(), components[0].slot, ErrorCodeName(recorded.Error()));
        for (const ObjectHandle component : components) {
            DeleteUnrecordedComponent(history, world, component);
        }
    }

    return recorded;
}

// 더한 Component의 추가를 기록한다(AddComponentRecorded 두 오버로드 — 17.11절 c3). record가
// 거짓이면(열린 Transaction 없음) 기록 없이 알린다. rootless면 새 SceneComponent가 Actor의 루트가
// 된다. 기록하지 못하면 Component를 파괴 요청하고 그 오류다.
Result<ObjectHandle> RecordAddedComponent(TransactionHistory& history, World& world,
                                          ReservedRecord& reservation,
                                          ReservedRecord& rootReservation, bool record,
                                          bool rootless, ObjectHandle actor,
                                          ObjectHandle component) noexcept {
    const bool becomesRoot = rootless && IsSceneComponent(world, component);
    if (!record) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "Component #{Slot} was added outside a transaction; it cannot be undone",
                         component.slot);
        }

        const ObjectHandle addedComponent[] = {component};
        history.MarkPackages(addedComponent);
        history.NoteUnrecorded();
        if (becomesRoot) {
            if (auto assigned = AssignRoot(world, actor, component); !assigned) {
                Log::Warning(LogEditorBackend,
                             "Component #{Slot} could not become the root of its actor ({Error})",
                             component.slot, ErrorCodeName(assigned.Error()));
            }
        }

        return Result<ObjectHandle>::Success(component);
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Spawn,
                                                          detail::SubtreeRecord::Roots::Component);
    Result<void> recorded =
        made ? made.Value()->AddRoot(component) : Result<void>::Failure(made.Error());
    if (recorded) {
        recorded = made.Value()->DescribePresent();
    }

    // 루트 단계는 Spawn 뒤에 둔다 — undo가 루트를 비운 뒤 Component를 없애고, redo가 되살린 뒤
    // 루트를 다시 둔다.
    UniquePtr<detail::RootRecord> rootStep;
    bool rootAssigned = false;
    if (recorded && becomesRoot) {
        auto madeRoot = UniquePtr<detail::RootRecord>::TryMake(allocator, world, actor,
                                                               ObjectHandle{}, component);
        recorded = madeRoot ? AssignRoot(world, actor, component)
                            : Result<void>::Failure(madeRoot.Error());
        rootAssigned = recorded.IsOk();
        if (madeRoot) {
            rootStep = Move(madeRoot.Value());
        }
    }

    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (recorded && rootStep.Get() != nullptr) {
        UniquePtr<StructuralStep> step = Move(rootStep);
        if (auto rootRecorded = rootReservation.Record(step); !rootRecorded) {
            // Spawn은 이미 기록됐다 — Component는 기록된 추가로 두고 기록 없는 루트만 비운다.
            Log::Warning(LogEditorBackend,
                         "The root of actor #{Slot} could not be recorded ({Error}); the root is "
                         "cleared",
                         actor.slot, ErrorCodeName(rootRecorded.Error()));
            if (auto cleared = AssignRoot(world, actor, ObjectHandle{}); !cleared) {
                Log::Error(LogEditorBackend,
                           "Unrecorded root of actor #{Slot} could not be cleared ({Error})",
                           actor.slot, ErrorCodeName(cleared.Error()));
                history.NoteUnrecorded();
            }
        }
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Adding component #{Slot} could not be recorded ({Error}); the component is "
                     "deleted",
                     component.slot, ErrorCodeName(recorded.Error()));
        if (rootAssigned) {
            if (auto cleared = AssignRoot(world, actor, ObjectHandle{}); !cleared) {
                Log::Error(LogEditorBackend,
                           "Unrecorded root of actor #{Slot} could not be cleared ({Error})",
                           actor.slot, ErrorCodeName(cleared.Error()));
            }
        }

        // 지우기가 실패했거나 hook이 World를 바꿨을 수 있다 — 기록 없이 바뀐 것으로 알린다(18.7절).
        DeleteUnrecordedComponent(history, world, component);
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return Result<ObjectHandle>::Success(component);
}

} // namespace

Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                                        const SpawnParams& params) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto spawned = world.SpawnActor(type, params);
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actors[] = {spawned.Value()};
    if (auto recorded = RecordSpawnedActors(history, world, reservation, entered.Value(), actors,
                                            detail::SubtreeRecord::Roots::Actor);
        !recorded) {
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return spawned;
}

Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                                        const SpawnParams& params,
                                        const SpawnPrepare& prepare) noexcept {
    // prepare 없는 Spawn은 다른 오버로드다(40.15절 1 — 아무것도 바꾸지 않는다).
    if (prepare.function == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto spawned = world.SpawnActorDeferred(type, params);
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actors[] = {spawned.Value()};
    Result<void> done = PrepareSpawnedActor(history, world, actors[0], prepare);
    if (done) {
        done = RecordSpawnedActors(history, world, reservation, entered.Value(), actors,
                                   detail::SubtreeRecord::Roots::Actor);
    } else {
        DeleteUnrecordedActor(history, world, actors[0]);
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    if (!done) {
        return Result<ObjectHandle>::Failure(done.Error());
    }

    return spawned;
}

Result<void> SpawnActorsRecorded(TransactionHistory& history, World& world,
                                 Span<const ActorSpawn> spawns,
                                 Span<ObjectHandle> spawned) noexcept {
    if (spawns.IsEmpty() || spawns.Size() != spawned.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < spawns.Size(); ++index) {
        spawned[index] = ObjectHandle{};
        if (spawns[index].params == nullptr || spawns[index].prepare.function == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    usize count = 0;
    Result<void> done = Result<void>::Success();
    while (count < spawns.Size() && done) {
        const ActorSpawn& spawn = spawns[count];
        auto actor = world.SpawnActorDeferred(spawn.type, *spawn.params);
        if (!actor) {
            done = Result<void>::Failure(actor.Error());
            break;
        }

        spawned[count++] = actor.Value();
        done = PrepareSpawnedActor(history, world, actor.Value(), spawn.prepare);
    }

    if (done) {
        done = RecordSpawnedActors(history, world, reservation, entered.Value(), spawned,
                                   detail::SubtreeRecord::Roots::Actor);
    } else {
        for (usize index = 0; index < count; ++index) {
            DeleteUnrecordedActor(history, world, spawned[index]);
        }
    }

    if (!done) {
        for (ObjectHandle& actor : spawned) {
            actor = ObjectHandle{};
        }
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    return done;
}

Result<void> DestroyActorsRecorded(TransactionHistory& history, World& world,
                                   Span<const ObjectHandle> actors) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (actors.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 회수(Collect)를 할 수 없으면(Borrow·생성 중) 지운 노드가 회수 대기로 남는다 — 쓰기 전에
    // 거부한다.
    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> roots(allocator);
    if (auto copied = roots.TryAppend(actors); !copied) {
        return copied;
    }

    algo::Sort(roots.View(), &ObjectHandleLess);
    for (usize index = 0; index < roots.Size(); ++index) {
        if (index > 0 && roots[index - 1] == roots[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이 World의 Actor여야 하고(아니면 그 오류) 파괴 대기가 아니어야 한다.
        auto state = world.GetActorState(roots[index]);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        if (state.Value() == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!entered.Value()) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(
                LogEditorBackend,
                "{Count} actor(s) were deleted outside a transaction; they cannot be undone",
                actors.Size());
        }

        UnrecordedChange note(history);
        note.changed = true;
        history.MarkPackages(actors);
        // World::DestroyActor가 떼는 바깥 부모·자식(다른 Actor·Level일 수 있다)의 패키지도 둔다.
        MarkAttachmentNeighbors(history, world, actors);
        for (const ObjectHandle actor : actors) {
            if (auto destroyed = world.DestroyActor(actor); !destroyed) {
                history.RefreshAllPins();
                return destroyed;
            }
        }

        // 지운 Actor 아래 일반 하위 객체의 있음 고정을 놓는다(40.13절 3 — 자리가 없어졌다).
        history.RefreshAllPins();
        return Result<void>::Success();
    }

    return DeleteRecorded(history, world, actors, detail::SubtreeRecord::Roots::Actor);
}

Result<ObjectHandle> SetLevelScriptRecorded(TransactionHistory& history, World& world,
                                            ObjectHandle level,
                                            const ClassRef<LevelScript>& scriptClass) noexcept {
    using Out = Result<ObjectHandle>;
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Out::Failure(entered.Error());
    }

    // 옛것을 지우기 전에 거부할 것을 모두 거부한다.
    if (auto allowed = world.CheckSetLevelScript(level, scriptClass); !allowed) {
        return Out::Failure(allowed.Error());
    }

    const ObjectHandle previous = world.GetLevelScript(level);
    const bool creates = scriptClass.Id() != TypeId{};
    if (previous.IsNull() && !creates) {
        return Out::Success(ObjectHandle{});
    }

    const ObjectHandle previousActor[] = {previous};
    if (!previous.IsNull() && entered.Value()) {
        // 회수할 수 없으면 지운 노드가 회수 대기로 남는다(DestroyActorsRecorded와 같다).
        if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access());
            !collectable) {
            return Out::Failure(collectable.Error());
        }

        if (auto deleted = DeleteRecorded(history, world, previousActor,
                                          detail::SubtreeRecord::Roots::LevelScript);
            !deleted) {
            return Out::Failure(deleted.Error());
        }
    } else if (!previous.IsNull()) {
        history.MarkPackages(previousActor);
        MarkAttachmentNeighbors(history, world, previousActor);
    }

    if (!creates && entered.Value()) {
        return Out::Success(ObjectHandle{});
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Out::Failure(reserved.Error());
        }
    }

    auto made = world.SetLevelScript(level, scriptClass);
    if (!made) {
        if (!previous.IsNull() && !entered.Value()) {
            // 앞에서 표시한 패키지가 다음 변경의 알림에 섞이지 않게 지금 알린다.
            history.NoteUnrecorded();
        }

        return made;
    }

    if (!entered.Value()) {
        // 지운 Actor 아래 일반 하위 객체의 있음 고정을 놓는다(DestroyActorsRecorded와 같다).
        history.RefreshAllPins();
    }

    if (!creates) {
        // 기록 없이 지웠다.
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "Level script #{Slot} was removed outside a transaction; it cannot be "
                         "undone",
                         previous.slot);
        }

        history.NoteUnrecorded();
        return made;
    }

    const ObjectHandle actors[] = {made.Value()};
    if (auto recorded = RecordSpawnedActors(history, world, reservation, entered.Value(), actors,
                                            detail::SubtreeRecord::Roots::LevelScript);
        !recorded) {
        return Out::Failure(recorded.Error());
    }

    return made;
}

Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor, TypeId type) noexcept {
    return AddComponentRecorded(history, world, actor, type, ComponentCreateOptions{});
}

Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor, TypeId type,
                                          const ComponentCreateOptions& options) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    const bool rootless = HasNoRoot(world, actor);
    ReservedRecord reservation(history);
    ReservedRecord rootReservation(history);
    if (entered.Value()) {
        if (auto reserved = ReserveAddedComponent(reservation, rootReservation, rootless);
            !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto added = world.AddComponent(actor, type, options);
    if (!added) {
        return added;
    }

    return RecordAddedComponent(history, world, reservation, rootReservation, entered.Value(),
                                rootless, actor, added.Value());
}

Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor, TypeId type,
                                          const ComponentPrepare& prepare) noexcept {
    // prepare 없는 추가는 다른 오버로드다(아무것도 바꾸지 않는다).
    if (prepare.function == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    const bool rootless = HasNoRoot(world, actor);
    ReservedRecord reservation(history);
    ReservedRecord rootReservation(history);
    if (entered.Value()) {
        if (auto reserved = ReserveAddedComponent(reservation, rootReservation, rootless);
            !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto added = world.AddComponentDeferred(actor, type);
    if (!added) {
        return added;
    }

    const ObjectHandle component = added.Value();
    Result<ObjectHandle> finished = Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    if (auto prepared = PrepareAddedComponent(history, world, component, prepare); prepared) {
        finished = RecordAddedComponent(history, world, reservation, rootReservation,
                                        entered.Value(), rootless, actor, component);
    } else {
        DeleteUnrecordedComponent(history, world, component);
        finished = Result<ObjectHandle>::Failure(prepared.Error());
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    return finished;
}

Result<void> AddComponentsRecorded(TransactionHistory& history, World& world,
                                   Span<const ComponentAdd> adds,
                                   Span<ObjectHandle> added) noexcept {
    if (adds.IsEmpty() || adds.Size() != added.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < adds.Size(); ++index) {
        added[index] = ObjectHandle{};
        if (adds[index].prepare.function == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    for (const ComponentAdd& add : adds) {
        if (HasNoRoot(world, add.actor)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    usize count = 0;
    Result<void> done = Result<void>::Success();
    while (count < adds.Size() && done) {
        const ComponentAdd& add = adds[count];
        auto component = world.AddComponentDeferred(add.actor, add.type);
        if (!component) {
            done = Result<void>::Failure(component.Error());
            break;
        }

        added[count++] = component.Value();
        done = PrepareAddedComponent(history, world, component.Value(), add.prepare);
    }

    if (done) {
        done = RecordAddedComponents(history, world, reservation, entered.Value(), added);
    } else {
        for (usize index = 0; index < count; ++index) {
            DeleteUnrecordedComponent(history, world, added[index]);
        }
    }

    if (!done) {
        for (ObjectHandle& component : added) {
            component = ObjectHandle{};
        }
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    return done;
}

Result<void> DestroyComponentsRecorded(TransactionHistory& history, World& world,
                                       Span<const ObjectHandle> components) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (components.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> sorted(allocator);
    if (auto copied = sorted.TryAppend(components); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    for (usize index = 0; index < sorted.Size(); ++index) {
        const ObjectHandle component = sorted[index];
        if (index > 0 && sorted[index - 1] == component) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이 World의 Component여야 하고(아니면 그 오류) 파괴 대기(소유 Actor 포함)가 아니어야 한다.
        auto state = world.GetComponentState(component);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        if (state.Value() == ComponentState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 선언 subobject와 루트는 지우지 않는다(UE도 Instance Component만 — 되살리기가
        // subobject 필드·rootComponent를 되돌리지 않는다, 17.11절 c3).
        auto origin = world.Objects().GetOrigin(world.Access(), component);
        if (!origin) {
            return Result<void>::Failure(origin.Error());
        }

        auto owner = world.With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto rootComponent = world.With<Actor>(
            owner.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
        if (!rootComponent) {
            return Result<void>::Failure(rootComponent.Error());
        }

        if (origin.Value() == ObjectOrigin::ClassSubobject || rootComponent.Value() == component) {
            Log::Warning(LogEditorBackend,
                         "Component #{Slot} is the root or a class-declared component of its "
                         "actor; only components added to the instance can be deleted",
                         component.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (!entered.Value()) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} component(s) were deleted outside a transaction; they cannot be "
                         "undone",
                         components.Size());
        }

        UnrecordedChange note(history);
        note.changed = true;
        history.MarkPackages(components);
        detail::AttachRecord scratch(allocator, world);
        const Result<void> promoted =
            PromoteForComponentDelete(world, components, scratch, allocator);
        // 승격한 자식·부모(다른 Actor·Level일 수 있다)의 패키지를 둔다(실패해도 바뀐 것까지).
        history.MarkStepPackages(scratch);
        if (!promoted) {
            return Result<void>::Failure(promoted.Error());
        }

        for (const ObjectHandle component : components) {
            if (auto destroyed = world.DestroyComponent(component); !destroyed) {
                history.RefreshAllPins();
                return destroyed;
            }
        }

        // 지운 Component 아래 일반 하위 객체의 있음 고정을 놓는다(40.13절 3).
        history.RefreshAllPins();
        return Result<void>::Success();
    }

    return DeleteRecorded(history, world, components, detail::SubtreeRecord::Roots::Component);
}

Result<ObjectHandle> NewSubobjectRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle outer, TypeId type,
                                          StringView name) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    if (name.IsEmpty()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 장부 형은 World API로만 만든다(40.13절 1 — 장부 밖에서 만들면 World가 모른다).
    auto ledger = detail::IsWorldLedgerType(world, type);
    if (!ledger) {
        return Result<ObjectHandle>::Failure(ledger.Error());
    }

    if (ledger.Value()) {
        Log::Warning(LogEditorBackend,
                     "A subobject cannot be an actor, component or level; create it with "
                     "SpawnActorRecorded or AddComponentRecorded");
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }

    if (auto placed = detail::CheckSubobjectPlace(world, outer); !placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    // 만든 객체는 기록이 있음 고정으로 쥘 때까지 이 RootRef가 살린다. 형이 선언한 subobject도 같은
    // 생성 트랜잭션에서 만든다(UE NewObject가 생성자에서 CreateDefaultSubobject를 부르는 것과 같다
    // — SpawnActor·graph 복원과 같은 경로).
    RootRef<Object> created;
    {
        ObjectAccessScope scope(world.Access());
        ConstructionContext construction(world.Objects(), world.Access());
        auto made = construction.Create<Object>(type, outer, name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        ObjectHandle parts[MaxClassSubobjects];
        if (auto declared = construction.CreateDeclaredSubobjects(made.Value(), parts); !declared) {
            return Result<ObjectHandle>::Failure(declared.Error());
        }

        auto committed = construction.Commit();
        if (!committed) {
            return Result<ObjectHandle>::Failure(committed.Error());
        }

        created = Move(committed.Value());
    }

    const ObjectHandle object = created.Handle();
    const ObjectHandle createdObject[] = {object};
    if (!entered.Value()) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "Subobject #{Slot} was created outside a transaction; it cannot be undone",
                         object.slot);
        }

        history.MarkPackages(createdObject);
        history.NoteUnrecorded();
        return Result<ObjectHandle>::Success(object);
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Spawn,
                                                          detail::SubtreeRecord::Roots::Subobject);
    Result<void> recorded =
        made ? made.Value()->AddRoot(object) : Result<void>::Failure(made.Error());
    if (recorded) {
        // 있음 고정을 쥔다(Describe — 40.13절 3).
        recorded = made.Value()->DescribePresent();
    }

    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2 재검토) — 만든 객체를
    // 버린다.
    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Creating subobject #{Slot} could not be recorded ({Error}); the subobject is "
                     "discarded",
                     object.slot, ErrorCodeName(recorded.Error()));
        history.MarkPackages(createdObject);
        if (auto discarded = world.Objects().Discard(world.Access(), object); !discarded) {
            Log::Error(LogEditorBackend,
                       "Unrecorded subobject #{Slot} could not be discarded ({Error}); it stays "
                       "and cannot be undone",
                       object.slot, ErrorCodeName(discarded.Error()));
        }

        history.NoteUnrecorded();
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return Result<ObjectHandle>::Success(object);
}

Result<void> DestroySubobjectsRecorded(TransactionHistory& history, World& world,
                                       Span<const ObjectHandle> objects) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (objects.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> sorted(allocator);
    if (auto copied = sorted.TryAppend(objects); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    Array<ObjectHandle> nodes(allocator);
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (index > 0 && sorted[index - 1] == sorted[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto checked = CheckSubobjectRoot(world, sorted[index], nodes); !checked) {
            return checked;
        }
    }

    // 한 루트가 다른 루트 안이면 그 루트의 스냅샷이 이미 담는다 — 호출자 목록 오류다.
    for (const ObjectHandle object : sorted) {
        if (IsNestedIn(world, object, sorted.View())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!entered.Value()) {
        // 기록 없는 삭제는 바깥 참조를 끊을 기록이 없다 — 남기면 Discard된 handle을 가리키게 되므로
        // 받지 않는다(40.13절 1).
        if (auto outside = CheckNoOutsideReferrers(allocator, world, sorted.View()); !outside) {
            return outside;
        }

        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} subobject(s) were deleted outside a transaction; they cannot be "
                         "undone",
                         objects.Size());
        }

        UnrecordedChange note(history);
        note.changed = true;
        history.MarkPackages(objects);
        usize discardedCount = 0;
        for (const ObjectHandle object : objects) {
            if (auto discarded = world.Objects().Discard(world.Access(), object); !discarded) {
                Log::Error(LogEditorBackend,
                           "Subobject #{Slot} could not be deleted ({Error}); {Count} of {Total} "
                           "were deleted",
                           object.slot, ErrorCodeName(discarded.Error()), discardedCount,
                           objects.Size());
                history.RefreshAllPins();
                return discarded;
            }

            ++discardedCount;
        }

        // 생성 기록의 있음 고정이 지운 루트를 쥐고 있으면 놓는다(40.13절 3).
        history.RefreshAllPins();
        return Result<void>::Success();
    }

    return DeleteRecorded(history, world, objects, detail::SubtreeRecord::Roots::Subobject);
}

Result<void> AttachRecorded(TransactionHistory& history, World& world, ObjectHandle child,
                            ObjectHandle parent, const AttachmentRules& rules,
                            StringView socket) noexcept {
    if (auto live = CheckLiveScene(world, parent); !live) {
        return live;
    }

    return ChangeAttachment(history, world, child, [&](detail::AttachRecord& record) noexcept {
        return record.Attach(child, parent, rules, socket);
    });
}

Result<void> DetachRecorded(TransactionHistory& history, World& world, ObjectHandle child,
                            AttachmentRule rule) noexcept {
    return ChangeAttachment(history, world, child, [&](detail::AttachRecord& record) noexcept {
        return record.Detach(child, rule);
    });
}

} // namespace rocks::editor
