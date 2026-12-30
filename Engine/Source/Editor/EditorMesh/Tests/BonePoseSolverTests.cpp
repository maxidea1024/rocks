#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Skeleton/BoneOffsetMath.h"
#include "../Private/Skeleton/BonePoseSolver.h"
#include "../Private/Skeleton/BoneTransformText.h"
#include "BonePoseTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <TestSupport/Test.h>

// 본에 더한 자세의 셈 시험이다(Docs/Design/MeshEditor 17.13절 3·4): 부모의 배율·회전·거울, 배율 0,
// 부모와 자식을 함께, 비율, 여럿의 같은 값, 클립보드 글.
namespace bone_pose_solver_tests_file {

using namespace rocks;
using namespace rocks::bone_pose_test;
using editor::BonePoseEdit;
using editor::BonePoseSolver;
using editor::ReadTransformRow;
using editor::SharedRowNumbers;
using editor::TransformRowNumbers;
using ui::TransformRow;

namespace {

// 자세는 float을 거치므로 그만큼 헐겁다.
constexpr double Tolerance = 2.0e-3;

Transform Make(const Vec3d& place, const Rotator<double>& turn = {},
               const Vec3d& scale = Vec3d::One()) noexcept {
    return Transform(turn.ToQuaternion(), place, scale);
}

// root → arm → hand다. 재생 중인 자세는 배율과 회전을 갖는다.
struct SolverBench {
    explicit SolverBench(const Vec3d& rootScale = Vec3d::One(),
                         const Vec3d& handScale = Vec3d(1.5, 1.0, 0.5)) noexcept
        : names(allocator), preview(allocator), offsets(allocator), pose(allocator),
          solver(allocator) {
        if (!names.Initialize(NamePoolConfig{})) {
            return;
        }

        const BoneSpec specs[] = {
            {.name = Intern("root"),
             .local = Make(Vec3d(5.0, -3.0, 2.0), Rotator<double>(20.0, 50.0, -10.0), rootScale)},
            {.name = Intern("arm"),
             .parent = 0,
             .local = Make(Vec3d(30.0, 4.0, 1.0), Rotator<double>(0.0, 90.0, 0.0))},
            {.name = Intern("hand"),
             .parent = 1,
             .local = Make(Vec3d(12.0, 0.0, -6.0), Rotator<double>(-35.0, 15.0, 60.0), handScale)},
            {.name = Intern("VB hand"), .parent = 0, .isVirtual = true}};
        ready = preview.bones.TryAppend(specs).IsOk() && Rebuild();
    }

    ~SolverBench() noexcept {
        CHECK(names.Shutdown());
    }

    Name Intern(StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name ? name.Value() : Name();
    }

    // 지금 offsets를 컴포넌트가 따른 자세에서 다시 셈한다.
    bool Rebuild() noexcept {
        return preview.Apply(offsets.View()) && preview.Read(pose).IsOk() &&
               solver.Build(pose, offsets.View()).IsOk();
    }

    // joints를 고치고, 더한 자세를 목록에 넣어 처음부터 다시 셈한다.
    bool Edit(Span<const uint32> joints, const BonePoseEdit& edit) noexcept {
        Array<PreviewBoneOffset> changes(allocator);
        if (!solver.Edit(joints, {&edit, 1}, changes)) {
            return false;
        }

        changed = changes.Size();
        for (const PreviewBoneOffset& change : changes) {
            bool found = false;
            for (PreviewBoneOffset& offset : offsets) {
                if (offset.bone == change.bone) {
                    offset = change;
                    found = true;
                }
            }

            if (!found && !offsets.TryPushBack(change)) {
                return false;
            }
        }

        return Rebuild();
    }

    // joint의 지금 값이다.
    TransformRowNumbers Shown(uint32 joint, TransformRow row, bool world) noexcept {
        return ReadTransformRow(world ? solver.Place(joint) : solver.Local(joint), row);
    }

    // 고치지 않은 컴포넌트의 자리와 풀이가 같은지다.
    bool MatchesComponent() noexcept {
        bool same = true;
        for (uint32 joint = 0; joint < pose.Joints().Size(); ++joint) {
            const Transform& component = pose.Transforms()[joint];
            const Transform& place = solver.Place(joint);
            same = same && component.translation.Equals(place.translation, Tolerance) &&
                   component.scale.Equals(place.scale, Tolerance) &&
                   AngularDistance(component.rotation, place.rotation) <= Tolerance;
        }

        return same;
    }

    SystemAllocator allocator;
    NamePool names;
    PosedPreview preview;
    Array<PreviewBoneOffset> offsets;
    editor::SkeletonPose pose;
    BonePoseSolver solver;
    usize changed = 0;
    bool ready = false;
};

BonePoseEdit One(TransformRow row, uint32 component, double value, bool world,
                 bool keepRatio = false) noexcept {
    BonePoseEdit edit{.row = row, .world = world, .keepRatio = keepRatio};
    edit.components[component] = value;
    return edit;
}

BonePoseEdit All(TransformRow row, const double (&values)[3], bool world) noexcept {
    BonePoseEdit edit{.row = row, .world = world};
    for (uint32 index = 0; index < 3; ++index) {
        edit.components[index] = values[index];
    }

    return edit;
}

bool Near(const TransformRowNumbers& numbers, const double (&values)[3],
          TransformRow row = TransformRow::Location) noexcept {
    bool same = true;
    for (uint32 index = 0; index < 3; ++index) {
        const double gap = numbers.components[index] - values[index];
        same = same && math::Abs(row == TransformRow::Rotation ? Rotator<double>::NormalizeAxis(gap)
                                                               : gap) <= Tolerance;
    }

    return same;
}

constexpr uint32 Arm = 1;
constexpr uint32 Hand = 2;
constexpr uint32 Virtual = 3;

} // namespace

// 정한 행이 정한 값이 되고, 그 공간의 나머지 행은 그대로다. 부모의 배율과 거울, 이미 더한 자세가
// 있어도 같다.
TEST(BonePoseSolver_SetsRows) {
    for (const Vec3d& rootScale :
         {Vec3d::One(), Vec3d(2.0, 2.0, 2.0), Vec3d(-1.0, 1.0, 1.0), Vec3d(-2.0, -2.0, -2.0)}) {
        SolverBench bench(rootScale, Vec3d(2.0, 2.0, 2.0));
        REQUIRE(bench.ready && bench.MatchesComponent());
        constexpr double Turn[3] = {15.0, -25.0, 140.0};
        constexpr double Place[3] = {-40.0, 12.5, 7.0};
        constexpr double Size[3] = {3.0, 3.0, 3.0};
        for (const bool world : {false, true}) {
            for (const uint32 joint : {Arm, Hand}) {
                REQUIRE(bench.Edit({&joint, 1}, All(TransformRow::Rotation, Turn, world)));
                CHECK(bench.changed == 1u && bench.MatchesComponent());
                CHECK(Near(bench.Shown(joint, TransformRow::Rotation, world), Turn,
                           TransformRow::Rotation));
                REQUIRE(bench.Edit({&joint, 1}, All(TransformRow::Location, Place, world)));
                CHECK(Near(bench.Shown(joint, TransformRow::Location, world), Place) &&
                      Near(bench.Shown(joint, TransformRow::Rotation, world), Turn,
                           TransformRow::Rotation));
                if (!world || rootScale.x > 0.0) {
                    REQUIRE(bench.Edit({&joint, 1}, All(TransformRow::Scale, Size, world)));
                    CHECK(Near(bench.Shown(joint, TransformRow::Scale, world), Size) &&
                          Near(bench.Shown(joint, TransformRow::Location, world), Place));
                }
            }
        }
    }
}

// 바꾼 행의 자세만 바뀐다. 한 성분만 정하면 나머지 성분도 보이던 값 그대로다. 같은 값을 정하면
// 아무것도 바뀌지 않는다.
TEST(BonePoseSolver_ChangesOneComponent) {
    SolverBench bench;
    REQUIRE(bench.ready);
    const TransformRowNumbers before = bench.Shown(Hand, TransformRow::Location, true);
    REQUIRE(bench.Edit({&Hand, 1}, One(TransformRow::Location, 1, 99.0, true)));
    const double wanted[3] = {before.components[0], 99.0, before.components[2]};
    CHECK(Near(bench.Shown(Hand, TransformRow::Location, true), wanted));
    REQUIRE(bench.offsets.Size() == 1u && bench.offsets[0].bone == bench.Intern("hand"));
    CHECK(editor::IsOffsetRowIdentity(bench.offsets[0].offset, TransformRow::Rotation) &&
          editor::IsOffsetRowIdentity(bench.offsets[0].offset, TransformRow::Scale) &&
          !editor::IsOffsetRowIdentity(bench.offsets[0].offset, TransformRow::Location));

    const Transform held = bench.offsets[0].offset;
    for (const TransformRow row :
         {TransformRow::Location, TransformRow::Rotation, TransformRow::Scale}) {
        const TransformRowNumbers shown = bench.Shown(Hand, row, false);
        REQUIRE(bench.Edit({&Hand, 1}, One(row, 2, shown.components[2], false)));
    }

    CHECK(bench.offsets[0].offset.translation == held.translation &&
          bench.offsets[0].offset.rotation == held.rotation &&
          bench.offsets[0].offset.scale == held.scale);
}

// 부모와 자식을 함께 고치면 부모부터 고치고 자식은 고친 부모 위에서 셈한다. 준 차례와 상관없다.
TEST(BonePoseSolver_ParentAndChild) {
    for (const bool childFirst : {false, true}) {
        SolverBench bench;
        const uint32 both[] = {childFirst ? Hand : Arm, childFirst ? Arm : Hand};
        REQUIRE(bench.ready && bench.Edit(both, One(TransformRow::Location, 0, 50.0, true)));
        CHECK(bench.changed == 2u);
        for (const uint32 joint : {Arm, Hand}) {
            CHECK(math::Abs(bench.Shown(joint, TransformRow::Location, true).components[0] -
                            50.0) <= Tolerance);
        }

        constexpr double Turn[3] = {0.0, 0.0, 30.0};
        REQUIRE(bench.Edit(both, All(TransformRow::Rotation, Turn, true)));
        CHECK(Near(bench.Shown(Arm, TransformRow::Rotation, true), Turn, TransformRow::Rotation) &&
              Near(bench.Shown(Hand, TransformRow::Rotation, true), Turn, TransformRow::Rotation));
    }
}

// 부모나 재생 중인 배율이 0인 축으로는 옮기거나 키우지 못한다. 나머지 축은 움직이고 값은 유한하다.
TEST(BonePoseSolver_ZeroScale) {
    SolverBench bench(Vec3d::One(), Vec3d(0.0, 1.0, 1.0));
    REQUIRE(bench.ready);
    constexpr double Size[3] = {2.0, 2.0, 2.0};
    REQUIRE(bench.Edit({&Hand, 1}, All(TransformRow::Scale, Size, false)));
    const double shown[3] = {0.0, 2.0, 2.0};
    CHECK(Near(bench.Shown(Hand, TransformRow::Scale, false), shown));
    REQUIRE(bench.offsets.Size() == 1u);
    CHECK(bench.offsets[0].offset.IsValid() && bench.offsets[0].offset.scale.x == 1.0);

    SolverBench flat(Vec3d(0.0, 0.0, 0.0));
    REQUIRE(flat.ready);
    constexpr double Place[3] = {1.0, 2.0, 3.0};
    REQUIRE(flat.Edit({&Arm, 1}, All(TransformRow::Location, Place, true)));
    REQUIRE(flat.offsets.Size() == 1u);
    CHECK(flat.offsets[0].offset.IsValid() &&
          editor::IsOffsetRowIdentity(flat.offsets[0].offset, TransformRow::Location));
}

// 음수이면서 축마다 크기가 다른 부모 아래에서는 전단이 생겨 회전을 정확히 정할 수 없다. 자리는
// 정확하고 값은 유한하다.
TEST(BonePoseSolver_ShearedParent) {
    SolverBench bench(Vec3d(1.0, -3.0, 0.5), Vec3d::One());
    REQUIRE(bench.ready);
    constexpr double Turn[3] = {15.0, -25.0, 140.0};
    constexpr double Place[3] = {-40.0, 12.5, 7.0};
    for (const uint32 joint : {Arm, Hand}) {
        REQUIRE(bench.Edit({&joint, 1}, All(TransformRow::Rotation, Turn, true)) &&
                bench.Edit({&joint, 1}, All(TransformRow::Location, Place, true)));
        CHECK(bench.solver.Place(joint).IsValid() &&
              Near(bench.Shown(joint, TransformRow::Location, true), Place));
    }

    // 음수가 없으면 축마다 크기가 달라도 정확하다.
    SolverBench stretched(Vec3d(2.0, 1.0, 0.5), Vec3d::One());
    REQUIRE(stretched.ready && stretched.Edit({&Hand, 1}, All(TransformRow::Rotation, Turn, true)));
    CHECK(stretched.MatchesComponent() &&
          Near(stretched.Shown(Hand, TransformRow::Rotation, true), Turn, TransformRow::Rotation));
}

// 비율 잠금은 본마다의 비를 나머지 축에 곱한다. 비를 잴 수 없으면 그 성분만 바뀐다.
TEST(BonePoseSolver_KeepsRatio) {
    SolverBench bench;
    REQUIRE(bench.ready);
    const uint32 both[] = {Arm, Hand};
    REQUIRE(bench.Edit(both, One(TransformRow::Scale, 0, 3.0, false, true)));
    constexpr double ArmSize[3] = {3.0, 3.0, 3.0};
    constexpr double HandSize[3] = {3.0, 2.0, 1.0};
    CHECK(Near(bench.Shown(Arm, TransformRow::Scale, false), ArmSize) &&
          Near(bench.Shown(Hand, TransformRow::Scale, false), HandSize));

    constexpr double Tiny[3] = {0.0, 2.0, 1.0};
    REQUIRE(bench.Edit({&Hand, 1}, One(TransformRow::Scale, 0, 0.0, false)) &&
            Near(bench.Shown(Hand, TransformRow::Scale, false), Tiny));
    constexpr double Grown[3] = {4.0, 2.0, 1.0};
    REQUIRE(bench.Edit({&Hand, 1}, One(TransformRow::Scale, 0, 4.0, false, true)));
    CHECK(Near(bench.Shown(Hand, TransformRow::Scale, false), Grown));
}

// 여럿이 이미 함께 보이는 값은 다시 정해도 바꾸지 않는다. 함께 보이지 않던 성분, 다른 값, 하나만
// 고른 본은 고친다.
TEST(BonePoseSolver_SkipsSharedValue) {
    SolverBench bench;
    const uint32 both[] = {Arm, Hand};
    REQUIRE(bench.ready && bench.Edit(both, One(TransformRow::Location, 1, 7.0, false)));
    const uint32 one = Hand;
    REQUIRE(bench.Edit({&one, 1}, One(TransformRow::Location, 1, 7.00005, false)));
    const auto edit = [&bench, &both](TransformRow row, uint32 component, double value) noexcept {
        BonePoseEdit wanted = One(row, component, value, false);
        wanted.unlessShared = true;
        return bench.Edit(both, wanted) ? bench.changed : usize{99};
    };
    CHECK(edit(TransformRow::Location, 1, 7.0) == 0u);
    CHECK(edit(TransformRow::Location, 0, 7.0) == 2u);
    CHECK(edit(TransformRow::Location, 1, 7.01) == 2u);

    constexpr double Half[3] = {0.0, 0.0, 180.0};
    REQUIRE(bench.Edit(both, All(TransformRow::Rotation, Half, false)));
    CHECK(edit(TransformRow::Rotation, 2, -180.0) == 0u);
    BonePoseEdit alone = One(TransformRow::Location, 1, 9.0, false);
    alone.unlessShared = true;
    REQUIRE(bench.Edit({&one, 1}, alone));
    CHECK(bench.changed == 1u);
}

// 가상 본은 고치지 않는다. 컴포넌트가 아직 앞 목록을 그리고 있어도 새 목록의 값을 낸다. 기준 자세를
// 그리면 값은 기준 자세의 숫자 그대로다.
TEST(BonePoseSolver_ReadsTheList) {
    SolverBench bench;
    REQUIRE(bench.ready && bench.Edit({&Virtual, 1}, One(TransformRow::Location, 0, 9.0, false)));
    CHECK(bench.changed == 0u && bench.offsets.IsEmpty());
    CHECK(bench.solver.Local(Hand).translation == bench.pose.References()[Hand].translation &&
          bench.solver.Local(Hand).rotation == bench.pose.References()[Hand].rotation);

    const PreviewBoneOffset moved{.bone = bench.Intern("root"),
                                  .offset =
                                      Make(Vec3d(0.0, 0.0, 10.0), Rotator<double>(0.0, 45.0, 0.0))};
    REQUIRE(bench.solver.Build(bench.pose, {&moved, 1}));
    const Transform stale = bench.solver.Place(Hand);
    REQUIRE(bench.offsets.TryPushBack(moved) && bench.Rebuild());
    CHECK(stale.translation.Equals(bench.pose.Transforms()[Hand].translation, Tolerance) &&
          !stale.translation.Equals(Vec3d(), 1.0));

    // 메시에 없는 본의 자세는 무시한다.
    const PreviewBoneOffset lost{.bone = bench.Intern("lost"),
                                 .offset = Make(Vec3d(1.0, 0.0, 0.0))};
    REQUIRE(bench.offsets.TryPushBack(lost) && bench.Rebuild());
    CHECK(bench.MatchesComponent());
}

// 여럿의 같은 값은 그 값이고 다른 성분만 빈다. 180°와 -180°는 같은 각이다.
TEST(SharedRowNumbers_KeepsEqual) {
    SharedRowNumbers place;
    place.Add({.components = {1.0, 2.0, 3.0}}, TransformRow::Location);
    place.Add({.components = {1.00005, 2.5, 3.0}}, TransformRow::Location);
    place.Add({.components = {1.0, 2.0, 3.0}}, TransformRow::Location);
    CHECK(place.Components()[0] == Optional<double>(1.0) && !place.Components()[1].HasValue() &&
          place.Components()[2] == Optional<double>(3.0));

    SharedRowNumbers turn;
    turn.Add({.components = {180.0, 0.0, 10.0}}, TransformRow::Rotation);
    turn.Add({.components = {-180.0, 0.0, 11.0}}, TransformRow::Rotation);
    CHECK(turn.Components()[0] == Optional<double>(180.0) && !turn.Components()[2].HasValue());
}

// 변환 전체의 글은 세 줄이고 차례와 상관없이 읽는다. 하나라도 빠지면 읽지 않는다.
TEST(BoneTransformText_RoundTrips) {
    SystemAllocator allocator;
    const TransformRowNumbers rows[ui::TransformRowCount] = {{.components = {1.0, -2.0, 3.5}},
                                                             {.components = {10.0, 20.0, 30.0}},
                                                             {.components = {1.0, 2.0, 0.5}}};
    String text(allocator);
    REQUIRE(editor::FormatBoneTransform(rows, text));
    CHECK(text.View() == StringView("Location=X=1.000 Y=-2.000 Z=3.500\n"
                                    "Rotation=P=20.000000 Y=30.000000 R=10.000000\n"
                                    "Scale=X=1.000 Y=2.000 Z=0.500"));
    TransformRowNumbers read[ui::TransformRowCount];
    REQUIRE(editor::ParseBoneTransform(text.View(), read));
    for (uint32 row = 0; row < ui::TransformRowCount; ++row) {
        CHECK(Near(read[row], rows[row].components));
    }

    REQUIRE(editor::ParseBoneTransform("Scale=X=4 Y=5 Z=6\r\nLocation=X=7 Y=8 Z=9\r\n"
                                       "Rotation=P=0 Y=0 R=0\r\n",
                                       read));
    CHECK(read[0].components[0] == 7.0 && read[2].components[2] == 6.0);
    for (const StringView bad :
         {StringView(), StringView("X=1 Y=2 Z=3"), StringView("Location=X=1 Y=2 Z=3"),
          StringView("Location=X=1 Y=2 Z=3\nRotation=P=0 Y=0 R=0\nScale=X=1 Y=2")}) {
        CHECK(!editor::ParseBoneTransform(bad, read) && read[0].components[0] == 7.0);
    }
}

} // namespace bone_pose_solver_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
