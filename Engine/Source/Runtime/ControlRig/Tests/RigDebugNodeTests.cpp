#include "RigNodeCase.h"

#include <Base/InitializerList.h>
#include <ControlRig/RigDebugOutput.h>
#include <ControlRig/RigPoseItem.h>
#include <Core/Text/String.h>
#include <Platform/PlatformMath.h>

// 화면에 그리고 적는 노드를 시험한다(Docs/Design/ControlRig 9.11절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_debug_node_tests_file {

namespace {

using Type = RigValueType;

constexpr StringView DebugNodeKeys[] = {
    "Rig.Debug.DrawPoint",     "Rig.Debug.DrawPoints",    "Rig.Debug.DrawLine",
    "Rig.Debug.DrawLineStrip", "Rig.Debug.DrawSpline",    "Rig.Debug.DrawAxes",
    "Rig.Debug.DrawBox",       "Rig.Debug.DrawRectangle", "Rig.Debug.DrawSphere",
    "Rig.Debug.DrawArc",       "Rig.Debug.DrawHierarchy", "Rig.Debug.Print",
};

// 노드가 그린 것을 모두 모은다.
struct Recorder final : RigDebugOutput {
    // 점 둘씩 선 하나다. 점이면 끝이 시작과 같다.
    struct Mark {
        Vec3d from;
        Vec3d to;
        LinearColor color;
        double width = 0.0;
    };

    struct Line {
        explicit Line(Allocator& allocator) noexcept : text(allocator) {
        }

        String text;
        uint32 node = 0;
        uint32 iteration = 0;
    };

    explicit Recorder(Allocator& allocator) noexcept
        : lines(allocator), points(allocator), texts(allocator), memory(allocator) {
    }

    void DrawLines(Span<const Vec3d> given, const LinearColor& color,
                   double thickness) noexcept override {
        CHECK(!given.IsEmpty() && given.Size() % 2 == 0);
        ++batchCount;
        for (usize index = 0; index + 1 < given.Size(); index += 2) {
            CHECK(lines.TryPushBack(Mark{given[index], given[index + 1], color, thickness}));
        }
    }

    void DrawPoints(Span<const Vec3d> given, const LinearColor& color,
                    double size) noexcept override {
        CHECK(!given.IsEmpty());
        ++batchCount;
        for (const Vec3d& point : given) {
            CHECK(points.TryPushBack(Mark{point, point, color, size}));
        }
    }

    void Print(uint32, uint32 node, uint32 iteration, StringView text) noexcept override {
        Line line(memory);
        CHECK(line.text.TryAssign(text));
        line.node = node;
        line.iteration = iteration;
        CHECK(texts.TryPushBack(Move(line)));
    }

    bool IsEmpty() const noexcept {
        return lines.IsEmpty() && points.IsEmpty() && texts.IsEmpty() && batchCount == 0;
    }

    void Clear() noexcept {
        lines.Clear();
        points.Clear();
        texts.Clear();
        batchCount = 0;
    }

    // from에서 to로 가는 선이 하나 있는지다. 방향은 보지 않는다.
    bool HasLine(const Vec3d& from, const Vec3d& to) const noexcept {
        uint32 count = 0;
        for (const Mark& line : lines) {
            count += (IsNear(line.from, from) && IsNear(line.to, to)) ||
                             (IsNear(line.from, to) && IsNear(line.to, from))
                         ? 1
                         : 0;
        }

        return count == 1;
    }

    static bool IsNear(const Vec3d& left, const Vec3d& right) noexcept {
        return (left - right).GetAbs().MaxComponent() < 1.0e-9;
    }

    Array<Mark> lines;
    Array<Mark> points;
    Array<Line> texts;
    Allocator& memory;
    uint32 batchCount = 0;
};

// 노드 하나와 그리는 곳이다. 계층에는 (10, 0, 0)에서 90도 돈 본 하나가 있다.
struct DebugProbe : RigNodeProbe {
    explicit DebugProbe(StringView key, RigValueType any = Type::Float) noexcept
        : RigNodeProbe(key, any), recorder(allocator) {
        bone = Bone("bone", NoElement, Turned(0.0, 90.0, 0.0, 10.0));
        input.debug = &recorder;
    }

    uint32 Enabled() const noexcept {
        return static_cast<uint32>(inputs.Size()) - 1;
    }

    uint32 Space() const noexcept {
        return Enabled() - 1;
    }

    // 두께나 크기다.
    uint32 Width() const noexcept {
        return Enabled() - 2;
    }

    uint32 DrawColor() const noexcept {
        return Enabled() - 3;
    }

    void Give(uint32 pin, Span<const Vec3d> positions) noexcept {
        const RigValueSlot slot = Input(pin);
        CHECK(slot.Resize(static_cast<uint32>(positions.Size())));
        for (uint32 index = 0; index < positions.Size(); ++index) {
            slot.Values<Vec3d>()[index] = positions[index];
        }
    }

    // 앞에 그린 것을 지우고 오류 없이 돌린다.
    Recorder& Draw() noexcept {
        recorder.Clear();
        const RigExecuteResult result = Run();
        CHECK(result.isComplete && result.failureCount == 0);
        return recorder;
    }

    // 오류만 알리고 그리지 않는다.
    bool Refuses(RigNodeError error, const RigElementKey& element = RigElementKey()) noexcept {
        recorder.Clear();
        return IsFailure(Run(), error, element) && recorder.IsEmpty();
    }

    Recorder recorder;
    uint32 bone = NoElement;
};

} // namespace

} // namespace rig_debug_node_tests_file

namespace rocks::rig_test {

Span<const StringView> DebugNodeTests() noexcept {
    return rig_debug_node_tests_file::DebugNodeKeys;
}

} // namespace rocks::rig_test

namespace rig_debug_node_tests_file {

TEST(RigDebugNodes_AreMarkedForRemoval) {
    uint32 count = 0;
    for (const RegisteredRigNode& node : EngineRigNodes().Nodes()) {
        CHECK(node.type.isDebug == (node.type.category == "Debug"));
        count += node.type.isDebug ? 1 : 0;
    }

    CHECK(count == sizeof(DebugNodeKeys) / sizeof(DebugNodeKeys[0]));
}

// 배포한 게임에서는 그리는 곳이 없다. 틀린 입력도 알리지 않는다.
TEST(RigDebugNodes_DoNothingWithoutAnOutputOrWhenDisabled) {
    for (const StringView key : DebugNodeKeys) {
        DebugProbe probe(key);
        if (key != "Rig.Debug.Print") {
            probe.Input(probe.Space()).Get<RigElementRef>() =
                RigElementRef{{RigElementKind::Bone, probe.Text("missing")}};
        }

        probe.input.debug = nullptr;
        CHECK(probe.Run().failureCount == 0);
        probe.input.debug = &probe.recorder;
        CHECK(probe.Input(probe.Enabled()).Get<bool>());
        probe.Input(probe.Enabled()).Get<bool>() = false;
        CHECK(probe.Draw().IsEmpty());
    }
}

TEST(RigDebugNodes_SpacePlacesTheDrawing) {
    DebugProbe probe("Rig.Debug.DrawLine");
    probe.Input(0).Get<Vec3d>() = Vec3d(1.0, 0.0, 0.0);
    probe.Input(1).Get<Vec3d>() = Vec3d(1.0, 2.0, 3.0);
    // 빈 이름은 rig의 원점이다.
    CHECK(probe.Draw().HasLine(Vec3d(1.0, 0.0, 0.0), Vec3d(1.0, 2.0, 3.0)));
    probe.Aim(probe.Space(), probe.bone);
    CHECK(probe.Draw().HasLine(Vec3d(10.0, 1.0, 0.0), Vec3d(8.0, 1.0, 3.0)));
    CHECK(probe.recorder.lines.Size() == 1 && probe.recorder.batchCount == 1);

    const RigElementKey missing{RigElementKind::Bone, probe.Text("missing")};
    probe.Input(probe.Space()).Get<RigElementRef>() = RigElementRef{missing};
    CHECK(probe.Refuses(RigNodeError::MissingElement, missing));
    CHECK(probe.builder.AddCurve(probe.Text("smile")));
    const RigElementKey curve{RigElementKind::Curve, probe.Text("smile")};
    probe.Input(probe.Space()).Get<RigElementRef>() = RigElementRef{curve};
    CHECK(probe.Refuses(RigNodeError::WrongElementKind, curve));
}

TEST(RigDebugNodes_StyleIsGivenToTheOutput) {
    DebugProbe line("Rig.Debug.DrawLine");
    line.Input(1).Get<Vec3d>() = Vec3d(1.0, 0.0, 0.0);
    CHECK(line.Draw().lines[0].color == LinearColor::Red() && line.recorder.lines[0].width == 0.0);
    line.Input(line.DrawColor()).Get<LinearColor>() = LinearColor(0.1f, 0.2f, 0.3f, 0.4f);
    line.Input(line.Width()).Get<double>() = 2.5;
    CHECK(line.Draw().lines[0].color == LinearColor(0.1f, 0.2f, 0.3f, 0.4f) &&
          line.recorder.lines[0].width == 2.5);
    line.Input(line.Width()).Get<double>() = -1.0;
    CHECK(line.Draw().lines[0].width == 0.0);
    line.Input(line.Width()).Get<double>() = NotNumber;
    CHECK(line.Refuses(NotFinite));
    line.Input(line.Width()).Get<double>() = 0.0;
    line.Input(line.DrawColor()).Get<LinearColor>().g = static_cast<float>(NotNumber);
    CHECK(line.Refuses(NotFinite));

    DebugProbe point("Rig.Debug.DrawPoint");
    point.Aim(point.Space(), point.bone);
    point.Input(0).Get<Vec3d>() = Vec3d(2.0, 0.0, 1.0);
    REQUIRE(point.Draw().points.Size() == 1);
    CHECK(Recorder::IsNear(point.recorder.points[0].from, Vec3d(10.0, 2.0, 1.0)));
    CHECK(point.recorder.points[0].width == 10.0 &&
          point.recorder.points[0].color == LinearColor::Red());
    point.Input(0).Get<Vec3d>() = Vec3d(Huge, NotNumber, 0.0);
    CHECK(point.Refuses(NotFinite));
}

// 스택의 자리보다 많으면 나눠 보낸다. 틀린 점만 빠진다.
TEST(RigDebugNodes_ManyPositionsAreSentInParts) {
    Vec3d positions[131];
    for (uint32 index = 0; index < 131; ++index) {
        positions[index] = Vec3d(index, 1.0, 2.0);
    }

    DebugProbe points("Rig.Debug.DrawPoints");
    CHECK(points.Draw().IsEmpty());
    for (const uint32 count : {1u, 64u, 65u, 128u, 131u}) {
        points.Give(0, Span<const Vec3d>(positions, count));
        CHECK(points.Draw().points.Size() == count);
        CHECK(points.recorder.batchCount == (count + 63) / 64);
        for (uint32 index = 0; index < count; ++index) {
            CHECK(points.recorder.points[index].from == positions[index]);
        }
    }

    DebugProbe strip("Rig.Debug.DrawLineStrip");
    CHECK(strip.Draw().IsEmpty());
    strip.Give(0, Span<const Vec3d>(positions, 1));
    CHECK(strip.Draw().IsEmpty());
    for (const uint32 count : {2u, 33u, 34u, 131u}) {
        strip.Give(0, Span<const Vec3d>(positions, count));
        CHECK(strip.Draw().lines.Size() == count - 1);
        CHECK(strip.recorder.batchCount == (count - 1 + 31) / 32);
        for (uint32 index = 0; index + 1 < count; ++index) {
            CHECK(strip.recorder.lines[index].from == positions[index] &&
                  strip.recorder.lines[index].to == positions[index + 1]);
        }
    }

    // 스플라인은 표본의 자리를 잇는다.
    DebugProbe spline("Rig.Debug.DrawSpline");
    CHECK(spline.Draw().IsEmpty());
    CHECK(spline.Input(0).Resize(131));
    for (uint32 index = 0; index < 131; ++index) {
        spline.Input(0).Values<Transform3d>()[index].translation = positions[index];
    }

    CHECK(spline.Draw().lines.Size() == 130);
    for (uint32 index = 0; index < 130; ++index) {
        CHECK(spline.recorder.lines[index].from == positions[index] &&
              spline.recorder.lines[index].to == positions[index + 1]);
    }

    positions[70].y = NotNumber;
    points.Give(0, positions);
    points.recorder.Clear();
    CHECK(IsFailure(points.Run(), NotFinite, RigElementKey()));
    CHECK(points.recorder.points.Size() == 130);
    strip.Give(0, positions);
    strip.recorder.Clear();
    CHECK(IsFailure(strip.Run(), NotFinite, RigElementKey()));
    CHECK(strip.recorder.lines.Size() == 128);
}

// 그린 만큼 명령의 한도에 든다. 배열이 긴 rig가 편집기를 멈추지 않는다.
TEST(RigDebugNodes_LongArraysCountAsWork) {
    for (const StringView key :
         {StringView("Rig.Debug.DrawPoints"), StringView("Rig.Debug.DrawLineStrip"),
          StringView("Rig.Debug.DrawSpline")}) {
        DebugProbe probe(key);
        CHECK(probe.Input(0).Resize(5000));
        probe.input.maxInstructions = 4000;
        CHECK(!probe.Run().isComplete && probe.recorder.IsEmpty());
        probe.input.maxInstructions = 6000;
        CHECK(probe.Run().isComplete && !probe.recorder.IsEmpty());
    }
}

TEST(RigDebugNodes_AxesHaveTheirColors) {
    DebugProbe probe("Rig.Debug.DrawAxes");
    probe.Input(0).Get<Transform3d>() = Transform3d(Rotator<double>(0.0, 90.0, 0.0).ToQuaternion(),
                                                    Vec3d(1.0, 2.0, 3.0), Vec3d(1.0, 2.0, -0.5));
    probe.Input(probe.Width()).Get<double>() = 1.5;
    REQUIRE(probe.Draw().lines.Size() == 3);
    const Vec3d origin(1.0, 2.0, 3.0);
    CHECK(probe.recorder.HasLine(origin, Vec3d(1.0, 12.0, 3.0)));
    CHECK(probe.recorder.HasLine(origin, Vec3d(-19.0, 2.0, 3.0)));
    CHECK(probe.recorder.HasLine(origin, Vec3d(1.0, 2.0, -2.0)));
    for (const Recorder::Mark& line : probe.recorder.lines) {
        const Vec3d along = (line.to - line.from).GetAbs();
        const LinearColor expected = along.y > 5.0   ? LinearColor::Red()
                                     : along.x > 5.0 ? LinearColor::Green()
                                                     : LinearColor::Blue();
        CHECK(line.color == expected && line.width == 1.5);
    }

    probe.Input(0).Get<Transform3d>().rotation = Quatd(0.0, 0.0, 0.0, 0.0);
    CHECK(probe.Refuses(Invalid));
}

TEST(RigDebugNodes_BoxAndRectangleUseHalfSizes) {
    DebugProbe box("Rig.Debug.DrawBox");
    CHECK(box.Input(1).Get<Vec3d>() == Vec3d(10.0, 10.0, 10.0));
    box.Input(1).Get<Vec3d>() = Vec3d(1.0, 2.0, 3.0);
    box.Input(0).Get<Transform3d>() = At(100.0, 0.0, 0.0);
    REQUIRE(box.Draw().lines.Size() == 12);
    for (const double first : {-1.0, 1.0}) {
        for (const double second : {-1.0, 1.0}) {
            CHECK(box.recorder.HasLine(Vec3d(99.0, 2.0 * first, 3.0 * second),
                                       Vec3d(101.0, 2.0 * first, 3.0 * second)));
            CHECK(box.recorder.HasLine(Vec3d(100.0 + first, -2.0, 3.0 * second),
                                       Vec3d(100.0 + first, 2.0, 3.0 * second)));
            CHECK(box.recorder.HasLine(Vec3d(100.0 + first, 2.0 * second, -3.0),
                                       Vec3d(100.0 + first, 2.0 * second, 3.0)));
        }
    }

    DebugProbe rectangle("Rig.Debug.DrawRectangle");
    CHECK(rectangle.Input(1).Get<Vec2d>() == Vec2d(10.0, 10.0));
    rectangle.Input(1).Get<Vec2d>() = Vec2d(1.0, 2.0);
    REQUIRE(rectangle.Draw().lines.Size() == 4);
    CHECK(rectangle.recorder.HasLine(Vec3d(-1.0, -2.0, 0.0), Vec3d(1.0, -2.0, 0.0)));
    CHECK(rectangle.recorder.HasLine(Vec3d(1.0, -2.0, 0.0), Vec3d(1.0, 2.0, 0.0)));
    CHECK(rectangle.recorder.HasLine(Vec3d(1.0, 2.0, 0.0), Vec3d(-1.0, 2.0, 0.0)));
    CHECK(rectangle.recorder.HasLine(Vec3d(-1.0, 2.0, 0.0), Vec3d(-1.0, -2.0, 0.0)));
    rectangle.Input(1).Get<Vec2d>().x = NotNumber;
    CHECK(rectangle.Refuses(NotFinite));
}

TEST(RigDebugNodes_SphereIsThreeCircles) {
    DebugProbe probe("Rig.Debug.DrawSphere");
    probe.Input(0).Get<Transform3d>() = At(5.0, 0.0, 0.0);
    CHECK(probe.Draw().lines.Size() == 48);
    // 원마다 한 성분이 0이고, 이어진 선이 처음으로 돌아온다.
    for (uint32 circle = 0; circle < 3; ++circle) {
        for (uint32 index = 0; index < 16; ++index) {
            const Recorder::Mark& line = probe.recorder.lines[circle * 16 + index];
            const Recorder::Mark& next = probe.recorder.lines[circle * 16 + (index + 1) % 16];
            const Vec3d place = line.from - Vec3d(5.0, 0.0, 0.0);
            CHECK(math::Abs(place.Length() - 10.0) < 1.0e-9);
            const double flat[] = {place.z, place.y, place.x};
            CHECK(math::Abs(flat[circle]) < 1.0e-9);
            CHECK(Recorder::IsNear(line.to, next.from));
        }
    }

    struct Case {
        int32 given;
        uint32 expected;
    };

    for (const Case each : {Case{0, 3}, Case{-9, 3}, Case{5, 5}, Case{64, 64}, Case{1000, 64}}) {
        probe.Input(2).Get<int32>() = each.given;
        CHECK(probe.Draw().lines.Size() == each.expected * 3);
    }

    probe.Input(1).Get<double>() = NotNumber;
    CHECK(probe.Refuses(NotFinite));
}

TEST(RigDebugNodes_ArcTurnsFromTheXAxis) {
    DebugProbe probe("Rig.Debug.DrawArc");
    CHECK(probe.Input(4).Get<double>() == 360.0);
    probe.Input(2).Get<int32>() = 4;
    CHECK(probe.Draw().lines.Size() == 4 &&
          probe.recorder.HasLine(Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, 10.0, 0.0)));
    const auto ends = [&probe](double start, double end, const Vec3d& from,
                               const Vec3d& to) noexcept {
        probe.Input(3).Get<double>() = start;
        probe.Input(4).Get<double>() = end;
        const Recorder& drawn = probe.Draw();
        return drawn.lines.Size() == 4 && Recorder::IsNear(drawn.lines[0].from, from) &&
               Recorder::IsNear(drawn.lines[3].to, to);
    };
    CHECK(ends(90.0, 180.0, Vec3d(0.0, 10.0, 0.0), Vec3d(-10.0, 0.0, 0.0)));
    CHECK(ends(0.0, -90.0, Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, -10.0, 0.0)));
    CHECK(ends(720.0, 810.0, Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, 10.0, 0.0)));
    // 한 바퀴보다 길면 한 바퀴다.
    CHECK(ends(0.0, 100000.0, Vec3d(10.0, 0.0, 0.0), Vec3d(10.0, 0.0, 0.0)));
    CHECK(probe.recorder.HasLine(Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, 10.0, 0.0)));
    probe.Input(4).Get<double>() = platform::PlatformMath::Infinity<double>();
    CHECK(probe.Refuses(NotFinite));
    probe.Input(4).Get<double>() = 90.0;
    probe.Input(3).Get<double>() = NotNumber;
    CHECK(probe.Refuses(NotFinite));
}

TEST(RigDebugNodes_HierarchyDrawsPlacedElements) {
    DebugProbe probe("Rig.Debug.DrawHierarchy");
    const uint32 tip = probe.Bone("tip", probe.bone, At(5.0, 0.0, 0.0));
    const uint32 grip = probe.Pivot("grip", tip, At(0.0, 0.0, 2.0));
    CHECK(probe.builder.AddCurve(probe.Text("smile")));
    RigControlSettings settings;
    settings.type = RigControlType::Float;
    settings.role = RigControlRole::Channel;
    CHECK(probe.builder.AddControl(probe.Text("channel"), NoElement, settings,
                                   Transform3d::Identity()));
    probe.input.debug = &probe.recorder;
    probe.Input(probe.DrawColor()).Get<LinearColor>() = LinearColor(0.5f, 0.5f, 0.5f, 1.0f);
    // 자리가 있는 요소 셋의 축과 부모 둘이다.
    CHECK(probe.Draw().lines.Size() == 11);
    const Vec3d bonePlace(10.0, 0.0, 0.0);
    const Vec3d tipPlace(10.0, 5.0, 0.0);
    const Vec3d gripPlace(10.0, 5.0, 2.0);
    CHECK(probe.recorder.HasLine(tipPlace, bonePlace) &&
          probe.recorder.HasLine(gripPlace, tipPlace));
    CHECK(probe.recorder.HasLine(tipPlace, Vec3d(10.0, 15.0, 0.0)));
    uint32 parentLines = 0;
    for (const Recorder::Mark& line : probe.recorder.lines) {
        parentLines += line.color.r == 0.5f ? 1 : 0;
    }

    CHECK(parentLines == 2);

    // 따르지 않는 부모는 잇지 않는다.
    CHECK(probe.hierarchy.SetTransform(tip, At(0.0, 0.0, 9.0), RigSpace::Global));
    probe.Input(0).Get<bool>() = false;
    CHECK(probe.Draw().IsEmpty());
    // 고른 것끼리만 잇는다. 두 번 고른 것도 한 번 그린다.
    probe.AimAll(1, tip);
    CHECK(probe.Draw().lines.Size() == 3);
    probe.AimAll(1, tip, probe.bone, tip);
    CHECK(probe.Draw().lines.Size() == 7 &&
          probe.recorder.HasLine(Vec3d(0.0, 0.0, 9.0), bonePlace));
    probe.Input(3).Get<bool>() = true;
    CHECK(probe.Draw().lines.Size() == 7 && probe.recorder.HasLine(tipPlace, bonePlace));

    // 없는 요소는 알리고 나머지는 그린다.
    probe.AimAll(1, tip, grip);
    const RigElementKey missing{RigElementKind::Bone, probe.Text("missing")};
    probe.Input(1).Values<RigElementRef>()[0] = RigElementRef{missing};
    probe.recorder.Clear();
    CHECK(IsFailure(probe.Run(), RigNodeError::MissingElement, missing));
    CHECK(probe.recorder.lines.Size() == 3 &&
          probe.recorder.HasLine(gripPlace, gripPlace + Vec3d(0.0, 0.0, 10.0)));
}

TEST(RigDebugNodes_PrintShowsEveryType) {
    struct Case {
        Type type;
        Numbers given;
        StringView expected;
    };

    const Case cases[] = {
        {Type::Bool, {1}, "true"},
        {Type::Bool, {0}, "false"},
        {Type::Int, {-12}, "-12"},
        {Type::Enum, {3}, "3"},
        {Type::Float, {0.1}, "0.1"},
        {Type::Float, {-0.0}, "0"},
        {Type::Float, {1234567.0}, "1.23457e+06"},
        {Type::Name, {1}, "first"},
        {Type::Name, {0}, "None"},
        {Type::Vec2, {1, -2.5}, "(1, -2.5)"},
        {Type::Vec3, {1, 2, 3}, "(1, 2, 3)"},
        {Type::Rotator, {10, 20, 30}, "(10, 20, 30)"},
        {Type::Quaternion, {0, 0, 0, 1}, "(0, 0, 0)"},
        {Type::Quaternion, {0, 0, 0, 0}, "Q (0, 0, 0, 0)"},
        {Type::Color, {1, 0.5, 0, 1}, "(1, 0.5, 0, 1)"},
        {Type::Element, {0, 1}, "Bone first"},
        {Type::Element, {1, 1}, "Pivot first"},
        {Type::Element, {2, 2}, "Control second"},
        {Type::Element, {3, 0}, "Curve None"},
        {Type::Transform, {0, 0, 0, 1, 1, 2, 3, 1, 1, 2}, "T (1, 2, 3) R (0, 0, 0) S (1, 1, 2)"},
        {Type::Transform, {0, 0, 0, 0, 1, 2, 3, 1, 1, 2}, "T (1, 2, 3) Q (0, 0, 0, 0) S (1, 1, 2)"},
        {Type::PoseItem,
         {0},
         "Bone None Local T (0, 0, 0) R (0, 0, 0) S (1, 1, 1) Global T (0, 0, 0) R (0, 0, 0) S "
         "(1, 1, 1)"},
    };
    for (const Case& each : cases) {
        DebugProbe probe("Rig.Debug.Print", each.type);
        (void)probe.WriteValue(each.type, each.given.values, probe.Input(1).Data());
        const Recorder& written = probe.Draw();
        REQUIRE(written.texts.Size() == 1);
        const StringView text = written.texts[0].text.View();
        CHECK(text == each.expected);
        if (text != each.expected) {
            fprintf(stderr, "  %.*s\n", static_cast<int>(text.ByteCount()), text.Data());
        }
    }

    DebugProbe curve("Rig.Debug.Print", Type::PoseItem);
    curve.Input(1).Get<RigPoseItem>().hasCurveValue = true;
    curve.Input(1).Get<RigPoseItem>().curveValue = 0.5;
    curve.Input(0).Get<Name>() = curve.Text("Face");
    REQUIRE(curve.Draw().texts.Size() == 1);
    CHECK(curve.recorder.texts[0].text.View().StartsWith("Face: Bone None Local T (") &&
          curve.recorder.texts[0].text.View().EndsWith(" Value 0.5"));
    DebugProbe wrong("Rig.Debug.Print");
    wrong.Input(1).Get<double>() = NotNumber;
    REQUIRE(wrong.Draw().texts.Size() == 1);
    CHECK(wrong.recorder.texts[0].text.View().Contains("nan"));
}

// 반복 안의 글은 차례마다 다른 자리에 보인다. 상태가 없는 노드도 차례를 센다.
TEST(RigDebugNodes_PrintTellsIterationsApart) {
    RigProgramScene scene;
    CHECK(RegisterBuiltInRigNodes(scene.nodes));
    RigTestTables& t = scene.tables;
    const RigOperand index = t.Work(Type::Int);
    const RigOperand enabled = t.Constant(Type::Bool, 1);
    t.Event(RigEvent::Forward);
    const uint32 outer = t.BeginLoop(t.Constant(Type::Int, 2));
    const uint32 inner = t.BeginLoop(t.Constant(Type::Int, 3), index);
    const uint32 nested =
        t.CallNode(t.Node("Rig.Debug.Print", Type::Int), t.NameConstant(Name()), index, enabled);
    t.EndLoop(inner);
    t.EndLoop(outer);
    const uint32 single = t.CallNode(t.Node("Rig.Debug.Print", Type::Int),
                                     t.NameConstant(scene.Text("after")), index, enabled);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    Recorder recorder(scene.allocator);
    RigExecuteInput input;
    input.debug = &recorder;
    for (uint32 run = 0; run < 2; ++run) {
        recorder.Clear();
        CHECK(scene.runner.Execute(scene.program.FindEvent(RigEvent::Forward), input).isComplete);
        REQUIRE(recorder.texts.Size() == 7);
        for (uint32 first = 0; first < 6; ++first) {
            CHECK(recorder.texts[first].node == nested);
            CHECK(recorder.texts[first].iteration < 6);
            for (uint32 second = 0; second < first; ++second) {
                CHECK(recorder.texts[first].iteration != recorder.texts[second].iteration);
            }
        }

        CHECK(recorder.texts[4].text.View() == "1");
        CHECK(recorder.texts[6].node == single && recorder.texts[6].iteration == 0);
        CHECK(recorder.texts[6].text.View().StartsWith("after: "));
    }
}

// 원과 요소와 이름도 일한 만큼 명령의 한도에 든다.
TEST(RigDebugNodes_ShapesAndNamesCountAsWork) {
    const auto completes = [](DebugProbe& probe, uint64 limit) noexcept {
        probe.input.maxInstructions = limit;
        return probe.Run().isComplete;
    };
    DebugProbe sphere("Rig.Debug.DrawSphere");
    sphere.Input(2).Get<int32>() = 64;
    CHECK(!completes(sphere, 150) && completes(sphere, 250));
    DebugProbe arc("Rig.Debug.DrawArc");
    arc.Input(2).Get<int32>() = 64;
    CHECK(!completes(arc, 50) && completes(arc, 100));

    DebugProbe chain("Rig.Debug.DrawHierarchy");
    uint32 parent = chain.bone;
    for (uint32 index = 0; index < 200; ++index) {
        char name[16];
        (void)snprintf(name, sizeof(name), "chain%c%c", static_cast<char>('a' + index / 26),
                       static_cast<char>('a' + index % 26));
        parent = chain.Bone(name, parent, At(1.0, 0.0, 0.0));
    }

    // 요소마다, 부모마다 하나다.
    CHECK(!completes(chain, 350) && completes(chain, 600));

    DebugProbe print("Rig.Debug.Print", Type::Name);
    CHECK(completes(print, 40));
    print.Input(1).Get<Name>() = print.Text("value");
    CHECK(!completes(print, 40) && completes(print, 100));
}

// 가장 긴 이름 둘과 자세 하나는 잘리지 않는다.
TEST(RigDebugNodes_PrintHoldsTheLongestValue) {
    DebugProbe probe("Rig.Debug.Print", Type::PoseItem);
    char longest[RigNodeContext::MaxNameBytes];
    for (char& letter : longest) {
        letter = 'n';
    }

    const Name name = probe.Text(StringView(longest, sizeof(longest)));
    REQUIRE(!name.IsNone());
    probe.Input(0).Get<Name>() = name;
    auto& item = probe.Input(1).Get<RigPoseItem>();
    item.element.key = RigElementKey{RigElementKind::Control, name};
    constexpr double Wide = -1.23456e+100;
    for (Transform3d* place : {&item.local, &item.global}) {
        place->translation = Vec3d(Wide, Wide, Wide);
        place->rotation = Quatd(Wide, Wide, Wide, Wide);
        place->scale = Vec3d(Wide, Wide, Wide);
    }

    item.hasCurveValue = true;
    item.curveValue = 0.5;
    REQUIRE(probe.Draw().texts.Size() == 1);
    const StringView text = probe.recorder.texts[0].text.View();
    CHECK(text.ByteCount() > 700 && text.EndsWith(" Value 0.5"));
}

// 반복에서 부른 이벤트 안에서는 차례를 세지 않는다. 글의 자리가 하나다.
TEST(RigDebugNodes_PrintInACalledEventHasOneLine) {
    RigProgramScene scene;
    CHECK(RegisterBuiltInRigNodes(scene.nodes));
    RigTestTables& t = scene.tables;
    t.Event(RigEvent::Named, scene.Text("step"));
    (void)t.CallNode(t.Node("Rig.Debug.Print", Type::Int), t.NameConstant(Name()),
                     t.Constant(Type::Int, 4), t.Constant(Type::Bool, 1));
    (void)t.Emit(RigOpcode::End);
    t.Event(RigEvent::Forward);
    const uint32 loop = t.BeginLoop(t.Constant(Type::Int, 3));
    (void)t.Emit(RigOpcode::CallEvent, 0);
    t.EndLoop(loop);
    (void)t.Emit(RigOpcode::End);
    scene.Start();
    Recorder recorder(scene.allocator);
    RigExecuteInput input;
    input.debug = &recorder;
    CHECK(scene.runner.Execute(scene.program.FindEvent(RigEvent::Forward), input).isComplete);
    REQUIRE(recorder.texts.Size() == 3);
    for (const Recorder::Line& line : recorder.texts) {
        CHECK(line.iteration == 0 && line.text.View() == "4");
    }
}

// 그리는 노드는 할당하지 않는다.
TEST(RigDebugNodes_DoNotAllocate) {
    for (const StringView key : DebugNodeKeys) {
        DebugProbe probe(key);
        (void)probe.Draw();
        const uint64 before = probe.counting.Attempts();
        (void)probe.Draw();
        CHECK(probe.counting.Attempts() == before);
    }
}

} // namespace rig_debug_node_tests_file
