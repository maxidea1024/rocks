#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigElementFilter.h>
#include <ControlRig/RigPoseItem.h>

// 여러 요소의 자세를 담고 섞고 되돌리는 노드를 시험한다(Docs/Design/ControlRig 9.10절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_pose_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView PoseNodes[] = {
    "Rig.GetPose",       "Rig.SetPose",      "Rig.MakePoseItem",
    "Rig.BreakPoseItem", "Rig.FindPoseItem", "Rig.BlendPoses",
    "Rig.ComparePoses",  "Rig.MakePose",     "Rig.BreakPose",
};

constexpr int32 LocalSpace = static_cast<int32>(RigSpace::Local);
constexpr int32 GlobalSpace = static_cast<int32>(RigSpace::Global);

enum GetPin : uint32 {
    GetAll,
    GetItems,
    GetKind,
    GetInitial
};

enum SetPin : uint32 {
    SetPose,
    SetAll,
    SetItems,
    SetKind,
    SetSpace,
    SetWeight,
    SetChildren
};

enum ComparePin : uint32 {
    CompareA,
    CompareB,
    CompareAll,
    CompareItems,
    CompareKind,
    CompareSpace,
    ComparePosition,
    CompareRotation,
    CompareScale,
    CompareCurve
};

// 자식을 부모보다 먼저 만든다. 번호의 차례와 부모의 차례가 다르다.
struct PoseScene : RigNodeProbe {
    explicit PoseScene(StringView key) noexcept : RigNodeProbe(key, Type::Float) {
        CHECK(builder.SetParent(tip, root, RigParentChange::KeepLocal));
        CHECK(builder.AddCurve(Text("smile")) && builder.AddCurve(Text("blink")));
        smile = hierarchy.Find({RigElementKind::Curve, Text("smile")});
        blink = hierarchy.Find({RigElementKind::Curve, Text("blink")});
    }

    Span<const RigPoseItem> Pose(uint32 pin = 0) noexcept {
        return Output(pin).AsArray().Values<RigPoseItem>();
    }

    // Pose 입력을 items로 한다.
    template <typename... Items>
    void Give(uint32 pin, const Items&... items) noexcept {
        const RigPoseItem list[] = {items..., RigPoseItem()};
        CHECK(Input(pin).Resize(sizeof...(items)));
        for (uint32 index = 0; index < sizeof...(items); ++index) {
            Input(pin).Values<RigPoseItem>()[index] = list[index];
        }
    }

    // 두 공간이 같은 자세다. 부모가 없는 요소에 쓴다.
    RigPoseItem Item(uint32 element, const Transform3d& place = Transform3d::Identity(),
                     const Rotator<double>& angles = Rotator<double>()) const noexcept {
        RigPoseItem item;
        item.element = RefTo(element);
        item.local = place;
        item.global = place;
        item.angles = angles;
        return item;
    }

    RigPoseItem Curve(uint32 element, double value) const noexcept {
        RigPoseItem item = Item(element);
        item.curveValue = value;
        item.hasCurveValue = true;
        return item;
    }

    // pose의 요소가 차례로 elements인지다.
    template <typename... Elements>
    bool Holds(Elements... elements) noexcept {
        const uint32 list[] = {elements..., NoElement};
        const Span<const RigPoseItem> found = Pose();
        bool isSame = found.Size() == sizeof...(elements);
        for (uint32 index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index].element.key == hierarchy.Key(list[index]);
        }

        return isSame;
    }

    // Holds이고, 다시 찾지 않도록 자리도 담았는지다.
    template <typename... Elements>
    bool Stores(Elements... elements) noexcept {
        const uint32 list[] = {elements..., NoElement};
        bool isSame = Holds(elements...);
        for (uint32 index = 0; isSame && index < sizeof...(elements); ++index) {
            isSame = Pose()[index].element.lastFound == list[index];
        }

        return isSame;
    }

    // Compare Poses가 차례로 elements를 냈는지다.
    template <typename... Elements>
    bool Differs(Elements... elements) noexcept {
        const uint32 list[] = {elements..., NoElement};
        const Span<const RigElementRef> found = Output(1).AsArray().Values<RigElementRef>();
        bool isSame = found.Size() == sizeof...(elements) &&
                      Output(0).Get<bool>() == (sizeof...(elements) == 0);
        for (uint32 index = 0; isSame && index < found.Size(); ++index) {
            isSame = found[index].key == hierarchy.Key(list[index]) &&
                     found[index].lastFound == list[index];
        }

        return isSame;
    }

    double Yaw(uint32 control) const noexcept {
        return hierarchy.ControlValue(control).AsRotator(3).yaw;
    }

    void Turn(uint32 control, double yaw) noexcept {
        CHECK(hierarchy.SetControlValue(
            control, RigControlValue::FromTransform(Vec3d::Zero(), Rotator<double>(0.0, yaw, 0.0),
                                                    Vec3d::One())));
    }

    uint32 tip = Bone("tip", NoElement, At(5.0, 0.0, 0.0));
    uint32 root = Bone("root", NoElement, Turned(0.0, 90.0, 0.0, 10.0));
    uint32 pivot = Pivot("pivot", tip, At(0.0, 0.0, 7.0));
    uint32 wheel = Control("wheel", root, RigControlType::Transform, At(3.0, 0.0, 0.0));
    uint32 slider = Control("slider", NoElement, RigControlType::Float);
    uint32 smile = NoElement;
    uint32 blink = NoElement;
};

} // namespace

} // namespace rig_pose_node_tests_file

namespace rocks::rig_test {

Span<const StringView> PoseNodeTests() noexcept {
    return rig_pose_node_tests_file::PoseNodes;
}

} // namespace rocks::rig_test

namespace rig_pose_node_tests_file {

TEST(RigPoseNodes_GetStoresParentsFirst) {
    PoseScene scene("Rig.GetPose");
    RigHierarchy& rig = scene.hierarchy;
    scene.Turn(scene.wheel, 370.0);
    CHECK(rig.SetCurveValue(scene.blink, 0.25));
    CHECK(scene.Run().failureCount == 0);
    // tip을 root보다 먼저 만들었다. 커브는 맨 뒤다.
    CHECK(scene.Stores(scene.root, scene.tip, scene.pivot, scene.wheel, scene.slider, scene.smile,
                       scene.blink));
    REQUIRE(scene.Pose().Size() == 7);
    for (const RigPoseItem& item : scene.Pose()) {
        const uint32 element = item.element.lastFound;
        if (HasRigTransform(item.element.key.kind)) {
            CHECK(NearTransform(item.local, scene.Local(element), 1.0e-12) &&
                  NearTransform(item.global, scene.Global(element), 1.0e-12));
        } else {
            CHECK(IsIdentity(item.local) && IsIdentity(item.global));
        }

        CHECK(item.angles.yaw == (element == scene.wheel ? 370.0 : 0.0));
        CHECK(item.hasCurveValue == (element == scene.blink) &&
              item.curveValue == (element == scene.blink ? 0.25 : 0.0));
    }

    // Initial의 local도 컨트롤의 오프셋을 섞지 않고, 커브는 값이 없다.
    scene.Input(GetInitial).Get<bool>() = true;
    CHECK(scene.Run().failureCount == 0);
    REQUIRE(scene.Pose().Size() == 7);
    CHECK(IsIdentity(scene.Pose()[3].local) && scene.Pose()[3].angles.yaw == 0.0 &&
          NearTransform(scene.Pose()[3].global,
                        rig.Transform(scene.wheel, RigSpace::Global, RigPoseKind::Initial)));
    CHECK(!scene.Pose()[6].hasCurveValue);
}

TEST(RigPoseNodes_GetStoresTheChosenItems) {
    PoseScene scene("Rig.GetPose");
    // 켜져 있으면 Items를 보지 않는다.
    scene.AimAll(GetItems, scene.pivot);
    CHECK(scene.Run().failureCount == 0 && scene.Pose().Size() == 7);
    scene.Input(GetAll).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0 && scene.Stores(scene.pivot));
    // 두 번 주어도 한 번만 담는다. 커브는 준 차례다.
    scene.AimAll(GetItems, scene.blink, scene.wheel, scene.tip, scene.wheel, scene.root,
                 scene.smile);
    CHECK(scene.Run().failureCount == 0 &&
          scene.Stores(scene.root, scene.tip, scene.wheel, scene.blink, scene.smile));
    scene.Input(GetKind).Get<int32>() = static_cast<int32>(RigElementFilter::Bone);
    CHECK(scene.Run().failureCount == 0 && scene.Stores(scene.root, scene.tip));
    scene.Input(GetAll).Get<bool>() = true;
    scene.Input(GetKind).Get<int32>() = static_cast<int32>(RigElementFilter::Curve);
    CHECK(scene.Run().failureCount == 0 && scene.Stores(scene.smile, scene.blink));

    scene.Input(GetAll).Get<bool>() = false;
    scene.Input(GetKind).Get<int32>() = static_cast<int32>(RigElementFilter::All);
    scene.AimAll(GetItems, NoElement, scene.tip);
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));
    CHECK(scene.Stores(scene.tip));
    // 찾은 것이 없어 비어 있으면 모두가 아니라 없음이다.
    CHECK(scene.Input(GetItems).Resize(0));
    CHECK(scene.Run().failureCount == 0 && scene.Stores());

    // 넘친 것은 담지 않는다.
    Transform3d large = Transform3d::Identity();
    large.scale = Vec3d::Splat(1.0e200);
    const uint32 parent = scene.Bone("large", NoElement, large);
    const uint32 lost = scene.Bone("lost", parent, large);
    scene.AimAll(GetItems, lost, scene.tip, parent);
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(lost)));
    CHECK(scene.Stores(scene.tip, parent));
}

// 담아 둔 자세를 어느 차례로 주어도 그대로 돌아온다.
TEST(RigPoseNodes_SetRestoresWhatGetStored) {
    RandomStream random(20261228);
    for (uint32 round = 0; round < 40; ++round) {
        PoseScene get("Rig.GetPose");
        PoseScene set("Rig.SetPose");
        const double yaw = 400.0 * random.NextDouble01() + 300.0;
        for (const uint32 element : {get.tip, get.root, get.pivot}) {
            CHECK(get.hierarchy.SetTransform(element, RandomTransform(random), RigSpace::Local));
        }

        get.Turn(get.wheel, yaw);
        CHECK(get.hierarchy.SetControlValue(get.slider, RigControlValue::FromFloat(2.5)) &&
              get.hierarchy.SetCurveValue(get.smile, 0.75) &&
              set.hierarchy.SetCurveValue(set.blink, 3.0));
        CHECK(get.Run().failureCount == 0);
        const Span<const RigPoseItem> stored = get.Pose();
        REQUIRE(stored.Size() == 7);
        CHECK(set.Input(SetPose).Resize(7));
        const uint32 shift = random.NextUInt32Below(7);
        for (uint32 index = 0; index < 7; ++index) {
            // 두 계층의 이름 풀이 다르므로 이름은 set의 것을 쓴다.
            RigPoseItem item = stored[(index * 3 + shift) % 7];
            item.element = set.RefTo(item.element.lastFound);
            set.Input(SetPose).Values<RigPoseItem>()[index] = item;
        }

        for (const uint32 element : {set.tip, set.root, set.pivot, set.wheel}) {
            CHECK(set.hierarchy.SetTransform(element, RandomTransform(random), RigSpace::Local));
        }

        set.Input(SetSpace).Get<int32>() = round % 2 == 0 ? GlobalSpace : LocalSpace;
        set.Input(SetChildren).Get<bool>() = round % 4 < 2;
        CHECK(set.Run().failureCount == 0);
        for (const uint32 element : {get.tip, get.root, get.pivot, get.wheel, get.slider}) {
            CHECK(NearTransform(set.Global(element), get.Global(element), 1.0e-6));
        }

        CHECK(math::Abs(set.Yaw(set.wheel) - yaw) < 1.0e-6);
        CHECK(set.hierarchy.CurveValue(set.smile) == 0.75 &&
              !set.hierarchy.HasCurveValue(set.blink));
    }
}

TEST(RigPoseNodes_SetChoosesItems) {
    PoseScene scene("Rig.SetPose");
    const Transform3d before = scene.Global(scene.root);
    const RigPoseItem slider = scene.Curve(scene.smile, 0.5);
    scene.Give(SetPose, scene.Item(scene.root, At(1.0, 0.0, 0.0)), slider,
               scene.Item(scene.wheel, At(9.0, 0.0, 0.0)));
    scene.Input(SetAll).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0 && NearTransform(scene.Global(scene.root), before) &&
          !scene.hierarchy.HasCurveValue(scene.smile));
    scene.AimAll(SetItems, scene.smile, scene.tip);
    CHECK(scene.Run().failureCount == 0 && NearTransform(scene.Global(scene.root), before) &&
          scene.hierarchy.CurveValue(scene.smile) == 0.5);
    scene.AimAll(SetItems, scene.root, NoElement);
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));
    CHECK(NearTransform(scene.Global(scene.root), At(1.0, 0.0, 0.0)));
    CHECK(!NearTransform(scene.Global(scene.wheel), At(9.0, 0.0, 0.0)));
    // pose가 비어도 없는 요소를 알린다.
    scene.Give(SetPose);
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));
    scene.Give(SetPose, scene.Item(scene.wheel, At(9.0, 0.0, 0.0)));

    scene.Input(SetAll).Get<bool>() = true;
    scene.Input(SetKind).Get<int32>() = static_cast<int32>(RigElementFilter::Control);
    CHECK(scene.Run().failureCount == 0 &&
          NearTransform(scene.Global(scene.wheel), At(9.0, 0.0, 0.0)));
}

TEST(RigPoseNodes_SetBlendsWithTheWeight) {
    PoseScene scene("Rig.SetPose");
    RigHierarchy& rig = scene.hierarchy;
    CHECK(rig.SetTransform(scene.root, At(10.0, 0.0, 0.0), RigSpace::Global) &&
          rig.SetTransform(scene.tip, At(20.0, 0.0, 0.0), RigSpace::Global) &&
          rig.SetCurveValue(scene.smile, 1.0) && rig.SetCurveValue(scene.blink, 1.0));
    scene.Turn(scene.wheel, 350.0);
    RigPoseItem wheel = scene.Item(scene.wheel, Turned(0.0, 370.0, 0.0), {0.0, 370.0, 0.0});
    // 목표는 쓰기 전의 자리에서 정한다. 자식이 부모를 따라간 뒤에 섞으면 30이 아니다.
    scene.Give(SetPose, scene.Item(scene.tip, At(40.0, 0.0, 0.0)),
               scene.Item(scene.root, At(0.0, 0.0, 0.0)), scene.Curve(scene.smile, 3.0),
               scene.Item(scene.blink));
    scene.Input(SetWeight).Get<double>() = 0.5;
    CHECK(scene.Run().failureCount == 0);
    CHECK(NearTransform(scene.Global(scene.root), At(5.0, 0.0, 0.0)) &&
          NearTransform(scene.Global(scene.tip), At(30.0, 0.0, 0.0)));
    // 값이 없는 커브는 가중이 1일 때만 지운다.
    CHECK(rig.CurveValue(scene.smile) == 2.0 && rig.HasCurveValue(scene.blink));

    scene.Give(SetPose, wheel);
    scene.Input(SetSpace).Get<int32>() = LocalSpace;
    CHECK(scene.Run().failureCount == 0 && math::Abs(scene.Yaw(scene.wheel) - 360.0) < 1.0e-6);

    // 0이면 아무것도 하지 않고, 1을 넘으면 1이다.
    scene.Input(SetWeight).Get<double>() = 0.0;
    CHECK(scene.Run().failureCount == 0 && math::Abs(scene.Yaw(scene.wheel) - 360.0) < 1.0e-6);
    scene.Give(SetPose, wheel, scene.Item(scene.blink));
    scene.Input(SetWeight).Get<double>() = 2.0;
    CHECK(scene.Run().failureCount == 0 && math::Abs(scene.Yaw(scene.wheel) - 370.0) < 1.0e-6 &&
          !rig.HasCurveValue(scene.blink));
    scene.Input(SetWeight).Get<double>() = NotNumber;
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()));
}

TEST(RigPoseNodes_SetReportsBadItems) {
    PoseScene scene("Rig.SetPose");
    const RigPoseItem good = scene.Item(scene.root, At(1.0, 0.0, 0.0));
    const Transform3d before = scene.Global(scene.tip);
    RigPoseItem bad = scene.Item(scene.tip, At(1.0, 0.0, 0.0));
    bad.angles.roll = NotNumber;
    scene.Give(SetPose, bad, good);
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(scene.tip)));
    CHECK(NearTransform(scene.Global(scene.root), At(1.0, 0.0, 0.0)));
    bad = scene.Item(scene.tip, At(NotNumber, 0.0, 0.0));
    scene.Give(SetPose, bad);
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(scene.tip)));
    // 쓰지 않는 공간의 값은 보지 않는다.
    bad.global = before;
    scene.Give(SetPose, bad);
    CHECK(scene.Run().failureCount == 0);
    scene.Give(SetPose, scene.Curve(scene.smile, NotNumber));
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(scene.smile)));
    // 빈 자세 항목은 없는 요소다.
    scene.Give(SetPose, RigPoseItem(), scene.Item(scene.root, At(2.0, 0.0, 0.0)));
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, RigElementKey()));
    CHECK(NearTransform(scene.Global(scene.root), At(2.0, 0.0, 0.0)));
    // 같은 요소가 여럿이면 뒤의 것이다.
    scene.Give(SetPose, scene.Item(scene.root, At(3.0, 0.0, 0.0)), scene.Curve(scene.smile, 1.0),
               scene.Item(scene.root, At(4.0, 0.0, 0.0)), scene.Curve(scene.smile, 2.0));
    CHECK(scene.Run().failureCount == 0 &&
          NearTransform(scene.Global(scene.root), At(4.0, 0.0, 0.0)) &&
          scene.hierarchy.CurveValue(scene.smile) == 2.0);
    // 뒤의 것이 틀렸으면 그것만 건너뛴다.
    scene.Give(SetPose, scene.Item(scene.root, At(5.0, 0.0, 0.0)),
               scene.Item(scene.root, At(NotNumber, 0.0, 0.0)));
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(scene.root)) &&
          NearTransform(scene.Global(scene.root), At(5.0, 0.0, 0.0)));
}

// 채널은 부모가 어디에 있든 담은 값이 돌아온다. 고른 공간과 상관없다.
TEST(RigPoseNodes_ChannelsKeepTheirValue) {
    for (const int32 space : {GlobalSpace, LocalSpace}) {
        PoseScene get("Rig.GetPose");
        PoseScene set("Rig.SetPose");
        RigControlSettings settings;
        settings.type = RigControlType::Float;
        settings.role = RigControlRole::Channel;
        uint32 open = NoElement;
        for (PoseScene* const scene : {&get, &set}) {
            auto added = scene->builder.AddControl(scene->Text("open"), scene->wheel, settings);
            REQUIRE(added);
            open = added.Value();
            CHECK(scene->hierarchy.SetControlValue(open, RigControlValue::FromFloat(5.0)));
        }

        get.Turn(get.wheel, 90.0);
        CHECK(get.Run().failureCount == 0);
        const auto give = [&]() noexcept {
            CHECK(set.Input(SetPose).Resize(static_cast<uint32>(get.Pose().Size())));
            const Span<RigPoseItem> items = set.Input(SetPose).Values<RigPoseItem>();
            for (usize index = 0; index < items.Size(); ++index) {
                items[index] = get.Pose()[index];
                RigElementKey& key = items[index].element.key;
                key = set.hierarchy.Key(get.hierarchy.Find(key));
            }
        };
        const auto value = [&]() noexcept { return set.hierarchy.ControlValue(open).AsFloat(); };
        give();
        set.Input(SetSpace).Get<int32>() = space;
        set.Input(SetWeight).Get<double>() = 0.5;
        // 부모가 도는 도중에도 5다.
        CHECK(set.Run().failureCount == 0 && math::Abs(value() - 5.0) < 1.0e-12);
        CHECK(math::Abs(set.Yaw(set.wheel) - 45.0) < 1.0e-6);

        // 채널만 고르면 부모가 움직였어도 담은 값이다.
        CHECK(set.hierarchy.SetTransform(set.wheel, At(100.0, 0.0, 0.0), RigSpace::Local) &&
              set.hierarchy.SetControlValue(open, RigControlValue::FromFloat(1.0)));
        set.Input(SetAll).Get<bool>() = false;
        set.AimAll(SetItems, open);
        CHECK(set.Run().failureCount == 0 && math::Abs(value() - 3.0) < 1.0e-12);
        set.Input(SetWeight).Get<double>() = 1.0;
        CHECK(set.Run().failureCount == 0 && value() == 5.0);
    }
}

// 자리가 그대로여도 각도는 돌아온다.
TEST(RigPoseNodes_ControlAnglesFollowTheGivenOnes) {
    PoseScene scene("Rig.SetPose");
    RigHierarchy& rig = scene.hierarchy;
    scene.Turn(scene.wheel, 10.0);
    const Transform3d place = scene.Global(scene.wheel);
    const Rotator<double> twice(0.0, 725.0, 0.0);
    CHECK(rig.SetControlTransform(scene.wheel, place, RigSpace::Global, twice));
    CHECK(math::Abs(scene.Yaw(scene.wheel) - 730.0) < 1.0e-6 &&
          NearTransform(scene.Global(scene.wheel), place));
    CHECK(rig.SetControlTransform(scene.wheel, scene.Local(scene.wheel), RigSpace::Local,
                                  Rotator<double>()));
    CHECK(math::Abs(scene.Yaw(scene.wheel) - 10.0) < 1.0e-6);
    CHECK(!rig.SetControlTransform(scene.wheel, place, RigSpace::Global, {0.0, NotNumber, 0.0}) &&
          !rig.SetControlTransform(scene.wheel, At(NotNumber, 0.0, 0.0), RigSpace::Global, twice));
    CHECK(math::Abs(scene.Yaw(scene.wheel) - 10.0) < 1.0e-6);

    // 각도가 없는 컨트롤에는 뜻이 없다.
    CHECK(rig.SetControlTransform(scene.slider, At(4.0, 0.0, 0.0), RigSpace::Local, twice) &&
          rig.ControlValue(scene.slider).numbers[0] == 4.0);
}

TEST(RigPoseNodes_MakeAndBreak) {
    PoseScene make("Rig.MakePoseItem");
    CHECK(make.Run().failureCount == 0);
    const RigPoseItem& made = make.Output(0).Get<RigPoseItem>();
    CHECK(made.element.key.name.IsNone() && IsIdentity(made.local) && IsIdentity(made.global));
    make.Aim(0, make.tip);
    make.Input(1).Get<Transform3d>() = At(1.0, 0.0, 0.0);
    make.Input(2).Get<Transform3d>() = At(2.0, 0.0, 0.0);
    make.Input(3).Get<Rotator<double>>() = Rotator<double>(1.0, 400.0, 3.0);
    make.Input(4).Get<double>() = 0.5;
    CHECK(make.Run().failureCount == 0);
    CHECK(made.element.key == make.hierarchy.Key(make.tip) && made.local.translation.x == 1.0 &&
          made.global.translation.x == 2.0 && made.angles == Rotator<double>(1.0, 400.0, 3.0));
    // 값이 있다고 하지 않으면 커브의 값은 없다.
    CHECK(!made.hasCurveValue && made.curveValue == 0.0);
    make.Input(5).Get<bool>() = true;
    CHECK(make.Run().failureCount == 0 && made.hasCurveValue && made.curveValue == 0.5);

    PoseScene split("Rig.BreakPoseItem");
    split.Input(0).Get<RigPoseItem>() = made;
    CHECK(split.Run().failureCount == 0);
    CHECK(split.Output(0).Get<RigElementRef>() == made.element &&
          split.Output(1).Get<Transform3d>().translation.x == 1.0 &&
          split.Output(2).Get<Transform3d>().translation.x == 2.0 &&
          split.Output(3).Get<Rotator<double>>() == made.angles &&
          split.Output(4).Get<double>() == 0.5 && split.Output(5).Get<bool>());

    // 쓸 수 없는 값이면 빈 항목이다.
    make.Input(4).Get<double>() = NotNumber;
    CHECK(IsFailure(make.Run(), RigNodeError::NotFinite, make.hierarchy.Key(make.tip)) &&
          made.element.key.name.IsNone());
    make.Input(4).Get<double>() = 0.0;
    make.Input(2).Get<Transform3d>().rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(IsFailure(make.Run(), RigNodeError::NotFinite, make.hierarchy.Key(make.tip)));
}

// 배열로 묶고 나눈다. 짧은 배열의 모자란 값은 기본값이고, 쓸 수 없는 항목은 빠진다.
TEST(RigPoseNodes_PoseOfArrays) {
    PoseScene make("Rig.MakePose");
    CHECK(make.Run().failureCount == 0 && make.Pose().IsEmpty());
    make.AimAll(0, make.tip, make.smile, make.root, make.blink);
    CHECK(make.Input(1).Resize(3) && make.Input(2).Resize(1) && make.Input(3).Resize(2));
    make.Input(1).Values<Transform3d>()[0] = At(1.0, 0.0, 0.0);
    // 커브의 자리에 놓은 변환은 쓰지 않는다.
    make.Input(1).Values<Transform3d>()[1].translation.x = NotNumber;
    make.Input(1).Values<Transform3d>()[2] = At(3.0, 0.0, 0.0);
    make.Input(2).Values<Transform3d>()[0] = At(4.0, 0.0, 0.0);
    make.Input(3).Values<double>()[0] = NotNumber;
    make.Input(3).Values<double>()[1] = 0.5;
    CHECK(make.Run().failureCount == 0 && make.Holds(make.tip, make.smile, make.root, make.blink));
    const Span<const RigPoseItem> pose = make.Pose();
    REQUIRE(pose.Size() == 4);
    CHECK(pose[0].local.translation.x == 1.0 && pose[0].global.translation.x == 4.0 &&
          !pose[0].hasCurveValue);
    CHECK(pose[1].hasCurveValue && pose[1].curveValue == 0.5 && IsIdentity(pose[1].local));
    CHECK(pose[2].local.translation.x == 3.0 && IsIdentity(pose[2].global));
    CHECK(!pose[3].hasCurveValue && pose[3].curveValue == 0.0);

    PoseScene split("Rig.BreakPose");
    CHECK(split.Run().failureCount == 0 && split.Output(0).AsArray().Count() == 0);
    split.Give(0, pose[0], pose[1], pose[2], pose[3]);
    CHECK(split.Run().failureCount == 0);
    for (uint32 pin = 0; pin < 4; ++pin) {
        CHECK(split.Output(pin).AsArray().Count() == 4);
    }

    CHECK(split.Output(0).AsArray().Values<RigElementRef>()[2] == pose[2].element &&
          split.Output(1).AsArray().Values<Transform3d>()[2].translation.x == 3.0 &&
          split.Output(2).AsArray().Values<Transform3d>()[0].translation.x == 4.0 &&
          split.Output(3).AsArray().Values<double>()[1] == 0.5);
    split.Input(1).Get<int32>() = static_cast<int32>(RigElementFilter::Curve);
    CHECK(split.Run().failureCount == 0 && split.Output(3).AsArray().Count() == 2 &&
          split.Output(0).AsArray().Values<RigElementRef>()[0] == pose[1].element);

    make.Input(1).Values<Transform3d>()[0].translation.x = NotNumber;
    make.Input(3).Values<double>()[1] = NotNumber;
    // 같은 까닭의 실패는 노드마다 하나로 센다.
    CHECK(make.Run().failureCount == 1 && make.Holds(make.root, make.blink));
}

TEST(RigPoseNodes_FindTakesTheLast) {
    PoseScene scene("Rig.FindPoseItem");
    scene.Aim(1, scene.root);
    CHECK(scene.Run().failureCount == 0 && scene.Output(1).Get<int32>() == -1 &&
          !scene.Output(2).Get<bool>());
    scene.Give(0, scene.Item(scene.root, At(1.0, 0.0, 0.0)),
               scene.Item(scene.root, At(2.0, 0.0, 0.0)), scene.Item(scene.tip));
    CHECK(scene.Run().failureCount == 0 && scene.Output(1).Get<int32>() == 1 &&
          scene.Output(2).Get<bool>() &&
          scene.Output(0).Get<RigPoseItem>().local.translation.x == 2.0);
    scene.Aim(1, scene.wheel);
    CHECK(scene.Run().failureCount == 0 && scene.Output(1).Get<int32>() == -1 &&
          scene.Output(0).Get<RigPoseItem>().element.key.name.IsNone());
    // 빈 이름은 없는 요소다. 빈 항목이 있어도 찾지 못한다.
    scene.Give(0, scene.Item(scene.root), RigPoseItem());
    scene.Input(1).Get<RigElementRef>() = RigElementRef();
    CHECK(scene.Run().failureCount == 0 && !scene.Output(2).Get<bool>());
}

TEST(RigPoseNodes_BlendMixesTheItemsOfA) {
    PoseScene scene("Rig.BlendPoses");
    const uint32 root = scene.root;
    RigPoseItem from = scene.Item(root, At(2.0, 0.0, 0.0), {0.0, 350.0, 0.0});
    RigPoseItem to = scene.Item(root, At(4.0, 0.0, 0.0), {0.0, 370.0, 0.0});
    from.global = Turned(0.0, 0.0, 0.0, 10.0);
    to.global = Turned(0.0, 90.0, 0.0, 30.0);
    scene.Give(0, scene.Item(scene.tip, At(7.0, 0.0, 0.0)), from, scene.Curve(scene.smile, 1.0),
               scene.Item(scene.blink));
    // B에만 있는 것은 나오지 않는다. 같은 요소가 여럿이면 뒤의 것이다.
    scene.Give(1, scene.Item(root, At(100.0, 0.0, 0.0)), scene.Item(scene.pivot),
               scene.Item(scene.smile), scene.Curve(scene.blink, 4.0), to);
    CHECK(scene.Run().failureCount == 0);
    REQUIRE(scene.Pose().Size() == 4);
    CHECK(scene.Pose()[0].local.translation.x == 7.0);
    const RigPoseItem& mixed = scene.Pose()[1];
    CHECK(NearTransform(mixed.local, At(3.0, 0.0, 0.0)) &&
          NearTransform(mixed.global, Turned(0.0, 45.0, 0.0, 20.0)) && mixed.angles.yaw == 360.0);
    CHECK(scene.Pose()[2].hasCurveValue && scene.Pose()[2].curveValue == 0.5);
    CHECK(scene.Pose()[3].hasCurveValue && scene.Pose()[3].curveValue == 2.0);

    // 끝에서는 A와 B 그대로다.
    scene.Input(2).Get<double>() = -1.0;
    CHECK(scene.Run().failureCount == 0 && scene.Pose()[1].local.translation.x == 2.0 &&
          scene.Pose()[2].curveValue == 1.0 && !scene.Pose()[3].hasCurveValue);
    scene.Input(2).Get<double>() = 1.0;
    CHECK(scene.Run().failureCount == 0 && scene.Pose()[1].local.translation.x == 4.0 &&
          !scene.Pose()[2].hasCurveValue && scene.Pose()[3].curveValue == 4.0 &&
          scene.Pose()[0].local.translation.x == 7.0);

    // 섞지 못한 항목은 A의 것이다.
    to.local.translation.x = NotNumber;
    scene.Give(1, to);
    scene.Input(2).Get<double>() = 0.5;
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, scene.hierarchy.Key(root)));
    CHECK(scene.Pose()[1].local.translation.x == 2.0 &&
          scene.Pose()[1].global.translation.x == 10.0);
    scene.Input(2).Get<double>() = NotNumber;
    CHECK(IsFailure(scene.Run(), RigNodeError::NotFinite, RigElementKey()) &&
          scene.Pose().IsEmpty());
}

TEST(RigPoseNodes_CompareUsesEachThreshold) {
    PoseScene scene("Rig.ComparePoses");
    const RigPoseItem from = scene.Item(scene.root);
    RigPoseItem to = scene.Item(scene.root, Turned(0.0, 0.0, 2.0, 0.1));
    to.local.scale = Vec3d(1.0, 1.5, 1.0);
    scene.Give(CompareA, from, scene.Curve(scene.smile, 1.0));
    scene.Give(CompareB, to, scene.Curve(scene.smile, 1.25));
    // 처음 값은 자리만 견준다. 차이가 문턱과 같으면 달라진 것이다.
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.root));
    scene.Input(ComparePosition).Get<double>() = 0.11;
    CHECK(scene.Run().failureCount == 0 && scene.Differs());

    scene.Input(ComparePosition).Get<double>() = 0.0;
    scene.Input(CompareRotation).Get<double>() = 1.9;
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.root));
    scene.Input(CompareRotation).Get<double>() = -2.1;
    CHECK(scene.Run().failureCount == 0 && scene.Differs());

    scene.Input(CompareScale).Get<double>() = 0.5;
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.root));
    scene.Input(CompareScale).Get<double>() = 0.6;
    CHECK(scene.Run().failureCount == 0 && scene.Differs());

    scene.Input(CompareCurve).Get<double>() = 0.25;
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.smile));
    scene.Input(CompareCurve).Get<double>() = 0.3;
    CHECK(scene.Run().failureCount == 0 && scene.Differs());

    // 값이 없는 커브는 0이다.
    scene.Give(CompareA, from, scene.Item(scene.smile));
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.smile));

    for (const uint32 pin : {ComparePosition, CompareRotation, CompareScale, CompareCurve}) {
        PoseScene broken("Rig.ComparePoses");
        broken.Input(pin).Get<double>() = NotNumber;
        CHECK(IsFailure(broken.Run(), RigNodeError::NotFinite, RigElementKey()));
    }
}

// 179°와 -179°는 2°만 다르다. UE는 오일러 각을 빼서 358°로 본다.
TEST(RigPoseNodes_CompareTakesTheShortTurn) {
    PoseScene scene("Rig.ComparePoses");
    scene.Give(CompareA, scene.Item(scene.root, Turned(0.0, 179.0, 0.0, 0.0)));
    scene.Give(CompareB, scene.Item(scene.root, Turned(0.0, -179.0, 0.0, 0.0)));
    scene.Input(CompareRotation).Get<double>() = 3.0;
    CHECK(scene.Run().failureCount == 0 && scene.Differs());
    scene.Input(CompareRotation).Get<double>() = 1.0;
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.root));
}

TEST(RigPoseNodes_CompareUsesTheSpace) {
    PoseScene scene("Rig.ComparePoses");
    RigPoseItem to = scene.Item(scene.root);
    to.global.translation.x = 5.0;
    RigPoseItem channel = scene.Item(scene.slider);
    channel.global.translation.x = 5.0;
    scene.Give(CompareA, scene.Item(scene.root), scene.Item(scene.slider));
    scene.Give(CompareB, to, channel);
    CHECK(scene.Run().failureCount == 0 && scene.Differs());
    scene.Input(CompareSpace).Get<int32>() = GlobalSpace;
    CHECK(scene.Run().failureCount == 0 &&
          (scene.hierarchy.IsChannel(scene.slider) ? scene.Differs(scene.root)
                                                   : scene.Differs(scene.root, scene.slider)));
}

TEST(RigPoseNodes_CompareFindsMissingItems) {
    PoseScene scene("Rig.ComparePoses");
    CHECK(scene.Run().failureCount == 0 && scene.Differs());

    // A의 차례 뒤에 B에만 있는 것이 온다. 같은 요소가 여럿이면 뒤의 것이 이긴다.
    scene.Give(CompareA, scene.Item(scene.pivot), scene.Item(scene.tip, At(9.0, 0.0, 0.0)),
               scene.Item(scene.tip), scene.Item(scene.root), RigPoseItem());
    scene.Give(CompareB, scene.Item(scene.smile), scene.Item(scene.root, At(9.0, 0.0, 0.0)),
               scene.Item(scene.wheel), scene.Item(scene.tip), scene.Item(scene.root));
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.pivot, scene.smile, scene.wheel));
    scene.Input(CompareKind).Get<int32>() = static_cast<int32>(RigElementFilter::Control);
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.wheel));

    // 한쪽이 비었으면 다른 쪽의 모두다.
    scene.Input(CompareKind).Get<int32>() = static_cast<int32>(RigElementFilter::All);
    scene.Give(CompareB);
    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.pivot, scene.tip, scene.root));
}

TEST(RigPoseNodes_CompareChoosesItems) {
    PoseScene scene("Rig.ComparePoses");
    scene.Give(CompareA, scene.Item(scene.root), scene.Item(scene.tip), scene.Item(scene.wheel));
    scene.Give(CompareB, scene.Item(scene.root, At(1.0, 0.0, 0.0)),
               scene.Item(scene.tip, At(1.0, 0.0, 0.0)), scene.Item(scene.wheel));
    scene.Input(CompareAll).Get<bool>() = false;
    CHECK(scene.Run().failureCount == 0 && scene.Differs());
    // 두 pose에 모두 없는 것도 달라진 것이다(UE와 같다). 고른 차례이고 한 번씩만 낸다.
    CHECK(scene.Input(CompareItems).Resize(5));
    const Span<RigElementRef> items = scene.Input(CompareItems).Values<RigElementRef>();
    const uint32 wanted[] = {scene.pivot, scene.tip, scene.wheel, scene.tip, scene.root};
    for (uint32 index = 0; index < 5; ++index) {
        items[index] = scene.RefTo(wanted[index]);
    }

    CHECK(scene.Run().failureCount == 0 && scene.Differs(scene.pivot, scene.tip, scene.root));
    // rig에 없는 것은 알리고 뺀다.
    items[0].key = {RigElementKind::Bone, scene.Text("nowhere")};
    items[0].lastFound = NoElement;
    CHECK(IsFailure(scene.Run(), RigNodeError::MissingElement, items[0].key));
    CHECK(scene.Differs(scene.tip, scene.root));
}

// 긴 pose를 반복 안에서 다루는 rig가 편집기를 멈추지 않는다.
TEST(RigPoseNodes_SpendInstructions) {
    for (const StringView key :
         {"Rig.SetPose", "Rig.BlendPoses", "Rig.FindPoseItem", "Rig.ComparePoses"}) {
        PoseScene scene(key);
        CHECK(scene.Input(0).Resize(1000));
        if (key == "Rig.FindPoseItem") {
            scene.Aim(1, scene.root);
        }

        scene.input.maxInstructions = 500;
        CHECK(!scene.Run().isComplete);
        scene.input.maxInstructions = 100000;
        CHECK(scene.Run().isComplete);
    }

    PoseScene get("Rig.GetPose");
    for (uint32 index = 0; index < 300; ++index) {
        (void)get.Bone(get.Numbered("extra", index), get.root, At(1.0, 0.0, 0.0));
    }

    get.input.maxInstructions = 1000;
    CHECK(!get.Run().isComplete);
    get.input.maxInstructions = 100000;
    CHECK(get.Run().isComplete && get.Pose().Size() == 307);
}

} // namespace rig_pose_node_tests_file
