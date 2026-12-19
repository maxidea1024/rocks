#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Level.generated.h>
#include <World/LevelTransform.h>
#include <World/LevelTransformSaveSwap.h>
#include <World/SceneComponent.generated.h>
#include <World/Private/LevelGraphTestAccess.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

// 레벨 Transform 시험이다(Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 PF9a): 편입
// 옵션의 Transform이 Scene Component에 T1a·T2 규칙으로 적용되고, 거부 조건·조회·저장 맞바꾸기가
// 맞는지. 기대값은 손으로 계산한 값이다(UE 좌표 — 양의 yaw 90도는 +X를 +Y로 돌린다).
using namespace rocks;
namespace world_level_transform_tests_file {

namespace {

constexpr double TransformTolerance = 1.0e-9;
// sin(45도) = cos(45도)다(yaw 90도 quaternion 성분).
constexpr double HalfRightAngle = 0.70710678118654752440;

Quatd YawRightAngle() noexcept {
    return Quatd(0.0, 0.0, HalfRightAngle, HalfRightAngle);
}

bool NearVector(const Vec3d& value, double x, double y, double z) noexcept {
    const bool same = fabs(value.x - x) <= TransformTolerance &&
                      fabs(value.y - y) <= TransformTolerance &&
                      fabs(value.z - z) <= TransformTolerance;
    if (!same) {
        printf("  vector (%.12g, %.12g, %.12g), expected (%g, %g, %g)\n", value.x, value.y, value.z,
               x, y, z);
    }

    return same;
}

bool NearRotation(const Quatd& value, const Quatd& expected) noexcept {
    const bool same = value.Equals(expected, TransformTolerance);
    if (!same) {
        printf("  rotation (%.12g, %.12g, %.12g, %.12g), expected (%.12g, %.12g, %.12g, %.12g)\n",
               value.x, value.y, value.z, value.w, expected.x, expected.y, expected.z, expected.w);
    }

    return same;
}

// 두 Transform이 성분까지 같은지다(byte 비교 대신 — -0과 +0은 같은 값으로 본다).
bool SameTransform(const Transform& left, const Transform& right) noexcept {
    return left.translation.x == right.translation.x && left.translation.y == right.translation.y &&
           left.translation.z == right.translation.z && left.rotation.x == right.rotation.x &&
           left.rotation.y == right.rotation.y && left.rotation.z == right.rotation.z &&
           left.rotation.w == right.rotation.w && left.scale.x == right.scale.x &&
           left.scale.y == right.scale.y && left.scale.z == right.scale.z;
}

LevelAdoptOptions MovedOptions(Guid instance, const Transform& levelTransform) noexcept {
    LevelAdoptOptions options;
    options.levelInstanceGuid = instance;
    options.levelTransform = levelTransform;
    return options;
}

struct TransformFixture {
    TransformFixture() noexcept : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk();
        WorldDesc desc;
        desc.name = "LevelTransform";
        desc.context = {0x4c56544full, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.kind = WorldKind::Game;
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~TransformFixture() {
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    // root에서 저장한 그래프를 이 World registry로 다시 읽는다(편입 전 — 장부 밖).
    Result<RootRef<Object>> SaveAndReload(ObjectHandle root) noexcept {
        auto bytes = SaveObjectGraph(allocator, world->Objects(), world->Access(), root);
        if (!bytes) {
            return Result<RootRef<Object>>::Failure(bytes.Error());
        }

        auto permit = world->BeginExternalCreation();
        if (!permit) {
            return Result<RootRef<Object>>::Failure(permit.Error());
        }

        ObjectGraphLoadOptions options;
        options.worldOnlyCreationKey = permit.Value().CreationKey();
        return LoadObjectGraph(allocator, world->Objects(), types, world->Access(),
                               bytes.Value().View(), options);
    }

    Guid Instance() noexcept {
        return Guid{InstanceGuidHigh, ++instanceCount};
    }

    static constexpr uint64 InstanceGuidHigh = 0x1E7E1A5F00000000ull;
    uint64 instanceCount = 0;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
    UniquePtr<World> world;
};

// 편입 전 그래프다. Actor A: root S1(상대 위치 (100, 0, 0)) · 자식 S2(상대 위치 (0, 50, 0)).
// Actor B: root S3(상대 scale (5, 5, 5)) · 자식 S4(absolute 위치, (10, 0, 0)) · 자식 S5(absolute
// 회전, 항등) · 자식 S6(absolute scale, (3, 3, 3)).
struct TransformGraph {
    RootRef<Object> root;
    ObjectHandle level;
    ObjectHandle s[6];
};

// actor의 index번째 Component다.
ObjectHandle ComponentAt(World& world, ObjectHandle actor, usize index) noexcept {
    ObjectHandle found;
    (void)world.With<Actor>(actor, [&](Actor& value) noexcept {
        if (index < value.Components().Size()) {
            found = value.Components()[index];
        }
    });
    return found;
}

bool BuildTransformGraph(TransformFixture& fixture, TransformGraph& graph) noexcept {
    World& world = *fixture.world;
    auto source = world.CreateLevel("Graph");
    if (!source) {
        return false;
    }

    SpawnParams params;
    params.level = source.Value();
    auto a = world.SpawnActor<Actor>(params);
    auto b = world.SpawnActor<Actor>(params);
    if (!a || !b) {
        return false;
    }

    ObjectHandle made[6];
    for (usize i = 0; i < 6; ++i) {
        auto added = world.AddComponent<SceneComponent>(i < 2 ? a.Value() : b.Value());
        if (!added) {
            return false;
        }

        made[i] = added.Value();
    }

    auto with = [&](ObjectHandle component, auto&& apply) noexcept {
        return world
            .With<SceneComponent>(component,
                                  [&](SceneComponent& value) noexcept { return apply(value); })
            .IsOk();
    };
    auto setRoot = [&](ObjectHandle actor, ObjectHandle component) noexcept {
        return world
            .With<Actor>(actor,
                         [&](Actor& value) noexcept { return value.SetRootComponent(component); })
            .IsOk();
    };
    const bool built =
        setRoot(a.Value(), made[0]) && setRoot(b.Value(), made[2]) &&
        with(made[0],
             [](SceneComponent& c) noexcept {
                 return c.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
             }) &&
        with(made[1],
             [&](SceneComponent& c) noexcept {
                 if (auto attached = c.AttachTo(made[0]); !attached) {
                     return attached;
                 }

                 return c.SetRelativeLocation(Vec3d(0.0, 50.0, 0.0));
             }) &&
        with(made[2],
             [](SceneComponent& c) noexcept { return c.SetRelativeScale(Vec3d(5.0, 5.0, 5.0)); }) &&
        with(made[3],
             [&](SceneComponent& c) noexcept {
                 if (auto attached = c.AttachTo(made[2]); !attached) {
                     return attached;
                 }

                 if (auto absolute = c.SetAbsolute(true, false, false); !absolute) {
                     return absolute;
                 }

                 return c.SetRelativeLocation(Vec3d(10.0, 0.0, 0.0));
             }) &&
        with(made[4],
             [&](SceneComponent& c) noexcept {
                 if (auto attached = c.AttachTo(made[2]); !attached) {
                     return attached;
                 }

                 return c.SetAbsolute(false, true, false);
             }) &&
        with(made[5], [&](SceneComponent& c) noexcept {
            if (auto attached = c.AttachTo(made[2]); !attached) {
                return attached;
            }

            if (auto absolute = c.SetAbsolute(false, false, true); !absolute) {
                return absolute;
            }

            return c.SetRelativeScale(Vec3d(3.0, 3.0, 3.0));
        });
    if (!built) {
        return false;
    }

    auto reloaded = fixture.SaveAndReload(source.Value());
    if (!reloaded) {
        return false;
    }

    graph.root = Move(reloaded.Value());
    graph.level = graph.root.Handle();
    ObjectHandle actors[2];
    const bool listed = world
                            .With<Level>(graph.level,
                                         [&](Level& level) noexcept {
                                             if (level.Actors().Size() != 2) {
                                                 return false;
                                             }

                                             actors[0] = level.Actors()[0];
                                             actors[1] = level.Actors()[1];
                                             return true;
                                         })
                            .IsOk();
    if (!listed) {
        return false;
    }

    // 저장 순서는 BFS(Level → actors → components)라 원본과 같은 배열 순서다.
    for (usize i = 0; i < 6; ++i) {
        graph.s[i] = ComponentAt(world, i < 2 ? actors[0] : actors[1], i < 2 ? i : i - 2);
        if (graph.s[i].IsNull()) {
            return false;
        }
    }

    return true;
}

Transform RelativeOf(World& world, ObjectHandle component) noexcept {
    Transform out;
    (void)world.With<SceneComponent>(
        component, [&](SceneComponent& value) noexcept { out = value.RelativeTransform(); });
    return out;
}

// 편입되지 않았는지(장부 밖 그대로)다.
bool StillUnadopted(World& world, ObjectHandle level) noexcept {
    bool listed = false;
    world.ForEachLevel([&](ObjectHandle each) noexcept { listed = listed || each == level; });
    return !listed;
}

// needle을 담은 Error 수를 센다(Manual 모드 LogSystem에 붙여 Pump로 받는다).
class ErrorCounter final : public RuntimeLogSink {
public:
    explicit ErrorCounter(StringView text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView text = event.message;
        if (event.level != LogLevel::Error) {
            return Result<void>::Success();
        }

        for (usize start = 0; start + needle.ByteCount() <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle.Data(), needle.ByteCount()) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    StringView needle;
    uint32 count = 0;
};

// Adopted 알림 때 보인 레벨 Transform이다.
struct TransformEvents {
    static void Record(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept {
        if (change != LevelChange::Adopted) {
            return;
        }

        auto* events = static_cast<TransformEvents*>(owner);
        auto value = world.GetLevelTransform(level);
        events->seen = static_cast<bool>(value);
        if (value) {
            events->transform = value.Value();
        }
    }

    bool seen = false;
    Transform transform;
};

} // namespace

// 16.42.2절 T1a·T2: 부모 없는 Component는 모든 성분, 부모 있는 Component는 absolute 성분만
// 옮긴다(이동 (1000, 0, 0), yaw 90도, scale 2).
TEST(LevelTransform_RootAndAbsoluteComponents) {
    TransformFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    TransformGraph graph;
    REQUIRE(BuildTransformGraph(fixture, graph));
    Transform level;
    level.translation = Vec3d(1000.0, 0.0, 0.0);
    level.rotation = YawRightAngle();
    level.scale = Vec3d(2.0, 2.0, 2.0);
    REQUIRE(world.AdoptLevel(Move(graph.root), MovedOptions(fixture.Instance(), level)));

    // S1(root): (100, 0, 0) → scale (200, 0, 0) → yaw (0, 200, 0) → 이동 (1000, 200, 0).
    CHECK(world.With<SceneComponent>(graph.s[0], [&](SceneComponent& c) noexcept {
        CHECK(NearVector(c.WorldLocation(), 1000.0, 200.0, 0.0));
        CHECK(NearRotation(c.WorldQuaternion(), YawRightAngle()));
        CHECK(NearVector(c.WorldScale3D(), 2.0, 2.0, 2.0));
    }));
    // S2: 상대 값 그대로 — 부모를 따라 (0, 50, 0) → scale 2 (0, 100, 0) → yaw (-100, 0, 0) →
    // (900, 200, 0).
    CHECK(world.With<SceneComponent>(graph.s[1], [&](SceneComponent& c) noexcept {
        CHECK(NearVector(c.RelativeLocation(), 0.0, 50.0, 0.0));
        CHECK(NearVector(c.WorldLocation(), 900.0, 200.0, 0.0));
    }));
    // S3(root): 위치 (1000, 0, 0), scale 5 × 2 = 10.
    CHECK(world.With<SceneComponent>(graph.s[2], [&](SceneComponent& c) noexcept {
        CHECK(NearVector(c.WorldLocation(), 1000.0, 0.0, 0.0));
        CHECK(NearVector(c.WorldScale3D(), 10.0, 10.0, 10.0));
    }));
    // S4(absolute 위치): (10, 0, 0) → (20, 0, 0) → (0, 20, 0) → (1000, 20, 0). 회전·scale은
    // 부모를 따른다.
    CHECK(world.With<SceneComponent>(graph.s[3], [&](SceneComponent& c) noexcept {
        CHECK(NearVector(c.RelativeLocation(), 1000.0, 20.0, 0.0));
        CHECK(NearVector(c.WorldLocation(), 1000.0, 20.0, 0.0));
        CHECK(NearVector(c.WorldScale3D(), 10.0, 10.0, 10.0));
    }));
    // S5(absolute 회전): 상대 회전이 yaw 90도가 된다. 위치는 부모를 따른다(원점 → (1000, 0, 0)).
    CHECK(world.With<SceneComponent>(graph.s[4], [&](SceneComponent& c) noexcept {
        CHECK(NearRotation(c.RelativeTransform().rotation, YawRightAngle()));
        CHECK(NearRotation(c.WorldQuaternion(), YawRightAngle()));
        CHECK(NearVector(c.WorldLocation(), 1000.0, 0.0, 0.0));
    }));
    // S6(absolute scale): 3 × 2 = 6(부모 scale 10을 따르지 않는다).
    CHECK(world.With<SceneComponent>(graph.s[5], [&](SceneComponent& c) noexcept {
        CHECK(NearVector(c.RelativeTransform().scale, 6.0, 6.0, 6.0));
        CHECK(NearVector(c.WorldScale3D(), 6.0, 6.0, 6.0));
    }));
    REQUIRE(world.Shutdown());
}

// 16.42.2절 T1a: 회전과 비균등 scale을 함께 가진 Transform과 거울(음수 scale) Transform은
// 성분별 규칙이다(행렬 곱이 아니다).
TEST(LevelTransform_RotationWithNonUniformScaleAndMirror) {
    struct Case {
        Vec3d scale;
        Vec3d location;
    };

    // root S1 (100, 0, 0): scale (1, 2, 3) → (100, 0, 0) → yaw (0, 100, 0). 거울 (-1, 1, 1) →
    // (-100, 0, 0) → yaw (0, -100, 0).
    const Case cases[] = {
        {Vec3d(1.0, 2.0, 3.0), Vec3d(0.0, 100.0, 0.0)},
        {Vec3d(-1.0, 1.0, 1.0), Vec3d(0.0, -100.0, 0.0)},
    };
    for (const Case& each : cases) {
        TransformFixture fixture;
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        TransformGraph graph;
        REQUIRE(BuildTransformGraph(fixture, graph));
        Transform level;
        level.rotation = YawRightAngle();
        level.scale = each.scale;
        REQUIRE(world.AdoptLevel(Move(graph.root), MovedOptions(fixture.Instance(), level)));
        const Transform s1 = RelativeOf(world, graph.s[0]);
        CHECK(NearVector(s1.translation, each.location.x, each.location.y, each.location.z));
        CHECK(NearRotation(s1.rotation, YawRightAngle()));
        CHECK(NearVector(s1.scale, each.scale.x, each.scale.y, each.scale.z));
        // S3 scale 5는 성분별로 곱한다.
        const Transform s3 = RelativeOf(world, graph.s[2]);
        CHECK(NearVector(s3.scale, 5.0 * each.scale.x, 5.0 * each.scale.y, 5.0 * each.scale.z));
        // 공용 함수와 같은 값이다(T4·T5가 같은 함수를 쓴다).
        Transform original;
        original.translation = Vec3d(100.0, 0.0, 0.0);
        CHECK(
            SameTransform(s1, ApplyLevelTransformTo(level, original, LevelTransformParts::All())));
        // 역변환을 다시 적용하면 원래 값이다(부동소수점 허용 오차).
        const Transform back =
            ApplyLevelTransformTo(InverseLevelTransform(level), s1, LevelTransformParts::All());
        CHECK(NearVector(back.translation, 100.0, 0.0, 0.0));
        CHECK(NearRotation(back.rotation, Quatd::Identity()));
        CHECK(NearVector(back.scale, 1.0, 1.0, 1.0));
        REQUIRE(world.Shutdown());
    }
}

// 16.42.2절 T2: 편입이 끊은 부착(묶음 밖 부모, Static → Movable)은 끊긴 뒤 root 규칙(모든 성분)으로
// 옮긴다.
TEST(LevelTransform_CutAttachmentsMoveAsRoot) {
    using Access = detail::LevelGraphTestAccess;
    for (const bool mobilityCut : {false, true}) {
        TransformFixture fixture;
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        TransformGraph graph;
        REQUIRE(BuildTransformGraph(fixture, graph));
        if (mobilityCut) {
            REQUIRE(world.With<SceneComponent>(graph.s[1], [](SceneComponent& c) noexcept {
                c.SetMobility(ComponentMobility::Static);
            }));
        } else {
            auto outsider = world.SpawnActor<Actor>();
            REQUIRE(outsider);
            auto scene = world.AddComponent<SceneComponent>(outsider.Value());
            REQUIRE(scene);
            REQUIRE(Access::SetAttachParent(world, graph.s[1], scene.Value(), ""));
        }

        Transform level;
        level.translation = Vec3d(1000.0, 0.0, 0.0);
        REQUIRE(world.AdoptLevel(Move(graph.root), MovedOptions(fixture.Instance(), level)));
        CHECK(world.With<SceneComponent>(graph.s[1], [&](SceneComponent& c) noexcept {
            CHECK(c.Parent().IsNull());
            CHECK(NearVector(c.RelativeLocation(), 1000.0, 50.0, 0.0));
            CHECK(NearVector(c.WorldLocation(), 1000.0, 50.0, 0.0));
        }));
        REQUIRE(world.Shutdown());
    }
}

// 16.42.2절 T2: 항등(허용 오차 안 포함)으로 편입한 결과는 옵션을 주지 않은 결과와 값까지 같다.
TEST(LevelTransform_IdentityChangesNothing) {
    Transform tiny;
    tiny.translation = Vec3d(1.0e-6, 0.0, 0.0);
    const Transform identities[] = {Transform{}, tiny};
    Transform baseline[6];
    {
        TransformFixture fixture;
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        TransformGraph graph;
        REQUIRE(BuildTransformGraph(fixture, graph));
        LevelAdoptOptions options;
        options.levelInstanceGuid = fixture.Instance();
        REQUIRE(world.AdoptLevel(Move(graph.root), Move(options)));
        for (usize i = 0; i < 6; ++i) {
            baseline[i] = RelativeOf(world, graph.s[i]);
        }

        REQUIRE(world.Shutdown());
    }

    for (const Transform& identity : identities) {
        CHECK(IsIdentityLevelTransform(identity));
        TransformFixture fixture;
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        TransformGraph graph;
        REQUIRE(BuildTransformGraph(fixture, graph));
        REQUIRE(world.AdoptLevel(Move(graph.root), MovedOptions(fixture.Instance(), identity)));
        for (usize i = 0; i < 6; ++i) {
            CHECK(SameTransform(RelativeOf(world, graph.s[i]), baseline[i]));
        }

        REQUIRE(world.Shutdown());
    }
}

// 16.42.2절 T3: 유효하지 않은 값(NaN·0 scale)과 main + 항등 아닌 값은 InvalidArgument이고 World가
// 그대로다. 음수 scale은 받는다. 거부는 원인별 Error 한 줄이다(main 거부가 WorldSettings 검사가
// 아니라 T3에서 났는지 문구로 가린다).
TEST(LevelTransform_RejectsInvalidAndMain) {
    // sink는 LogSystem보다 먼저 선언한다(LogSystem이 먼저 소멸해야 한다).
    ErrorCounter invalidErrors("the level transform is not finite");
    ErrorCounter mainErrors("the main level cannot be adopted with a level transform");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(invalidErrors) && logs.AddSink(mainErrors));
    LogInstallScope installed(logs);
    Transform nan;
    nan.translation = Vec3d(NAN, 0.0, 0.0);
    Transform zero;
    zero.scale = Vec3d(1.0, 0.0, 1.0);
    Transform moved;
    moved.translation = Vec3d(10.0, 0.0, 0.0);
    Transform mirror;
    mirror.scale = Vec3d(-1.0, 1.0, 1.0);
    CHECK(!IsAcceptableLevelTransform(nan));
    CHECK(!IsAcceptableLevelTransform(zero));
    CHECK(IsAcceptableLevelTransform(moved));
    CHECK(IsAcceptableLevelTransform(mirror));

    struct Case {
        Transform transform;
        bool main;
    };

    const Case cases[] = {{nan, false}, {zero, false}, {moved, true}};
    for (const Case& each : cases) {
        TransformFixture fixture;
        REQUIRE(fixture.registered);
        World& world = *fixture.world;
        REQUIRE(world.Initialize());
        TransformGraph graph;
        REQUIRE(BuildTransformGraph(fixture, graph));
        const Transform before = RelativeOf(world, graph.s[0]);
        auto keep = world.Objects().TryPin<Object>(world.Access(), graph.level);
        REQUIRE(keep);
        LevelAdoptOptions options;
        options.levelTransform = each.transform;
        options.main = each.main;
        if (!each.main) {
            options.levelInstanceGuid = fixture.Instance();
        }

        auto adopted = world.AdoptLevel(Move(graph.root), Move(options));
        CHECK(!adopted && adopted.Error() == ErrorCode::InvalidArgument);
        CHECK(StillUnadopted(world, graph.level));
        CHECK(SameTransform(RelativeOf(world, graph.s[0]), before));
        keep.Value().Reset();
        REQUIRE(world.Shutdown());
    }

    (void)logs.Pump();
    CHECK(invalidErrors.count == 2);
    CHECK(mainErrors.count == 1);
}

// 16.42.2절 T1: 레코드의 Transform은 Adopted 알림 안에서 이미 보이고 GetLevelTransform으로
// 돌아온다. CreateLevel Level은 항등, 모르는 Level은 StaleHandle이다(다른 Level getter와 같다).
TEST(LevelTransform_VisibleInAdoptedListener) {
    TransformFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    TransformEvents events;
    REQUIRE(world.AddLevelListener(&TransformEvents::Record, &events));
    TransformGraph graph;
    REQUIRE(BuildTransformGraph(fixture, graph));
    Transform level;
    level.translation = Vec3d(0.0, 0.0, 300.0);
    level.rotation = YawRightAngle();
    const ObjectHandle adoptedLevel = graph.level;
    REQUIRE(world.AdoptLevel(Move(graph.root), MovedOptions(fixture.Instance(), level)));
    CHECK(events.seen);
    CHECK(SameTransform(events.transform, level));
    auto stored = world.GetLevelTransform(adoptedLevel);
    REQUIRE(stored);
    CHECK(SameTransform(stored.Value(), level));

    auto created = world.CreateLevel("Plain");
    REQUIRE(created);
    auto plain = world.GetLevelTransform(created.Value());
    REQUIRE(plain);
    CHECK(SameTransform(plain.Value(), Transform{}));
    REQUIRE(world.Shutdown());
}

TEST(LevelTransform_GetUnknownLevelStale) {
    TransformFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    CHECK(world.GetLevelTransform(ObjectHandle{}).Error() == ErrorCode::StaleHandle);
    // 편입 전 그래프의 Level도 장부 밖이다.
    TransformGraph graph;
    REQUIRE(BuildTransformGraph(fixture, graph));
    CHECK(world.GetLevelTransform(graph.level).Error() == ErrorCode::StaleHandle);
    graph.root.Reset();
    REQUIRE(world.Shutdown());
}

// 16.42.2절 T5: 저장 맞바꾸기는 옮긴 Level의 Scene Component 상대 Transform을 레벨 좌표로 두고
// End(소멸)가 되돌린다. 항등 Level·장부 밖 Level은 바꾸지 않는다. 실행 중 Spawn한 Actor도 같은
// 규칙이다.
TEST(LevelTransform_SaveSwapRestores) {
    TransformFixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    TransformGraph graph;
    REQUIRE(BuildTransformGraph(fixture, graph));
    Transform level;
    level.translation = Vec3d(1000.0, 0.0, 0.0);
    level.rotation = YawRightAngle();
    level.scale = Vec3d(2.0, 2.0, 2.0);
    const ObjectHandle levelHandle = graph.level;
    REQUIRE(world.AdoptLevel(Move(graph.root), MovedOptions(fixture.Instance(), level)));
    // 실행 중 Spawn한 Actor(spawnedActors)의 root다.
    SpawnParams params;
    params.level = levelHandle;
    auto spawned = world.SpawnActor<Actor>(params);
    REQUIRE(spawned);
    auto spawnedRoot = world.AddComponent<SceneComponent>(spawned.Value());
    REQUIRE(spawnedRoot);
    REQUIRE(world.With<Actor>(spawned.Value(), [&](Actor& actor) noexcept {
        return actor.SetRootComponent(spawnedRoot.Value());
    }));
    REQUIRE(world.With<SceneComponent>(spawnedRoot.Value(), [](SceneComponent& c) noexcept {
        return c.SetRelativeLocation(Vec3d(1000.0, 40.0, 0.0));
    }));

    Transform moved[6];
    for (usize i = 0; i < 6; ++i) {
        moved[i] = RelativeOf(world, graph.s[i]);
    }

    {
        LevelTransformSaveSwap swap(fixture.allocator);
        REQUIRE(swap.Begin(world.Objects(), world.Access(), levelHandle));
        CHECK(swap.Begin(world.Objects(), world.Access(), levelHandle).Error() ==
              ErrorCode::InvalidArgument);
        // root S1·S3·Spawn root와 absolute 셋(S4·S5·S6)만 바꾼다(S2는 부모 있는 비 absolute).
        CHECK(swap.ChangedCount() == 6);
        CHECK(NearVector(RelativeOf(world, graph.s[0]).translation, 100.0, 0.0, 0.0));
        CHECK(NearRotation(RelativeOf(world, graph.s[0]).rotation, Quatd::Identity()));
        CHECK(NearVector(RelativeOf(world, graph.s[0]).scale, 1.0, 1.0, 1.0));
        CHECK(SameTransform(RelativeOf(world, graph.s[1]), moved[1]));
        CHECK(NearVector(RelativeOf(world, graph.s[2]).scale, 5.0, 5.0, 5.0));
        CHECK(NearVector(RelativeOf(world, graph.s[3]).translation, 10.0, 0.0, 0.0));
        CHECK(NearRotation(RelativeOf(world, graph.s[4]).rotation, Quatd::Identity()));
        CHECK(NearVector(RelativeOf(world, graph.s[5]).scale, 3.0, 3.0, 3.0));
        // Spawn root (1000, 40, 0) → 이동 빼기 (0, 40, 0) → yaw -90 (40, 0, 0) → scale ½ (20, 0,
        // 0).
        CHECK(NearVector(RelativeOf(world, spawnedRoot.Value()).translation, 20.0, 0.0, 0.0));
    }

    // 소멸이 되돌렸다(정확히 같은 값).
    for (usize i = 0; i < 6; ++i) {
        CHECK(SameTransform(RelativeOf(world, graph.s[i]), moved[i]));
    }

    CHECK(NearVector(RelativeOf(world, spawnedRoot.Value()).translation, 1000.0, 40.0, 0.0));

    // End 뒤 다시 시작할 수 있고, End는 두 번 불러도 된다.
    LevelTransformSaveSwap again(fixture.allocator);
    REQUIRE(again.Begin(world.Objects(), world.Access(), levelHandle));
    again.End();
    again.End();
    CHECK(again.ChangedCount() == 0);
    CHECK(SameTransform(RelativeOf(world, graph.s[0]), moved[0]));

    // 항등 Level·장부 밖 Level은 바꾸지 않는다.
    auto plain = world.CreateLevel("Plain");
    REQUIRE(plain);
    LevelTransformSaveSwap identity(fixture.allocator);
    REQUIRE(identity.Begin(world.Objects(), world.Access(), plain.Value()));
    CHECK(identity.ChangedCount() == 0);
    TransformGraph outside;
    REQUIRE(BuildTransformGraph(fixture, outside));
    LevelTransformSaveSwap unadopted(fixture.allocator);
    REQUIRE(unadopted.Begin(world.Objects(), world.Access(), outside.level));
    CHECK(unadopted.ChangedCount() == 0);
    // Level이 아닌 handle은 TypeMismatch다.
    LevelTransformSaveSwap wrong(fixture.allocator);
    CHECK(wrong.Begin(world.Objects(), world.Access(), graph.s[0]).Error() ==
          ErrorCode::TypeMismatch);
    outside.root.Reset();
    REQUIRE(world.Shutdown());
}

} // namespace world_level_transform_tests_file
