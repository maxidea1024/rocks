#include "PlumeSpriteBatchSupport.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// PU6c3 장면 표현 Sprite 묶음 시험이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.5·10.18.9절): 손 조립 시스템(이미터 A에 기본 Sprite 렌더러)이 World 프레임마다 입자 행
// 물체의 묶음을 내고, 값은 이미터 현재 버퍼 열 그대로다. 그리기 끔·새 효과(행 없음·첫 tick 전)·
// 인스턴스가 읽지 않은 값으로 돎(건너뛰기 3·4)은 묶음이 없고, tick하지 않은 build(효과 일시정지·
// World pause)는 deltaSeconds 0으로 그린다.
namespace plume_sprite_batch_scene_tests_file {

using namespace rocks;
using namespace rocks::plume_sprite_batch_test;

namespace {

constexpr int32 SpawnPerTick = 4;
// 손 조립 입자 layout의 position 첫 float 열(Age·EmitterAge·Noise 뒤)이다.
constexpr uint32 PositionColumn = 3;
// 묶음 안 CustomSorting(Particles.Age) offset이다(position 셋 뒤 — custom 정렬일 때만 복사).
constexpr uint32 AgeOffset = 3;

// rig 시스템을 position·생성 정보 열과 기본 Sprite 렌더러 하나로 바꾼다(Begin 전).
void UseSpriteSystem(PlumeSceneRig& rig) noexcept {
    rig.source.options.positions = true;
    rig.source.options.spawnInfo = true;
    rig.source.AddUserInt("User.SpawnCount", SpawnPerTick);
    rig.source.AddUserInt("User.SpawnGroup", 0);
}

// Begin 뒤 rig.data를 Sprite 렌더러(custom 오름차순 정렬)를 가진 새 실행 설정으로 바꾼다.
bool MakeSpriteData(PlumeSceneRig& rig) noexcept {
    PlumeSpriteRendererProperties sprite(TestAllocator());
    sprite.sortMode = PlumeSortMode::CustomAscending;
    const PlumeRendererProperties* list[] = {&sprite};
    PlumeSlotRenderers slots[1];
    slots[0].renderers = list;
    PlumeSystemRuntimeInput input = rig.source.Input();
    input.emitterRenderers = Span<const PlumeSlotRenderers>(slots, 1);
    input.renderDefaults.preciseMotionVectors = false;
    auto made = MakePlumeSystemRuntimeData(rig.source.Compiled(), input, TestAllocator());
    if (!made || made.Value()->spriteRenderers.Size() != 1) {
        return false;
    }

    rig.data = SharedPtr<const PlumeSystemRuntimeData>(Move(made.Value()));
    return true;
}

// frame 첫 packet의 입자 프레임이다.
const render::RenderParticleFrame& ParticlesOf(const RenderSceneFrame& frame) noexcept {
    return frame.packets[0].particles;
}

} // namespace

// 끝-끝: 묶음 하나가 행 물체를 가리키고, 입자 수·position·Age 값이 이미터 현재 버퍼와 같으며,
// deltaSeconds는 이번 tick 간격이다. 그리기를 끄면 묶음이 없고 다시 켜면 돌아온다.
// LastBuiltBatchCount는 마지막 build의 묶음 수를 따라간다(0 → 1 → 0 → 1 — 레벨 검사 준비 gate).
TEST(PlumeRender_SpriteBatchScene) {
    PlumeSceneRig rig;
    UseSpriteSystem(rig);
    REQUIRE((rig.Begin() && rig.Prime()));
    REQUIRE(MakeSpriteData(rig));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));

    // 새 효과는 아직 값을 읽지 않았다(행 없음·첫 tick 전) — 묶음이 없다.
    render::RenderParticleFrame early;
    REQUIRE(rig.plumeScene->BuildParticles(rig.arena, {}, early));
    CHECK(early.batches.IsEmpty());
    CHECK(rig.plumeScene->LastBuiltBatchCount() == 0);

    RenderSceneFrame frame;
    REQUIRE(rig.Frame(frame));
    REQUIRE(frame.packets[0].changes.adds.Size() == 1);
    const render::RenderInstanceId row = frame.packets[0].changes.adds[0].id;
    REQUIRE(rig.Accept());
    REQUIRE(rig.Frame(frame));
    const render::RenderParticleFrame& particles = ParticlesOf(frame);
    REQUIRE(particles.batches.Size() == 1);
    CHECK(rig.plumeScene->LastBuiltBatchCount() == 1);
    const render::RenderParticleBatch& batch = particles.batches[0];
    CHECK(batch.object == row);
    const PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    const ParticleBuffer* buffer = instance->Emitter(0).Particles().CurrentData();
    REQUIRE(buffer != nullptr);
    REQUIRE(buffer->InstanceCount() > 0);
    CHECK(batch.count == static_cast<uint32>(buffer->InstanceCount()));
    CHECK(batch.attributes.offsets[static_cast<uint32>(render::RenderSpriteAttribute::Position)] ==
          0);
    CHECK(batch.sort.customAttribute == AgeOffset);
    CHECK(particles.values.Size() == static_cast<usize>(batch.count) * (AgeOffset + 1));
    for (int32 index = 0; index < buffer->InstanceCount(); ++index) {
        for (uint32 axis = 0; axis < 3; ++axis) {
            CHECK(SpriteBatchFloatAt(particles, batch, 0, axis, index) ==
                  buffer->FloatComponent(PositionColumn + axis)[index]);
        }

        CHECK(SpriteBatchFloatAt(particles, batch, AgeOffset, 0, index) ==
              buffer->FloatComponent(0)[index]);
    }

    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    REQUIRE(proxy->renderers.Size() == 1);
    CHECK(proxy->readTickSerial == instance->TickSerial());
    CHECK(batch.deltaSeconds > 0.0f);
    CHECK(batch.deltaSeconds == proxy->renderers[0].tickDeltaSeconds);
    CHECK(!batch.sprite.localSpace);
    CHECK(batch.sprite.worldOrigin == Vec3d());
    REQUIRE(rig.Accept());

    // 그리기 끔: 행은 남고 묶음은 없다.
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetRenderingEnabled(false));
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(ParticlesOf(frame).batches.IsEmpty());
    CHECK(rig.plumeScene->LastBuiltBatchCount() == 0);
    CHECK(!rig.PrimitiveOf(component).IsNull());
    REQUIRE(rig.Accept());
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetRenderingEnabled(true));
    }));
    REQUIRE(rig.Frame(frame));
    CHECK(ParticlesOf(frame).batches.Size() == 1);
    CHECK(rig.plumeScene->LastBuiltBatchCount() == 1);
    REQUIRE(rig.Accept());
}

// 일시정지한 효과는 tick하지 않아도 마지막으로 읽은 값으로 그리고, 그 프레임 deltaSeconds는 0이다.
TEST(PlumeRender_SpriteBatchScenePaused) {
    PlumeSceneRig rig;
    UseSpriteSystem(rig);
    REQUIRE((rig.Begin() && rig.Prime()));
    REQUIRE(MakeSpriteData(rig));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE(
        rig.On(component, [](EffectComponent& effect) noexcept { CHECK(effect.SetPaused(true)); }));

    // 일시정지는 바로 듣는다(인스턴스가 paused 목록으로 옮겨 다음 tick에서 빠진다).
    const PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    const uint64 before = instance->TickSerial();
    REQUIRE(rig.Frame(frame));
    REQUIRE(instance->TickSerial() == before);
    const render::RenderParticleFrame& particles = ParticlesOf(frame);
    REQUIRE(particles.batches.Size() == 1);
    CHECK(particles.batches[0].deltaSeconds == 0.0f);
    CHECK(particles.batches[0].count > 0);
    REQUIRE(rig.Accept());
}

// World pause: Plume tick이 돌지 않아도 렌더 build는 계속되고, 그 묶음 deltaSeconds는 0이다(World
// 프레임 번호가 그대로라 프레임 번호로는 가를 수 없다 — PUD435). pause를 풀면 다시 tick 간격이다.
TEST(PlumeRender_SpriteBatchSceneWorldPaused) {
    PlumeSceneRig rig;
    UseSpriteSystem(rig);
    REQUIRE((rig.Begin() && rig.Prime()));
    REQUIRE(MakeSpriteData(rig));
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].deltaSeconds > 0.0f);
    REQUIRE(rig.Accept());

    const PlumeSystemInstance* instance = rig.InstanceOf(component);
    REQUIRE(instance != nullptr);
    const uint64 before = instance->TickSerial();
    rig.world->SetPaused(true);
    REQUIRE(rig.Frame(frame));
    REQUIRE(instance->TickSerial() == before);
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].deltaSeconds == 0.0f);
    CHECK(ParticlesOf(frame).batches[0].count > 0);
    REQUIRE(rig.Accept());

    rig.world->SetPaused(false);
    REQUIRE(rig.Frame(frame));
    CHECK(instance->TickSerial() != before);
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    CHECK(ParticlesOf(frame).batches[0].deltaSeconds > 0.0f);
    REQUIRE(rig.Accept());
}

// 바뀐 실행 설정: 컴포넌트에 새 설정 B를 넣어도 인스턴스는 옛 A로 돌고, 그 tick 값은 읽지 않으므로
// 묶음이 없다(건너뛰기 4 — 읽은 tick 번호와 다름). 다시 활성하면 B로 새 인스턴스가 생기는데, 첫
// tick 전에는 표현의 data(A)와 다르므로 묶음이 없고(건너뛰기 3), tick 뒤에는 B 상태로 그린다.
TEST(PlumeRender_SpriteBatchSceneChangedData) {
    PlumeSceneRig rig;
    UseSpriteSystem(rig);
    REQUIRE((rig.Begin() && rig.Prime()));
    REQUIRE(MakeSpriteData(rig));
    const PlumeSystemRuntimeData* first = rig.data.Get();
    const ObjectHandle component = rig.Spawn();
    REQUIRE(!component.IsNull());
    REQUIRE(rig.Load(component));
    RenderSceneFrame frame;
    REQUIRE((rig.Frame(frame) && rig.Accept()));
    REQUIRE(rig.Frame(frame));
    REQUIRE(ParticlesOf(frame).batches.Size() == 1);
    REQUIRE(rig.Accept());

    // B를 넣는다(인스턴스는 A로 계속 돈다).
    REQUIRE(MakeSpriteData(rig));
    const PlumeSystemRuntimeData* second = rig.data.Get();
    REQUIRE(second != first);
    REQUIRE(rig.Load(component));
    REQUIRE(rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.SystemData().Get() == second);
        CHECK(effect.InstanceSystemData() == first);
    }));
    const PlumeSystemInstance* old = rig.InstanceOf(component);
    REQUIRE(old != nullptr);
    const uint64 oldSerial = old->TickSerial();
    REQUIRE(rig.Frame(frame));
    REQUIRE(old->TickSerial() != oldSerial);
    CHECK(ParticlesOf(frame).batches.IsEmpty());
    const EffectSceneProxy* proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    CHECK(proxy->data.Get() == first);
    CHECK(proxy->readTickSerial == oldSerial);
    REQUIRE(rig.Accept());

    // 다시 활성: B로 새 인스턴스(옛 인스턴스는 지운다). 첫 tick 전 build는 묶음이 없다.
    REQUIRE(rig.On(component, [](EffectComponent& effect) noexcept { effect.Activate(); }));
    REQUIRE(rig.On(component, [&](EffectComponent& effect) noexcept {
        CHECK(effect.InstanceSystemData() == second);
    }));
    render::RenderParticleFrame early;
    REQUIRE(rig.plumeScene->BuildParticles(rig.arena, {}, early));
    CHECK(early.batches.IsEmpty());

    REQUIRE(rig.Frame(frame));
    proxy = rig.plumeScene->FindEffect(component);
    REQUIRE(proxy != nullptr);
    CHECK(proxy->data.Get() == second);
    const PlumeSystemInstance* fresh = rig.InstanceOf(component);
    REQUIRE(fresh != nullptr);
    CHECK(proxy->readTickSerial == fresh->TickSerial());
    CHECK(ParticlesOf(frame).batches.Size() == 1);
    REQUIRE(rig.Accept());
}

} // namespace plume_sprite_batch_scene_tests_file
