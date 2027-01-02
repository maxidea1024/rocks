#pragma once

#include <Object/ConstructionContext.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include <TestSupport/Test.h>
#include <World/VanishedComponents.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>

// 추적 인스턴스를 없애고 되살리는 시험의 공용 도구다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.17절 PF10b2).
namespace rocks::prefab_removed_test {

struct ImportEverything final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

// 없앤 인스턴스 하나와 그 객체의 그래프다(편집기 기록의 몫을 시험이 맡는다).
struct RemovedScene {
    RemovedScene(Allocator& memory, World& target, PrefabWorld& instances,
                 TypeRegistry& registry) noexcept
        : allocator(memory), world(target), prefabs(instances), types(registry), bytes(memory),
          nodes(memory), rootNodes(memory), imports(memory), importTypes(memory), state(memory) {
    }

    // id의 살아 있는 Actor를 모두 담고 없앤 뒤 정리하고 회수한다.
    Result<void> Remove(PrefabInstanceId id) noexcept {
        const PrefabInstanceRecord* record = prefabs.FindInstance(id);
        CHECK(record != nullptr);
        nodes.Clear();
        rootNodes.Clear();
        imports.Clear();
        importTypes.Clear();
        for (const ObjectHandle actor : record->actors) {
            if (world.GetActorLedgerInstance(actor) != id.slot) {
                continue;
            }

            CHECK(rootNodes.TryPushBack(static_cast<uint32>(nodes.Size())));
            CHECK(world.CollectSubtree(actor, nodes));
        }

        ImportEverything hooks;
        ObjectGraphSaveOptions options;
        options.externals = GraphExternalPolicy::Admit;
        options.weakExternals = GraphWeakExternalPolicy::Import;
        options.writeNodeTable = true;
        options.hooks = &hooks;
        auto saved =
            SaveObjectGraphSet(allocator, world.Objects(), world.Access(), nodes.View(), options);
        if (!saved) {
            return Result<void>::Failure(saved.Error());
        }

        for (const GraphExternal& external : saved.Value().Externals()) {
            CHECK(imports.TryPushBack(external.target));
            CHECK(importTypes.TryPushBack(external.type));
        }

        bytes = saved.Value().TakeBytes();
        if (auto removed = prefabs.RemoveInstance(id, hold, state); !removed) {
            return removed;
        }

        return Clean();
    }

    Result<void> Clean() noexcept {
        if (auto settled = world.Settle(); !settled) {
            return settled;
        }

        auto collected = world.Objects().Collect(world.Access());
        return collected ? Result<void>::Success() : Result<void>::Failure(collected.Error());
    }

    // 객체를 같은 handle로 만들어 공개한다. skip은 만들지 않을 노드 표지다(비면 모두 만든다).
    Result<void> Revive(Array<RootRef<Object>>& held, Span<const uint8> skip = {}) noexcept {
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return Result<void>::Failure(permit.Error());
        }

        ObjectAccessScope scope(world.Access());
        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return Result<void>::Failure(context.Error());
        }

        ConstructionContext& transaction = *context.Value();
        if (auto revive = transaction.ReviveFrom(hold); !revive) {
            return revive;
        }

        ObjectGraphLoadOptions options;
        options.skipNodes = skip;
        // 편집기의 되살리기와 같다. 없는 동안 클래스가 잃은 부분은 만들지 않고 자리를 옮긴다.
        options.skipMissingSubobjects = true;
        ObjectGraphStage stage(allocator, world.Objects(), types, world.Access(), options);
        ObjectGraphInput input;
        input.bytes = bytes.View();
        input.importTypes = importTypes.View();
        if (auto valid = stage.Validate(input); !valid) {
            return valid;
        }

        if (auto created = stage.CreateObjects(transaction); !created) {
            return created;
        }

        if (auto applied = stage.ApplyFields(transaction, imports.View()); !applied) {
            return applied;
        }

        if (auto checked = stage.CheckRequired(transaction); !checked) {
            return checked;
        }

        if (auto placed = RelocateVanishedComponents(allocator, transaction, bytes.View(),
                                                     stage.Nodes(), imports.View());
            !placed) {
            return placed;
        }

        if (auto joined =
                world.PrepareActorCluster(transaction, state.record->level, stage.Nodes());
            !joined) {
            return joined;
        }

        Array<ObjectHandle> roots(allocator);
        for (const uint32 node : rootNodes) {
            if (!stage.Nodes()[node].IsNull() && !roots.TryPushBack(stage.Nodes()[node])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        held.Clear();
        if (auto resized = held.TryResize(roots.Size()); !resized) {
            return resized;
        }

        return transaction.Commit(roots.View(), held.View());
    }

    ErrorCode RestoreError() noexcept {
        Array<RootRef<Object>> held(allocator);
        if (auto revived = Revive(held); !revived) {
            return revived.Error();
        }

        auto restored = prefabs.RestoreInstance(state, held.View());
        return restored ? ErrorCode::None : restored.Error();
    }

    Allocator& allocator;
    World& world;
    PrefabWorld& prefabs;
    TypeRegistry& types;
    Array<uint8> bytes;
    Array<ObjectHandle> nodes;
    // 루트마다 nodes의 위치다.
    Array<uint32> rootNodes;
    Array<ObjectHandle> imports;
    Array<TypeId> importTypes;
    PrefabRemovedInstance state;
    ObjectSlotHold hold;
};

} // namespace rocks::prefab_removed_test
