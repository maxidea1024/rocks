#pragma once

#include <Animation/Skeleton.h>
#include <AnimationTools/SkeletonImport.h>
#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/NamePool.h>

// 임포트한 커브 정보를 스켈레톤과 스킨 메시에 넣는 도우미다(Docs/Design/MeshAnimationAssets
// 6.6절 4, 6.7.3절 5). ImportSkeleton과 ImportSkeletalMesh가 함께 쓴다.
namespace rocks {

// 문제가 된 커브가 없다는 번호다.
inline constexpr usize CurveInfoNoIndex = NumericLimits<usize>::Max();

// source를 Name 값으로 바꿔 out 뒤에 넣는다. 원소의 할당기는 out의 것이다.
//
// 사용 예:
//   Array<SkeletonCurveInfo> curves(allocator);
//   usize failed = CurveInfoNoIndex;
//   if (auto made = InternCurveInfos(names, spec.curves, curves, failed); !made) {
//       // failed가 번호면 그 커브의 이름이 문제다.
//   }
//
// 오류: 이름을 만들지 못하면 TryIntern의 오류이고 failed는 커브 번호다. 할당 실패면 failed는
// CurveInfoNoIndex다. 실패하면 out에 앞의 커브가 남는다.
ROCKS_ANIMATIONTOOLS_API Result<void> InternCurveInfos(NamePool& names,
                                                       Span<const SkeletonImportCurve> source,
                                                       Array<SkeletonCurveInfo>& out,
                                                       usize& failed) noexcept;

// 이름이 같은 커브 other를 kept에 합친다. 머티리얼·morph 표시만 더하고(UE AccumulateCurveMetaData)
// 연결 본과 maxLod의 편집은 둔다. 임포트와 이름 바꾸기가 함께 쓴다.
ROCKS_ANIMATIONTOOLS_API void MergeCurveInfo(SkeletonCurveInfo& kept,
                                             const SkeletonCurveInfo& other) noexcept;

// added를 existing에 합친다. 이름이 같은 커브는 MergeCurveInfo로 합친다. 없는 커브는 뒤에 옮겨
// 넣는다. 오류: 할당. 실패하면 일부만 합쳐져 있을 수 있다.
ROCKS_ANIMATIONTOOLS_API Result<void> MergeCurveInfos(Array<SkeletonCurveInfo>& existing,
                                                      Array<SkeletonCurveInfo>& added) noexcept;

} // namespace rocks
