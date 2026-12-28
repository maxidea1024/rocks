#include "AnimationPostProcessRig.h"

#include <Base/Compiler.h>
#include <Platform/PlatformMath.h>

#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

// 편집기가 재생을 처음부터 다시 시작하고, 준 값을 통째로 바꾼다(Docs/Design/AnimationGraph 23.3절).
namespace rocks::test {
namespace skeletal_mesh_animation_restart_tests_file {

using namespace graph_component_fixture;

using Role = SkeletalMeshGraphRole;

constexpr StringView UpperSpeed = "Upper/Speed";
constexpr StringView FixedSpeed = "Fixed/Speed";
constexpr float MiddleArm = (CalmArm + FastestArm) * 0.5f;
// swing과 hold가 진행 중인 시각이다.
constexpr double DuringInterval = 0.625;

struct RestartRig : PostRig {
    explicit RestartRig(WorldKind kind = WorldKind::Game) noexcept : PostRig(kind) {
    }

    ErrorCode RestartError(Role role) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DebugRestartAnimation(role));
            return true;
        });
        return error;
    }

    bool Restart(Role role = Role::Main) noexcept {
        return RestartError(role) == ErrorCode::None;
    }

    AnimationGraphParameterValue Float(StringView name, float value) noexcept {
        AnimationGraphParameterValue parameter;
        parameter.name = name.IsEmpty() ? Name{} : N(name);
        parameter.type = AnimationValueType::Float;
        parameter.value.x = value;
        return parameter;
    }

    AnimationGraphParameterValue Int(StringView name, int32 value) noexcept {
        AnimationGraphParameterValue parameter;
        parameter.name = N(name);
        parameter.type = AnimationValueType::Int;
        parameter.value.intValue = value;
        return parameter;
    }

    ErrorCode ReplaceError(Span<const AnimationGraphParameterValue> values) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.DebugReplaceAnimationParameters(values));
            return true;
        });
        return error;
    }

    template <typename... Values>
    bool Replace(const Values&... values) noexcept {
        const AnimationGraphParameterValue list[] = {values...};
        return ReplaceError(list) == ErrorCode::None;
    }

    bool ReplaceWithNone() noexcept {
        return ReplaceError({}) == ErrorCode::None;
    }

    bool HasInt(StringView name, int32 value) noexcept {
        const Name parameter = N(name);
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.AnimationParameterInt(parameter) == Optional<int32>(value);
        });
    }
};

GraphSpec EventfulMain() noexcept {
    GraphSpec spec;
    spec.withEvents = true;
    return spec;
}

// --- 다시 시작하기 ---

// 시간은 처음으로 가고 준 값은 남는다. 진행 중이던 구간은 끝난다.
TEST(SkeletalMeshAnimationRestart_StartsOver) {
    RestartRig rig;
    REQUIRE(rig.ready && rig.UseGraph(EventfulMain()) && rig.Set("Speed", 0.5f) &&
            rig.Tick(DuringInterval));
    CHECK(rig.IsArm(MiddleArm) && rig.CountOf(Phase::Began, "swing") == 1 &&
          rig.CountOf(Phase::Ended, "swing") == 0);
    REQUIRE(rig.Restart());
    CHECK(rig.IsGraphPlaying() && rig.CountOf(Phase::Ended, "swing") == 1);
    CHECK(rig.IsArm(MiddleArm) && rig.HasFloat("Speed", 0.5f));

    REQUIRE(rig.Tick(0.1875));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 1);
    REQUIRE(rig.Tick(0.125));
    CHECK(rig.CountOf(Phase::Triggered, "step") == 2 && rig.CountOf(Phase::Began, "swing") == 1);
}

// 상태 기계는 입구로 돌아가고, 기다리던 전이 요청은 사라진다.
TEST(SkeletalMeshAnimationRestart_ForgetsRequests) {
    RestartRig rig;
    StateGraphSpec spec;
    spec.takesRequests = true;
    REQUIRE(rig.PlayStates(spec) && rig.Tick(ShortFrame) && rig.Request("Go") &&
            rig.Tick(ShortFrame) && rig.IsIn("Fast"));
    REQUIRE(rig.Restart());
    CHECK(rig.IsIn("Calm"));
    REQUIRE(rig.Request("Go") && rig.Restart() && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Calm"));
}

// 관성으로 이어지던 자세를 버린다. 새 재생은 앞 자세에서 섞지 않는다.
TEST(SkeletalMeshAnimationRestart_ForgetsInertia) {
    RestartRig rig;
    GraphSpec spec;
    spec.switches = true;
    REQUIRE(rig.ready && rig.UseGraph(spec) && rig.Tick(ShortFrame) && rig.Set("Flag", true) &&
            rig.Tick(ShortFrame));
    CHECK(!rig.IsArm(FastestArm));
    REQUIRE(rig.Restart());
    CHECK(rig.IsArm(FastestArm));
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));
}

TEST(SkeletalMeshAnimationRestart_KeepsLayers) {
    RestartRig rig;
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && rifle && rig.UseUpper() && rig.UseLayer(Upper, rifle) &&
            rig.Tick(ShortFrame) && rig.IsArm(RifleArm));
    REQUIRE(rig.Restart());
    CHECK(rig.IsArm(RifleArm) && rig.Chosen(Upper) == RifleAsset);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm));
}

// 도는 컴포지션은 이어진다.
TEST(SkeletalMeshAnimationRestart_KeepsCompositions) {
    constexpr float PlayedArm = 60.0f;
    RestartRig rig;
    REQUIRE(rig.ready && rig.UseGraph() &&
            rig.Apply(Attack, rig.Pose("DefaultGroup", "DefaultSlot", 0.0f, PlayedArm)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(ShortFrame));
    CHECK(!rig.IsArm(CalmArm));
    const auto isPlaying = [&]() noexcept {
        const Name group = rig.N("DefaultGroup");
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return !c.ActiveAnimationComposition(group).IsNull();
        });
    };
    REQUIRE(isPlaying() && rig.Restart());
    CHECK(isPlaying());
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(!rig.IsArm(CalmArm));
}

// 두 재생은 서로 건드리지 않는다.
TEST(SkeletalMeshAnimationRestart_PostProcess) {
    RestartRig rig;
    PostSpec post;
    post.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(EventfulMain()) && rig.UsePost(post) &&
            rig.Set(PostStrength, 0.5f) && rig.Tick(DuringInterval));
    REQUIRE(rig.Restart(Role::PostProcess));
    CHECK(rig.CountOf(Phase::Ended, "hold") == 1 && rig.CountOf(Phase::Ended, "swing") == 0);
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + PostArm * 0.5f) &&
          rig.HasFloat(PostStrength, 0.5f));
    REQUIRE(rig.Restart(Role::Main));
    CHECK(rig.CountOf(Phase::Ended, "hold") == 1 && rig.CountOf(Phase::Ended, "swing") == 1);
}

// 구간의 끝을 받은 처리기가 그래프를 비우면 그것을 따른다.
TEST(SkeletalMeshAnimationRestart_HandlerClearsTheGraph) {
    RestartRig rig;
    const auto none = rig.GraphReference(AssetId{});
    auto clear = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        if (event.phase == Phase::Ended) {
            CHECK(c.SetAnimationGraph(none));
        }
    };
    REQUIRE(rig.ready && rig.OnEvent(clear) && rig.UseGraph(EventfulMain()) &&
            rig.Tick(DuringInterval));
    CHECK(rig.Restart() && !rig.IsGraphPlaying());
    CHECK(rig.RestartError(Role::Main) == ErrorCode::NotReady);
}

TEST(SkeletalMeshAnimationRestart_Errors) {
    constexpr uint32 LodCount = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    RestartRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.RestartError(Role::Main) == ErrorCode::NotReady &&
          rig.RestartError(Role::PostProcess) == ErrorCode::NotReady);

    // 처리기 안에서는 다시 시작하지 않는다.
    uint32 refused = 0;
    auto restart = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent&) noexcept {
        refused += ErrorOf(c.DebugRestartAnimation(Role::Main)) == ErrorCode::Busy ? 1 : 0;
    };
    REQUIRE(rig.UseMeshPost({}, -1, LodCount) && rig.OnEvent(restart) &&
            rig.UseGraph(EventfulMain()) && rig.Tick(0.375));
    CHECK(refused == 1 && rig.CountOf(Phase::Triggered, "step") == 1);

    // LOD 때문에 쉬는 후처리다.
    REQUIRE(rig.UsePost() && rig.SetPostMaxLod(Detailed) && rig.TickAtLod(Coarse, 0.0) &&
            rig.IsPostPlaying());
    CHECK(rig.RestartError(Role::PostProcess) == ErrorCode::NotReady);
}

// 편집기의 진행이 낸 pose 확정 알림 안에서는 다시 시작하지 않는다.
TEST(SkeletalMeshAnimationRestart_RefusesInsideThePoseNotice) {
    RestartRig rig(WorldKind::Editor);
    const auto advance = [&]() noexcept {
        return rig.With(
            [](SkeletalMeshComponent& c) noexcept { return c.AdvanceInEditor(ShortFrame).IsOk(); });
    };
    SkeletalMeshComponent* mesh = nullptr;
    uint32 refused = 0;
    REQUIRE(rig.ready && rig.UseGraph() && advance());
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        mesh = &c;
        return c
            .RegisterOnBoneTransformsFinalized(Delegate<void()>::CreateLambda([&]() noexcept {
                refused +=
                    ErrorOf(mesh->DebugRestartAnimation(Role::Main)) == ErrorCode::Busy ? 1 : 0;
            }))
            .IsOk();
    }));
    REQUIRE(advance());
    CHECK(refused == 1 && rig.IsGraphPlaying());
    // 알림이 끝나면 다시 시작한다. 다시 시작하는 것은 알림을 내지 않는다.
    REQUIRE(rig.Restart());
    CHECK(refused == 1);
}

// 애니메이션을 끈 동안에는 거절하고, 멈춰 있던 재생과 구간이 남는다.
TEST(SkeletalMeshAnimationRestart_RefusesWhileDisabled) {
    RestartRig rig;
    PostSpec post;
    post.withEvents = true;
    REQUIRE(rig.ready && rig.UseGraph(EventfulMain()) && rig.UsePost(post) &&
            rig.Tick(DuringInterval) && rig.Enable(false));
    CHECK(rig.RestartError(Role::Main) == ErrorCode::NotReady &&
          rig.RestartError(Role::PostProcess) == ErrorCode::NotReady);
    CHECK(rig.CountOf(Phase::Ended, "swing") == 0 && rig.CountOf(Phase::Ended, "hold") == 0);
    REQUIRE(rig.Enable(true) && rig.Restart(Role::Main) && rig.Restart(Role::PostProcess));
    CHECK(rig.CountOf(Phase::Ended, "swing") == 1 && rig.CountOf(Phase::Ended, "hold") == 1);
}

// --- 값 바꾸기 ---

// 빠진 것은 기본값으로 돌아가고, 다음 갱신부터 쓴다. 게임이 준 값도 사라진다.
TEST(SkeletalMeshAnimationReplace_DropsTheRest) {
    RestartRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Set("Speed", 1.0f) && rig.Set("Count", 9) &&
            rig.Tick(ShortFrame));
    REQUIRE(rig.Replace(rig.Float("Speed", 0.5f)));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat("Speed", 0.5f) &&
          rig.HasInt("Count", DefaultCount));
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(MiddleArm));
    REQUIRE(rig.ReplaceWithNone() && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm) && rig.HasFloat("Speed", 0.0f));

    // 뒤에 준 값이 덮고, 다시 바꾸면 그것도 사라진다.
    REQUIRE(rig.Replace(rig.Float("Speed", 0.5f)) && rig.Set("Speed", 1.0f) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat("Speed", 1.0f));
    REQUIRE(rig.Replace(rig.Float("Speed", 0.5f)) && rig.Tick(0.0));
    CHECK(rig.IsArm(MiddleArm));
}

// 컴포넌트에 저장한 시작 값은 준 값이 아니다.
TEST(SkeletalMeshAnimationReplace_FallsBackToTheInitialValue) {
    RestartRig rig;
    REQUIRE(rig.ready && rig.SetInitialSpeed(0.5f) && rig.UseGraph());
    REQUIRE(rig.Replace(rig.Float("Speed", 1.0f)) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm));
    REQUIRE(rig.ReplaceWithNone() && rig.Tick(0.0));
    CHECK(rig.IsArm(MiddleArm) && rig.HasFloat("Speed", 0.5f));
}

// 부르는 그래프와 레이어 안의 값도 돌아간다.
TEST(SkeletalMeshAnimationReplace_Paths) {
    RestartRig rig;
    const CallNode call{"Fixed", rig.NewNamed({}, IdleAsset), false};
    REQUIRE(rig.ready && rig.UseGraph(rig.NewCaller(call)));
    REQUIRE(rig.Replace(rig.Float(FixedSpeed, 1.0f)) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat(FixedSpeed, 1.0f));
    REQUIRE(rig.ReplaceWithNone() && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm) && rig.HasFloat(FixedSpeed, 0.0f));

    // 게임이 준 경로의 값도 거둔다.
    REQUIRE(rig.Set(FixedSpeed, 1.0f) && rig.ReplaceWithNone() && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm));
}

TEST(SkeletalMeshAnimationReplace_Layers) {
    GraphLogCapture capture;
    RestartRig rig;
    const MutableGraph rifle = rig.NewNamed({}, RifleAsset);
    REQUIRE(capture.ready && rig.ready && rifle && rig.UseUpper());
    // 지금 레이어에는 없는 이름이다. 레이어를 바꾸면 쓴다.
    REQUIRE(rig.Replace(rig.Float(UpperSpeed, 1.0f)) && rig.UseLayer(Upper, rifle) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm));
    REQUIRE(rig.ReplaceWithNone() && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm) && capture.Pumped().unused == 0);
}

// 맞지 않는 값은 알리지 않고 기억하다가 새 판의 첫 갱신 전에 넣는다.
TEST(SkeletalMeshAnimationReplace_WaitsForTheNewVersion) {
    GraphLogCapture capture;
    RestartRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph());
    // 이름이 같고 타입이 다른 값을 함께 기억한다.
    REQUIRE(
        rig.Replace(rig.Float("Speed", 1.0f), rig.Int("Speed", 7), rig.Float("Missing", 1.0f)) &&
        rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat("Speed", 1.0f) && !rig.HasFloat("Missing", 1.0f));

    GraphSpec changed;
    changed.speedIsInt = true;
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(changed)) == ErrorCode::None);
    CHECK(rig.HasInt("Speed", 7));
    // 돌아온 판은 시작한 자세부터 값을 쓴다.
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(FastestArm) && capture.Pumped().unused == 0);
}

// 거둔 값은 새 판의 새 기본값을 따라간다. 기본값을 준 것과 다르다.
TEST(SkeletalMeshAnimationReplace_FollowsTheNewDefault) {
    RestartRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Replace(rig.Float("Speed", 1.0f)) &&
            rig.ReplaceWithNone());
    GraphSpec changed;
    changed.defaultSpeed = 0.5f;
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(changed)) == ErrorCode::None && rig.Tick(0.0));
    CHECK(rig.IsArm(MiddleArm) && rig.HasFloat("Speed", 0.5f));

    // 준 값은 남는다.
    REQUIRE(rig.Replace(rig.Float("Speed", 1.0f)));
    changed.defaultSpeed = 0.0f;
    REQUIRE(rig.ApplyGraphError(rig.NewGraph(changed)) == ErrorCode::None && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm));
}

// 자료를 로드하기 전에 준 것도 같다.
TEST(SkeletalMeshAnimationReplace_BeforeLoad) {
    GraphLogCapture capture;
    RestartRig rig;
    REQUIRE(capture.ready && rig.ready && rig.SetGraph() &&
            rig.Replace(rig.Float("Speed", 1.0f), rig.Float("Missing", 1.0f)));
    CHECK(rig.HasFloat("Speed", 1.0f));
    REQUIRE(rig.ApplyGraphError(rig.NewGraph()) == ErrorCode::None);
    CHECK(rig.IsArm(FastestArm) && capture.Pumped().unused == 0);
    // 다른 그래프에는 쓰지 않는다.
    REQUIRE(rig.UseGraph(rig.NewGraph(), OtherGraphAsset));
    CHECK(rig.IsArm(CalmArm) && rig.HasFloat("Speed", 0.0f));
}

// 다시 시작해도 값은 남는다.
TEST(SkeletalMeshAnimationReplace_KeptByRestart) {
    RestartRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Replace(rig.Float("Speed", 1.0f)) && rig.Restart());
    CHECK(rig.IsArm(FastestArm));
}

// 목록 하나가 주 그래프와 후처리를 함께 바꾼다.
TEST(SkeletalMeshAnimationReplace_PostProcess) {
    GraphLogCapture capture;
    RestartRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph() && rig.UsePost());
    REQUIRE(rig.Replace(rig.Float("Speed", 1.0f), rig.Float(PostStrength, 0.5f)) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm + PostArm * 0.5f) && rig.HasFloat(PostStrength, 0.5f));
    REQUIRE(rig.Replace(rig.Float("Speed", 1.0f)) && rig.Tick(0.0));
    CHECK(rig.IsArm(FastestArm + PostArm));

    // 다른 후처리로 바꾸면 버린다.
    REQUIRE(rig.Replace(rig.Float(PostStrength, 0.0f)) &&
            rig.UsePost(rig.NewPost({}, OtherPostAsset)) && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm + PostArm) && capture.Pumped().unused == 0);
}

// 후처리가 없을 때 준 값은 알리지 않고 기억하고, 뒤에 로드한 메시의 후처리에 쓴다.
TEST(SkeletalMeshAnimationReplace_BeforeThePostProcess) {
    GraphLogCapture capture;
    RestartRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph() &&
            rig.Replace(rig.Float(PostStrength, 0.5f)) && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm) && capture.Pumped().noPost == 0);
    REQUIRE(rig.UseMeshPost(PostAsset) && rig.ApplyPost(rig.NewPost()) && rig.Tick(0.0));
    CHECK(rig.IsArm(CalmArm + PostArm * 0.5f) && capture.Pumped().noPost == 0);
}

// 실패하면 앞의 것이 그대로다.
TEST(SkeletalMeshAnimationReplace_Errors) {
    constexpr float Infinite = platform::PlatformMath::Infinity<float>();
    RestartRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Replace(rig.Float("Speed", 0.5f)));
    const AnimationGraphParameterValue unnamed[] = {rig.Float("Speed", 1.0f), rig.Float("", 1.0f)};
    const AnimationGraphParameterValue infinite[] = {rig.Float("Speed", 1.0f),
                                                     rig.Float("Other", Infinite)};
    const AnimationGraphParameterValue twice[] = {rig.Float("Speed", 1.0f),
                                                  rig.Float("Speed", 0.25f)};
    CHECK(rig.ReplaceError(unnamed) == ErrorCode::InvalidArgument);
    CHECK(rig.ReplaceError(infinite) == ErrorCode::InvalidArgument);
    CHECK(rig.ReplaceError(twice) == ErrorCode::InvalidArgument);
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsArm(MiddleArm) && rig.HasFloat("Speed", 0.5f));
}

TEST(SkeletalMeshAnimationReplace_AllocationFailure) {
    constexpr uint64 MaxAttempts = 64;
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        RestartRig rig;
        REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost() &&
                rig.Replace(rig.Float("Speed", 0.5f)));
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool replaced = rig.Replace(rig.Float("Speed", 1.0f), rig.Float(PostStrength, 0.0f));
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        CHECK(replaced == finished);
        failures += replaced ? 0 : 1;
        REQUIRE(rig.Tick(0.0));
        CHECK(rig.IsArm(replaced ? FastestArm : MiddleArm + PostArm));
    }

    CHECK(finished && failures > 0);
}

} // namespace skeletal_mesh_animation_restart_tests_file
} // namespace rocks::test

#endif
