#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Inspector/FieldHandle.h>
#include <ToolElements/PropertyGrid/PropertyGridValueWidth.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Element;
class TextShaper;
struct PropertyGridItem;

} // namespace rocks::ui

namespace rocks::editor {

// 값 칸 글자 크기 기본값이다(UE IDetailLayoutBuilder::GetDetailFont — PropertyWindow.NormalFont,
// Small 8).
inline constexpr float InspectorValueFontSize = ui::SmallFontSize;

// 기본 공장의 등록 주인 이름이다(Inspector 모듈).
inline constexpr StringView InspectorDefaultEditorsOwner = "Inspector";

// 등록부 하나가 받는 공장 수의 상한이다(넘으면 CapacityExceeded).
inline constexpr usize InspectorMaxValueEditors = 1024;

// 값 칸을 만들 UI 문맥이다(Inspector 보기가 준다 — 셰이퍼·플랫폼·글자 크기).
struct InspectorUiContext {
    SharedPtr<ui::TextShaper> shaper{};
    ui::Platform platform{};
    float fontSize = InspectorValueFontSize;
};

// 값 칸 공장 인자다(Docs/Design/RocksStrata 29.4절 4). handle은 그 행의 값 연결이고(값 바꿈은
// handle로만 보낸다) item은 격자 서술(undetermined·readOnly·표시 이름), allocator는 격자가 준 행
// allocator다. 참조는 공장 호출 동안만 유효하다 — 콜백은 handle을 값으로 복사해 쥔다.
struct InspectorValueArgs {
    const FieldHandle& handle;
    const ui::PropertyGridItem& item;
    Allocator& allocator;
    const InspectorUiContext& ui;
};

// 값 칸 다시 보이기다(Docs/Design/RocksStrata 29장 STD113 — UE 값 위젯이 매 그리기에 handle을
// 다시 읽는 것과 같은 결과). 원본이 revision 변화로 값을 다시 읽은 뒤, 초점·끌기 밖의 살아 있는
// 칸마다 부른다. element는 공장이 만든 칸, args는 그 행의 새 서술이다. 칸은 args.handle을 다시 읽어
// 보이고 사용자 편집 사건(쓰기)을 내지 않는다. 실패는 그 오류다(원본이 Warning 하나 — 칸은 앞 값
// 그대로).
using InspectorValueSync =
    Delegate<Result<void>(ui::Element& element, const InspectorValueArgs& args)>;

// 공장이 만든 값 칸이다. sync가 비면 그 칸은 행을 다시 묶을 때(격자 Refresh)만 새 값을 보인다.
struct InspectorValueCell {
    SharedPtr<ui::Element> element{};
    InspectorValueSync sync{};
    // 참이면 초점이 칸 안에 있어도 sync를 부른다(29장 ST6d23). 치던 글자를 잃을 일이 없는 칸에
    // 쓴다: 곡선 화면에 초점을 둔 채 되돌려도 곡선이 따라온다. 이 행의 끌기 중에는 부르지 않는다.
    bool syncsWhileFocused = false;
};

// 값 칸 공장이다(UE IPropertyTypeCustomization::CustomizeHeader의 값 칸 몫). 실패는 그 오류다(행
// 묶기가 실패한다). 함수는 등록한 모듈 안에 있으므로 모듈이 내리기 전에 UnregisterOwner로 지운다
// (sync 위임도 그 모듈 코드다 — 모듈을 내리기 전에 그 등록부를 쓰는 Inspector 보기를 닫는다).
using InspectorValueFactory =
    Result<InspectorValueCell> (*)(const InspectorValueArgs& args) noexcept;

// struct 공장으로 만든 값 칸의 행 모양이다(InspectorValueEditors::RegisterStruct).
struct InspectorStructCellOptions {
    // 거짓이면 멤버 행을 보이지 않는다. 값 칸 하나가 struct 전체를 대신할 때 쓴다(UE
    // CustomizeChildren을 비워 두는 것). 멤버 행은 그대로 있어서 FieldHandle::Child·SetMembers는
    // 된다.
    bool showMembers = true;
    // 값 칸의 폭이다(비면 struct 행의 기본 폭).
    Optional<ui::PropertyGridValueWidth> valueWidth{};
};

// 플랫폼 이름 목록 함수다(29장 ST6d8 — 플랫폼별 값의 더하기 메뉴). out(빈 배열로 온다)에
// TargetProfile id를 둔다 — 순서는 상관없다(메뉴가 이름 순서로 놓는다). 메뉴를 펼칠 때마다, 그리고
// 행을 다시 지을 때마다 편집기 스레드에서 불린다. 실패는 그 오류다.
using InspectorPlatformLister = Delegate<Result<void>(Array<String>& out)>;

// 값 칸 공장 등록부다(Docs/Design/RocksStrata 29장 STD112 — UE FPropertyEditorModule의
// RegisterCustomPropertyTypeLayout과 기본 값 위젯 고르기). 값 종류(ValueKind)마다 기본 공장 하나,
// struct TypeId마다 사용자 정의 공장 하나, 필드 ID마다 필드 공장 하나다(Localization 8.4절
// "LZ5e5b 구현 규칙" LZ5e5b3 — UE IDetailCustomization이 속성 하나의 값 칸을 바꾸는 몫). Inspector
// 원본의 찾기 순서는 필드 공장(그 필드 자신의 행 — 원소 행은 아니다) → struct TypeId 공장 → 값 종류
// 공장이다. 같은 열쇠를 두 번 등록하면 AlreadyRegistered다(UE는 덮어쓴다 — Rocks는 조용히
// 바꾸지 않는다). 소유 스레드(편집기 스레드) 전용이다.
//
// 사용 예:
//   InspectorValueEditors editors(allocator);
//   (void)RegisterDefaultValueEditors(editors);
//   (void)editors.RegisterStruct(TypeIdOf<Vector3>(), "MyModule", &MakeVectorRow);
//   (void)editors.RegisterField(languageFieldId, "MyModule", &MakeLanguageRow);
//   ...
//   editors.UnregisterOwner("MyModule");   // 모듈을 내릴 때
class ROCKS_INSPECTOR_API InspectorValueEditors {
public:
    explicit InspectorValueEditors(Allocator& allocator) noexcept;

    InspectorValueEditors(const InspectorValueEditors&) = delete;
    InspectorValueEditors& operator=(const InspectorValueEditors&) = delete;

    // 값 종류 공장을 등록한다. 오류: kind가 Struct·Opaque이거나 owner가 비었거나 factory가 null
    // InvalidArgument, 이미 있음 AlreadyRegistered, 상한 CapacityExceeded, 할당 실패.
    Result<void> RegisterKind(ValueKind kind, StringView owner,
                              InspectorValueFactory factory) noexcept;

    // struct 사용자 정의 공장을 등록한다. options는 그 행의 모양이다. 오류: type이 0이거나 owner가
    // 비었거나 factory가 null InvalidArgument, 나머지는 RegisterKind와 같다.
    //
    // 사용 예(값 칸 하나가 struct를 대신함):
    //   (void)editors.RegisterStruct(TypeIdOf<MaterialAssetReference>(), "EditorMaterial",
    //                                &MakeReferenceCell, {.showMembers = false});
    Result<void> RegisterStruct(TypeId type, StringView owner, InspectorValueFactory factory,
                                const InspectorStructCellOptions& options = {}) noexcept;

    // 필드 공장을 등록한다. field는 필드의 안정 ID(FieldSchema::id — 상속 필드도 같은 ID라 파생
    // 타입의 행에도 쓴다)다. 공장은 그 필드 자신의 행(값·struct·Optional의 안쪽 칸)을 만들고 후보
    // 함수(Options) 콤보보다 앞선다. 오류: field가 빈 ID거나 owner가 비었거나 factory가 null
    // InvalidArgument, 나머지는 RegisterKind와 같다. valueWidth는 값 칸의 폭이다(비면 그 행의 기본
    // 폭 — struct 행은 좁은 머리 폭이라 칸을 두면 준다).
    //
    // 사용 예(struct 필드의 머리에 에셋 칸):
    //   (void)editors.RegisterField(curveField, "EditorInputActions", &MakeCurveCell,
    //                               ui::PropertyGridAssetValueWidth);
    Result<void> RegisterField(const Guid& field, StringView owner, InspectorValueFactory factory,
                               Optional<ui::PropertyGridValueWidth> valueWidth = {}) noexcept;

    // 플랫폼별 값(PerPlatformFloat 등)의 더하기 메뉴가 쓸 플랫폼 이름 목록을 등록한다(29장 ST6d8 —
    // 등록부에 하나). 오류: owner가 비었거나 lister가 비었음 InvalidArgument, 이미 있음
    // AlreadyRegistered, 할당 실패.
    //
    // 사용 예:
    //   (void)editors.SetPlatformNames("MyModule", InspectorPlatformLister::CreateStatic(&List));
    Result<void> SetPlatformNames(StringView owner, InspectorPlatformLister&& lister) noexcept;

    // 플랫폼 이름 목록이 등록되어 있는지다(PlatformNames의 NotReady가 등록 없음인지 목록 함수의
    // 오류인지 가린다).
    bool HasPlatformNames() const noexcept;

    // 등록한 목록 함수로 플랫폼 이름을 out에 둔다(out은 먼저 비운다). 오류: 등록이 없으면
    // NotReady(등록부마다 Warning 한 번 — 더하기 단추가 꺼진다), 목록 함수의 오류.
    Result<void> PlatformNames(Array<String>& out) const noexcept;

    // owner가 등록한 공장과 플랫폼 이름 목록을 모두 지우고 지운 공장 수를 돌려준다.
    usize UnregisterOwner(StringView owner) noexcept;

    // 값 형식 type의 공장이다(struct는 그 TypeId, 그 밖은 종류 — 행 값 형식은 FieldHandle::Type,
    // 없으면 null). 필드 공장은 돌려주지 않는다(FindField).
    InspectorValueFactory Find(ValueType type) const noexcept;

    // struct type의 공장과 함께 등록한 행 모양이다(등록이 없으면 기본 모양).
    InspectorStructCellOptions StructOptions(TypeId type) const noexcept;

    // 필드 field의 필드 공장이다(없거나 빈 ID면 null).
    InspectorValueFactory FindField(const Guid& field) const noexcept;
    // 필드 공장과 함께 등록한 폭이다(없으면 비어 있다).
    Optional<ui::PropertyGridValueWidth> FieldValueWidth(const Guid& field) const noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        ValueKind kind = ValueKind::Opaque;
        TypeId type{};
        // 필드 공장의 필드 ID다(값 종류·struct 공장은 빈 ID).
        Guid field{};
        String owner;
        InspectorValueFactory factory = nullptr;
        // struct 공장의 행 모양이다. 필드 공장은 폭만 쓴다.
        InspectorStructCellOptions structOptions{};
    };

    Result<void> Add(ValueKind kind, TypeId type, const Guid& field, StringView owner,
                     InspectorValueFactory factory,
                     const InspectorStructCellOptions& structOptions = {}) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
    // 필드 공장 수다(0이면 FindField가 항목을 보지 않는다 — 행마다 부른다).
    usize fieldEntries_ = 0;
    // 플랫폼 이름 목록과 그 주인이다(없으면 빈 이름).
    String platformOwner_;
    InspectorPlatformLister platformLister_;
    // 목록이 없다고 알렸는지다.
    mutable bool warnedPlatforms_ = false;
};

// 후보 값 value의 보이는 글자를 out에 둔다(MakeLabeledOptionsCell — out은 빈 문자열로 온다).
// value 뷰는 호출 동안만 유효하다. 편집기 스레드에서 항목을 지을 때마다(칸 만들기·펼침·다시 보이기)
// 후보 수만큼 불린다. 실패는 그 오류다.
using InspectorOptionLabeler = Delegate<Result<void>(StringView value, String& out)>;

// 글자 붙은 후보 콤보의 글자다.
struct InspectorOptionLabels {
    // 목록 항목의 글자다(검색도 이 글자를 본다). 꼭 있어야 한다.
    InspectorOptionLabeler item{};
    // 고른 값이 콤보 머리에 보일 글자다(목록보다 짧은 글자를 보일 때 — UE SCulturePickerCombo는
    // 목록에 "Korean [한국어]", 머리에 "Korean"이다). 비우면 item이다. 빈 글자를 주면 그 값은
    // 항목 글자를 보인다.
    InspectorOptionLabeler header{};
};

// 글자 붙은 후보 콤보에 빈 값 항목을 둘지다(Docs/Design/Localization 8.4절 "LZ5e5c 구현 규칙" —
// UE SCulturePicker CanSelectNone).
enum class InspectorEmptyOption : uint8 {
    // 빈 값 항목이 없다. 지금 값이 비면 고름 없음이고 콤보 머리에는 머리 글자 labeler(없으면
    // item)가 빈 값("")에 준 글자를 보인다(빈 값이 실제로 뜻하는 것 — 빈 글자를 주면 빈칸).
    Hidden,
    // 맨 앞에 빈 값 항목(글자 "None" — Inspector.Combo.None을 지금 UI 언어로 푼 것)을 둔다.
    // 지금 값이 비면 그 항목을 고르고, 그 항목을 고르면 빈 값(String 행은 빈 문자열, Name 행은
    // None)을 쓴다. 검색 글자와 무관하게 늘 보인다. 빈 값이 "고르지 않음"이 아닌 뜻(예: 원문
    // 언어)을 가질 때 쓴다.
    Offered,
};

// 후보 함수(Options)가 있는 String·Name 행의 후보 콤보 칸을 글자만 labels로 바꿔 만든다
// (Docs/Design/Localization 8.4절 "LZ5e5b 구현 규칙" LZ5e5b3 — UE SCulturePicker가 culture 이름을
// 보이는 것). 칸은 기본 후보 콤보와 같다: 검색 콤보, 후보는 펼칠 때마다 다시 읽음, 지금 값이 후보
// 밖이면 후보 앞에 더함, 읽기 전용 행은 꺼짐, 대상 값이 다르면 고름 없음. 저장 값은 값이고 글자는
// 항목을 지을 때마다(펼침·다시 보이기) labels로 다시 짓는다. 검색은 항목 글자만 본다.
//
// empty가 Offered면 항목 순서는 빈 값 항목, 후보 밖의 지금 값, 후보다(후보 속 빈 값은 빈 값 항목
// 하나로 친다). 빈 값 항목 글자는 Inspector가 기본 텍스트 공급자(DefaultTextContextProvider,
// 없으면 원문 언어)로 "None"을 풀어 짓고 labeler는 부르지 않는다(풀지 못하면 칸마다 Warning 한
// 번 뒤 원문 "None"). Hidden이면 빈 값 항목이 없다. 필드 공장
// (InspectorValueEditors::RegisterField)이 부른다. labeler는 칸이 복사해 칸이 사는 동안 쥔다 —
// 붙잡은 대상은 칸(Inspector 보기)보다 오래 살아야 한다.
//
// labeler가 실패하거나 대상이 사라지면 그 항목은 값 글자 그대로(머리 글자는 항목 글자)이고 칸마다
// Warning 한 번이다(OutOfMemory는 칸 만들기 실패, 다시 보이기·펼침에서는 그 오류·Warning). 오류:
// item이 비었음 InvalidArgument, 행이 String·Name·Guid가 아님 TypeMismatch, 할당 실패.
//
// 사용 예(필드 공장 안):
//   return MakeLabeledOptionsCell(
//       args,
//       {.item = InspectorOptionLabeler::CreateStatic(&LanguageOptionLabel),
//        .header = InspectorOptionLabeler::CreateStatic(&LanguageHeaderLabel)},
//       InspectorEmptyOption::Offered);
ROCKS_INSPECTOR_API Result<InspectorValueCell>
MakeLabeledOptionsCell(const InspectorValueArgs& args, InspectorOptionLabels labels,
                       InspectorEmptyOption empty) noexcept;

// 입력하는 글을 검사한다. 쓸 수 없으면 까닭, 쓸 수 있으면 빈 Text다. text 뷰는 호출 동안만
// 유효하다. 편집기 스레드에서 글자를 칠 때마다, 그리고 확정할 때 불린다.
using InspectorTextCheck = Delegate<Text(StringView text)>;

// String·Name 행의 기본 글 칸에 검사를 붙인 것이다(Docs/Design/RocksStrata 29장 ST6d22 — UE
// SEditableTextBox::OnVerifyTextChanged). 맞지 않는 글을 치는 동안 칸 아래에 까닭이 보인다. 맞지
// 않는 글은 확정해도 쓰지 않는다: Enter면 글과 까닭을 두어 고칠 수 있게 하고, 초점을 잃으면 앞
// 값으로 돌아간다. 필드 공장(InspectorValueEditors::RegisterField) 안에서 부른다. check가 붙잡은
// 대상은 칸보다 오래 살아야 한다. 오류: check가 비었음 InvalidArgument, 행이 String·Name이 아님
// TypeMismatch, 할당 실패.
//
// 사용 예:
//   return MakeCheckedTextCell(
//       args, InspectorTextCheck::CreateLambda([handle = args.handle](StringView text) noexcept {
//           return IsNameFree(handle, text) ? Text() : Text(NameTakenText);
//       }));
ROCKS_INSPECTOR_API Result<InspectorValueCell>
MakeCheckedTextCell(const InspectorValueArgs& args, InspectorTextCheck&& check) noexcept;

// struct 행의 값 칸으로 멤버 하나의 칸을 쓴다(Docs/Design/AudioSystem 3.60a.9절 — UE
// CustomizeHeader가 자식 하나의 CreatePropertyValueWidget을 넣는 것). 멤버 행은 보통 숨긴다
// (InspectorStructCellOptions::showMembers). 읽기 전용, 섞인 값, 다시 보이기는 멤버 행의 것이다.
// 어느 멤버인지가 바뀌면 행을 다시 지어야 한다. 오류: 없는 멤버 NotFound, 그 밖은
// FieldHandle::MakeCell과 같다.
//
// 사용 예(struct 공장 안):
//   return MakeMemberCell(args, usesInteger ? "integerValue" : "floatValue");
ROCKS_INSPECTOR_API Result<InspectorValueCell> MakeMemberCell(const InspectorValueArgs& args,
                                                              StringView member) noexcept;

// 필드 공장이 없었다면 이 행이 보였을 칸이다: 값 형식의 공장으로 만든다. 필드 공장이 기본 칸 옆에
// 단추를 더할 때 쓴다. 돌려받은 칸은 부른 쪽이 자기 칸 안에 넣고, 다시 보이기(sync)도 자기 sync에서
// 부른다. 오류: 없는 행이나 형식 공장이 없음 NotFound, 공장의 오류.
//
// 사용 예(필드 공장 안):
//   auto inner = MakeTypeCell(args);
//   if (!inner) { return inner; }
//   (void)column->TryAddChild(inner.Value().element);
ROCKS_INSPECTOR_API Result<InspectorValueCell>
MakeTypeCell(const InspectorValueArgs& args) noexcept;

// 기본 공장을 InspectorDefaultEditorsOwner 이름으로 등록한다(29장 STD112 — bool 체크 상자,
// 정수·실수 숫자 칸, 문자열·Name 글자 상자, enum 콤보, Text·Guid·AssetId·Digest256 읽기 전용 글자,
// struct는 Core 값 타입 벡터·정수 벡터 성분 칸, Rotator 칸, Quat Euler 칸, 색 견본 — ST6b3a).
// 오류는 등록 오류다(앞서 등록한 것은 남는다 — UnregisterOwner로 지운다).
ROCKS_INSPECTOR_API Result<void>
RegisterDefaultValueEditors(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
