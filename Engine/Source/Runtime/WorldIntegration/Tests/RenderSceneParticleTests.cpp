#include "RenderSceneTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Debug/DebugDraw.h>
#include <World/World.h>
#include <WorldIntegration/Components/ArrowComponent.generated.h>
#include <WorldIntegration/Components/ArrowComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderParticleSource.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/WantsRenderScenePrimitive.h>

// 렌더 장면 입자 행 시험이다(Docs/Design/Renderer 23.7절, Docs/Design/Plume 10.18.3절 PU6c1): 입자
// 행의 추가·bounds·변환·제거, 묶음 자원(머티리얼·텍스처)의 사용과 놓기, 입자 프레임 공급자 차례,
// 모든 행의 투명 정렬 값. 입자 행의 컴포넌트는 메시가 아닌 PrimitiveComponent(화살표)다.
using namespace rocks;

namespace render_scene_particle_tests_file {

using namespace rocks::test::render_scene_test_support;

namespace {

constexpr AssetId SecondMaterial{Guid{0x5253504d41540000ull, 21}};
constexpr AssetId BrokenMaterial{Guid{0x5253504d41540000ull, 22}};
constexpr AssetId ParticleTexture{Guid{0x5253505458000000ull, 23}};
constexpr AssetId ThirdMaterial{Guid{0x5253504d41540000ull, 24}};
constexpr AssetId SecondTexture{Guid{0x5253505458000000ull, 25}};

// 묶음 하나로 행 자원을 바꾼다(머티리얼·텍스처 — 메시 칸 없음).
Result<void> SetParticleGroup(RenderSceneSubsystem& scene, RenderPrimitiveId primitive,
                              Span<const SceneMaterialRef> materials,
                              Span<const AssetId> textures) noexcept {
    const ParticleResourceGroup group{materials, textures, {}};
    return scene.SetParticleResources(primitive, Span<const ParticleResourceGroup>(&group, 1));
}

render::RenderLocalBounds MakeBounds(double half) noexcept {
    render::RenderLocalBounds bounds;
    bounds.center = Vec3d(1.0, 2.0, 3.0);
    bounds.extent = Vec3d(half, half, half);
    bounds.sphereRadius = half * 2.0;
    return bounds;
}

bool SameBounds(const render::RenderLocalBounds& left,
                const render::RenderLocalBounds& right) noexcept {
    return left.center == right.center && left.extent == right.extent &&
           left.sphereRadius == right.sphereRadius;
}

// 새 액터에 화살표 컴포넌트를 더한다(입자 행을 가질 PrimitiveComponent).
ObjectHandle AddHost(SceneRig& rig) noexcept {
    auto spawned = rig.world->SpawnActor<SceneActor>();
    if (!spawned) {
        return {};
    }

    auto added = rig.world->AddComponent<ArrowComponent>(spawned.Value());
    return added ? added.Value() : ObjectHandle{};
}

// 시험 공급자다: 부를 때마다 장면에서 행 id·머티리얼 상태를 읽고, 행이 실렸으면 묶음 하나를 낸다.
class RecordingSource final : public RenderParticleSource {
public:
    Result<void> BuildParticles(FrameArena& arena, Span<const render::ViewDesc> views,
                                render::RenderParticleFrame& out) noexcept override {
        ++calls;
        viewCount = views.Size();
        if (drawWorld != nullptr) {
            DrawDebugLine(*drawWorld, Vec3d(), Vec3d(10.0, 0.0, 0.0), Color::Red());
        }

        if (fails) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        instance = scene->ParticleInstanceOf(primitive);
        material = scene->ParticleMaterialOf(primitive, 0, 0);
        hasTexture = scene->FindParticleTexture(primitive, 0, ParticleTexture, texture);
        if (instance.slot.IsNull()) {
            return Result<void>::Success();
        }

        auto batches = arena.TryNewArray<render::RenderParticleBatch>(1);
        if (!batches) {
            return Result<void>::Failure(batches.Error());
        }

        batches.Value()[0].object = instance;
        batches.Value()[0].material = material.id;
        out.batches = Span<const render::RenderParticleBatch>(batches.Value().Data(), 1);
        return Result<void>::Success();
    }

    RenderSceneSubsystem* scene = nullptr;
    RenderPrimitiveId primitive;
    // null이 아니면 부를 때 이 World에 일시 디버그 선 하나를 그린다(단순 요소보다 먼저 불리는지).
    World* drawWorld = nullptr;
    bool fails = false;
    uint32 calls = 0;
    usize viewCount = 0;
    render::RenderInstanceId instance;
    ParticleMaterialState material;
    bool hasTexture = false;
    TextureRenderInfo texture;
};

// 입자 행 머티리얼 실패 Warning 수를 센다. 앞 시험이 남긴 기록은 먼저 버린다. rig보다 먼저 만든다.
class ParticleLogs final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        materialFailed += message.Contains("could not be used for the particles", Exact) ? 1 : 0;
        meshEmpty += message.Contains("has no LODs to draw for the particles", Exact) ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 materialFailed = 0;
    uint32 meshEmpty = 0;
};

struct ParticleLogCapture {
    ParticleLogCapture() noexcept
        : drained(Drain(allocator)), system(allocator, Config()), scope(system) {
        ready = system.Start().IsOk() && system.AddSink(logs).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope installed(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        return config;
    }

    const ParticleLogs& Pumped() noexcept {
        (void)system.Pump();
        return logs;
    }

    ParticleLogs logs;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem system;
    LogInstallScope scope;
    bool ready = false;
};

} // namespace

// 입자 행은 메시를 기다리지 않고 첫 packet에 Particles 추가로 실린다. 행 값은 PrimitiveComponent
// 값이고 정적 조명 플래그·메시·section이 없다. 장면 인스턴스는 추가가 packet에 실린 때부터 보인다.
TEST(WorldIntegration_RenderSceneParticle_AddCarriesRowValues) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    REQUIRE(!host.IsNull());
    REQUIRE(rig.world->With<ArrowComponent>(host, [](ArrowComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
        component.SetTranslucencySortPriority(7);
        (void)component.SetTranslucencySortDistanceOffset(-12.5f);
        component.SetRenderCustomDepth(true);
    }));
    auto added =
        rig.scene->AddParticlePrimitive(host, MakeBounds(10.0), render::RenderOcclusionTest::Never);
    REQUIRE(added);
    REQUIRE(!added.Value().IsNull());
    CHECK(rig.scene->ParticleInstanceOf(added.Value()).slot.IsNull());

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets.Size() == 1);
    const render::SceneChangeList& changes = frame.packets[0].changes;
    REQUIRE(changes.adds.Size() == 1);
    const render::RenderInstanceDesc& desc = changes.adds[0].desc;
    CHECK(desc.kind == render::RenderInstanceKind::Particles);
    CHECK(desc.mesh.IsNull());
    CHECK((desc.sectionMaterials.IsEmpty() && desc.sectionStates.IsEmpty()));
    CHECK(SameBounds(desc.localBounds, MakeBounds(10.0)));
    CHECK(desc.translucencySortPriority == 7);
    CHECK(desc.translucencySortDistanceOffset == -12.5f);
    CHECK(desc.customDepth.enabled);
    CHECK(desc.occlusionTest == render::RenderOcclusionTest::Never);
    CHECK(desc.wireframeColor == Color(255, 255, 255, 255));
    // 정적 물체라도 입자에는 구운 조명이 없다.
    CHECK((desc.flags &
           (render::RenderInstanceCastsStaticShadow | render::RenderInstanceBakedOccluder |
            render::RenderInstanceSingleSampleStationaryShadow)) == 0);
    CHECK((desc.flags & render::RenderInstanceMovable) == 0);
    CHECK((desc.evaluateWorldPositionOffset && !desc.drawBackFaces &&
           desc.distanceFieldSelfShadowBias == 0.0f));
    CHECK(desc.virtualTexture.textures.IsEmpty());
    CHECK(rig.scene->ParticleInstanceOf(added.Value()) == changes.adds[0].id);
    REQUIRE(Accept(rig));
    CHECK(rig.scene->ParticleInstanceOf(added.Value()) == changes.adds[0].id);
    CHECK(rig.scene->FindComponent(changes.adds[0].id).HasValue());
    CHECK(rig.scene->LivePrimitives() == 1);
}

// 추가 전 bounds는 추가 값을 바꾸고, 추가 뒤 bounds는 마지막 값 하나가 갱신으로 실린다. 거부된
// 갱신은 다시 싣고, 잘못된 값은 앞 값을 남긴다.
TEST(WorldIntegration_RenderSceneParticle_BoundsUpdates) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    const RenderPrimitiveId id = added.Value();
    REQUIRE(rig.scene->SetParticleBounds(id, MakeBounds(2.0)));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK(SameBounds(frame.packets[0].changes.adds[0].desc.localBounds, MakeBounds(2.0)));
    CHECK(frame.packets[0].changes.adds[0].desc.occlusionTest ==
          render::RenderOcclusionTest::Automatic);
    CHECK(frame.packets[0].changes.boundsUpdates.IsEmpty());
    const render::RenderInstanceId instance = frame.packets[0].changes.adds[0].id;
    REQUIRE(Accept(rig));

    REQUIRE(rig.scene->SetParticleBounds(id, MakeBounds(3.0)));
    REQUIRE(rig.scene->SetParticleBounds(id, MakeBounds(4.0)));
    render::RenderLocalBounds invalid = MakeBounds(5.0);
    invalid.extent.x = -1.0;
    CHECK(rig.scene->SetParticleBounds(id, invalid).Error() == ErrorCode::InvalidArgument);
    for (const bool isAccepted : {false, true}) {
        REQUIRE(rig.Frame(frame));
        REQUIRE(frame.packets[0].changes.boundsUpdates.Size() == 1);
        CHECK(frame.packets[0].changes.boundsUpdates[0].id == instance);
        CHECK(SameBounds(frame.packets[0].changes.boundsUpdates[0].localBounds, MakeBounds(4.0)));
        CHECK(frame.packets[0].changes.adds.IsEmpty());
        rig.connection->Commit(isAccepted);
    }

    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].changes.boundsUpdates.IsEmpty());
    rig.connection->Commit(true);

    // 연결이 없을 때의 null id는 아무것도 하지 않는다. 지운 id는 NotFound다.
    CHECK(rig.scene->SetParticleBounds(RenderPrimitiveId{}, MakeBounds(1.0)));
    rig.scene->RemovePrimitive(id);
    CHECK(rig.scene->SetParticleBounds(id, MakeBounds(1.0)).Error() == ErrorCode::NotFound);
}

// 변환 마커는 메시와 같은 이동으로 싣고, 제거는 대신할 것을 기다리지 않고 바로 뺀다. 보내기 전에
// 지운 행은 추가도 제거도 싣지 않는다.
TEST(WorldIntegration_RenderSceneParticle_TransformAndRemove) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId instance = frame.packets[0].changes.adds[0].id;
    REQUIRE(Accept(rig));

    REQUIRE(rig.world->With<ArrowComponent>(host, [](ArrowComponent& component) noexcept {
        (void)component.SetRelativeLocation(Vec3d(100.0, 0.0, 0.0));
    }));
    rig.scene->MarkTransformDirty(added.Value());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.transforms.Size() == 1);
    CHECK(frame.packets[0].changes.transforms[0].id == instance);
    REQUIRE(Accept(rig));

    rig.scene->RemovePrimitive(added.Value());
    CHECK(rig.scene->ParticleInstanceOf(added.Value()).slot.IsNull());
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.removes.Size() == 1);
    CHECK(frame.packets[0].changes.removes[0] == instance);
    REQUIRE(Accept(rig));
    CHECK(rig.scene->LivePrimitives() == 0);

    auto unsent = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(unsent);
    rig.scene->RemovePrimitive(unsent.Value());
    REQUIRE(rig.Frame(frame));
    CHECK((frame.packets[0].changes.adds.IsEmpty() && frame.packets[0].changes.removes.IsEmpty()));
    rig.connection->Commit(true);
}

// 입자 행은 PrimitiveComponent에만, 유효한 bounds로만 더한다. 연결이 없으면 null id다.
TEST(WorldIntegration_RenderSceneParticle_AddArguments) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto spawned = rig.world->SpawnActor<SceneActor>();
    REQUIRE(spawned);
    CHECK(rig.scene->AddParticlePrimitive(spawned.Value(), MakeBounds(1.0)).Error() ==
          ErrorCode::InvalidArgument);
    render::RenderLocalBounds invalid = MakeBounds(1.0);
    const double largest = NumericLimits<double>::Max();
    invalid.center.x = largest * 2.0;
    CHECK(rig.scene->AddParticlePrimitive(host, invalid).Error() == ErrorCode::InvalidArgument);
    invalid = MakeBounds(1.0);
    invalid.sphereRadius = -1.0;
    CHECK(rig.scene->AddParticlePrimitive(host, invalid).Error() == ErrorCode::InvalidArgument);

    REQUIRE(rig.scene->AttachConnection(nullptr));
    auto detached = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(detached);
    CHECK(detached.Value().IsNull());
    CHECK(SetParticleGroup(*rig.scene, detached.Value(), {}, {}));
}

// 묶음 머티리얼은 Ready가 되고 추가가 packet에 실려야 쓴다. 옛 목록은 새 목록 뒤의 packet이
// 받아들여진 다음 Prepare에서 놓는다(거부되면 남는다). 요청 실패와 준비 실패는 Failed다.
TEST(WorldIntegration_RenderSceneParticle_MaterialResources) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    const RenderPrimitiveId id = added.Value();
    RecordingSource source;
    source.scene = rig.scene;
    source.primitive = id;
    rig.scene->SetParticleSource(&source);

    const SceneMaterialRef first[] = {SceneMaterialRef(MaterialAsset)};
    REQUIRE(SetParticleGroup(*rig.scene, id, first, {}));
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 0).state == ParticleResourceState::Pending);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(source.material.state == ParticleResourceState::Pending);
    REQUIRE(Accept(rig));

    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    CHECK(source.material.state == ParticleResourceState::Ready);
    CHECK(!source.material.id.IsNull());
    REQUIRE(frame.packets[0].particles.batches.Size() == 1);
    CHECK(frame.packets[0].particles.batches[0].material == source.material.id);
    MaterialRenderInfo info;
    CHECK(rig.scene->FindParticleMaterial(id, 0, 0, info));
    CHECK(!rig.scene->FindParticleMaterial(id, 0, 1, info));
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 1).state == ParticleResourceState::Pending);
    REQUIRE(Accept(rig));

    // 바꾸는 동안 옛 머티리얼은 렌더 id를 지킨다.
    rig.resources.Ensure(SecondMaterial).state = MaterialRenderState::Ready;
    const SceneMaterialRef second[] = {SceneMaterialRef(SecondMaterial)};
    REQUIRE(SetParticleGroup(*rig.scene, id, second, {}));
    CHECK(!rig.connection->MaterialIdOf(MaterialAsset).IsNull());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(!rig.connection->MaterialIdOf(MaterialAsset).IsNull());
    REQUIRE(Accept(rig));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.connection->MaterialIdOf(MaterialAsset).IsNull());
    CHECK(source.material.id == rig.connection->MaterialIdOf(SecondMaterial));
    REQUIRE(Accept(rig));

    // 준비 실패는 엔진 기본 머티리얼(null id)이다.
    rig.resources.Ensure(SecondMaterial).state = MaterialRenderState::Failed;
    REQUIRE(rig.Frame(frame));
    CHECK(source.material.state == ParticleResourceState::Failed);
    CHECK(source.material.id.IsNull());
    REQUIRE(Accept(rig));

    // 요청 실패도 Failed다. null 참조는 머티리얼 없음(Ready·null id)이다.
    rig.resources.missingMaterial = BrokenMaterial;
    const SceneMaterialRef broken[] = {SceneMaterialRef(BrokenMaterial), SceneMaterialRef()};
    REQUIRE(SetParticleGroup(*rig.scene, id, broken, {}));
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 0).state == ParticleResourceState::Failed);
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 1).state == ParticleResourceState::Ready);
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 1).id.IsNull());

    // 행을 지우면 사용을 놓는다.
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    rig.scene->RemovePrimitive(id);
    REQUIRE(rig.Frame(frame));
    CHECK(rig.connection->MaterialIdOf(SecondMaterial).IsNull());
    rig.connection->Commit(true);
    rig.scene->SetParticleSource(nullptr);
}

// 덮어쓰기 텍스처는 Ready일 때만 쓰고, 연결 바꿈은 행의 사용을 모두 놓는다(다른 연결의 수를
// 건드리지 않는다).
TEST(WorldIntegration_RenderSceneParticle_TexturesAndConnectionSwap) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    const RenderPrimitiveId id = added.Value();
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const SceneMaterialRef materials[] = {SceneMaterialRef(MaterialAsset)};
    const AssetId textures[] = {ParticleTexture};
    REQUIRE(SetParticleGroup(*rig.scene, id, materials, textures));
    TextureRenderInfo info;
    CHECK(!rig.scene->FindParticleTexture(id, 0, ParticleTexture, info));
    rig.resources.Ensure(ParticleTexture).textureState = TextureRenderState::Ready;
    CHECK(rig.scene->FindParticleTexture(id, 0, ParticleTexture, info));
    CHECK(info.state == TextureRenderState::Ready);
    // 묶음에 없는 텍스처·null·모르는 묶음은 거짓이다.
    rig.resources.Ensure(SecondTexture).textureState = TextureRenderState::Ready;
    CHECK(!rig.scene->FindParticleTexture(id, 0, SecondTexture, info));
    CHECK(!rig.scene->FindParticleTexture(id, 0, AssetId(), info));
    CHECK(!rig.scene->FindParticleTexture(id, 1, ParticleTexture, info));
    rig.resources.Ensure(SecondTexture).textureState = TextureRenderState::Loading;
    CHECK(rig.resources.Ensure(ParticleTexture).users == 1);

    // 바꾼 옛 텍스처는 새 목록이 실린 packet이 받아들여진 다음 Prepare에서 놓는다.
    const AssetId nextTextures[] = {SecondTexture};
    REQUIRE(SetParticleGroup(*rig.scene, id, materials, nextTextures));
    CHECK(rig.resources.Ensure(ParticleTexture).users == 1);
    CHECK(rig.resources.Ensure(SecondTexture).users == 1);
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(false);
    REQUIRE(rig.Frame(frame));
    CHECK(rig.resources.Ensure(ParticleTexture).users == 1);
    REQUIRE(Accept(rig));
    // 연결은 놓은 자원을 다음 받아들여진 packet의 마커 뒤에 놓는다.
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Ensure(ParticleTexture).users == 0);

    // 연결 바꿈은 행의 사용을 그 연결에 모두 놓는다.
    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(rig.connection->MaterialIdOf(MaterialAsset).IsNull());
    (void)rig.arena.Reset();
    REQUIRE(rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Ensure(MaterialAsset).users == 0);
    CHECK(rig.resources.Ensure(SecondTexture).users == 0);
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 0).state == ParticleResourceState::Pending);
    CHECK(SetParticleGroup(*rig.scene, id, materials, textures).Error() == ErrorCode::NotFound);

    // 다른 연결에서 다시 만든 행의 사용은 그 연결에만 센다.
    FakeResources otherResources;
    RenderSceneConnection other(rig.allocator, otherResources, rig.lane);
    REQUIRE(other.Start());
    REQUIRE(rig.scene->AttachConnection(&other));
    auto again = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(again);
    REQUIRE(!again.Value().IsNull());
    REQUIRE(SetParticleGroup(*rig.scene, again.Value(), materials, textures));
    CHECK(otherResources.Ensure(ParticleTexture).users == 1);
    // 입자 행은 텍스처 크기를 재지 않는 사용자 하나다(연결은 그 밖에 상주 사용자 하나를 더 잡는다).
    CHECK(otherResources.Ensure(MaterialAsset).unmeasuredUsers == 1);
    CHECK(rig.resources.Ensure(ParticleTexture).users == 0);
    CHECK(rig.resources.Ensure(MaterialAsset).users == 0);

    // 행 제거도 사용을 놓는다(다음 Prepare).
    rig.scene->RemovePrimitive(again.Value());
    REQUIRE(rig.world->Tick(1.0 / 60.0));
    other.Update();
    (void)rig.arena.Reset();
    REQUIRE(other.BuildFrame(rig.arena, nullptr, nullptr, frame));
    other.Commit(true);
    REQUIRE(rig.Settle());
    other.Update();
    CHECK(otherResources.Ensure(ParticleTexture).users == 0);
    CHECK(otherResources.Ensure(MaterialAsset).users == 0);
    REQUIRE(rig.scene->AttachConnection(nullptr));
}

// 새 머티리얼이 준비되는 동안 칸은 바꾸기 전 머티리얼로 그린다(깜박임 없음 — PUD431). 새 머티리얼이
// 정해진 뒤 받아들여진 packet 다음에 옛것을 놓는다. 실패 Warning은 칸마다 한 번이다.
TEST(WorldIntegration_RenderSceneParticle_PendingSwapKeepsOldMaterial) {
    ParticleLogCapture capture;
    REQUIRE(capture.ready);
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    const RenderPrimitiveId id = added.Value();
    RecordingSource source;
    source.scene = rig.scene;
    source.primitive = id;
    rig.scene->SetParticleSource(&source);
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    const SceneMaterialRef first[] = {SceneMaterialRef(MaterialAsset)};
    REQUIRE(SetParticleGroup(*rig.scene, id, first, {}));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    const render::RenderMaterialId oldId = rig.connection->MaterialIdOf(MaterialAsset);
    REQUIRE(!oldId.IsNull());

    const SceneMaterialRef third[] = {SceneMaterialRef(ThirdMaterial)};
    REQUIRE(SetParticleGroup(*rig.scene, id, third, {}));
    for (int frameIndex = 0; frameIndex < 2; ++frameIndex) {
        REQUIRE(rig.Frame(frame));
        CHECK(source.material.state == ParticleResourceState::Ready);
        CHECK(source.material.id == oldId);
        MaterialRenderInfo info;
        CHECK(rig.scene->FindParticleMaterial(id, 0, 0, info));
        REQUIRE(Accept(rig));
        CHECK(rig.resources.Ensure(MaterialAsset).unmeasuredUsers == 1);
    }

    rig.resources.Ensure(ThirdMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    CHECK(source.material.id == rig.connection->MaterialIdOf(ThirdMaterial));
    CHECK(source.material.id != oldId);
    REQUIRE(Accept(rig));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Ensure(MaterialAsset).users == 0);

    // 실패는 기본 머티리얼(null id)과 Warning 한 번이다. 바꾸기 전 머티리얼도 그때 놓는다.
    const SceneMaterialRef second[] = {SceneMaterialRef(SecondMaterial)};
    REQUIRE(SetParticleGroup(*rig.scene, id, second, {}));
    rig.resources.Ensure(SecondMaterial).state = MaterialRenderState::Failed;
    for (int frameIndex = 0; frameIndex < 3; ++frameIndex) {
        REQUIRE(rig.Frame(frame));
        CHECK(source.material.state == ParticleResourceState::Failed);
        CHECK(source.material.id.IsNull());
        REQUIRE(Accept(rig));
    }

    CHECK(rig.resources.Ensure(ThirdMaterial).users == 0);
    CHECK(capture.Pumped().materialFailed == 1);
    rig.scene->RemovePrimitive(id);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
    rig.scene->SetParticleSource(nullptr);
}

// 메시 컴포넌트에 붙인 입자 행에도 메시 몫(정적 조명·Polyte 플래그)이 실리지 않는다. 거부된 추가는
// 다음 packet에 그때의 bounds로 다시 실린다.
TEST(WorldIntegration_RenderSceneParticle_MeshHostAndRejectedAdd) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    ObjectHandle actor;
    const ObjectHandle mesh = rig.AddMesh(actor);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
        component.SetCastShadow(true);
    }));
    auto added = rig.scene->AddParticlePrimitive(mesh, MakeBounds(1.0));
    REQUIRE(added);
    const auto findParticles = [](const RenderSceneFrame& frame) noexcept {
        const render::RenderInstanceAdd* found = nullptr;
        for (const render::RenderInstanceAdd& add : frame.packets[0].changes.adds) {
            if (add.desc.kind == render::RenderInstanceKind::Particles) {
                found = &add;
            }
        }

        return found;
    };
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    const render::RenderInstanceAdd* first = findParticles(frame);
    REQUIRE(first != nullptr);
    CHECK((first->desc.flags &
           (render::RenderInstanceCastsStaticShadow | render::RenderInstanceBakedOccluder |
            render::RenderInstanceSingleSampleStationaryShadow | render::RenderInstanceNoPolyte |
            render::RenderInstancePolyteForceMasked | render::RenderInstancePolyteOnly)) == 0);
    CHECK(first->desc.virtualTexture.textures.IsEmpty());
    rig.connection->Commit(false);

    REQUIRE(rig.scene->SetParticleBounds(added.Value(), MakeBounds(6.0)));
    REQUIRE(rig.Frame(frame));
    const render::RenderInstanceAdd* resent = findParticles(frame);
    REQUIRE(resent != nullptr);
    CHECK(SameBounds(resent->desc.localBounds, MakeBounds(6.0)));
    CHECK(frame.packets[0].changes.boundsUpdates.IsEmpty());
    REQUIRE(Accept(rig));
}

// 공급자는 BuildChanges 뒤에 불려 같은 packet의 추가를 가리킬 수 있고, view가 없는 프레임에도
// 불린다. 실패는 프레임 실패이고, 공급자가 없으면 입자 프레임이 비어 있다.
TEST(WorldIntegration_RenderSceneParticle_SourceOrder) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    RecordingSource source;
    source.scene = rig.scene;
    source.primitive = added.Value();
    rig.scene->SetParticleSource(&source);
    CHECK(rig.scene->ParticleSource() == &source);

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    CHECK(source.calls == 1);
    CHECK(source.viewCount == 0);
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK(source.instance == frame.packets[0].changes.adds[0].id);
    REQUIRE(frame.packets[0].particles.batches.Size() == 1);
    CHECK(frame.packets[0].particles.batches[0].object == source.instance);
    // 머티리얼 칸이 없으면 Pending이다(묶음을 내지 않을 상태).
    CHECK(source.material.state == ParticleResourceState::Pending);
    REQUIRE(Accept(rig));

    // 공급자는 단순 요소 앞에서 불린다: 공급자 안에서 그린 일시 선이 같은 packet에 실린다.
    source.drawWorld = rig.world.Get();
    REQUIRE(rig.Frame(frame));
    source.drawWorld = nullptr;
#if ROCKS_DEBUG_DRAWING
    REQUIRE(frame.packets[0].simpleElements.Size() == 1);
    CHECK(frame.packets[0].simpleElements[0].lines.Size() == 1);
#else
    CHECK(frame.packets[0].simpleElements.IsEmpty());
#endif
    REQUIRE(Accept(rig));

    source.fails = true;
    (void)rig.arena.Reset();
    REQUIRE(rig.world->Tick(1.0 / 60.0));
    rig.connection->Update();
    CHECK(!rig.connection->BuildFrame(rig.arena, nullptr, nullptr, frame));
    source.fails = false;

    rig.scene->SetParticleSource(nullptr);
    REQUIRE(rig.Frame(frame));
    CHECK(frame.packets[0].particles.batches.IsEmpty());
    rig.connection->Commit(true);
}

// 투명 정렬 값은 메시 행에도 실린다(원래 어느 행에도 실리지 않던 빈틈 — Plume 10.18.3절).
TEST(WorldIntegration_RenderSceneParticle_MeshRowCarriesTranslucencySort) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    rig.resources.meshReady = true;
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    ObjectHandle actor;
    const ObjectHandle mesh = rig.AddMesh(actor);
    REQUIRE(!mesh.IsNull());
    REQUIRE(rig.world->With<StaticMeshComponent>(mesh, [](StaticMeshComponent& component) noexcept {
        component.SetTranslucencySortPriority(-3);
        (void)component.SetTranslucencySortDistanceOffset(40.0f);
    }));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    CHECK(frame.packets[0].changes.adds[0].desc.kind == render::RenderInstanceKind::StaticMesh);
    CHECK(frame.packets[0].changes.adds[0].desc.translucencySortPriority == -3);
    CHECK(frame.packets[0].changes.adds[0].desc.translucencySortDistanceOffset == 40.0f);
    rig.connection->Commit(true);
}

// Render 상태 규칙은 메시와 효과가 함께 쓴다: 보이거나 숨은 caster·간접 조명 기여자이고 연결이
// 있어야 한다.
TEST(WorldIntegration_RenderSceneParticle_WantsRenderScenePrimitive) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    const auto wants = [&]() noexcept {
        bool value = false;
        (void)rig.world->With<ArrowComponent>(host, [&value](ArrowComponent& component) noexcept {
            value = WantsRenderScenePrimitive(component);
        });
        return value;
    };
    const auto edit = [&](auto&& function) noexcept {
        return rig.world->With<ArrowComponent>(host, function).IsOk();
    };
    // 화살표는 게임 World에서 숨김이 기본이다(UE UArrowComponent bHiddenInGame).
    CHECK(!wants());
    REQUIRE(edit([](ArrowComponent& component) noexcept { component.SetHiddenInGame(false); }));
    CHECK(wants());
    REQUIRE(edit([](ArrowComponent& component) noexcept { component.SetVisibility(false); }));
    CHECK(!wants());
    REQUIRE(edit([](ArrowComponent& component) noexcept {
        component.SetCastShadow(true);
        component.SetCastHiddenShadow(true);
    }));
    CHECK(wants());
    REQUIRE(rig.scene->AttachConnection(nullptr));
    CHECK(!wants());
}

// PU7e2(Plume 10.21.3절, PUR25): 행 자원은 렌더러별 묶음이다. 한 묶음의 칸 수가 바뀌어도 다른
// 묶음의 칸 번호·답은 그대로이고, 바꾼 묶음은 새 칸이 다 정해질 때까지 옛 묶음을 답한다(머티리얼과
// 메시가 섞여도 한 묶음으로). 메시 칸은 추가가 packet에 실려야 Ready이고, 빈 키는 Ready·null id다.
// Empty 메시는 Failed와 Warning 한 번(캐시 항목마다)이다. 묶음을 줄이면 옛 사용을 놓는다.
TEST(WorldIntegration_RenderSceneParticle_ResourceGroups) {
    ParticleLogCapture capture;
    REQUIRE(capture.ready);
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    const ObjectHandle host = AddHost(rig);
    auto added = rig.scene->AddParticlePrimitive(host, MakeBounds(1.0));
    REQUIRE(added);
    const RenderPrimitiveId id = added.Value();
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.Ensure(SecondMaterial).state = MaterialRenderState::Ready;
    const SceneMaterialRef sprite[] = {SceneMaterialRef(MaterialAsset)};
    const SceneMaterialRef meshMaterials[] = {SceneMaterialRef(SecondMaterial)};
    const ParticleMeshKey meshes[] = {{MeshAsset, 0, nullptr}};
    const ParticleResourceGroup first[] = {{sprite, {}, {}}, {meshMaterials, {}, meshes}, {}};
    REQUIRE(rig.scene->SetParticleResources(id, first));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    const ParticleMaterialState spriteMaterial = rig.scene->ParticleMaterialOf(id, 0, 0);
    CHECK(spriteMaterial.state == ParticleResourceState::Ready);
    CHECK(!spriteMaterial.id.IsNull());
    ParticleMeshView view;
    CHECK(rig.scene->ParticleMeshOf(id, 1, 0, view) == ParticleResourceState::Ready);
    CHECK(!view.id.IsNull());
    CHECK(view.info.desc != nullptr);
    CHECK(rig.scene->ParticleGroupOf(id, 1).state == ParticleResourceState::Ready);
    CHECK(!rig.scene->ParticleGroupOf(id, 1).showsPrevious);
    // 빈 묶음은 Ready이고, 모르는 묶음·칸은 Pending이다.
    CHECK(rig.scene->ParticleGroupOf(id, 2).state == ParticleResourceState::Ready);
    CHECK(rig.scene->ParticleGroupOf(id, 3).state == ParticleResourceState::Pending);
    CHECK(rig.scene->ParticleMeshOf(id, 1, 1, view) == ParticleResourceState::Pending);
    CHECK(rig.scene->ParticleMaterialOf(id, 2, 0).state == ParticleResourceState::Pending);
    CHECK(rig.resources.Ensure(MeshAsset).users == 1);

    // 묶음 1을 바꾼다(새 머티리얼은 아직 준비 중, 메시 칸 둘 — 다른 LOD 하나와 빈 키): 묶음 0은
    // 같은 답, 묶음 1은 옛 묶음(SecondMaterial·LOD 0)을 답한다.
    const SceneMaterialRef thirdMaterials[] = {SceneMaterialRef(ThirdMaterial)};
    const ParticleMeshKey twoMeshes[] = {{MeshAsset, 1, nullptr}, {}};
    const ParticleResourceGroup second[] = {{sprite, {}, {}}, {thirdMaterials, {}, twoMeshes}};
    REQUIRE(rig.scene->SetParticleResources(id, second));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.scene->ParticleMaterialOf(id, 0, 0).id == spriteMaterial.id);
    CHECK(!rig.scene->ParticleGroupOf(id, 0).showsPrevious);
    const ParticleGroupState swapping = rig.scene->ParticleGroupOf(id, 1);
    CHECK(swapping.showsPrevious);
    CHECK(swapping.state == ParticleResourceState::Ready);
    CHECK(rig.scene->ParticleMaterialOf(id, 1, 0).id ==
          rig.connection->MaterialIdOf(SecondMaterial));
    CHECK(rig.scene->ParticleMeshOf(id, 1, 0, view) == ParticleResourceState::Ready);
    // 옛 묶음은 메시 칸이 하나뿐이다.
    CHECK(rig.scene->ParticleMeshOf(id, 1, 1, view) == ParticleResourceState::Pending);
    REQUIRE(Accept(rig));
    // 옛 묶음이 LOD 0 사용을 쥔 채 새 묶음이 LOD 1을 잡았다(캐시 항목 둘).
    CHECK(rig.resources.Ensure(SecondMaterial).unmeasuredUsers == 1);
    CHECK(rig.resources.Ensure(MeshAsset).users == 2);

    // 새 머티리얼이 준비되면 새 묶음을 답하고, 받아들여진 packet 뒤에 옛 묶음을 놓는다.
    rig.resources.Ensure(ThirdMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    CHECK(!rig.scene->ParticleGroupOf(id, 1).showsPrevious);
    CHECK(rig.scene->ParticleMaterialOf(id, 1, 0).id ==
          rig.connection->MaterialIdOf(ThirdMaterial));
    CHECK(rig.scene->ParticleMeshOf(id, 1, 1, view) == ParticleResourceState::Ready);
    CHECK(view.id.IsNull());
    REQUIRE(Accept(rig));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Ensure(SecondMaterial).users == 0);
    CHECK(rig.resources.Ensure(MeshAsset).users == 1);

    // Empty 메시는 Failed와 Warning 한 번이다(같은 캐시 항목을 쓰는 다른 행도 겹쳐 알리지 않는다).
    rig.resources.meshEmpty = true;
    const ParticleMeshKey emptyMeshes[] = {{MeshAsset, 2, nullptr}};
    const ParticleResourceGroup empty[] = {{{}, {}, emptyMeshes}};
    REQUIRE(rig.scene->SetParticleResources(id, empty));
    auto other = rig.scene->AddParticlePrimitive(AddHost(rig), MakeBounds(1.0));
    REQUIRE(other);
    REQUIRE(rig.scene->SetParticleResources(other.Value(), empty));
    REQUIRE(rig.Frame(frame));
    CHECK(rig.scene->ParticleMeshOf(id, 0, 0, view) == ParticleResourceState::Failed);
    CHECK(rig.scene->ParticleMeshOf(other.Value(), 0, 0, view) == ParticleResourceState::Failed);
    CHECK(rig.scene->ParticleGroupOf(id, 0).state == ParticleResourceState::Failed);
    REQUIRE(Accept(rig));
    CHECK(capture.Pumped().meshEmpty == 1);

    // 묶음을 비우면 남은 사용을 받아들여진 packet 뒤에 놓는다.
    REQUIRE(rig.scene->SetParticleResources(id, {}));
    REQUIRE(rig.scene->SetParticleResources(other.Value(), {}));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Ensure(MaterialAsset).users == 0);
    CHECK(rig.resources.Ensure(ThirdMaterial).users == 0);
    CHECK(rig.resources.Ensure(MeshAsset).users == 0);

    // 메시 칸을 쓰는 행을 지우면 그 사용도 받아들여진 packet 뒤에 놓는다.
    rig.resources.meshEmpty = false;
    auto held = rig.scene->AddParticlePrimitive(AddHost(rig), MakeBounds(1.0));
    REQUIRE(held);
    const ParticleResourceGroup heldGroups[] = {{{}, {}, meshes}};
    REQUIRE(rig.scene->SetParticleResources(held.Value(), heldGroups));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.scene->ParticleMeshOf(held.Value(), 0, 0, view) == ParticleResourceState::Ready);
    CHECK(rig.resources.Ensure(MeshAsset).users == 1);
    rig.scene->RemovePrimitive(held.Value());
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    CHECK(rig.resources.Ensure(MeshAsset).users == 0);
    rig.scene->RemovePrimitive(id);
    rig.scene->RemovePrimitive(other.Value());
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

// 옛 묶음을 보여 주는 동안 텍스처는 옛 칸에서 에셋으로 찾는다: 새 묶음의 텍스처 수가 달라도 다른
// 텍스처를 답하지 않고, 새 묶음으로 넘어가면 빠진 텍스처는 더 답하지 않는다(10.21.3절).
TEST(WorldIntegration_RenderSceneParticle_SwapFindsTexturesByAsset) {
    SceneRig rig;
    REQUIRE((rig.Begin() && Prime(rig)));
    auto added = rig.scene->AddParticlePrimitive(AddHost(rig), MakeBounds(1.0));
    REQUIRE(added);
    const RenderPrimitiveId id = added.Value();
    rig.resources.Ensure(MaterialAsset).state = MaterialRenderState::Ready;
    rig.resources.Ensure(ParticleTexture).textureState = TextureRenderState::Ready;
    rig.resources.Ensure(SecondTexture).textureState = TextureRenderState::Ready;
    const SceneMaterialRef first[] = {SceneMaterialRef(MaterialAsset)};
    const AssetId both[] = {ParticleTexture, SecondTexture};
    REQUIRE(SetParticleGroup(*rig.scene, id, first, both));
    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(Accept(rig));
    TextureRenderInfo info;
    CHECK(rig.scene->FindParticleTexture(id, 0, ParticleTexture, info));
    CHECK(rig.scene->FindParticleTexture(id, 0, SecondTexture, info));

    // 새 묶음은 머티리얼이 준비 중이고 텍스처가 SecondTexture 하나다(칸 0이 옛 묶음과 다르다).
    const SceneMaterialRef next[] = {SceneMaterialRef(ThirdMaterial)};
    const AssetId one[] = {SecondTexture};
    REQUIRE(SetParticleGroup(*rig.scene, id, next, one));
    REQUIRE(rig.Frame(frame));
    REQUIRE(rig.scene->ParticleGroupOf(id, 0).showsPrevious);
    CHECK(rig.scene->FindParticleTexture(id, 0, ParticleTexture, info));
    CHECK(rig.scene->FindParticleTexture(id, 0, SecondTexture, info));
    REQUIRE(Accept(rig));

    rig.resources.Ensure(ThirdMaterial).state = MaterialRenderState::Ready;
    REQUIRE(rig.Frame(frame));
    REQUIRE(!rig.scene->ParticleGroupOf(id, 0).showsPrevious);
    CHECK(!rig.scene->FindParticleTexture(id, 0, ParticleTexture, info));
    CHECK(rig.scene->FindParticleTexture(id, 0, SecondTexture, info));
    REQUIRE(Accept(rig));
    rig.scene->RemovePrimitive(id);
    REQUIRE(rig.Frame(frame));
    rig.connection->Commit(true);
}

} // namespace render_scene_particle_tests_file
