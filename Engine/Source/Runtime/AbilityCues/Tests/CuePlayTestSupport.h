#pragma once

#include "AbilityCueTestSupport.h"

#include <Ai/Tests/AiCookedSceneSupport.h>

#include <AbilitiesTestFixtures/TestCueProbe.h>
#include <AbilityCues/AbilityCueSubsystem.h>
#include <AbilityCues/CuePlayContext.h>
#include <Base/InitializerList.h>
#include <Core/Function.h>
#include <Core/Move.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 연출 신호를 에셋대로 내는 시험의 환경이다(Docs/Design/Abilities 8.5·8.6절).
namespace rocks::ability_test {

// 연출을 내는 World의 Subsystem들이다. extra는 AbilityScene이 허락하는 수보다 하나 적게 준다.
struct CueSubsystems {
    explicit CueSubsystems(Span<const WorldSubsystemType> extra) noexcept {
        types[count++] = AbilityCueSubsystem::Type();
        for (const WorldSubsystemType& type : extra) {
            if (count == AbilityScene::MaxExtraSubsystems) {
                platform::Fatal("The cue test world has too many subsystems");
            }

            types[count++] = type;
        }
    }

    Span<const WorldSubsystemType> View() const noexcept {
        return Span<const WorldSubsystemType>(types, count);
    }

    WorldSubsystemType types[AbilityScene::MaxExtraSubsystems];
    usize count = 0;
};

// 쿠킹한 연출 에셋을 읽는 World다. 항목이 내면 그 번호(mark)를, 끄면 음수로 바꾼 번호를 적는다.
struct CuePlayScene {
    static constexpr uint64 CookedContextHigh = 0x435545434f4f4bull; // "CUECOOK"
    static constexpr double Tolerance = 1e-6;

    // extra는 함께 만들 World Subsystem이고, outer는 World 바깥의 Subsystem을 찾는 길이다.
    explicit CuePlayScene(WorldKind kind = WorldKind::Game,
                          Span<const WorldSubsystemType> extra = {},
                          OuterSubsystemLookup outer = {}) noexcept
        : subsystems(extra), world(kind, true, outer, false, subsystems.View()),
          assets(&world.dictionary, PackageKind::Cooked, &world.names),
          cooked(assets.env, CookedContextHigh), bulks(system), marks(system) {
        if (!world.Ready()) {
            platform::Fatal("Test world could not be made");
        }

        OnPlay([this](int32 mark, CuePlayContext& context) noexcept {
            Write(mark);
            place = context.Place();
            if (!context.IsLoop()) {
                return Result<void>::Success();
            }

            return context.StopWith([this, mark](World&) noexcept { Write(-mark); });
        });
    }

    // World가 AssetManager보다 먼저 끝난다.
    ~CuePlayScene() {
        world.End();
    }

    CuePlayScene(const CuePlayScene&) = delete;
    CuePlayScene& operator=(const CuePlayScene&) = delete;

    // 시험 항목이 낼 때 할 일을 바꾼다. 다음 확인이 끝날 때까지 callable이 쓰는 것이 살아야 한다.
    template <class Callable>
    void OnPlay(Callable callable) noexcept {
        Connect(probe.onPlay, Move(callable));
    }

    template <class Signature, class Callable>
    void Connect(Function<Signature>& function, Callable callable) noexcept {
        auto made = Function<Signature>::TryCreate(system, Move(callable));
        if (!made) {
            platform::Fatal("Test function could not be made");
        }

        function = Move(made.Value());
    }

    // --- 에셋 ---

    // tag를 맡은 연출 에셋이다. members를 주면 Cue bundle에 그 패키지들이 든다.
    ObjectHandle Cue(StringView tag, Span<const uint64> members = {}) noexcept {
        const ObjectHandle cue = assets.Cue(tag);
        if (!cooked.MakePrimary(LastPackage(), members.IsEmpty() ? StringView() : "Cue", members)) {
            platform::Fatal("Test cue could not be listed");
        }

        return cue;
    }

    // 마지막에 만든 패키지의 번호다.
    uint64 LastPackage() const noexcept {
        return EffectScene::FirstPackage + assets.packages.Size();
    }

    abilities_fixture::TestCueElement& Add(ObjectHandle cue, AbilityCueList list,
                                           int32 mark) noexcept {
        abilities_fixture::TestCueElement& element = assets.AddElement(cue, list);
        element.mark = mark;
        return element;
    }

    // 마지막에 만든 패키지의 bulk 필드가 읽을 byte다. source는 Publish가 끝날 때까지 산다.
    void GiveBulk(PackageBulkSource& source) noexcept {
        if (!bulks.TryPushBack(PackageBulk{LastPackage(), &source})) {
            platform::Fatal("Test bulk data could not be kept");
        }
    }

    // 지금까지 만든 에셋을 쿠킹하고 World가 읽을 곳으로 정한다. 읽기는 Settle이 끝낸다.
    void Publish() noexcept {
        for (usize index = 0; index < assets.packages.Size(); ++index) {
            auto package =
                assets.assets.TryPin<Package>(assets.access, assets.packages[index].Handle());
            const uint64 id = EffectScene::FirstPackage + index + 1;
            if (!package || !cooked.Add(Move(package.Value()), id, BulkOf(id))) {
                platform::Fatal("Test package could not be cooked");
            }
        }

        if (!cooked.Publish() || !Cues().BindManager(*cooked.manager)) {
            platform::Fatal("Test cooked assets could not be published");
        }
    }

    void Settle() noexcept {
        if (!cooked.Settle()) {
            platform::Fatal("Test assets could not be loaded");
        }
    }

    void Open() noexcept {
        Publish();
        Settle();
    }

    // --- World ---

    AbilityCueSubsystem& Cues() noexcept {
        return *world.world->GetSubsystem<AbilityCueSubsystem>();
    }

    // location에 뿌리가 있는 Actor다.
    ObjectHandle SpawnAt(const Vec3d& location) noexcept {
        const ObjectHandle actor = world.Spawn();
        PlaceAt(actor, location);
        return actor;
    }

    // actor에 location에 놓인 뿌리를 준다.
    ObjectHandle PlaceAt(ObjectHandle actor, const Vec3d& location) noexcept {
        auto root = world.world->AddComponent<SceneComponent>(actor);
        if (!root || !world.Get<Actor>(actor).SetRootComponent(root.Value())) {
            platform::Fatal("Test actor could not have a root");
        }

        MoveTo(actor, location);
        return root.Value();
    }

    void MoveTo(ObjectHandle actor, const Vec3d& location) noexcept {
        SceneComponent& root = world.Get<SceneComponent>(world.Get<Actor>(actor).RootComponent());
        if (!root.SetWorldLocationAndRotation(location, Quatd::Identity())) {
            platform::Fatal("Test actor could not be moved");
        }
    }

    void Execute(ObjectHandle component, StringView tag,
                 const AbilityCueParameters& parameters = {}) noexcept {
        if (!world.Abilities(component).ExecuteCue(world.Tag(tag), parameters)) {
            platform::Fatal("Test cue could not be sent");
        }
    }

    AbilityCueHandle Start(ObjectHandle component, StringView tag,
                           const AbilityCueParameters& parameters = {}) noexcept {
        auto added = world.Abilities(component).AddCue(world.Tag(tag), parameters);
        if (!added) {
            platform::Fatal("Test cue could not be started");
        }

        return added.Value();
    }

    void Remove(ObjectHandle component, const AbilityCueHandle& cue) noexcept {
        if (!world.Abilities(component).RemoveCue(cue)) {
            platform::Fatal("Test cue could not be stopped");
        }
    }

    // --- 확인 ---

    void Write(int32 mark) noexcept {
        if (!marks.TryPushBack(mark)) {
            platform::Fatal("Test record is full");
        }
    }

    // 지난 확인 뒤 적힌 것이 정확히 expected인지다. 본 것은 비운다.
    bool Took(std::initializer_list<int32> expected) noexcept {
        bool matched = marks.Size() == expected.size();
        usize index = 0;
        for (const int32 mark : expected) {
            matched = matched && marks[index] == mark;
            ++index;
        }

        marks.Clear();
        return matched;
    }

    // 한 프레임 뒤에 적힌 것이다.
    bool FrameTook(std::initializer_list<int32> expected) noexcept {
        return world.Frame() && Took(expected);
    }

    // 마지막에 낸 자리의 위치다.
    bool PlayedAt(const Vec3d& expected) const noexcept {
        return (place.transform.translation - expected).Length() < Tolerance;
    }

    struct PackageBulk {
        uint64 package = 0;
        PackageBulkSource* source = nullptr;
    };

    PackageBulkSource* BulkOf(uint64 package) const noexcept {
        for (const PackageBulk& bulk : bulks) {
            if (bulk.package == package) {
                return bulk.source;
            }
        }

        return nullptr;
    }

    SystemAllocator system;
    CueSubsystems subsystems;
    AbilityScene world;
    CueScene assets;
    test::ai_cooked::AiCookedScene cooked;
    abilities_fixture::TestCueProbe probe;
    Array<PackageBulk> bulks;
    Array<int32> marks;
    CuePlace place{};
};

} // namespace rocks::ability_test
