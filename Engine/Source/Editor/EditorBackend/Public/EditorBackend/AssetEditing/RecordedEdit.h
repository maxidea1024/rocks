#pragma once

#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

// 열린 에셋 객체를 통째로 기록하고 필드를 바로 고치는 편집이다(Docs/Design/MeshEditor 11.4절 1).
// 편집 필드가 아닌 값(메시의 본 계층처럼)을 고치거나 여러 에셋을 한 번에 고치는 도구가 쓴다. 편집
// 필드만 고치면 EditCommands를 쓴다. 소유 스레드 전용이다.

// 기록이 끝난 뒤 한 번 불려 객체를 고치는 함수다. 객체는 스스로 빌린다.
using RecordedWrite = Delegate<Result<void>()>;

// 실행 취소 기록 title 하나를 열고 objects의 지금 값을 모두 기록한 뒤 write를 부른다. 성공하면 고친
// 패키지는 dirty가 되고 문서와 미리보기가 다시 읽는다. 기록이나 write가 실패하면 고친 값을 모두
// 되돌리고 그 오류를 준다. 되돌리지 못했으면 Error 로그를 남기고 reverted가 거짓이다 — 객체가 새
// 값을 가리킬 수 있으므로 write가 쓴 외부 자료(패키지에 둔 bulk)를 떼지 않는다.
//
// 사용 예(메시와 스켈레톤을 함께 고친다):
//   const ObjectHandle objects[] = {mesh, skeleton};
//   bool reverted = false;
//   auto done = EditRecorded(history, packages, "Reimport Skinning Weights", objects,
//                            RecordedWrite::CreateLambda([&]() noexcept { return Apply(); }),
//                            &reverted);
//   if (!done && reverted) { UnstageSkeletalSkin(packages, id, staged); }
//
// 오류: 빈 objects·묶이지 않은 write InvalidArgument, 다른 편집이 열려 있음 Busy, 열린 패키지에
// 없는 객체 NotFound, 읽기 전용이거나 저장할 수 없는 패키지 PermissionDenied(여기까지는 아무것도
// 고치지 않았고 reverted는 참이다), 기록의 오류(RecordObject), write의 오류, 할당 실패.
ROCKS_EDITORBACKEND_API Result<void> EditRecorded(TransactionHistory& history,
                                                  EditorPackageSet& packages, StringView title,
                                                  Span<const ObjectHandle> objects,
                                                  const RecordedWrite& write,
                                                  bool* reverted = nullptr) noexcept;

// 이미 열린 Transaction 안에서 objects를 고치는 EditRecorded다. 바깥 기록 하나에 함께 든다.
// 실패하면 객체만 되돌리고 바깥 Transaction은 열린 채 남는다. 메시 도구의 수락처럼 앞의 편집은
// 살리고 에셋에 적용하는 것만 실패할 수 있을 때 쓴다. title은 로그에 쓴다.
//
// 사용 예:
//   auto token = history.BeginToken("Smooth Mesh");
//   ... 편집 중인 메시를 바꾼다 ...
//   if (auto applied = EditInsideTransaction(history, packages, "Apply Mesh", objects, write);
//       !applied) { /* 앞의 편집은 남는다 */ }
//   (void)token.Value().End();
//
// 오류: 열린 Transaction이 없음 NotFound, 적용 중이거나 다른 편집이 열려 있음 Busy, 나머지와
// reverted는 EditRecorded와 같다.
ROCKS_EDITORBACKEND_API Result<void>
EditInsideTransaction(TransactionHistory& history, EditorPackageSet& packages, StringView title,
                      Span<const ObjectHandle> objects, const RecordedWrite& write,
                      bool* reverted = nullptr) noexcept;

// 도중에 실패한 편집의 열린 Transaction을 취소해 고친 값을 모두 되돌린다. 되돌렸으면 참이다.
// 되돌리지 못했으면 Error 로그를 남기고 Transaction을 닫는다(고친 값과 기록이 남아 사용자가 실행
// 취소할 수 있다).
//
// 사용 예:
//   auto begun = history.Begin(title);
//   ... 고치다가 실패 ...
//   if (CancelFailedEdit(history, begun.Value(), title)) { UnstageMeshSource(packages, id, refs); }
ROCKS_EDITORBACKEND_API bool CancelFailedEdit(TransactionHistory& history, uint64 transaction,
                                              StringView title) noexcept;

} // namespace rocks::editor
