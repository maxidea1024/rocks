#pragma once

#include <UnrealExchange/ExchangeSettings.h>

// 애니메이션 블렌드 설정 번역 표다(Docs/Design/UnrealExchange 23.6절). UBlendSpace와 그 하위 클래스
// 셋의 덤프(settings)의 최상위 키마다 행 하나다. 경고 detail은 이 표의 행 번호다.
namespace rocks {

// 표의 행 수다(명세로 옮김 16, 코드가 봄 6, 버림 3, Rocks 필드 없음 4).
inline constexpr usize ExchangeBlendSpaceSettingRowCount = 29;

// 코드가 번호로 가리키는 행이다. SampleData와 AnalysisProperties는 덤프에 없고(정본은
// data.samples와 data.analysis) 경고의 detail로만 쓴다.
enum class ExchangeBlendSpaceSettingRow : uint32 {
    Skeleton = 0,
    BlendParameters = 1,
    InterpolationParam = 2,
    AxisToScaleAnimation = 3,
    ScaleAnimation = 4,
    WeightSpeed = 5,
    WeightEaseInOut = 6,
    MeshSpaceBlending = 7,
    PerBoneBlendMode = 8,
    ManualPerBoneOverrides = 9,
    InterpolateUsingGrid = 10,
    TriangulationDirection = 11,
    NotifyTriggerMode = 12,
    Loop = 13,
    MarkerBasedSync = 14,
    MatchSyncPhases = 15,
    PerBoneBlendProfile = 16,
    SampleData = 17,
    MirrorDataTable = 18,
    PreviewSkeletalMesh = 19,
    PreviewBasePose = 20,
    AnalysisProperties = 21
};

ROCKS_UNREALEXCHANGE_API Span<const ExchangeSettingRow> ExchangeBlendSpaceSettingRows() noexcept;

} // namespace rocks
