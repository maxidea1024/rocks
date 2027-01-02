#include <UnrealExchange/ExchangeAnimMontageSettings.h>

#include "ExchangeMeshSettingTables.h"

// 애니메이션 컴포지션 설정 번역 표다(Docs/Design/UnrealExchange 21.6절).

namespace rocks {

namespace exchange_anim_montage_settings {

using namespace exchange_detail;
using Kind = ExchangeSettingKind;

// UE EAlphaBlendOption(AlphaBlend.h) → BlendEasing.
constexpr ExchangeSettingRow EasingValues[] = {
    EnumValue("Linear", "Linear"),
    EnumValue("Cubic", "Cubic"),
    EnumValue("HermiteCubic", "Hermite"),
    EnumValue("Sinusoidal", "Sinusoidal"),
    EnumValue("QuadraticInOut", "QuadraticInOut"),
    EnumValue("CubicInOut", "CubicInOut"),
    EnumValue("QuarticInOut", "QuarticInOut"),
    EnumValue("QuinticInOut", "QuinticInOut"),
    EnumValue("CircularIn", "CircularIn"),
    EnumValue("CircularOut", "CircularOut"),
    EnumValue("CircularInOut", "CircularInOut"),
    EnumValue("ExpIn", "ExponentialIn"),
    EnumValue("ExpOut", "ExponentialOut"),
    EnumValue("ExpInOut", "ExponentialInOut"),
    EnumValue("Custom", "Custom"),
};

// UE EMontageBlendMode(AnimMontage.h) → CompositionBlendMode.
constexpr ExchangeSettingRow BlendModeValues[] = {
    EnumValue("Standard", "Standard"),
    EnumValue("Inertialization", "Inertial"),
};

// UE FAlphaBlend(AlphaBlend.h) → AnimationCompositionBlend.
constexpr ExchangeSettingRow BlendMembers[] = {
    Row("CustomCurve", Kind::Reference),
    Row("BlendTime"),
    StructRow("BlendOption", Kind::EnumMap, EasingValues),
};

// 21.6절 표다(행 번호 = 배열 번호 — ExchangeAnimMontageSettingRow).
constexpr ExchangeSettingRow AnimMontageRows[] = {
    // 0–8: 명세로 옮김(값은 코드가 번역 문서에서 읽는다). TimeStretchCurveName은 그 이름의 커브가
    // 있을 때만 옮긴다.
    Row("Skeleton", Kind::Reference),
    StructRow("BlendIn", Kind::Struct, BlendMembers),
    StructRow("BlendOut", Kind::Struct, BlendMembers),
    Row("BlendOutTriggerTime"),
    Row("bEnableAutoBlendOut"),
    Row("RateScale"),
    Row("TimeStretchCurveName"),
    StructRow("BlendModeIn", Kind::EnumMap, BlendModeValues),
    StructRow("BlendModeOut", Kind::EnumMap, BlendModeValues),
    // 9–10: 코드가 덤프 원문의 경로에서 프로필 이름을 읽는다(21.8절).
    Row("BlendProfileIn", Kind::Ignore),
    Row("BlendProfileOut", Kind::Ignore),
    // 11–25: SyncSlotIndex 말고는 설정이 아님(data가 정본·파생·편집기·AnimMontage가 쓰지 않는 값).
    Row("CompositeSections", Kind::Ignore),
    // 구운 표식이다. 함께 든 굽기 설정은 코드가 덤프 원문에서 보고 경고만 낸다.
    Row("TimeStretchCurve", Kind::Ignore),
    Row("RootMotionRootLock", Kind::Ignore),
    Row("bLoop", Kind::Ignore),
    // 명세로 옮김. SyncGroup이 있을 때만 쓴다.
    Row("SyncSlotIndex"),
    Row("MarkerData", Kind::Ignore),
    Row("BranchingPointMarkers", Kind::Ignore),
    Row("BranchingPointStateNotifyIndices", Kind::Ignore),
    Row("CommonTargetFrameRate", Kind::Ignore),
    Row("SequenceLength", Kind::Ignore),
    Row("PreviewBasePose", Kind::Ignore),
    Row("PreviewPoseAsset", Kind::Ignore),
    Row("PreviewSkeletalMesh", Kind::Ignore),
    Row("AssetUserData", Kind::Ignore),
    Row("ThumbnailInfo", Kind::Ignore),
    // 26: 명세로 옮김.
    Row("SyncGroup"),
    // 27–29: Rocks 필드가 없다(UE 기본값 — UAnimMontage 생성자).
    UnsupportedRow("bEnableRootMotionTranslation", "false"),
    UnsupportedRow("bEnableRootMotionRotation", "false"),
    UnsupportedRow("MetaData", "[]"),
    // 30–31: 코드가 덤프 원문에서 부모와 바꿀 클립을 읽는다(21.9절).
    Row("ParentAsset", Kind::Ignore),
    Row("AssetMappingTable", Kind::Ignore),
};

static_assert(sizeof(AnimMontageRows) / sizeof(AnimMontageRows[0]) ==
                  ExchangeAnimMontageSettingRowCount,
              "AnimMontage setting rows must match ExchangeAnimMontageSettingRowCount");

} // namespace exchange_anim_montage_settings

Span<const ExchangeSettingRow> ExchangeAnimMontageSettingRows() noexcept {
    using namespace exchange_anim_montage_settings;
    return Span<const ExchangeSettingRow>(AnimMontageRows);
}

} // namespace rocks
