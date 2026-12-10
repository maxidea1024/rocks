#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Inspector/FieldHandle.h>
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
};

// 값 칸 공장이다(UE IPropertyTypeCustomization::CustomizeHeader의 값 칸 몫). 실패는 그 오류다(행
// 묶기가 실패한다). 함수는 등록한 모듈 안에 있으므로 모듈이 내리기 전에 UnregisterOwner로 지운다
// (sync 위임도 그 모듈 코드다 — 모듈을 내리기 전에 그 등록부를 쓰는 Inspector 보기를 닫는다).
using InspectorValueFactory =
    Result<InspectorValueCell> (*)(const InspectorValueArgs& args) noexcept;

// 값 칸 공장 등록부다(Docs/Design/RocksStrata 29장 STD112 — UE FPropertyEditorModule의
// RegisterCustomPropertyTypeLayout과 기본 값 위젯 고르기). 값 종류(ValueKind)마다 기본 공장 하나,
// struct TypeId마다 사용자 정의 공장 하나다. 찾기는 struct 필드면 그 TypeId 공장, 아니면 값 종류
// 공장이다. 같은 열쇠를 두 번 등록하면 AlreadyRegistered다(UE는 덮어쓴다 — Rocks는 조용히
// 바꾸지 않는다). 소유 스레드(편집기 스레드) 전용이다.
//
// 사용 예:
//   InspectorValueEditors editors(allocator);
//   (void)RegisterDefaultValueEditors(editors);
//   (void)editors.RegisterStruct(TypeIdOf<Vector3>(), "MyModule", &MakeVectorRow);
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

    // struct 사용자 정의 공장을 등록한다. 오류: type이 0이거나 owner가 비었거나 factory가 null
    // InvalidArgument, 나머지는 RegisterKind와 같다.
    Result<void> RegisterStruct(TypeId type, StringView owner,
                                InspectorValueFactory factory) noexcept;

    // owner가 등록한 공장을 모두 지우고 지운 수를 돌려준다.
    usize UnregisterOwner(StringView owner) noexcept;

    // 값 형식 type의 공장이다(struct는 그 TypeId, 그 밖은 종류 — 행 값 형식은 FieldHandle::Type,
    // 없으면 null).
    InspectorValueFactory Find(ValueType type) const noexcept;

    usize Size() const noexcept {
        return entries_.Size();
    }

private:
    struct Entry {
        ValueKind kind = ValueKind::Opaque;
        TypeId type{};
        String owner;
        InspectorValueFactory factory = nullptr;
    };

    Result<void> Add(ValueKind kind, TypeId type, StringView owner,
                     InspectorValueFactory factory) noexcept;

    Allocator& allocator_;
    Array<Entry> entries_;
};

// 기본 공장을 InspectorDefaultEditorsOwner 이름으로 등록한다(29장 STD112 — bool 체크 상자,
// 정수·실수 숫자 칸, 문자열·Name 글자 상자, enum 콤보, Text·Guid·AssetId·Digest256 읽기 전용 글자,
// struct는 Core 값 타입 벡터·정수 벡터 성분 칸, Rotator 칸, Quat Euler 칸, 색 견본 — ST6b3a).
// 오류는 등록 오류다(앞서 등록한 것은 남는다 — UnregisterOwner로 지운다).
ROCKS_INSPECTOR_API Result<void>
RegisterDefaultValueEditors(InspectorValueEditors& editors) noexcept;

} // namespace rocks::editor
