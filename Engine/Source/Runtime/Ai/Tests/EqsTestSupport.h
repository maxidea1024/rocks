#pragma once

#include <Ai/Tests/BehaviorTreeTestSupport.h>

#include <Ai/AiSystem.h>
#include <Ai/Eqs/EnvQuery.generated.h>
#include <Ai/Eqs/EnvQuery.h>
#include <Ai/Eqs/EnvQueryGenerator.generated.h>
#include <Ai/Eqs/EnvQueryManager.h>
#include <Ai/Eqs/EnvQueryNode.generated.h>
#include <Ai/Eqs/EnvQueryOption.generated.h>
#include <Ai/Eqs/EnvQueryOption.h>
#include <Ai/Eqs/EnvQueryTest.generated.h>
#include <Ai/Eqs/Items/EnvQueryItemTypePoint.h>
#include <AiTestFixtures/TestEqsGenerator.generated.h>
#include <AiTestFixtures/TestEqsGenerator.h>
#include <AiTestFixtures/TestEqsTest.generated.h>
#include <AiTestFixtures/TestEqsTest.h>
#include <Core/Math/MathUtility.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceClient.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

// 시험 실행기(Programs/FoundationTests/Private/Main.cpp)가 정의한다.
namespace rocks::test {
ModuleLoader& ProcessModules() noexcept;
} // namespace rocks::test

// EQS 시험 공용 환경이다(Docs/Design/AiRuntime 11.17절): 질의 에셋 만들기(behavior tree 시험 에셋
// 환경 위), 정한 시계, AiSystem·EnvQueryManager World.
namespace rocks::eqs_test {

inline constexpr uint64 QueryIdBase = 0x6300;
inline constexpr double FrameSeconds = 1.0 / 60.0;
inline constexpr double Tolerance = 1.0e-4;

inline bool Near(double value, double expected) noexcept {
    return math::Abs(value - expected) <= Tolerance;
}

// --- 정한 시계(AID69) ---

struct TestClock {
    double now = 0.0;
    double step = 0.0;
};

inline TestClock& Clock() noexcept {
    static TestClock clock;
    return clock;
}

// 읽을 때마다 step만큼 오르는 시계다.
inline double ClockSeconds() noexcept {
    TestClock& clock = Clock();
    const double now = clock.now;
    clock.now += clock.step;
    return now;
}

inline void ResetClock(double step) noexcept {
    Clock().now = 0.0;
    Clock().step = step;
}

// --- 질의 에셋 ---

struct EqsScene : ai_bt_test::TreeEnv {
    ObjectHandle Query(uint64 id, StringView name = "") noexcept {
        return MakeAsset<EnvQuery>(QueryIdBase + id, name);
    }

    // query에 option을 더하고 generator를 건다(generator가 null이면 생성기 없는 option).
    ObjectHandle AddOption(ObjectHandle query, ObjectHandle generator) noexcept {
        const ObjectHandle option = Node<EnvQueryOption>(query);
        const bool added =
            asset_test::WithBorrow<EnvQuery>(registry, query, [&](EnvQuery& data) noexcept {
                return registry.AddReference(access, query, data.options, option).IsOk();
            });
        if (!added) {
            return {};
        }

        if (!generator.IsNull()) {
            const bool set = asset_test::WithBorrow<EnvQueryOption>(
                registry, option, [&](EnvQueryOption& data) noexcept {
                    return registry.SetReference(access, option, data.generator, generator).IsOk();
                });
            if (!set) {
                return {};
            }
        }

        return option;
    }

    // 점 생성기다.
    ObjectHandle Points(ObjectHandle query, Span<const Vec3d> points) noexcept {
        const ObjectHandle generator = Node<ai_fixture::TestEqsGenerator>(query);
        auto* data = Get<ai_fixture::TestEqsGenerator>(generator);
        if (data == nullptr || !data->points.TryAppend(points)) {
            return {};
        }

        data->clock = &Clock().now;
        return generator;
    }

    // option에 값 시험을 더한다.
    ObjectHandle AddTest(ObjectHandle query, ObjectHandle option, EnvTestPurpose purpose,
                         Span<const float> values) noexcept {
        const ObjectHandle test = Node<ai_fixture::TestEqsTest>(query);
        auto* data = Get<ai_fixture::TestEqsTest>(test);
        if (data == nullptr || !data->values.TryAppend(values)) {
            return {};
        }

        data->testPurpose = purpose;
        const bool added = asset_test::WithBorrow<EnvQueryOption>(
            registry, option, [&](EnvQueryOption& data) noexcept {
                return registry.AddReference(access, option, data.tests, test).IsOk();
            });
        return added ? test : ObjectHandle{};
    }

    ai_fixture::TestEqsTest* TestData(ObjectHandle test) noexcept {
        return Get<ai_fixture::TestEqsTest>(test);
    }

    Result<SharedPtr<const EnvQueryTemplate>> BuildQuery(ObjectHandle query) noexcept {
        return BuildEnvQueryTemplate(registry, access, query, env.allocator);
    }
};

// --- World ---

struct EqsWorld {
    EqsWorld() noexcept : EqsWorld(Span<const WorldSubsystemType>()) {
    }

    // extras subsystem도 둔다(AI8b 시험 — Navigation·Physics·perception·시험 navigation, 최대
    // MaxExtraSubsystems개).
    explicit EqsWorld(Span<const WorldSubsystemType> extras) noexcept {
        game.timeStep = {FrameSeconds, 0.25, 8};
        game.defaultMap.name = "EqsField";
        subsystems[0] = AiSystem::Type();
        subsystems[1] = EnvQueryManager::Type();
        usize count = 2;
        for (const WorldSubsystemType& extra : extras) {
            if (count < MaxSubsystems) {
                subsystems[count++] = extra;
            }
        }

        game.worldSubsystems = Span<const WorldSubsystemType>(subsystems, count);
        config.modules = &test::ProcessModules();
        config.fixedFrameDeltaSeconds = FrameSeconds;
    }

    Result<void> Start() noexcept {
        auto madeClient = UniquePtr<GameInstanceClient>::TryMake(allocator, allocator, game);
        if (!madeClient) {
            return Result<void>::Failure(madeClient.Error());
        }

        client = Move(madeClient.Value());
        config.client = client.Get();
        auto madeEngine = UniquePtr<Engine>::TryMake(allocator, allocator);
        if (!madeEngine) {
            return Result<void>::Failure(madeEngine.Error());
        }

        engine = Move(madeEngine.Value());
        if (auto started = engine->Initialize(config); !started) {
            return started;
        }

        Manager().SetTimeSource(&ClockSeconds);
        return Result<void>::Success();
    }

    ~EqsWorld() {
        if (engine) {
            CHECK(engine->Shutdown().IsOk());
        }

        engine.Reset();
        client.Reset();
    }

    World& Current() noexcept {
        auto world = client->WithInstance([](GameInstance& instance) noexcept {
            return reinterpret_cast<uptr>(instance.CurrentWorld());
        });
        return *reinterpret_cast<World*>(world.Value());
    }

    EnvQueryManager& Manager() noexcept {
        return *Current().GetSubsystem<EnvQueryManager>();
    }

    // root SceneComponent를 가진 Actor를 at에 yaw(도)로 둔다.
    ObjectHandle ActorAt(const Vec3d& at, double yaw = 0.0) noexcept {
        World& world = Current();
        auto actor = world.SpawnActor<Actor>();
        if (!actor) {
            return {};
        }

        auto root = world.AddComponent<SceneComponent>(actor.Value());
        if (!root) {
            return {};
        }

        (void)world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            (void)scene.SetRelativeLocation(at);
            (void)scene.SetRelativeRotation(Rotator<double>(0.0, yaw, 0.0).ToQuaternion());
        });
        auto rooted = world.With<Actor>(actor.Value(), [&](Actor& value) noexcept {
            return value.SetRootComponent(root.Value());
        });
        return rooted ? actor.Value() : ObjectHandle{};
    }

    SharedPtr<EnvQueryResult> RunInstant(const SharedPtr<const EnvQueryTemplate>& query,
                                         ObjectHandle owner, EnvQueryRunMode mode) noexcept {
        EnvQueryRequest request(allocator, query, owner);
        return Manager().RunInstantQuery(request, mode);
    }

    SystemAllocator allocator;
    GameInstanceConfig game;
    static constexpr usize MaxExtraSubsystems = 3;
    static constexpr usize MaxSubsystems = 2 + MaxExtraSubsystems;
    WorldSubsystemType subsystems[MaxSubsystems];
    EngineConfig config;
    UniquePtr<GameInstanceClient> client;
    UniquePtr<Engine> engine;
};

// 결과 item 위치다.
inline Vec3d ItemAt(EqsWorld& world, const EnvQueryResult& result, usize index) noexcept {
    return result.ItemAsLocation(world.Current(), index);
}

} // namespace rocks::eqs_test
