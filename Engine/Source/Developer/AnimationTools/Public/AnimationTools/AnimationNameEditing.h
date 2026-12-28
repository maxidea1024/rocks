#pragma once

#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.h>
#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>

// 애니메이션 에셋에 든 이름을 모으고 바꾸고 지우는 함수와 저장
// 태그다(Docs/Design/MeshEditor 17.12절 MX9h1). Find/Replace 탭이 쓴다. 이름 말고 다른 값은 고치지
// 않는다.
namespace rocks {

class NameReplacePlan;

// 이름의 종류다.
enum class AnimationNameKind : uint8 {
    Curve,
    Notify,
    SyncMarker,
};

inline constexpr usize AnimationNameKindCount = 3;

// 저장할 때 이름마다 하나씩 쓰는 태그의 키다. 스켈레톤과 스킨 메시의 커브 정보도 Curve를 쓴다.
inline constexpr StringView AnimationNameTagKeys[AnimationNameKindCount] = {
    "Animation.Curve", "Animation.Notify", "Animation.SyncMarker"};

constexpr StringView AnimationNameTagKey(AnimationNameKind kind) noexcept {
    return AnimationNameTagKeys[static_cast<usize>(kind)];
}

#if ROCKS_WITH_EDITOR_DATA
// clip에 든 kind의 이름을 저장 차례로 out 끝에 더한다. 빈 이름은 빼고 같은 글은 하나만 더한다.
// 커브는 원본(source)의 것이다. 오류: 할당 실패.
//
// 사용 예:
//   Array<Name> names(allocator);
//   auto read = CollectClipNames(clip, AnimationNameKind::Notify, names);
ROCKS_ANIMATIONTOOLS_API Result<void>
CollectClipNames(const AnimationClip& clip, AnimationNameKind kind, Array<Name>& out) noexcept;
// 계획대로 kind의 이름을 바꾼다. 차례는 그대로다. 커브의 계획은 겹침을 허용하지 않고 만든 것이어야
// 한다.
ROCKS_ANIMATIONTOOLS_API void ReplaceClipNames(AnimationClip& clip, AnimationNameKind kind,
                                               const NameReplacePlan& plan) noexcept;
// names와 대소문자까지 같은 것을 모두 지운다.
ROCKS_ANIMATIONTOOLS_API void RemoveClipNames(AnimationClip& clip, AnimationNameKind kind,
                                              Span<const Name> names) noexcept;
#endif

// composition에 든 kind의 이름을 out 끝에 더한다. 규칙은 CollectClipNames와 같다. 커브에는
// timeStretchCurve가 들고(그 이름의 커브가 없을 때만 따로 더한다), 동기 마커는 없다. 오류: 할당
// 실패.
ROCKS_ANIMATIONTOOLS_API Result<void>
CollectCompositionNames(const AnimationComposition& composition, AnimationNameKind kind,
                        Array<Name>& out) noexcept;
// ReplaceClipNames와 같다. timeStretchCurve는 가리키던 커브의 새 이름을 따라간다.
ROCKS_ANIMATIONTOOLS_API void ReplaceCompositionNames(AnimationComposition& composition,
                                                      AnimationNameKind kind,
                                                      const NameReplacePlan& plan) noexcept;
// RemoveClipNames와 같다. 지운 커브를 가리키던 timeStretchCurve는 비운다.
ROCKS_ANIMATIONTOOLS_API void RemoveCompositionNames(AnimationComposition& composition,
                                                     AnimationNameKind kind,
                                                     Span<const Name> names) noexcept;

// 커브 정보의 이름을 out 끝에 더한다. 빈 이름과 앞의 것에 가린 겹친 이름은 뺀다. 오류: 할당 실패.
ROCKS_ANIMATIONTOOLS_API Result<void> CollectCurveInfoNames(Span<const SkeletonCurveInfo> curves,
                                                            Array<Name>& out) noexcept;
// 계획대로 커브 정보의 이름을 바꾼다. 새 이름을 쓰던 것이 있으면 그것에 표시만 더하고 연결 본과 Max
// LOD는 그대로 둔다. 바뀐 것끼리 겹치면 앞의 것에 더한다. 가려져 있던 겹친 이름과 빈 이름은 버린다.
ROCKS_ANIMATIONTOOLS_API void ReplaceCurveInfoNames(Array<SkeletonCurveInfo>& curves,
                                                    const NameReplacePlan& plan) noexcept;
// names의 커브 정보를 지운다(대소문자 무시 — 가려진 것까지).
ROCKS_ANIMATIONTOOLS_API void RemoveCurveInfoNames(Array<SkeletonCurveInfo>& curves,
                                                   Span<const Name> names) noexcept;

} // namespace rocks
