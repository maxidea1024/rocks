#include <EditorBackend/WorldEditing/StructuralEdits.h>

#include "SubtreeRecord.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

namespace {

// 삭제 루트 번호가 없음(삭제 집합 밖)이다.
constexpr uint32 OutsideDelete = NumericLimits<uint32>::Max();

// World 장부 간선 필드 수다(Level actors, Actor components·rootComponent).
constexpr usize LedgerFieldCount = 3;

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

// 구조 진입 공통 검사다. 기록할지(열린 Transaction 있음)를 돌려준다.
Result<bool> EnterStructural(TransactionHistory& history, World& world) noexcept {
    if (&history.Registry() != &world.Objects()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (world.Kind() != WorldKind::Editor) {
        return Result<bool>::Failure(ErrorCode::Unsupported);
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

// 부착 검사(c3 전까지): 삭제 노드의 부착 자식이 삭제 집합 밖이거나 다른 삭제 루트면 Unsupported다.
Result<void> CheckAttachments(World& world, const DeleteContext& context) noexcept {
    for (const DoomedNode& node : context.nodes) {
        auto inspected = world.With<SceneComponent>(
            node.handle, [&context, &node](SceneComponent& scene) noexcept {
                for (const ObjectHandle child : scene.Children()) {
                    if (RootOf(context, child) == node.root) {
                        continue;
                    }

                    Log::Warning(LogEditorBackend,
                                 "Scene component #{Child} is attached to #{Parent}, which is "
                                 "deleted from a different actor; detach it first (recorded "
                                 "detach comes with component editing)",
                                 child.slot, node.handle.slot);
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }

                return Result<void>::Success();
            });
        if (!inspected && inspected.Error() != ErrorCode::TypeMismatch) {
            return inspected;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                                        const SpawnParams& params) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    auto spawned = world.SpawnActor(type, params);
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actor = spawned.Value();
    if (!entered.Value()) {
        Log::Warning(LogEditorBackend,
                     "Actor #{Slot} was spawned outside a transaction; it cannot be undone",
                     actor.slot);
        return spawned;
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Spawn);
    Result<void> recorded =
        made ? made.Value()->AddRoot(actor) : Result<void>::Failure(made.Error());
    if (recorded) {
        recorded = made.Value()->DescribePresent();
    }

    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = history.RecordStructural(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Spawning actor #{Slot} could not be recorded ({Error}); the actor is deleted",
                     actor.slot, ErrorCodeName(recorded.Error()));
        (void)world.DestroyActor(actor);
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return spawned;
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
        Log::Warning(LogEditorBackend,
                     "{Count} actor(s) were deleted outside a transaction; they cannot be undone",
                     actors.Size());
        for (const ObjectHandle actor : actors) {
            if (auto destroyed = world.DestroyActor(actor); !destroyed) {
                return destroyed;
            }
        }

        return Result<void>::Success();
    }

    // 삭제 집합(노드 → 루트 번호)이다.
    Array<ObjectHandle> nodes(allocator);
    Array<DoomedNode> doomed(allocator);
    for (usize root = 0; root < actors.Size(); ++root) {
        const usize start = nodes.Size();
        if (auto collected = world.CollectSubtree(actors[root], nodes); !collected) {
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
    context.roots = actors.Size();
    context.ledger[0] = FieldIdOf<Level>("actors");
    context.ledger[1] = FieldIdOf<Actor>("components");
    context.ledger[2] = FieldIdOf<Actor>("rootComponent");
    if (auto attached = CheckAttachments(world, context); !attached) {
        return attached;
    }

    // 1단계: 들어오는 강한 참조와 루트 사이 참조를 끊어 기록한다(17.3절).
    if (auto cut = history.CutStrongReferences(nodes.View(), &CutsField, &CutsEdge, &context);
        !cut) {
        return Result<void>::Failure(cut.Error());
    }

    // 3–5단계: 모두 스냅샷 → 모두 파괴 → 정리 → 기록 → 회수.
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Destroy);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    detail::SubtreeRecord& record = *made.Value();
    for (const ObjectHandle actor : actors) {
        if (auto added = record.AddRoot(actor); !added) {
            return added;
        }
    }

    // 파괴 요청이 일부 실패해도 지운 것은 기록한다(남은 Actor는 그대로다). 회수는 기록 뒤다 —
    // RecordStructural이 같은 Transaction 끊기 기록의 고정(끊긴 대상)을 놓아야 회수된다.
    const Result<void> removed = record.Detach();
    const ErrorCode removeError = removed ? ErrorCode::None : removed.Error();
    if (!removed && !record.AnyAbsent()) {
        return Result<void>::Failure(removeError);
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = history.RecordStructural(step); !recorded) {
        // 지운 것을 기록하지 못했다 — 기록으로 되살려 World를 되돌린다.
        if (auto restored = record.RestoreAll(); !restored) {
            Log::Error(LogEditorBackend,
                       "Deleted actors could not be restored after the delete failed to be "
                       "recorded ({Error}); they stay deleted",
                       ErrorCodeName(restored.Error()));
        }

        return Result<void>::Failure(recorded.Error());
    }

    record.Reclaim();
    return removeError == ErrorCode::None ? Result<void>::Success()
                                          : Result<void>::Failure(removeError);
}

} // namespace rocks::editor
