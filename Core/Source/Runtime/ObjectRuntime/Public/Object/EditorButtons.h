#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Meta/EditorMetadata.h>
#include <Object/ObjectHandle.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>

// 세부 패널의 버튼 함수를 모으고 부른다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 — UE
// CallInEditor). 에디터 데이터 빌드에만 있다.
namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class TypeRegistry;

// 모은 버튼 하나다. owner가 함수를 선언한 타입의 정보를 붙잡으므로 meta의 글은 이 값이 있는 동안
// 유효하다. 오래 쥐면 그 타입의 등록 해제가 막히므로 화면을 다시 지을 때 함께 버린다.
struct EditorButton {
    TypeLease owner;
    const EditorButtonMeta* meta = nullptr;
};

// type과 그 기반 클래스들의 버튼을 out에 모은다. 같은 이름은 하나로 접고 파생 클래스의 정보를
// 쓴다. 순서는 범주(글자 순), 우선순위, 이름이다. 버튼이 없으면 빈 목록이다.
//
// 오류: 등록되지 않은 type NotFound, 클래스가 아님 TypeMismatch 등 TypeRegistry::Acquire의 오류,
// 할당 실패. 실패하면 out은 빈다.
//
// 사용 예:
//   Array<EditorButton> buttons(allocator);
//   if (auto collected = CollectEditorButtons(types, selectedType, buttons); !collected) { ... }
//   for (const EditorButton& button : buttons) { AddButton(*button.meta); }
ROCKS_OBJECTRUNTIME_API Result<void> CollectEditorButtons(TypeRegistry& types, TypeId type,
                                                          Array<EditorButton>& out) noexcept;

// object의 버튼 함수를 부른다. function은 버튼 정보의 ID(EditorButtonMeta::function)이고, 파생
// 클래스가 그 함수를 재정의했으면 재정의가 돈다. 부르는 동안 편집 호출 구간(EditorScriptScope)을
// 연다. 함수가 바꾼 값은 실행 취소에 남지 않는다. 기록하려면 부르는 쪽(편집 명령)이
// 관찰자를 단 구간(EditorWriteObserver)을 먼저 연다. 그때 C++ 함수는 대상 객체를 부르기 전에
// 알리고, 막힌 변경이 있으면 결과는 그 오류로 끝나지 못한 호출이다.
//
// 결과는 EditorButtonOutcome이다. 부르지 못한 까닭: 죽은 객체 StaleHandle 등 객체 해석 오류, 그
// 객체의 버튼이 아님 NotFound, 스크립트 instance가 없음 NotReady, 스크립트 fault
// DependencyFailed, 스크립트가 도는 중 Busy, 임시 Registry의 스크립트 객체 WrongContext. 스크립트에
// 관한 것은 Sparks가 선언하거나 재정의한 버튼에만 있다. 소유 스레드에서 객체를 빌리지 않은 채
// 부른다.
//
// 사용 예:
//   const EditorButtonOutcome pressed = CallEditorButton(registry, access, object, buttonId);
//   if (!pressed.Succeeded()) { NotifyFailure(pressed.error); }
ROCKS_OBJECTRUNTIME_API EditorButtonOutcome CallEditorButton(ObjectRegistry& registry,
                                                             const ObjectAccessContext& access,
                                                             ObjectHandle object,
                                                             Guid function) noexcept;

} // namespace rocks
#endif
