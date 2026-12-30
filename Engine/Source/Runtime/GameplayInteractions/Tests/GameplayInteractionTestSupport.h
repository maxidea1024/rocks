#pragma once

#include <GameplayStateTree/Tests/GameplayStateTreeTestSupport.h>
#include <SmartObjects/Tests/SmartObjectWorldTestSupport.h>

#include <Ai/AiSystem.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Core/Delegate.h>
#include <GameplayInteractions/InteractionAbortContext.generated.h>
#include <GameplayInteractions/InteractionAbortContext.h>
#include <GameplayInteractions/InteractionRunner.h>
#include <GameplayInteractions/InteractionSetup.h>
#include <GameplayInteractions/InteractionSlotUser.generated.h>
#include <GameplayInteractions/InteractionSlotUser.h>
#include <GameplayInteractions/InteractionStateTreeSchema.generated.h>
#include <GameplayInteractions/InteractionStateTreeSchema.h>
#include <GameplayInteractions/StateTreeInteractionBehavior.generated.h>
#include <GameplayInteractions/StateTreeInteractionBehavior.h>
#include <Navigation/NavigationWorldSubsystem.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <SmartObjects/SmartObjectClaimHandle.generated.h>
#include <SmartObjects/SmartObjectEntranceHandle.generated.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>
#include <StateTreeTestFixtures/PropertyRefCallback.h>

// 상호작용 시험의 공용 환경이다(Docs/Design/SmartObject 6.6절): 상호작용 스키마의 StateTree
// (InteractionTree), 그것을 돌리는 정의(InteractionDefinition), 둘을 놓은 게임 World
// (InteractionScene), 자리를 쓰는 Actor(InteractionUser).
namespace rocks::interaction_test {

using namespace gameplay_state_tree_test;
using smart_object_test::At;
using smart_object_test::EventLog;
using smart_object_test::SlotAt;
using state_tree_exec_test::CallsAre;
using state_tree_fixture::ProbeTask;
using state_tree_fixture::PropertyRefCallback;
using state_tree_fixture::TestCall;
using state_tree_test::TreeLogs;

// 이미 없어진 객체의 자리다. 시험은 객체를 이만큼 만들지 않는다.
inline constexpr SmartObjectSlotHandle StaleSlot{SmartObjectHandle{99, 7}, 0};

// StateTree 시험 환경에 GameplayInteractions와 SmartObjects 시험 fixture의 형식을 더한다.
bool RegisterInteractionTypes(ModuleRegistration& modules) noexcept;

// C++ 태그와 시험 태그의 사전이다. 사는 동안 C++ 태그를 이 사전에 묶는다.
struct InteractionTags {
    InteractionTags() noexcept : dictionary(allocator) {
        tags::TagDictionaryBuilder builder(allocator);
        StringBuilder<256> report(allocator);
        ready = builder.TryAddRegisteredNatives().IsOk() &&
                builder
                    .TryAddText(R"({ tags: [ { name: "State.Waiting" }, { name: "State.Shaking" },
                                    { name: "State.Sitting" }, { name: "State.Sitting.Cross" },
                                    { name: "Event.Go" }, { name: "Event.Break" },
                                    { name: "Link.Partner" }, { name: "Link.Partner.Left" },
                                    { name: "Activity.Sit" }, { name: "Activity.Sit.Bench" },
                                    { name: "Activity.Sleep" }, { name: "Entrance.Left" } ] })",
                                "Test.json5")
                    .IsOk() &&
                builder.TryBuild(dictionary, report).IsOk() &&
                tags::BindNativeTags(dictionary).bound;
    }

    ~InteractionTags() {
        tags::UnbindNativeTags(dictionary);
    }

    InteractionTags(const InteractionTags&) = delete;
    InteractionTags& operator=(const InteractionTags&) = delete;

    tags::Tag Tag(StringView name) const noexcept {
        return tags::Tag{dictionary.IdOf(dictionary.Find(name))};
    }

    SystemAllocator allocator;
    tags::TagDictionary dictionary;
    bool ready = false;
};

// 노드의 콜백 하나에서 시험이 정한 일을 한 번 한다.
class NodeHook final : public PropertyRefCallback {
public:
    using Action = Delegate<void(StateTreeExecutionContext&, const StateTreeRuntimeNode&)>;

    // 다음 call에서 action(context, node)을 부른다. 앞에 정한 일은 버린다.
    template <class Fn>
    void Once(TestCall call, Fn action) noexcept {
        call_ = call;
        action_ = Action::CreateLambda(Move(action));
    }

    // 다음 Tick에서 노드를 끝낸다.
    void FinishWith(StateTreeFinishTaskType type) noexcept {
        Once(TestCall::Tick,
             [type](StateTreeExecutionContext& context, const StateTreeRuntimeNode& node) noexcept {
                 context.FinishTask(static_cast<const StateTreeRuntimeTask&>(node), type);
             });
    }

    bool IsPending() const noexcept {
        return action_.IsBound();
    }

    void Call(StateTreeExecutionContext& context, const StateTreeRuntimeNode& node,
              TestCall call) noexcept override {
        if (call != call_ || !action_.IsBound()) {
            return;
        }

        const Action action = Move(action_);
        static_cast<void>(action.ExecuteIfBound(context, node));
    }

private:
    Action action_;
    TestCall call_ = TestCall::EnterState;
};

// 상호작용 스키마를 단 tree다. 상태 Root 하나가 있다.
struct InteractionTree : ActorTree {
    InteractionTree() noexcept : ActorTree(TypeId{}) {
        ready = ready && RegisterInteractionTypes(scene.env.modules) &&
                Use(TypeIdOf<InteractionStateTreeSchema>(), "InteractionSchema");
    }

    // tree의 스키마를 이름이 name인 새 type으로 바꾼다.
    bool Use(TypeId type, StringView name) noexcept {
        const ObjectHandle made =
            asset_test::Make<StateTreeSchema>(scene.registry, type, tree, name);
        const bool set =
            !made.IsNull() &&
            asset_test::WithBorrow<StateTree>(scene.registry, tree, [&](StateTree& data) noexcept {
                return scene.registry.SetReference(scene.access, tree, data.schema, made).IsOk();
            });
        if (set) {
            schema = made;
        }

        return set;
    }

    InteractionStateTreeSchema& Schema() noexcept {
        return *Get<InteractionStateTreeSchema>(schema);
    }

    // state가 끝나면 그 결과로 tree도 끝나게 한다.
    bool EndsWith(ObjectHandle state) noexcept {
        return !Link(state, StateTreeTransitionTrigger::OnStateSucceeded,
                     StateTreeTransitionType::Succeeded)
                    .IsNull() &&
               !Link(state, StateTreeTransitionTrigger::OnStateFailed,
                     StateTreeTransitionType::Failed)
                    .IsNull();
    }

    // state에 노드 T인 task를 더한다. 실패하면 Fatal이다.
    template <class T>
    T& Add(ObjectHandle state, StringView name) noexcept {
        const ObjectHandle node = scene.Node<T>(tree, name);
        T* const data = Get<T>(node);
        if (data == nullptr || !scene.AddTask(state, node)) {
            platform::Fatal("Test interaction task could not be added");
        }

        return *data;
    }

    // 쥔 예약의 자리를 노드 target의 입력 name에 잇는다.
    template <class Data>
    bool BindOwnSlot(const Guid& target, StringView name) noexcept {
        const StateTreeBindingSegment from = FieldSegment<SmartObjectClaimHandle>(*this, "slot");
        const StateTreeBindingSegment to = FieldSegment<Data>(*this, name);
        return BindPath(*this, ContextId(InteractionStateTreeSchema::ClaimedHandleName),
                        Segments(&from, 1), target, Segments(&to, 1));
    }

    // 이름이 name인 문맥 data의 binding 소스 id다. 없으면 빈 값이다.
    Guid ContextId(StringView name) noexcept {
        for (const StateTreeExternalDataDesc& desc : Schema().ContextDataDescs()) {
            if (desc.name == name) {
                return desc.id;
            }
        }

        return Guid{};
    }
};

// 정의 에셋 하나다. tree와 같은 registry에 있고 tree보다 오래 살지 못한다.
struct InteractionDefinition {
    static constexpr uint64 DefinitionId = 0x494e5445;

    explicit InteractionDefinition(InteractionTree& owner) noexcept : tree(owner) {
        state_tree_test::TreeScene& scene = tree.scene;
        auto made = NewPackage(scene.registry, scene.access, asset_test::FixedId(DefinitionId),
                               PackageKind::Editor);
        if (!made) {
            return;
        }

        const ObjectHandle package = made.Value().Handle();
        if (scene.packages.TryPushBack(Move(made.Value()))) {
            asset = asset_test::Make<SmartObjectDefinition>(
                scene.registry, TypeIdOf<SmartObjectDefinition>(), package, "");
        }
    }

    InteractionDefinition(const InteractionDefinition&) = delete;
    InteractionDefinition& operator=(const InteractionDefinition&) = delete;

    SmartObjectDefinition& Data() noexcept {
        return *tree.Get<SmartObjectDefinition>(asset);
    }

    // offset에 자리를 더한다. n번째 자리의 id는 SlotId(n)이다(1부터).
    SmartObjectSlotDefinition& AddSlot(const Vec3d& offset = Vec3d{}) noexcept {
        const ObjectHandle made = tree.scene.Sub<SmartObjectSlotDefinition>(asset);
        SmartObjectSlotDefinition* const slot = tree.Get<SmartObjectSlotDefinition>(made);
        if (slot == nullptr || !tree.scene.Add(asset, &SmartObjectDefinition::slots, made)) {
            platform::Fatal("Test slot could not be added");
        }

        slot->id = SlotId(++slotCount);
        slot->offset = offset;
        return *slot;
    }

    static constexpr Guid SlotId(uint64 number) noexcept {
        return Guid{DefinitionId, number};
    }

    // 기본 행동 T를 더한다.
    template <class T>
    ObjectHandle AddBehavior() noexcept {
        const ObjectHandle made = tree.scene.Sub<T>(asset);
        if (made.IsNull() ||
            !tree.scene.Add(asset, &SmartObjectDefinition::defaultBehaviors, made)) {
            platform::Fatal("Test behavior could not be added");
        }

        ++behaviorCount;
        return made;
    }

    // stateTree(비면 없음)를 돌리는 기본 행동을 더한다.
    StateTreeInteractionBehavior& AddInteraction(ObjectHandle stateTree) noexcept {
        const ObjectHandle made = AddBehavior<StateTreeInteractionBehavior>();
        const bool set =
            stateTree.IsNull() ||
            asset_test::WithBorrow<StateTreeInteractionBehavior>(
                tree.scene.registry, made, [&](StateTreeInteractionBehavior& value) noexcept {
                    return tree.scene.registry
                        .SetReference(tree.scene.access, made, value.stateTree.asset, stateTree)
                        .IsOk();
                });
        if (!set) {
            platform::Fatal("Test interaction could not be added");
        }

        return *tree.Get<StateTreeInteractionBehavior>(made);
    }

    // slot의 자유 값에 기본값인 T를 더한다. 돌려준 주소는 값을 더 더해도 그대로다.
    template <class T>
    T& AddData(SmartObjectSlotDefinition& slot) noexcept {
        InstancedStruct<> value;
        if (!value.Emplace<T>(tree.scene.env.types, tree.scene.env.allocator) ||
            !slot.definitionData.TryPushBack(Move(value))) {
            platform::Fatal("Test slot data could not be added");
        }

        return *slot.definitionData[slot.definitionData.Size() - 1].Get<T>();
    }

    Result<SharedPtr<const SmartObjectTemplate>>
    Build(const tags::TagDictionary& dictionary) noexcept {
        return BuildSmartObjectTemplate(tree.scene.registry, tree.scene.access, asset, dictionary,
                                        tree.scene.env.allocator);
    }

    InteractionTree& tree;
    ObjectHandle asset;
    uint32 slotCount = 0;
    uint32 behaviorCount = 0;
};

// 물리, navmesh, Smart Object, EQS가 있는 게임 World다. ScriptSession을 주면 Sparks도 돈다.
struct InteractionWorld : GameWorld {
    static constexpr usize SubsystemCount = 6;

    explicit InteractionWorld(const tags::TagDictionary& dictionary) noexcept
        : subsystems{PhysicsWorldSubsystem::Type(), NavigationWorldSubsystem::Type(),
                     SmartObjectSubsystem::Type(),  AiSystem::Type(),
                     EnvQueryManager::Type(),       ScriptWorldSubsystem::Type()} {
        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, SubsystemCount);
        config.sharedTags = &dictionary;
    }

    bool Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            if (!engine->RunFrame()) {
                return false;
            }
        }

        return true;
    }

    // done이 참이 될 때까지 frame을 돌린다. 상한이면 거짓이다.
    template <class Predicate>
    bool RunUntil(Predicate&& done, int limit) noexcept {
        for (int frame = 0; frame < limit && !done(); ++frame) {
            if (!Frames(1)) {
                return false;
            }
        }

        return done();
    }

    WorldSubsystemType subsystems[SubsystemCount];
};

// Root[T]인 tree와 그것을 기본 행동으로 돌리는 정의, 그 정의를 놓을 World다. T는 hook이 시키는
// 대로 하고, 끝나면 그 결과로 tree도 끝난다.
struct InteractionScene {
    InteractionScene() noexcept : definition(tree), world(tags.dictionary) {
        probe = tree.Get<ProbeTask>(tree.Task(tree.root, "T"));
        ready = tree.ready && tags.ready && probe != nullptr && tree.EndsWith(tree.root) &&
                !definition.asset.IsNull();
        if (ready) {
            probe->callback = &hook;
        }
    }

    InteractionScene(const InteractionScene&) = delete;
    InteractionScene& operator=(const InteractionScene&) = delete;

    // World를 시작하고 객체를 놓기 전에 할 일이다.
    virtual bool OnWorldStarted() noexcept {
        return true;
    }

    // 정의에 자리나 행동을 더하지 않았으면 원점의 자리와, tree를 돌리는 기본 행동을 둔다. 실행
    // 사본을 만들고 World를 시작한 뒤 원점에 객체를 놓는다.
    bool Open() noexcept {
        if (!ready) {
            return false;
        }

        if (definition.slotCount == 0) {
            definition.AddSlot();
        }

        if (definition.behaviorCount == 0) {
            definition.AddInteraction(tree.tree);
        }

        auto built = definition.Build(tags.dictionary);
        if (!built || !world.Start() || !OnWorldStarted()) {
            return false;
        }

        shape = Move(built.Value());
        actor = Seat(Vec3d{}, object);
        return !actor.IsNull() && world.Frames(1);
    }

    // place에 정의를 가진 SmartObjectComponent가 뿌리인 Actor를 만들고, 그 객체를 placed에 둔다.
    // 실패하면 빈 값이다.
    ObjectHandle Seat(const Vec3d& place, SmartObjectHandle& placed,
                      ObjectHandle level = {}) noexcept {
        World& current = world.Current();
        SpawnParams params;
        params.level = level;
        auto made = current.SpawnActor<Actor>(params);
        if (!made) {
            return {};
        }

        auto added = current.AddComponentDeferred<SmartObjectComponent>(made.Value());
        if (!added) {
            return {};
        }

        const ObjectHandle component = added.Value();
        const auto rooted = current.With<Actor>(
            made.Value(), [&](Actor& value) noexcept { return value.SetRootComponent(component); });
        const auto set = current.With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept {
                return value.SetRelativeLocation(place).IsOk() && value.SetDefinition(shape).IsOk();
            });
        if (!rooted || !set || !set.Value() || !current.FinishAddingComponent(component)) {
            return {};
        }

        const auto registered = current.With<SmartObjectComponent>(
            component, [](SmartObjectComponent& value) noexcept { return value.SmartObject(); });
        placed = registered ? registered.Value() : SmartObjectHandle{};
        return placed.IsSet() ? made.Value() : ObjectHandle{};
    }

    SmartObjectSubsystem& Objects() noexcept {
        return *world.Current().GetSubsystem<SmartObjectSubsystem>();
    }

    SmartObjectSlotHandle Slot(uint16 number = 0) const noexcept {
        return SlotAt(object, number);
    }

    SmartObjectSlotState StateOf(SmartObjectSlotHandle slot) noexcept {
        const auto state = Objects().SlotState(slot);
        return state ? state.Value() : SmartObjectSlotState::Free;
    }

    // slot을 예약한다. 실패하면 빈 값이다.
    SmartObjectClaimHandle
    Claim(SmartObjectSlotHandle slot,
          SmartObjectClaimPriority priority = SmartObjectClaimPriority::Normal) noexcept {
        auto made = Objects().ClaimSlot(slot, priority);
        return made ? made.Value() : SmartObjectClaimHandle{};
    }

    // 예약한 자리를 점유한다. 실패하면 행동이 빈다.
    InteractionSetup Occupy(const SmartObjectClaimHandle& claim, ObjectHandle user) noexcept {
        InteractionSetup setup;
        setup.user = user;
        setup.claim = claim;
        auto occupied = Objects().OccupySlot(claim, TypeIdOf<StateTreeInteractionBehavior>());
        if (occupied) {
            setup.occupancy = Move(occupied.Value());
        }

        return setup;
    }

    tags::Tag Tag(StringView name) const noexcept {
        return tags.Tag(name);
    }

    // World와 template이 쓰는 것이라 먼저 만들고 나중에 없앤다.
    NodeHook hook;
    InteractionTags tags;
    InteractionTree tree;
    InteractionDefinition definition;
    SharedPtr<const SmartObjectTemplate> shape;
    InteractionWorld world;
    ProbeTask* probe = nullptr;
    // 원점에 놓은 객체와 그 주인이다.
    ObjectHandle actor;
    SmartObjectHandle object;
    bool ready = false;
};

// 자리 하나에서 상호작용을 돌리는 Actor다. scene보다 먼저 없앤다.
struct InteractionUser {
    using Status = StateTreeRunStatus;

    explicit InteractionUser(InteractionScene& owner) noexcept
        : scene(owner), runner(owner.world.allocator),
          actor(owner.world.SpawnAt(Vec3d(0.0, 50.0, 0.0))) {
    }

    // slot을 예약하고 점유한다.
    bool Sit(SmartObjectSlotHandle slot) noexcept {
        const SmartObjectClaimHandle claim = scene.Claim(slot);
        setup = scene.Occupy(claim, actor);
        return claim.IsSet() && setup.occupancy.behavior != nullptr;
    }

    // tree를 시작한다. 시작하지 못했으면 Unset이고 error에 까닭을 둔다.
    Status Start() noexcept {
        const auto status = runner.Activate(
            scene.world.Current(), setup,
            InteractionRunner::StoppedDelegate::CreateLambda([this]() noexcept { ++stopped; }));
        error = status ? ErrorCode::None : status.Error();
        return status ? status.Value() : Status::Unset;
    }

    // 시작하고 한 번 Tick한 결과다. 시작하면서 실패한 노드는 그다음 Tick에 tree를 끝낸다(UE와
    // 같다).
    Status StartAndTick() noexcept {
        const Status started = Start();
        return started == Status::Running ? Tick() : started;
    }

    Status Tick() noexcept {
        const auto status = runner.Tick(static_cast<float>(FrameSeconds));
        error = status ? ErrorCode::None : status.Error();
        return status ? status.Value() : Status::Unset;
    }

    // 다음 Tick에서 T를 type으로 끝낸 결과다.
    Status Finish(StateTreeFinishTaskType type) noexcept {
        scene.hook.FinishWith(type);
        return Tick();
    }

    bool Stop(InteractionAbortReason reason = InteractionAbortReason::External) noexcept {
        return runner.Deactivate(reason);
    }

    bool Release() noexcept {
        return scene.Objects().ReleaseSlot(setup.claim).IsOk();
    }

    // 자리에 적힌 사용자다.
    ObjectHandle Written() noexcept {
        ObjectHandle found;
        static_cast<void>(scene.Objects().ReadSlotData<InteractionSlotUser>(
            setup.claim.slot,
            [&](const InteractionSlotUser& user) noexcept { found = user.actor.Handle(); }));
        return found;
    }

    InteractionScene& scene;
    InteractionRunner runner;
    ObjectHandle actor;
    InteractionSetup setup;
    ErrorCode error = ErrorCode::None;
    // StoppedDelegate를 부른 수다.
    uint32 stopped = 0;
};

// 콜백 안에서 노드 id의 instance다. 그 노드의 상태가 활성이 아니면 nullptr이다.
template <class Data>
Data* InstanceIn(StateTreeExecutionContext& context, const Guid& id) noexcept {
    // 노드는 자기 콜백에서만 문맥으로 instance를 읽으므로 실행 data에서 바로 읽는다.
    const StateTreeTemplate& tree = *context.CurrentTemplate();
    const StateTreeDataHandle handle = tree.Node(tree.FindNode(id).value).InstanceDataHandle();
    return static_cast<Data*>(context.InstanceData().GetMutable(tree, handle));
}

// 나가는 노드가 AbortContext로 읽는 까닭이다.
inline InteractionAbortReason AbortReasonIn(const StateTreeExecutionContext& context) noexcept {
    const StateTreeDataView view =
        context.ContextDataByName(InteractionStateTreeSchema::AbortContextName);
    return view.IsValid() ? static_cast<const InteractionAbortContext*>(view.Memory())->reason
                          : InteractionAbortReason::None;
}

} // namespace rocks::interaction_test
