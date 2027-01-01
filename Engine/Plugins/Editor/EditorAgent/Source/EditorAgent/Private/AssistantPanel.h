#pragma once

#include "AgentChatLibrary.h"
#include "AgentChatPreferences.h"
#include "AgentChatSelection.h"
#include "AgentTools.h"
#include "AssistantLayout.h"
#include "AssistantActions.h"
#include "AssistantAttachments.h"
#include "AssistantBlock.h"
#include "AssistantChatActions.h"
#include "AssistantComposerActions.h"
#include "AssistantNavigator.h"
#include "AssistantParts.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/Panels/PanelContext.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class Button;
class Frame;
class InlineEditableText;
class MessageDialog;
class TextLabel;
class ScrollView;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AgentViewPainter;
class AssistantComposer;
class AssistantFindBar;
class AssistantRequestCard;
class AssistantSetupCard;
class AssistantSidebar;
class AssistantTitleBar;
class AssistantTranscript;
class AssistantWaitingList;
class EditorAgentService;
class ImportFileDialog;
struct ElementHelpSubject;
class ShellExtensions;

// Assistant 창이다(Docs/Design/EditorAgent 1장). 옆줄, 제목 줄, 대화, 입력 칸을 놓고 그 단추들이
// 시키는 일을 한다. 대화는 AgentChatLibrary에 있으므로 창을 닫았다 열어도 이어진다.
//
// 단추를 누른 자리에서는 화면을 다시 만들지 않는다. 대화만 바꾸고 다음 프레임의 Refresh가 맞춘다.
//
// 게임 스레드 전용이다. Args와 context의 것들은 이 요소보다 오래 산다.
class AssistantPanel final : public ui::Element,
                             private AssistantActions,
                             private AssistantChatActions,
                             private AssistantComposerActions {
    ROCKS_UI_ELEMENT(AssistantPanel, Element)

public:
    struct Args {
        EditorAgentService& service;
        AgentChatLibrary& library;
        AgentChatSelection& agents;
        AgentChatPreferences& preferences;
        AgentTools& tools;
        AgentViewPainter& painter;
        ShellExtensions& extensions;
        // 붙일 로그다. 없으면 nullptr이다.
        RingLogSink* log = nullptr;
        ui::Platform platform;
        // 클립보드의 그림이다(platform::HasClipboardImage). 없으면 nullptr이다.
        bool (*hasClipboardImage)() noexcept = nullptr;
        Result<void> (*readClipboardImage)(Array<uint8>& file) noexcept = nullptr;
    };

    AssistantPanel(const PanelContext& context, const Args& args) noexcept;
    ~AssistantPanel() noexcept override;

    // 한 번만 부른다. 실패는 할당 오류다.
    Result<void> Initialize() noexcept;
    // 바뀐 것을 화면에 맞춘다. 프레임마다 부른다.
    void Refresh() noexcept;
    bool NeedsRefresh() const noexcept;
    // 대화 목록을 새로 읽기 전에 부른다. 다음 Refresh까지 대화를 읽지 않는다.
    void ForgetChats() noexcept;
    // 대화를 디스크에 적지 못한다고 알린다.
    void TellUnsaved() noexcept;

    // 입력 칸에 초점을 준다.
    void Focus() noexcept;
    // 지금 고른 것이나 마지막 오류를 붙인다. 다른 화면의 Ask Assistant가 부른다.
    // 아래 셋은 다른 창의 Ask Assistant다. 붙이고 입력 칸으로 간다. 읽기만 하는 대화를 보고 있으면
    // 새 대화를 연다.
    void AskAboutSelection() noexcept;
    void AskAboutAssets(Span<const AssetId> assets) noexcept;
    void AskAboutLog(StringView lines) noexcept;
    // "What is …?"를 보낸다. 비어 있는 대화나 이렇게 묻기만 한 대화를 이어 쓰고, 다른 이야기를 하던
    // 대화면 새 대화를 연다. 쓰던 글은 건드리지 않는다.
    void AskAbout(const ElementHelpSubject& subject) noexcept;

    // 대화 안에서 찾는 칸을 연다. 말이 없는 대화면 아무 일도 없다.
    void OpenFind(uint32 user) noexcept;

    // 시험이 본다.
    AssistantSidebar& Sidebar() const noexcept {
        return *sidebar_;
    }

    AssistantTranscript& Transcript() const noexcept {
        return *transcript_;
    }

    AssistantComposer& Composer() const noexcept {
        return *composer_;
    }

    AssistantSetupCard& Setup() const noexcept {
        return *setup_;
    }

    // 답을 기다리는 물음이다. 없으면 비어 있다.
    const SharedPtr<AssistantRequestCard>& Request() const noexcept {
        return request_;
    }

    // 창에 초점이 오면 입력 칸이 받는다.
    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    // 뜬 것이 쓰지 않은 휠은 대화가 받는다.
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    // Esc는 창의 어디에 초점이 있든 답을 멈춘다. 메뉴나 카드가 쓴 Esc는 오지 않는다.
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    bool OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                           ui::KeyChord chord) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    // ---- 짓기와 맞추기 ----

    SharedPtr<AssistantTitleBar> MakeTitleBar() noexcept;
    SharedPtr<ui::Element> MakeHeading() noexcept;
    SharedPtr<ui::Element> MakeTip() noexcept;
    SharedPtr<AssistantFindBar> MakeFindBar() noexcept;
    void CloseFind() noexcept;
    // 대화를 넘기는 키면 넘기고 참이다.
    bool ScrollByKey(input::Key key, bool command) noexcept;
    bool IsFinding() const noexcept;
    // 옆줄이 대화를 밀 자리가 없어 그 위에 겹치는지다.
    bool Covers() const noexcept;
    // 입력 칸 위에 뜨는 것들이 받을 높이를 나눈 뒤 모두의 높이를 잰다.
    AssistantLayout::Heights MeasureHeights(Vec2 size, float column) noexcept;
    void ShowChat(const AgentChatSession* session) noexcept;
    void ShowTitle(const AgentChatSession* session) noexcept;
    void ShowContext(const AgentChat* chat) noexcept;
    void ShowRequests(const AgentChat* chat) noexcept;
    void ReadSelection() noexcept;
    // 붙인 것과 겹치는 선택을 감춘다. 칩도 보내는 말도 한 번이다.
    void DropRepeatedSelection() noexcept;
    // 붙인 것을 보냈으므로 감춘 선택을 다시 보인다.
    void RestoreRepeatedSelection() noexcept;
    void WarmUp() noexcept;
    // 일하던 차례가 끝났으면 낭독기에 한 번 알린다.
    void AnnounceEnd(const AgentChat* chat) noexcept;
    // 덮는 동안에만 옆줄을 맨 위에 그린다. 아니면 Tab이 옆줄부터 가도록 맨 앞에 둔다.
    void PlaceSidebar() noexcept;
    bool WantsGlass() const noexcept;
    // 떠 있는 것들을 parts_의 모양에 맞춘다.
    void ApplyLook() noexcept;
    // 유리면 제목 줄을 대화 위에 그린다. Tab의 순서는 그대로다.
    void ReadPaintOrder() noexcept;
    // 대화를 덮고 펼쳐진 옆줄만 유리다. 자리를 나눠 선 옆줄 뒤에는 비칠 것이 없다.
    void ApplySidebarLook() noexcept;
    Span<const SharedPtr<ui::Element>> PaintChildren() const noexcept override;
    // 에이전트가 오래 조용한지다. 시간만 지나도 바뀐다.
    bool IsQuiet() const noexcept;
    // 화면에 영향을 주는 것들의 수를 더한 것이다.
    uint64 Seen() const noexcept;
    AgentChat* Chat() const noexcept;
    AgentChatSession* Find(StringView id) const noexcept;
    const AgentChatEntry* SaidIn(uint64 turn) const noexcept;
    // 보이는 대화의 Changes 항목이다. 다른 것이면 nullptr이다.
    const AgentChatEntry* ChangesOf(uint64 entry) const noexcept;
    // 되돌리거나 다시 적용한 결과를 사용자와 에이전트에게 알린다. 거짓이면 하지 못했다.
    bool TellReversal(uint64 entry, const AgentReversalResult& result, bool redone) noexcept;
    // 파일 하나를 되돌리거나 다시 적용하고 알린다. 거짓이면 하지 못했다.
    bool PutFile(const AgentChatEntry& changes, usize file, bool reapplies) noexcept;
    // 레벨을 먼저, 이어서 그대로 있는 파일을 되돌린다. 하나라도 하지 못하면 거짓이다.
    bool TakeBack(const AgentChatEntry& changes) noexcept;
    StringView ProjectFolder() const noexcept override;
    // 디스크의 파일을 붙인다. 붙이지 못한 그림은 까닭을 알린다.
    void AttachFile(StringView path, Array<AgentChatAttachment>& attached) noexcept;
    // 지금 보이는 viewport의 화면을 붙인다.
    void AttachViewport() noexcept;
    // 그림을 더 붙일 수 없는 까닭이다. 붙일 수 있으면 비어 있다.
    Text PictureProblem() const noexcept;
    // changed가 거짓이면 다른 에디터가 쓰는 대화라 바꾸지 못했다고 알린다.
    void TellIfKept(bool changed) noexcept;
    // 쓰던 말의 붙인 것이다. 대화가 없으면 nullptr이다.
    Array<AgentChatAttachment>* Attached() noexcept;
    // Attached와 같고, 쓸 수 있는 대화가 아니면 새 대화를 연다.
    Array<AgentChatAttachment>* AttachedOrNew() noexcept;
    void AttachSelection(Array<AgentChatAttachment>& attached) noexcept;
    void AttachLog() noexcept;
    void Ask(Text&& title, Text&& message, Delegate<void()>&& confirmed) noexcept;
    void PickFiles() noexcept;
    void OpenSettingsPage() noexcept;

    // ---- AssistantActions ----

    const AgentChat* ShownChat() const noexcept override;
    void FocusInput() noexcept override;
    void SetFold(uint64 entry, AgentChatFold fold) noexcept override;
    void SetCardFold(uint64 entry, AgentChatFold fold) noexcept override;
    void Answer(uint64 request, usize answer, StringView note) noexcept override;
    void SetQuestionAnswer(uint64 request, usize question, StringView text) noexcept override;
    void Copy(StringView text) noexcept override;
    void CopyAnswer(uint64 turn) noexcept override;
    void EditMessage(uint64 entry) noexcept override;
    void Retry(uint64 turn, bool undoFirst) noexcept override;
    bool HasMessage(uint64 turn) const noexcept override;
    bool MaySend() const noexcept override;
    bool HasUndoableChanges(uint64 turn) const noexcept override;
    void KeepWaiting() noexcept override;
    // 입력 칸의 단추도 부른다.
    void StopWork() noexcept override;
    AgentReversalBlock JudgeChanges(uint64 entry, AgentChangeSummary& summary) noexcept override;
    void UndoChanges(uint64 entry, Span<const AgentChangeKey> excluded) noexcept override;
    void RedoChanges(uint64 entry) noexcept override;
    uint64 ChangesStamp() const noexcept override;
    AgentFileState FileState(uint64 entry, usize file) const noexcept override;
    AgentChatEditorLink EditorLink() const noexcept override;
    void RevertFile(uint64 entry, usize file, bool reapplies) noexcept override;
    void UndoAll(uint64 entry) noexcept override;
    void ShowObject(uint32 id) noexcept override;
    void OpenFile(StringView path) noexcept override;
    void OpenLink(StringView href) noexcept override;
    bool LinkExists(StringView href) const noexcept override;
    uint64 LinksStamp() const noexcept override;
    void SelectLinks(Span<const StringView> hrefs) noexcept override;
    void RefreshSoon() noexcept override;
    void Reconnect() noexcept override;
    void OpenLog() noexcept override;
    void OpenSettings() noexcept override;
    void WriteSignIn(StringBuilderBase& out) const noexcept override;

    // ---- AssistantChatActions ----

    void ShowChats(bool shows) noexcept override;
    void NewChat() noexcept override;
    void OpenChat(StringView id) noexcept override;
    void RenameChat(StringView id, StringView title) noexcept override;
    void PinChat(StringView id, bool pinned) noexcept override;
    void CopyChat(StringView id) noexcept override;
    void FindInChat(StringView id) noexcept override;
    void DeleteChat(StringView id) noexcept override;
    void ChooseAgent(usize index) noexcept override;
    bool FindProgram(usize index, String& program) const noexcept override;
    void OpenAgentSettings() noexcept override;
    void RefreshChats() noexcept override;

    // ---- AssistantComposerActions ----

    void Submit() noexcept override;
    void DraftChanged(StringView text) noexcept override;
    void ChooseOption(StringView option, StringView value) noexcept override;
    Result<void> FillAttachMenu(ui::MenuBuilder& menu) noexcept override;
    void RemoveAttachment(usize index) noexcept override;
    bool CanPastePicture() const noexcept override;
    void PastePicture() noexcept override;
    void EditWaiting(uint64 number) noexcept override;
    void RemoveWaiting(uint64 number) noexcept override;
    void SendWaiting() noexcept override;
    void SearchMentions(StringView text, Array<AssistantMention>& out) noexcept override;
    void AddMention(const AssistantMention& mention) noexcept override;
    StringView SentMessage(usize back) const noexcept override;
    bool FocusRequest(uint32 user) noexcept override;

    Allocator& allocator_;
    PanelContext context_;
    Args args_;
    AssistantParts parts_;
    // 보이는 대화의 에이전트 이름이다. view_가 가리킨다.
    String agent_;
    AssistantView view_;
    AssistantAttachments attachments_;
    AssistantNavigator navigator_;

    // 대화 칸의 바탕과, 펼친 옆줄과 대화 사이의 세로선이다.
    SharedPtr<ui::Element> ground_;
    SharedPtr<ui::Element> edge_;
    SharedPtr<AssistantTitleBar> titleBar_;
    SharedPtr<ui::Button> toggle_;
    SharedPtr<ui::Frame> toggleIcon_;
    SharedPtr<ui::InlineEditableText> title_;
    SharedPtr<ui::TextLabel> contextUse_;
    SharedPtr<AssistantSidebar> sidebar_;
    SharedPtr<AssistantTranscript> transcript_;
    SharedPtr<AssistantFindBar> find_;
    SharedPtr<ui::Element> heading_;
    SharedPtr<ui::Element> tip_;
    // 입력 칸 위에 뜨는 것들이다. 창이 아주 낮으면 통째로 스크롤한다.
    SharedPtr<ui::ScrollView> floats_;
    SharedPtr<ui::VerticalStack> floatStack_;
    SharedPtr<AssistantSetupCard> setup_;
    SharedPtr<ui::VerticalStack> asks_;
    SharedPtr<AssistantWaitingList> waiting_;
    SharedPtr<AssistantComposer> composer_;
    // 먼저 온 물음 하나만 보인다.
    SharedPtr<AssistantRequestCard> request_;
    SharedPtr<ui::MessageDialog> question_;
    SharedPtr<ImportFileDialog> files_;

    // 그리는 순서가 자식의 순서와 다를 때만 있다.
    Array<SharedPtr<ui::Element>> painted_;

    // 보이는 대화다(AgentChatRecord::id).
    String shownChat_;
    // 보낼 때 저절로 붙는 것이다.
    Array<AgentChatAttachment> selection_;
    // 고른 것 가운데 붙인 것과 겹쳐 감춘 것이다.
    Array<AgentChatAttachment> repeated_;
    uint64 selectionSeen_ = 0;
    uint64 seen_ = 0;
    uint64 changesSeen_ = 0;
    uint64 linksSeen_ = 0;
    AgentChatEditorLink linkSeen_ = AgentChatEditorLink::None;
    // 시작 화면에서 자리가 모자라면 뺀다.
    bool fitsHeading_ = true;
    bool fitsTip_ = true;
    uint32 shownContext_ = 0;
    bool attachesSelection_ = false;
    bool wasQuiet_ = false;
    // 보이는 대화가 일하던 차례다. 0이면 쉬고 있었다.
    uint64 watchedTurn_ = 0;
    bool isSidebarOnTop_ = true;
    // 배치가 쓰는 옆줄의 펼침이다. 설정은 단추를 누른 그 자리에서 바뀌므로 배치가 바로 읽으면
    // 자리가 순서와 글자보다 한 프레임 먼저 바뀐다. Refresh가 함께 바꾼다.
    bool showsChats_ = false;
    bool dirty_ = true;
    bool fresh_ = true;
    // 이 대화의 프로그램을 미리 띄워 본 뒤다.
    bool warmed_ = false;
    bool opened_ = false;
    // 준비 카드 때문에 보내지 못한 말이 입력 칸에 있다. 허락하면 이어서 보낸다.
    bool sendsWhenReady_ = false;
};

} // namespace rocks::editor
