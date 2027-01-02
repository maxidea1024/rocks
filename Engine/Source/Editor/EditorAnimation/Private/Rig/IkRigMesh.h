#pragma once

#include <Core/Result.h>
#include <IkRig/IkHierarchy.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// rig를 맞춰 볼 메시의 본이다(Docs/Design/IkRig 6.6절). 자동 만들기, 사슬 찾기, 연결 검사가 쓴다.
// 메시를 열어 본을 복사하고 붙들지 않는다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto hierarchy = ReadIkRigMesh(packages, rig.previewMesh.asset, allocator);
//   if (!hierarchy) { ... 메시가 없다고 알린다 ... }
//
// 오류: 빈 id이거나 없는 에셋 NotFound, 스켈레탈 메시가 아님 TypeMismatch, 메시에 스켈레톤이 없음
// NotReady, 본이 스켈레톤과 맞지 않음(로그에 까닭이 남는다), 할당 실패.
Result<IkHierarchy> ReadIkRigMesh(EditorPackageSet& packages, AssetId mesh,
                                  Allocator& allocator) noexcept;

} // namespace rocks::editor
