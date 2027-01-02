#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <Inspector/FieldHandle.h>
#include <Inspector/InspectorEditGate.h>
#include <Inspector/InspectorPreferences.h>
#include <Inspector/InspectorValueEditors.h>
#include <Localization/Text.h>
#include <Object/ObjectHandle.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class HorizontalStack;
class ResetToDefaultButton;
class TextLabel;
class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class EditCommands;
class EditDocument;
class InspectorSource;

// 단일 속성 보기의 이름 자리다(UE EPropertyNamePlacement — Left는 값 앞, Right는 값 뒤, Hidden은
// 이름 없음).
enum class InspectorPropertyNamePlacement : uint8 {
    Left,
    Right,
    Hidden
};

// InspectorSinglePropertyView::Initialize 인자다(UE FSinglePropertyParams). editors는 보기보다
// 오래 산다(모듈 등록부). preferences는 사용자 설정이다(배율 잠금 — null이면 없음, 있으면 보기보다
// 오래 산다). name은 이름 덮어쓰기다(비면 행 표시 이름). showReset이면 값 뒤에 기본값 되돌리기
// 화살표를 둔다(값이 기본과 다를 때만 보인다). editGate는 행 편집 상태 hook이다(31장 세부 14 c1 —
// null이면 필드 메타·편집 명령만, 있으면 보기보다 오래 산다).
struct InspectorSinglePropertyArgs {
    const InspectorValueEditors* editors = nullptr;
    InspectorPreferences* preferences = nullptr;
    Text name{};
    InspectorPropertyNamePlacement namePlacement = InspectorPropertyNamePlacement::Left;
    bool showReset = true;
    InspectorEditGate* editGate = nullptr;
};

// 단일 속성 보기의 대상이다. document·commands는 대상 문서와 그 편집 명령(InspectorTargets와
// 같다), object는 보일 객체(null이면 빈 보기), field는 맨 위 필드의 도구 이름(ROCKS_PROPERTY
// Name, 없으면 필드 이름 — 보기가 복사해 쥔다)이다.
struct InspectorSinglePropertyTarget {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    ObjectHandle object{};
    StringView field{};
};

// 객체 하나의 속성 하나를 이름·값 칸·되돌리기 화살표 한 줄로 보이는 보기다(Docs/Design/RocksStrata
// 29장 ST6d3c — UE ISinglePropertyView·SSingleProperty). 값 칸은 Inspector와 같은 공장이고 쓰기는
// 같은 편집 명령이다(Transaction 하나 — 제목 "Edit {Name}"). UE처럼 컨테이너·Instanced·값 칸이
// 없는 struct는 받지 않지만 값 칸이 있는 struct(벡터·Rotator·Quat·색)는 받는다(Rocks 개선). 받지
// 못하는 필드는 빈 보기다(HasValidProperty 거짓).
//
// 다시 읽기: 대상 문서의 revision 통지마다 다음 프레임에 한 번(화면 트리 밖이면 바로) 값을 다시
// 읽어 값 칸·되돌리기 화살표를 고친다(초점 칸은 그대로). 값이 달라졌으면 SetOnValueChanged
// 콜백을 부른다(자기 쓰기와 다른 쪽 바뀜 모두 — 값 글자가 같은 revision은 부르지 않는다). 객체가
// 지워졌으면 빈 보기가 된다(UE RemoveDeletedObjects). 소유 스레드 전용이고 대상 문서보다 오래
// 살면 문서가 사라지기 전에 ForgetDocument나 SetObject로 놓는다.
//
// 사용 예:
//   auto view = SharedPtr<InspectorSinglePropertyView>::TryMake(allocator, allocator, shaper,
//                                                               platform);
//   (void)view.Value()->Initialize({.editors = &editors, .name = Text(Loc("Light.Power",
//   "Power"))}); (void)view.Value()->SetObject({.document = &document, .commands = &commands,
//   .object = light,
//                                  .field = "intensity"});
//   if (!view.Value()->HasValidProperty()) { /* 받지 못하는 필드 */ }
class ROCKS_INSPECTOR_API InspectorSinglePropertyView final : public ui::Element,
                                                              private DocumentListener {
    ROCKS_UI_ELEMENT(InspectorSinglePropertyView, ui::Element)

public:
    InspectorSinglePropertyView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                                ui::Platform platform) noexcept;
    ~InspectorSinglePropertyView() noexcept override;

    // 원본을 만든다(처음은 빈 보기). 한 번만 부른다(AlreadyExists). 오류: 셰이퍼나 등록부가 없으면
    // InvalidArgument, 할당 실패.
    Result<void> Initialize(const InspectorSinglePropertyArgs& args) noexcept;

    // 대상을 바꾸고 줄을 다시 짓는다(문서 구독도 바꾼다). 받지 못하는 필드·null 객체는 빈 보기이고
    // 성공이다(HasValidProperty로 본다). 오류: 초기화 전 NotReady, 필드 이름 복사 할당 실패,
    // InspectorSource::SetTargets 오류(빈 보기가 된다), 값 칸·이름 만들기 오류.
    Result<void> SetObject(const InspectorSinglePropertyTarget& target) noexcept;

    // 대상 문서가 이미 사라졌을 때 구독을 풀지 않고 잊고 빈 보기가 된다.
    void ForgetDocument() noexcept;

    // 값 칸이 있는 행을 보이는 중인지다(UE HasValidProperty).
    bool HasValidProperty() const noexcept;

    // 그 행의 값 연결이다(빈 보기면 IsValid 거짓 — UE GetPropertyHandle).
    FieldHandle Handle() noexcept;

    // 값이 바뀌었을 때(다시 읽기에서 값 글자가 달라짐) 부른다(UE SetOnPropertyValueChanged). 콜백이
    // 잡은 대상은 보기보다 오래 살아야 한다.
    void SetOnValueChanged(Delegate<void()>&& callback) noexcept;

    // 밀린 다시 읽기를 지금 한다(시험이 프레임 없이 확인할 때).
    void FlushPending() noexcept;

    // 시험이 보는 부품이다(빈 보기·이름 숨김·되돌리기 없음이면 null).
    ui::TextLabel* NameLabel() const noexcept;
    ui::Element* ValueElement() const noexcept;
    ui::ResetToDefaultButton* ResetButton() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    // 초점을 가진 동안 덮지 않은 값 칸을 초점이 떠난 뒤 다시 보인다.
    void OnFocusWithinChanged(uint32 user, bool within) noexcept override;

private:
    void OnRevisionChanged(const EditDocument& document, uint64 revision) noexcept override;

    void Watch(EditDocument* document) noexcept;
    Result<void> StartFrameWork() noexcept;
    void RunFrameWork() noexcept;
    void Reread() noexcept;
    // 행을 찾아 이름·값 칸·되돌리기 줄을 짓는다(받지 못하는 필드면 빈 보기).
    Result<void> Bind() noexcept;
    // 줄을 떼어 빈 보기가 된다.
    void ClearRow() noexcept;
    // 되돌리기 화살표를 지금 값으로 맞춘다.
    void UpdateReset() noexcept;
    // 지금 값 글자를 읽는다(읽지 못하면 hasText_ 거짓).
    void ReadText(String& out, bool& has) const noexcept;
    const ui::Element* FocusedElement() const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    UniquePtr<InspectorSource> source_;
    InspectorPropertyNamePlacement namePlacement_ = InspectorPropertyNamePlacement::Left;
    Text nameOverride_;
    bool showReset_ = true;
    String field_;
    uint64 key_ = 0;
    SharedPtr<ui::HorizontalStack> row_;
    SharedPtr<ui::TextLabel> name_;
    SharedPtr<ui::Element> value_;
    SharedPtr<ui::ResetToDefaultButton> reset_;
    // 마지막으로 본 값 글자다(바뀜 알림 — 29장 ST6d3c).
    String text_;
    bool hasText_ = false;
    Delegate<void()> valueChanged_;
    SharedPtr<ui::UiTimer> frameTimer_;
    EditDocument* watched_ = nullptr;
    bool rereadPending_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
