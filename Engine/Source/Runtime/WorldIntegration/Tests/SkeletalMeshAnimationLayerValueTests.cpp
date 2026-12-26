#include "AnimationGraphLayerRig.h"

#include <Base/InitializerList.h>

// 부르는 그래프의 파라미터를 경로로 읽고 쓰는 것과, 물러난 레이어의 이벤트다(Docs/Design/
// AnimationGraph 19.8절).
namespace rocks::test {
namespace skeletal_mesh_animation_layer_value_tests_file {

using namespace graph_component_fixture;

constexpr StringView UpperSpeed = "Upper/Speed";
// Speed가 0.5일 때다.
constexpr float MiddleArm = (CalmArm + FastestArm) * 0.5f;
// swing이 진행 중인 시각이다.
constexpr double DuringSwing = 0.625;

// --- 파라미터 ---

// CallGraph 안의 것은 자료만 보고 확인한다.
TEST(SkeletalMeshLayerParameter_CalledGraphs) {
    LayerRig rig;
    const CallNode calls[] = {{"Fixed", rig.NewNamed({}, IdleAsset), false},
                              {"Given", rig.NewNamed({}, IdleAsset), false, 0.0f, true}};
    REQUIRE(rig.ready && rig.UseGraph(rig.NewCaller(calls)));
    CHECK(rig.IsArm((CalmArm + FastestArm) * 0.5f));
    CHECK(rig.SetError("Fixed/Speed", 1.0f) == ErrorCode::None);
    CHECK(rig.SetError("Fixed/Missing", 1.0f) == ErrorCode::NotFound);
    CHECK(rig.SetError("Missing/Speed", 1.0f) == ErrorCode::NotFound);
    CHECK(rig.SetError("Fixed/Speed", 1) == ErrorCode::TypeMismatch);
    CHECK(rig.SetError("Given/Speed", 0.0f) == ErrorCode::Unsupported);
    CHECK(rig.HasFloat("Fixed/Speed", 1.0f) && rig.HasFloat("Given/Speed", 1.0f));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));

    // 메시를 바꿔 다시 시작해도 남는다.
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(FastestArm));
}

// 로드하기 전에 준 경로는 시작할 때 확인한다. 핀이 정하는 것도 알리고 버린다.
TEST(SkeletalMeshLayerParameter_BeforeLoad) {
    GraphLogCapture capture;
    LayerRig rig;
    const CallNode calls[] = {{"Fixed", rig.NewNamed({}, IdleAsset), false},
                              {"Given", rig.NewNamed({}, IdleAsset), false, 0.0f, true}};
    REQUIRE(capture.ready && rig.ready && rig.SetGraph() && rig.Set("Fixed/Speed", 1.0f) &&
            rig.Set("Fixed/Missing", 1.0f) && rig.Set("Given/Speed", 0.0f) &&
            rig.UseGraph(rig.NewCaller(calls)));
    CHECK(rig.IsArm(FastestArm) && capture.Pumped().unused == 2);
}

// 레이어 안의 것은 레이어에 없어도 기억하고, 그런 파라미터가 있는 레이어로 바꾸면 넣는다.
TEST(SkeletalMeshLayerParameter_FollowTheLayers) {
    GraphLogCapture capture;
    LayerRig rig;
    const MutableGraph rifle = rig.NewNamed({}, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    GraphSpec other;
    other.speedIsInt = true;
    const MutableGraph integer = rig.NewNamed(other, NestAsset);
    REQUIRE(capture.ready && rig.ready && rifle && sword && integer && rig.UseUpper());
    REQUIRE(rig.Set(UpperSpeed, 0.5f));
    CHECK(rig.HasFloat(UpperSpeed, 0.5f));
    REQUIRE(rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(MiddleArm));
    CHECK(rig.SetError(UpperSpeed, 1) == ErrorCode::TypeMismatch);
    REQUIRE(rig.UseLayer(Upper, sword) && rig.Tick(ShortFrame) && rig.Set(UpperSpeed, 1.0f) &&
            rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm) && capture.Pumped().unused == 0);

    // 타입이 다른 레이어에서는 한 번 알리고 쓰지 않는다. 값은 남는다.
    REQUIRE(rig.UseLayer(Upper, integer) && rig.Tick(ShortFrame) && rig.UseLayer(Upper, sword) &&
            rig.UseLayer(Upper, integer) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm) && !rig.HasFloat(UpperSpeed, 1.0f));
    CHECK(capture.Pumped().unused == 1);
    REQUIRE(rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat(UpperSpeed, 1.0f));
}

// 로드하고 있는 레이어의 것이면 지금 레이어와 타입이 달라도 기억한다.
TEST(SkeletalMeshLayerParameter_WaitForTheLoad) {
    LayerRig rig;
    GraphSpec other;
    other.speedIsInt = true;
    const MutableGraph integer = rig.NewNamed(other, NestAsset);
    const MutableGraph rifle = rig.NewNamed({}, RifleAsset);
    REQUIRE(rig.ready && integer && rifle && rig.UseUpper() && rig.UseLayer(Upper, integer) &&
            rig.Tick(ShortFrame));
    CHECK(rig.SetError(UpperSpeed, 1.0f) == ErrorCode::TypeMismatch);
    REQUIRE(rig.ChooseLayer(Upper, RifleAsset) == ErrorCode::None && rig.Set(UpperSpeed, 1.0f) &&
            rig.ApplyLayer(Upper, rifle) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));
}

// 읽는 순서는 준 값, 시작 값, 도는 그래프의 기본값이다.
TEST(SkeletalMeshLayerParameter_ReadOrder) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewNamed({}, RifleAsset);
    REQUIRE(rig.ready && rifle);
    const Name path = rig.N(UpperSpeed);
    const Name count = rig.N("Upper/Count");
    AnimationGraphParameterValue initial;
    initial.name = path;
    initial.value.x = 0.5f;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters({&initial, 1}).IsOk();
    }));
    REQUIRE(rig.SetGraph() && rig.UseLayer(Upper, rifle) && rig.UseUpper());
    CHECK(rig.IsArm(MiddleArm) && rig.HasFloat(UpperSpeed, 0.5f));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.AnimationParameterInt(count) == Optional<int32>(DefaultCount);
    }));
    REQUIRE(rig.Set(UpperSpeed, 1.0f) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat(UpperSpeed, 1.0f));
}

// 재생 중에 바꾼 시작 값은 다음에 시작할 때까지 쓰지 않는다. 그사이에 끼운 레이어에서도 같다.
TEST(SkeletalMeshLayerParameter_StartValuesStay) {
    LayerRig rig;
    const MutableGraph rifle = rig.NewNamed({}, RifleAsset);
    REQUIRE(rig.ready && rifle);
    AnimationGraphParameterValue initial;
    initial.name = rig.N(UpperSpeed);
    const auto setInitial = [&](float value) noexcept {
        initial.value.x = value;
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetInitialAnimationParameters({&initial, 1}).IsOk();
        });
    };
    REQUIRE(setInitial(0.5f) && rig.UseUpper() && setInitial(1.0f));
    CHECK(rig.HasFloat(UpperSpeed, 0.5f));
    REQUIRE(rig.UseLayer(Upper, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(MiddleArm) && rig.HasFloat(UpperSpeed, 0.5f));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat(UpperSpeed, 1.0f));
}

// --- 이벤트 ---

// 물러난 레이어가 시작한 구간은 바꾼 뒤의 첫 프레임에 끝난다. 그 뒤에는 자료를 쥐지 않는다.
TEST(SkeletalMeshLayerEvent_RetiredLayersEndTheirStates) {
    LayerRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    MutableGraph rifle = rig.NewNamed(spec, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    REQUIRE(rig.ready && rifle && sword && rig.UseUpper() && rig.UseLayer(Upper, rifle) &&
            rig.Tick(DuringSwing));
    const WeakPtr<AnimationGraphShared> weak(rifle);
    rifle = {};
    CHECK(rig.CountOf(Phase::Began, "swing") == 1 && rig.CountOf(Phase::Ended, "swing") == 0);
    REQUIRE(rig.UseLayer(Upper, sword));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 0 && weak.Lock());
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 1 && !weak.Lock());
}

// 알림을 끈 동안에는 끝을 내지 못하므로 자료를 쥐고 있다가, 켠 뒤에 끝낸다.
TEST(SkeletalMeshLayerEvent_SuppressedEndsWait) {
    LayerRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    MutableGraph rifle = rig.NewNamed(spec, RifleAsset);
    REQUIRE(rig.ready && rifle && rig.UseUpper() && rig.UseLayer(Upper, rifle) &&
            rig.Tick(DuringSwing));
    rifle = {};
    const auto suppress = [&](bool value) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            c.SetSuppressNotifyEventDispatch(value);
            return true;
        });
    };
    REQUIRE(suppress(true) && rig.ResetLayer(Upper) && rig.Tick(ShortFrame) &&
            rig.Tick(ShortFrame));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 0);
    REQUIRE(suppress(false) && rig.Tick(ShortFrame));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 1);
}

// 처리기가 레이어를 바꿔도 이번 프레임의 목록은 옛 자료로 끝까지 나온다.
TEST(SkeletalMeshLayerEvent_ChangeInsideHandler) {
    LayerRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    MutableGraph rifle = rig.NewNamed(spec, RifleAsset);
    const MutableGraph sword = rig.NewArm(SwordArm, SwordAsset);
    REQUIRE(rig.ready && rifle && sword && rig.UseUpper() && rig.UseLayer(Upper, rifle));
    rifle = {};
    const Name upper = rig.N(Upper);
    const auto reference = rig.GraphReference(SwordAsset);
    uint32 changed = 0;
    auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        if (event.phase == Phase::Triggered) {
            changed += c.SetAnimationLayer(upper, reference).IsOk() &&
                               c.ApplyLoadedAnimationLayer(upper, SwordAsset, sword).IsOk()
                           ? 1
                           : 0;
        }
    };
    REQUIRE(rig.OnEvent(act) && rig.Tick(DuringSwing));
    const Name swing = rig.N("swing");
    CHECK(changed == 1);
    CHECK(rig.recorder.Are({Fired({}, Phase::Triggered, rig.N("step")),
                            Fired({}, Phase::Began, swing), Fired({}, Phase::Ticked, swing)}));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(SwordArm) && rig.CountOf(Phase::Ended, "swing") == 1);
}

} // namespace skeletal_mesh_animation_layer_value_tests_file
} // namespace rocks::test
