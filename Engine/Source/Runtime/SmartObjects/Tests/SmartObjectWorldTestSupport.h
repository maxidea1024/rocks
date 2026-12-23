#pragma once

#include "SmartObjectTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Object/InstancedStruct.h>
#include <SmartObjects/SmartObjectActorUser.generated.h>
#include <SmartObjects/SmartObjectActorUser.h>
#include <SmartObjects/SmartObjectComponent.generated.h>
#include <SmartObjects/SmartObjectComponent.h>
#include <SmartObjects/SmartObjectRequestFilter.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <Tags/NativeTag.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 실행 중인 Smart Object 시험 공용 환경이다(Docs/Design/SmartObject 4.11절): 정의 하나와
// SmartObjectSubsystem이 있는 World, 받은 event의 기록.
namespace rocks::smart_object_test {

inline constexpr double FrameSeconds = 1.0 / 60.0;

// 받은 event 하나다. payload는 있었는지만 적는다.
struct SeenEvent {
    SmartObjectChangeReason reason = SmartObjectChangeReason::Event;
    SmartObjectSlotHandle slot;
    tags::Tag tag;
    bool payload = false;
};

// 받은 event의 기록이다.
struct EventLog {
    static constexpr usize Capacity = 64;

    void Add(const SmartObjectEvent& event) noexcept {
        if (count == Capacity) {
            platform::Fatal("Too many smart object events for the test log");
        }

        seen[count++] = {event.reason, event.slot, event.tag, event.payload != nullptr};
    }

    SmartObjectSubsystem::EventDelegate Listener() noexcept {
        return SmartObjectSubsystem::EventDelegate::CreateLambda(
            [this](const SmartObjectEvent& event) noexcept { Add(event); });
    }

    usize Count(SmartObjectChangeReason reason) const noexcept {
        usize matches = 0;
        for (usize index = 0; index < count; ++index) {
            matches += seen[index].reason == reason ? 1u : 0u;
        }

        return matches;
    }

    // 받은 까닭이 순서까지 expected인지다.
    bool Is(std::initializer_list<SmartObjectChangeReason> expected) const noexcept {
        if (expected.size() != count) {
            return false;
        }

        usize index = 0;
        for (const SmartObjectChangeReason reason : expected) {
            if (seen[index++].reason != reason) {
                return false;
            }
        }

        return true;
    }

    SeenEvent seen[Capacity];
    usize count = 0;
};

inline Transform At(const Vec3d& place) noexcept {
    return Transform(Quatd::Identity(), place, Vec3d(1.0, 1.0, 1.0));
}

// 원점에서 side까지인 정육면체다.
inline Box<double> Cube(double side) noexcept {
    return Box<double>{Vec3d(-side, -side, -side), Vec3d(side, side, side)};
}

inline SmartObjectSlotHandle SlotAt(SmartObjectHandle object, uint16 slot) noexcept {
    SmartObjectSlotHandle handle;
    handle.object = object;
    handle.slot = slot;
    return handle;
}

// StartPlay가 실패하는 시작 담당이다. failures번 실패한 뒤에는 그대로 시작한다.
class FailingStart final : public BeginPlayDispatcher {
public:
    explicit FailingStart(uint32 count) noexcept : failures_(count) {
    }

    Result<void> StartPlay(World& world) noexcept override {
        if (failures_ == 0) {
            return world.DispatchBeginPlay();
        }

        --failures_;
        return Result<void>::Failure(ErrorCode::NotReady);
    }

private:
    uint32 failures_;
};

// 정의 하나와 그것을 쓰는 World다. 정의에는 기본 행동(TestSlotBehavior)과 slots개의 자리가 있고,
// n번 자리는 x = n × SlotSpacing에 있다.
struct WorldScene {
    static constexpr double SlotSpacing = 100.0;
    static constexpr int32 BehaviorMarker = 7;

    static constexpr usize MaxExtraSubsystems = 2;

    // World를 만들지 않으면 Ready가 거짓이다. extras는 SmartObjectSubsystem 말고 더 둘 것이다.
    // settings는 World보다 오래 살아야 한다.
    explicit WorldScene(uint32 slots = 1, WorldKind kind = WorldKind::Game,
                        Span<const WorldSubsystemType> extras = {},
                        config::ConfigContext* settings = nullptr) noexcept {
        bool made =
            definitions.Ready() &&
            definitions.Add(definitions.definition, &SmartObjectDefinition::defaultBehaviors,
                            definitions.Behavior<TestSlotBehavior>(BehaviorMarker));
        for (uint32 index = 0; made && index < slots; ++index) {
            auto* const slot = definitions.Get<SmartObjectSlotDefinition>(
                definitions.Slot(static_cast<uint64>(index) + 1));
            made = slot != nullptr;
            if (made) {
                slot->offset = Vec3d(SlotSpacing * index, 0.0, 0.0);
            }
        }

        made = made && tags::BindNativeTags(definitions.tags.dictionary).bound;
        if (!made || extras.Size() > MaxExtraSubsystems) {
            return;
        }

        WorldSubsystemType subsystems[MaxExtraSubsystems + 1] = {SmartObjectSubsystem::Type()};
        for (usize index = 0; index < extras.Size(); ++index) {
            subsystems[index + 1] = extras[index];
        }

        WorldDesc desc;
        desc.name = "SmartObjects";
        desc.context = {0x534d4f574f524c44ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.objects.names = &definitions.env.names;
        desc.tags = &definitions.tags.dictionary;
        desc.settings = settings;
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, extras.Size() + 1);
        auto created =
            UniquePtr<World>::TryMake(allocator, definitions.counting, definitions.env.types, desc);
        if (created && created.Value()->Initialize()) {
            world = Move(created.Value());
        }
    }

    ~WorldScene() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        tags::UnbindNativeTags(definitions.tags.dictionary);
    }

    WorldScene(const WorldScene&) = delete;
    WorldScene& operator=(const WorldScene&) = delete;

    bool Ready() const noexcept {
        return world.Get() != nullptr;
    }

    // World를 시작한다.
    bool Open() noexcept {
        return Ready() && world->BeginPlay().IsOk();
    }

    bool Frame() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    SmartObjectSubsystem& Objects() noexcept {
        return *world->GetSubsystem<SmartObjectSubsystem>();
    }

    ConditionAllocator& Memory() noexcept {
        return definitions.counting;
    }

    tags::Tag Tag(StringView name) const noexcept {
        return definitions.tags.Tag(name);
    }

    // 지금 정의의 실행 사본이다. 처음 만든 것을 나눠 쓴다. 정의를 바꿨으면 shape를 비운다.
    const SharedPtr<const SmartObjectTemplate>& Shape() noexcept {
        if (!shape) {
            auto built = definitions.Build();
            if (built) {
                shape = Move(built.Value());
            }
        }

        return shape;
    }

    // 컴포넌트 없는 객체를 place에 만든다. 실패하면 빈 값이다.
    SmartObjectHandle Put(const Vec3d& place = Vec3d{}) noexcept {
        auto made = Objects().Create(Shape(), At(place));
        return made ? made.Value() : SmartObjectHandle{};
    }

    // slot을 예약한다. 실패하면 빈 값이다.
    SmartObjectClaimHandle
    Claim(SmartObjectSlotHandle slot,
          SmartObjectClaimPriority priority = SmartObjectClaimPriority::Normal) noexcept {
        auto made = Objects().ClaimSlot(slot, priority);
        return made ? made.Value() : SmartObjectClaimHandle{};
    }

    bool Occupy(const SmartObjectClaimHandle& claim) noexcept {
        return Objects().OccupySlot(claim, TypeIdOf<TestSlotBehavior>()).IsOk();
    }

    SmartObjectSlotState StateOf(SmartObjectSlotHandle slot) noexcept {
        const auto state = Objects().SlotState(slot);
        return state ? state.Value() : SmartObjectSlotState::Free;
    }

    // actor가 쓴다는 사용자 값이다.
    InstancedStruct<> User(ObjectHandle actor) noexcept {
        InstancedStruct<> user;
        if (!user.Emplace<SmartObjectActorUser>(definitions.env.types, allocator)) {
            platform::Fatal("Test user could not be made");
        }

        user.Get<SmartObjectActorUser>()->userActor = WeakObjectRef<Actor>(actor);
        return user;
    }

    // price를 담은 자유 값이다.
    InstancedStruct<> Data(int32 price) noexcept {
        InstancedStruct<> data;
        if (!data.Emplace<TestSlotData>(definitions.env.types, allocator)) {
            platform::Fatal("Test data could not be made");
        }

        data.Get<TestSlotData>()->price = price;
        return data;
    }

    // place에 정의를 가진 SmartObjectComponent가 뿌리인 Actor(T)를 만든다. component에 그
    // 컴포넌트를 둔다. 실패하면 빈 값이다.
    template <class T = Actor>
    ObjectHandle Seat(const Vec3d& place, ObjectHandle& component,
                      ObjectHandle level = {}) noexcept {
        // World를 빌린 동안에는 정의의 registry를 읽을 수 없다.
        if (!Shape()) {
            return {};
        }

        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<T>(params);
        if (!actor) {
            return {};
        }

        auto added = world->AddComponentDeferred<SmartObjectComponent>(actor.Value());
        if (!added) {
            return {};
        }

        component = added.Value();
        const bool placed = world
                                ->With<Actor>(actor.Value(),
                                              [&](Actor& value) noexcept {
                                                  return value.SetRootComponent(component);
                                              })
                                .IsOk() &&
                            On(component,
                               [&](SmartObjectComponent& value) noexcept {
                                   return value.SetRelativeLocation(place).IsOk() &&
                                          value.SetDefinition(shape).IsOk();
                               }) &&
                            world->FinishAddingComponent(component).IsOk();
        return placed ? actor.Value() : ObjectHandle{};
    }

    // component로 bool 함수를 부른다. 컴포넌트가 없으면 거짓이다.
    template <class Action>
    bool On(ObjectHandle component, Action&& action) noexcept {
        auto result = world->With<SmartObjectComponent>(component, action);
        return result && result.Value();
    }

    SmartObjectHandle ObjectOf(ObjectHandle component) noexcept {
        SmartObjectHandle object;
        (void)world->With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept { object = value.SmartObject(); });
        return object;
    }

    SystemAllocator allocator;
    DefinitionScene definitions;
    SharedPtr<const SmartObjectTemplate> shape;
    UniquePtr<World> world;
};

} // namespace rocks::smart_object_test
