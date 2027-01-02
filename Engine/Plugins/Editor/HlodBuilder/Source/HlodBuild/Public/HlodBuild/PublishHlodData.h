#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

class AssetDatabaseLock;
class EditorPackageSet;
struct HlodDataValues;
struct HlodPublishTarget;

// 굽기를 시작하기 전에 자료의 자리를 만든다(Docs/Design/Hlod 3.6절의 1). 자료의 파일이 없으면 빈
// 자료를 저장하고, 레벨이 자료를 가리키지 않으면 레벨의 hlodData만 고쳐 저장한다. 먼저 해 두면 굽다
// 멈춰도 만든 에셋에 소유자가 있고, 확정할 때 레벨 파일을 고치지 않는다. 한 일은 target에 적는다.
//
// 사용 예:
//   auto linked = LinkHlodData(allocator, packages, lock, target);
//
// 오류: 레벨이나 자료가 고친 채 열려 있음 Busy, 읽기 전용 PermissionDenied, 패키지를 열거나
// 만들거나 저장하는 오류(레벨에 끊긴 참조가 있으면 저장하지 않는다), 할당 실패. 레벨을 잇지 못해도
// 저장한 빈 자료는 남는다. 빈 자료는 굽지 않은 것과 같다.
ROCKS_HLODBUILD_API Result<void> LinkHlodData(Allocator& allocator, EditorPackageSet& packages,
                                              const AssetDatabaseLock& lock,
                                              HlodPublishTarget& target) noexcept;

// 지금 게시된 결과를 out(빈 값)에 읽는다. 자료의 파일이 없으면 out은 빈 채다. 형식이 다른 옛 자료면
// publishId만 읽는다. 그러면 모두 다시 굽는다.
//
// 사용 예:
//   HlodDataValues previous(allocator);
//   auto read = ReadHlodData(allocator, packages, target, previous);
//
// 오류: 패키지를 여는 오류, 표가 규칙에 어긋남 CorruptData, 할당 실패.
ROCKS_HLODBUILD_API Result<void> ReadHlodData(Allocator& allocator, EditorPackageSet& packages,
                                              const HlodPublishTarget& target,
                                              HlodDataValues& out) noexcept;

// values를 자료에 저장한다. 이 저장이 굽기의 확정이다(3.6절의 5). 자료의 소유 기록도 values의 HLOD
// 레벨과 에셋으로 바꾼다. 빈 values를 저장하면 굽기 결과를 지운 것이다. LinkHlodData 뒤에 부른다.
//
// 사용 예:
//   auto committed = CommitHlodData(allocator, packages, lock, target, values);
//
// 오류: values가 표의 규칙에 어긋남 CorruptData, 적힌 에셋이 색인에 없음 NotFound, 자료가 열려 있음
// Busy, 읽기 전용 PermissionDenied, 저장의 오류, 할당 실패. 오류면 파일은 그대로다.
ROCKS_HLODBUILD_API Result<void> CommitHlodData(Allocator& allocator, EditorPackageSet& packages,
                                                const AssetDatabaseLock& lock,
                                                const HlodPublishTarget& target,
                                                const HlodDataValues& values) noexcept;

} // namespace rocks
