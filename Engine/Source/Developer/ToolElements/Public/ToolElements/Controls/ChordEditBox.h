#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class Button;
class TextLabel;
class TextShaper;

// 단축키 칸 값이다(Docs/Design/UiToolkit 34.6절 — UE SChordEditBox·SChordEditor).
inline constexpr float ChordEditWidth = 200.0f;                  // SChordEditBox.cpp 69행
inline constexpr float ChordHintOpacity = 0.25f;                 // SChordEditor.cpp 41–42행
inline constexpr float ChordHintFontSize = 9.0f;                 // 같은 곳 Regular 9
inline constexpr Vec4 ChordClearPadding{2.0f, 0.0f, 2.0f, 0.0f}; // SChordEditBox.cpp 84–97행
inline constexpr float ChordConflictWrapWidth = 200.0f;          // SChordEditor.cpp 228행
inline constexpr LinearColor ChordOverrideColor{0.0f, 0.7f, 0.0f, 0.75f};
inline constexpr StringView ChordTypeHint = "Type a new binding";
inline constexpr StringView ChordUnboundText = "Unbound";
inline constexpr StringView ChordOverrideLabel = "Override";

// 단축키 칸이다(Docs/Design/UiToolkit 34.6절 — UE SChordEditBox). 누르면 편집 상태가 되어 다음 키
// 조합을 받는다(누르는 동안 보조 키를 그대로 보인다). 받은 조합이 다른 명령에 이미 있으면 확정하지
// 않고 칸 아래 팝업을 연다 — 경고 글자 "{chord} is already bound to {label}"와 "Override" 버튼.
// Override는 다른 명령에서 같은 chord가 든 칸만 비우고 이 칸에 지정한다. 팝업이 그냥 닫히면 바꾸지
// 않는다. 충돌이 없으면 누르는 즉시 확정한다. 받는 키는 키보드뿐이고(마우스·패드 거부) Escape도
// 지정할 수 있다(UE와 같다 — 취소는 초점 잃음·바깥 누름). 오른쪽 지우기 버튼은 편집 중이 아니고
// 바인딩이 있을 때만 보인다(없으면 Hidden — 자리 유지). 힌트는 편집 중 "Type a new
// binding"(기본값이 있으면 "Default: {chord}"), 불투명도 0.25·크기 9다. 접근 이름은 chord
// 글자(없으면 "Unbound")다.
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
    // 충돌 팝업의 Override와 같다(시험·키보드 접근용 — 팝업이 없으면 NotReady).
    Result<void> ConfirmOverride() noexcept;
    // 지우기 버튼이다(시험 접근자).
    Button* ClearButton() const noexcept;

    StringView DefaultAccessibleText() const noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           KeyChord chord) noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    void OnFocusLost(uint32 user) noexcept override;

protected:
    void OnActivated() noexcept override;

private:
    const CommandInfo* Command() const noexcept;
    void BeginEditing() noexcept;
    void EndEditing() noexcept;
    // 받은 chord를 확정하거나 충돌 팝업을 연다.
    void Accept(KeyChord chord) noexcept;
    Result<void> Assign(KeyChord chord) noexcept;
    void ShowText(StringView text, bool hint) noexcept;
    Result<SharedPtr<Element>> MakeConflictPanel() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    float fontSize_ = 0;
    SharedPtr<TextLabel> label_;
    SharedPtr<Button> clear_;
    BindingManager* bindings_ = nullptr;
    const CommandSet* context_ = nullptr;
    Guid command_{};
    uint32 slot_ = CommandPrimarySlot;
    bool editing_ = false;
    KeyChord held_{};
    Optional<KeyChord> pending_{};
    Optional<CommandChordMatch> clash_{};
    String text_;
};

} // namespace rocks::ui
