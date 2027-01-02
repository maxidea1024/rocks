#include "SplineMeshTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Object/ObjectRegistry.h>
#include <World/ComponentSocket.h>
#include <WorldIntegration/Components/StaticMeshSocketInfo.h>

// 정적 메시와 휘는 메시의 소켓 시험이다(Docs/Design/EngineRuntime 30.3.1절). 로더를 지나는 길은
// StaticMeshLoadTests.cpp가 본다.
using namespace rocks;

namespace static_mesh_socket_tests_file {

namespace {

using namespace rocks::test::spline_mesh_test_support;

// 이름 pool이 있는 Registry의 StaticMesh 하나다.
struct SocketMesh {
    SocketMesh() noexcept : types(allocator), modules(types, allocator), names(allocator) {
        ready = RegisterWorldIntegrationTypes(modules).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x534f434bull, 1}, options);
        if (made) {
            registry = Move(made.Value());
        }

        ready = ready && registry.Get() != nullptr;
        if (!ready) {
            return;
        }

        auto mesh =
            registry->NewObject<StaticMesh>(registry->OwnerAccess(), TypeIdOf<StaticMesh>());
        ready = mesh.IsOk();
        if (mesh) {
            root = Move(mesh.Value());
        }
    }

    ~SocketMesh() {
        root.Reset();
        if (registry.Get() != nullptr) {
            CHECK(registry->Shutdown(registry->OwnerAccess()));
        }

        registry.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Add(const char* name, const Vec3d& location, const Rotator<double>& rotation = {},
             const Vec3d& scale = Vec3d::One()) noexcept {
        MeshSocket socket(allocator);
        if (name != nullptr) {
            auto interned = names.TryIntern(name);
            if (!interned) {
                return false;
            }

            socket.name = interned.Value();
        }

        socket.relativeLocation = location;
        socket.relativeRotation = rotation;
        socket.relativeScale = scale;
        auto borrowed =
            registry->ResolveForWrite<StaticMesh>(registry->OwnerAccess(), root.Handle());
        if (!borrowed) {
            return false;
        }

        auto mesh = borrowed.Value().Get();
        return mesh && mesh.Value()->sockets.TryPushBack(Move(socket)).IsOk();
    }

    Result<void> Read(StaticMeshLoadInfo& info) noexcept {
        auto borrowed = registry->Resolve<StaticMesh>(registry->OwnerAccess(), root.Handle());
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto mesh = borrowed.Value().Get();
        return mesh ? ReadStaticMeshSockets(*mesh.Value(), names, info)
                    : Result<void>::Failure(mesh.Error());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;
    RootRef<StaticMesh> root;
    bool ready = false;
};

// 메시를 정하고 판 메시에 소켓을 더한 사본을 넣는다.
template <class TMesh>
Result<void> ApplySockets(TMesh& component, Allocator& allocator, SocketMesh& source) noexcept {
    SoftObjectRef<StaticMesh> reference(allocator);
    if (auto assigned = reference.TryAssign(SlabAsset, {}); !assigned) {
        return assigned;
    }

    if (auto set = component.SetStaticMesh(reference); !set) {
        return set;
    }

    StaticMeshLoadInfo info(allocator);
    if (!MakeSlabInfo(allocator, false, false, info)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto read = source.Read(info); !read) {
        return read;
    }

    return component.ApplyLoadedMeshInfo(SlabAsset, info);
}

// 정적 메시 Actor와 그 메시의 socket에 붙인 다른 Actor다.
struct Attached {
    Attached(SplineMeshWorld& scene, const char* socket) noexcept {
        auto owner = scene.world->SpawnActor<StaticMeshActor>();
        auto other = scene.world->SpawnActor<StaticMeshActor>();
        if (!owner || !other) {
            return;
        }

        mesh = RootOf(scene, owner.Value());
        child = RootOf(scene, other.Value());
        ready = Movable(scene, mesh) && Movable(scene, child) && Attach(scene, mesh, socket);
    }

    static ObjectHandle RootOf(SplineMeshWorld& scene, ObjectHandle actor) noexcept {
        auto root = scene.world->With<Actor>(
            actor, [](Actor& value) noexcept { return value.RootComponent(); });
        return root ? root.Value() : ObjectHandle{};
    }

    static bool Movable(SplineMeshWorld& scene, ObjectHandle component) noexcept {
        return scene.world
            ->With<SceneComponent>(component,
                                   [](SceneComponent& value) noexcept {
                                       value.SetMobility(ComponentMobility::Movable);
                                   })
            .IsOk();
    }

    bool Attach(SplineMeshWorld& scene, ObjectHandle parent, const char* socket) noexcept {
        return scene.world
            ->With<SceneComponent>(child,
                                   [parent, socket](SceneComponent& value) noexcept {
                                       return value.AttachTo(
                                           parent, AttachmentRules::SnapToTargetIncludingScale(),
                                           StringView(socket));
                                   })
            .IsOk();
    }

    Vec3d ChildLocation(SplineMeshWorld& scene) noexcept {
        auto location = scene.world->With<SceneComponent>(
            child, [](SceneComponent& value) noexcept { return value.WorldLocation(); });
        return location ? location.Value() : Vec3d::Splat(HUGE_VAL);
    }

    ObjectHandle mesh;
    ObjectHandle child;
    bool ready = false;
};

} // namespace

// 이름과 변환을 그대로 읽는다. 이름이 없는 소켓은 빼고, 소켓이 없으면 null이다.
TEST(StaticMeshSocket_ReadKeepsNamesAndTransforms) {
    SocketMesh source;
    REQUIRE(source.ready);
    StaticMeshLoadInfo info(source.allocator);
    REQUIRE(source.Read(info));
    CHECK(!info.sockets);

    REQUIRE(source.Add(nullptr, Vec3d(9.0, 9.0, 9.0)));
    REQUIRE(source.Read(info));
    CHECK(!info.sockets);

    REQUIRE(source.Add("Muzzle", Vec3d(50.0, 0.0, 10.0), Rotator<double>(0.0, 90.0, 0.0),
                       Vec3d(1.0, 2.0, 3.0)));
    REQUIRE(source.Add("Grip", Vec3d(-5.0, 0.0, 0.0)));
    REQUIRE(source.Read(info));
    REQUIRE(info.sockets && info.sockets->sockets.Size() == 2);
    const StaticMeshSocketInfo* const muzzle = info.sockets->Find("muzzle");
    REQUIRE(muzzle != nullptr);
    CHECK(muzzle->name.View() == StringView("Muzzle"));
    CHECK(muzzle->local.translation == Vec3d(50.0, 0.0, 10.0));
    CHECK(muzzle->local.scale == Vec3d(1.0, 2.0, 3.0));
    // yaw 90°는 +X를 +Y로 돌린다.
    CHECK(NearVector(muzzle->local.rotation.RotateVector(Vec3d::UnitX()), Vec3d::UnitY()));
    CHECK(info.sockets->Find("Muzz") == nullptr && info.sockets->Find("Muzzle2") == nullptr);

    info.Reset();
    CHECK(!info.sockets);
}

TEST(StaticMeshSocket_ReadRejectsNonFinite) {
    SocketMesh source;
    REQUIRE(source.ready);
    REQUIRE(source.Add("Fine", Vec3d::Zero()) && source.Add("Bad", Vec3d(HUGE_VAL, 0.0, 0.0)));
    StaticMeshLoadInfo info(source.allocator);
    const auto read = source.Read(info);
    CHECK(!read && read.Error() == ErrorCode::CorruptData);
    CHECK(!info.sockets);
}

// 메시가 들어오면 소켓에 붙은 자식이 소켓 자리로 가고, 지우면 컴포넌트 자리로 돌아온다.
TEST(StaticMeshSocket_ChildFollowsLoadedSocket) {
    SocketMesh source;
    REQUIRE(source.ready);
    REQUIRE(source.Add("Top", Vec3d(10.0, 0.0, 40.0)));
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    Attached pair(scene, "Top");
    REQUIRE(pair.ready);
    REQUIRE(scene.world->With<StaticMeshComponent>(pair.mesh, [](StaticMeshComponent& mesh) {
        REQUIRE(mesh.SetRelativeLocation(Vec3d(100.0, 200.0, 300.0)));
        REQUIRE(mesh.SetRelativeRotation(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion()));
        REQUIRE(mesh.SetRelativeScale(Vec3d::Splat(2.0)));
        CHECK(!mesh.HasAnySockets() && !mesh.HasSocket("Top"));
    }));
    CHECK(NearVector(pair.ChildLocation(scene), Vec3d(100.0, 200.0, 300.0)));

    Allocator& allocator = scene.allocator;
    REQUIRE(scene.world->With<StaticMeshComponent>(pair.mesh, [&](StaticMeshComponent& mesh) {
        REQUIRE(ApplySockets(mesh, allocator, source));
    }));
    // (10, 0, 40) × 2를 yaw 90°로 돌리면 (0, 20, 80)이다.
    CHECK(NearVector(pair.ChildLocation(scene), Vec3d(100.0, 220.0, 380.0)));

    REQUIRE(scene.world->With<StaticMeshComponent>(pair.mesh, [&](StaticMeshComponent& mesh) {
        CHECK(mesh.HasAnySockets() && mesh.HasSocket("top") && !mesh.HasSocket("Side") &&
              !mesh.HasSocket(""));
        auto local = mesh.GetSocketTransform("Top", TransformSpace::Component);
        auto world = mesh.GetSocketTransform("Top", TransformSpace::World);
        REQUIRE(local && world);
        CHECK(NearVector(local.Value().translation, Vec3d(10.0, 0.0, 40.0)));
        CHECK(NearVector(world.Value().translation, Vec3d(100.0, 220.0, 380.0)));
        CHECK(NearVector(world.Value().scale, Vec3d::Splat(2.0)));
        // 없는 이름과 빈 이름은 컴포넌트 자신이다.
        for (const char* name : {"Side", ""}) {
            auto missing = mesh.GetSocketTransform(name, TransformSpace::World);
            REQUIRE(missing);
            CHECK(NearVector(missing.Value().translation, Vec3d(100.0, 200.0, 300.0)));
        }

        Array<ComponentSocket> sockets(allocator);
        REQUIRE(mesh.CollectSockets(sockets));
        REQUIRE(sockets.Size() == 1);
        CHECK(sockets[0].name.View() == StringView("Top") &&
              sockets[0].type == ComponentSocketType::Socket);
        mesh.ClearLoadedMeshInfo();
        CHECK(!mesh.HasAnySockets());
    }));
    CHECK(NearVector(pair.ChildLocation(scene), Vec3d(100.0, 200.0, 300.0)));
}

// 비균일 배율의 부모에 기운 소켓이 있어도 월드 자리를 얻는다.
TEST(StaticMeshSocket_WorldTransformSurvivesShear) {
    SocketMesh source;
    REQUIRE(source.ready);
    REQUIRE(source.Add("Tilted", Vec3d(10.0, 0.0, 0.0), Rotator<double>(0.0, 45.0, 0.0)));
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    Attached pair(scene, "Tilted");
    REQUIRE(pair.ready);
    REQUIRE(scene.world->With<StaticMeshComponent>(pair.mesh, [&](StaticMeshComponent& mesh) {
        REQUIRE(mesh.SetRelativeScale(Vec3d(3.0, 1.0, 1.0)));
        REQUIRE(ApplySockets(mesh, scene.allocator, source));
        auto world = mesh.GetSocketTransform("Tilted", TransformSpace::World);
        REQUIRE(world);
        CHECK(NearVector(world.Value().translation, Vec3d(30.0, 0.0, 0.0)));
        CHECK(NearVector(world.Value().scale, Vec3d(3.0, 1.0, 1.0)));
    }));
    CHECK(NearVector(pair.ChildLocation(scene), Vec3d(30.0, 0.0, 0.0)));
}

// 같은 할당기의 사본은 포인터를 나누고, 다른 할당기의 사본은 따로 갖는다.
TEST(StaticMeshSocket_CopyOutlivesOtherAllocator) {
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    {
        SocketMesh source;
        REQUIRE(source.ready && source.Add("Top", Vec3d(1.0, 2.0, 3.0)));
        StaticMeshLoadInfo info(source.allocator);
        REQUIRE(MakeSlabInfo(source.allocator, false, false, info) && source.Read(info));
        REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) {
            SoftObjectRef<StaticMesh> reference(scene.allocator);
            REQUIRE(reference.TryAssign(SlabAsset, {}) && mesh.SetStaticMesh(reference));
            REQUIRE(mesh.ApplyLoadedMeshInfo(SlabAsset, info));
        }));
    }

    REQUIRE(scene.world->With<SplineMeshComponent>(
        handle, [](SplineMeshComponent& mesh) { CHECK(mesh.HasSocket("Top")); }));
}

// 휘는 메시의 소켓은 진행 축 값의 단면에 실린다. 곡선을 바꾸면 자식도 따라간다.
TEST(SplineMesh_SocketFollowsCurve) {
    SocketMesh source;
    REQUIRE(source.ready);
    REQUIRE(source.Add("Middle", Vec3d(50.0, 10.0, 4.0)));
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    Attached pair(scene, "");
    REQUIRE(pair.ready);
    const ObjectHandle spline = scene.Add();
    REQUIRE(!spline.IsNull() && pair.Attach(scene, spline, "Middle"));
    REQUIRE(scene.world->With<SplineMeshComponent>(spline, [&](SplineMeshComponent& mesh) {
        REQUIRE(ApplySockets(mesh, scene.allocator, source));
    }));
    // 기본 곡선은 메시를 그대로 둔다.
    CHECK(NearVector(pair.ChildLocation(scene), Vec3d(50.0, 10.0, 4.0)));

    Vec3d expected;
    REQUIRE(scene.world->With<SplineMeshComponent>(spline, [&](SplineMeshComponent& mesh) {
        REQUIRE(mesh.SetSpline(ArchParams()));
        expected = mesh.Curve().DeformPoint(Vec3d(50.0, 10.0, 4.0));
    }));
    // 활의 가운데는 높이 500이고 접선이 수평이다.
    CHECK(NearVector(expected, Vec3d(500.0, 10.0, 504.0), 1.0e-4));
    CHECK(NearVector(pair.ChildLocation(scene), expected, 1.0e-4));
}

// 진행 축마다 그 축의 값만 곡선 자리로 옮긴다.
TEST(SplineMesh_SocketUsesForwardAxis) {
    SocketMesh source;
    REQUIRE(source.ready);
    const Vec3d place(20.0, 7.0, 3.0);
    REQUIRE(source.Add("Side", place));
    SplineMeshWorld scene;
    REQUIRE(scene.started);
    const ObjectHandle handle = scene.Add();
    REQUIRE(!handle.IsNull());
    REQUIRE(scene.world->With<SplineMeshComponent>(handle, [&](SplineMeshComponent& mesh) {
        REQUIRE(ApplySockets(mesh, scene.allocator, source));
        REQUIRE(mesh.SetSpline(ArchParams()));
        for (const SplineMeshAxis axis :
             {SplineMeshAxis::X, SplineMeshAxis::Y, SplineMeshAxis::Z}) {
            mesh.SetForwardAxis(axis);
            auto socket = mesh.GetSocketTransform("Side", TransformSpace::Component);
            REQUIRE(socket);
            CHECK(NearVector(socket.Value().translation, mesh.Curve().DeformPoint(place), 1.0e-4));
        }
    }));
}

} // namespace static_mesh_socket_tests_file
