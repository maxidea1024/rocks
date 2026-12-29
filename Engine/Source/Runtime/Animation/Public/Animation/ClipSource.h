#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/ClipPlaybackAttribute.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Base/Compiler.h>
#include <Core/Math/Transform.h>

// 애니메이션 클립의 메모리 형태(원본·쿠킹), 검증, 저장·로드, 샘플링, 쿠킹 변환이다
// (Docs/Design/MeshAnimationAssets 7.2·7.4·7.5절).
namespace rocks {

// 샘플링에서 α가 이 값보다 작으면 앞 키, 1 − 이 값보다 크면 다음 키를 그대로 쓴다(UE
// UAnimDataModel::Evaluate의 KINDA_SMALL_NUMBER).
inline constexpr float ClipKeySnapThreshold = 1.e-4f;

// 회전 보간 뒤 정규화의 하한이다(UE FQuat::Normalize의 SMALL_NUMBER — 제곱합이 이보다 작으면 단위
// 회전).
inline constexpr float ClipRotationMinimumLengthSquared = 1.e-8f;

// 본 트랙 하나의 키다(성분마다 1개 또는 키 수만큼 — 1개면 상수 성분).
struct ClipTrack {
    explicit ClipTrack(Allocator& allocator) noexcept
        : translation(allocator), rotation(allocator), scale(allocator) {
    }

    Name bone;
    Array<Vec3> translation;
    Array<Quat> rotation;
    Array<Vec3> scale;
};

// 클립 원본 본 트랙의 메모리 형태다(7.2절 — ClipSourceData의 본 트랙 bulk를 푼 것). 커브는
// ClipSourceData에 그대로 있다.
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다.
struct ROCKS_ANIMATION_API ClipSource {
    explicit ClipSource(Allocator& allocator) noexcept : tracks(allocator) {
    }

    FrameRate frameRate = FrameRate::TryCreate(30, 1).Value();
    uint32 frameCount = 0;
    Array<ClipTrack> tracks;

    // 키 수다(frameCount + 1).
    uint32 KeyCount() const noexcept {
        return frameCount + 1;
    }

    // 재생 길이(초)다: frameCount / frameRate(UE GetPlayLength).
    double Length() const noexcept;
};

// 쿠킹 트랙 하나다(성분마다 1개 또는 sampleCount개).
struct ClipPlaybackTrack {
    explicit ClipPlaybackTrack(Allocator& allocator) noexcept
        : translation(allocator), rotation(allocator), scale(allocator) {
    }

    Array<Vec3> translation;
    Array<Quat> rotation;
    Array<Vec3> scale;
};

// 쿠킹 재생 데이터 v1의 메모리 형태다(7.4절 — ClipPlaybackData의 tracks bulk를 푼 것).
//
// 수명: 할당기는 이 객체보다 오래 살아야 한다. 스레드: 동기화하지 않는다.
struct ROCKS_ANIMATION_API ClipPlayback {
    explicit ClipPlayback(Allocator& allocator) noexcept
        : trackToBone(allocator), tracks(allocator), curves(allocator), attributes(allocator) {
    }

    FrameRate sampleRate = FrameRate::TryCreate(30, 1).Value();
    // 표본(키) 수다(프레임 수 + 1).
    uint32 sampleCount = 1;
    // 쿠킹 트랙 → 스켈레톤 본 번호다(tracks와 같은 길이).
    Array<uint16> trackToBone;
    Array<ClipPlaybackTrack> tracks;
    Array<ClipCurve> curves;
    // 애니메이션 속성이다. 글은 클립을 내린 뒤에도 pose에 남을 수 있다(ClipPlaybackAttribute).
    Array<ClipPlaybackAttribute> attributes;

    // 재생 길이(초)다: (sampleCount − 1) / sampleRate.
    double Length() const noexcept;
};

// source의 본 트랙이 7.5절 7의 불변식을 지키는지 본다(비율·프레임·트랙 수, 트랙마다 이름·원소 수·
// 유한·회전 정규화, 이름 중복). 트랙 순서는 보지 않는다(StoreClipSource가 정렬한다).
//
// 오류: 위반은 failure->code InvalidClipData, ErrorCode InvalidArgument(수 상한은
// CapacityExceeded)와 issue·index(트랙)·related다. 이름 표 할당 실패는 진단 코드 없이 그 오류다.
// 스레드: source를 읽기만 한다.
ROCKS_ANIMATION_API Result<void> ValidateClipSource(const ClipSource& source, Allocator& scratch,
                                                    ClipDiagnostic* failure = nullptr) noexcept;

// clip의 재생 길이(초)다(UE GetPlayLength). 쿠킹 데이터가 있으면 (표본 수 − 1) / 표본 비율, 없으면
// 원본의 frameCount / frameRate다. 둘 다 없으면(원본이 없는 빌드의 빈 클립) 0이다.
ROCKS_ANIMATION_API double AnimationClipLength(const AnimationClip& clip) noexcept;

// 가산 클립의 기준 pose를 내는 다른 클립이다(기준 pose가 Scaled·Frame일 때의 basePoseClip). 가산
// 클립이 아니거나 다른 기준 pose를 쓰면 basePoseClip이 남아 있어도 null handle이다.
// Scaled·Frame인데 비어 있어도 null이고, 그 클립의 가산 평가는 유효하지 않다(IsValidAdditive).
ROCKS_ANIMATION_API ObjectHandle AnimationClipBaseClip(const AnimationClip& clip) noexcept;

// from의 모든 값을 to에 복사한다. 키는 to의 할당기로 만든다. 할당 실패는 그 오류이고 to의 값은
// 정하지 않는다.
ROCKS_ANIMATION_API Result<void> CopyClipCurve(const ClipCurve& from, ClipCurve& to) noexcept;

// curves를 out 뒤에 복사해 덧붙인다. 할당 실패는 그 오류이고 out에는 앞부분이 남을 수 있다.
ROCKS_ANIMATION_API Result<void> CopyClipCurves(Span<const ClipCurve> curves,
                                                Array<ClipCurve>& out) noexcept;

// event의 깊은 복사다. 설정(ClipEvent::settings)의 값은 allocator로 만든다. 설정은 자기 타입의
// 등록을 붙잡으므로 사본이 남아 있는 동안 그 타입을 등록 해제할 수 없다.
//
// 오류: 할당 실패, 타입의 등록을 붙잡지 못함(ShuttingDown, Overflow), 복사할 수 없는 설정
// Unsupported. 설정이 없으면 실패하지 않는다. 스레드: 어느 스레드든 된다. 사본을 지우는 것도 같다.
ROCKS_ANIMATION_API Result<ClipEvent> CloneClipEvent(const ClipEvent& event,
                                                     Allocator& allocator) noexcept;

// events를 out 뒤에 깊게 복사해 덧붙인다. 설정의 값은 out의 할당기로 만든다. 오류는
// CloneClipEvent와 같고, 그때 out에는 앞부분이 남을 수 있다.
ROCKS_ANIMATION_API Result<void> CopyClipEvents(Span<const ClipEvent> events,
                                                Array<ClipEvent>& out) noexcept;

// 설정이 있는 이벤트가 하나라도 있는지다.
ROCKS_ANIMATION_API bool HasClipEventSettings(Span<const ClipEvent> events) noexcept;

// events의 설정이 그 타입의 규칙(ClipEventSettingsRule)을 지키는지 skeleton의 본 이름까지 넣어
// 본다. 클립은 스켈레톤을 함께 로드하지 않아도 검증하므로(ValidateAnimationClip) 스켈레톤을 아는
// 쿠킹이 이 함수를 더 부른다. 오류: 처음 어긴 이벤트의 InvalidArgument(issue EventSettings).
ROCKS_ANIMATION_API Result<void>
ValidateClipEventSettings(Span<const ClipEvent> events, const Skeleton& skeleton,
                          ClipDiagnostic* failure = nullptr) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// clip의 에디터 데이터를 본다(7.5절 11): 원본 머리(비율·프레임 수), 커브(이름·중복·키·변환 커브
// 채널), 속성(ValidateClipAttributes), 이벤트(시간·길이·확률·트랙·즉시 이벤트 아님·설정·정렬), 동기
// 마커(이름·시간·트랙·정렬), rateScale, basePoseFrame, 목표 frame rate. 본 트랙 bulk는 보지
// 않는다(LoadClipSource가 본다). 에디터 데이터 빌드에만 있다(임포트·쿠킹이 부른다).
//
// 오류: 위반은 InvalidClipData·InvalidArgument와 issue·index다. 이름 표 할당 실패는 그 오류다.
ROCKS_ANIMATION_API Result<void> ValidateAnimationClip(const AnimationClip& clip,
                                                       Allocator& scratch,
                                                       ClipDiagnostic* failure = nullptr) noexcept;
#endif

// 이벤트를 (시간, track) 순으로, 동기 마커를 시간 순으로 안정 정렬한다(7.5절 11 — 저장 전에
// 부른다). 이벤트 배열을 받는 쪽은 애니메이션 컴포지션의 이벤트에도 쓴다.
ROCKS_ANIMATION_API void SortClipEvents(AnimationClip& clip) noexcept;
// SortClipEvents가 a를 b의 앞에 두는지다. 짝이 맞는 다른 배열을 함께 정렬할 때 쓴다.
ROCKS_ANIMATION_API bool IsClipEventBefore(const ClipEvent& a, const ClipEvent& b) noexcept;
ROCKS_ANIMATION_API void SortClipEvents(Array<ClipEvent>& events) noexcept;
ROCKS_ANIMATION_API void SortClipSyncMarkers(AnimationClip& clip) noexcept;

// source를 data의 frameRate·frameCount·boneTracks로 쓴다(7.5절 6): 먼저 ValidateClipSource로 보고,
// 트랙을 이름 원문(ASCII 소문자로 접은 byte) 순으로 정렬하고, 모든 키가 bit 단위로 같은 성분은
// 1키로 접어 성분마다 bulk entry 하나를 더한다. data의 커브는 바꾸지 않는다. 같은 내용이면 같은
// byte다.
//
// 오류: 검증 실패는 그 진단, 이름 원문을 읽지 못하면(다른 pool·stale) 그 pool 오류, 할당 실패는 그
// 오류다. 실패하면 data는 그대로다(bulk에 더한 entry는 남을 수 있다 — 참조가 없어 저장되지 않는다).
ROCKS_ANIMATION_API Result<void> StoreClipSource(const ClipSource& source, MemoryBulkSource& bulk,
                                                 NamePool& names, ClipSourceData& data,
                                                 ClipDiagnostic* failure = nullptr) noexcept;

// data의 본 트랙 bulk를 package에서 읽어 out을 다시 만든다. 배치(원소 크기·개수)·순서(이름 원문
// 엄격 증가)·ValidateClipSource를 본다.
//
// 오류: 위반은 CorruptPackage·CorruptData(원래 판정은 issue)다. bulk를 못 읽으면
// CorruptPackage(BulkUnreadable)와 Package::BulkBytes의 오류, 이름 원문을 못 읽으면 그 pool 오류,
// 할당 실패는 그 오류다. 실패하면 out은 그대로다.
// 스레드: package를 읽으므로 그 Registry 소유 스레드에서 부른다.
ROCKS_ANIMATION_API Result<void> LoadClipSource(const ClipSourceData& data, const Package& package,
                                                NamePool& names, ClipSource& out,
                                                ClipDiagnostic* failure = nullptr) noexcept;

// 같은 규칙으로 bulk 원본(열린 에디터 패키지의 bulk 저장소 — 쿠킹 처리기, 7.6.1절 3)에서 읽는다.
// 오류는 위와 같다(bulk를 못 읽으면 CorruptPackage(BulkUnreadable)와 ReadBulk의 오류).
ROCKS_ANIMATION_API Result<void> LoadClipSource(const ClipSourceData& data, PackageBulkSource& bulk,
                                                NamePool& names, ClipSource& out,
                                                ClipDiagnostic* failure = nullptr) noexcept;

// source 트랙 track의 seconds 시간 값이다(7.5절 8 — UE UAnimDataModel::Evaluate의 키 선택과
// FTransform:: Blend). track은 범위 안이어야 하고 source는 ValidateClipSource를 통과한 것이어야
// 한다.
ROCKS_ANIMATION_API Transform3f SampleClipSource(const ClipSource& source, uint32 track,
                                                 double seconds,
                                                 ClipInterpolation interpolation) noexcept;

// 쿠킹 데이터 트랙 track의 seconds 시간 값이다(SampleClipSource와 같은 규칙, sampleRate·
// sampleCount).
ROCKS_ANIMATION_API Transform3f SampleClipPlayback(const ClipPlayback& playback, uint32 track,
                                                   double seconds,
                                                   ClipInterpolation interpolation) noexcept;

// 쿠킹 변환 입력이다. 포인터·span이 가리키는 것은 BuildClipPlayback이 끝날 때까지 살아 있어야 한다.
struct ClipBuildInput {
    // 원본 본 트랙이다(필수 — ValidateClipSource를 통과해야 한다).
    const ClipSource* source = nullptr;
    // 원본 커브·변환 커브다(쿠킹에 복사·건너뜀 — 7.5절 9).
    Span<const ClipCurve> curves{};
    Span<const ClipTransformCurve> transformCurves{};
    // 원본의 애니메이션 속성이다. ValidateClipAttributes를 통과해야 한다.
    Span<const ClipAttributeTrack> attributes{};
    // 트랙 → 본 대응에 쓰는 스켈레톤이다(필수).
    const Skeleton* skeleton = nullptr;
    // 쿠킹 플랫폼의 목표 비율이다(PlatformFrameRate::Resolve).
    FrameRate targetRate = FrameRate::TryCreate(30, 1).Value();
    ClipInterpolation interpolation = ClipInterpolation::Linear;
};

// 쿠킹 변환 결과의 부수 정보다.
struct ClipBuildReport {
    explicit ClipBuildReport(Allocator& allocator) noexcept : warnings(allocator) {
    }

    // UnknownBoneTrack 경고(원본 트랙 순, 이어서 속성 순)다. 속성의 것은 issue가
    // UnknownAttributeBone이고 index가 속성의 번호다.
    Array<ClipDiagnostic> warnings;
    // 쿠킹에 넣지 않은 사용 중(disabled 아님) 변환 커브 수다.
    uint32 skippedTransformCurves = 0;
};

// 원본을 쿠킹 데이터 v1로 바꾼다(7.5절 9): 목표 비율이 같으면 키 그대로, 다르면 정수 표본 수로 다시
// 샘플링(클립 보간 방식), 성분마다 상수 접기, 스켈레톤 원본 본에 없는 트랙 빼기(가상 본도 아니면
// UnknownBoneTrack), 커브 복사. 속성은 키의 시각을 그대로 두고 이어지는 같은 값만 줄이며,
// 스켈레톤에 없는 본의 것은 뺀다. RunWithDeterministicFloatingPoint 안에서 계산하며 같은 입력이면
// 같은 결과다.
//
// 오류: source·skeleton이 null이면 InvalidArgument(진단 없음). 목표 비율 > ClipMaxFrameRate거나
// 표본 수가 정수가 아니거나 ClipMaxFrames를 넘으면 InvalidClipData(IncompatibleTargetFrameRate·
// FrameRateTooHigh)·InvalidArgument, 할당 실패는 그 오류다. 실패하면 out·report는 그대로다.
//
// 사용 예:
//   ClipBuildInput input;
//   input.source = &source;
//   input.curves = clip.source.curves.View();
//   input.attributes = clip.source.attributes.View();
//   input.skeleton = skeleton;
//   input.targetRate = clip.targetFrameRate.Resolve(platform);
//   ClipPlayback cooked(allocator);
//   ClipBuildReport report(allocator);
//   if (auto built = BuildClipPlayback(input, cooked, report, &failure); !built) { ... }
ROCKS_ANIMATION_API Result<void> BuildClipPlayback(const ClipBuildInput& input, ClipPlayback& out,
                                                   ClipBuildReport& report,
                                                   ClipDiagnostic* failure = nullptr) noexcept;

// source 트랙 가운데 skeleton의 원본 본·가상 본에 없는 이름마다 UnknownBoneTrack 경고(index =
// 트랙)를 warnings 뒤에 붙인다(임포트·쿠킹이 같이 쓴다 — 7.2절). 오류: 할당 실패.
ROCKS_ANIMATION_API Result<void> FindUnknownBoneTracks(const ClipSource& source,
                                                       const Skeleton& skeleton,
                                                       Array<ClipDiagnostic>& warnings) noexcept;

// playback을 data로 쓴다(7.5절 10 — tracks bulk entry 하나). 오류: trackToBone 길이·sampleCount가
// 트랙과 맞지 않으면 InvalidArgument, 할당 실패는 그 오류다. 실패하면 data는 그대로다.
ROCKS_ANIMATION_API Result<void> StoreClipPlayback(const ClipPlayback& playback,
                                                   MemoryBulkSource& bulk,
                                                   ClipPlaybackData& data) noexcept;

// data를 package에서 읽어 out을 다시 만든다(배치·길이·값 유한, sampleCount 1–ClipMaxFrames + 1,
// 비율 ≤ ClipMaxFrameRate, trackToBone 길이 = 트랙 수, 속성의 규칙(ValidateClipAttributes)을
// 본다). 오류: 위반은
// CorruptPackage·CorruptData (issue로 규칙 —
// NoSamples·TooManyFrames·FrameRateTooHigh·BulkLength·TrackKeyCount·NonFiniteKey·
// TrackBoneLength·TooManyTracks와 속성의 것), bulk를 못 읽으면 그 오류, 할당 실패는 그 오류다.
// 실패하면 out은 그대로다.
//
// 신뢰 범위: trackToBone의 본 번호(스켈레톤 본 수 미만·중복 없음)와 회전 키 정규화는 여기서 보지
// 않는다 — 스켈레톤을 알아야 하므로 쿠킹 로드(MA6b)가 스켈레톤과 대조한 뒤에야 믿을 수 있다.
ROCKS_ANIMATION_API Result<void> LoadClipPlayback(const ClipPlaybackData& data,
                                                  const Package& package, ClipPlayback& out,
                                                  ClipDiagnostic* failure = nullptr) noexcept;

// 쿠킹 클립 clip의 재생 데이터를 package에서 읽고(LoadClipPlayback) skeleton과 대조한다(7.6.1절 4):
// trackToBone 본 번호 < 스켈레톤 본 수(TrackBoneIndex), 같은 본이 두 트랙에 없음
// (DuplicateTrackBone), 회전 키 |길이² − 1| ≤ BoneRotationNormalizedTolerance
// (RotationNotNormalized). 소비자가 부른다(PostLoad 없음 — 메시 로드 검증과 같은 규칙).
//
// 사용 예(쿠킹 클립과 그 스켈레톤을 로드한 뒤):
//   ClipPlayback playback(allocator);
//   ClipDiagnostic failure;
//   if (!ValidateCookedAnimationClip(clip, package, skeleton, playback, &failure)) {
//       Report(ClipIssueName(failure.issue), failure.index);
//   }
//
// 오류: LoadClipPlayback의 오류, 대조 위반은 CorruptPackage·CorruptData(issue 위, index =
// 트랙), 할당 실패는 그 오류다. 실패하면 out은 그대로다. 스레드: package의 Registry 소유 스레드.
ROCKS_ANIMATION_API Result<void>
ValidateCookedAnimationClip(const AnimationClip& clip, const Package& package,
                            const Skeleton& skeleton, ClipPlayback& out,
                            ClipDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
