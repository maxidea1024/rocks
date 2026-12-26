#pragma once

#include "GameplayStateTreeTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Text/StringBuilder.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <GameplayStateTree/StateTreeComponent.generated.h>
#include <GameplayStateTree/StateTreeComponent.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.generated.h>
#include <StateTree/Conditions/StateTreeCompareIntCondition.h>
#include <StateTree/Conditions/StateTreeCompareIntConditionInstanceData.generated.h>
#include <Tags/NativeTag.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagDictionaryBuilder.h>

// StateTreeComponent 에셋 시험 공용 도움이다(Docs/Design/StateTree 12.7절, SR6c): 쿠킹한 tree
// 에셋들(CookedTrees)을 로드하는 World(AssetBrainScene).
namespace rocks::gameplay_state_tree_test {

using state_tree_parameter_test::BagField;
using state_tree_parameter_test::MakeValueBag;

inline constexpr uint64 CookedContextHigh = 0x475354434f4f4bull; // "GSTCOOK"

// tree 번호다(TreeIdBase 위 — 매니페스트는 id 오름차순).
inline constexpr uint64 GuardTree = 1;
inline constexpr uint64 CallerTree = 2;
inline constexpr uint64 ArcherTree = 3;
inline constexpr uint64 ForeignTree = 4;
// StateTree가 아닌 에셋의 번호다.
inline constexpr uint64 OtherAsset = 5;
inline constexpr uint64 BrokenTree = 6;
inline constexpr uint64 BrokenCallerTree = 7;
// 매니페스트에 없는 번호다.
inline constexpr uint64 MissingTree = 0x3f;

// Value가 이 값 이상이면 High, 아니면 Low다. 에셋의 기본값은 Low 쪽이다.
inline constexpr int32 HighValue = 20;
inline constexpr int32 DefaultValue = 1;

inline AssetId TreeAsset(uint64 id) noexcept {
    return asset_test::FixedId(state_tree_test::TreeIdBase + id);
}

// C++ 태그와 시험 태그(Game.Mode.Fight, Other)가 있고 C++ 태그를 결합한 사전이다.
struct SharedTags {
    SharedTags() noexcept : dictionary(allocator) {
        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<256> report(allocator);
        ready = builder.TryAddRegisteredNatives().IsOk() &&
                builder
                    .TryAddText(R"({ tags: [ { name: "Game.Mode.Fight" }, { name: "Other" } ] })",
                                "GameplayStateTreeTests.json5")
                    .IsOk() &&
                builder.TryBuild(dictionary, report).IsOk() &&
                tags::BindNativeTags(dictionary).bound;
    }

    ~SharedTags() noexcept {
        tags::UnbindNativeTags(dictionary);
    }

    SharedTags(const SharedTags&) = delete;
    SharedTags& operator=(const SharedTags&) = delete;

    tags::Tag Of(StringView name) const noexcept {
        tags::Tag tag;
        tag.id = dictionary.IdOf(dictionary.Find(name));
        return tag;
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    bool ready = false;
};

// 쿠킹하는 에셋들의 판이다. 다시 저장하는 시험이 내용을 바꾼다.
struct TreeVersion {
    // High로 들어가는 가장 작은 Value다.
    int32 highValue = HighValue;
    // Archer를 상태 없이 만든다. 그러면 template을 만들지 못한다.
    bool emptyArcher = false;
    // Archer를 컴포넌트 스키마가 아닌 tree로 만든다.
    bool foreignArcher = false;
    // BrokenCaller가 Broken 대신 Guard를 부른다.
    bool workingCaller = false;
    // BrokenCaller의 Call에 태그 Game.Mode.Fight를 단다.
    bool taggedCaller = false;
    // 뒤에 다시 저장할 수 있게 띄운다.
    bool refreshable = false;
};

// 쿠킹한 에셋들이다. 전역 매개변수 Value의 기본값은 DefaultValue다.
//   Guard: Root{High[Value >= HighValue], Low}
//   Caller: Root{Call(태그 Game.Mode.Fight) → Guard, Fallback}
//   Archer: Bow{High[Value >= HighValue], Low}
//   Foreign: 컴포넌트 스키마가 아닌 tree
//   Broken: 상태가 없어 template을 만들지 못하는 tree
//   BrokenCaller: Root{Call → Broken, Fallback}
struct CookedTrees : ActorTree {
    explicit CookedTrees(const SharedTags& tags, const TreeVersion& made = {}) noexcept
        : ActorTree(GeneratedType<StateTreeComponentSchema>::Id(), PackageKind::Cooked),
          guard(tree), cooked(scene.env, CookedContextHigh), version(made) {
        cooked.refreshable = version.refreshable;
        ready = ready && AddChoice(root);
        const ObjectHandle caller = AddCaller(CallerTree, guard, tags.Of("Game.Mode.Fight"));
        AddArcher();
        tree = scene.Tree(ForeignTree);
        ready = ready && AddLeaf(Root("Root"), "Leaf") && AddOther();
        const ObjectHandle broken = Open(BrokenTree);
        ready = ready &&
                !AddCaller(BrokenCallerTree, version.workingCaller ? guard : broken,
                           version.taggedCaller ? tags.Of("Game.Mode.Fight") : tags::Tag{})
                     .IsNull() &&
                Publish();
        tree = caller;
    }

    ObjectHandle guard;
    test::ai_cooked::AiCookedScene cooked;
    TreeVersion version;

private:
    // 컴포넌트 스키마를 단 새 에셋을 만들고, 뒤이어 만드는 것이 거기 들어가게 한다.
    ObjectHandle Open(uint64 id) noexcept {
        tree = scene.Tree(id);
        ready = ready && !tree.IsNull() && UseSchema(GeneratedType<StateTreeComponentSchema>::Id());
        return tree;
    }

    void AddArcher() noexcept {
        if (version.foreignArcher) {
            tree = scene.Tree(ArcherTree);
            ready = ready && AddLeaf(Root("Bow"), "Leaf");
            return;
        }

        static_cast<void>(Open(ArcherTree));
        ready = ready && (version.emptyArcher || AddChoice(Root("Bow")));
    }

    // Root{Call(태그 tag) → target, Fallback}인 에셋 id를 만든다(실패하면 null).
    ObjectHandle AddCaller(uint64 id, ObjectHandle target, tags::Tag tag) noexcept {
        static_cast<void>(Open(id));
        const ObjectHandle top = Root("Root");
        const ObjectHandle call = scene.State(tree, "Call", StateTreeStateType::LinkedAsset);
        ready = ready && !top.IsNull() && Point(call, target) && scene.AddChild(top, call) &&
                AddLeaf(top, "Fallback");
        if (!ready) {
            return {};
        }

        Get<StateTreeState>(call)->tag = tag;
        return tree;
    }

    bool AddLeaf(ObjectHandle parent, StringView name) noexcept {
        const ObjectHandle state = Child(parent, name);
        return !state.IsNull() && !Task(state, "T").IsNull();
    }

    // parent 아래에 전역 매개변수 Value로 고르는 High와 Low를 둔다.
    bool AddChoice(ObjectHandle parent) noexcept {
        const Guid globals = state_tree_parameter_test::AddGlobals(*this, DefaultValue);
        const ObjectHandle high = Child(parent, "High");
        const ObjectHandle node = scene.Node<StateTreeCompareIntCondition>(tree, "N");
        auto* const condition = Get<StateTreeCompareIntCondition>(node);
        if (globals == Guid{} || high.IsNull() || condition == nullptr ||
            !scene.AddEnterCondition(high, node)) {
            return false;
        }

        condition->comparison = StateTreeComparisonOperator::GreaterOrEqual;
        condition->instance.right = version.highValue;
        return state_tree_parameter_test::Link(
                   *this, globals, state_tree_parameter_test::BagValue(), condition->id,
                   FieldSegment<StateTreeCompareIntConditionInstanceData>(*this, "left")) &&
               !Task(high, "T").IsNull() && AddLeaf(parent, "Low");
    }

    bool Point(ObjectHandle state, ObjectHandle target) noexcept {
        return !state.IsNull() &&
               asset_test::WithBorrow<StateTreeState>(
                   scene.registry, state, [&](StateTreeState& data) noexcept {
                       return scene.registry
                           .SetReference(scene.access, state, data.linkedAsset, target)
                           .IsOk();
                   });
    }

    bool AddOther() noexcept {
        auto made =
            NewPackage(scene.registry, scene.access, TreeAsset(OtherAsset), PackageKind::Cooked);
        if (!made) {
            return false;
        }

        const ObjectHandle package = made.Value().Handle();
        return scene.packages.TryPushBack(Move(made.Value())).IsOk() &&
               !asset_test::Make<asset_test::TestAsset>(scene.registry, asset_test::TestAssetType(),
                                                        package, "")
                    .IsNull();
    }

    bool Publish() noexcept {
        for (usize index = 0; index < scene.packages.Size(); ++index) {
            if (!cooked.Add(Move(scene.packages[index]),
                            state_tree_test::TreeIdBase + GuardTree + index)) {
                return false;
            }
        }

        return cooked.Publish();
    }
};

// data의 활성 경로가 path인지다. 상태 이름은 저마다의 에셋에서 읽는다. 다르면 실제 경로를 시험
// 실패로 남긴다.
inline bool ActivePathIs(const StateTreeInstanceData& data, StringView path) noexcept {
    char message[state_tree_exec_test::ActivePathBytes];
    FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
    const StateTreeActiveStates& active = data.ExecutionState().activeStates;
    for (uint32 index = 0; index < active.Num(); ++index) {
        const StateTreeTemplate* const templ = data.TemplateOf(active.TreeOf(index));
        if (index != 0) {
            text.Append(".");
        }

        text.Append(templ != nullptr ? templ->StateName(active[index].state) : StringView("?"));
    }

    if (text.View() == path) {
        return true;
    }

    message[text.View().ByteCount()] = 0;
    test::RecordFailure(message, __FILE__, __LINE__);
    return false;
}

// 쿠킹한 에셋들과 그것을 로드하는 World다.
struct AssetBrainScene {
    // 로드 중에 끝난 요청의 통지 함수는 엔진보다 오래 사는 AssetManager가 쥔다. 그래서 엔진
    // 메모리도 에셋 쪽 allocator에서 받는다.
    explicit AssetBrainScene(const TreeVersion& version = {}) noexcept
        : installed(logs.logs), trees(tags, version), world(&trees.scene.env.allocator) {
    }

    bool Open() noexcept {
        world.config.sharedTags = &tags.dictionary;
        return tags.ready && trees.ready && world.Start(*trees.cooked.manager).IsOk();
    }

    // id를 가리키는 참조다. value가 있으면 전역 매개변수 Value를 그것으로 바꾼다.
    bool Refer(uint64 id, StateTreeSoftReference& out, const int32* value = nullptr) noexcept {
        if (!out.asset.TryAssign(TreeAsset(id), StringView())) {
            return false;
        }

        return value == nullptr || (MakeValueBag(trees, *value, out.parameters) &&
                                    out.parameterOverrides.TryPushBack(BagField(0)).IsOk());
    }

    // 새 Actor에 컴포넌트를 붙이고, 등록하기 전에 setup(component)를 부른다.
    template <class Setup>
    bool Spawn(Setup&& setup) noexcept {
        auto spawned = world.Current().SpawnActorDeferred<Actor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world.Current().AddComponent<StateTreeComponent>(actor);
        if (!added) {
            return false;
        }

        brain = added.Value();
        return On(setup) && world.Current().FinishSpawning(actor).IsOk();
    }

    // id를 돌리는 Actor를 만든다.
    bool SpawnTree(uint64 id, const int32* value = nullptr) noexcept {
        return Spawn([&](StateTreeComponent& component) noexcept {
            StateTreeSoftReference reference(world.allocator);
            return Refer(id, reference, value) && component.SetStateTreeReference(reference).IsOk();
        });
    }

    // 상태 태그 tag의 에셋을 id로 바꾼다.
    bool Override(StringView tag, uint64 id, const int32* value = nullptr) noexcept {
        return On([&](StateTreeComponent& component) noexcept {
            StateTreeSoftReference reference(world.allocator);
            return Refer(id, reference, value) &&
                   component.AddLinkedStateTreeOverride(tags.Of(tag), reference).IsOk();
        });
    }

    template <class Action>
    bool On(Action&& action) noexcept {
        auto result = world.Current().With<StateTreeComponent>(brain, action);
        return result && result.Value();
    }

    void Start() noexcept {
        CHECK(world.Current().With<StateTreeComponent>(
            brain, [](StateTreeComponent& component) noexcept { component.StartLogic(); }));
    }

    bool Running() noexcept {
        return On([](StateTreeComponent& component) noexcept { return component.IsRunning(); });
    }

    bool Pending() noexcept {
        return On([](StateTreeComponent& component) noexcept { return component.IsLoadPending(); });
    }

    bool PathIs(StringView path) noexcept {
        return On([&](StateTreeComponent& component) noexcept {
            return ActivePathIs(component.InstanceData(), path);
        });
    }

    void Stop() noexcept {
        CHECK(world.Current().With<StateTreeComponent>(
            brain, [](StateTreeComponent& component) noexcept { component.StopLogic("test"); }));
    }

    // 에셋 id를 version의 내용으로 다시 저장하고 새 판의 로드를 끝낸다.
    bool Refresh(const CookedTrees& version, uint64 id) noexcept {
        if (!version.ready ||
            !trees.cooked.Save(version.cooked, state_tree_test::TreeIdBase + id)) {
            return false;
        }

        world.Loader()->RequestChangedAssets();
        return world.Loader()->Stats().refreshing != 0 && Settle() &&
               world.Loader()->Stats().refreshing == 0;
    }

    // slot이 쥔 에셋 객체다. 판마다 다르다.
    ObjectHandle Held(uint32 slot = ComponentStateTreeAssetSlot) noexcept {
        const AssetLease* const lease = world.Loader()->FindLease(brain, slot);
        return lease != nullptr ? lease->Object() : ObjectHandle{};
    }

    // slot의 로드가 아직 끝나지 않았는지다.
    bool Waits(uint32 slot) noexcept {
        return world.Loader()->IsPending(brain, slot);
    }

    // 로드를 끝내고 두 frame을 돈다.
    bool Settle() noexcept {
        return trees.cooked.Settle() && world.engine->RunFrame() && world.engine->RunFrame();
    }

    state_tree_test::TreeLogs logs;
    LogInstallScope installed;
    SharedTags tags;
    CookedTrees trees;
    test::ai_cooked::AiAssetWorld world;
    ObjectHandle actor;
    ObjectHandle brain;
};

} // namespace rocks::gameplay_state_tree_test
