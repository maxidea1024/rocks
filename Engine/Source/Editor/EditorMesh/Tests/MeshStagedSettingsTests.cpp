#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/MeshStagedSettings.h"
#include "MeshDetailsTestSupport.h"

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

// 축소·Polyte 설정 행 테이블의 시험이다(Docs/Design/MeshEditor 18.3·18.7절).
namespace mesh_staged_settings_tests_file {

using namespace mesh_details_test;
using editor::MeshSettingChoice;
using editor::MeshSettingGroup;
using editor::MeshSettingRow;
using editor::MeshSettingRows;
using editor::MeshSettingValues;

namespace {

const MeshSettingRow* FindRow(MeshSettingGroup group, StringView field) noexcept {
    for (const MeshSettingRow& row : MeshSettingRows(group)) {
        if (row.field == field) {
            return &row;
        }
    }

    return nullptr;
}

// value가 고르는 항목의 글이 text인지다.
bool Picks(Span<const MeshSettingChoice> choices, double value, StringView text) noexcept {
    const int32 index = editor::FindMeshSettingChoice(choices, value);
    return index >= 0 && ShowsAs(choices[static_cast<usize>(index)].label, text);
}

} // namespace

// 모든 행이 필드에 이어지고, 쓴 값을 그대로 읽으며, 그 묶음의 값만 바꾼다.
TEST(MeshStagedSettings_RowsMatchFields) {
    constexpr MeshSettingGroup Groups[] = {
        MeshSettingGroup::Reduction, MeshSettingGroup::SkeletalReduction, MeshSettingGroup::Polyte};
    for (const MeshSettingGroup group : Groups) {
        for (const MeshSettingRow& row : MeshSettingRows(group)) {
            CHECK(editor::FindMeshSettingField(group, row) != nullptr);
            CHECK((row.kind == MeshSettingRow::Kind::Choice) == (row.choices != nullptr));
            const MeshSettingValues before;
            MeshSettingValues values;
            const double next = row.get(before) == 1.0 ? 0.0 : 1.0;
            row.set(values, next);
            CHECK(row.get(values) == next);
            CHECK(!editor::AreMeshSettingsEqual(group, values, before));
            for (const MeshSettingGroup other : Groups) {
                CHECK(editor::AreMeshSettingsEqual(other, values, before) == (other != group));
            }
        }
    }
}

// 종료 기준, 명시 tangent, 대체 메시 목표, 모양 지키기가 행을 보이거나 감춘다.
TEST(MeshStagedSettings_ShownRows) {
    MeshSettingValues values;
    const auto shown = [&values](MeshSettingGroup group, StringView field) noexcept {
        const MeshSettingRow* row = FindRow(group, field);
        CHECK(row != nullptr);
        return row != nullptr && editor::IsMeshSettingShown(*row, values);
    };
    using Termination = MeshReductionTermination;
    for (const Termination criterion :
         {Termination::Triangles, Termination::Vertices, Termination::Any}) {
        values.reduction.terminationCriterion = criterion;
        const bool triangles = criterion != Termination::Vertices;
        const bool vertices = criterion != Termination::Triangles;
        CHECK(shown(MeshSettingGroup::Reduction, "percentTriangles") == triangles);
        CHECK(shown(MeshSettingGroup::Reduction, "maxTriangles") == triangles);
        CHECK(shown(MeshSettingGroup::Reduction, "percentVertices") == vertices);
        CHECK(shown(MeshSettingGroup::Reduction, "maxVertices") == vertices);
        CHECK(shown(MeshSettingGroup::Reduction, "baseLod"));
    }

    CHECK(!shown(MeshSettingGroup::Polyte, "tangentPrecision"));
    values.polyte.explicitTangents = true;
    CHECK(shown(MeshSettingGroup::Polyte, "tangentPrecision"));
    CHECK(!shown(MeshSettingGroup::Polyte, "fallbackPercentTriangles"));
    CHECK(!shown(MeshSettingGroup::Polyte, "fallbackRelativeError"));
    values.polyte.fallbackTarget = VirtualGeometryFallbackTarget::PercentTriangles;
    CHECK(shown(MeshSettingGroup::Polyte, "fallbackPercentTriangles"));
    values.polyte.fallbackTarget = VirtualGeometryFallbackTarget::RelativeError;
    CHECK(shown(MeshSettingGroup::Polyte, "fallbackRelativeError"));
    CHECK(!shown(MeshSettingGroup::Polyte, "fallbackPercentTriangles"));

    using Preservation = VirtualGeometryShapePreservation;
    for (const Preservation shape :
         {Preservation::None, Preservation::PreserveArea, Preservation::Voxelize}) {
        values.polyte.shapePreservation = shape;
        for (const StringView field :
             {"numRays", "voxelLevel", "rayBackUp", "separable", "voxelNdf", "voxelOpacity"}) {
            CHECK(shown(MeshSettingGroup::Polyte, field) == (shape == Preservation::Voxelize));
        }
    }
}

// 스킨 메시 축소의 행은 종료 기준마다 UE와 같은 수만 보인다(19.5절 2).
TEST(MeshStagedSettings_SkeletalShownRows) {
    using Termination = SkeletalMeshReductionTermination;

    struct Case {
        Termination criterion;
        // 보이는 수의 행이다(차례대로, 없는 자리는 빈 글).
        StringView rows[2];
    };

    constexpr Case Cases[] = {
        {Termination::Triangles, {"percentTriangles", "maxTrianglesFromPercent"}},
        {Termination::Vertices, {"percentVertices", "maxVerticesFromPercent"}},
        {Termination::TrianglesOrVertices, {"percentTriangles", "percentVertices"}},
        {Termination::AbsoluteTriangles, {"maxTriangles", ""}},
        {Termination::AbsoluteVertices, {"maxVertices", ""}},
        {Termination::AbsoluteTrianglesOrVertices, {"maxTriangles", "maxVertices"}},
    };
    constexpr StringView Always[] = {"terminationCriterion",       "remapMorphTargets",
                                     "maxBonesPerVertex",          "enforceBoneBoundaries",
                                     "mergeCoincidentVertexBones", "lockEdges",
                                     "lockColorBoundaries",        "baseLod"};
    for (const Case& one : Cases) {
        MeshSettingValues values;
        values.skeletalReduction.terminationCriterion = one.criterion;
        usize numbers = 0;
        for (const MeshSettingRow& row : MeshSettingRows(MeshSettingGroup::SkeletalReduction)) {
            bool always = false;
            for (const StringView field : Always) {
                always = always || field == row.field;
            }

            if (!editor::IsMeshSettingShown(row, values)) {
                CHECK(!always);
                continue;
            }

            if (!always) {
                REQUIRE(numbers < 2u);
                CHECK(row.field == one.rows[numbers++]);
            }
        }

        CHECK(numbers == (one.rows[1].IsEmpty() ? 1u : 2u));
    }
}

// 비율은 100을 곱해 보이고, float의 오차가 칸에 나타나지 않는다.
TEST(MeshStagedSettings_Percent) {
    const MeshSettingRow* row = FindRow(MeshSettingGroup::Reduction, "percentTriangles");
    REQUIRE(row != nullptr);
    MeshSettingValues values;
    CHECK(editor::ShownMeshSetting(*row, values) == 100.0);
    editor::StoreMeshSetting(*row, values, 30.0);
    CHECK(values.reduction.percentTriangles == 0.3f);
    CHECK(editor::ShownMeshSetting(*row, values) == 30.0);

    // 스킨 메시의 비율은 저장 값 그대로다.
    row = FindRow(MeshSettingGroup::SkeletalReduction, "percentTriangles");
    REQUIRE(row != nullptr);
    CHECK(editor::ShownMeshSetting(*row, values) == 0.5);
    editor::StoreMeshSetting(*row, values, 0.25);
    CHECK(values.skeletalReduction.percentTriangles == 0.25f);
}

// 콤보 항목의 글과 값이다. 목록에 없는 값은 가장 가까운 항목이고, Auto와 Full은 같은 값일 때만이다.
TEST(MeshStagedSettings_Choices) {
    SystemAllocator allocator;
    const auto list = [](StringView field, Array<MeshSettingChoice>& out) noexcept {
        const MeshSettingRow* row = FindRow(MeshSettingGroup::Polyte, field);
        out.Clear();
        return row != nullptr && row->choices != nullptr && row->choices(out).IsOk();
    };
    Array<MeshSettingChoice> choices(allocator);
    REQUIRE(list("positionPrecision", choices));
    CHECK(choices.Size() == 21u);
    CHECK(Picks(choices.View(), NumericLimits<int32>::Min(), "Auto"));
    CHECK(Picks(choices.View(), -6.0, "64cm"));
    CHECK(Picks(choices.View(), 0.0, "1cm"));
    CHECK(Picks(choices.View(), 4.0, "1/16cm (0.0625cm)"));
    CHECK(Picks(choices.View(), 20.0, "1/8192cm (0.000122cm)"));
    CHECK(Picks(choices.View(), -30.0, "64cm"));

    REQUIRE(list("normalPrecision", choices));
    CHECK(choices.Size() == 12u);
    CHECK(Picks(choices.View(), -1.0, "Auto (8 bits)"));
    CHECK(Picks(choices.View(), 15.0, "15 bits"));
    CHECK(Picks(choices.View(), 2.0, "5 bits"));

    REQUIRE(list("tangentPrecision", choices));
    CHECK(choices.Size() == 10u);
    CHECK(Picks(choices.View(), -1.0, "Auto (7 bits)"));
    CHECK(Picks(choices.View(), 12.0, "12 bits"));

    REQUIRE(list("targetMinimumResidencyInKb", choices));
    CHECK(choices.Size() == 13u);
    CHECK(Picks(choices.View(), 0.0, "Minimal (32KB)"));
    CHECK(Picks(choices.View(), 1024.0, "1MB"));
    CHECK(Picks(choices.View(), 32768.0, "32MB"));
    // UE처럼 목록 사이의 값은 큰 쪽 항목이다.
    CHECK(Picks(choices.View(), 130.0, "256KB") && Picks(choices.View(), 1.0, "32KB"));
    CHECK(Picks(choices.View(), 1000000.0, "32MB"));
    CHECK(Picks(choices.View(), NumericLimits<uint32>::Max(), "Full"));
}

// viewport의 위치 정밀도 글은 콤보와 같고, 콤보 밖의 값은 간격만 적는다.
TEST(MeshStagedSettings_PrecisionText) {
    CHECK(ShowsAs(editor::PolytePositionPrecisionText(-6), "64cm"));
    CHECK(ShowsAs(editor::PolytePositionPrecisionText(0), "1cm"));
    CHECK(ShowsAs(editor::PolytePositionPrecisionText(1), "1/2cm (0.5cm)"));
    CHECK(ShowsAs(editor::PolytePositionPrecisionText(13), "1/8192cm (0.000122cm)"));
    CHECK(ShowsAs(editor::PolytePositionPrecisionText(-7), "128cm"));
    CHECK(ShowsAs(editor::PolytePositionPrecisionText(14), "1/16,384cm"));
}

} // namespace mesh_staged_settings_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
