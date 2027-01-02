#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Commands/ButtonPressResult.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/Transactions/ReversalPlan.h>
#include <Object/PropertyPath.h>

namespace rocks::editor {

// 편집 명령이다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.5·18.6절 — 전체
// 계획 22.1절 "같은 validator"). 화면(Inspector·Outliner)과 자동화(스크립트·원격)가 같은 함수를
// 부른다. 모든 검증을 쓰기 전에 끝내고(STD23 — 가장 앞의 이유 하나, revision은 마지막) 아무것도
// 하지 않은 거부는 Rejected·Conflict, 적용을 시작한 뒤의 실패는 Failed다. 소유 스레드 전용이다.
// 문서 표는 명령보다 오래 살아야 한다.
//
// 범위 규칙: 명령은 자기 Transaction 범위를 연다(열린 Transaction이 있으면 중첩 — UE
// FScopedTransaction). 실패하면 깊이 0에서 직접 연 범위만 Cancel하고, 중첩된 범위는 End로 닫는다
// (바깥 묶음의 앞선 명령을 되돌리지 않게 — 쓴 것이 있으면 바깥 묶음에 남는다).
//
// 사용 예(Inspector 커밋):
//   CommandHeader header{++requestId, document.Id(), shownRevision};
//   auto result = commands.SetProperty(header, selected, path.View(), value, &current);
//   if (result.status == CommandStatus::Conflict) { /* current로 행을 다시 그린다 */ }
class ROCKS_EDITORBACKEND_API EditCommands {
public:
    EditCommands(Allocator& allocator, EditDocuments& documents) noexcept;
    // 끝나지 않은 끌기는 시작 값으로 되돌리고 범위를 닫는다(Warning).
    ~EditCommands();

    EditCommands(const EditCommands&) = delete;
    EditCommands& operator=(const EditCommands&) = delete;

    // 여러 명령을 undo 하나로 묶는 Transaction을 연다(transactionId를 돌려준다). 열린 Transaction이
    // 있으면 그 안에 중첩되고 같은 번호다(header.transactionId는 0이거나 그 번호). revision을
    // 검사한다. 오류: 검증 거부(18.6절 1–4단계)·Conflict, Begin 실패 Failed.
    CommandResult BeginTransaction(const CommandHeader& header, StringView title) noexcept;

    // header.transactionId(열린 Transaction 번호여야 한다)의 범위 하나를 닫는다. 끌기 중이면
    // Busy다.
    CommandResult EndTransaction(const CommandHeader& header) noexcept;

    // header.transactionId의 Transaction 전체를 취소한다(TransactionHistory::Cancel). 다른 쪽이 연
    // Transaction 안에 중첩된 범위(깊이 2 이상)는 취소할 수 없다 — TransactionMismatch.
    CommandResult CancelTransaction(const CommandHeader& header) noexcept;

    // targets의 path를 value로 쓴다(EditField — kind Committed). 18.6절 1–8단계를 모두 본다.
    // Conflict면 conflictValues(주면)에 대상 순서로 지금 값을 채운다. 일부 대상만 쓰였으면
    // Failed이고 outcome이 대상별 수를 알린다. title은 자기 범위 제목이다(비면 "Set Property" —
    // Inspector는 "Edit {Name}", Docs/Design/RocksStrata 29장 STD110. 복사해 둔다).
    CommandResult SetProperty(const CommandHeader& header, Span<const ObjectHandle> targets,
                              PropertyPath path, const FieldValue& value,
                              Array<FieldValue>* conflictValues = nullptr,
                              StringView title = {}) noexcept;

    // targets의 Text 자리 path(필드·struct 멤버·배열 원소·Map 값)를 requests로 정한 Text로
    // 쓴다(Docs/Design/Localization 6.4절 "LZ5c1 구현 규칙" — 인스펙터 Text 편집기, UE
    // STextPropertyEditableTextBox 확정). requests는 하나(모든 대상에 같은 요청)거나 대상마다
    // 하나(대상 순서 — 형태가 섞인 선택에서 대상마다 형태를 두거나 바꿀 때)다. 값은 대상마다
    // 정한다:
    // - Asset: 지금 값이 에셋 문구이고 같은 패키지(대상의 outermost 객체와 그 안 객체)에서 그 id를
    //   쓰는 Text 자리가 모두 이번 명령이 고쳐 쓰는(Keep이 아닌) 대상 자리이며 같은 패키지의 앞
    //   대상이 그 id를 두지 않았으면 그 id를 둔다(원문만 바뀐다 — 번역은 낡음). 아니면 새 무작위
    //   Guid다. sourceRevision은 CodeTextSourceRevision(source)다. 패키지는 한 번씩만 훑는다.
    // - Invariant: Text::FromValue(source). Code: Text::FindCodeText(key).
    // - Keep: 그 대상은 지금 값 그대로다(대상마다 요청일 때 — 형태가 섞인 선택의 나머지).
    // 빈 source는 빈 Text다(Asset·Invariant). 이미 그 값(IsIdentical)인 대상은 쓰지 않고, 모두
    // 그렇다면 기록 없이 Success다. 18.6절 1–8단계(필드 몫과 대상마다 경로 쓰기 검사·문서 고유
    // 검증 포함)를 본 뒤 범위 하나(title, 비면 "Set Text")에서 쓴다. 거부: 경로 끝 값이 Text가 아님
    // TypeMismatch, Asset 원문의 서식 문법 오류(Localization ValidateTextPattern)·원문 한도·UTF-8
    // 오류 InvalidValue(원인 InvalidArgument·CapacityExceeded·그 검사 오류), 키 문법
    // InvalidValue(InvalidArgument), 없는 코드 문구 키 InvalidValue(NotFound), 정의되지 않은
    // form InvalidValue(InvalidArgument), requests 수가 1도 대상 수도 아님
    // InvalidValue(InvalidArgument). 요청마다의 거부는 그 대상 색인(요청이 하나면 NoTargetIndex)을
    // 싣는다. 패키지 순회·id 발급 실패는 쓰기 전이라 기록 없이 Failed(그 오류)다.
    //
    // 사용 예(Inspector Text 칸 확정):
    //   const TextEditRequest request{.form = TextEditForm::Asset, .source = typed};
    //   auto result = commands.SetText(header, selected, path,
    //                                  Span<const TextEditRequest>(&request, 1), "Edit Label");
    CommandResult SetText(const CommandHeader& header, Span<const ObjectHandle> targets,
                          PropertyPath path, Span<const TextEditRequest> requests,
                          StringView title = {}) noexcept;

    // targets의 컨테이너를 op로 바꾼다(18.6절 명령 표, Docs/Design/RocksStrata 29장 ST6b3b
    // 세부 2). path는 Add·Clear면 컨테이너 필드 경로(끝 선택자 없음), Insert·Delete·Duplicate면
    // 원소 경로(배열 Index, Set·Map Delete Key)다. 1–6단계의 필드 몫(컨테이너 필드로)과 8단계를
    // 본다. 거부: 컨테이너가 아님·op나 선택자가 종류에 맞지 않음 TypeMismatch, 정적 배열·struct
    // 원소 Duplicate NotEditable, 원소 번호가 원소 수 이상·상한 도달·기본 키가 이미 있음·지울 키
    // 없음 InvalidValue(원인 오류 InvalidArgument·CapacityExceeded·AlreadyExists·NotFound, 대상
    // 색인). 새 원소는 영 값이고 enum은 값 0 열거자(없으면 첫 열거자)다. title은 자기 범위
    // 제목이다(비면 "Add Element"·"Clear Elements"·"Insert Element"·"Delete Element"·"Duplicate
    // Element").
    //
    // 사용 예(Inspector 배열 머리 추가 단추):
    //   const PathStep steps[] = {{NumbersId}};
    //   auto result = commands.EditContainer(header, selected, PropertyPath{steps},
    //                                        ContainerOp::Add);
    CommandResult EditContainer(const CommandHeader& header, Span<const ObjectHandle> targets,
                                PropertyPath path, ContainerOp op, StringView title = {}) noexcept;

    // targets의 Optional 필드 path(끝 선택자 없음)를 켜거나 끈다(18.6절 명령 표, Docs/Design/
    // RocksStrata 29장 ST6b3c 세부 2 — UE IPropertyHandleOptional::SetOptionalValue·
    // ClearOptionalValue). set이면 모든 대상을 기본 값으로 set하고(이미 set인 대상도 — UE "Set all
    // to Value"), 아니면 set인 대상만 unset으로 만든다. 단일 값 Optional은 기본 값(EditContainer
    // 새 원소 규칙)을 present로 쓰고, Optional<값 struct>는 struct 기본 값을 만든다. 1–6단계의 필드
    // 몫과 8단계를 본다. 거부: Optional 필드가 아니거나 끝 선택자가 있음 TypeMismatch, 기본 enum
    // 값을 정하지 못함 InvalidValue. title은 자기 범위 제목이다(비면 "Set Optional"·"Clear
    // Optional").
    //
    // 사용 예(Inspector "Set to Value" 단추):
    //   const PathStep steps[] = {{MaybeCountId}};
    //   auto result = commands.SetOptional(header, selected, PropertyPath{steps}, true);
    CommandResult SetOptional(const CommandHeader& header, Span<const ObjectHandle> targets,
                              PropertyPath path, bool set, StringView title = {}) noexcept;

    // targets의 InstancedStruct 값 path(필드·struct 멤버·배열 원소 Index·Map 값 Key)를 struct
    // type의 기본 값으로 바꾸거나(type이 0이면 비운다) 한다(18.6절 명령 표, 29장 ST6b3c 세부 2 —
    // UE SInstancedStructPicker "Set Struct", InitializeAs). 같은 형이어도 기본 값으로 바꾸고,
    // 비우기는 이미 빈 대상을 바꾸지 않는다. 1–6단계의 필드 몫(끝 선택자를 뗀 필드 경로로)과
    // 8단계를 본다. 거부: 값이 InstancedStruct가 아님 TypeMismatch, type 미등록
    // InvalidValue(NotFound), struct가 아님·담을 수 없음·Base 자신이나 파생이 아님
    // InvalidValue(InvalidArgument), 원소 번호가 원소 수 이상·Map 키 없음
    // InvalidValue(InvalidArgument·NotFound, 대상 색인). 위치 깊이 + struct 깊이가 MaxStructDepth를
    // 넘으면 쓰기에서 Failed다. title은 자기 범위 제목이다(비면 "Set Struct").
    //
    // 사용 예(Inspector 형 콤보):
    //   const PathStep steps[] = {{PayloadId}};
    //   auto result = commands.SetInstancedType(header, selected, PropertyPath{steps},
    //                                           GeneratedType<WeaponRow>::Id());
    CommandResult SetInstancedType(const CommandHeader& header, Span<const ObjectHandle> targets,
                                   PropertyPath path, TypeId type, StringView title = {}) noexcept;

    // targets의 안쪽 객체 path(ROCKS_PROPERTY(Instanced)인 필드, 배열 원소 Index, Map 값 Key)에
    // type의 새 객체를 만들어 넣거나(type이 0이면) 비운다(Docs/Design/RocksStrata/
    // 64-InlineObjects.ko.md 64.3절 — UE "Set Class"). 객체의 Outer는 대상이고, 대상마다 하나씩
    // 만든다. 같은 타입이어도 새로 만든다. 가리키던 객체는 다른 곳에서 강하게 가리키지 않으면
    // 지운다. 모두 실행 취소 하나다. 거부: 안쪽 객체를 다루지 않는 문서 UnsupportedDocument,
    // Instanced가 아니거나 참조 하나를 가리키지 않는 path TypeMismatch, 만들 수 없는 type(추상,
    // 에셋, Actor, 필드 필터에 맞지 않음)과 NoClear 필드 비우기와 없는 원소 InvalidValue. 쓰기
    // 시작한 뒤의 오류는 Failed이고, 이 명령의 범위가 가장 바깥이면 모두 되돌린다. title은 자기
    // 범위 제목이다(비면 "Set Class").
    //
    // 사용 예(Inspector 클래스 콤보):
    //   const PathStep steps[] = {{ModifiersId, PathSelector::Index, 0}};
    //   auto result = commands.SetInlineObject(header, selected, PropertyPath{steps},
    //                                          ObjectTypeIdOf<HealModifier>());
    CommandResult SetInlineObject(const CommandHeader& header, Span<const ObjectHandle> targets,
                                  PropertyPath path, TypeId type, StringView title = {}) noexcept;

    // targets의 path를 대상마다 노드 기준 값(클래스 기본값, 선언 subobject는 소유 클래스의
    // subobject 기본값)으로 되돌린다(18.6절 명령 표, 29장 STD114·ST6c2 세부 3 — UE
    // FPropertyHandleBase::ResetToDefault). path는 선택자 없는 필드 단계(최상위 필드·struct
    // 멤버)다. 1–6단계의 필드 몫과 8단계를 본 뒤 범위를 열고 ObjectSerialization
    // EditRevertToNodeBaseline을 부른다(기준과 같은 대상은 쓰지 않는다 — 모두 같으면 기록 없이
    // Success). 거부: 선택자 있는 단계 TypeMismatch(Unsupported). 기준 없음(레코드 없는 타입)·계획
    // 실패는 쓰기 전이라 기록 없이 Failed(그 오류)다. title은 자기 범위 제목이다(비면 "Reset to
    // Default").
    //
    // 사용 예(Inspector 되돌리기 화살표):
    //   const PathStep steps[] = {{LimitId}};
    //   auto result = commands.ResetToDefault(header, selected, PropertyPath{steps});
    CommandResult ResetToDefault(const CommandHeader& header, Span<const ObjectHandle> targets,
                                 PropertyPath path, StringView title = {}) noexcept;

    // targets의 path에 있는 저장되는 객체 참조(SoftEntityId)가 object를 가리키게 한다(18.6절 명령
    // 표, 29장 ST6d16). object가 null이면 비운다. path는 그 값까지의 경로다(필드, struct 멤버, 배열
    // 원소 Index, Map 값 Key). object는 Actor나 그 아래 객체이고 대상과 다른 Level에 있어도 된다.
    // 저장되는 값은 대상이 속한 Level에 따라 다르므로 명령이 대상마다 만든다. 값 전체가 한 번에
    // 바뀐다. 이미 그 값인 대상은 쓰지 않고, 모두 그렇다면 기록 없이 Success다. 필드의
    // AllowedTypes는 보지 않는다(고르는 쪽이 지킨다).
    //
    // 거부: 값이 SoftEntityId가 아님 TypeMismatch, World 문서가 아님 TypeMismatch(Unsupported),
    // object가 이 World의 Actor나 그 아래 객체가 아님 InvalidValue(InvalidArgument, 대상 색인).
    // 나머지는 SetProperty의 1–6단계와 8단계다. title은 자기 범위 제목이다(비면 "Set Reference").
    //
    // 사용 예(고른 Component들이 지형 Actor를 가리키게):
    //   auto result = commands.SetEntityReference(header, components, path.View(), terrain,
    //                                             "Edit Terrain");
    CommandResult SetEntityReference(const CommandHeader& header, Span<const ObjectHandle> targets,
                                     PropertyPath path, ObjectHandle object,
                                     StringView title = {}) noexcept;

    // target의 path에 있는 저장되는 객체 참조(SoftEntityId)를 비운다. 가리키던 객체를 지우며 남는
    // 참조를 함께 치울 때 쓴다. 사용자가 그 필드를 고치는 것이 아니므로 화면에 내놓지 않은 필드,
    // DisplayOnly, EnableIf로 꺼진 필드도 받고, InstancedStruct에 담긴 값도 받는다. 나머지는
    // SetEntityReference에 null을 준 것과 같다. title이 비면 "Clear Reference"다.
    //
    // 거부: 값이 SoftEntityId가 아님 TypeMismatch(원인은 읽기 오류). 필드가 ReadOnly이고 setter가
    // 없으면 쓰지 못해 Failed다.
    CommandResult ClearEntityReference(const CommandHeader& header, ObjectHandle target,
                                       PropertyPath path, StringView title = {}) noexcept;

    // targets의 에디터 버튼 함수 function(EditorButtonMeta::function)을 준 순서대로 부르고, 바뀐
    // 값을 undo 하나로 남긴다(Docs/Design/ScriptRuntime/55-EI13.ko.md 55.4절 EI13b2b — UE
    // CallInEditor). 함수가 무엇을 바꾸는지 몰라도 된다: 저장되는 필드라면 함수가 직접 쓴 다른
    // 객체의 값까지 기록하고, 바뀐 것이 없으면 기록도 dirty도 남기지 않는다. 함수 안의 편집 명령과
    // 기록 진입점은 같은 undo에 든다. title은 자기 범위 제목이다(비면 "Press Button" — Inspector는
    // 버튼의 표시 이름을 준다).
    //
    // 객체 하나라도 실패하면 거기서 멈추고 앞선 객체까지 모두 되돌린다(Failed). 되돌리는 것은
    // 저장되는 필드뿐이다. World의 객체 생성과 파괴는 필드로 되돌릴 수 없어 거부된다
    // (Unsupported). 고칠 수 없는 패키지의 객체를 바꾸면 PermissionDenied다. 함수가 편집이나
    // Transaction을 열어 두거나 이 Transaction을 스스로 끝내려 하면 Busy다(끝내는 것은 거절된다).
    // targets와 title은 복사하므로 함수가 선택 목록을 바꿔도 된다.
    //
    // 1–5단계와 8단계를 본다. 열린 Transaction 안에서는 부를 수 없다(Busy — 실패했을 때 바깥
    // 편집까지 취소하게 된다). World 문서가 Tick·hook 안이어도 Busy다. 그 객체의 버튼이 아닌
    // function은 Failed(NotFound)다.
    //
    // 사용 예(Inspector 버튼):
    //   auto pressed = commands.PressButton(header, selected, button.meta->function, label);
    //   if (!pressed.command.IsSuccess()) { NotifyFailure(pressed); }
    ButtonPressResult PressButton(const CommandHeader& header, Span<const ObjectHandle> targets,
                                  Guid function, StringView title = {}) noexcept;

    // 함수 편집이다(18.6절 명령 표 — MeshEditor MXR7, UE FScopedTransaction + UObject::Modify +
    // 직접 쓰기). 경로 값 하나로 나타낼 수 없는 고치기(정렬된 테이블에 항목 넣기, 여러 필드를 함께
    // 고치는 함수)를 undo 하나로 한다. fields는 apply가 고칠 최상위 필드
    // ID다(1–MaxPropertyPathSteps개). 1–6단계의 필드 몫(필드마다)과 8단계를 본 뒤 범위를 열고
    // EditObjects 한 번으로 대상마다 apply(object, targetIndex)를 부른다(항목은 필드마다 Committed
    // — 타입 hook BeforeEdit·AfterEdit와 기록이 그 필드로 불린다). apply는 바뀌었는지를
    // 돌려준다(거짓이면 그 대상은 기록하지 않고 outcome.unchanged에 센다 — 모든 대상이 그렇다면
    // 기록 없이 Success. 참이면 명령이 fields 통지를 낸다 — 경로 쓰기와 같다).
    //
    // apply 계약: fields 밖을 바꾸지 않는다(undo 기록은 fields 값만 잡는다). 실패는 그 대상만의
    // 실패다(Failed — outcome.partial). 쓴 대상이 하나도 없으면 일부 쓴 값을 되돌리고 기록을 남기지
    // 않는다. 다른 대상은 썼거나 바깥 범위가 열려 있으면 실패한 대상의 값도 기록에 남아 undo가
    // 돌린다. 앞선 값을 기록하지 못하면 apply를 부르지 않는다(Failed — outcome.failed). apply
    // 안의 명령은 Busy다(편집 관찰자 Before·After 사이). apply는 호출 동안만 빌린다(약한 바인딩의
    // 대상이 사라지면 그 뒤 대상은 Destroyed). 모든 대상이 편집에 들어가므로 바뀌지 않은 대상의
    // 패키지도 중첩 묶음에서는 dirty로 남을 수 있다(UE Modify와 같다).
    //
    // 거부: 빈 fields·상한 초과·영 ID·같은 필드 둘·묶이지 않은 apply InvalidValue(InvalidArgument),
    // 풀리지 않는 필드 UnknownField, DisplayOnly·ReadOnly·setter 필드(apply는 setter를
    // 지나지 않는다 — 같은 값 생략·Apply·통지가 setter에 있다)·canEdit 거부 NotEditable, EnableIf
    // 거짓 Disabled. 다만 조건이 읽는 필드가 fields에 함께 있으면 그 EnableIf는 보지 않는다(켜면서
    // 값을 쓰는 편집 — apply가 조건까지 정한다). 7단계 CheckEdit는 값 검사라 보지 않는다. 화면에
    // 내놓지 않은 필드(노출 None — 도구가 다루는 레이어 스택 등)는 받는다.
    // title은 자기 범위 제목이다(비면 "Edit Fields" — UE 글이 있으면 그것을 준다).
    //
    // 사용 예(섹션 정보 테이블에 항목 넣기 — MeshEditor 7.3절):
    //   const Guid fields[] = {SectionInfoFieldId};
    //   auto result = commands.EditFields(
    //       header, Span<const ObjectHandle>(&mesh, 1), fields,
    //       Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
    //           [&](ObjectHandle object, uint32) noexcept -> Result<bool> {
    //               return SetSectionCastShadow(registry, object, lod, section, true);
    //           }),
    //       "Persona editor: Set Shadow Casting For Section");
    CommandResult EditFields(const CommandHeader& header, Span<const ObjectHandle> targets,
                             Span<const Guid> fields,
                             const Delegate<Result<bool>(ObjectHandle, uint32)>& apply,
                             StringView title = {}) noexcept;

    // 기록부 Undo·Redo다(revision을 검사한다). 되돌릴 것이 없거나 적용이 실패하면 Failed(그
    // 오류)다. 첫 단계를 쓴 뒤의 실패(구조 단계를 되쓰지 못함 — 그 오류, 대상별 실패 — 첫 오류)도
    // Failed이고 outcome이 객체별 수를 알린다(18.9절 "쓴 뒤 실패").
    CommandResult Undo(const CommandHeader& header) noexcept;
    CommandResult Redo(const CommandHeader& header) noexcept;
    // 고른 Transaction들을 거꾸로 쓰는 새 Transaction 하나를 더한다(TransactionHistory::Reverse —
    // Docs/Design/RocksStrata/15-Transactions.ko.md 15.16절, revision을 검사한다). 결과의
    // transactionId가 그 번호다. 되돌릴 것이 없으면 성공이고 0이다. 일부를 쓰지 못해 모두
    // 취소했으면 Failed(그 오류)다. outcome은 null이 아니면 되돌린 수와 남긴 수를 받는다.
    //
    // 사용 예:
    //   ReversalOutcome outcome;
    //   const uint64 ids[] = {turnTransaction};
    //   auto result = commands.Reverse(header, ids, {}, "Undo Assistant Changes", &outcome);
    CommandResult Reverse(const CommandHeader& header, Span<const uint64> transactions,
                          const ReversalFilter& filter, StringView title,
                          ReversalOutcome* outcome = nullptr) noexcept;

    // 문서 선택을 바꾼다(SelectionSet::Apply, 자기 범위 "Select" — UE "Clicking on Elements").
    // 선택은 내용이 아니므로 revision을 검사하지 않고 읽기 전용 문서에서도 된다. 바뀐 것이 없으면
    // 기록이 남지 않는다. 선택 거부(Busy 등)는 Rejected다. title은 자기 범위 제목이다(비면
    // "Select" — UE 기록 제목은 부르는 쪽이 준다: viewport 클릭 "Clicking on Elements"·빈 곳
    // "Clicking Background"·사각형 "Marquee Select", 18.6절 개정 23).
    CommandResult Select(const CommandHeader& header, const SelectionEdit& edit,
                         StringView title = {}) noexcept;

    // Select가 새로 고르려는 대상마다 물을 함수를 단다(Docs/Design/RocksStrata 51장 51.8절 — 편집
    // 모드의 선택 막기). 하나만 둘 수 있고 빈 Delegate를 주면 뗀다. 거부된 대상만 빠지고 결과의
    // selection.refused로 센다. 모두 거부되면 선택은 그대로이고 결과는 성공이다(까닭은 거르는 쪽이
    // 알린다). 묻지 않는 것: 이미 고른 대상, 빼기, 실행 취소, 새로 만든 Actor를 고르기
    // (WorldCommands). 부르는 쪽은 자기가 사라지기 전에 떼야 한다. 거르는 함수 안에서 부르면 안
    // 된다.
    //
    // 사용 예:
    //   commands.SetSelectionFilter(SelectionFilter::CreateLambda(
    //       [this](DocumentId document, ObjectHandle object) noexcept {
    //           return AllowsSelection(document, object);
    //       }));
    void SetSelectionFilter(SelectionFilter&& filter) noexcept;

    // 끌기를 시작한다(18.6절 명령 표 — 기록부 토큰을 열고 InteractiveEdit::Begin). 결과의
    // transactionId가 끌기 번호다(뒤 Update·Commit·Cancel의 header.transactionId). 끝날 때까지 그
    // Registry의 다른 명령은 Busy다(끌기 자신의 Update·Commit·Cancel은 빠진다). 값은 보지 않고
    // 18.6절 1–6단계(필드 몫)·8단계(revision)를 본다. targets·path는 복사해 둔다. title은 토큰
    // 제목이다(비면 "Set Property" — SetProperty와 같다).
    CommandResult BeginInteractive(const CommandHeader& header, Span<const ObjectHandle> targets,
                                   PropertyPath path, StringView title = {}) noexcept;

    // 끌기 중의 값을 쓴다(kind Interactive — 기록은 Commit 때 하나). 값마다 형식·범위를 다시 본다
    // (사용자 출처는 자른다). 거부된 갱신은 Rejected이고 끌기는 계속된다. revision은 검사하지
    // 않는다.
    CommandResult UpdateInteractive(const CommandHeader& header, const FieldValue& value) noexcept;

    // 마지막 값을 쓰고 끝낸다(undo 하나). 거부된 값은 Rejected이고 끌기는 계속된다. 코어 Commit이
    // 쓰기 전에 실패하면(묶음 게시 Busy 등) Failed이고 끌기는 남는다(다시 Commit하거나 Cancel한다).
    // 끌기의 갱신·취소가 부른 hook·관찰자 안에서 같은 끌기의 Update·Commit·Cancel을 부르면 Busy다.
    CommandResult CommitInteractive(const CommandHeader& header, const FieldValue& value) noexcept;

    // 시작 값으로 되돌리고 끝낸다(기록 없음 — 범위는 End로 닫는다. 묶음의 앞선 명령은 남는다). 끌기
    // 중 문서가 읽기 전용이 되어도 받는다(내용을 시작 값으로 되돌릴 뿐이다).
    CommandResult CancelInteractive(const CommandHeader& header) noexcept;

    // document의 끝나지 않은 끌기를 모두 취소한다(Docs/Design/RocksStrata/19-EditDocuments.ko.md
    // 19.5절 문서 닫기 1 — 셸이 문서를 닫기 전에 부른다). 시작 반대 순서로 시작 값으로
    // 되돌리고(기록 없음) 범위를 End로 닫고 지운다. 되돌리기가 실패한 끌기도 지운다(Warning — 값은
    // 끌기 중 값으로 남을 수 있다). 낸 값은 취소한 수다(없으면 0). 오류: 어느 끌기라도 자기
    // 갱신·취소의 hook·관찰자 안이거나 그 문서 기록부의 명령 진입 검사(CheckCommandEntry — 적용
    // 중·추적기 콜백·기록 통지 중)가 거부하면 그 오류(Busy 등 — 아무것도 바꾸지 않는다).
    //
    // 사용 예(문서 닫기):
    //   if (auto canceled = commands.CancelDocumentDrags(document.Id()); !canceled) { return ...; }
    //   (void)editing.CloseDocument(document);
    // 문서의 문(EditDocumentGate)이 닫혀 있으면 그 오류다(끌기는 그대로다).
    Result<usize> CancelDocumentDrags(DocumentId document) noexcept;

private:
    // 진행 중인 끌기다(정의는 EditCommands.cpp).
    struct Drag;

    // header의 문서·끌기 번호에 맞는 끌기다(없으면 TransactionMismatch로 거부하고 null).
    Drag* FindDrag(const CommandHeader& header, CommandResult& result) const noexcept;

    // Update·Commit의 값 갱신이다.
    CommandResult StepInteractive(const CommandHeader& header, const FieldValue& value,
                                  bool commit) noexcept;

    void RemoveDrag(const Drag* drag) noexcept;

    Allocator& allocator_;
    EditDocuments& documents_;
    Array<UniquePtr<Drag>> drags_;
    SelectionFilter selectionFilter_;
};

} // namespace rocks::editor
