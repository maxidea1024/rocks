#pragma once

#include <Animation/AnimationDiagnostic.h>
#include <Animation/Blend/AnimationBlend.h>

// 애니메이션 블렌드 검증이다(Docs/Design/AnimationBlend 3.2절). 임포트, 쿠킹, 로드, 편집기가 같은
// 함수를 쓴다. 저장은 막지 않는다.
namespace rocks {

// 표본 수의 상한이다(삼각 분할 비용).
inline constexpr uint32 AnimationBlendMaxSamples = 256;

// 격자 보간을 쓸 때 축 하나의 눈금 수 상한이다. 격자점을 모두 미리 계산한다.
inline constexpr uint32 AnimationBlendMaxGridDivisions = 64;

// 모든 축에서 값의 차이가 이 값 이하인 두 표본은 같은 위치다(축 값 — UE와 같다).
inline constexpr float AnimationBlendSamePositionTolerance = 1.0e-4f;

// 범위로 나눈 좌표에서 0으로 보는 차이다.
inline constexpr double AnimationBlendNormalizedTolerance = 1.0e-5;

// "클립 길이 이하"를 비교할 때 받아 주는 초과(초)다. 저장 시간은 float, 길이는 double이다.
inline constexpr double AnimationBlendTimeTolerance = 1.0e-4;

// 진단이 위치를 가리키지 않을 때의 번호다.
inline constexpr uint32 AnimationBlendNoIndex = NumericLimits<uint32>::Max();

// 어긴 규칙이다. 값은 저장 형식이 아니다. 괄호는 진단의 index와 related다.
enum class AnimationBlendIssue : uint8 {
    None,
    MissingSkeleton,   // skeleton이 비었거나 풀리지 않음
    MissingClip,       // 클립이 비었거나 풀리지 않음(클립)
    DuplicateClip,     // 앞 클립과 같음(클립, 앞 클립)
    ClipSkeleton,      // 클립의 스켈레톤이 블렌드와 다름(클립)
    BaseClip,          // 가산 클립의 기준 클립이 풀리지 않거나 스켈레톤이 다름(가산 클립)
    ClipRate,          // 클립의 rateScale이 비유한이거나 0(클립)
    ClipAdditiveType,  // 첫 클립과 가산 종류가 다름(클립)
    ClipPlayback,      // 로드: 쿠킹 재생 데이터를 읽지 못함(클립 — 규칙은 clipIssue)
    AxisCount,         // 축이 없거나 AnimationBlendMaxAxes보다 많음
    AxisRange,         // min, max, 폭이 비유한이거나 min ≥ max(축)
    AxisGrid,          // 눈금 수가 0이거나, useGrid인데 상한을 넘음(축)
    AxisSmoothing,     // 완화 방식이 열거 밖이거나 완화 값이 비유한·음수(축)
    NoSamples,         // 표본이 없음
    TooManySamples,    // 표본이 AnimationBlendMaxSamples보다 많음
    SampleClip,        // clip 번호가 clips 밖(표본)
    SamplePosition,    // 위치가 비유한이거나 범위 밖, 축이 하나인데 y가 0이 아님(표본)
    DuplicatePosition, // 앞 표본과 같은 위치(표본, 앞 표본)
    SampleRate,        // rateScale이 비유한이거나 0(표본)
    SampleFrameTime,   // singleFrameTime이 클립 밖(표본)
    UnusedClip,        // 어떤 표본도 쓰지 않는 클립(클립)
    Diagonal,          // diagonal이 열거 밖
    RateAxis,          // rateAxis가 열거 밖이거나 없는 축, 또는 wrapInput인 축
    WeightSpeed,       // weightSpeed가 비유한이거나 음수
    BoneWeightSpeed,   // 본 이름이 None이거나 앞과 같음, 속도가 비유한이거나 음수(항목, 앞 항목)
    BoneProfile,       // 스켈레톤에 없는 boneProfile이거나 boneWeightSpeeds와 함께 씀
    BoneProfileSpeed,  // 속도가 비유한이거나 음수, 또는 프로필 없이 0이 아님
    EventMode          // eventMode가 열거 밖
};

// 규칙 이름이다(예: AxisRange → "AxisRange"). 모르는 값은 "Unknown"이다. 정적 수명이다.
ROCKS_ANIMATION_API const char* AnimationBlendIssueName(AnimationBlendIssue issue) noexcept;

// 블렌드 진단 하나다. 실패한 호출이 채운다(성공하면 건드리지 않는다).
struct AnimationBlendDiagnostic {
    // InvalidAnimationBlend, 참조가 비었거나 풀리지 않으면 MissingDependency, 할당 오류는 None이다.
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    ErrorCode error = ErrorCode::None;
    AnimationBlendIssue issue = AnimationBlendIssue::None;
    // issue가 ClipPlayback일 때 어긴 클립 규칙이다.
    ClipIssue clipIssue = ClipIssue::None;
    uint32 index = AnimationBlendNoIndex;
    uint32 related = AnimationBlendNoIndex;
};

// diagnostic을 AssetSystem 4.6절 형식으로 옮긴다: detail은 index(없으면 0)다.
ROCKS_ANIMATION_API AssetDiagnostic ToAssetDiagnostic(const AnimationBlendDiagnostic& diagnostic,
                                                      AssetId asset) noexcept;

// blend가 3.2절 규칙을 모두 지키는지 본다. 차례: 스켈레톤, 축, 클립, 표본, 안 쓰는 클립, 보간과
// 완화 설정. 처음 어긴 것 하나를 알린다. 클립의 길이·배율·가산 설정과 스켈레톤의 블렌드 프로필을
// 읽으므로 이 에셋들이 함께 로드돼 있어야 한다. 클립 자체의 내용은 보지 않는다
// (ValidateAnimationClip·ValidateCookedAnimationClip의 몫).
//
// 인자: registry는 blend의 Registry다. 임시 메모리는 blend 배열의 할당기에서 얻는다.
// 오류: 규칙 위반 InvalidArgument, 풀리지 않는 참조는 Resolve의 오류, 할당 실패는 그 오류다.
// 스레드: Registry 소유 스레드. blend를 읽기만 한다.
ROCKS_ANIMATION_API Result<void>
ValidateAnimationBlend(ObjectRegistry& registry, const ObjectAccessContext& access,
                       const AnimationBlend& blend,
                       AnimationBlendDiagnostic* failure = nullptr) noexcept;

// ValidateAnimationBlend와 같은 규칙을 같은 차례로 보고 문제를 all에 모두 모은다(편집기의 문제 목록
// — 10.3.5절). all은 먼저 비운다. 첫째는 ValidateAnimationBlend가 알리는 것과 같다. 앞의 문제
// 때문에 뜻이 없는 검사는 건너뛴다. 예: 축의 범위가 틀리면 표본이 그 범위 안인지는 보지 않는다.
//
// 사용 예:
//   Array<AnimationBlendDiagnostic> issues(allocator);
//   auto collected = CollectAnimationBlendIssues(registry, access, locomotion, issues);
//   // collected가 성공이고 issues가 비었으면 재생할 수 있다.
//
// 오류: 할당 실패. 이때 all은 비어 있다. 문제가 있는 것은 오류가 아니다. 인자와 스레드는
// ValidateAnimationBlend와 같다.
ROCKS_ANIMATION_API Result<void>
CollectAnimationBlendIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                            const AnimationBlend& blend,
                            Array<AnimationBlendDiagnostic>& all) noexcept;

// 축의 min, max, 폭이 유한하고 min < max인지다.
ROCKS_ANIMATION_API bool HasUsableAnimationBlendRange(const AnimationBlendAxis& axis) noexcept;

// 두 위치를 같은 자리로 보는지다: 모든 축에서 차이가 AnimationBlendSamePositionTolerance
// 이하이거나, 범위로 나눈 차이가 AnimationBlendNormalizedTolerance 이하다. 범위가 틀린 축이 있으면
// 나누지 않은 값만 본다. 비유한 값은 어느 것과도 같지 않다. axes가 비면 거짓이다.
ROCKS_ANIMATION_API bool IsSameAnimationBlendPosition(Span<const AnimationBlendAxis> axes,
                                                      Vec2 left, Vec2 right) noexcept;

} // namespace rocks
