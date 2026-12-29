#include "RigModuleRunScene.h"
#include "RigModuleScene.h"
#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigConnectorCandidates.h>

// 커넥터를 이을 곳을 고르는 노드와 Connect 이벤트를 시험한다(Docs/Design/ControlRig 18.8, 18.9절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_candidate_node_tests_file {

namespace {

using Type = RigValueType;

constexpr RigElementKind Bone = RigElementKind::Bone;
constexpr RigElementKind Pivot = RigElementKind::Pivot;
constexpr RigElementKind Socket = RigElementKind::Socket;

constexpr StringView CandidateNodes[] = {"Rig.GetCandidates", "Rig.DiscardCandidates",
                                         "Rig.SetDefaultTargets"};

template <typename... Elements>
bool DefaultsAre(const RigConnectorCandidates& candidates, Elements... elements) noexcept {
    const uint32 list[] = {elements..., NoElement};
    const Span<const uint32> found = candidates.Defaults();
    bool isSame = found.Size() == sizeof...(elements);
    for (usize index = 0; isSame && index < found.Size(); ++index) {
        isSame = found[index] == list[index];
    }

    return isSame;
}

// arm_l의 커넥터 pole을 바탕의 본 둘과 arm_r의 둘에서 고른다.
struct CandidateScene : RigModuleScene {
    explicit CandidateScene(StringView key) noexcept
        : RigModuleScene(key, Type::Float, {}, RigEvent::Connect), candidates(allocator) {
        candidates.Begin(Text("pole"));
        for (const uint32 element : {root, hand, rightHand, rightFinger}) {
            CHECK(candidates.Add(element));
        }

        input.candidates = &candidates;
    }

    RigConnectorCandidates candidates;
};

} // namespace

} // namespace rig_candidate_node_tests_file

namespace rocks::rig_test {

Span<const StringView> CandidateNodeTests() noexcept {
    return rig_candidate_node_tests_file::CandidateNodes;
}

} // namespace rocks::rig_test

namespace rig_candidate_node_tests_file {

TEST(RigCandidates_KeepTheChosenOrder) {
    RigScene scene;
    test::NFailAllocator counting(scene.allocator);
    RigConnectorCandidates candidates(counting);
    candidates.Begin(scene.Text("pole"));
    for (const uint32 element : {2u, 5u, 6u, 9u}) {
        REQUIRE(candidates.Add(element));
    }

    CHECK(candidates.RemainingCount() == 4 && candidates.Connector() == scene.Text("pole"));
    CHECK(candidates.AddDefault(9) && candidates.AddDefault(2) && candidates.AddDefault(9));
    CHECK(DefaultsAre(candidates, 9u, 2u));
    for (const uint32 missing : {0u, 3u, 10u}) {
        CHECK(candidates.AddDefault(missing).Error() == ErrorCode::NotFound);
        CHECK(!candidates.Discard(missing, Name()));
    }

    // 기본 대상을 빼면 그것도 아니다.
    const Name reason = scene.Text("Too short");
    CHECK(candidates.Discard(9, reason) && !candidates.Discard(9, Name()));
    CHECK(DefaultsAre(candidates, 2u) && candidates.RemainingCount() == 3);
    CHECK(candidates.AddDefault(9).Error() == ErrorCode::NotFound);
    const Span<const RigConnectorCandidates::Candidate> all = candidates.All();
    REQUIRE(all.Size() == 4);
    CHECK(all[3].isDiscarded && !all[3].isDefault && all[3].message == reason);
    CHECK(all[0].isDefault && !all[0].isDiscarded && all[0].message.IsNone());

    // 더하지 못한 기본 대상은 표시도 남지 않는다.
    candidates.ClearDefaults();
    CHECK(candidates.Defaults().IsEmpty() && !candidates.All()[0].isDefault);
    RigConnectorCandidates starved(counting);
    starved.Begin(scene.Text("pole"));
    REQUIRE(starved.Add(1));
    counting.FailFromAttempt(1);
    CHECK(starved.AddDefault(1).Error() == ErrorCode::OutOfMemory);
    counting.DisableFailure();
    CHECK(!starved.All()[0].isDefault && starved.Defaults().IsEmpty() && starved.AddDefault(1));
    starved.Begin(scene.Text("tip"));
    CHECK(starved.All().IsEmpty() && starved.Defaults().IsEmpty() &&
          starved.RemainingCount() == 0 && starved.Connector() == scene.Text("tip"));
}

TEST(RigCandidateNodes_GiveWhatIsLeft) {
    CandidateScene scene("Rig.GetCandidates");
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    CHECK(scene.Output(0).Get<Name>() == scene.Text("pole"));
    CHECK(scene.Gives(1, scene.root, scene.hand, scene.rightHand, scene.rightFinger));
    // 다른 노드에 이어도 자기 모듈의 hand가 되지 않는다.
    CHECK(scene.Output(1).Values<RigElementRef>()[1].scope == RigHierarchy::NoModule);
    CHECK(scene.candidates.Discard(scene.hand, Name()));
    CHECK(scene.RunIn(scene.left).failureCount == 0 &&
          scene.Gives(1, scene.root, scene.rightHand, scene.rightFinger));
    for (const uint32 element : {scene.root, scene.rightHand, scene.rightFinger}) {
        CHECK(scene.candidates.Discard(element, Name()));
    }

    CHECK(scene.RunIn(scene.left).failureCount == 0 && scene.GivesNothing(1) &&
          scene.Output(0).Get<Name>() == scene.Text("pole"));
}

TEST(RigCandidateNodes_DiscardIgnoresTheRest) {
    CandidateScene scene("Rig.DiscardCandidates");
    scene.Input(1).Get<Name>() = scene.Text("Too short");
    // hand는 arm_l의 것이라 후보가 아니다. 없는 요소도 알리지 않는다.
    scene.WriteAll(0, scene.Written("hand"), scene.Written("none"), scene.Written("root"),
                   scene.Written("arm_r/finger_l"), scene.Written("root"));
    CHECK(scene.RunIn(scene.left).failureCount == 0);
    const auto isLeft = [&scene](uint32 index) noexcept {
        const RigConnectorCandidates::Candidate& item = scene.candidates.All()[index];
        CHECK(item.message == (item.isDiscarded ? scene.Text("Too short") : Name()));
        return !item.isDiscarded;
    };
    CHECK(!isLeft(0) && isLeft(1) && isLeft(2) && !isLeft(3));
    CHECK(scene.candidates.RemainingCount() == 2);
    // 커넥터가 이은 것으로도 뺀다.
    scene.WriteAll(0, scene.Written("grip", RigElementKind::Connector));
    CHECK(scene.RunIn(scene.left).failureCount == 0 && !isLeft(2));
}

// UE의 배열판은 마지막 하나만 남는다.
TEST(RigCandidateNodes_DefaultsAreAllKept) {
    CandidateScene scene("Rig.SetDefaultTargets");
    CHECK(scene.candidates.AddDefault(scene.root));
    scene.WriteAll(0, scene.Found(scene.rightFinger), scene.Found(scene.hand));
    CHECK(scene.RunIn(scene.left).failureCount == 0 &&
          DefaultsAre(scene.candidates, scene.rightFinger, scene.hand));
    // 후보가 아닌 것은 알리고 나머지는 고른다.
    scene.AimAll(0, scene.leftHand, scene.rightHand);
    CHECK(IsFailure(scene.RunIn(scene.left), RigNodeError::InvalidValue,
                    scene.hierarchy.Key(scene.leftHand)) &&
          DefaultsAre(scene.candidates, scene.rightHand));
    CHECK(scene.candidates.Discard(scene.rightHand, Name()));
    scene.AimAll(0, scene.rightHand);
    CHECK(scene.RunIn(scene.left).firstFailure.error == RigNodeError::InvalidValue);
    scene.WriteAll(0, scene.Written("none"));
    CHECK(IsFailure(scene.RunIn(scene.left), RigNodeError::MissingElement,
                    {Bone, scene.Text("none")}));
    // 비우면 고르지 않은 것이다.
    CHECK(scene.candidates.AddDefault(scene.root));
    CHECK(scene.Input(0).Resize(0));
    CHECK(scene.RunIn(scene.left).failureCount == 0 && DefaultsAre(scene.candidates));
}

TEST(RigCandidateNodes_OnlyRunInTheConnectEvent) {
    for (const StringView key : CandidateNodes) {
        CandidateScene scene(key);
        scene.input.candidates = nullptr;
        CHECK(IsFailure(scene.RunIn(scene.left), RigNodeError::NotAllowed, RigElementKey()));
    }
}

// 커넥터를 읽기 바로 앞까지만 만든다.
TEST(RigModuleRuns_ConstructUntilStopsBeforeTheModule) {
    enum : int32 {
        Making,
        MadeAll,
        Choosing
    };
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 step) noexcept {
        owner.Note(static_cast<int32>(context.Module()) + 1);
        if (step == Choosing) {
            CHECK(context.Candidates() != nullptr && context.Event() == RigEvent::Connect &&
                  !context.IsConstructing() && context.DeltaSeconds() == 0.0);
            return;
        }

        CHECK(context.Candidates() == nullptr);
        StringBuilder<64> name(owner.allocator);
        CHECK(name.TryAppendFormat("{}{}", step == Making ? "made" : "late", context.Module()));
        CHECK(context.Builder()->AddSocket(owner.Text(name.View()), NoElement, At(0.0, 0.0, 0.0)));
    };
    scene.On(RigEvent::Construction, Making);
    scene.On(RigEvent::PostConstruction, MadeAll);
    scene.On(RigEvent::Connect, Choosing);
    for (const StringView name : {"a", "b", "c"}) {
        (void)scene.AddModule(name, "root");
    }

    scene.Start();
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 123123);
    CHECK(scene.rig.SetControlValue(scene.Text("b/foot"), RigControlType::Float,
                                    RigControlValue::FromFloat(6.0)));
    const auto has = [&scene](StringView name) noexcept {
        return scene.Find(Socket, name) != NoElement;
    };
    CHECK(scene.rig.ConstructUntil(1, RigEvent::Construction, scene.Input()).isComplete);
    CHECK(scene.TakeCalls() == 1 && has("made0") && !has("made1") && !has("late0"));
    CHECK(scene.Find(Pivot, "a/hip") != NoElement && scene.Find(Pivot, "b/hip") == NoElement);
    CHECK(scene.rig.ConstructionSerial() == 0 && scene.rig.IsConstructionRequested());

    // 후보는 바깥에서 넣은 그대로 노드에 온다. 여러 번 불러도 된다.
    RigConnectorCandidates candidates(scene.allocator);
    candidates.Begin(scene.Text("aim"));
    CHECK(scene.rig.Connect(candidates, scene.Input()).isComplete && scene.TakeCalls() == 2);
    CHECK(scene.rig.Connect(candidates, scene.Input()).isComplete && scene.TakeCalls() == 2);

    // 만든 뒤에 잇는 커넥터는 모든 모듈이 만든 것과 앞 모듈이 나중에 만든 것을 본다.
    CHECK(scene.rig.ConstructUntil(1, RigEvent::PostConstruction, scene.Input()).isComplete);
    CHECK(scene.TakeCalls() == 1231 && has("made2") && has("late0") && !has("late1"));
    CHECK(scene.rig.Connect(candidates, scene.Input()).isComplete && scene.TakeCalls() == 2);
    CHECK(scene.rig.ConstructUntil(0, RigEvent::Construction, scene.Input()).isComplete);
    CHECK(scene.TakeCalls() == 0 && scene.rig.Hierarchy().ElementCount() == 1);

    // 다음 이벤트는 처음부터 만든다. 지킨 컨트롤도 돌아온다.
    CHECK(scene.Run().isComplete && scene.TakeCalls() == 123123 && has("late2"));
    CHECK(scene.rig.ConstructionSerial() != 0 &&
          scene.rig.Hierarchy()
                  .ControlValue(scene.Find(RigElementKind::Control, "b/foot"))
                  .AsFloat() == 6.0);
}

// Connect도 다른 이벤트처럼 받는 변수를 먼저 받고 이은 커넥터를 읽는다.
TEST(RigModuleRuns_ConnectSeesTheOtherConnections) {
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene& owner, RigExecutionContext& context, int32 late) noexcept {
        const RigElementRef base{RigElementKey{RigElementKind::Connector, owner.Text("base")}};
        const uint32 found = context.TryFindElement(base);
        REQUIRE(found != NoElement);
        CHECK((context.Hierarchy().Key(found) == RigElementKey{Bone, owner.Text("root")}));
        owner.Note(static_cast<int32>(owner.SpeedOf(1)));
        CHECK(context.Connections()->IsWaiting(owner.Text("late")) == (owner.mode == late));
    };
    scene.On(RigEvent::Connect, 1);
    const uint32 a = scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    scene.Receive(b, RigModuleRunScene::Speed, a, RigModuleRunScene::Speed);
    scene.Receive(a, RigModuleRunScene::Speed, RigHierarchy::NoModule);
    scene.Connect(b, "late", "root", Bone, true);
    scene.Start();
    scene.Pace() = 7.0;
    RigConnectorCandidates candidates(scene.allocator);
    scene.mode = 1;
    REQUIRE(scene.rig.ConstructUntil(b, RigEvent::Construction, scene.Input()).isComplete);
    CHECK(scene.rig.Connect(candidates, scene.Input()).isComplete && scene.TakeCalls() == 7);
    scene.mode = 0;
    REQUIRE(scene.rig.ConstructUntil(b, RigEvent::PostConstruction, scene.Input()).isComplete);
    CHECK(scene.rig.Connect(candidates, scene.Input()).isComplete && scene.TakeCalls() == 7);
}

TEST(RigModuleRuns_ConnectReportsItsOwnFailures) {
    RigLogCapture logs;
    logs.Find(0, "module \"b\"");
    logs.Find(1, "module \"a\"");
    logs.Find(2, "event Connect stopped at the instruction limit");
    RigModuleRunScene scene;
    scene.action = [](RigModuleRunScene&, RigExecutionContext& context, int32) noexcept {
        context.Fail(RigNodeError::InvalidValue);
        (void)context.Spend(50);
    };
    scene.On(RigEvent::Construction, 0);
    scene.On(RigEvent::Connect, 1);
    (void)scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "root");
    scene.Start();
    RigConnectorCandidates candidates(scene.allocator);
    REQUIRE(scene.rig.ConstructUntil(b, RigEvent::Construction, scene.Input()).isComplete);
    const RigExecuteResult ran = scene.rig.Connect(candidates, scene.Input());
    CHECK(ran.isComplete && ran.failureCount == 1 && ran.firstFailure.module == b);
    CHECK(logs.Count(0) == 1 && logs.Count(1) == 0);
    // 이 이벤트가 없는 모듈은 그대로 둔다.
    RigExecuteInput few = scene.Input();
    few.maxInstructions = 10;
    CHECK(!scene.rig.Connect(candidates, few).isComplete && logs.Count(2) == 0);
    scene.rig.LogNewFailures();
    CHECK(logs.Count(2) == 1);
    // 만들기가 한도에 걸리면 이을 곳을 찾지 못한다.
    CHECK(!scene.rig.ConstructUntil(b, RigEvent::Construction, few).isComplete);
}

TEST(RigModuleRuns_ConstructUntilSurvivesAllocationFailures) {
    RigModuleRunScene scene;
    scene.On(RigEvent::Connect, 0);
    (void)scene.AddModule("a", "root");
    const uint32 b = scene.AddModule("b", "a/hip", Pivot);
    scene.Start();
    bool isDone = false;
    for (uint32 attempt = 1; !isDone && attempt < 1000; ++attempt) {
        scene.counting.FailOnAttempt(attempt);
        const RigExecuteResult built =
            scene.rig.ConstructUntil(b, RigEvent::Construction, scene.Input());
        scene.counting.DisableFailure();
        isDone = built.isComplete;
        CHECK(built.isComplete != built.isOutOfMemory);
    }

    CHECK(isDone);
    CHECK(scene.Run().isComplete && scene.Find(Pivot, "b/hip") != NoElement);
}

} // namespace rig_candidate_node_tests_file
