#pragma once

#include <Core/Guid.h>
#include <Core/Result.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectHandle.h>

// Prefab 인스턴스 값이 원형에서 물려받은 에셋 문구 id 질의다(Docs/Design/Prefab/
// 10-Pf4Override.ko.md 13.8.3절 LZ5c2b2, Docs/Design/Localization 6.4절 "LZ5c2b").
namespace rocks {

class PrefabWorld;

// 편집 World 객체 target의 자리 path(Text 필드)가 Prefab 원형에서 물려받은 에셋 문구(Localized
// Text) id를 돌려준다. 편집 명령 SetText(Asset)가 지금 id가 이 값과 같으면 새 id를 주어, 원형 id를
// 레벨 패키지가 다른 원문으로 쓰지 않게 한다. EditorBackend WorldInheritedTextHook에 건다.
//
// 인스턴스는 target에서 Outer 사슬을 올라가며 PrefabWorld::InstanceOf가 유효한 첫 객체의 추적
// 인스턴스이고(Component·선언 subobject 노드도 찾는다), 노드는 그 항목 nodes 안 target의 자리다.
// 원형 값은 되돌리기와 같은 값(본문 Record → 노드 기준 Record — 해석된 원형이라 variant·중첩 층
// 값 포함, 인스턴스 자기 override는 보지 않는다)이고 대상 노드만 읽는다(인스턴스 전체 판정 없음).
// 경로는 필드 단계 사슬이고 마지막 단계만 원소(PathSelector::Index — 원소 wire Text인 배열의 그
// 번째)일 수 있다.
//
// null Guid를 돌려주는 경우: Prefab 인스턴스가 아님, 추가 노드(원형에 없음), Key 단계·중간 원소
// 단계 경로, 원형에 그 단위가 없음·원소 범위 밖, 중간 단계 wire가 Record가 아님
// (Optional struct 멤버·스키마가 바뀐 원형), 끝 wire가 기대와 다름, 원형 값이
// Localized가 아님(Empty·Invariant·CodeLiteral). 클래스 기본값에서 온 값이면 클래스 id다.
//
// World 소유 스레드에서 부르고 World·PrefabWorld를 바꾸지 않는다. 질의마다 원형 NodeTable을 읽는다.
//
// 사용 예(Strata 레벨 편집이 World 문서에 건다):
//   document.SetInheritedTextHook(
//       {[](void* context, const World&, ObjectHandle target, PropertyPath path) noexcept {
//            return FindPrefabInheritedTextId(*static_cast<PrefabWorld*>(context), target, path);
//        },
//        &prefabs});
//
// 오류: target null·경로 단계 없음·원형이 Editor 구성이 아님·노드 수가 원형과 다름
// InvalidArgument, 다른 Registry WrongContext, Outer 사슬 읽기 오류(죽은 handle StaleHandle 등),
// NodeTable 읽기 오류·NodeTable 수가 nodes 수와 다름·선언 subobject 소유 표 어긋남 CorruptData,
// 타입 lease·기준 Record 오류, Text·배열 wire 손상 CorruptData, 할당 실패 OutOfMemory.
ROCKS_PREFABEDITOR_API Result<Guid>
FindPrefabInheritedTextId(PrefabWorld& prefabs, ObjectHandle target, PropertyPath path) noexcept;

} // namespace rocks
