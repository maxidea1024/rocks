#pragma once

#include <Animation/AnimationDiagnostic.h>
#include <Animation/Composition/AnimationComposition.h>

// 애니메이션 컴포지션 검증이다(Docs/Design/AnimationComposition 4.3절). 쿠킹과 로드가 같은 함수를
// 쓴다. 저장은 막지 않는다(ACD8).
namespace rocks {

// "길이 이하"를 비교할 때 받아 주는 초과(초)다. 저장 시간은 float, 길이는 double이고 쿠킹이 클립을
// 다른 frame rate로 바꾸면 마지막 자리가 달라질 수 있다.
inline constexpr double AnimationCompositionTimeTolerance = 1.0e-4;

// 진단이 위치를 가리키지 않을 때의 번호다.
inline constexpr uint32 AnimationCompositionNoIndex = NumericLimits<uint32>::Max();

// 어긴 규칙이다. 값은 저장 형식이 아니다. 괄호는 진단의 index와 related다.
enum class AnimationCompositionIssue : uint8 {
    None,
    MissingSkeleton,     // skeleton이 비었거나 풀리지 않음
    MissingClip,         // 클립이 비었거나 풀리지 않음(클립)
    DuplicateClip,       // 앞 클립과 같음(클립, 앞 클립)
    ClipSkeleton,        // 클립의 스켈레톤이 컴포지션과 다름(클립)
    BaseClip,            // 가산 클립의 기준 클립이 풀리지 않거나 스켈레톤이 다름(가산 클립)
    ClipPlayback,        // 로드: 쿠킹 재생 데이터를 읽지 못함(클립 — 규칙은 clipIssue)
    NoSlotTracks,        // 슬롯 트랙이 없음
    UnknownSlot,         // 스켈레톤에 없는 슬롯(트랙)
    DuplicateSlot,       // 앞 트랙과 같은 슬롯(트랙, 앞 트랙)
    SlotGroup,           // 첫 트랙과 슬롯 그룹이 다름(트랙)
    SegmentClip,         // clip 번호가 clips 밖(트랙, 세그먼트)
    SegmentRange,        // 클립 범위가 비유한·뒤집힘·클립 길이 밖(트랙, 세그먼트)
    SegmentRate,         // 클립 배율 × playRate가 비유한이거나 0(트랙, 세그먼트)
    SegmentLoopCount,    // loopCount가 0(트랙, 세그먼트)
    SegmentAdditiveType, // 첫 세그먼트와 가산 종류가 다름(트랙, 세그먼트)
    UnusedClip,          // 어떤 세그먼트도 쓰지 않는 클립(클립)
    Length,              // 컴포지션 길이가 0이거나 float로 나타낼 수 없음
    NoSections,          // 섹션이 없음
    SectionName,         // 섹션 이름이 None이거나 앞 섹션과 같음(섹션, 앞 섹션)
    SectionTime,         // 첫 섹션이 0초가 아님·시간 순서가 아님·길이 이상(섹션)
    NextSection,         // nextSection이 없는 섹션을 가리킴(섹션)
    Event,               // 자체 이벤트 규칙 위반(이벤트 — 규칙은 clipIssue)
    Curve,               // 자체 커브 규칙 위반(커브, 앞 커브 — 규칙은 clipIssue)
    BlendTime,           // 블렌드 시간이 비유한이거나 음수(0 = blendIn, 1 = blendOut)
    BlendEasingRange,    // 곡선 값이 열거 밖(0 = blendIn, 1 = blendOut)
    BlendModeRange,      // 블렌드 방식이 열거 밖(0 = blendIn, 1 = blendOut)
    BlendCurve,          // Custom인데 customCurve가 없거나 키가 없음(0 = blendIn, 1 = blendOut)
    BlendProfile,        // 스켈레톤에 없거나 BlendMask인 boneProfile(0 = blendIn, 1 = blendOut)
    BlendOutTriggerTime, // blendOutTriggerTime이 비유한
    RateScale,           // rateScale이 비유한
    TimeStretchCurve,    // timeStretchCurve가 자체 커브에 없음
    SyncSlot,            // syncGroup이 있는데 syncSlot의 트랙이 없음
    // 파생 컴포지션을 부모와 합칠 때의 문제다(14.4절 — MergeChildAnimationComposition).
    Parent,      // 부모에 부모가 있음·스켈레톤이 다름·자기 자신·풀리지 않음
    Substitution // 바꿀 클립을 쓸 수 없음·source가 겹침(바꾸기, 앞 바꾸기)
};

// 규칙 이름이다(예: SectionTime → "SectionTime"). 모르는 값은 "Unknown"이다. 정적 수명이다.
ROCKS_ANIMATION_API const char*
AnimationCompositionIssueName(AnimationCompositionIssue issue) noexcept;

// 컴포지션 진단 하나다. 실패한 호출이 채운다(성공하면 건드리지 않는다).
struct AnimationCompositionDiagnostic {
    // InvalidAnimationComposition, 참조가 비었거나 풀리지 않으면 MissingDependency, 할당·이름 pool
    // 오류는 None이다.
    AssetDiagnosticCode code{};
    ErrorCode error = ErrorCode::None;
    AnimationCompositionIssue issue = AnimationCompositionIssue::None;
    // issue가 Event·Curve·ClipPlayback일 때 어긴 클립 규칙이다.
    ClipIssue clipIssue = ClipIssue::None;
    uint32 index = AnimationCompositionNoIndex;
    uint32 related = AnimationCompositionNoIndex;
    // clipIssue가 EventSettings일 때 설정이 어긴 규칙이다(ClipDiagnostic::settingsIssue).
    const char* settingsIssue = nullptr;
};

// diagnostic을 AssetSystem 4.6절 형식으로 옮긴다: detail은 index(없으면 0)다.
ROCKS_ANIMATION_API AssetDiagnostic
ToAssetDiagnostic(const AnimationCompositionDiagnostic& diagnostic, AssetId asset) noexcept;

// composition이 4.3절 규칙을 모두 지키는지 본다. 차례: 스켈레톤, 클립, 슬롯 트랙과 세그먼트, 안
// 쓰는 클립, 길이, 섹션, 이벤트, 커브, 블렌드와 배율. 처음 어긴 것 하나를 알린다. 클립의
// 길이·배율·가산 설정, 스켈레톤의 슬롯 그룹과 블렌드 프로필, Custom 블렌드 커브의 키를 읽으므로 이
// 에셋들이 함께 로드돼 있어야 한다. 클립 자체의 내용은 보지
// 않는다(ValidateAnimationClip·ValidateCookedAnimationClip의 몫).
//
// 인자: registry는 composition의 Registry다(Name pool이 있어야 한다). 임시 메모리는 composition
// 배열의 할당기에서 얻는다.
// 오류: 규칙 위반 InvalidArgument, 풀리지 않는 참조는 Resolve의 오류, Name pool 없음
// InvalidArgument(진단 코드 None), 할당 실패는 그 오류다.
// 스레드: Registry 소유 스레드. composition을 읽기만 한다.
ROCKS_ANIMATION_API Result<void>
ValidateAnimationComposition(ObjectRegistry& registry, const ObjectAccessContext& access,
                             const AnimationComposition& composition,
                             AnimationCompositionDiagnostic* failure = nullptr) noexcept;

// ValidateAnimationComposition과 같은 규칙을 같은 차례로 보고 문제를 all에 모두 모은다(편집기의
// 문제 목록 — 13.6절). all은 먼저 비운다. 첫째는 ValidateAnimationComposition이 알리는 것과 같다.
// 앞의 문제 때문에 뜻이 없는 검사는 건너뛴다. 예: 클립을 읽지 못하면 그 클립의 길이와 비교하지
// 않는다.
//
// 사용 예:
//   Array<AnimationCompositionDiagnostic> issues(allocator);
//   auto collected = CollectAnimationCompositionIssues(registry, access, attack, issues);
//   // collected가 성공이고 issues가 비었으면 재생할 수 있다.
//
// 오류: Name pool 없음 InvalidArgument, 할당 실패는 그 오류다. 이때 all은 비어 있다. 문제가 있는
// 것은 오류가 아니다. 인자와 스레드는 ValidateAnimationComposition과 같다.
ROCKS_ANIMATION_API Result<void>
CollectAnimationCompositionIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const AnimationComposition& composition,
                                  Array<AnimationCompositionDiagnostic>& all) noexcept;

} // namespace rocks
