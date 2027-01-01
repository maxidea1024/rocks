#include "PrefabNodeJudge.h"

#include <Core/Diagnostics/Log.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabNodeJudge{"Prefab"};

} // namespace

Result<void> JudgePrefabNodes(World& world, const ObjectAccessContext& access,
                              Span<const GraphNodeTableEntry> table, Span<const ObjectHandle> nodes,
                              Array<TypeLease>& expected, Array<uint8>& alive) noexcept {
    ObjectRegistry& registry = world.Objects();
    if (!alive.TryResize(table.Size()) || !expected.TryResize(table.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < table.Size(); ++node) {
        alive[node] = 0;
        const GraphNodeTableEntry& entry = table[node];
        // 원형 노드 타입: 선언 subobject는 소유 노드 타입(앞 노드 — 이미 정했다)의 표에서 찾는다.
        TypeId type = entry.type;
        if (entry.kind == GraphNodeKindDeclaredSubobject) {
            type = TypeId{};
            const TypeSchema& owner = expected[entry.outer - 1].Schema();
            for (const SubobjectSchema& subobject : owner.subobjects) {
                if (subobject.id == entry.subobject) {
                    type = subobject.type;
                    break;
                }
            }

            // 해석한 뒤에 스크립트를 다시 올려 선언이 사라졌고 원형을 정리하지 못했다(Docs/Design/
            // Prefab/39-VanishedSubobjects.ko.md 16.46.2절 V8).
            if (type == TypeId{}) {
                Log::Error(LogPrefabNodeJudge,
                           "Prefab node {Node} is a class subobject that its class no longer "
                           "declares; open the level again before editing this prefab instance",
                           node);
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }

        auto lease = registry.AcquireRegisteredType(access, type);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        expected[node] = Move(lease.Value());
        const ObjectHandle handle = nodes[node];
        if (handle.IsNull()) {
            continue;
        }

        if (handle.registry != registry.HandleDomain()) {
            Log::Error(LogPrefabNodeJudge, "Prefab node {Node} belongs to another registry", node);
            return Result<void>::Failure(ErrorCode::WrongContext);
        }

        // Registry 생존(Alive)은 Resolve가 판정한다(Registry 파괴 요청도 지운 노드다).
        auto borrowed = registry.Resolve<Object>(access, handle);
        if (!borrowed) {
            if (borrowed.Error() == ErrorCode::StaleHandle ||
                borrowed.Error() == ErrorCode::Destroyed) {
                continue;
            }

            return Result<void>::Failure(borrowed.Error());
        }

        // Outer 노드를 지웠으면 그 자손도 지운 노드다(정리 전 같은 프레임 — Outer가 앞 노드).
        const uint32 outer = entry.outer;
        if (outer != 0 && alive[outer - 1] == 0) {
            continue;
        }

        auto live = registry.AcquireType(access, handle);
        if (!live) {
            return Result<void>::Failure(live.Error());
        }

        if (!(live.Value().Schema().id == expected[node].Schema().id)) {
            Log::Error(LogPrefabNodeJudge,
                       "Prefab node {Node} type differs from the archetype node", node);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // World 파괴 요청(프레임 끝 정리 전)도 지운 노드다 — 같은 프레임 판정이 삭제를 잃지 않게.
        if (live.Value().IsNativeA(NativeTypeKey<Actor>())) {
            auto state = world.GetActorState(handle);
            if (!state) {
                return Result<void>::Failure(state.Error());
            }

            if (state.Value() == ActorState::PendingDestroy) {
                continue;
            }
        } else if (live.Value().IsNativeA(NativeTypeKey<Component>())) {
            auto state = world.GetComponentState(handle);
            if (!state) {
                return Result<void>::Failure(state.Error());
            }

            if (state.Value() == ComponentState::PendingDestroy) {
                continue;
            }
        }

        // 원형 안 노드는 원형 Outer 아래에 있어야 한다(다른 노드로 옮긴 노드는 PF5 편집 World
        // 모드 — 제자리 노드로 조용히 다루지 않는다).
        if (outer != 0) {
            auto actual = registry.GetOuter(access, handle);
            if (!actual) {
                return Result<void>::Failure(actual.Error());
            }

            if (!(actual.Value() == nodes[outer - 1])) {
                Log::Error(LogPrefabNodeJudge,
                           "Prefab node {Node} moved away from its archetype outer", node);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        alive[node] = 1;
    }

    return Result<void>::Success();
}

} // namespace rocks::prefab_editor_detail
