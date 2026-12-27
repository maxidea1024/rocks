#include "SplineMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/Level.generated.h>
#include <World/Physics/PhysicsScene.h>
#include <WorldIntegration/Components/SplineMeshCookedCollision.h>

// 휘는 메시 컴포넌트의 값·bounds·저장 시험이다(Docs/Design/EngineRuntime 46.10절 시험 2·3·6).
using namespace rocks;

namespace rocks {

// 저장 데이터처럼 setter를 거치지 않고 값을 넣는다.
struct SplineMeshTestAccess {
    static void LoadParams(SplineMeshComponent& mesh, const SplineMeshParams& params) noexcept {
        mesh.splineParams_ = params;
    }
};

} // namespace rocks

namespace spline_mesh_component_tests_file {

namespace {

using namespace rocks::test::spline_mesh_test_support;

constexpr double Infinite = HUGE_VAL;

// 필드 하나를 경로로 쓴다(setter의 Apply를 거친다 — 인스펙터·undo와 같은 길).
Result<void> WriteDouble(SplineMeshWorld& scene, ObjectHandle component, const char* text,
                         double number) noexcept {
    auto lease = scene.types.Acquire(ObjectTypeIdOf<SplineMeshComponent>());
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    PropertyPathBuffer path;
    if (auto parsed = ParsePropertyPath(lease.Value(), text, path); !parsed) {
        return parsed;
    }

    FieldValue value(scene.allocator);
    value.kind = ValueKind::Float64;
    value.float64 = number;
    return PathWrite(scene.world->Objects(), scene.world->Access(), component, path.View(), value);
}

// 판 메시의 상자만 아는 source다(레벨 저장이 원본에서 읽은 상자를 주는 자리).
class SlabBoundsSource final : public ComponentAssetBoundsSource {
public:
    explicit SlabBoundsSource(const ComponentBounds& bounds) noexcept : bounds_(bounds) {
    }

    bool Find(const AssetId& asset, ComponentBounds& local) noexcept override {
        if (asset != SlabAsset) {
            return false;
        }

        local = bounds_;
        return true;
    }

private:
    ComponentBounds bounds_;
};

bool SameComponentBounds(const ComponentBounds& a, const ComponentBounds& b) noexcept {
    return a.origin == b.origin && a.boxExtent == b.boxExtent && a.sphereRadius == b.sphereRadius;
}

ErrorCode CodeOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

} // namespace

// 기본값은 UE 생성자와 같다: Static, NoCollision, 100 cm 곧은 곡선, X축, 위는 +Z.
TEST(SplineMesh_DefaultsMatchUe) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    auto actor = scene.world->SpawnActor<StaticMeshActor>();
    REQUIRE(actor);
    auto added = scene.world->AddComponent<SplineMeshComponent>(actor.Value());
    REQUIRE(added);
    REQUIRE(scene.world->With<SplineMeshComponent>(
        added.Value(), [](SplineMeshComponent& mesh) noexcept {
            CHECK(mesh.Mobility() == ComponentMobility::Static);
            CHECK(mesh.CollisionProfileName() == StringView("NoCollision"));
            CHECK(mesh.GetSpline() == SplineMeshParams());
            CHECK(mesh.GetSpline().endPos == Vec3d(100.0, 0.0, 0.0));
            CHECK(mesh.GetSpline().startTangent == Vec3d(100.0, 0.0, 0.0));
            CHECK(mesh.SplineUpDir() == Vec3d::UnitZ());
            CHECK(mesh.ForwardAxis() == SplineMeshAxis::X);
            CHECK(mesh.SplineBoundaryMin() == 0.0f && mesh.SplineBoundaryMax() == 0.0f);
            CHECK(!mesh.SmoothsRollAndScale() && !mesh.NeverNeedsCookedCollisionData());
            // 메시가 없으면 형상도 천 몫도 없다.
            CHECK(mesh.ClothEnvironment() == nullptr);
        }));
}

// setter마다 제 값만 바꾼다. 잘못된 값은 InvalidArgument이고 아무것도 바꾸지 않는다.
TEST(SplineMesh_SettersValidate) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [](SplineMeshComponent& mesh) noexcept {
        SplineMeshParams expected;
        expected.startPos = Vec3d(1.0, 2.0, 3.0);
        expected.startTangent = Vec3d(4.0, 5.0, 6.0);
        expected.endPos = Vec3d(7.0, 8.0, 9.0);
        expected.endTangent = Vec3d(10.0, 11.0, 12.0);
        expected.startScale = Vec2d(1.5, 2.5);
        expected.endScale = Vec2d(-1.0, 3.0);
        expected.startRoll = 0.25;
        expected.endRoll = -0.5;
        expected.startOffset = Vec2d(3.0, 4.0);
        expected.endOffset = Vec2d(5.0, 6.0);
        CHECK(mesh.SetStartPosition(expected.startPos));
        CHECK(mesh.SetStartTangent(expected.startTangent));
        CHECK(mesh.SetEndPosition(expected.endPos));
        CHECK(mesh.SetEndTangent(expected.endTangent));
        CHECK(mesh.SetStartScale(expected.startScale));
        CHECK(mesh.SetEndScale(expected.endScale));
        CHECK(mesh.SetStartRoll(expected.startRoll));
        CHECK(mesh.SetEndRoll(expected.endRoll));
        CHECK(mesh.SetStartOffset(expected.startOffset));
        CHECK(mesh.SetEndOffset(expected.endOffset));
        CHECK(mesh.GetSpline() == expected);
        CHECK(mesh.SetStartAndEnd(Vec3d::Zero(), Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()));
        expected.startPos = Vec3d::Zero();
        expected.startTangent = Vec3d::UnitX();
        expected.endPos = Vec3d::UnitY();
        expected.endTangent = Vec3d::UnitZ();
        CHECK(mesh.GetSpline() == expected);

        const Vec3d badVector(0.0, Infinite, 0.0);
        const Vec2d badPair(Infinite, 0.0);
        CHECK(CodeOf(mesh.SetStartPosition(badVector)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetStartTangent(badVector)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetEndPosition(badVector)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetEndTangent(badVector)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetStartScale(badPair)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetEndScale(badPair)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetStartRoll(Infinite)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetEndRoll(Infinite)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetStartOffset(badPair)) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetEndOffset(badPair)) == ErrorCode::InvalidArgument);
        // float로 옮기면 무한대가 되는 값도 받지 않는다.
        CHECK(CodeOf(mesh.SetEndPosition(Vec3d(0.0, 0.0, -1.0e39))) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetEndRoll(1.0e39)) == ErrorCode::InvalidArgument);
        SplineMeshParams shrunk = expected;
        shrunk.polyteClusterBoundsScale = 0.5f;
        CHECK(CodeOf(mesh.SetSpline(shrunk)) == ErrorCode::InvalidArgument);
        CHECK(mesh.GetSpline() == expected);

        CHECK(mesh.SetSplineUpDir(Vec3d(0.0, 3.0, 0.0)));
        CHECK(NearVector(mesh.SplineUpDir(), Vec3d::UnitY()));
        CHECK(CodeOf(mesh.SetSplineUpDir(Vec3d::Zero())) == ErrorCode::InvalidArgument);
        CHECK(CodeOf(mesh.SetSplineUpDir(badVector)) == ErrorCode::InvalidArgument);
        CHECK(NearVector(mesh.SplineUpDir(), Vec3d::UnitY()));

        CHECK(mesh.SetSplineBoundaries(10.0f, 90.0f));
        CHECK(CodeOf(mesh.SetSplineBoundaries(static_cast<float>(Infinite), 0.0f)) ==
              ErrorCode::InvalidArgument);
        CHECK(mesh.SplineBoundaryMin() == 10.0f && mesh.SplineBoundaryMax() == 90.0f);
        mesh.SetForwardAxis(SplineMeshAxis::Z);
        mesh.SetSmoothInterpRollScale(true);
        mesh.SetNeverNeedsCookedCollisionData(true);
        CHECK(mesh.ForwardAxis() == SplineMeshAxis::Z);
        CHECK(mesh.SmoothsRollAndScale() && mesh.NeverNeedsCookedCollisionData());
    }));
}

// bounds는 휜 상자다: 메시가 없으면 위치의 점, 곧으면 메시 상자, 활이면 꼭대기까지다. boundsScale과
// 컴포넌트 변환이 듣는다. Later는 UpdateMesh까지 미룬다.
TEST(SplineMesh_BoundsFollowSpline) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    Allocator& allocator = scene.allocator;
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        CHECK(NearVector(mesh.Bounds().boxExtent, Vec3d::Zero()));
        CHECK(mesh.SetSpline(ArchParams()));
        CHECK(NearVector(mesh.Bounds().boxExtent, Vec3d::Zero()));
        CHECK(mesh.SetSpline(SplineMeshParams()));

        REQUIRE(ApplySlab(mesh, allocator, true, false));
        CHECK(NearVector(mesh.Bounds().origin, Vec3d(SlabLength * 0.5, 0.0, 0.0)));
        CHECK(NearVector(mesh.Bounds().boxExtent,
                         Vec3d(SlabLength * 0.5, SlabHalfWidth, SlabHalfHeight)));

        CHECK(mesh.SetSpline(ArchParams(), SplineMeshUpdate::Later));
        CHECK(mesh.GetSpline() == ArchParams());
        CHECK(NearVector(mesh.Bounds().boxExtent,
                         Vec3d(SlabLength * 0.5, SlabHalfWidth, SlabHalfHeight)));
        mesh.UpdateMesh();
        const ComponentBounds arched = mesh.Bounds();
        // 단면 사이로 부푸는 몫만큼 더 클 수 있다(46.5절).
        const double top = arched.origin.z + arched.boxExtent.z;
        CHECK(top >= 500.0 + SlabHalfHeight - 1.0e-6 && top < 500.0 + SlabHalfHeight + 1.0);

        CHECK(mesh.SetBoundsScale(2.0f));
        CHECK(NearVector(mesh.Bounds().boxExtent, arched.boxExtent * 2.0));
        CHECK(NearVector(mesh.Bounds().origin, arched.origin));
        CHECK(mesh.SetBoundsScale(1.0f));
        CHECK(mesh.SetRelativeLocation(Vec3d(0.0, 0.0, 50.0)));
        CHECK(NearVector(mesh.Bounds().origin, arched.origin + Vec3d(0.0, 0.0, 50.0)));
        // Z로 90° 돌리면 길이가 Y를 따른다.
        CHECK(mesh.SetRelativeLocation(Vec3d::Zero()));
        CHECK(mesh.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
        CHECK(NearVector(mesh.Bounds().boxExtent,
                         Vec3d(arched.boxExtent.y, arched.boxExtent.x, arched.boxExtent.z)));
        CHECK(NearVector(mesh.Bounds().origin,
                         Vec3d(-arched.origin.y, arched.origin.x, arched.origin.z)));
    }));
}

// 에셋의 bounds 확장은 휜 상자의 단면만 키운다. 맞춤은 확장하지 않은 상자라 메시가 구간을 꽉
// 채운다.
TEST(SplineMesh_BoundsExtensionKeepsFit) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        REQUIRE(ApplySlab(mesh, scene.allocator, true, false));
        StaticMeshLoadInfo info(scene.allocator);
        REQUIRE(MakeSlabInfo(scene.allocator, true, false, info));
        // +X로 100, 위아래로 15를 더한 상자다.
        info.bounds.origin.x = SlabLength;
        info.bounds.boxExtent.x = SlabLength;
        info.bounds.boxExtent.z = SlabHalfHeight + 15.0;
        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        CHECK(mesh.Curve().RatioAlong(SlabLength) == 1.0);
        CHECK(NearVector(mesh.Curve().DeformPoint(Vec3d(SlabLength, 0.0, 0.0)),
                         Vec3d(SlabLength, 0.0, 0.0)));
        CHECK(NearVector(mesh.Bounds().boxExtent,
                         Vec3d(SlabLength * 0.5, SlabHalfWidth, SlabHalfHeight + 15.0)));
    }));
}

// 메시를 읽기 전의 저장도 휜 상자를 적는다(Docs/Design/WorldStreaming 2.5.1절): 에셋의 상자로 구한
// 월드 경계가 메시를 읽은 뒤의 값과 bit까지 같다. 모르는 에셋과 읽은 메시는 묻지 않는다.
TEST(SplineMesh_UnloadedBoundsMatchLoaded) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    StaticMeshLoadInfo info(scene.allocator);
    REQUIRE(MakeSlabInfo(scene.allocator, true, false, info));
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        SoftObjectRef<StaticMesh> reference(scene.allocator);
        REQUIRE(reference.TryAssign(OtherAsset, {}));
        REQUIRE(mesh.SetStaticMesh(reference));
        CHECK(mesh.SetSpline(ArchParams()));
        CHECK(mesh.SetBoundsScale(1.5f));
        CHECK(mesh.SetRelativeLocation(Vec3d(10.0, -20.0, 50.0)));
        CHECK(mesh.SetRelativeRotation(Rotator<double>(20.0, 35.0, 0.0).ToQuaternion()));

        SlabBoundsSource source(info.bounds);
        ComponentBounds unloaded;
        CHECK(!mesh.TryWorldBoundsFromAssets(source, unloaded));

        REQUIRE(reference.TryAssign(SlabAsset, {}));
        REQUIRE(mesh.SetStaticMesh(reference));
        REQUIRE(!mesh.HasLoadedMeshInfo());
        const auto placed = mesh.TryWorldTransform();
        REQUIRE(placed);
        const Transform world = placed.Value();
        ComponentBounds calculated;
        REQUIRE(mesh.TryWorldBoundsFromAssets(source, unloaded));
        REQUIRE(mesh.TryBoundsFromAssets(world, source, calculated));

        REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        CHECK(SameComponentBounds(unloaded, mesh.Bounds()));
        CHECK(SameComponentBounds(calculated, mesh.CalcBounds(world)));
        // 곧은 메시 상자(반지름 60 cm쯤)가 아니라 길이 1,000 cm의 활이다.
        CHECK(unloaded.sphereRadius > 500.0);
        CHECK(!mesh.TryWorldBoundsFromAssets(source, unloaded));
    }));
}

// 곡선의 나머지 값(up, 진행 축, 경계, smoothstep)도 각각 bounds와 body를 새로 만든다.
TEST(SplineMesh_EveryCurveValueUpdatesState) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    SplineMeshParams params = ArchParams();
    params.endScale = Vec2d(3.0, 1.0);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        CHECK(ApplySlab(mesh, scene.allocator, true, false));
        return mesh.SetSpline(params);
    }));
    struct State {
        ComponentBounds bounds;
        PhysicsBodyHandle body;
    };
    const auto read = [&]() noexcept {
        CHECK(scene.world->Tick(1.0 / 60.0));
        State state;
        CHECK(
            scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
                state.bounds = mesh.Bounds();
                state.body = mesh.PhysicsBody();
            }));
        return state;
    };
    const auto checkChanged = [&](State& last, bool movesBounds) noexcept {
        const State now = read();
        CHECK(!now.body.IsNull() && !(now.body == last.body));
        CHECK((now.bounds.boxExtent == last.bounds.boxExtent) != movesBounds);
        last = now;
    };
    const auto change = [&](auto&& apply) noexcept {
        CHECK(scene.world->With<SplineMeshComponent>(handle, apply));
    };
    State last = read();
    change([](SplineMeshComponent& mesh) noexcept { CHECK(mesh.SetSplineUpDir(Vec3d::UnitY())); });
    checkChanged(last, true);
    change([](SplineMeshComponent& mesh) noexcept { mesh.SetForwardAxis(SplineMeshAxis::Y); });
    checkChanged(last, true);
    change(
        [](SplineMeshComponent& mesh) noexcept { CHECK(mesh.SetSplineBoundaries(-60.0f, 30.0f)); });
    checkChanged(last, true);
    // smoothstep은 양 끝의 값을 바꾸지 않아 상자는 같을 수 있다. body는 새로 만든다.
    change([](SplineMeshComponent& mesh) noexcept { mesh.SetSmoothInterpRollScale(true); });
    const State smoothed = read();
    CHECK(!smoothed.body.IsNull() && !(smoothed.body == last.body));
}

// 저장된 잘못된 값은 등록할 때 고친다. 저장 데이터는 setter를 거치지 않는다.
TEST(SplineMesh_RegisterRepairsSavedValues) {
    SplineWarningCounter repairs("(SplineMeshValue)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(repairs));
    LogInstallScope installed(logs);

    SplineMeshWorld scene;
    REQUIRE(scene.started);
    auto actor = scene.world->SpawnActor<StaticMeshActor>();
    REQUIRE(actor);
    auto added = scene.world->AddComponentDeferred<SplineMeshComponent>(actor.Value());
    REQUIRE(added);
    REQUIRE(scene.world->With<SplineMeshComponent>(added.Value(),
                                                   [](SplineMeshComponent& mesh) noexcept {
                                                       SplineMeshParams bad;
                                                       bad.endPos = Vec3d(300.0, 0.0, 0.0);
                                                       bad.endRoll = Infinite;
                                                       SplineMeshTestAccess::LoadParams(mesh, bad);
                                                   }));
    REQUIRE(scene.world->FinishAddingComponent(added.Value()));
    (void)logs.Pump();
    CHECK(repairs.warnings == 1u);
    REQUIRE(scene.world->With<SplineMeshComponent>(added.Value(),
                                                   [](SplineMeshComponent& mesh) noexcept {
                                                       CHECK(mesh.GetSpline().endRoll == 0.0);
                                                       CHECK(mesh.GetSpline().endPos.x == 300.0);
                                                   }));
}

// 등록하지 않은 컴포넌트의 CurveFor는 저장 값을 등록할 때와 같은 규칙으로 고쳐 쓰고, 컴포넌트는
// 그대로 둔다. 쿠커가 쓴 키가 실행 중 키와 같아야 하기 때문이다.
TEST(SplineMesh_CurveForRepairsLikeRegistration) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    auto actor = scene.world->SpawnActor<StaticMeshActor>();
    REQUIRE(actor);
    auto added = scene.world->AddComponentDeferred<SplineMeshComponent>(actor.Value());
    REQUIRE(added);
    ComponentBounds box;
    box.origin = Vec3d(50.0, 0.0, 0.0);
    box.boxExtent = Vec3d(50.0, 20.0, 5.0);
    ContentHash deferred{};
    REQUIRE(scene.world->With<SplineMeshComponent>(
        added.Value(), [&](SplineMeshComponent& mesh) noexcept {
            SplineMeshParams bad = ArchParams();
            bad.startRoll = Infinite;
            bad.endScale.x = Infinite;
            SplineMeshTestAccess::LoadParams(mesh, bad);
            deferred = SplineMeshCookedCollision::KeyOf(mesh.CurveFor(box, box), SlabAsset);
            CHECK(mesh.GetSpline().startRoll == Infinite);
        }));
    REQUIRE(scene.world->FinishAddingComponent(added.Value()));
    REQUIRE(scene.world->With<SplineMeshComponent>(
        added.Value(), [&](SplineMeshComponent& mesh) noexcept {
            CHECK(mesh.GetSpline().startRoll == 0.0);
            CHECK(deferred == SplineMeshCookedCollision::KeyOf(mesh.CurveFor(box, box), SlabAsset));
        }));
}

// 같은 값을 다시 넣으면 물리 body를 다시 만들지 않는다. 다른 값이면 만든다. Later로 남긴 변경은
// 다음 Now가 함께 반영한다.
TEST(SplineMesh_SameValuesKeepBody) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    const auto body = [&]() noexcept {
        CHECK(scene.world->Tick(1.0 / 60.0));
        auto read = scene.world->With<SplineMeshComponent>(
            handle, [](SplineMeshComponent& mesh) noexcept { return mesh.PhysicsBody(); });
        return read ? read.Value() : PhysicsBodyHandle{};
    };
    const auto set = [&](const SplineMeshParams& params, SplineMeshUpdate update) noexcept {
        return scene.world->With<SplineMeshComponent>(
            handle,
            [&](SplineMeshComponent& mesh) noexcept { return mesh.SetSpline(params, update); });
    };
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        return ApplySlab(mesh, scene.allocator, true, false);
    }));
    const PhysicsBodyHandle first = body();
    REQUIRE(!first.IsNull());
    REQUIRE(set(SplineMeshParams(), SplineMeshUpdate::Now));
    CHECK(body() == first);

    REQUIRE(set(ArchParams(), SplineMeshUpdate::Later));
    CHECK(body() == first);
    // 값은 같지만 남은 변경이 있다.
    REQUIRE(set(ArchParams(), SplineMeshUpdate::Now));
    const PhysicsBodyHandle second = body();
    CHECK(!second.IsNull() && !(second == first));
    REQUIRE(set(ArchParams(), SplineMeshUpdate::Now));
    CHECK(body() == second);
}

// setter는 자기가 바꾼 필드만 한 번씩 알린다. 다시 만들기를 미뤄도 알린다. 필드를 직접 써도 같다.
TEST(SplineMesh_ChangesAreNotified) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());

    uint32 calls = 0;
    Guid last{};
    auto subscribed = scene.world->Objects().TrySubscribeAll(
        scene.world->Access(), handle,
        FieldChangeDelegate::CreateLambda([&](ObjectHandle object, Guid target) noexcept {
            CHECK(object == handle);
            ++calls;
            last = target;
        }));
    REQUIRE(subscribed);

    const auto edit = [&](auto function) noexcept {
        calls = 0;
        return static_cast<bool>(scene.world->With<SplineMeshComponent>(handle, function));
    };
    CHECK(edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.SetSpline(ArchParams(), SplineMeshUpdate::Later);
    }));
    CHECK(calls == 1u);
    const Guid params = last;

    CHECK(edit([](SplineMeshComponent& mesh) noexcept {
        mesh.SetForwardAxis(SplineMeshAxis::Z, SplineMeshUpdate::Later);
    }));
    CHECK(calls == 1u && !(last == params));

    // 최소와 최대는 필드 둘이다.
    CHECK(edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.SetSplineBoundaries(-10.0f, 10.0f, SplineMeshUpdate::Later);
    }));
    CHECK(calls == 2u);

    // 미룬 다시 만들기는 값을 바꾸지 않는다.
    CHECK(edit([](SplineMeshComponent& mesh) noexcept { mesh.UpdateMesh(); }));
    CHECK(calls == 0u);

    // 받지 않은 값은 알리지 않는다.
    CHECK(!edit([](SplineMeshComponent& mesh) noexcept {
        return mesh.SetSplineBoundaries(static_cast<float>(Infinite), 0.0f);
    }));
    CHECK(calls == 0u);

    REQUIRE(WriteDouble(scene, handle, "splineParams.endPos.x", 300.0));
    CHECK(calls == 1u && last == params);
}

// 필드를 직접 쓰면 반영하고, 잘못된 값은 Warning 뒤 그 필드만 기본값으로 바꾼다.
TEST(SplineMesh_FieldWritesAreRepaired) {
    SplineWarningCounter repairs("(SplineMeshValue)");
    SystemAllocator logAllocator;
    LogSystemConfig logConfig;
    logConfig.mode = LogMode::Manual;
    logConfig.globalMinimum = LogLevel::Debug;
    LogSystem logs(logAllocator, logConfig);
    REQUIRE(logs.Start() && logs.AddSink(repairs));
    LogInstallScope installed(logs);

    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) noexcept {
        return ApplySlab(mesh, scene.allocator, true, false);
    }));
    REQUIRE(WriteDouble(scene, handle, "splineParams.endPos.x", 300.0));
    (void)logs.Pump();
    CHECK(repairs.warnings == 0u);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [](SplineMeshComponent& mesh) noexcept {
        CHECK(mesh.GetSpline().endPos.x == 300.0);
        CHECK(mesh.Bounds().origin.x + mesh.Bounds().boxExtent.x >= 300.0);
    }));

    REQUIRE(WriteDouble(scene, handle, "splineParams.startRoll", Infinite));
    (void)logs.Pump();
    CHECK(repairs.warnings == 1u);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [](SplineMeshComponent& mesh) noexcept {
        CHECK(mesh.GetSpline().startRoll == 0.0);
        CHECK(mesh.GetSpline().endPos.x == 300.0);
    }));

    // up은 단위 벡터로 만든다(경고 없음). 길이가 0이면 기본값이다.
    REQUIRE(WriteDouble(scene, handle, "splineUpDir.y", 1.0));
    (void)logs.Pump();
    CHECK(repairs.warnings == 1u);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [](SplineMeshComponent& mesh) noexcept {
        CHECK(NearVector(mesh.SplineUpDir(), Vec3d(0.0, sqrt(0.5), sqrt(0.5))));
        return mesh.SetSplineUpDir(Vec3d::UnitZ());
    }));
    REQUIRE(WriteDouble(scene, handle, "splineUpDir.z", 0.0));
    (void)logs.Pump();
    CHECK(repairs.warnings == 2u);
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [](SplineMeshComponent& mesh) noexcept {
        CHECK(mesh.SplineUpDir() == Vec3d::UnitZ());
    }));
}

// 저장하고 읽으면 모든 값이 돌아온다. 휜 형상은 저장하지 않는다.
TEST(SplineMesh_SaveRoundTrip) {
    SplineMeshWorld scene(WorldKind::Editor);
    REQUIRE(scene.started);
    World& world = *scene.world;
    auto level = world.CreateLevel("Roads");
    REQUIRE(level);
    SpawnParams spawn;
    spawn.level = level.Value();
    auto actor = world.SpawnActor<StaticMeshActor>(spawn);
    REQUIRE(actor);
    auto added = world.AddComponent<SplineMeshComponent>(actor.Value());
    REQUIRE(added);
    SplineMeshParams params = ArchParams();
    params.startScale = Vec2d(2.0, 0.5);
    params.endRoll = 1.25;
    params.endOffset = Vec2d(-3.0, 8.0);
    params.polyteClusterBoundsScale = 1.5f;
    REQUIRE(world.With<SplineMeshComponent>(added.Value(), [&](SplineMeshComponent& mesh) noexcept {
        mesh.SetMobility(ComponentMobility::Movable);
        REQUIRE(ApplySlab(mesh, scene.allocator, true, false));
        CHECK(mesh.SetSpline(params));
        CHECK(mesh.SetSplineUpDir(Vec3d::UnitY()));
        CHECK(mesh.SetSplineBoundaries(5.0f, 95.0f));
        mesh.SetForwardAxis(SplineMeshAxis::Y);
        mesh.SetSmoothInterpRollScale(true);
        mesh.SetNeverNeedsCookedCollisionData(true);
    }));
    auto bytes = SaveObjectGraph(scene.allocator, world.Objects(), world.Access(), level.Value());
    REQUIRE(bytes);

    ObjectRegistry restored(scene.allocator, scene.types, {0x53504c4dull, 2});
    const auto access = restored.OwnerAccess();
    auto root =
        LoadObjectGraph(scene.allocator, restored, scene.types, access, bytes.Value().View());
    REQUIRE(root);
    usize found = 0;
    {
        auto levelBorrow = restored.Resolve<Level>(access, root.Value().Handle());
        REQUIRE(levelBorrow);
        auto levelObject = levelBorrow.Value().Get();
        REQUIRE(levelObject);
        for (const ObjectHandle member : levelObject.Value()->Actors()) {
            auto actorBorrow = restored.Resolve<Actor>(access, member);
            REQUIRE(actorBorrow);
            auto actorObject = actorBorrow.Value().Get();
            REQUIRE(actorObject);
            for (const ObjectHandle component : actorObject.Value()->Components()) {
                auto meshBorrow = restored.Resolve<SplineMeshComponent>(access, component);
                if (!meshBorrow) {
                    continue;
                }

                ++found;
                auto mesh = meshBorrow.Value().Get();
                REQUIRE(mesh);
                CHECK(mesh.Value()->GetSpline() == params);
                CHECK(mesh.Value()->SplineUpDir() == Vec3d::UnitY());
                CHECK(mesh.Value()->SplineBoundaryMin() == 5.0f &&
                      mesh.Value()->SplineBoundaryMax() == 95.0f);
                CHECK(mesh.Value()->ForwardAxis() == SplineMeshAxis::Y);
                CHECK(mesh.Value()->SmoothsRollAndScale() &&
                      mesh.Value()->NeverNeedsCookedCollisionData());
                CHECK(mesh.Value()->GetStaticMesh().asset == SlabAsset);
                CHECK(!mesh.Value()->HasLoadedMeshInfo());
            }
        }
    }

    CHECK(found == 1u);
    root.Value().Reset();
    CHECK(restored.Shutdown(access));
}

} // namespace spline_mesh_component_tests_file
