#include <UnrealExchange/ExchangeBlendSpaceSettings.h>

#include "ExchangeMeshSettingTables.h"

// 애니메이션 블렌드 설정 번역 표다(Docs/Design/UnrealExchange 23.6절).

namespace rocks {

namespace exchange_blend_space_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// 재생 속도를 맞추는 축을 정하는 프로퍼티가 1차원과 2차원에서 다르다. 1차원은 UE도
// AxisToScaleAnimation을 보지 않는다(UBlendSpace1D::GetAxisToScale).
constexpr uint32 OneAxisClasses = ExchangeClassBit(ExchangeClass::BlendSpace1D) |
                                  ExchangeClassBit(ExchangeClass::AimOffsetBlendSpace1D);
constexpr uint32 TwoAxisClasses = ExchangeClassBit(ExchangeClass::BlendSpace) |
                                  ExchangeClassBit(ExchangeClass::AimOffsetBlendSpace);

// 행을 classes의 출력에서만 쓰게 한다.
constexpr ExchangeSettingRow Only(uint32 classes, ExchangeSettingRow row) noexcept {
    row.classes = classes;
    return row;
}

// UE EFilterInterpolationType(EngineTypes.h) → AnimationBlendSmoothing.
constexpr ExchangeSettingRow SmoothingValues[] = {
    EnumValue("BSIT_Average", "Average"),
    EnumValue("BSIT_Linear", "Linear"),
    EnumValue("BSIT_Cubic", "Cubic"),
    EnumValue("BSIT_EaseInOut", "EaseInOut"),
    EnumValue("BSIT_ExponentialDecay", "Exponential"),
    EnumValue("BSIT_SpringDamper", "Spring"),
};

// UE EBlendSpaceAxis(BlendSpace.h) → AnimationBlendRateAxis.
constexpr ExchangeSettingRow RateAxisValues[] = {
    EnumValue("BSA_None", "None"),
    EnumValue("BSA_X", "First"),
    EnumValue("BSA_Y", "Second"),
};

// UE ENotifyTriggerMode(BlendSpace.h) → AnimationBlendEventMode.
constexpr ExchangeSettingRow EventModeValues[] = {
    EnumValue("AllAnimations", "AllSamples"),
    EnumValue("HighestWeightedAnimation", "HighestWeight"),
    EnumValue("None", "None"),
};

// UE EPreferredTriangulationDirection(BlendSpace.h) → AnimationBlendDiagonal.
constexpr ExchangeSettingRow DiagonalValues[] = {
    EnumValue("None", "None"),
    EnumValue("Tangential", "Tangential"),
    EnumValue("Radial", "Radial"),
};

// UE FBlendParameter(BlendSpace.h) → AnimationBlendAxis의 범위와 눈금.
constexpr ExchangeSettingRow AxisMembers[] = {
    Row("DisplayName"), Row("Min"),         Row("Max"),
    Row("GridNum"),     Row("bSnapToGrid"), Row("bWrapInput"),
};

// UE FInterpolationParameter(BlendSpace.h) → AnimationBlendAxis의 완화.
constexpr ExchangeSettingRow SmoothingMembers[] = {
    Row("InterpolationTime"),
    Row("DampingRatio"),
    Row("MaxSpeed"),
    StructRow("InterpolationType", Kind::EnumMap, SmoothingValues),
};

// UE FBoneReference(BoneReference.h)다.
constexpr ExchangeSettingRow BoneReferenceMembers[] = {
    Row("BoneName"),
};

// UE FPerBoneInterpolation(BlendSpace.h) → AnimationBlendBoneSpeed.
constexpr ExchangeSettingRow BoneSpeedMembers[] = {
    StructRow("BoneReference", Kind::Struct, BoneReferenceMembers),
    Row("InterpolationSpeedPerSec"),
};

// 23.6절 표다(행 번호 = 배열 번호 — ExchangeBlendSpaceSettingRow).
constexpr ExchangeSettingRow BlendSpaceRows[] = {
    // 0–15: 명세로 옮김(값은 코드가 번역 문서에서 읽는다). PerBoneBlendMode는 9와 16 가운데 쓸 것을
    // 고른다.
    Row("Skeleton", Kind::Reference),
    StructRow("BlendParameters", Kind::StructArray, AxisMembers),
    StructRow("InterpolationParam", Kind::StructArray, SmoothingMembers),
    Only(TwoAxisClasses, StructRow("AxisToScaleAnimation", Kind::EnumMap, RateAxisValues)),
    Only(OneAxisClasses, Row("bScaleAnimation")),
    Row("TargetWeightInterpolationSpeedPerSec"),
    Row("bTargetWeightInterpolationEaseInOut"),
    Row("bAllowMeshSpaceBlending"),
    Row("PerBoneBlendMode"),
    StructRow("ManualPerBoneOverrides", Kind::StructArray, BoneSpeedMembers),
    Row("bInterpolateUsingGrid"),
    StructRow("PreferredTriangulationDirection", Kind::EnumMap, DiagonalValues),
    StructRow("NotifyTriggerMode", Kind::EnumMap, EventModeValues),
    Row("bLoop"),
    Row("bAllowMarkerBasedSync"),
    Row("bShouldMatchSyncPhases"),
    // 16–21: 코드가 덤프 원문과 data에서 본다(프로필 이름은 경로에서 읽고, 반전 표는 반전하는
    // 표본이 있을 때만 알리고, 미리 보기 에셋은 없어도 된다).
    Row("PerBoneBlendProfile", Kind::Ignore),
    Row("SampleData", Kind::Ignore),
    Row("MirrorDataTable", Kind::Ignore),
    Row("PreviewSkeletalMesh", Kind::Ignore),
    Row("PreviewBasePose", Kind::Ignore),
    Row("AnalysisProperties", Kind::Ignore),
    // 22–24: 설정이 아님(편집기가 쓰는 값).
    Row("PreviewPoseAsset", Kind::Ignore),
    Row("AssetUserData", Kind::Ignore),
    Row("ThumbnailInfo", Kind::Ignore),
    // 25–28: Rocks 필드가 없다(UE 기본값).
    UnsupportedRow("bUseLegacySamplePointAnimationLengthCalculations", "false"),
    UnsupportedRow("MetaData", "[]"),
    UnsupportedRow("ParentAsset", "null"),
    UnsupportedRow("AssetMappingTable", "null"),
};

static_assert(sizeof(BlendSpaceRows) / sizeof(BlendSpaceRows[0]) ==
                  ExchangeBlendSpaceSettingRowCount,
              "BlendSpace setting rows must match ExchangeBlendSpaceSettingRowCount");

} // namespace exchange_blend_space_settings

Span<const ExchangeSettingRow> ExchangeBlendSpaceSettingRows() noexcept {
    using namespace exchange_blend_space_settings;
    return Span<const ExchangeSettingRow>(BlendSpaceRows);
}

} // namespace rocks
