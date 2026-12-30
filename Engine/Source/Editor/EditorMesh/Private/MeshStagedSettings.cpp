#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshStagedSettings.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Localization/Loc.h>
#include <Mesh/Common/MeshReductionSettings.generated.h>
#include <Mesh/Common/VirtualGeometrySettings.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.generated.h>
#include <Meta/TypeSchema.h>
#include <Object/EditorDisplayText.h>

// 축소·Polyte 설정 행의 테이블이다(Docs/Design/MeshEditor 18.3·18.7·19.5절 — UE
// FMeshReductionSettingsLayout, NaniteLayout.h, FSkeletalMeshReductionSettingsLayout).
namespace rocks::editor {

namespace {

namespace mesh_staged_settings {

using Values = MeshSettingValues;
using Reduction = MeshReductionSettings;
using SkeletalReduction = SkeletalMeshReductionSettings;
using SkeletalTermination = SkeletalMeshReductionTermination;
using Polyte = VirtualGeometrySettings;
using Kind = MeshSettingRow::Kind;

template <auto Group, auto Member>
double Get(const Values& values) noexcept {
    return static_cast<double>(values.*Group.*Member);
}

template <class T>
void Assign(T& target, double value) noexcept {
    target = static_cast<T>(value);
}

void Assign(bool& target, double value) noexcept {
    target = value != 0.0;
}

template <auto Group, auto Member>
void Set(Values& values, double value) noexcept {
    Assign(values.*Group.*Member, value);
}

// 필드 하나의 읽기·쓰기를 채운 행이다.
template <auto Member>
constexpr MeshSettingRow ReductionRow(StringView field, Kind kind) noexcept {
    MeshSettingRow row;
    row.field = field;
    row.kind = kind;
    row.get = &Get<&Values::reduction, Member>;
    row.set = &Set<&Values::reduction, Member>;
    return row;
}

template <auto Member>
constexpr MeshSettingRow SkeletalRow(StringView field, Kind kind) noexcept {
    MeshSettingRow row;
    row.field = field;
    row.kind = kind;
    row.get = &Get<&Values::skeletalReduction, Member>;
    row.set = &Set<&Values::skeletalReduction, Member>;
    return row;
}

template <auto Member>
constexpr MeshSettingRow PolyteRow(StringView field, Kind kind,
                                   const TextLiteral* toolTip = nullptr) noexcept {
    MeshSettingRow row;
    row.field = field;
    row.kind = kind;
    row.get = &Get<&Values::polyte, Member>;
    row.set = &Set<&Values::polyte, Member>;
    row.toolTip = toolTip;
    return row;
}

constexpr MeshSettingRow Number(MeshSettingRow row, ui::NumericKind kind,
                                double scale = 1.0) noexcept {
    row.number = kind;
    row.scale = scale;
    return row;
}

constexpr MeshSettingRow When(MeshSettingRow row, bool (*shown)(const Values&) noexcept) noexcept {
    row.shown = shown;
    return row;
}

constexpr MeshSettingRow
Choose(MeshSettingRow row, Result<void> (*choices)(Array<MeshSettingChoice>&) noexcept) noexcept {
    row.choices = choices;
    return row;
}

// ---- 콤보 항목 ----

constexpr TextLiteral AutoText = Loc("MeshEditor.Details.Polyte.Auto", "Auto");
constexpr TextLiteral AutoBitsText =
    Loc("MeshEditor.Details.Polyte.AutoBits", "Auto ({Count} bits)");
constexpr TextLiteral BitsText = Loc("MeshEditor.Details.Polyte.Bits", "{Count} bits");
constexpr TextLiteral MinimalText =
    Loc("MeshEditor.Details.Polyte.ResidencyMinimal", "Minimal ({Size}KB)");
constexpr TextLiteral FullText = Loc("MeshEditor.Details.Polyte.ResidencyFull", "Full");

// 위치 정밀도 2^-n cm의 소수 글이다(유효 숫자 셋 — UE %.3g).
constexpr StringView CentimeterFractions[] = {
    "1/2cm (0.5cm)",         "1/4cm (0.25cm)",        "1/8cm (0.125cm)",
    "1/16cm (0.0625cm)",     "1/32cm (0.0313cm)",     "1/64cm (0.0156cm)",
    "1/128cm (0.00781cm)",   "1/256cm (0.00391cm)",   "1/512cm (0.00195cm)",
    "1/1024cm (0.000977cm)", "1/2048cm (0.000488cm)", "1/4096cm (0.000244cm)",
    "1/8192cm (0.000122cm)"};
constexpr StringView Centimeters[] = {"64cm", "32cm", "16cm", "8cm", "4cm", "2cm", "1cm"};
constexpr TextLiteral CoarseGridText = Loc("MeshEditor.Details.Polyte.CoarseGrid", "{Size}cm");
constexpr TextLiteral FineGridText = Loc("MeshEditor.Details.Polyte.FineGrid", "1/{Size}cm");
constexpr StringView ResidencySizes[] = {"32KB", "64KB", "128KB", "256KB", "512KB", "1MB",
                                         "2MB",  "4MB",  "8MB",   "16MB",  "32MB"};
constexpr int32 PositionPrecisionMin = -6;
constexpr uint32 ResidencyMinKb = 32;
constexpr int32 AutoNormalBits = 8;
constexpr int32 NormalBitsMin = 5;
constexpr int32 NormalBitsMax = 15;
constexpr int32 AutoTangentBits = 7;
constexpr int32 TangentBitsMin = 4;
constexpr int32 TangentBitsMax = 12;
constexpr double AutoBitsValue = -1.0;
// 올려 고르는 항목이 저장 값보다 작을 때 더하는 거리다. uint32 값 사이의 거리보다 크다.
constexpr double RoundUpPenalty = 1.0e12;

Result<void> AddChoice(Array<MeshSettingChoice>& out, double value, Text&& label,
                       bool exact = false) noexcept {
    MeshSettingChoice choice;
    choice.value = value;
    choice.label = Move(label);
    choice.exact = exact;
    return out.TryPushBack(Move(choice));
}

template <class E>
Result<void> ListEnum(Array<MeshSettingChoice>& out) noexcept {
    const EnumSchema& schema = GeneratedType<E>::Schema();
    for (usize index = 0; index < schema.values.Size(); ++index) {
        auto label = EnumeratorDisplayName(schema, index);
        if (!label) {
            return Result<void>::Failure(label.Error());
        }

        if (auto added = AddChoice(out, static_cast<double>(schema.values[index].value),
                                   Move(label.Value()));
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> ListPosition(Array<MeshSettingChoice>& out) noexcept {
    auto added =
        AddChoice(out, static_cast<double>(NumericLimits<int32>::Min()), Text(AutoText), true);
    int32 precision = PositionPrecisionMin;
    const Span<const StringView> parts[] = {Centimeters, CentimeterFractions};
    for (const Span<const StringView>& labels : parts) {
        for (usize index = 0; added && index < labels.Size(); ++index) {
            added =
                AddChoice(out, static_cast<double>(precision++), Text::FromValue(labels[index]));
        }
    }

    return added;
}

Result<void> ListBits(Array<MeshSettingChoice>& out, int32 automatic, int32 low,
                      int32 high) noexcept {
    auto added = AddChoice(out, AutoBitsValue, AutoBitsText.Format({{"Count", automatic}}), true);
    for (int32 bits = low; added && bits <= high; ++bits) {
        added = AddChoice(out, static_cast<double>(bits), BitsText.Format({{"Count", bits}}));
    }

    return added;
}

Result<void> ListNormalBits(Array<MeshSettingChoice>& out) noexcept {
    return ListBits(out, AutoNormalBits, NormalBitsMin, NormalBitsMax);
}

Result<void> ListTangentBits(Array<MeshSettingChoice>& out) noexcept {
    return ListBits(out, AutoTangentBits, TangentBitsMin, TangentBitsMax);
}

Result<void> ListResidency(Array<MeshSettingChoice>& out) noexcept {
    auto added = AddChoice(out, 0.0, MinimalText.Format({{"Size", ResidencyMinKb}}), true);
    uint32 size = ResidencyMinKb;
    for (const StringView label : ResidencySizes) {
        if (added) {
            added = AddChoice(out, static_cast<double>(size), Text::FromValue(label));
            if (added) {
                out[out.Size() - 1].roundsUp = true;
            }
        }

        size *= 2;
    }

    return added ? AddChoice(out, static_cast<double>(NumericLimits<uint32>::Max()), Text(FullText),
                             true)
                 : Move(added);
}

// ---- 보이는 때 ----

bool UsesTriangles(const Values& values) noexcept {
    return values.reduction.terminationCriterion != MeshReductionTermination::Vertices;
}

bool UsesVertices(const Values& values) noexcept {
    return values.reduction.terminationCriterion != MeshReductionTermination::Triangles;
}

// 스킨 메시의 종료 기준이 first나 second인지다.
template <SkeletalTermination First, SkeletalTermination Second = First>
bool EndsBy(const Values& values) noexcept {
    const SkeletalTermination now = values.skeletalReduction.terminationCriterion;
    return now == First || now == Second;
}

bool HasTangents(const Values& values) noexcept {
    return values.polyte.explicitTangents;
}

bool TargetsPercent(const Values& values) noexcept {
    return values.polyte.fallbackTarget == VirtualGeometryFallbackTarget::PercentTriangles;
}

bool TargetsError(const Values& values) noexcept {
    return values.polyte.fallbackTarget == VirtualGeometryFallbackTarget::RelativeError;
}

bool Voxelizes(const Values& values) noexcept {
    return values.polyte.shapePreservation == VirtualGeometryShapePreservation::Voxelize;
}

// ---- 툴팁 ----

constexpr TextLiteral PositionToolTipText =
    Loc("MeshEditor.Details.Polyte.PositionToolTip", "Precision of vertex positions.");
constexpr TextLiteral NormalToolTipText =
    Loc("MeshEditor.Details.Polyte.NormalToolTip", "Precision of vertex normals.");
constexpr TextLiteral TangentToolTipText =
    Loc("MeshEditor.Details.Polyte.TangentToolTip", "Precision of vertex tangents.");
constexpr TextLiteral ResidencyToolTipText =
    Loc("MeshEditor.Details.Polyte.ResidencyToolTip",
        "How much of the mesh always stays in memory. The rest is streamed. Higher values use more "
        "memory but reduce pop-in while streaming.");
constexpr TextLiteral KeepToolTipText =
    Loc("MeshEditor.Details.Polyte.KeepToolTip",
        "Percentage of triangles to keep. Reduce it to save disk space.");
constexpr TextLiteral TrimToolTipText =
    Loc("MeshEditor.Details.Polyte.TrimToolTip",
        "Removes all detail with less than this error, relative to the size of the mesh. Increase "
        "it to save disk space.");
constexpr TextLiteral FallbackPercentToolTipText =
    Loc("MeshEditor.Details.Polyte.FallbackPercentToolTip",
        "The fallback mesh keeps no more than this percentage of triangles. It is used wherever "
        "the full detail Polyte data cannot be, including platforms without Polyte rendering.");
constexpr TextLiteral FallbackErrorToolTipText =
    Loc("MeshEditor.Details.Polyte.FallbackErrorToolTip",
        "The fallback mesh is reduced until it reaches this error, relative to the size of the "
        "mesh. It is used wherever the full detail Polyte data cannot be, including platforms "
        "without Polyte rendering.");
constexpr TextLiteral ShapeToolTipText =
    Loc("MeshEditor.Details.Polyte.ShapeToolTip",
        "How distant levels keep the shape of the mesh. Voxelize suits foliage and other meshes "
        "made of many separate pieces, not meshes with large connected surfaces. Distant voxels "
        "do not follow World Position Offset, so animate wind with bones instead.");
constexpr TextLiteral RaysToolTipText =
    Loc("MeshEditor.Details.Polyte.RaysToolTip",
        "Rays traced per voxel to measure how much it covers. Rounded up to a multiple of 16, at "
        "most 1024. With 1 ray, coverage is not measured.");
constexpr TextLiteral VoxelLevelToolTipText =
    Loc("MeshEditor.Details.Polyte.VoxelLevelToolTip",
        "Levels from this one on are always voxels. 0 picks the better of triangles and voxels "
        "for every level.");
constexpr TextLiteral RayBackUpToolTipText =
    Loc("MeshEditor.Details.Polyte.RayBackUpToolTip",
        "How far behind the voxel each ray starts, in voxel sizes. Rays blocked before they reach "
        "the voxel are not counted.");
constexpr TextLiteral SeparableToolTipText =
    Loc("MeshEditor.Details.Polyte.SeparableToolTip",
        "Traces rays only along the three axes. Suits meshes made of axis-aligned walls.");
constexpr TextLiteral VoxelNdfToolTipText = Loc("MeshEditor.Details.Polyte.VoxelNdfToolTip",
                                                "Stores how the normals spread in each voxel.");
constexpr TextLiteral VoxelOpacityToolTipText =
    Loc("MeshEditor.Details.Polyte.VoxelOpacityToolTip",
        "Stores how much each voxel covers instead of matching it with the number of voxels.");
constexpr TextLiteral DisplacementUvToolTipText =
    Loc("MeshEditor.Details.Polyte.DisplacementUvToolTip",
        "The UV channel used to sample displacement maps.");

constexpr double PercentScale = 100.0;

constexpr MeshSettingRow ReductionRows[] = {
    Choose(ReductionRow<&Reduction::terminationCriterion>("terminationCriterion", Kind::Choice),
           &ListEnum<MeshReductionTermination>),
    When(Number(ReductionRow<&Reduction::percentTriangles>("percentTriangles", Kind::Number),
                ui::NumericKind::Float, PercentScale),
         &UsesTriangles),
    When(Number(ReductionRow<&Reduction::maxTriangles>("maxTriangles", Kind::Number),
                ui::NumericKind::UInt32),
         &UsesTriangles),
    When(Number(ReductionRow<&Reduction::percentVertices>("percentVertices", Kind::Number),
                ui::NumericKind::Float, PercentScale),
         &UsesVertices),
    When(Number(ReductionRow<&Reduction::maxVertices>("maxVertices", Kind::Number),
                ui::NumericKind::UInt32),
         &UsesVertices),
    ReductionRow<&Reduction::weldingThreshold>("weldingThreshold", Kind::Number),
    Number(ReductionRow<&Reduction::baseLod>("baseLod", Kind::Number), ui::NumericKind::Int32),
};

// 비율은 0–1로 보인다(UE 스킨 메시와 같다). 결과에 효과가 없는 volumeImportance와
// improveTrianglesForCloth에는 행이 없다.
constexpr MeshSettingRow SkeletalReductionRows[] = {
    Choose(
        SkeletalRow<&SkeletalReduction::terminationCriterion>("terminationCriterion", Kind::Choice),
        &ListEnum<SkeletalTermination>),
    When(SkeletalRow<&SkeletalReduction::percentTriangles>("percentTriangles", Kind::Number),
         &EndsBy<SkeletalTermination::Triangles, SkeletalTermination::TrianglesOrVertices>),
    When(SkeletalRow<&SkeletalReduction::percentVertices>("percentVertices", Kind::Number),
         &EndsBy<SkeletalTermination::Vertices, SkeletalTermination::TrianglesOrVertices>),
    When(Number(SkeletalRow<&SkeletalReduction::maxTriangles>("maxTriangles", Kind::Number),
                ui::NumericKind::UInt32),
         &EndsBy<SkeletalTermination::AbsoluteTriangles,
                 SkeletalTermination::AbsoluteTrianglesOrVertices>),
    When(Number(SkeletalRow<&SkeletalReduction::maxVertices>("maxVertices", Kind::Number),
                ui::NumericKind::UInt32),
         &EndsBy<SkeletalTermination::AbsoluteVertices,
                 SkeletalTermination::AbsoluteTrianglesOrVertices>),
    When(Number(SkeletalRow<&SkeletalReduction::maxTrianglesFromPercent>("maxTrianglesFromPercent",
                                                                         Kind::Number),
                ui::NumericKind::UInt32),
         &EndsBy<SkeletalTermination::Triangles>),
    When(Number(SkeletalRow<&SkeletalReduction::maxVerticesFromPercent>("maxVerticesFromPercent",
                                                                        Kind::Number),
                ui::NumericKind::UInt32),
         &EndsBy<SkeletalTermination::Vertices>),
    SkeletalRow<&SkeletalReduction::remapMorphTargets>("remapMorphTargets", Kind::Check),
    Number(SkeletalRow<&SkeletalReduction::maxBonesPerVertex>("maxBonesPerVertex", Kind::Number),
           ui::NumericKind::Int32),
    SkeletalRow<&SkeletalReduction::enforceBoneBoundaries>("enforceBoneBoundaries", Kind::Check),
    SkeletalRow<&SkeletalReduction::mergeCoincidentVertexBones>("mergeCoincidentVertexBones",
                                                                Kind::Check),
    SkeletalRow<&SkeletalReduction::lockEdges>("lockEdges", Kind::Check),
    SkeletalRow<&SkeletalReduction::lockColorBoundaries>("lockColorBoundaries", Kind::Check),
    Number(SkeletalRow<&SkeletalReduction::baseLod>("baseLod", Kind::Number),
           ui::NumericKind::Int32),
};

constexpr MeshSettingRow PolyteRows[] = {
    PolyteRow<&Polyte::enabled>("enabled", Kind::Check),
    PolyteRow<&Polyte::explicitTangents>("explicitTangents", Kind::Check),
    PolyteRow<&Polyte::lerpUvs>("lerpUvs", Kind::Check),
    Choose(PolyteRow<&Polyte::positionPrecision>("positionPrecision", Kind::Choice,
                                                 &PositionToolTipText),
           &ListPosition),
    Choose(PolyteRow<&Polyte::normalPrecision>("normalPrecision", Kind::Choice, &NormalToolTipText),
           &ListNormalBits),
    When(Choose(PolyteRow<&Polyte::tangentPrecision>("tangentPrecision", Kind::Choice,
                                                     &TangentToolTipText),
                &ListTangentBits),
         &HasTangents),
    Choose(PolyteRow<&Polyte::targetMinimumResidencyInKb>("targetMinimumResidencyInKb",
                                                          Kind::Choice, &ResidencyToolTipText),
           &ListResidency),
    Number(PolyteRow<&Polyte::keepPercentTriangles>("keepPercentTriangles", Kind::Number,
                                                    &KeepToolTipText),
           ui::NumericKind::Float, PercentScale),
    PolyteRow<&Polyte::trimRelativeError>("trimRelativeError", Kind::Number, &TrimToolTipText),
    Choose(PolyteRow<&Polyte::generateFallback>("generateFallback", Kind::Choice),
           &ListEnum<VirtualGeometryFallbackMode>),
    Choose(PolyteRow<&Polyte::fallbackTarget>("fallbackTarget", Kind::Choice),
           &ListEnum<VirtualGeometryFallbackTarget>),
    When(Number(PolyteRow<&Polyte::fallbackPercentTriangles>(
                    "fallbackPercentTriangles", Kind::Number, &FallbackPercentToolTipText),
                ui::NumericKind::Float, PercentScale),
         &TargetsPercent),
    When(PolyteRow<&Polyte::fallbackRelativeError>("fallbackRelativeError", Kind::Number,
                                                   &FallbackErrorToolTipText),
         &TargetsError),
    Number(PolyteRow<&Polyte::displacementUvChannel>("displacementUvChannel", Kind::Number,
                                                     &DisplacementUvToolTipText),
           ui::NumericKind::Int32),
    PolyteRow<&Polyte::maxEdgeLengthFactor>("maxEdgeLengthFactor", Kind::Number),
    Choose(
        PolyteRow<&Polyte::shapePreservation>("shapePreservation", Kind::Choice, &ShapeToolTipText),
        &ListEnum<VirtualGeometryShapePreservation>),
    When(Number(PolyteRow<&Polyte::numRays>("numRays", Kind::Number, &RaysToolTipText),
                ui::NumericKind::Int32),
         &Voxelizes),
    When(Number(PolyteRow<&Polyte::voxelLevel>("voxelLevel", Kind::Number, &VoxelLevelToolTipText),
                ui::NumericKind::Int32),
         &Voxelizes),
    When(PolyteRow<&Polyte::rayBackUp>("rayBackUp", Kind::Number, &RayBackUpToolTipText),
         &Voxelizes),
    When(PolyteRow<&Polyte::separable>("separable", Kind::Check, &SeparableToolTipText),
         &Voxelizes),
    When(PolyteRow<&Polyte::voxelNdf>("voxelNdf", Kind::Check, &VoxelNdfToolTipText), &Voxelizes),
    When(PolyteRow<&Polyte::voxelOpacity>("voxelOpacity", Kind::Check, &VoxelOpacityToolTipText),
         &Voxelizes),
};

static_assert(sizeof(ReductionRows) / sizeof(ReductionRows[0]) <= MeshSettingMaxRows);
static_assert(sizeof(SkeletalReductionRows) / sizeof(SkeletalReductionRows[0]) <=
              MeshSettingMaxRows);
static_assert(sizeof(PolyteRows) / sizeof(PolyteRows[0]) <= MeshSettingMaxRows);

// 비율 칸이 보이는 소수 자리다(10^4).
constexpr double ScaledRounding = 10000.0;

} // namespace mesh_staged_settings

} // namespace

Span<const MeshSettingRow> MeshSettingRows(MeshSettingGroup group) noexcept {
    using namespace mesh_staged_settings;
    switch (group) {
    case MeshSettingGroup::Reduction:
        return ReductionRows;
    case MeshSettingGroup::SkeletalReduction:
        return SkeletalReductionRows;
    case MeshSettingGroup::Polyte:
        break;
    }

    return PolyteRows;
}

const TypeSchema& MeshSettingSchema(MeshSettingGroup group) noexcept {
    switch (group) {
    case MeshSettingGroup::Reduction:
        return GeneratedType<MeshReductionSettings>::Schema();
    case MeshSettingGroup::SkeletalReduction:
        return GeneratedType<SkeletalMeshReductionSettings>::Schema();
    case MeshSettingGroup::Polyte:
        break;
    }

    return GeneratedType<VirtualGeometrySettings>::Schema();
}

const FieldSchema* FindMeshSettingField(MeshSettingGroup group,
                                        const MeshSettingRow& row) noexcept {
    for (const FieldSchema& schema : MeshSettingSchema(group).fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == row.field) {
            return &schema;
        }
    }

    return nullptr;
}

bool IsMeshSettingShown(const MeshSettingRow& row, const MeshSettingValues& values) noexcept {
    return row.shown == nullptr || row.shown(values);
}

double ShownMeshSetting(const MeshSettingRow& row, const MeshSettingValues& values) noexcept {
    using mesh_staged_settings::ScaledRounding;
    const double value = row.get(values);
    return row.scale == 1.0 ? value
                            : math::Round(value * row.scale * ScaledRounding) / ScaledRounding;
}

void StoreMeshSetting(const MeshSettingRow& row, MeshSettingValues& values, double shown) noexcept {
    row.set(values, shown / row.scale);
}

int32 FindMeshSettingChoice(Span<const MeshSettingChoice> choices, double value) noexcept {
    int32 nearest = -1;
    double best = 0.0;
    for (usize index = 0; index < choices.Size(); ++index) {
        const bool below = choices[index].roundsUp && choices[index].value < value;
        const double distance = math::Abs(choices[index].value - value) +
                                (below ? mesh_staged_settings::RoundUpPenalty : 0.0);
        if (choices[index].exact ? distance == 0.0 : nearest < 0 || distance < best) {
            nearest = static_cast<int32>(index);
            best = distance;
        }
    }

    return nearest;
}

Text PolytePositionPrecisionText(int32 precision) noexcept {
    using namespace mesh_staged_settings;
    constexpr int32 CoarseCount = static_cast<int32>(sizeof(Centimeters) / sizeof(Centimeters[0]));
    constexpr int32 Total = CoarseCount + static_cast<int32>(sizeof(CentimeterFractions) /
                                                             sizeof(CentimeterFractions[0]));
    if (precision >= PositionPrecisionMin && precision < PositionPrecisionMin + Total) {
        const int32 index = precision - PositionPrecisionMin;
        return Text::FromValue(index < CoarseCount ? Centimeters[index]
                                                   : CentimeterFractions[index - CoarseCount]);
    }

    // 쿠킹이 쓰는 정밀도는 -20-43이다. 그 밖의 값은 잘라 적는다.
    constexpr int32 MaxShift = 62;
    const int32 shift = math::Clamp(precision, -MaxShift, MaxShift);
    const TextLiteral& pattern = shift < 0 ? CoarseGridText : FineGridText;
    return pattern.Format({{"Size", int64{1} << math::Abs(shift)}});
}

bool AreMeshSettingsEqual(MeshSettingGroup group, const MeshSettingValues& left,
                          const MeshSettingValues& right) noexcept {
    switch (group) {
    case MeshSettingGroup::Reduction:
        return AreMeshReductionSettingsEqual(left.reduction, right.reduction);
    case MeshSettingGroup::SkeletalReduction:
        return AreSkeletalMeshReductionSettingsEqual(left.skeletalReduction,
                                                     right.skeletalReduction);
    case MeshSettingGroup::Polyte:
        break;
    }

    return AreVirtualGeometrySettingsEqual(left.polyte, right.polyte);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
