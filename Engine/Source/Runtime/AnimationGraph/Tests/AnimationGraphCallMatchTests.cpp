#include "AnimationGraphCallTestScene.h"
#include "AnimationGraphInertiaTestNodes.h"

#include <AnimationGraph/AnimationInertialRequest.h>
#include <AnimationGraph/AnimationSyncMethod.h>
#include <AnimationRuntime/QueuedClipEvent.h>
#include <Base/InitializerList.h>

// 그래프를 부른 결과가 그 내용을 바깥에 펴 놓은 결과와 같은지다(Docs/Design/AnimationGraph
// 19.11절). pose와 커브는 bit까지 같아야 한다.
namespace animation_graph_call_match_tests {

using namespace animation_graph_play_test;

// 안쪽과 바깥이 함께 쓰는 값이다. back은 늘 flag의 반대다.
struct MatchValues {
    AnimationValueRef alpha;
    AnimationValueRef flag;
    AnimationValueRef back;
};

struct MatchShape {
    // 입력을 뺀 안쪽 내용의 노드 수다.
    uint32 size = 0;
    uint32 inputs = 1;
    // 바깥의 출력 아래에 관성 노드를 둔다.
    bool inertialize = false;
    // 그래프를 겹쳐 부르는 수다. 0이면 펴 놓는다.
    uint32 levels = 0;
};

MatchValues AddValues(CallScene& scene) noexcept {
    MatchValues values;
    values.alpha = scene.Float("Alpha", 0.0f);
    values.flag = scene.Switch("Flag");
    values.back = scene.Switch("Back");
    return values;
}

void AddCall(CallScene& scene, uint32 graph, StringView name, const MatchShape& shape,
             const MatchValues& values) noexcept {
    const uint32 next = scene.Next() + 1;
    const std::initializer_list<CallValue> given = {
        {"Alpha", AnimationValueType::Float, values.alpha},
        {"Flag", AnimationValueType::Bool, values.flag},
        {"Back", AnimationValueType::Bool, values.back}};
    if (shape.inputs == 0) {
        (void)scene.CallGraph(graph, name, {}, given);
    } else if (shape.inputs == 1) {
        (void)scene.CallGraph(graph, name, {{"A", next}}, given);
    } else {
        (void)scene.CallGraph(graph, name, {{"A", next}, {"B", next + 1}}, given);
    }
}

void AddInputPoses(CallScene& scene, const MatchShape& shape) noexcept {
    constexpr StringView Names[] = {"A", "B"};
    for (uint32 input = 0; input < shape.inputs; ++input) {
        (void)scene.InputPose(Names[input]);
    }
}

// content(장면, 첫 입력의 번호, 값)는 다음 번호부터 안쪽 내용을, outside(장면, 값)는 다음 번호부터
// 입력들을 차례로 더한다.
template <typename Content, typename Outside>
MatchValues Build(CallScene& scene, const MatchShape& shape, Content content,
                  Outside outside) noexcept {
    const auto addContent = [&](const MatchValues& values) noexcept {
        const uint32 inputs = scene.Next() + shape.size;
        content(scene, inputs, values);
        CHECK(scene.Next() == inputs);
    };
    uint32 graph = 0;
    for (uint32 level = 0; level < shape.levels; ++level) {
        const MatchValues values = AddValues(scene);
        (void)scene.t.Pose(AnimationOutputNodeKey, {1});
        if (level == 0) {
            addContent(values);
        } else {
            AddCall(scene, graph, "Deeper", shape, values);
        }

        AddInputPoses(scene, shape);
        graph = scene.TakeGraph();
    }

    const MatchValues values = AddValues(scene);
    (void)scene.t.Pose(AnimationOutputNodeKey, {1});
    if (shape.inertialize) {
        (void)AddInertializeNode(scene, 2);
    }

    if (shape.levels == 0) {
        addContent(values);
    } else {
        AddCall(scene, graph, "Call", shape, values);
    }

    outside(scene, values);
    return values;
}

struct MatchStep {
    double seconds = 0.0;
    float alpha = 0.0f;
    bool flag = false;
};

// 가중이 같아 순서로 정해지는 장면이 없게 0.5는 쓰지 않는다.
constexpr MatchStep MatchSteps[] = {
    {0.125, 0.375f, false}, {0.25, 1.0f, false},   {0.125, 0.0f, false}, {0.125, 0.25f, true},
    {0.0625, 0.75f, true},  {0.125, 0.75f, false}, {0.25, 0.625f, true}, {0.5, 1.0f, true},
    {0.125, 0.0f, false},   {0.125, 0.0f, true},   {0.25, 0.25f, false}, {0.75, 0.625f, false},
};

void Prepare(CallScene& scene, const MatchValues& values, const MatchStep& step) noexcept {
    scene.Set(values.alpha, step.alpha);
    scene.Set(values.flag, Slot::FromBool(step.flag));
    scene.Set(values.back, Slot::FromBool(!step.flag));
}

bool SamePose(const CallScene& left, const CallScene& right) noexcept {
    for (const uint16 bone : left.clips.required.Evaluate()) {
        const Transform3f& a = left.pose.Local()[bone];
        const Transform3f& b = right.pose.Local()[bone];
        if (!(a.translation == b.translation) || !(a.rotation == b.rotation) ||
            !(a.scale == b.scale)) {
            return false;
        }
    }

    return true;
}

bool SameCurve(CallScene& left, CallScene& right, StringView name) noexcept {
    return left.poseChannels.curves.Size() == right.poseChannels.curves.Size() &&
           left.poseChannels.curves.Get(left.N(name), -1.0f) ==
               right.poseChannels.curves.Get(right.N(name), -1.0f);
}

bool SameRootMotion(const CallScene& left, const CallScene& right) noexcept {
    const Optional<Transform3f> a = left.graph->RootMotion();
    const Optional<Transform3f> b = right.graph->RootMotion();
    if (!a || !b) {
        return a.HasValue() == b.HasValue();
    }

    return Near(a->translation.x, b->translation.x, PlayTolerance) &&
           Near(a->translation.y, b->translation.y, PlayTolerance);
}

// 두 장면의 자료는 따로이므로 클립은 번호로 견준다. 없으면 클립의 수다.
uint32 ClipOf(const CallScene& scene, const void* source) noexcept {
    uint32 clip = 0;
    while (clip < scene.clips.data.clips.Size() &&
           scene.clips.data.clips[clip].data.Get() != source) {
        ++clip;
    }

    return clip;
}

// 순서는 견주지 않는다. 부르는 그래프는 안쪽을 먼저 갱신하므로 펴 놓은 것과 다르다.
bool SameEvents(const CallScene& left, const CallScene& right) noexcept {
    const Span<const QueuedClipEvent> expected = left.graph->Events();
    const Span<const QueuedClipEvent> events = right.graph->Events();
    if (expected.Size() != events.Size()) {
        return false;
    }

    const auto count = [](const CallScene& scene, const QueuedClipEvent& wanted,
                          uint32 clip) noexcept {
        uint32 found = 0;
        for (const QueuedClipEvent& event : scene.graph->Events()) {
            const bool same =
                ClipOf(scene, event.source) == clip && event.eventIndex == wanted.eventIndex &&
                event.reachedEnd == wanted.reachedEnd && event.isState == wanted.isState &&
                event.fromInactive == wanted.fromInactive;
            found += same ? 1 : 0;
        }

        return found;
    };
    for (const QueuedClipEvent& event : expected) {
        const uint32 clip = ClipOf(left, event.source);
        if (count(left, event, clip) != count(right, event, clip)) {
            return false;
        }
    }

    return true;
}

// 상태 기계의 이름은 경로라 다르다. 이름이 있는 전이와 가중을 견준다.
bool SameChanges(CallScene& left, CallScene& right) noexcept {
    const Span<const AnimationStateChange> expected = left.graph->StateChanges();
    const Span<const AnimationStateChange> changes = right.graph->StateChanges();
    if (expected.Size() != changes.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        const AnimationStateChange& a = expected[index];
        const AnimationStateChange& b = changes[index];
        // 두 장면은 이름 표가 따로다.
        for (const StringView name : {StringView("Base"), StringView("Act")}) {
            if ((a.next == left.N(name)) != (b.next == right.N(name)) ||
                (a.previous == left.N(name)) != (b.previous == right.N(name))) {
                return false;
            }
        }
    }

    return true;
}

bool SameRequests(const CallScene& left, const CallScene& right) noexcept {
    const Span<const AnimationInertialRequest> expected = left.graph->InertialRequests();
    const Span<const AnimationInertialRequest> requests = right.graph->InertialRequests();
    if (expected.Size() != requests.Size()) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (expected[index].seconds != requests[index].seconds) {
            return false;
        }
    }

    return true;
}

// clips가 클립을 더한 장면 둘을 같은 값으로 진행하며 견준다.
template <typename Clips, typename Content, typename Outside>
bool Matches(MatchShape shape, Clips clips, Content content, Outside outside) noexcept {
    CallScene flat;
    clips(flat);
    const MatchValues flatValues = Build(flat, shape, content, outside);
    if (!Must(flat.Start())) {
        return false;
    }

    for (uint32 levels = 1; levels <= 2; ++levels) {
        CallScene nested;
        clips(nested);
        shape.levels = levels;
        const MatchValues values = Build(nested, shape, content, outside);
        if (!Must(nested.Start())) {
            return false;
        }

        // 부르는 노드는 요청이 지나간다고 본다. 그래서 안쪽이 받을 때도 참일 수 있지만, 컴포넌트가
        // 받아야 하는데 거짓이면 안 된다.
        CHECK(nested.graph->UsesComponentInertia() || !flat.graph->UsesComponentInertia());
        flat.graph->Reset();
        flat.random = RandomStream(1);
        flat.worldSeconds = 0.0;
        for (const MatchStep& step : MatchSteps) {
            CallScene* const scenes[] = {&flat, &nested};
            for (CallScene* scene : scenes) {
                Prepare(*scene, scene == &flat ? flatValues : values, step);
                AnimationGraphEventStep events{scene->random};
                AnimationGraphStep next = scene->NextStep(step.seconds);
                next.events = &events;
                next.extractRootMotion = true;
                next.lockRoot = true;
                if (!Must(scene->Update(next) && scene->Evaluate() && scene->BuffersAreFree())) {
                    return false;
                }
            }

            const bool same = SamePose(flat, nested) && SameCurve(flat, nested, "Smile") &&
                              SameRootMotion(flat, nested) && SameEvents(flat, nested) &&
                              SameChanges(flat, nested) && SameRequests(flat, nested);
            if (!Must(same)) {
                return false;
            }

            flat.graph->ClearInertialRequests();
            nested.graph->ClearInertialRequests();
        }
    }

    return true;
}

// 클립 0은 안쪽, 1과 2는 바깥에서 쓴다.
void AddMatchClips(CallScene& scene) noexcept {
    REQUIRE(scene.AddSlide(0.0f, 8.0f) && scene.AddSlide(-3.0f, 5.0f) &&
            scene.clips.AddMover(1, 2, 10.0f));
    REQUIRE(scene.clips.AddEvent(0, 0.25f) && scene.clips.AddEvent(1, 0.5f, 0.25f) &&
            scene.clips.AddEvent(2, 1.0f) && scene.clips.AddCurve(0, "Smile", 0.0f, 1.0f) &&
            scene.clips.AddCurve(1, "Smile", 1.0f, 0.25f));
}

void PlayOne(CallScene& scene, const MatchValues&) noexcept {
    (void)scene.PlayClip(1);
}

void PlayTwo(CallScene& scene, const MatchValues&) noexcept {
    (void)scene.PlayClip(1);
    (void)scene.PlayClip(2);
}

TEST(AnimationGraphCallMatch_BlendsAClipWithTheInput) {
    CHECK(Matches(
        {.size = 2}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input - 1, input, values.alpha);
            (void)scene.PlayClip(0);
        },
        &PlayOne));
}

TEST(AnimationGraphCallMatch_BlendsTwoInputs) {
    CHECK(Matches(
        {.size = 1, .inputs = 2}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input, input + 1, values.alpha);
        },
        &PlayTwo));
}

TEST(AnimationGraphCallMatch_PlaysWithoutInputs) {
    CHECK(Matches(
        {.size = 3, .inputs = 0}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input - 2, input - 1, values.alpha);
            (void)scene.PlayClip(0);
            (void)scene.PlayClip(2);
        },
        [](CallScene&, const MatchValues&) noexcept {}));
}

// 저장한 pose로 입력 하나를 여러 곳에서 읽는다.
TEST(AnimationGraphCallMatch_SharesTheInputThroughASavedPose) {
    CHECK(Matches(
        {.size = 6}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            const uint32 first = input - 6;
            (void)scene.Blend(first + 1, first + 2, values.alpha);
            (void)scene.UsePose(input - 1);
            (void)scene.Blend(first + 3, first + 4, values.alpha);
            (void)scene.UsePose(input - 1);
            (void)scene.PlayClip(0);
            (void)scene.SavePose(input);
        },
        &PlayOne));
}

// 부르는 노드의 두 입력이 바깥의 저장한 pose 하나를 읽는다.
TEST(AnimationGraphCallMatch_BothInputsReadOneSavedPose) {
    CHECK(Matches(
        {.size = 3, .inputs = 2}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input - 2, input + 1, values.alpha);
            (void)scene.Blend(input - 1, input, values.alpha);
            (void)scene.PlayClip(0);
        },
        [](CallScene& scene, const MatchValues&) noexcept {
            const uint32 save = scene.Next() + 2;
            (void)scene.UsePose(save);
            (void)scene.UsePose(save);
            (void)scene.SavePose(save + 1);
            (void)scene.PlayClip(1);
        }));
}

// 상태로 들어갈 때의 초기화가 바깥의 입력까지 간다.
TEST(AnimationGraphCallMatch_StatesReadTheInput) {
    for (const bool alwaysReset : {false, true}) {
        CHECK(Matches(
            {.size = 4}, &AddMatchClips,
            [&](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
                scene.ClearMachine();
                StateOptions state;
                state.alwaysReset = alwaysReset;
                TransitionOptions quick;
                quick.seconds = 0.25f;
                const uint32 base = scene.machine.State("Base", state);
                const uint32 act = scene.machine.State("Act", state);
                (void)scene.machine.Go(base, act, values.flag, quick);
                (void)scene.machine.Go(act, base, values.back, quick);
                const uint32 inputs[] = {input - 3, input - 2};
                (void)scene.machine.Add(base, inputs);
                (void)scene.UsePose(input - 1);
                (void)scene.PlayClip(0);
                (void)scene.SavePose(input);
            },
            &PlayOne));
    }
}

TEST(AnimationGraphCallMatch_SyncGroupsJoinAcrossGraphs) {
    PlayOptions synced;
    synced.syncMethod = AnimationSyncMethod::Group;
    synced.syncGroup = "Feet";
    CHECK(Matches(
        {.size = 2}, &AddMatchClips,
        [&](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input - 1, input, values.alpha);
            (void)scene.PlayClip(0, synced);
        },
        [&](CallScene& scene, const MatchValues&) noexcept { (void)scene.PlayClip(2, synced); }));
}

// --- 관성 ---

// 안쪽의 고르기가 부탁한 관성이다. 받을 노드가 없으면 컴포넌트로 간다.
TEST(AnimationGraphCallMatch_RequestsLeaveTheCalledGraph) {
    for (const bool inertialize : {false, true}) {
        CHECK(Matches(
            {.size = 2, .inertialize = inertialize}, &AddMatchClips,
            [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
                (void)AddBoolSwitchNode(scene, input - 1, input, values.flag, 0.5f, 0.25f);
                (void)scene.PlayClip(0);
            },
            &PlayOne));
    }
}

// 바깥 입력에서 온 요청을 안쪽의 관성 노드가 받는다.
TEST(AnimationGraphCallMatch_RequestsEnterTheCalledGraph) {
    CHECK(Matches(
        {.size = 3}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input - 2, input - 1, values.alpha);
            (void)AddInertializeNode(scene, input);
            (void)scene.PlayClip(0);
        },
        [](CallScene& scene, const MatchValues& values) noexcept {
            const uint32 next = scene.Next();
            (void)AddBoolSwitchNode(scene, next + 1, next + 2, values.flag, 0.5f, 0.25f);
            (void)scene.PlayClip(1);
            (void)scene.PlayClip(2);
        }));
}

// 입력 하나는 안쪽의 관성 노드가 받고, 다른 하나는 안쪽을 지나 바깥으로 올라간다. 요청 하나가 두
// 입력에 모두 닿는다.
TEST(AnimationGraphCallMatch_ARequestReachesBothInputs) {
    CHECK(Matches(
        {.size = 2, .inputs = 2, .inertialize = true}, &AddMatchClips,
        [](CallScene& scene, uint32 input, const MatchValues& values) noexcept {
            (void)scene.Blend(input - 1, input + 1, values.alpha);
            (void)AddInertializeNode(scene, input);
        },
        [](CallScene& scene, const MatchValues& values) noexcept {
            const uint32 save = scene.Next() + 2;
            (void)scene.UsePose(save);
            (void)scene.UsePose(save);
            (void)scene.SavePose(save + 1);
            (void)AddBoolSwitchNode(scene, save + 2, save + 3, values.flag, 0.5f, 0.25f);
            (void)scene.PlayClip(1);
            (void)scene.PlayClip(2);
        }));
}

} // namespace animation_graph_call_match_tests
