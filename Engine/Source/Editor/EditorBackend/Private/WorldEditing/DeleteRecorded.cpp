#include "DeleteRecorded.h"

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

// World 장부 간선 필드 수다(Level actors·levelScript, Actor components·rootComponent).
constexpr usize LedgerFieldCount = 4;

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
// 부모(바깥 또는 다른 삭제 루트)에 붙어 있으면 떼고, 삭제 집합 밖 자식을 뗀다.
Result<void> DetachForActorDelete(World& world, const DeleteContext& context,
                                  AttachRecord& attachments, Allocator& allocator) noexcept {
    Array<ObjectHandle> children(allocator);
    for (const RootNode& node : context.nodes) {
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
            if (RootOf(context.nodes, child) != OutsideRoots) {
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

Result<void> DeleteRecorded(TransactionHistory& history, World& world,
                            Span<const ObjectHandle> roots, SubtreeRecord::Roots kind) noexcept {
    // 삭제 집합(노드 → 루트 번호)이다.
    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> nodes(allocator);
    Array<RootNode> doomed(allocator);
    for (usize root = 0; root < roots.Size(); ++root) {
        const usize start = nodes.Size();
        if (auto collected = world.CollectSubtree(roots[root], nodes); !collected) {
            return collected;
        }

        if (auto reserved = doomed.TryReserve(nodes.Size()); !reserved) {
            return reserved;
        }

        for (usize index = start; index < nodes.Size(); ++index) {
            (void)doomed.TryPushBack(RootNode{nodes[index], static_cast<uint32>(root)});
        }
    }

    algo::Sort(doomed.View(), [](const RootNode& left, const RootNode& right) noexcept {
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

    SubtreeRecord* recordView = nullptr;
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

    auto made = UniquePtr<SubtreeRecord>::TryMake(allocator, allocator, world,
                                                  SubtreeRecord::Kind::Destroy, kind);
    if (!made) {
        return fail(made.Error());
    }

    SubtreeRecord& record = *made.Value();
    recordView = &record;
    for (const ObjectHandle root : roots) {
        if (auto added = record.AddRoot(root); !added) {
            return fail(added.Error());
        }
    }

    // 일반 하위 객체는 부착이 없다(40.13절 1).
    Result<void> attached = Result<void>::Success();
    if (kind == SubtreeRecord::Roots::Actor || kind == SubtreeRecord::Roots::LevelScript) {
        attached = DetachForActorDelete(world, context, record.Attachments(), allocator);
    } else if (kind == SubtreeRecord::Roots::Component) {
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

} // namespace rocks::editor::detail
