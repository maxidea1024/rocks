#include "RigNodeCase.h"
#include "RigSpatialRandom.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Text/StringBuilder.h>

// 긴 사슬과 갈라지는 사슬을 목표로 끄는 노드를 시험한다(Docs/Design/ControlRig 13.7절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_chain_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView ChainNodes[] = {"Rig.FABRIK", "Rig.CCDIK", "Rig.MultiFABRIK"};

enum FabrikPin : uint32 {
    Items,
    Target,
    Precision,
    MaxIterations,
    SetEnd,
    Weight,
    MoveChildren
};

enum CcdPin : uint32 {
    StartFromTail = SetEnd,
    StepLimit,
    TurnLimits,
    LimitItems,
    CcdSetEnd,
    CcdWeight,
    CcdMoveChildren
};

enum BranchPin : uint32 {
    Root,
    Ends,
    Targets,
    BranchPrecision,
    BranchIterations,
    BranchWeight
};

// 두 노드가 함께 가진 핀의 번호다.
uint32 SetEndPin(StringView key) noexcept {
    if (key == "Rig.FABRIK") {
        return SetEnd;
    }

    return CcdSetEnd;
}

uint32 WeightPin(StringView key) noexcept {
    if (key == "Rig.FABRIK") {
        return Weight;
    }

    return CcdWeight;
}

constexpr uint32 LinkCount = 6;

struct ChainScene : RigNodeProbe {
    // 마디의 길이가 10인 굽은 꼬리다.
    explicit ChainScene(StringView key = "Rig.FABRIK", bool isStraight = false) noexcept
        : RigNodeProbe(key, Type::Float) {
        constexpr StringView Names[] = {"a", "b", "c", "d", "e", "f"};
        body = Bone("body", NoElement, Turned(10.0, 20.0, 30.0, 5.0));
        for (uint32 link = 0; link < LinkCount; ++link) {
            const double turn = isStraight || link == 0 ? 0.0 : link % 2 == 0 ? 25.0 : 40.0;
            links[link] =
                Bone(Names[link], link == 0 ? body : links[link - 1], Turned(turn, 5.0, 0.0, 10.0));
        }

        first = Global(links[0]);
    }

    void AimChain() noexcept {
        AimAll(Items, links[0], links[1], links[2], links[3], links[4], links[5]);
    }

    Transform3d& Goal() noexcept {
        return Input(Target).Get<Transform3d>();
    }

    Vec3d Place(uint32 link) noexcept {
        return Global(links[link]).translation;
    }

    // 첫 요소는 제자리이고, count개까지의 마디는 길이가 10이며, 본의 +X가 다음 요소를 본다.
    bool HoldsTogether(uint32 count = LinkCount) noexcept {
        bool isRight = GapOf(Place(0), first.translation) < 1.0e-9;
        for (uint32 link = 1; link < count; ++link) {
            const Transform3d above = Global(links[link - 1]);
            isRight = isRight && GapOf(above.translation + above.rotation.RotateVector(offset),
                                       Place(link)) < 1.0e-7;
        }

        return isRight;
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    Vec3d offset = Vec3d(10.0, 0.0, 0.0);
    Transform3d first;
    uint32 body = 0;
    uint32 links[LinkCount] = {};
};

// 몸통 둘 위에서 팔 둘이 갈라진다.
struct BranchScene : RigNodeProbe {
    BranchScene() noexcept : RigNodeProbe("Rig.MultiFABRIK", Type::Float) {
        root = Bone("root", NoElement, Turned(0.0, 15.0, 0.0, 0.0));
        spine = Bone("spine", root, At(0.0, 0.0, 10.0));
        chest = Bone("chest", spine, At(2.0, 0.0, 10.0));
        const auto arm = [this](StringView upper, StringView lower, StringView hand,
                                double side) noexcept {
            const uint32 above = Bone(upper, chest, At(0.0, side * 8.0, 6.0));
            return Bone(hand, Bone(lower, above, At(3.0, side * 10.0, 0.0)),
                        At(-3.0, side * 10.0, 0.0));
        };
        left = arm("upperL", "lowerL", "handL", 1.0);
        right = arm("upperR", "lowerR", "handR", -1.0);
        Aim(Root, root);
    }

    void Reach(Span<const uint32> ends, Span<const Vec3d> places) noexcept {
        const RigValueSlot items = Input(Ends);
        const RigValueSlot targets = Input(Targets);
        CHECK(items.Resize(static_cast<uint32>(ends.Size())));
        CHECK(targets.Resize(static_cast<uint32>(places.Size())));
        for (usize index = 0; index < ends.Size(); ++index) {
            items.Values<RigElementRef>()[index] = RefTo(ends[index]);
        }

        for (usize index = 0; index < places.Size(); ++index) {
            targets.Values<Vec3d>()[index] = places[index];
        }
    }

    Vec3d Place(uint32 element) noexcept {
        return Global(element).translation;
    }

    void MustRun() noexcept {
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
    }

    uint32 root = 0;
    uint32 spine = 0;
    uint32 chest = 0;
    uint32 left = 0;
    uint32 right = 0;
};

} // namespace

} // namespace rig_chain_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ChainNodeTests() noexcept {
    return rig_chain_node_tests_file::ChainNodes;
}

} // namespace rocks::rig_test

namespace rig_chain_node_tests_file {

// 두 노드 모두 끝을 목표에 가져가고, 뿌리는 제자리이며, 본은 이어진 마디를 그대로 따라 돈다.
TEST(RigChainNodes_ReachTheTarget) {
    for (const StringView key : {StringView("Rig.FABRIK"), StringView("Rig.CCDIK")}) {
        const uint32 setEnd = SetEndPin(key);
        for (uint32 seed = 1; seed <= 100; ++seed) {
            SpatialRandom random(seed);
            ChainScene scene(key);
            scene.AimChain();
            scene.Input(MaxIterations).Get<int32>() = 200;
            scene.Input(Precision).Get<double>() = 0.01;
            scene.Input(setEnd).Get<bool>() = false;
            const Quatd tail = scene.Global(scene.links[5]).rotation;
            const Vec3d way = random.Vector().NormalizedOr(Vec3d::Up());
            scene.Goal() =
                Transform3d(random.Rotation(), scene.Place(0) + way * 32.0, Vec3d(2.0, 2.0, 2.0));
            const Transform3d goal = scene.Goal();
            scene.MustRun();
            CHECK(Distance(scene.Place(5), goal.translation) <= 0.011);
            CHECK(scene.HoldsTogether());
            CHECK(GapOf(scene.Global(scene.links[5]).rotation, tail) < 1.0e-9);

            // 끝을 놓으면 목표의 변환을 그대로 갖는다. 닿지 않아도 그렇다.
            scene.Input(setEnd).Get<bool>() = true;
            scene.Goal().translation = scene.Place(0) + way * 500.0;
            scene.MustRun();
            CHECK(GapOf(scene.Global(scene.links[5]), scene.Goal()) < 1.0e-8);
            CHECK(scene.HoldsTogether(LinkCount - 1));
        }
    }
}

// 가중이 1보다 작아도 마디가 짧아지지 않는다.
TEST(RigChainNodes_BlendKeepsTheLengths) {
    for (const StringView key : {StringView("Rig.FABRIK"), StringView("Rig.CCDIK")}) {
        for (const double weight : {1.0e-6, 0.3, 0.7}) {
            ChainScene scene(key);
            scene.AimChain();
            scene.Input(SetEndPin(key)).Get<bool>() = false;
            scene.Input(WeightPin(key)).Get<double>() = weight;
            const Vec3d before = scene.Place(5);
            scene.Goal().translation = scene.Place(0) + Vec3d(-20.0, 10.0, 5.0);
            scene.MustRun();
            CHECK(scene.HoldsTogether());
            const double moved = Distance(before, scene.Place(5));
            CHECK(moved > 0.0 && (weight > 1.0e-3 || moved < 1.0e-3));
        }
    }
}

TEST(RigChainNodes_BendAStraightChain) {
    for (const StringView key : {StringView("Rig.FABRIK"), StringView("Rig.CCDIK")}) {
        ChainScene scene(key, true);
        for (uint32 link = 0; link < LinkCount; ++link) {
            CHECK(scene.hierarchy.SetTransform(scene.links[link], At(10.0, 0.0, 0.0),
                                               RigSpace::Local));
        }

        scene.first = scene.Global(scene.links[0]);
        scene.AimChain();
        scene.Input(MaxIterations).Get<int32>() = 200;
        scene.Input(SetEndPin(key)).Get<bool>() = false;
        const Vec3d goal = Lerp(scene.Place(0), scene.Place(5), 0.7);
        scene.Goal().translation = goal;
        scene.MustRun();
        CHECK(Distance(scene.Place(5), goal) <= 1.0);
        CHECK(scene.HoldsTogether());
    }
}

// 한도가 있는 관절은 그만큼만 돈다. 0이면 부모를 따라만 간다.
TEST(RigChainNodes_CcdKeepsTheTurnLimits) {
    ChainScene scene("Rig.CCDIK");
    scene.AimChain();
    const RigValueSlot limits = scene.Input(TurnLimits);
    CHECK(limits.Resize(LinkCount));
    const double degrees[LinkCount] = {15.0, 0.0, 20.0, -5.0, 180.0, 0.0};
    Quatd before[LinkCount];
    for (uint32 link = 0; link < LinkCount; ++link) {
        limits.Values<double>()[link] = degrees[link];
        before[link] = scene.Local(scene.links[link]).rotation;
    }

    scene.Input(CcdSetEnd).Get<bool>() = false;
    scene.Goal().translation = scene.Place(0) + Vec3d(-30.0, 0.0, 0.0);
    scene.MustRun();
    for (uint32 link = 0; link + 1 < LinkCount; ++link) {
        const double turned =
            AngularDistance(before[link], scene.Local(scene.links[link]).rotation) * 180.0 / Pi;
        CHECK(turned <= math::Max(degrees[link], 0.0) + 1.0e-6);
        // 등 뒤의 목표라 돌 수 있는 첫 마디는 한계까지 돈다.
        CHECK(link != 0 || turned > 1.0);
    }

    CHECK(scene.HoldsTogether());
}

// 요소를 골라 적은 한도는 관절마다 적은 한도와 같다. 적지 않은 관절의 한도는 Step Limit이다.
TEST(RigChainNodes_CcdLimitsTheListedItems) {
    Transform3d results[2][LinkCount];
    for (uint32 way = 0; way < 2; ++way) {
        ChainScene scene("Rig.CCDIK");
        scene.AimChain();
        scene.Input(StepLimit).Get<double>() = 12.0;
        const RigValueSlot limits = scene.Input(TurnLimits);
        if (way == 0) {
            const double degrees[LinkCount] = {12.0, 5.0, 12.0, 40.0, 12.0, 12.0};
            CHECK(limits.Resize(LinkCount));
            for (uint32 link = 0; link < LinkCount; ++link) {
                limits.Values<double>()[link] = degrees[link];
            }
        } else {
            // 사슬에 없는 요소는 무시하고, 두 번 적은 요소는 뒤의 것이다.
            const double degrees[] = {40.0, 90.0, 3.0, 5.0};
            CHECK(limits.Resize(4));
            for (uint32 item = 0; item < 4; ++item) {
                limits.Values<double>()[item] = degrees[item];
            }

            scene.AimAll(LimitItems, scene.links[3], scene.body, scene.links[1], scene.links[1]);
        }

        scene.Goal().translation = scene.Place(0) + Vec3d(-30.0, 5.0, 0.0);
        scene.MustRun();
        for (uint32 link = 0; link < LinkCount; ++link) {
            results[way][link] = scene.Global(scene.links[link]);
        }
    }

    for (uint32 link = 0; link < LinkCount; ++link) {
        CHECK(results[0][link].translation == results[1][link].translation);
        CHECK(results[0][link].rotation == results[1][link].rotation);
    }
}

TEST(RigChainNodes_RejectBadInput) {
    struct BadChain {
        StringView key;
        void (*spoil)(ChainScene&) noexcept;
        RigNodeError error;
    };
    const BadChain cases[] = {
        {"Rig.FABRIK", [](ChainScene& scene) noexcept { scene.AimAll(Items); }, Invalid},
        {"Rig.FABRIK", [](ChainScene& scene) noexcept { scene.AimAll(Items, scene.links[0]); },
         Invalid},
        {"Rig.FABRIK",
         [](ChainScene& scene) noexcept {
             scene.AimAll(Items, scene.links[0], uint32{NoElement}, scene.links[2]);
         },
         RigNodeError::MissingElement},
        {"Rig.FABRIK",
         [](ChainScene& scene) noexcept {
             scene.AimAll(Items, scene.links[0], scene.links[2], scene.links[1]);
         },
         Invalid},
        {"Rig.FABRIK", [](ChainScene& scene) noexcept { scene.Goal().translation.y = NotNumber; },
         NotFinite},
        {"Rig.FABRIK",
         [](ChainScene& scene) noexcept { scene.Input(Precision).Get<double>() = NotNumber; },
         NotFinite},
        {"Rig.CCDIK", [](ChainScene& scene) noexcept { CHECK(scene.Input(TurnLimits).Resize(3)); },
         Invalid},
        {"Rig.CCDIK", [](ChainScene& scene) noexcept { scene.AimAll(LimitItems, scene.links[0]); },
         Invalid},
        {"Rig.CCDIK",
         [](ChainScene& scene) noexcept {
             CHECK(scene.Input(TurnLimits).Resize(LinkCount));
             scene.AimAll(LimitItems, scene.links[0]);
         },
         Invalid},
        {"Rig.CCDIK",
         [](ChainScene& scene) noexcept {
             CHECK(scene.Input(TurnLimits).Resize(LinkCount));
             scene.Input(TurnLimits).Values<double>()[3] = NotNumber;
         },
         NotFinite},
        {"Rig.CCDIK",
         [](ChainScene& scene) noexcept { scene.Input(StepLimit).Get<double>() = NotNumber; },
         NotFinite},
    };
    for (const BadChain& bad : cases) {
        ChainScene scene(bad.key);
        scene.AimChain();
        scene.Goal().translation = Vec3d(1.0, 2.0, 3.0);
        bad.spoil(scene);
        const Vec3d before = scene.Place(5);
        const RigExecuteResult result = scene.Run();
        CHECK(result.failureCount == 1 && result.firstFailure.error == bad.error);
        CHECK(scene.Place(5) == before);
    }
}

// 되풀이하는 수도 명령으로 센다. 한도를 넘으면 실행을 멈추고 아무것도 쓰지 않는다.
TEST(RigChainNodes_CountTheIterations) {
    for (const StringView key : {StringView("Rig.FABRIK"), StringView("Rig.CCDIK")}) {
        ChainScene scene(key);
        scene.AimChain();
        scene.Goal().translation = Vec3d(1.0, 2.0, 3.0);
        scene.Input(MaxIterations).Get<int32>() = Highest;
        const Vec3d before = scene.Place(5);
        CHECK(!scene.Run().isComplete);
        CHECK(scene.Place(5) == before);
    }
}

// 두 손이 함께 목표에 닿고, 자식이 하나인 본은 그것을 그대로 따른다.
TEST(RigChainNodes_BranchesReachEveryTarget) {
    for (uint32 seed = 1; seed <= 100; ++seed) {
        SpatialRandom random(seed);
        BranchScene scene;
        const Vec3d root = scene.Place(scene.root);
        const uint32 ends[] = {scene.left, scene.right};
        // 본을 조금씩 돌린 자세의 손이다. 그래서 두 손이 함께 닿을 수 있다.
        BranchScene posed;
        for (uint32 bone = posed.spine; bone < posed.hierarchy.ElementCount(); ++bone) {
            Transform3d local = posed.Local(bone);
            local.rotation =
                Quatd::FromUnitAxisAngle(random.Vector(1.0).NormalizedOr(Vec3d::Up()), 0.4);
            CHECK(posed.hierarchy.SetTransform(bone, local, RigSpace::Local));
        }

        const Vec3d places[] = {posed.Place(posed.left), posed.Place(posed.right)};
        scene.Reach(ends, places);
        scene.Input(BranchIterations).Get<int32>() = 300;
        scene.Input(BranchPrecision).Get<double>() = 0.01;
        scene.MustRun();
        CHECK(Distance(scene.Place(scene.left), places[0]) <= 0.02);
        CHECK(Distance(scene.Place(scene.right), places[1]) <= 0.02);
        CHECK(GapOf(scene.Place(scene.root), root) < 1.0e-9);
        // 뿌리와 척추는 자식이 하나다. 마디의 local 자리가 그대로다.
        CHECK(GapOf(scene.Local(scene.spine).translation, Vec3d(0.0, 0.0, 10.0)) < 1.0e-8);
        CHECK(GapOf(scene.Local(scene.chest).translation, Vec3d(2.0, 0.0, 10.0)) < 1.0e-8);
        CHECK(GapOf(scene.Local(scene.left).translation, Vec3d(-3.0, 10.0, 0.0)) < 1.0e-8);
        CHECK(GapOf(scene.Local(scene.right).translation, Vec3d(-3.0, -10.0, 0.0)) < 1.0e-8);
    }
}

// 두 어깨의 목표를 함께 돌리면 가슴도 그만큼 돈다. 갈라지는 본은 자식 모두에 맞춘다.
TEST(RigChainNodes_BranchesTurnTheChest) {
    BranchScene scene;
    const uint32 ends[] = {scene.hierarchy.FirstParent(scene.hierarchy.FirstParent(scene.left)),
                           scene.hierarchy.FirstParent(scene.hierarchy.FirstParent(scene.right))};
    const Quatd turn = Quatd::FromUnitAxisAngle(Vec3d::Up(), 0.5);
    const Vec3d places[] = {turn.RotateVector(scene.Place(ends[0])),
                            turn.RotateVector(scene.Place(ends[1]))};
    const Quatd before = scene.Global(scene.chest).rotation;
    scene.Reach(ends, places);
    scene.Input(BranchIterations).Get<int32>() = 300;
    scene.Input(BranchPrecision).Get<double>() = 0.01;
    scene.MustRun();
    const double turned = AngularDistance(before, scene.Global(scene.chest).rotation);
    CHECK(turned > 0.4 && turned < 0.6);
}

TEST(RigChainNodes_BranchesSkipBadEnds) {
    BranchScene scene;
    const uint32 outside = scene.Bone("outside", NoElement, At(1.0, 0.0, 0.0));
    const Vec3d wanted = scene.Place(scene.left) + Vec3d(3.0, -2.0, 0.0);
    scene.Input(BranchIterations).Get<int32>() = 300;
    scene.Input(BranchPrecision).Get<double>() = 0.01;
    struct BadEnd {
        uint32 end;
        Vec3d place;
        RigNodeError error;
    };
    const BadEnd cases[] = {
        {NoElement, Vec3d(), RigNodeError::MissingElement},
        {outside, Vec3d(), Invalid},
        {scene.root, Vec3d(), Invalid},
        {scene.left, Vec3d(), Invalid},
        {scene.right, Vec3d(NotNumber, 0.0, 0.0), NotFinite},
    };
    for (const BadEnd& bad : cases) {
        const uint32 ends[] = {scene.left, bad.end};
        const Vec3d places[] = {wanted, bad.place};
        scene.Reach(ends, places);
        const RigExecuteResult result = scene.Run();
        CHECK(result.failureCount == 1 && result.firstFailure.error == bad.error);
        // 나머지는 푼다.
        CHECK(Distance(scene.Place(scene.left), wanted) <= 0.02);
    }

    // 수가 다르면 아무것도 쓰지 않는다. 둘 다 비면 할 일이 없다.
    const uint32 ends[] = {scene.left};
    scene.Reach(ends, {});
    const Vec3d before = scene.Place(scene.left);
    CHECK(scene.Run().firstFailure.error == Invalid);
    CHECK(scene.Place(scene.left) == before);
    scene.Reach({}, {});
    scene.MustRun();
}

// 가중이 1보다 작아도 갈래마다 길이를 지킨다.
TEST(RigChainNodes_BranchBlendKeepsTheLengths) {
    for (const double weight : {1.0e-6, 0.5}) {
        BranchScene scene;
        const uint32 ends[] = {scene.left, scene.right};
        const Vec3d places[] = {scene.Place(scene.left) + Vec3d(8.0, -10.0, 4.0),
                                scene.Place(scene.right) + Vec3d(-8.0, 5.0, -4.0)};
        const Vec3d before = scene.Place(scene.left);
        scene.Reach(ends, places);
        scene.Input(BranchWeight).Get<double>() = weight;
        scene.MustRun();
        CHECK(GapOf(scene.Local(scene.chest).translation, Vec3d(2.0, 0.0, 10.0)) < 1.0e-8);
        CHECK(GapOf(scene.Local(scene.left).translation, Vec3d(-3.0, 10.0, 0.0)) < 1.0e-8);
        const double moved = Distance(before, scene.Place(scene.left));
        CHECK(moved > 0.0 && (weight > 1.0e-3 || moved < 1.0e-3));
    }
}

} // namespace rig_chain_node_tests_file
