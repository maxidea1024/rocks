#pragma once

#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

// 커브 정보를 가진 객체(스킨 메시나 스켈레톤)를 읽고 쓰는 한 곳이다(Docs/Design/MeshEditor 17.11절
// MX9g2 9). 커브 정보의 상태와 편집은 어느 쪽인지 모른다.
namespace rocks::editor {

class TransactionHistory;

using CurveInfoReader = Delegate<Result<void>(const Array<SkeletonCurveInfo>&)>;
using CurveInfoWriter = Delegate<Result<void>(Array<SkeletonCurveInfo>&)>;

// owner의 커브 정보로 read를 부른다. 받은 배열은 부르는 동안만 산다. 오류: owner가 메시도
// 스켈레톤도 아니거나 빌릴 수 없음, read의 오류.
//
// 사용 예:
//   auto read = ReadCurveInfos(document->History(), mesh,
//       CurveInfoReader::CreateLambda([&](const Array<SkeletonCurveInfo>& curves) noexcept {
//           return Collect(curves, out);
//       }));
Result<void> ReadCurveInfos(TransactionHistory& history, ObjectHandle owner,
                            const CurveInfoReader& read) noexcept;

// owner의 커브 정보를 write가 고친다. EditRecorded 안에서 부른다. 오류: ReadCurveInfos와 같다.
Result<void> WriteCurveInfos(TransactionHistory& history, ObjectHandle owner,
                             const CurveInfoWriter& write) noexcept;

// from의 모든 값을 to에 쓴다. 오류: 할당 실패(to의 연결 본은 그대로일 수 있다).
Result<void> CopyCurveInfo(const SkeletonCurveInfo& from, SkeletonCurveInfo& to) noexcept;

// 두 이름이 화면에서도 같은 글인지다. 대소문자만 다르면 Name은 같지만 글은 다르다.
bool IsSameShownName(Name left, Name right) noexcept;

// 이름을 뺀 값이 모두 같은지다.
bool IsSameCurveValues(const SkeletonCurveInfo& left, const SkeletonCurveInfo& right) noexcept;

// 화면에 보이는 값이 모두 같은지다(이름의 대소문자까지).
bool IsSameCurveInfo(const SkeletonCurveInfo& left, const SkeletonCurveInfo& right) noexcept;

} // namespace rocks::editor
