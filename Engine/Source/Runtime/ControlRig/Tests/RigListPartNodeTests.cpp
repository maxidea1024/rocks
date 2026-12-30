#include "RigNodeCase.h"

#include <Base/InitializerList.h>

// 배열의 원소마다 성분을 묶고 나누는 노드를 시험한다(Docs/Design/ControlRig 10.6절).
using namespace rocks;
using namespace rocks::rig_test;

namespace rig_list_part_node_tests_file {

namespace {

constexpr StringView ListPartNodes[] = {
    "Rig.Math.BreakTransforms",
    "Rig.Math.MakeVectors",
    "Rig.Math.BreakVectors",
};

} // namespace

} // namespace rig_list_part_node_tests_file

namespace rocks::rig_test {

Span<const StringView> ListPartNodeTests() noexcept {
    return rig_list_part_node_tests_file::ListPartNodes;
}

} // namespace rocks::rig_test

namespace rig_list_part_node_tests_file {

TEST(RigListPartNodes_BreakTransforms) {
    RigNodeProbe probe("Rig.Math.BreakTransforms", RigValueType::Float);
    CHECK(probe.Run().failureCount == 0 && probe.Output(0).AsArray().Count() == 0);
    CHECK(probe.Input(0).Resize(2));
    Transform3d& second = probe.Input(0).Values<Transform3d>()[1];
    second = Transform3d(Quatd(0.0, 0.0, 1.0, 0.0), Vec3d(1.0, 2.0, 3.0), Vec3d(4.0, 5.0, 6.0));
    CHECK(probe.Run().failureCount == 0);
    for (uint32 pin = 0; pin < 3; ++pin) {
        CHECK(probe.Output(pin).AsArray().Count() == 2);
    }

    CHECK(probe.Output(0).AsArray().Values<Vec3d>()[0] == Vec3d(0.0, 0.0, 0.0) &&
          probe.Output(0).AsArray().Values<Vec3d>()[1] == second.translation &&
          probe.Output(1).AsArray().Values<Quatd>()[1].z == 1.0 &&
          probe.Output(2).AsArray().Values<Vec3d>()[1] == second.scale);
    // 줄어들면 결과도 줄어든다.
    CHECK(probe.Input(0).Resize(1) && probe.Run().failureCount == 0 &&
          probe.Output(2).AsArray().Count() == 1);
}

TEST(RigListPartNodes_VectorsRoundTrip) {
    RigNodeProbe make("Rig.Math.MakeVectors", RigValueType::Float);
    CHECK(make.Run().failureCount == 0 && make.Output(0).AsArray().Count() == 0);
    constexpr uint32 Counts[] = {2, 3, 1};
    for (uint32 pin = 0; pin < 3; ++pin) {
        CHECK(make.Input(pin).Resize(Counts[pin]));
        for (uint32 index = 0; index < Counts[pin]; ++index) {
            make.Input(pin).Values<double>()[index] = pin * 10.0 + index + 1.0;
        }
    }

    CHECK(make.Run().failureCount == 0);
    const Span<const Vec3d> made = make.Output(0).AsArray().Values<Vec3d>();
    REQUIRE(made.Size() == 3);
    CHECK(made[0] == Vec3d(1.0, 11.0, 21.0) && made[1] == Vec3d(2.0, 12.0, 0.0) &&
          made[2] == Vec3d(0.0, 13.0, 0.0));

    RigNodeProbe split("Rig.Math.BreakVectors", RigValueType::Float);
    CHECK(split.Input(0).Resize(3));
    for (uint32 index = 0; index < 3; ++index) {
        split.Input(0).Values<Vec3d>()[index] = made[index];
    }

    CHECK(split.Run().failureCount == 0);
    constexpr double Expected[3][3] = {{1.0, 2.0, 0.0}, {11.0, 12.0, 13.0}, {21.0, 0.0, 0.0}};
    for (uint32 pin = 0; pin < 3; ++pin) {
        const Span<const double> found = split.Output(pin).AsArray().Values<double>();
        REQUIRE(found.Size() == 3);
        for (uint32 index = 0; index < 3; ++index) {
            CHECK(found[index] == Expected[pin][index]);
        }
    }
}

} // namespace rig_list_part_node_tests_file
