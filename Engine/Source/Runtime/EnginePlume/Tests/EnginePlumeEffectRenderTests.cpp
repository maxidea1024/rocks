#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <EnginePlume/PlumeSceneBridge.h>
#include <Plume/PlumeRenderOverrides.h>

#include "EnginePlumeEffectFixture.h"

// 효과 컴포넌트의 렌더 몫 시험이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md
// 10.18.4절·10.18.9절 PU6c2): PrimitiveComponent 기본값, 컴포넌트 경계, 시스템 자산 렌더 덮어쓰기,
// 렌더 경계 규칙, 실효 그리기, bridge를 부르는 자리, bridge·subsystem이 없는 World. 장면 행의
// 수명(Render 상태)은 렌더 장면이 있어야 해서 PlumeRender 시험이 본다.
namespace engine_plume_effect_render_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_test;

namespace {

constexpr double SmallExtent = 5.0;
constexpr double MiddleExtent = 10.0;
constexpr double LargeExtent = 20.0;
constexpr double FrameDelta = 0.1;
constexpr double LongDelta = 1.0;
constexpr float DoubleScale = 2.0f;
constexpr int32 StencilValue = 7;
constexpr int32 LoneStencilValue = 9;
constexpr int32 SortPriority = 3;
constexpr float SortOffset = 12.5f;
constexpr float SeekAge = 1.0f;

Box<double> CenteredBox(double extent) noexcept {
    return Box<double>{Vec3d(-extent, -extent, -extent), Vec3d(extent, extent, extent)};
}

bool IsCenteredBounds(const ComponentBounds& bounds, double extent, double radius) noexcept {
    return bounds.origin == Vec3d::Zero() && bounds.boxExtent == Vec3d(extent, extent, extent) &&
           bounds.sphereRadius == radius;
}

// 정육면체 반너비 extent의 대각 반지름이다(UE FBoxSphereBounds(FBox) — extent 길이).
double CubeRadius(double extent) noexcept {
    return Vec3d(extent, extent, extent).Length();
}

// bridge 호출을 센다(장면 표현 대신).
class RecordingBridge final : public PlumeSceneBridge {
public:
    Result<void> AddEffect(ObjectHandle) noexcept override {
        ++adds;
        return Result<void>::Success();
    }

    void RemoveEffect(ObjectHandle) noexcept override {
        ++removes;
    }

    void MarkTransformDirty(ObjectHandle) noexcept override {
        ++transforms;
    }

    void MarkCustomPrimitiveDataDirty(ObjectHandle) noexcept override {
        ++customDataMarks;
    }

    void OnInstancesTicked() noexcept override {
        ++ticked;
    }

    void OnEffectTicked(ObjectHandle component) noexcept override {
        ++effectTicks;
        lastTicked = component;
    }

    uint32 adds = 0;
    uint32 removes = 0;
    uint32 transforms = 0;
    uint32 customDataMarks = 0;
    uint32 ticked = 0;
    uint32 effectTicks = 0;
    ObjectHandle lastTicked;
};

} // namespace

// 효과 컴포넌트 기본값은 UE UNiagaraComponent 생성자와 같다: 충돌 profile NoCollision, overlap
// 이벤트 끔, decal 받지 않음, 그림자 끔(primitive 기본값), wireframe 빨강.
TEST(EnginePlume_EffectRenderDefaults) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.DefaultCollisionProfileName() == StringView("NoCollision"));
        CHECK(effect.CollisionProfileName() == StringView("NoCollision"));
        CHECK(!effect.GeneratesOverlapEvents());
        CHECK(!effect.ReceivesDecals());
        CHECK(!effect.CastsShadow());
        CHECK(effect.WireframeColorForSceneProxy() == Color(255, 0, 0, 255));
        CHECK(effect.renderingEnabled);
        CHECK(effect.IsRenderingEffective());
        CHECK(!effect.CurrentSceneBounds().valid);
    }));
}

// 컴포넌트 경계는 렌더 행 경계와 같다: 시스템이 없으면 원점 반너비 1 cm 상자(반지름 1), 컴포넌트
// 고정 경계가 있으면 그 상자, 자산 고정 경계는 그다음이다.
TEST(EnginePlume_EffectRenderLocalBounds) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        ComponentBounds bounds;
        CHECK(effect.TryLocalBounds(bounds));
        CHECK(IsCenteredBounds(bounds, 1.0, 1.0));
        CHECK(IsCenteredBounds(effect.SceneBounds(), 1.0, 1.0));
        CHECK(effect.SetSystemFixedBounds(CenteredBox(MiddleExtent)));
        CHECK(effect.TryLocalBounds(bounds));
        CHECK(IsCenteredBounds(bounds, MiddleExtent, CubeRadius(MiddleExtent)));
    }));
    // 컴포넌트 bounds 캐시도 새 경계를 본다(고정 경계 Apply가 캐시를 버린다).
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        const ComponentBounds world = effect.Bounds();
        CHECK(world.boxExtent == Vec3d(MiddleExtent, MiddleExtent, MiddleExtent));
        effect.ClearSystemFixedBounds();
        CHECK(IsCenteredBounds(effect.SceneBounds(), 1.0, 1.0));
        CHECK(effect.Bounds().boxExtent == Vec3d(1.0, 1.0, 1.0));
    }));

    // 자산 고정 경계는 컴포넌트 고정 경계가 없을 때 쓴다.
    fixture.source.system.fixedBounds = Optional<Box<double>>(CenteredBox(LargeExtent));
    const SharedPtr<const PlumeSystemRuntimeData> bounded = fixture.source.Make();
    const ObjectHandle second = fixture.Spawn();
    REQUIRE(
        fixture.On(second, [](EffectComponent& effect) noexcept { effect.autoActivate = false; }));
    REQUIRE(fixture.Load(second, bounded));
    REQUIRE(fixture.On(second, [](EffectComponent& effect) noexcept {
        CHECK(IsCenteredBounds(effect.SceneBounds(), LargeExtent, CubeRadius(LargeExtent)));
        CHECK(effect.Bounds().boxExtent == Vec3d(LargeExtent, LargeExtent, LargeExtent));
        CHECK(effect.SetSystemFixedBounds(CenteredBox(SmallExtent)));
        CHECK(IsCenteredBounds(effect.SceneBounds(), SmallExtent, CubeRadius(SmallExtent)));
    }));
}

// 시스템 자산의 렌더 덮어쓰기는 값이 있는 칸만 칸마다 자기 값으로 덮는다(UE NC:4676–4686 — stencil
// 값과 write mask의 켬 플래그가 서로 바뀐 UE 결함은 고친다, PUD349).
TEST(EnginePlume_EffectRenderOverrides) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    PlumeRenderOverrides& overrides = fixture.source.system.renderOverrides;
    overrides.castShadow = Optional<bool>(true);
    overrides.receivesDecals = Optional<bool>(true);
    overrides.renderCustomDepth = Optional<bool>(true);
    overrides.customDepthStencilValue = Optional<int32>(StencilValue);
    overrides.customDepthStencilWriteMask =
        Optional<PlumeStencilWriteMask>(PlumeStencilWriteMask::Bit4);
    overrides.translucencySortPriority = Optional<int32>(SortPriority);
    overrides.translucencySortDistanceOffset = Optional<float>(SortOffset);
    const SharedPtr<const PlumeSystemRuntimeData> all = fixture.source.Make();
    REQUIRE(all->renderOverrides.castShadow.HasValue());
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, all));
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.CastsShadow());
        CHECK(effect.ReceivesDecals());
        CHECK(effect.RendersCustomDepth());
        CHECK(effect.CustomDepthStencilValue() == StencilValue);
        CHECK(effect.CustomDepthStencilWriteMask() == RendererStencilMask::Mask4);
        CHECK(effect.TranslucencySortPriority() == SortPriority);
        CHECK(effect.TranslucencySortDistanceOffset() == SortOffset);
    }));

    // stencil 값만 있으면 write mask는 그대로다(UE는 값의 플래그로 mask를 덮는다).
    fixture.source.system.renderOverrides = PlumeRenderOverrides();
    fixture.source.system.renderOverrides.customDepthStencilValue =
        Optional<int32>(LoneStencilValue);
    const SharedPtr<const PlumeSystemRuntimeData> lone = fixture.source.Make();
    const ObjectHandle second = fixture.Spawn();
    REQUIRE(fixture.Load(second, lone));
    REQUIRE(fixture.On(second, [](EffectComponent& effect) noexcept {
        CHECK(effect.CustomDepthStencilValue() == LoneStencilValue);
        CHECK(effect.CustomDepthStencilWriteMask() == RendererStencilMask::Default);
        CHECK(!effect.RendersCustomDepth());
        CHECK(!effect.CastsShadow());
    }));

    // 빈 덮어쓰기는 컴포넌트 값을 남긴다.
    fixture.source.system.renderOverrides = PlumeRenderOverrides();
    const SharedPtr<const PlumeSystemRuntimeData> none = fixture.source.Make();
    const ObjectHandle third = fixture.Spawn();
    REQUIRE(fixture.On(third, [](EffectComponent& effect) noexcept {
        effect.SetCastShadow(true);
        effect.SetTranslucencySortPriority(SortPriority);
    }));
    REQUIRE(fixture.Load(third, none));
    REQUIRE(fixture.On(third, [](EffectComponent& effect) noexcept {
        CHECK(effect.CastsShadow());
        CHECK(effect.TranslucencySortPriority() == SortPriority);
        CHECK(!effect.ReceivesDecals());
    }));
}

// 렌더 경계 규칙(UE NC:1767–1780, PUD424): 지금 경계가 없거나 새 경계가 밖으로 나가거나 강제 갱신
// 시간이 maxTimeBeforeForceUpdateTransform을 넘으면 바꾼다. World delta는 한 프레임에 한 번만
// 더한다. 보내는 경계는 boundsScale로 키운다. 비활성은 지우지 않고 reset 활성은 지운다.
TEST(EnginePlume_EffectRenderBoundsRule) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(!effect.UpdateSceneBounds(FrameDelta, 1));
        CHECK(effect.SetSystemFixedBounds(CenteredBox(MiddleExtent)));
    }));
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.InstanceOf(component) != nullptr);
    REQUIRE(fixture.InstanceOf(component)->LocalBounds().valid);

    uint64 frame = 100;
    REQUIRE(fixture.On(component, [&frame](EffectComponent& effect) noexcept {
        // 지금 경계가 없으면 바꾼다.
        CHECK(effect.UpdateSceneBounds(FrameDelta, frame));
        CHECK(effect.CurrentSceneBounds().valid);
        CHECK(effect.CurrentSceneBounds().max == Vec3d(MiddleExtent, MiddleExtent, MiddleExtent));
        CHECK(IsCenteredBounds(effect.SceneBounds(), MiddleExtent, CubeRadius(MiddleExtent)));
        CHECK(effect.Bounds().boxExtent == Vec3d(MiddleExtent, MiddleExtent, MiddleExtent));
        // 같은 프레임의 두 번째 호출: 안에 있고 시간도 더하지 않는다.
        CHECK(!effect.UpdateSceneBounds(LongDelta * 10.0, frame));
        CHECK(effect.SetSystemFixedBounds(CenteredBox(SmallExtent)));
    }));

    // 작아진 경계는 안에 있어 그대로다.
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [&frame](EffectComponent& effect) noexcept {
        CHECK(!effect.UpdateSceneBounds(FrameDelta, ++frame));
        CHECK(effect.CurrentSceneBounds().max == Vec3d(MiddleExtent, MiddleExtent, MiddleExtent));
        // 0.1 + 1 × 4 = 4.1초 — 아직 5초를 넘지 않는다(같은 프레임 반복은 더하지 않는다).
        for (int32 step = 0; step < 4; ++step) {
            ++frame;
            CHECK(!effect.UpdateSceneBounds(LongDelta, frame));
            CHECK(!effect.UpdateSceneBounds(LongDelta, frame));
        }

        // 5.1초 — 강제 갱신으로 작은 경계로 바뀐다.
        CHECK(effect.UpdateSceneBounds(LongDelta, ++frame));
        CHECK(effect.CurrentSceneBounds().max == Vec3d(SmallExtent, SmallExtent, SmallExtent));
        CHECK(effect.SetSystemFixedBounds(CenteredBox(LargeExtent)));
    }));

    // 커진 경계는 바로 바뀐다. boundsScale은 보내는 경계를 키운다.
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [&frame](EffectComponent& effect) noexcept {
        CHECK(effect.UpdateSceneBounds(0.0, ++frame));
        CHECK(effect.CurrentSceneBounds().max == Vec3d(LargeExtent, LargeExtent, LargeExtent));
        CHECK(effect.SetBoundsScale(DoubleScale));
        CHECK(IsCenteredBounds(effect.SceneBounds(), LargeExtent * 2.0,
                               CubeRadius(LargeExtent) * 2.0));
        CHECK(effect.SetBoundsScale(1.0f));
        // 비활성은 지우지 않는다.
        effect.Deactivate();
        CHECK(effect.CurrentSceneBounds().valid);
        // reset 활성은 지운다.
        effect.Activate(true);
        CHECK(!effect.CurrentSceneBounds().valid);
        CHECK(IsCenteredBounds(effect.SceneBounds(), LargeExtent, CubeRadius(LargeExtent)));
    }));

    // 지금 경계가 없는 동안은 tick마다 바꾼다(UE 조건 그대로).
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.On(component, [&frame, &fixture](EffectComponent& effect) noexcept {
        CHECK(effect.UpdateSceneBounds(FrameDelta, ++frame));
        CHECK(effect.CurrentSceneBounds().valid);
        CHECK(!effect.UpdateSceneBounds(FrameDelta, ++frame));
        // 인스턴스가 없으면 거짓이다(빈 시스템 참조가 인스턴스를 지운다 — UE SetAsset).
        CHECK(effect.SetSystem(SoftObjectRef<PlumeSystem>(fixture.allocator)));
        REQUIRE(effect.Instance() == nullptr);
        CHECK(!effect.UpdateSceneBounds(FrameDelta, ++frame));
    }));
}

// 실효 그리기 = renderingEnabled ∧ (canRenderWhileSeeking ∨ seek 중 아님)이다(UE NC:1062–1067).
TEST(EnginePlume_EffectRenderEffective) {
    EffectFixture fixture;
    REQUIRE(fixture.started);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetRenderingEnabled(false));
        CHECK(!effect.renderingEnabled);
        CHECK(!effect.IsRenderingEffective());
        CHECK(effect.SetRenderingEnabled(true));
        CHECK(effect.IsRenderingEffective());
        CHECK(effect.SeekToDesiredAge(SeekAge));
        CHECK(effect.IsSeeking());
        CHECK(effect.IsRenderingEffective());
        effect.SetCanRenderWhileSeeking(false);
        CHECK(!effect.IsRenderingEffective());
        CHECK(effect.SetDesiredAge(SeekAge));
        CHECK(!effect.IsSeeking());
        CHECK(effect.IsRenderingEffective());
    }));
}

// bridge는 phase 끝에 OnInstancesTicked를, solo tick·전진 뒤에는 그 효과의 OnEffectTicked를 받는다.
// bridge가 있으면 Render 상태를 늘 원한다(행 여부는 장면 표현이 정함 — 메시와 같다): 등록 때
// AddEffect, 이동 때 MarkTransformDirty다.
TEST(EnginePlume_EffectRenderBridgeCalls) {
    RecordingBridge bridge;
    EffectFixture fixture;
    REQUIRE(fixture.started);
    CHECK(fixture.plume->SceneBridge() == nullptr);
    fixture.plume->SetSceneBridge(&bridge);
    CHECK(fixture.plume->SceneBridge() == &bridge);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.Load(component, fixture.data));
    REQUIRE(fixture.Tick());
    // 첫 프레임 뒤 한 프레임의 phase 끝 알림 수를 잰다.
    const uint32 before = bridge.ticked;
    REQUIRE(fixture.Tick());
    const uint32 perFrame = bridge.ticked - before;
    CHECK(perFrame > 0);

    CHECK(bridge.effectTicks == 0);

    // 전진은 그 효과만 알린다(무리 알림은 늘지 않는다).
    const uint32 beforeAdvance = bridge.ticked;
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.AdvanceSimulation(2, static_cast<float>(EffectFixtureFrameSeconds)));
        CHECK(effect.AdvanceSimulationByTime(static_cast<float>(EffectFixtureFrameSeconds),
                                             static_cast<float>(EffectFixtureFrameSeconds)));
    }));
    CHECK(bridge.ticked == beforeAdvance);
    CHECK(bridge.effectTicks == 2);
    CHECK(bridge.lastTicked == component);

    // solo 효과는 보조 tick 뒤에 그 효과만 한 번 알린다.
    REQUIRE(fixture.On(component,
                       [](EffectComponent& effect) noexcept { CHECK(effect.SetForceSolo(true)); }));
    REQUIRE(fixture.Tick());
    REQUIRE(fixture.IsSoloTickRegistered(component));
    const uint32 beforeSolo = bridge.ticked;
    const uint32 beforeSoloEffect = bridge.effectTicks;
    REQUIRE(fixture.Tick());
    CHECK(bridge.ticked == beforeSolo + perFrame);
    CHECK(bridge.effectTicks == beforeSoloEffect + 1);

    // 등록 때 Render 상태를 만들었고 이동을 알린다.
    CHECK(bridge.adds == 1);
    const uint32 beforeMove = bridge.transforms;
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.HasSystemState(SystemStateKind::Render));
        CHECK(effect.SetRelativeLocation(Vec3d(10.0, 0.0, 0.0)));
    }));
    CHECK(bridge.transforms == beforeMove + 1);

    // custom primitive data는 Render 상태를 그대로 두고 알린다. 같은 값은 알리지 않는다.
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(effect.SetCustomPrimitiveDataFloat(0, 1.0f));
        CHECK(effect.SetCustomPrimitiveDataFloat(0, 1.0f));
    }));
    REQUIRE(fixture.Tick());
    CHECK(bridge.customDataMarks == 1);
    CHECK(bridge.adds == 1 && bridge.removes == 0);
    fixture.plume->SetSceneBridge(nullptr);
    const uint32 detached = bridge.ticked;
    REQUIRE(fixture.Tick());
    CHECK(bridge.ticked == detached);
}

// PlumeWorldSubsystem이 없는 World(전용 서버처럼)는 bridge가 없어 Render 상태를 원하지 않는다.
TEST(EnginePlume_EffectRenderWithoutSubsystem) {
    EffectFixture fixture(HandOptions(), true, false);
    REQUIRE(fixture.started);
    CHECK(fixture.plume == nullptr);
    const ObjectHandle component = fixture.Spawn();
    REQUIRE(fixture.On(component, [](EffectComponent& effect) noexcept {
        CHECK(!effect.HasSystemState(SystemStateKind::Render));
        CHECK(IsCenteredBounds(effect.SceneBounds(), 1.0, 1.0));
        CHECK(!effect.UpdateSceneBounds(FrameDelta, 1));
    }));
}

} // namespace engine_plume_effect_render_tests_file
