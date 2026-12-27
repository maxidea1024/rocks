#include "AnimationGraphComponentRig.h"

#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 그래프의 파라미터다(Docs/Design/AnimationGraph 15.4절).
namespace rocks::test {
namespace skeletal_mesh_animation_graph_parameter_tests_file {

using namespace graph_component_fixture;

// 이름과 값의 잘못은 그래프가 없어도 먼저 알린다. 없는 이름과 다른 타입은 자료가 있을 때만 안다.
TEST(SkeletalMeshGraphParameter_Errors) {
    GraphRig rig;
    REQUIRE(rig.ready);
    constexpr float Infinite = platform::PlatformMath::Infinity<float>();
    CHECK(rig.SetError("", 1.0f) == ErrorCode::InvalidArgument);
    CHECK(rig.SetError("Speed", Infinite) == ErrorCode::InvalidArgument);
    CHECK(rig.SetError("Direction", Vec2(0.0f, Infinite)) == ErrorCode::InvalidArgument);
    CHECK(rig.SetError("Aim", Vec3(0.0f, 0.0f, Infinite)) == ErrorCode::InvalidArgument);
    CHECK(rig.SetError("Speed", 1.0f) == ErrorCode::NotReady);

    REQUIRE(rig.UseGraph());
    CHECK(rig.SetError("Missing", 1.0f) == ErrorCode::NotFound);
    CHECK(rig.SetError("Speed", 1) == ErrorCode::TypeMismatch);
    CHECK(rig.SetError("Speed", true) == ErrorCode::TypeMismatch);
    CHECK(rig.SetError("Speed", Infinite) == ErrorCode::InvalidArgument);
    REQUIRE(rig.Set("Speed", 0.5f));
    CHECK(rig.SetError("Speed", Vec2(1.0f, 1.0f)) == ErrorCode::TypeMismatch);
    CHECK(rig.HasFloat("Speed", 0.5f));
}

// 타입 여섯을 주고 읽는다. 준 적이 없으면 선언의 기본값이다. 다른 타입으로 읽으면 비어 있다.
TEST(SkeletalMeshGraphParameter_Types) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph());
    const Name speed = rig.N("Speed");
    const Name flag = rig.N("Flag");
    const Name count = rig.N("Count");
    const Name direction = rig.N("Direction");
    const Name aim = rig.N("Aim");
    const Name style = rig.N("Style");
    const Name calm = rig.N("Calm");
    const Name angry = rig.N("Angry");
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.AnimationParameterFloat(speed) == Optional<float>(0.0f) &&
               c.AnimationParameterBool(flag) == Optional<bool>(false) &&
               c.AnimationParameterInt(count) == Optional<int32>(DefaultCount) &&
               c.AnimationParameterVec2(direction) == Optional<Vec2>(Vec2(0.0f, 0.0f)) &&
               c.AnimationParameterVec3(aim) == Optional<Vec3>(Vec3::Zero()) &&
               c.AnimationParameterName(style) == Optional<Name>(calm);
    }));
    REQUIRE(rig.Set("Speed", 0.5f) && rig.Set("Flag", true) && rig.Set("Count", 7) &&
            rig.Set("Direction", Vec2(1.0f, 2.0f)) && rig.Set("Aim", Vec3(3.0f, 4.0f, 5.0f)) &&
            rig.Set("Style", angry));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.AnimationParameterFloat(speed) == Optional<float>(0.5f) &&
               c.AnimationParameterBool(flag) == Optional<bool>(true) &&
               c.AnimationParameterInt(count) == Optional<int32>(7) &&
               c.AnimationParameterVec2(direction) == Optional<Vec2>(Vec2(1.0f, 2.0f)) &&
               c.AnimationParameterVec3(aim) == Optional<Vec3>(Vec3(3.0f, 4.0f, 5.0f)) &&
               c.AnimationParameterName(style) == Optional<Name>(angry);
    }));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return !c.AnimationParameterInt(speed) && !c.AnimationParameterFloat(count) &&
               !c.AnimationParameterFloat(style) && !c.AnimationParameterFloat(Name{});
    }));
}

// 준 값은 다음 갱신부터 쓴다. 평가만 다시 하면 그대로다.
TEST(SkeletalMeshGraphParameter_UsedByNextUpdate) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 0.5f));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.RefreshBoneTransforms();
        return true;
    }));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(30.0f));
}

// 로드하기 전에 준 값은 로드한 뒤 확인한다. 맞지 않는 것은 이름마다 한 번 알리고 버린다.
TEST(SkeletalMeshGraphParameter_BeforeLoad) {
    GraphLogCapture capture;
    GraphRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SetGraph());
    REQUIRE(rig.Set("Missing", 1.0f) && rig.Set("Count", 1.0f) && rig.Set("Speed", 5));
    // 자료가 없는 동안에는 다른 타입으로 다시 줄 수 있다.
    REQUIRE(rig.Set("Speed", 0.25f));
    CHECK(rig.HasFloat("Speed", 0.25f) && rig.HasFloat("Missing", 1.0f));
    CHECK(rig.With([count = rig.N("Count")](SkeletalMeshComponent& c) noexcept {
        // 기본값은 아직 모른다.
        return !c.AnimationParameterInt(count);
    }));

    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(25.0f) && rig.HasFloat("Speed", 0.25f) && !rig.HasFloat("Missing", 1.0f));
    CHECK(rig.With([count = rig.N("Count")](SkeletalMeshComponent& c) noexcept {
        return c.AnimationParameterInt(count) == Optional<int32>(DefaultCount);
    }));
    CHECK(capture.Pumped().unused == 2);
    // 버렸으므로 다시 시작해도 다시 알리지 않는다.
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsGraphPlaying() && capture.Pumped().unused == 2);
}

// 기본값, 시작 값, 게임이 준 값의 차례로 덮는다. 시작 값은 다음에 시작할 때부터 쓴다.
TEST(SkeletalMeshGraphParameter_Order) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.SetInitialSpeed(0.5f));
    // 그래프가 없으면 읽을 것도 없다.
    CHECK(!rig.HasFloat("Speed", 0.5f));
    REQUIRE(rig.SetGraph());
    CHECK(rig.HasFloat("Speed", 0.5f));
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(30.0f) && rig.HasFloat("Speed", 0.5f));

    REQUIRE(rig.SetInitialSpeed(1.0f) && rig.Tick(0.0));
    // 재생 중에는 읽는 값도 쓰는 값과 같다.
    CHECK(rig.IsArm(30.0f) && rig.HasFloat("Speed", 0.5f));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat("Speed", 1.0f));
    REQUIRE(rig.Set("Speed", 0.25f) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(25.0f) && rig.HasFloat("Speed", 0.25f));
}

TEST(SkeletalMeshGraphParameter_InitialErrors) {
    GraphLogCapture capture;
    GraphRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SetInitialSpeed(0.5f));
    AnimationGraphParameterValue good;
    good.name = rig.N("Speed");
    good.value.x = 1.0f;
    AnimationGraphParameterValue unnamed = good;
    unnamed.name = Name{};
    AnimationGraphParameterValue infinite = good;
    infinite.value.y = platform::PlatformMath::Infinity<float>();
    AnimationGraphParameterValue sameName = good;
    sameName.type = AnimationValueType::Int;
    const AnimationGraphParameterValue lists[][2] = {
        {good, unnamed}, {good, infinite}, {good, sameName}};
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        bool refused = true;
        for (const auto& list : lists) {
            refused = refused &&
                      ErrorOf(c.SetInitialAnimationParameters(list)) == ErrorCode::InvalidArgument;
        }

        return refused && c.InitialAnimationParameters().Size() == 1 &&
               c.InitialAnimationParameters()[0].value.x == 0.5f;
    }));

    // 그래프와 맞지 않는 시작 값은 한 번 알리고 쓰지 않는다. 저장한 값은 남는다.
    AnimationGraphParameterValue missing = good;
    missing.name = rig.N("Missing");
    const AnimationGraphParameterValue values[] = {good, missing};
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters(values).IsOk();
    }));
    REQUIRE(rig.UseGraph());
    CHECK(rig.IsArm(FastestArm) && capture.Pumped().unused == 1);
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(capture.Pumped().unused == 1);
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.InitialAnimationParameters().Size() == 2;
    }));
}

// 메시, 방식, enableAnimation을 바꿔도 남고 다른 그래프를 넣으면 버린다.
TEST(SkeletalMeshGraphParameter_Lifetime) {
    GraphRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 0.5f));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsArm(30.0f));
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationSingleNode));
    CHECK(!rig.IsGraphPlaying() && rig.HasFloat("Speed", 0.5f));
    // 자료를 놓았으므로 이름과 타입을 다시 확인하지 않는다.
    REQUIRE(rig.Set("Speed", 0.75f));
    REQUIRE(rig.SetPlayMode(AnimationMode::AnimationGraph) &&
            rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(35.0f));
    REQUIRE(rig.Enable(false) && rig.Enable(true) && rig.Tick(0.0));
    CHECK(rig.IsArm(35.0f));

    REQUIRE(rig.SetGraph(OtherGraphAsset));
    CHECK(!rig.HasFloat("Speed", 0.75f));
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(), OtherGraphAsset) == ErrorCode::None);
    CHECK(rig.IsArm(CalmArm) && rig.HasFloat("Speed", 0.0f));
}

// 새 판에서 타입이 바뀐 것만 버린다.
TEST(SkeletalMeshGraphParameter_NewVersion) {
    GraphLogCapture capture;
    GraphRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph() && rig.Set("Speed", 0.5f) &&
            rig.Set("Count", 9) && rig.Tick(0.0));
    CHECK(rig.IsArm(30.0f));
    GraphSpec changed;
    changed.speedIsInt = true;
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(changed)) == ErrorCode::None);
    CHECK(capture.Pumped().unused == 1);
    CHECK(rig.With(
        [speed = rig.N("Speed"), count = rig.N("Count")](SkeletalMeshComponent& c) noexcept {
            return !c.AnimationParameterFloat(speed) &&
                   c.AnimationParameterInt(speed) == Optional<int32>(0) &&
                   c.AnimationParameterInt(count) == Optional<int32>(9);
        }));
}

// 이벤트의 처리기가 준 값은 다음 프레임에 보인다.
TEST(SkeletalMeshGraphParameter_SetInsideHandler) {
    GraphRig rig;
    GraphSpec spec;
    spec.withEvents = true;
    const Name step = rig.N("step");
    const Name speed = rig.N("Speed");
    auto act = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        if (event.name == step) {
            CHECK(c.SetAnimationParameter(speed, 1.0f));
        }
    };
    REQUIRE(rig.ready && rig.OnEvent(act) && rig.UseGraph(spec) && rig.Tick(0.375));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1 && rig.IsArm(CalmArm));
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm));
}

} // namespace skeletal_mesh_animation_graph_parameter_tests_file
} // namespace rocks::test
