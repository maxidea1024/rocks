#pragma once

#include "../../ControlRig/Tests/RigTestProgram.h"
#include "../Private/ControlRigComponentState.h"
#include "../Private/ControlRigDebugSubsystem.h"
#include "../Private/ControlRigDriverSubsystem.h"

#include <AnimationGraph/AnimationGraphModule.h>
#include <ControlRig/ControlRigData.h>
#include <ControlRig/ControlRigInstance.h>
#include <ControlRig/ControlRigModule.h>
#include <ControlRigAnimation/ControlRigAnimationModule.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Memory/UniquePtr.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/ComponentCreateOptions.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::detail {

// 쿠킹하지 않은 rig 자료를 컴포넌트에 넣는다.
struct ControlRigComponentTestAccess {
    static void Use(ControlRigComponent& component,
                    const SharedPtr<const ControlRigData>& data) noexcept {
        component.data_ = data;
        component.BindRig();
    }

    static void Stop(ControlRigComponent& component) noexcept {
        component.StopRig();
    }

    // 연결한 rig다.
    static ControlRigInstance& Rig(ControlRigComponent& component) noexcept {
        return component.state_->rig;
    }
};

} // namespace rocks::detail

// ControlRigComponent의 시험이 함께 쓰는 World다(Docs/Design/ControlRig 12.8절).
namespace rocks::test::control_rig_component_fixture {

using rig_test::At;
using rig_test::NearTransform;
using rig_test::NoElement;
using rig_test::Turned;

inline constexpr double FrameSeconds = 0.125;

inline Transform Placed(const Transform3d& value) noexcept {
    return value.ToTransform();
}

// rig의 요소를 만들고 이벤트마다 할 일을 On으로 적은 뒤 Start를 부른다. 할 일은 action이 step의
// 번호로 고른다. 아무 이벤트도 없으면 요소는 처음 자리에 있다.
//
//   ComponentScene scene;
//   scene.Bone("arm", NoElement, At(0.0, 0.0, 50.0));
//   REQUIRE(scene.Start());
//   const ObjectHandle part = scene.AddPart(scene.actor, "Arm");
//   scene.Link(scene.Output("Arm", RigElementKind::Bone, "arm"));
//   scene.Step();
struct ComponentScene : rig_test::RigScene {
    using Action = void (*)(ComponentScene& scene, RigExecutionContext& context, int32 step);

    static constexpr RigNodePin ActionPins[] = {
        RigExecuteInputPin(),
        RigInputPin("Step", RigValueType::Int),
        RigExecuteOutputPin(),
    };

    static void Act(RigExecutionContext& context, const void*, Span<const RigValueView> inputs,
                    Span<const RigValueSlot>) noexcept {
        current->action(*current, context, inputs[0].Get<int32>());
    }

    ComponentScene() noexcept
        : objects(allocator), types(allocator), modules(types, allocator), nodes(allocator),
          tables(allocator) {
        current = this;
        rig_test::RegisterTestNodes(nodes);
        CHECK(nodes.Register(rig_test::ExecutionNode("Test.Action", ActionPins, &Act),
                             ModuleLease()));
        isRegistered = RegisterWorldIntegrationTypes(modules) && RegisterControlRigTypes(modules) &&
                       RegisterAnimationGraphTypes(modules) &&
                       RegisterControlRigAnimationTypes(modules);
    }

    ~ComponentScene() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        data = {};
        current = nullptr;
        CHECK(modules.Unregister());
    }

    ComponentScene(const ComponentScene&) = delete;
    ComponentScene& operator=(const ComponentScene&) = delete;

    // --- rig ---

    void On(RigEvent event, int32 step, Name name = Name()) noexcept {
        tables.Event(event, name);
        (void)tables.Call("Test.Action", tables.Constant(RigValueType::Int, step));
        (void)tables.Emit(RigOpcode::End);
    }

    // 변수 name이 참인 동안 event는 명령의 한도에 걸린다. 그 전에 step의 일을 한다.
    void OnStuck(RigEvent event, int32 step, StringView name) noexcept {
        const RigOperand stuck =
            tables.Variable(Text(name), tables.Constant(RigValueType::Bool, 0), true);
        Array<double> values(allocator);
        CHECK(values.TryResize(2000));
        const RigOperand list = tables.AddConstant(
            RigValueType::Float, true, static_cast<uint32>(values.Size()), values.View());
        tables.Event(event);
        (void)tables.Call("Test.Action", tables.Constant(RigValueType::Int, step));
        const uint32 skip = tables.JumpIfFalse(stuck);
        const uint32 outer = tables.BeginLoop(list);
        const uint32 inner = tables.BeginLoop(list);
        tables.EndLoop(inner);
        tables.EndLoop(outer);
        tables.PatchJump(skip);
        (void)tables.Emit(RigOpcode::End);
    }

    SharedPtr<const ControlRigData> MakeRig() noexcept {
        auto program = SharedPtr<RigProgram>::TryMake(allocator, allocator);
        auto made = SharedPtr<ControlRigData>::TryMake(allocator, allocator);
        if (!program || !made || !program.Value()->Link(tables.View(), nodes, names) ||
            !made.Value()->hierarchy.CopyFrom(hierarchy)) {
            return {};
        }

        made.Value()->program = Move(program.Value());
        return SharedPtr<const ControlRigData>(Move(made.Value()));
    }

    // --- World ---

    // rig와 World를 만들고, Actor 하나의 루트 아래에 컴포넌트를 붙인다.
    bool Start(WorldKind kind = WorldKind::Game) noexcept {
        return Start(kind, [](WorldDesc&) noexcept {});
    }

    // edit(desc)로 만들 World를 바꾼다.
    template <class Edit>
    bool Start(WorldKind kind, Edit&& edit) noexcept {
        if (!data) {
            data = MakeRig();
        }

        const WorldSubsystemType subsystems[] = {
            ControlRigDriverSubsystem::Type(), LineBatchSubsystem::Type(),
            DebugTextSubsystem::Type(), ControlRigDebugSubsystem::Type()};
        WorldDesc desc;
        desc.name = "ControlRigComponent";
        desc.context = {0x43524947ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.objects.names = &names;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, showsDebug ? 4 : 1);
        edit(desc);
        auto made = UniquePtr<World>::TryMake(allocator, objects, types, desc);
        if (!isRegistered || !data || !made) {
            return false;
        }

        world = Move(made.Value());
        const bool isPlaying = kind == WorldKind::Game && !waitsToPlay;
        if (!world->Initialize() || (isPlaying && !world->BeginPlay())) {
            return false;
        }

        actor = AddActor();
        component = AddRig(actor);
        return !component.IsNull();
    }

    // 루트의 이름은 "Root"다.
    ObjectHandle AddActor() noexcept {
        const auto spawned = world->SpawnActor<Actor>();
        if (!spawned) {
            return {};
        }

        const ObjectHandle root =
            Add(spawned.Value(), ObjectTypeIdOf<SceneComponent>(), "Root", ObjectHandle{});
        CHECK(world->With<Actor>(
            spawned.Value(), [&](Actor& value) noexcept { CHECK(value.SetRootComponent(root)); }));
        return spawned.Value();
    }

    ObjectHandle RootOf(ObjectHandle owner) noexcept {
        const auto root = world->With<Actor>(
            owner, [](const Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    // parent가 null이면 붙이지 않는다.
    ObjectHandle Add(ObjectHandle owner, TypeId type, StringView name,
                     ObjectHandle parent) noexcept {
        ComponentCreateOptions options;
        options.name = name;
        const auto added = world->AddComponent(owner, type, options);
        CHECK(added);
        if (added && !parent.IsNull()) {
            CHECK(world->With<SceneComponent>(added.Value(), [&](SceneComponent& scene) noexcept {
                CHECK(scene.AttachTo(parent));
            }));
        }

        return added ? added.Value() : ObjectHandle{};
    }

    ObjectHandle AddPart(ObjectHandle owner, StringView name) noexcept {
        return Add(owner, ObjectTypeIdOf<SceneComponent>(), name, RootOf(owner));
    }

    ObjectHandle AddRig(ObjectHandle owner, StringView name = "Rig") noexcept {
        const ObjectHandle added =
            Add(owner, ObjectTypeIdOf<ControlRigComponent>(), name, RootOf(owner));
        CHECK(world->With<ControlRigComponent>(added, [&](ControlRigComponent& rig) noexcept {
            detail::ControlRigComponentTestAccess::Use(rig, data);
        }));
        return added;
    }

    // 첫 rig 컴포넌트에 body(rig)를 부른다.
    template <class Body>
    void With(Body&& body) noexcept {
        WithRig(component, body);
    }

    template <class Body>
    void WithRig(ObjectHandle rig, Body&& body) noexcept {
        CHECK(world->With<ControlRigComponent>(rig, body));
    }

    template <class Body>
    void WithScene(ObjectHandle scene, Body&& body) noexcept {
        CHECK(world->With<SceneComponent>(scene, body));
    }

    // World 기준의 자리로 옮긴다.
    void Put(ObjectHandle scene, const Transform3d& place) noexcept {
        WithScene(scene, [&](SceneComponent& value) noexcept {
            CHECK(value.SetWorldTransform(place.ToTransform()));
        });
    }

    Transform3d Place(ObjectHandle scene) noexcept {
        Transform3d place;
        WithScene(scene, [&](const SceneComponent& value) noexcept {
            place = value.WorldTransformOrComponents().ToTransform3d();
        });
        return place;
    }

    Transform3d Relative(ObjectHandle scene) noexcept {
        Transform3d place;
        WithScene(scene, [&](const SceneComponent& value) noexcept {
            place = value.RelativeTransform().ToTransform3d();
        });
        return place;
    }

    void Step(int count = 1) noexcept {
        for (int index = 0; index < count; ++index) {
            CHECK(world->Tick(FrameSeconds));
        }
    }

    // --- 잇기 ---

    ControlRigLink Output(StringView part, RigElementKind kind, StringView element) noexcept {
        ControlRigLink link;
        link.componentName = part.IsEmpty() ? Name() : Text(part);
        link.elementKind = kind;
        link.element = Text(element);
        return link;
    }

    ControlRigLink Input(StringView part, RigElementKind kind, StringView element) noexcept {
        ControlRigLink link = Output(part, kind, element);
        link.direction = ControlRigLinkDirection::Input;
        return link;
    }

    uint32 Link(const ControlRigLink& link) noexcept {
        uint32 index = 0;
        With([&](ControlRigComponent& rig) noexcept {
            const auto added = rig.AddLink(link);
            CHECK(added);
            index = added ? added.Value() : 0;
        });
        return index;
    }

    ControlRigLinkState State(uint32 link) noexcept {
        ControlRigLinkState state = ControlRigLinkState::NotReady;
        With([&](const ControlRigComponent& rig) noexcept { state = rig.LinkState(link); });
        return state;
    }

    // 요소의 rig 기준 자리다.
    Transform3d Element(RigElementKind kind, StringView name) noexcept {
        Transform3d place;
        With([&](const ControlRigComponent& rig) noexcept {
            const auto read = rig.ElementTransform({kind, Text(name)}, ControlRigSpace::Component);
            CHECK(read);
            place = read ? read.Value().ToTransform3d() : place;
        });
        return place;
    }

    static inline ComponentScene* current = nullptr;

    // World가 객체를 만드는 할당기다.
    test::NFailAllocator objects;
    TypeRegistry types;
    ModuleRegistration modules;
    RigNodeRegistry nodes;
    rig_test::RigTestTables tables;
    SharedPtr<const ControlRigData> data;
    Action action = [](ComponentScene&, RigExecutionContext&, int32) noexcept {};
    UniquePtr<World> world;
    ObjectHandle actor;
    ObjectHandle component;
    bool isRegistered = false;
    // Start 전에 켜면 World에 디버그 표시도 둔다.
    bool showsDebug = false;
    // Start 전에 켜면 World가 플레이를 시작하지 않는다. 준비한 뒤 World::BeginPlay를 부른다.
    bool waitsToPlay = false;
};

} // namespace rocks::test::control_rig_component_fixture
