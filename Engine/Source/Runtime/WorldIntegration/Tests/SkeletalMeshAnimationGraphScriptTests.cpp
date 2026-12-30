#include "AnimationPostProcessRig.h"
#include "MeshScriptTestSupport.h"

#include <AnimationGraph/AnimationPathName.h>
#include <Core/Text/String.h>
#include <math.h>

#include <Base/InitializerList.h>

// Sparks에 보이는 애니메이션 그래프 함수와 이벤트의 시험이다(Docs/Design/AnimationGraph 20.2절).
// 함수는 Sparks 호스트처럼 리플렉션으로 부르고, 같은 일을 하는 C++ 함수와 견준다. 생성된 schema로
// Sparks 원본이 컴파일되는지는 SparksToolsBindingTests.cpp가 본다.
namespace rocks::test {
namespace skeletal_mesh_graph_script_tests_file {

using namespace graph_component_fixture;

constexpr StringView Speed = "Speed";
constexpr StringView Flag = "Flag";
constexpr StringView Count = "Count";
constexpr StringView Direction = "Direction";
constexpr StringView Aim = "Aim";
constexpr StringView Style = "Style";
constexpr StringView Run = "Run";
constexpr StringView Rest = "Rest";
constexpr StringView Calm = "Calm";
constexpr StringView Fast = "Fast";
constexpr StringView Go = "Go";
constexpr StringView Empty = "";
// 어떤 이름 pool에도 없는 글자다.
constexpr StringView Stranger = "NobodyEverNamedAnythingLikeThis";
constexpr float RequestLifetime = 0.2f;

constexpr StringView Readers[] = {
    "ScriptAnimationParameterBool", "ScriptAnimationParameterInt",  "ScriptAnimationParameterFloat",
    "ScriptAnimationParameterVec2", "ScriptAnimationParameterVec3", "ScriptAnimationParameterName",
};

// 상태가 바뀐 이벤트 하나다. isScript면 스크립트용 이벤트다.
struct StateSeen {
    explicit StateSeen(Allocator& allocator) noexcept
        : machine(allocator), previous(allocator), next(allocator) {
    }

    bool isScript = false;
    String machine;
    String previous;
    String next;
};

struct GraphScriptRig : PostRig {
    // withNames면 에셋과 같은 이름 pool을 쓰는 World로 바꾼다.
    explicit GraphScriptRig(bool withNames = true) noexcept : states(fixture.allocator) {
        ready =
            ready && (!withNames || (mesh_script_fixture::UseWorldWithNames(*this) && MakeRoot()));
    }

    ~GraphScriptRig() noexcept {
        // 이름 pool이 World보다 먼저 사라지지 않게 한다.
        fixture.world.Reset();
    }

    template <typename... Args>
    ErrorCode Run(StringView function, const Args&... args) noexcept {
        return mesh_script_fixture::InvokeScript(
            fixture, component, function, [](const FunctionCall&) noexcept {}, args...);
    }

    // T를 돌려주는 함수의 결과다. 부르지 못하면 시험이 실패하고 기본값이다.
    template <typename T, typename... Args>
    T Read(StringView function, const Args&... args) noexcept {
        T value{};
        CHECK(mesh_script_fixture::InvokeScript(
                  fixture, component, function,
                  [&](const FunctionCall& call) noexcept {
                      const T* const result = call.ResultValue<T>();
                      CHECK(result != nullptr);
                      if (result != nullptr) {
                          value = *result;
                      }
                  },
                  args...) == ErrorCode::None);
        return value;
    }

    // 문자열을 돌려주는 function(name)의 결과가 expected인지다.
    bool ReadsText(StringView function, StringView name, StringView expected) noexcept {
        bool matches = false;
        ReadText(function, name, [&](const Optional<String>& text) noexcept {
            matches = text && text->View() == expected;
        });
        return matches;
    }

    // function(name)의 결과가 비어 있는지다. 값 종류마다 결과의 타입이 다르다.
    bool ReadsNothing(StringView function, StringView name) noexcept {
        bool isEmpty = false;
        if (function == "ScriptAnimationParameterBool") {
            isEmpty = !Read<Optional<bool>>(function, name);
        } else if (function == "ScriptAnimationParameterInt") {
            isEmpty = !Read<Optional<int32>>(function, name);
        } else if (function == "ScriptAnimationParameterVec2") {
            isEmpty = !Read<Optional<Vec2>>(function, name);
        } else if (function == "ScriptAnimationParameterVec3") {
            isEmpty = !Read<Optional<Vec3>>(function, name);
        } else if (function == "ScriptAnimationParameterFloat" ||
                   function == "ScriptAnimationStateSeconds") {
            isEmpty = !Read<Optional<float>>(function, name);
        } else {
            ReadText(function, name,
                     [&](const Optional<String>& text) noexcept { isEmpty = !text; });
        }

        return isEmpty;
    }

    Optional<float> Weight(StringView machine, StringView state) noexcept {
        return Read<Optional<float>>("ScriptAnimationStateWeight", machine, state);
    }

    bool IsKnown(StringView name) const noexcept {
        return assets.names.TryFind(name).IsOk();
    }

    // C++ 이벤트와 스크립트용 이벤트를 받은 순서대로 states에 적는다.
    bool ListenToBoth() noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.animationStateChanged
                       .TryAddLambda([this](WeakObjectRef<SkeletalMeshComponent>,
                                            const AnimationStateChange& change) noexcept {
                           AddNative(change);
                       })
                       .IsOk() &&
                   c.scriptAnimationStateChanged
                       .TryAddLambda([this](const String& machine, const String& previous,
                                            const String& next) noexcept {
                           Add(true, machine.View(), previous.View(), next.View());
                       })
                       .IsOk();
        });
    }

    // index번째로 받은 두 이벤트가 C++의 것, 스크립트의 것 순서이고 내용이 같은지다.
    bool IsPair(usize index, StringView machine, StringView previous,
                StringView next) const noexcept {
        const usize first = index * 2;
        return first + 1 < states.Size() && !states[first].isScript && states[first + 1].isScript &&
               Is(states[first], machine, previous, next) &&
               Is(states[first + 1], machine, previous, next);
    }

    Array<StateSeen> states;

private:
    template <typename Body>
    void ReadText(StringView function, StringView name, Body&& body) noexcept {
        CHECK(mesh_script_fixture::InvokeScript(
                  fixture, component, function,
                  [&](const FunctionCall& call) noexcept {
                      const auto* const result = call.ResultValue<Optional<String>>();
                      CHECK(result != nullptr);
                      if (result != nullptr) {
                          body(*result);
                      }
                  },
                  name) == ErrorCode::None);
    }

    static bool Is(const StateSeen& seen, StringView machine, StringView previous,
                   StringView next) noexcept {
        return seen.machine.View() == machine && seen.previous.View() == previous &&
               seen.next.View() == next;
    }

    void Add(bool isScript, StringView machine, StringView previous, StringView next) noexcept {
        StateSeen seen(fixture.allocator);
        seen.isScript = isScript;
        CHECK(seen.machine.TryAssign(machine) && seen.previous.TryAssign(previous) &&
              seen.next.TryAssign(next) && states.TryPushBack(Move(seen)));
    }

    void AddNative(const AnimationStateChange& change) noexcept {
        const auto machine = assets.names.Acquire(change.machine);
        const auto next = assets.names.Acquire(change.next);
        const auto previous = assets.names.Acquire(change.previous);
        REQUIRE(machine && next && previous);
        // 빈 이름의 글자는 "None"이고, 스크립트에는 빈 글자로 준다.
        Add(false, machine.Value().View(),
            change.previous.IsNone() ? StringView{} : previous.Value().View(), next.Value().View());
    }
};

TEST(SkeletalMeshGraphScript_Parameters) {
    GraphScriptRig rig;
    REQUIRE(rig.ready && rig.UseGraph());
    // 주기 전에는 그래프의 기본값이다.
    CHECK(rig.Read<Optional<int32>>("ScriptAnimationParameterInt", Count).ValueOr(0) ==
          DefaultCount);
    CHECK(rig.ReadsText("ScriptAnimationParameterName", Style, Calm));

    CHECK(rig.Run("ScriptSetAnimationParameterBool", Flag, true) == ErrorCode::None);
    CHECK(rig.Run("ScriptSetAnimationParameterInt", Count, int32{7}) == ErrorCode::None);
    CHECK(rig.Run("ScriptSetAnimationParameterFloat", Speed, 1.0f) == ErrorCode::None);
    CHECK(rig.Run("ScriptSetAnimationParameterVec2", Direction, Vec2(1.0f, 2.0f)) ==
          ErrorCode::None);
    CHECK(rig.Run("ScriptSetAnimationParameterVec3", Aim, Vec3(3.0f, 4.0f, 5.0f)) ==
          ErrorCode::None);
    CHECK(rig.Run("ScriptSetAnimationParameterName", Style, Fast) == ErrorCode::None);

    CHECK(rig.Read<Optional<bool>>("ScriptAnimationParameterBool", Flag).ValueOr(false));
    CHECK(rig.Read<Optional<int32>>("ScriptAnimationParameterInt", Count).ValueOr(0) == 7);
    CHECK(rig.Read<Optional<float>>("ScriptAnimationParameterFloat", Speed).ValueOr(0.0f) == 1.0f);
    const auto direction = rig.Read<Optional<Vec2>>("ScriptAnimationParameterVec2", Direction);
    CHECK(direction && direction->x == 1.0f && direction->y == 2.0f);
    const auto aim = rig.Read<Optional<Vec3>>("ScriptAnimationParameterVec3", Aim);
    CHECK(aim && aim->x == 3.0f && aim->y == 4.0f && aim->z == 5.0f);
    CHECK(rig.ReadsText("ScriptAnimationParameterName", Style, Fast));
    // 값이 그래프에 닿는다.
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(FastestArm) && rig.HasFloat(Speed, 1.0f));

    // 빈 이름도 값이다. 값이 없는 것과 다르다.
    CHECK(rig.Run("ScriptSetAnimationParameterName", Style, Empty) == ErrorCode::None);
    CHECK(rig.ReadsText("ScriptAnimationParameterName", Style, Empty));
}

TEST(SkeletalMeshGraphScript_ParameterErrors) {
    GraphScriptRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.Run("ScriptSetAnimationParameterFloat", Speed, 1.0f) == ErrorCode::NotReady);
    REQUIRE(rig.UseGraph());
    // 타입이 다르면 넣지도 읽지도 못한다.
    CHECK(rig.Run("ScriptSetAnimationParameterBool", Speed, true) == ErrorCode::TypeMismatch);
    CHECK(rig.Run("ScriptSetAnimationParameterInt", Speed, int32{1}) == ErrorCode::TypeMismatch);
    CHECK(rig.Run("ScriptSetAnimationParameterFloat", Count, 1.0f) == ErrorCode::TypeMismatch);
    CHECK(rig.Run("ScriptSetAnimationParameterVec2", Aim, Vec2(1.0f, 1.0f)) ==
          ErrorCode::TypeMismatch);
    CHECK(rig.Run("ScriptSetAnimationParameterVec3", Direction, Vec3(1.0f, 1.0f, 1.0f)) ==
          ErrorCode::TypeMismatch);
    CHECK(rig.Run("ScriptSetAnimationParameterName", Flag, Fast) == ErrorCode::TypeMismatch);
    CHECK(rig.ReadsNothing("ScriptAnimationParameterBool", Speed) &&
          rig.ReadsNothing("ScriptAnimationParameterInt", Speed) &&
          rig.ReadsNothing("ScriptAnimationParameterFloat", Count) &&
          rig.ReadsNothing("ScriptAnimationParameterVec2", Aim) &&
          rig.ReadsNothing("ScriptAnimationParameterVec3", Direction) &&
          rig.ReadsNothing("ScriptAnimationParameterName", Flag));

    CHECK(rig.Run("ScriptSetAnimationParameterFloat", Empty, 1.0f) == ErrorCode::InvalidArgument);
    CHECK(rig.Run("ScriptSetAnimationParameterFloat", Speed, NAN) == ErrorCode::InvalidArgument);
    CHECK(rig.Run("ScriptSetAnimationParameterFloat", Stranger, 1.0f) == ErrorCode::NotFound);
    CHECK(rig.HasFloat(Speed, 0.0f));
}

// 아무 글자나 물어도 이름 pool은 늘지 않는다. 모르는 이름이 든 경로도 그렇다.
TEST(SkeletalMeshGraphScript_ReadingKeepsThePoolSmall) {
    GraphScriptRig rig;
    REQUIRE(rig.ready && rig.PlayStates() && rig.Tick(ShortFrame));
    constexpr StringView Unknown[] = {
        Stranger,
        "Main/NobodyEverNamedAnythingLikeThis",
        "PostProcess/NobodyEverNamedAnythingLikeThis",
        "/Main",
        "Main/",
        "Main//Main",
        Empty,
        // 아래는 pool에 없어도 빈 이름으로 찾아지는 글자가 들어 있다.
        "None",
        "_1",
        "_1/_2",
        "Main/_1",
        "Main/None",
        "PostProcess/None",
        "PostProcess/_5",
        // 이름은 다 알지만 그래프가 이렇게 깊을 수 없다.
        "Main/Main/Main/Main/Main/Main/Main/Main/Main/Main/Main",
    };
    // 아는 이름으로 되어 있어도 파라미터가 아니면 경로를 넣지 않는다.
    constexpr StringView Known[] = {"Main/Calm", "Calm/Main", "PostProcess/Main"};
    const uint64 before = rig.assets.names.Stats().entryCount;
    for (const StringView name : Known) {
        CHECK(rig.ReadsNothing("ScriptCurrentAnimationState", name) &&
              rig.ReadsNothing("ScriptAnimationStateSeconds", name) && !rig.Weight(name, Calm) &&
              !rig.Weight(MainMachine, name) &&
              !rig.Read<bool>("ScriptIsAnimationLayerLoadPending", name) &&
              rig.Run("ScriptClearAnimationTransitionRequests", name) == ErrorCode::None);
    }

    for (const StringView name : Unknown) {
        for (const StringView reader : Readers) {
            CHECK(rig.ReadsNothing(reader, name));
        }

        CHECK(rig.ReadsNothing("ScriptCurrentAnimationState", name) &&
              rig.ReadsNothing("ScriptAnimationStateSeconds", name) && !rig.Weight(name, Calm) &&
              !rig.Weight(MainMachine, name) &&
              !rig.Read<bool>("ScriptIsAnimationLayerLoadPending", name));
        if (!name.IsEmpty()) {
            CHECK(rig.Run("ScriptClearAnimationTransitionRequests", name) == ErrorCode::None);
        }
    }

    CHECK(rig.assets.names.Stats().entryCount == before);
}

// 부르는 그래프의 것을 경로로 읽는다. 파라미터 경로의 전체 글자는 아무도 이름으로 만들지 않는다.
TEST(SkeletalMeshGraphScript_ReadsThroughPaths) {
    GraphScriptRig rig;
    const MutableGraph inner = rig.ready ? rig.NewStateGraph() : MutableGraph{};
    REQUIRE(inner);
    inner->asset = IdleAsset;
    REQUIRE(rig.UseGraph(rig.NewCaller(CallNode{Upper, inner, false})) && rig.Tick(ShortFrame));
    constexpr StringView UpperMain = "Upper/Main";
    constexpr StringView UpperRun = "Upper/Run";
    REQUIRE(!rig.IsKnown(UpperRun));
    CHECK(rig.ReadsText("ScriptCurrentAnimationState", UpperMain, Calm));
    CHECK(rig.Weight(UpperMain, Calm).ValueOr(0.0f) == 1.0f);
    CHECK(rig.Read<Optional<float>>("ScriptAnimationStateSeconds", UpperMain).HasValue());
    const auto run = rig.Read<Optional<bool>>("ScriptAnimationParameterBool", UpperRun);
    CHECK(run && !*run);
    CHECK(rig.Run("ScriptSetAnimationParameterBool", UpperRun, true) == ErrorCode::None);
    CHECK(rig.Read<Optional<bool>>("ScriptAnimationParameterBool", UpperRun).ValueOr(false));
    // 아는 이름으로 된 경로라도 없는 것은 없다.
    CHECK(rig.ReadsNothing("ScriptCurrentAnimationState", "Main/Upper") &&
          rig.ReadsNothing("ScriptAnimationParameterBool", "Upper/Calm"));
}

TEST(SkeletalMeshGraphScript_Layers) {
    GraphScriptRig rig;
    REQUIRE(rig.ready && rig.UseUpper() && rig.Tick(ShortFrame) && rig.IsArm(IdleArm));
    const MutableGraph rifle = rig.NewArm(RifleArm, RifleAsset);
    REQUIRE(rifle);
    const auto reference = rig.GraphReference(RifleAsset);
    CHECK(!rig.Read<bool>("ScriptIsAnimationLayerLoadPending", Upper));
    CHECK(rig.Run("ScriptSetAnimationLayer", Upper, reference) == ErrorCode::None);
    CHECK(rig.Chosen(Upper) == RifleAsset &&
          rig.Read<bool>("ScriptIsAnimationLayerLoadPending", Upper));
    REQUIRE(rig.ApplyLayer(Upper, rifle) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.IsArm(RifleArm) && !rig.Read<bool>("ScriptIsAnimationLayerLoadPending", Upper));
    CHECK(rig.Run("ScriptResetAnimationLayer", Upper) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.Chosen(Upper).IsNull() && rig.IsArm(IdleArm));

    CHECK(rig.Run("ScriptSetAnimationLayer", Empty, reference) == ErrorCode::InvalidArgument);
    CHECK(rig.Run("ScriptSetAnimationLayer", Stranger, reference) == ErrorCode::NotFound);
    CHECK(rig.Run("ScriptResetAnimationLayer", Empty) == ErrorCode::InvalidArgument);
    CHECK(rig.Run("ScriptResetAnimationLayer", Lower) == ErrorCode::NotFound);
}

TEST(SkeletalMeshGraphScript_States) {
    GraphScriptRig rig;
    REQUIRE(rig.ready && rig.PlayStates() && rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.ReadsText("ScriptCurrentAnimationState", MainMachine, Calm));
    CHECK(rig.Weight(MainMachine, Calm).ValueOr(0.0f) == 1.0f);
    // 없는 상태와 빈 이름은 비어 있다.
    CHECK(!rig.Weight(MainMachine, Speed) && !rig.Weight(MainMachine, Empty) &&
          !rig.Weight(Empty, Calm));
    const auto seconds = rig.Read<Optional<float>>("ScriptAnimationStateSeconds", MainMachine);
    CHECK(seconds && *seconds == static_cast<float>(rig.Seconds()) && *seconds > 0.0f);

    REQUIRE(rig.Run("ScriptSetAnimationParameterBool", Run, true) == ErrorCode::None &&
            rig.Tick(ShortFrame) && rig.Tick(ShortFrame));
    CHECK(rig.ReadsText("ScriptCurrentAnimationState", MainMachine, Fast));
    const float fast = rig.Weight(MainMachine, Fast).ValueOr(0.0f);
    CHECK(fast > 0.0f && fast < 1.0f && fast == rig.WeightOf(Fast) &&
          rig.Weight(MainMachine, Calm).ValueOr(0.0f) == rig.WeightOf(Calm));

    // 분기점에 머물면 이름이 빈 상태다. 상태 기계가 없는 것과 다르다.
    GraphScriptRig blocked;
    StateGraphSpec spec;
    spec.startsBlocked = true;
    REQUIRE(blocked.ready && blocked.PlayStates(spec) && blocked.Tick(ShortFrame));
    CHECK(blocked.ReadsText("ScriptCurrentAnimationState", MainMachine, Empty));
}

TEST(SkeletalMeshGraphScript_TransitionRequests) {
    GraphScriptRig rig;
    StateGraphSpec spec;
    spec.takesRequests = true;
    REQUIRE(rig.ready);
    CHECK(rig.Run("ScriptRequestAnimationTransition", Go, RequestLifetime) == ErrorCode::NotReady);
    REQUIRE(rig.PlayStates(spec) && rig.Tick(ShortFrame) && rig.IsIn(Calm));
    CHECK(rig.Run("ScriptRequestAnimationTransition", Empty, RequestLifetime) ==
          ErrorCode::InvalidArgument);
    CHECK(rig.Run("ScriptRequestAnimationTransition", Go, 0.0f) == ErrorCode::InvalidArgument);

    // 그 이름을 지우거나 모두 지우면 전이하지 않는다.
    for (const StringView cleared : {Go, Empty}) {
        CHECK(rig.Run("ScriptRequestAnimationTransition", Go, RequestLifetime) == ErrorCode::None);
        CHECK(rig.Run("ScriptClearAnimationTransitionRequests", cleared) == ErrorCode::None);
        REQUIRE(rig.Tick(ShortFrame));
        CHECK(rig.IsIn(Calm));
    }

    // 다른 이름은 이 요청을 지우지 않는다. 모르는 이름도 전부로 읽지 않는다.
    CHECK(rig.Run("ScriptRequestAnimationTransition", Go, RequestLifetime) == ErrorCode::None);
    CHECK(rig.Run("ScriptClearAnimationTransitionRequests", Rest) == ErrorCode::None);
    CHECK(rig.Run("ScriptClearAnimationTransitionRequests", Stranger) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsIn(Fast));
}

TEST(SkeletalMeshGraphScript_ChoosesGraphs) {
    GraphScriptRig rig;
    REQUIRE(rig.ready);
    CHECK(!rig.Read<bool>("IsAnimationGraphPlaying"));
    const MutableGraph graph = rig.NewGraph();
    REQUIRE(graph);
    CHECK(rig.Run("SetAnimationGraph", rig.GraphReference(GraphAsset)) == ErrorCode::None);
    CHECK(!rig.Read<bool>("IsAnimationGraphPlaying"));
    REQUIRE(rig.ApplyGraphError(graph) == ErrorCode::None && rig.Tick(ShortFrame));
    CHECK(rig.Read<bool>("IsAnimationGraphPlaying") && rig.IsArm(CalmArm));

    PostSpec spec;
    spec.hasStates = true;
    CHECK(rig.Run("SetPostProcessGraph", rig.GraphReference(PostAsset)) == ErrorCode::None);
    REQUIRE(rig.ApplyPost(rig.NewPost(spec)) && rig.Tick(ShortFrame));
    CHECK(rig.IsPostPlaying() && rig.IsArm(CalmArm + PostArm));
    // 후처리의 것은 PostProcess로 시작하는 경로다.
    REQUIRE(!rig.IsKnown(PostStrength));
    CHECK(rig.ReadsText("ScriptCurrentAnimationState", PostMachine, Rest));
    CHECK(rig.Read<Optional<float>>("ScriptAnimationParameterFloat", PostStrength).ValueOr(0.0f) ==
          1.0f);
    CHECK(rig.Run("ScriptSetAnimationParameterFloat", PostStrength, 0.5f) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsArm(CalmArm + PostArm * 0.5f));

    // "PostProcess"만 주면 후처리의 요청을 모두 지운다. 빈 이름은 주 그래프의 것만 지운다.
    constexpr StringView PostGo = "PostProcess/Go";
    CHECK(rig.Run("ScriptRequestAnimationTransition", PostGo, RequestLifetime) == ErrorCode::None);
    CHECK(rig.Run("ScriptClearAnimationTransitionRequests", AnimationPostProcessPathName) ==
          ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.ReadsText("ScriptCurrentAnimationState", PostMachine, Rest));
    CHECK(rig.Run("ScriptRequestAnimationTransition", PostGo, RequestLifetime) == ErrorCode::None);
    CHECK(rig.Run("ScriptClearAnimationTransitionRequests", Empty) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.ReadsText("ScriptCurrentAnimationState", PostMachine, "Turn"));

    CHECK(rig.Run("SetPostProcessEnabled", false) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(!rig.IsPostPlaying() && rig.IsArm(CalmArm));
    // 후처리의 상태 기계도 이벤트를 낸다.
    CHECK(rig.Run("SetPostProcessEnabled", true) == ErrorCode::None);
    REQUIRE(rig.ListenToBoth() && rig.ApplyPost(rig.NewPost(spec)) && rig.Tick(ShortFrame));
    CHECK(rig.states.Size() == 2 && rig.IsPair(0, PostMachine, Empty, Rest));
}

// 로드하기 전에 부탁한 것은 시작할 때 쓴다. 그때 지울 수도 있다.
TEST(SkeletalMeshGraphScript_RequestsWhileLoading) {
    constexpr StringView PostGo = "PostProcess/Go";
    PostSpec spec;
    spec.hasStates = true;
    for (const bool clears : {false, true}) {
        GraphScriptRig rig;
        REQUIRE(rig.ready && rig.SetPost(PostAsset));
        CHECK(rig.Run("ScriptRequestAnimationTransition", PostGo, RequestLifetime) ==
              ErrorCode::None);
        if (clears) {
            CHECK(rig.Run("ScriptClearAnimationTransitionRequests", AnimationPostProcessPathName) ==
                  ErrorCode::None);
        }

        REQUIRE(rig.Tick(ShortFrame) && rig.ApplyPost(rig.NewPost(spec)) && rig.Tick(ShortFrame));
        CHECK(rig.ReadsText("ScriptCurrentAnimationState", PostMachine, clears ? Rest : "Turn"));
    }
}

// 스크립트용 이벤트는 바뀔 때마다 C++ 이벤트 바로 뒤에 온다. 한 프레임에 여러 번 바뀌어도 그렇다.
TEST(SkeletalMeshGraphScript_StateEventFollowsNative) {
    GraphScriptRig rig;
    StateGraphSpec spec;
    spec.chains = true;
    REQUIRE(rig.ready && rig.ListenToBoth() && rig.PlayStates(spec) && rig.Tick(ShortFrame));
    CHECK(rig.states.Size() == 2 && rig.IsPair(0, MainMachine, Empty, Calm));
    REQUIRE(rig.Set(Run, true) && rig.Tick(ShortFrame));
    CHECK(rig.states.Size() == 6 && rig.IsPair(1, MainMachine, Calm, Fast) &&
          rig.IsPair(2, MainMachine, Fast, "End"));
}

// C++ 처리기가 컴포넌트를 파괴하면 스크립트에는 그 변경도, 뒤의 변경도 가지 않는다.
TEST(SkeletalMeshGraphScript_StateEventStopsAfterDestroy) {
    GraphScriptRig rig;
    StateGraphSpec spec;
    spec.chains = true;
    REQUIRE(rig.ready && rig.PlayStates(spec) && rig.Tick(ShortFrame));
    bool destroyed = false;
    auto destroy = [&](SkeletalMeshComponent&, const AnimationStateChange&) noexcept {
        destroyed = rig.fixture.world->DestroyComponent(rig.component).IsOk();
    };
    REQUIRE(rig.ListenToBoth() && rig.OnChange(destroy));
    REQUIRE(rig.Set(Run, true) && rig.Tick(ShortFrame));
    CHECK(destroyed && rig.states.Size() == 1 && !rig.states[0].isScript);
    CHECK(rig.fixture.world->Tick(0.0));
}

// 이름 pool이 없는 World에서 이름이 필요한 함수는 Unsupported이고 읽는 함수는 비어 있다. 이름이
// 비면 부를 수 있다. 스크립트용 이벤트는 오지 않고 C++ 이벤트는 온다.
TEST(SkeletalMeshGraphScript_WithoutNames) {
    GraphScriptRig rig(false);
    StateGraphSpec spec;
    spec.takesRequests = true;
    REQUIRE(rig.ready && rig.ListenToBoth() && rig.PlayStates(spec) && rig.Tick(ShortFrame));
    CHECK(rig.states.Size() == 1 && !rig.states[0].isScript);
    CHECK(rig.Run("ScriptSetAnimationParameterBool", Run, true) == ErrorCode::Unsupported);
    CHECK(rig.Run("ScriptSetAnimationParameterName", Run, Calm) == ErrorCode::Unsupported);
    CHECK(rig.Run("ScriptSetAnimationParameterBool", Empty, true) == ErrorCode::InvalidArgument);
    CHECK(rig.Run("ScriptSetAnimationLayer", Upper, rig.GraphReference(RifleAsset)) ==
          ErrorCode::Unsupported);
    CHECK(rig.Run("ScriptResetAnimationLayer", Upper) == ErrorCode::Unsupported);
    CHECK(rig.Run("ScriptRequestAnimationTransition", Go, RequestLifetime) ==
          ErrorCode::Unsupported);
    CHECK(rig.ReadsNothing("ScriptAnimationParameterBool", Run) &&
          rig.ReadsNothing("ScriptCurrentAnimationState", MainMachine) &&
          rig.ReadsNothing("ScriptAnimationStateSeconds", MainMachine) &&
          !rig.Weight(MainMachine, Calm));

    // 이름을 찾지 못한 지우기는 아무것도 지우지 않고, 빈 이름은 모두 지운다.
    REQUIRE(rig.Request(Go));
    CHECK(rig.Run("ScriptClearAnimationTransitionRequests", Empty) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsIn(Calm));
    REQUIRE(rig.Request(Go));
    CHECK(rig.Run("ScriptClearAnimationTransitionRequests", Go) == ErrorCode::None);
    REQUIRE(rig.Tick(ShortFrame));
    CHECK(rig.IsIn(Fast));
}

} // namespace skeletal_mesh_graph_script_tests_file
} // namespace rocks::test
