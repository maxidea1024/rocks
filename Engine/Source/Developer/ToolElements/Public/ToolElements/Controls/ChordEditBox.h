#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class Button;
class Frame;
class TextLabel;
class TextShaper;

// 단축키 칸 값이다(Docs/Design/UiToolkit 34.6절 — UE SChordEditBox·SChordEditor).
inline constexpr float ChordEditWidth = 200.0f;  // SChordEditBox.cpp 69행
inline constexpr float ChordHintOpacity = 0.25f; // SChordEditor.cpp 41–42행
inline constexpr float ChordHintFontSize = 9.0f; // 같은 곳 Regular 9
inline constexpr float ChordConflictWrapWidth =
    200.0f; // SChordEditBox.cpp OnGetContentForConflictPopup
inline constexpr LinearColor ChordOverrideColor{0.0f, 0.7f, 0.0f, 0.75f};
// 칸 문구다(Docs/Design/Localization 9.2c절 LZ2c3a): 바인딩 없는 칸의 안내, 접근 글자, 충돌
// 팝업 단추.
inline constexpr TextLiteral ChordTypeHint =
    Loc("ToolElements.ChordEditBox.TypeHint", "Type a new binding");
inline constexpr TextLiteral ChordUnboundText = Loc("ToolElements.ChordEditBox.Unbound", "Unbound");
inline constexpr TextLiteral ChordOverrideLabel =
    Loc("ToolElements.ChordEditBox.Override", "Override");

// 단축키 칸이다(Docs/Design/UiToolkit 34.6절 — UE SChordEditBox). 누르면 편집 상태가 되어 다음 키
// 조합을 받는다(누르는 동안 보조 키를 그대로 보인다). 받은 조합이 다른 명령에 이미 있으면 확정하지
// 않고 칸 아래 팝업을 초점과 함께 연다 — 경고 글자 "{Chord} is already bound to {Command}"와
// "Override" 버튼. Override는 다른 명령에서 같은 chord가 든 칸만 비우고 이 칸에 지정한다(한 번에 —
// BindingManager::Reassign). 팝업이 그냥 닫히면(Escape·바깥 누름) 바꾸지 않는다. 같은 명령의 다른
// 칸에 든 chord면 팝업 없이 그 칸을 비우고 이 칸으로 옮긴다. 충돌이 없으면 누르는 즉시 확정한다.
// 받는 키는 키보드뿐이고(마우스·패드 거부) Escape도 지정할 수 있다(UE와 같다 — 취소는 초점 잃음·
// 바깥 누름). 오른쪽 지우기 버튼은 편집 중이 아니고 바인딩이 있을 때만 보인다(없으면 Hidden — 자리
// 유지). 힌트("Type a new binding", 편집 중 기본값이 있으면 "Default: {Chord}")는 불투명도 0.25·
// 크기 9이고 바인딩 없는 칸에도 보인다. 글자색은 테마 전경이다. 접근 이름은 chord 글자(없으면
// "Unbound")다.
//
// 사용 예:
//   auto chord = SharedPtr<ChordEditBox>::TryMake(allocator, allocator, shaper);
//   (void)chord.Value()->Initialize(fontSize);
//   (void)chord.Value()->Bind(bindings, levelCommands, saveId, CommandPrimarySlot);
class ROCKS_TOOLELEMENTS_API ChordEditBox final : public MenuAnchor {
    ROCKS_UI_ELEMENT(ChordEditBox, MenuAnchor)

public:
    ChordEditBox(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~ChordEditBox() noexcept override;

    // 한 번만 부른다(두 번째는 AlreadyExists). 글꼴 크기가 잘못되면 InvalidArgument다.
    Result<void> Initialize(float fontSize) noexcept;
    // 칸이 나타낼 명령 칸이다. bindings·context는 이 칸보다 오래 살아야 한다. 명령이 context에
    // 없거나 칸 번호가 잘못되면 InvalidArgument다.
    Result<void> Bind(BindingManager& bindings, const CommandSet& context, Guid command,
                      uint32 slot) noexcept;
    // 바인딩이 바깥에서 바뀌었을 때 글자를 다시 맞춘다.
    void Refresh() noexcept;

    bool IsEditing() const noexcept;
    // 지금 칸의 chord다(바인딩 전·해제면 빈 chord).
    KeyChord CurrentChord() const noexcept;
    // 충돌로 확정을 기다리는 chord다(팝업이 열려 있을 때).
    Optional<KeyChord> PendingChord() const noexcept;
    // 충돌 팝업의 Override와 같다(팝업이 없으면 NotReady, 규칙에 어긋나면 BindingManager 오류 —
    // 그때는 아무것도 바꾸지 않는다). 끝나면 팝업을 닫고 편집을 끝낸다.
    Result<void> ConfirmOverride() noexcept;
    // 충돌 팝업의 Override 버튼이다(열려 있을 때만 — 시험 접근자).
    Button* OverrideButton() const noexcept;
    // 지우기 버튼이다(시험 접근자).
    Button* ClearButton() const noexcept;
    // 칸 바탕이다(시험 접근자 — 테마 여백·반경 확인).
    Frame* BoxFrame() const noexcept;

    Text DefaultAccessibleText() const noexcept override;
    // 누르면 편집을 시작한다(메뉴 생성기는 겹침 알림에만 쓴다).
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;

protected:
    void OnActivated() noexcept override;
    // 칸 바탕 여백·반경과 지우기 단추 칸을 테마 키("ChordEditBox.*" — Docs/Design/UiToolkit 42.7절
    // UWS3a2)로 다시 넣는다. 충돌 팝업은 열 때 키를 읽는다.
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    const CommandInfo* Command() const noexcept;
    void BeginEditing() noexcept;
    void EndEditing() noexcept;
    // 받은 chord를 확정하거나 충돌 팝업을 연다.
    void Accept(KeyChord chord) noexcept;
    Result<void> Assign(KeyChord chord) noexcept;
    void ShowText(const Text& text, bool hint) noexcept;
    Result<SharedPtr<Element>> MakeConflictPanel() noexcept;
    // 칸 글자를 다시 만든다(Refresh 본체 — 실패는 Refresh가 로그로 남긴다). shown은 보일
    // 문구(chord·누르는 수정키 글자 또는 힌트 — 실패하면 비어 빈 칸으로 보인다), hint는 힌트인지다.
    Result<void> BuildText(Text& shown, bool& hint) const noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    SharedPtr<TextLabel> label_;
    SharedPtr<Button> clear_;
    // 칸 바탕이다(자식이 쥔다).
    Frame* box_ = nullptr;
    float cornerRadius_ = 0;
    SharedPtr<Button> override_;
    BindingManager* bindings_ = nullptr;
    const CommandSet* context_ = nullptr;
    Guid command_{};
    uint32 slot_ = CommandPrimarySlot;
    bool editing_ = false;
    // 편집을 시작한 사용자다(충돌 팝업 초점).
    uint32 editUser_ = 0;
    KeyChord held_{};
    Optional<KeyChord> pending_{};
    Optional<CommandChordMatch> clash_{};
    // 접근 글자다(힌트가 아닌 보이는 문구 — 비면 "Unbound").
    Text text_;
};

} // namespace rocks::ui
