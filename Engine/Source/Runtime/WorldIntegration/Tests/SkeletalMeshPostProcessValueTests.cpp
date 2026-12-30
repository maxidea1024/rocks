#include "AnimationPostProcessRig.h"
#include "MeshScriptTestSupport.h"

#include <Base/InitializerList.h>

// 후처리 그래프에 주는 값이다(Docs/Design/AnimationGraph 19.9절): "PostProcess/"로 시작하는
// 파라미터, 시작 값, 상태 기계, 전이 요청, 레이어와 그 수명.
namespace rocks::test {
namespace skeletal_mesh_post_process_value_tests_file {

using namespace graph_component_fixture;
using mesh_fixture::VillainAsset;
using mesh_script_fixture::UseWorldWithNames;

constexpr StringView PostRequest = "PostProcess/Go";
constexpr float Halved = 0.5f;

struct PostValueRig : PostRig {
    // 이름 pool이 World보다 먼저 사라지지 않게 한다.
    ~PostValueRig() noexcept {
        fixture.world.Reset();
    }

    // 후처리의 상태 기계가 Go를 기다린다.
    bool UseStates() noexcept {
        StateGraphSpec main;
        main.takesRequests = true;
        PostSpec post;
        post.hasStates = true;
        return PlayStates(main) && UsePost(post);
    }

    bool IsPostIn(StringView state) noexcept {
        const Name machine = N(PostMachine);
        const Name expected = N(state);
        return With([&](SkeletalMeshComponent& c) noexcept {
            const Optional<Name> current = c.CurrentAnimationState(machine);
            return current && *current == expected;
        });
    }
};

TEST(SkeletalMeshPostValue_Parameters) {
    GraphLogCapture capture;
    PostValueRig rig;
    REQUIRE(capture.ready && rig.ready && rig.UseGraph());
    CHECK(rig.SetError(PostStrength, Halved) == ErrorCode::NotReady);
    // 로드하기 전에 준 값은 로드한 뒤에 쓴다. 그래프에 없는 것은 그때 알리고 버린다.
    REQUIRE(rig.SetPost(PostAsset) && rig.Set(PostStrength, Halved) &&
            rig.Set("PostProcess/Unknown", 1.0f));
    CHECK(rig.HasFloat(PostStrength, Halved) && !rig.HasFloat("Strength", Halved));
    REQUIRE(rig.ApplyPost(rig.NewPost()) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * Halved) && rig.HasFloat(PostStrength, Halved));
    CHECK(capture.Pumped().unused == 1);

    CHECK(rig.SetError("PostProcess/Unknown", 1.0f) == ErrorCode::NotFound);
    CHECK(rig.SetError("PostProcess/Speed", 1.0f) == ErrorCode::NotFound);
    CHECK(rig.SetError("Strength", 1.0f) == ErrorCode::NotFound);
    CHECK(rig.SetError(PostStrength, true) == ErrorCode::TypeMismatch);
    // 이름의 대소문자는 가리지 않는다.
    REQUIRE(rig.Set("postprocess/strength", 1.0f) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm));
}

// 시작 값은 재생마다 자기 것만 읽는다. 후처리 그래프가 없는 메시면 알린다.
TEST(SkeletalMeshPostValue_InitialParameters) {
    GraphLogCapture capture;
    PostValueRig rig;
    AnimationGraphParameterValue values[2];
    values[0].name = rig.N("Speed");
    values[0].value.x = 1.0f;
    values[1].name = rig.N(PostStrength);
    values[1].value.x = 0.5f;
    REQUIRE(capture.ready && rig.ready && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters(values).IsOk();
    }));
    REQUIRE(rig.UseGraph() && rig.UsePost() && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm + PostArm * 0.5f) && rig.HasFloat(PostStrength, 0.5f));
    CHECK(capture.Pumped().unused == 0 && capture.Pumped().noPost == 0);
    // 재생 중에 비워도 다음에 시작할 때까지 그대로다.
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters({}).IsOk();
    }) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm + PostArm * 0.5f) && rig.HasFloat(PostStrength, 0.5f));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.SetInitialAnimationParameters(values).IsOk();
    }));
    REQUIRE(rig.SetPost(AssetId{}) && rig.ApplyMesh(HeroAsset));
    CHECK(capture.Pumped().unused == 0 && capture.Pumped().noPost == 1);
}

// 주 그래프를 바꾸거나 새 판이 와도 남고, 다른 후처리 그래프로 바꾸면 버린다.
TEST(SkeletalMeshPostValue_Lifetime) {
    PostValueRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost() && rig.Set(PostStrength, Halved));
    REQUIRE(rig.UseGraph(rig.NewGraph(), OtherGraphAsset) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * Halved));
    const MutableGraph edited = rig.NewPost();
    REQUIRE(rig.ApplyPost(edited));
    CHECK(rig.LoadedPost() == edited.Get() && rig.IsArm(CalmArm + PostArm * Halved));

    REQUIRE(rig.SetPost(OtherPostAsset));
    CHECK(!rig.IsPostPlaying() && !rig.HasFloat(PostStrength, Halved));
    REQUIRE(rig.UsePost(edited) && rig.Tick(ShortFrame));
    CHECK(rig.HasFloat(PostStrength, 1.0f) && rig.IsArm(CalmArm + PostArm));
}

// 컴포넌트의 그래프가 메시의 것보다 먼저다. 메시의 그래프에 준 값은 다른 메시로 바꾸면 버린다.
TEST(SkeletalMeshPostValue_MeshGraph) {
    PostValueRig rig;
    const MutableGraph ofMesh = rig.NewPost();
    PostSpec stronger;
    stronger.arm = OtherPostArm;
    REQUIRE(rig.ready && rig.UseGraph() && rig.UseMeshPost(PostAsset) && rig.ApplyPost(ofMesh) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm));
    REQUIRE(rig.UsePost(rig.NewPost(stronger, OtherPostAsset)) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + OtherPostArm));
    CHECK(rig.ApplyPostError(ofMesh) == ErrorCode::InvalidArgument);
    REQUIRE(rig.SetPost(AssetId{}) && rig.ApplyPost(ofMesh) && rig.Set(PostStrength, Halved));

    // 같은 메시의 새 판이면 남는다.
    REQUIRE(rig.UseMeshPost(PostAsset) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * Halved));
    REQUIRE(rig.UseMeshPost(PostAsset, -1, 1, VillainAsset) && rig.ApplyPost(ofMesh) &&
            rig.Tick(ShortFrame));
    CHECK(rig.HasFloat(PostStrength, 1.0f) && rig.IsArm(CalmArm + PostArm));

    // 컴포넌트의 그래프에 준 값은 메시를 바꿔도 남는다.
    REQUIRE(rig.SetPost(PostAsset) && rig.Set(PostStrength, Halved) && rig.UseMeshPost({}) &&
            rig.ApplyPost(ofMesh) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * Halved));
    // 메시에도 컴포넌트에도 없으면 멈춘다.
    REQUIRE(rig.SetPost(AssetId{}) && rig.Tick(ShortFrame));
    CHECK(!rig.IsPostPlaying() && rig.IsArm(CalmArm));
    CHECK(rig.SetError(PostStrength, Halved) == ErrorCode::NotReady);
}

// 앞을 붙이지 않은 요청은 주 그래프에만, 붙인 요청은 후처리에만 간다.
TEST(SkeletalMeshPostValue_TransitionRequests) {
    PostValueRig rig;
    REQUIRE(rig.UseStates() && rig.Request(PostRequest) && rig.Tick(ShortFrame));
    CHECK(rig.IsPostIn("Turn") && rig.IsIn("Calm") && rig.IsArm(CalmArm + OtherPostArm));
    CHECK(rig.CountOf(Phase::Triggered, "turned") == 1);
    usize turns = 0;
    for (const AnimationStateChange& change : rig.changes) {
        turns += change.machine == rig.N(PostMachine) && change.previous == rig.N("Rest") &&
                         change.next == rig.N("Turn")
                     ? 1
                     : 0;
    }

    CHECK(turns == 1);
    REQUIRE(rig.Request("Go") && rig.Tick(ShortFrame));
    CHECK(rig.IsIn("Fast") && rig.IsPostIn("Turn"));

    // 꺼져 있거나 쓸 그래프가 없으면 부탁할 곳이 없다.
    REQUIRE(rig.EnablePost(false));
    CHECK(rig.RequestError(PostRequest) == ErrorCode::NotReady);
    REQUIRE(rig.EnablePost(true) && rig.SetPost(AssetId{}));
    CHECK(rig.RequestError(PostRequest) == ErrorCode::NotReady);

    // 로드하기 전에 부탁한 것은 시작할 때 쓴다.
    PostSpec post;
    post.hasStates = true;
    REQUIRE(rig.SetPost(PostAsset) && rig.Request(PostRequest) && rig.ApplyPost(rig.NewPost(post)));
    CHECK(rig.IsPostIn("Turn"));
}

TEST(SkeletalMeshPostValue_ClearingRequests) {
    struct Case {
        StringView cleared;
        bool keepsMain;
        bool keepsPost;
    };

    for (const Case& entry :
         {Case{"PostProcess", true, false}, Case{PostRequest, true, false}, Case{"", false, true},
          Case{"Go", false, true},
          // 뒤가 빈 이름은 전부라는 뜻이 아니다.
          Case{"PostProcess/", true, true}, Case{"PostProcess/None", true, true},
          Case{"PostProcess/_5", true, true}}) {
        PostValueRig rig;
        REQUIRE(rig.UseStates() && rig.Request("Go") && rig.Request(PostRequest) &&
                rig.ClearRequests(entry.cleared) && rig.Tick(ShortFrame));
        CHECK(rig.IsIn(entry.keepsMain ? "Fast" : "Calm"));
        CHECK(rig.IsPostIn(entry.keepsPost ? "Turn" : "Rest"));
    }
}

// 메시를 바꿀 때 구간의 끝을 받은 처리기가 준 것은 새 메시의 것이다. 앞서 준 것은 버린다.
TEST(SkeletalMeshPostValue_GivenWhileChangingTheMesh) {
    PostValueRig rig;
    PostSpec spec;
    spec.hasStates = true;
    spec.withEvents = true;
    const MutableGraph post = rig.NewPost(spec);
    const Name hold = rig.N("hold");
    const Name go = rig.N(PostRequest);
    const Name strength = rig.N(PostStrength);
    uint32 given = 0;
    auto give = [&](SkeletalMeshComponent& c, const SkeletalMeshClipEvent& event) noexcept {
        if (event.name == hold && event.phase == Phase::Ended && given++ == 0) {
            CHECK(c.RequestAnimationTransition(go) && c.SetAnimationParameter(strength, Halved));
        }
    };
    // 메시가 없는 동안에는 World의 이름 pool로 PostProcess 경로를 알아본다.
    REQUIRE(rig.ready && post && UseWorldWithNames(rig) && rig.OnEvent(give) && rig.UseGraph() &&
            rig.UseMeshPost(PostAsset) && rig.ApplyPost(post) && rig.Tick(0.625));
    CHECK(rig.IsPostIn("Rest") && rig.CountOf(Phase::Began, "hold") == 1 && given == 0);

    REQUIRE(rig.UseMeshPost(PostAsset, -1, 1, VillainAsset));
    CHECK(given == 1 && rig.HasFloat(PostStrength, Halved));
    REQUIRE(rig.ApplyPost(post) && rig.Tick(ShortFrame));
    CHECK(rig.IsPostIn("Turn") && rig.IsArm(CalmArm + OtherPostArm * Halved));

    // 끄면 기다리던 요청도 버린다.
    REQUIRE(rig.SetPost(OtherPostAsset) && rig.Request(PostRequest) && rig.EnablePost(false) &&
            rig.EnablePost(true) && rig.ApplyPost(rig.NewPost(spec, OtherPostAsset)) &&
            rig.Tick(ShortFrame));
    CHECK(rig.IsPostIn("Rest"));
}

TEST(SkeletalMeshPostValue_Layers) {
    PostValueRig rig;
    PostSpec layered;
    layered.hasLayer = true;
    const MutableGraph post = rig.NewPost(layered);
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rig.ready && post && rifle && rig.UseUpper());
    CHECK(rig.ChooseLayer(PostStyle, RifleAsset) == ErrorCode::NotReady);
    REQUIRE(rig.UsePost(post) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm + PostArm));
    REQUIRE(rig.UseLayer(PostStyle, rifle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm + RifleArm) && rig.Chosen(PostStyle) == RifleAsset);
    CHECK(rig.Chosen(Upper).IsNull());
    CHECK(rig.ChooseLayer("PostProcess/Nope", RifleAsset) == ErrorCode::NotFound);
    CHECK(rig.ChooseLayer("Style", RifleAsset) == ErrorCode::NotFound);

    // 두 인스턴스를 한 묶음으로 바꿀 수 없다. 어느 것도 바뀌지 않는다.
    const auto reference = rig.GraphReference(SwordAsset);
    const AnimationLayerChoice mixed[] = {{rig.N(Upper), &reference},
                                          {rig.N(PostStyle), &reference}};
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.SetAnimationLayers(mixed)) == ErrorCode::InvalidArgument;
    }));
    CHECK(rig.Chosen(Upper).IsNull() && rig.Chosen(PostStyle) == RifleAsset);

    // 껐다 켜도 고른 것이 남는다. 이 World에는 loader가 없어 그 자료를 기다리지 않는다.
    REQUIRE(rig.EnablePost(false) && rig.EnablePost(true) && rig.ApplyPost(post) &&
            rig.Tick(ShortFrame));
    CHECK(rig.Chosen(PostStyle) == RifleAsset && rig.IsPostPlaying());
    CHECK(rig.IsArm(IdleArm + PostArm));
    REQUIRE(rig.ApplyLayer(PostStyle, rifle) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsPostPlaying() && rig.IsArm(IdleArm + RifleArm));

    REQUIRE(rig.ResetLayer(PostStyle) && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(IdleArm + PostArm));
}

} // namespace skeletal_mesh_post_process_value_tests_file
} // namespace rocks::test
