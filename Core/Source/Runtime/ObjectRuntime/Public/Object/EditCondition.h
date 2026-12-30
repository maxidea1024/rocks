#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/EditorMetadata.h>
#include <Meta/PropertyPathSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/PathTarget.h>

// 편집 조건 평가다(Docs/Design/EditorMetadata 3.4·3.4.1절 — CU1c2). MetaCompiler가 EnableIf·ShowIf
// 식을 후위 연산 표(EditConditionProgram)로 만들어 필드 편집 블록에 싣고, Inspector(UiToolkit 35장
// PropertyGrid)가 행마다 이 함수로 비활성·숨김을 정한다. 편집 데이터
// 조합(ROCKS_WITH_EDITOR_DATA)에만 있다. UE EditConditionParser·EditConditionContext 대응이고, 식
// 파서는 실행 중에 없다.
#if ROCKS_WITH_EDITOR_DATA
namespace rocks {

class ObjectRegistry;
class TypeRegistry;
class Allocator;

// 평가 결과다. Indeterminate는 여러 대상의 값이 갈릴 때다(EnableIf면 편집 가능·섞인 체크 상자,
// ShowIf면 보인다 — 3.4절).
enum class EditConditionResult : uint8 {
    False,
    True,
    Indeterminate,
};

// 식을 가진 필드의 주인 하나다. 클래스 필드면 target이 객체이고 ownerPath는 비어 있다. struct
// 멤버면 ownerPath가 target에서 그 struct 값까지의 경로(객체 안 struct 필드·컨테이너 원소)이거나,
// target이 분리된 struct 값(PathTarget::Value)이고 ownerPath가 비어 있다. ownerPath는 비소유
// view라 평가하는 동안 유효해야 한다.
struct EditConditionOwner {
    PathTarget target;
    PropertyPath ownerPath{};
};

// 평가 문맥이다. registry·access는 필드 읽기(PathRead)와 함수 호출(FunctionCall), types는 함수
// 조회(TypeRegistry::FindFunction(functionType, function)), allocator는 읽은 값·호출 frame이 쓴다.
// owners는 대상 전부다(Inspector 다중 선택). ownerType·field·fieldPath는
// 진단(로그)용이다(fieldPath가 비면 로그에 필드 ID를 적는다).
struct EditConditionTarget {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    TypeRegistry* types = nullptr;
    Allocator* allocator = nullptr;
    Span<const EditConditionOwner> owners{};
    Guid ownerType{};
    Guid field{};
    StringView fieldPath{};
};

// owners마다 program을 평가해 모두 같으면 그 값, 갈리면 Indeterminate를 돌려준다. ops가 빈
// program(조건 없음)은 True다. 소유 스레드 전용이다.
//
// 참조 null 비교에서 Weak 참조는 handle이 비었거나 대상이 이미 소멸했으면 null이다(UE가 해석한
// 포인터로 보는 것과 같다).
//
// 오류: 문맥 포인터가 null·owners가 빔·struct 주인에 멤버 함수 호출·경로가 단계 한도를 넘음은
// InvalidArgument, 읽은 값이나 함수 반환의 종류가 표와 맞지 않으면 TypeMismatch, 그 밖에는 필드
// 읽기(PathRead)·함수 조회(FindFunction)·호출(Invoke)·Weak 대상 확인(Resolve)의 오류와 함수
// 자신의 실패 코드다. 실패하면 (필드, 표, 오류 코드)마다 프로세스에서 한 번 Error 로그(카테고리
// Object.EditCondition — 필드 경로·원문·원인)를 남긴다(표는 EnableIf·ShowIf를 가른다). 호출자는
// 실패를 EnableIf면 편집 가능, ShowIf면 보임으로 다룬다(3.4절).
//
// 사용 예:
//   const FieldEditorMeta* meta = field.editor;
//   EditConditionOwner owner{PathTarget(actor)};
//   EditConditionTarget target{&registry, &access, &types, &allocator, {&owner, 1},
//                              schema.id, field.id, "Light.intensity"};
//   auto enabled = EvaluateEditCondition(target, meta->enableIf);
//   const bool editable = !enabled || enabled.Value() != EditConditionResult::False;
ROCKS_OBJECTRUNTIME_API Result<EditConditionResult>
EvaluateEditCondition(const EditConditionTarget& target,
                      const EditConditionProgram& program) noexcept;

} // namespace rocks
#endif
