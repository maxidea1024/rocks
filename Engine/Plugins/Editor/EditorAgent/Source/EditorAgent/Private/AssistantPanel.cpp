#include "AssistantPanel.h"

#include "AgentChatMarkdown.h"
#include "AssistantComposer.h"
#include "AssistantFindBar.h"
#include "AssistantMentionList.h"
#include "AssistantRequestCard.h"
#include "AssistantSetupCard.h"
#include "AssistantSidebar.h"
#include "AssistantStyle.h"
#include "AssistantText.h"
#include "AssistantTitleBar.h"
#include "AssistantTranscript.h"
#include "AssistantWaitingList.h"
#include "AssistantWorking.h"
#include "EditorAgentLog.h"
#include "EditorAgentService.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Time/DateTime.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/DragDrop/AssetDragOperation.h>
#include <EditorFramework/DragDrop/OutlinerDragOperation.h>
#include <EditorFramework/Import/ImportFileDialog.h>
#include <Localization/Loc.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <ToolElements/Dialogs/MessageDialog.h>
#include <UiCore/DragOperation.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/RichText/RichText.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

constexpr float TitleGap = 8.0f;
constexpr usize MaxTitleLetters = 120;
constexpr float AsksGap = 10.0f;
constexpr float FootGap = 10.0f;
constexpr float HeadingGap = 32.0f;
constexpr float TipGap = 13.0f;
constexpr float HeadingLine = 1.07f;
constexpr float MentionGap = 6.0f;
// 찾기 칸은 대화의 오른쪽 위에 떠 있고 스크롤 막대를 가리지 않는다.
constexpr float FindWidth = 340.0f;
constexpr float FindMargin = 8.0f;
constexpr float FindScrollBar = 10.0f;
constexpr bool WrapsToWidth = true;
// 문맥이 이만큼 차면 알린다. 그 전에는 할 일이 없으므로 보이지 않는다.
constexpr uint32 ContextWarningPercent = 80;
constexpr usize MaxAnnouncedBytes = 400;

Result<void> Place(const SharedPtr<ui::Element>& element, const ui::Geometry& geometry, Vec2 at,
                   Vec2 size) noexcept {
    if (!element || element->GetVisibility() == ui::Visibility::Collapsed) {
        return Result<void>::Success();
    }

    const Vec2 room{math::Max(0.0f, size.x), math::Max(0.0f, size.y)};
    return element->ArrangeIfNeeded(geometry.MakeChild(room, {1, 0, 0, 1, at.x, at.y}, {}, {}));
}

void SetShown(const SharedPtr<ui::Element>& element, bool shows) noexcept {
    element->SetVisibility(shows ? ui::Visibility::Visible : ui::Visibility::Collapsed);
}

} // namespace

AssistantPanel::AssistantPanel(const PanelContext& context, const Args& args) noexcept
    : Element(context.allocator), allocator_(context.allocator), context_(context), args_(args),
      parts_(context.allocator, context.shaper, args.platform, context.renderer),
      agent_(context.allocator), view_{parts_, *this, {}},
      attachments_(context.allocator, args.tools.Ids(), context.levels, context.assets,
                   context.types),
      navigator_(context, args.tools.Ids(), *this), requests_(context.allocator),
      painted_(context.allocator), shownChat_(context.allocator), selection_(context.allocator) {
}

AssistantPanel::~AssistantPanel() noexcept = default;

SharedPtr<AssistantTitleBar> AssistantPanel::MakeTitleBar() noexcept {
    const Text toggleName = Loc("EditorAgent.Title.Chats", "Show or hide the chats");
    toggleIcon_ = parts_.Icon(assistant_icons::SidebarOpen, AssistantStyle::IconSize,
                              ui::ColorRef{ui::ColorSource::Foreground});
    toggle_ = parts_.ButtonOf(toggleIcon_, AssistantStyle::PlainButton(AssistantStyle::ChipRadius),
                              Delegate<void()>::CreateLambda([this]() noexcept {
                                  ShowChats(!args_.preferences.ShowsChats());
                              }));
    parts_.Name(toggle_, toggleName);
    parts_.ToolTip(toggle_, toggleName);
    title_ = parts_.Make<ui::InlineEditableText>(parts_.Shaper(), parts_.GetPlatform());
    contextUse_ =
        parts_.Label({}, AssistantStyle::Small(), AssistantStyle::Slot(ui::ThemeSlot::Warning));
    auto end = parts_.Row(TitleGap);
    const ui::StackSlot middle{.alignment = ui::StackAlignment::Center};
    parts_.Add(end, contextUse_, middle);
    // 탭일 때 옆 칸으로 옮기는 단추다. 자리가 주지 않으면 없다.
    if (context_.barEnd) {
        parts_.Add(end, context_.barEnd, middle);
    }

    auto bar = parts_.Make<AssistantTitleBar>();
    if (!parts_.IsGood()) {
        return {};
    }

    contextUse_->SetVisibility(ui::Visibility::Collapsed);
    parts_.Check(title_->Initialize(
        {.fontSize = AssistantStyle::BodySize,
         .maximumLength = MaxTitleLetters,
         .doubleSelectDelay = 0,
         .onTextCommitted = Delegate<void(StringView, ui::TextCommitReason)>::CreateLambda(
             [this](StringView text, ui::TextCommitReason reason) noexcept {
                 if (reason != ui::TextCommitReason::Cleared && text != title_->GetText()) {
                     RenameChat(shownChat_.View(), text.TrimAscii());
                 }
             })}));
    parts_.Check(
        ui::EnableEllipsis(*title_->Label(), allocator_, parts_.Shaper(), AssistantStyle::Body()));
    parts_.Check(bar->Build(parts_, toggle_, title_, end));
    return bar;
}

SharedPtr<ui::Element> AssistantPanel::MakeTip() noexcept {
    auto tip = parts_.Make<ui::RichText>(parts_.Shaper());
    if (!tip) {
        return {};
    }

    parts_.Check(tip->Initialize({.font = AssistantStyle::Body(), .color = AssistantStyle::Dim()}));
    parts_.Check(
        tip->Styles().Set("Strong", {.typeface = ui::Typeface::Bold,
                                     .color = AssistantStyle::Slot(ui::ThemeSlot::White)}));
    // 키 모양의 밝은 배지다.
    parts_.Check(tip->Styles().Set("Key", {.color = AssistantStyle::Slot(ui::ThemeSlot::Recessed),
                                           .highlight = AssistantStyle::Dim(),
                                           .highlightRadius = AssistantStyle::ChipRadius}));
    parts_.Check(tip->SetLayoutOptions(0, rocks::text::TextAlignment::Center, WrapsToWidth));
    if (tip->Label() != nullptr) {
        parts_.Check(tip->Label()->SetParagraphStyle(
            {.lineHeightScale = AssistantStyle::LineHeight, .centersLines = true}, {},
            LinearColor{0, 0, 0, 0}));
    }

    parts_.Check(tip->SetText(Loc("EditorAgent.Start.Tip",
                                  "<Strong>Tip:</> Press <Key>F1</> while hovering over anything "
                                  "in the editor to ask about it.")));
    return tip;
}

SharedPtr<ui::Element> AssistantPanel::MakeHeading() noexcept {
    auto heading =
        parts_.Paragraph(Loc("EditorAgent.Start.Heading", "Let’s get started"),
                         {.typeface = ui::Typeface::Bold, .size = AssistantStyle::HeadingSize},
                         AssistantStyle::Slot(ui::ThemeSlot::White));
    if (heading) {
        parts_.Check(
            heading->SetLayoutOptions(0, rocks::text::TextAlignment::Center, WrapsToWidth));
        parts_.Check(heading->SetParagraphStyle(
            {.lineHeightScale = HeadingLine, .centersLines = true}, {}, LinearColor{0, 0, 0, 0}));
    }

    return heading;
}

Result<void> AssistantPanel::Initialize() noexcept {
    titleBar_ = MakeTitleBar();
    sidebar_ = parts_.Make<AssistantSidebar>(parts_, args_.library, args_.agents,
                                             static_cast<AssistantChatActions&>(*this));
    transcript_ = parts_.Make<AssistantTranscript>(view_);
    find_ = MakeFindBar();
    heading_ = MakeHeading();
    tip_ = MakeTip();
    setup_ = parts_.Make<AssistantSetupCard>(
        parts_, static_cast<AssistantActions&>(*this),
        AssistantSetupCard::Buttons{
            .allow = Delegate<void()>::CreateLambda([this]() noexcept {
                args_.service.AllowProgram();
                if (AgentChat* const chat = Chat(); chat != nullptr) {
                    chat->ClearProblem();
                    WarmUp();
                    if (sendsWhenReady_) {
                        Submit();
                    }
                }
            }),
            .check = Delegate<void()>::CreateLambda([this]() noexcept {
                if (AgentChat* const chat = Chat(); chat != nullptr) {
                    chat->ClearProblem();
                    // 사용자가 시켰으므로 어느 에이전트든 띄워 본다.
                    args_.library.StartProgram();
                    dirty_ = true;
                }
            }),
            .takeOver = Delegate<void()>::CreateLambda([this]() noexcept {
                if (AgentChatSession* const session = args_.library.Current(); session != nullptr) {
                    TellIfKept(args_.library.TakeOver(*session));
                    // 다른 에디터가 이어 말했을 수 있으므로 처음부터 다시 그린다.
                    opened_ = false;
                }
            }),
            .adopt = Delegate<void()>::CreateLambda([this]() noexcept {
                if (AgentChatSession* const session = args_.library.Current(); session != nullptr) {
                    args_.library.Adopt(*session);
                    dirty_ = true;
                }
            })});
    waiting_ =
        parts_.Make<AssistantWaitingList>(parts_, static_cast<AssistantComposerActions&>(*this));
    composer_ =
        parts_.Make<AssistantComposer>(parts_, static_cast<AssistantComposerActions&>(*this));
    // 서랍과 독 탭의 바탕색이 달라 스스로 칠한다.
    ground_ = parts_.Box(ui::StyleBrush::Color(ui::ThemeSlot::Recessed), {}, {});
    edge_ = parts_.Box(ui::StyleBrush::Color(ui::ThemeSlot::Dropdown), {}, {});
    asks_ = parts_.Column(AsksGap);
    foot_ = parts_.Column(FootGap);
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    parts_.Check(sidebar_->Build());
    parts_.Check(transcript_->Build());
    parts_.Check(find_->Build());
    parts_.Check(setup_->Build());
    parts_.Check(waiting_->Build());
    parts_.Check(composer_->Build());
    parts_.Add(foot_, setup_);
    parts_.Add(foot_, asks_);
    parts_.Add(foot_, waiting_);
    parts_.Add(foot_, composer_);
    if (!parts_.IsGood()) {
        return parts_.Take();
    }

    SetShown(asks_, false);
    SetShown(find_, false);
    ground_->SetVisibility(ui::Visibility::HitTestInvisible);
    SetClipToBounds(true);
    // 뒤의 것이 위에 그려진다. 좁을 때 옆줄이 대화를 덮는다.
    // Tab도 이 순서로 간다. 옆줄은 PlaceSidebar가 옮긴다.
    const SharedPtr<ui::Element> layers[] = {
        ground_, titleBar_, transcript_,           find_, heading_,
        tip_,    foot_,     composer_->Mentions(), edge_, sidebar_};
    for (const SharedPtr<ui::Element>& layer : layers) {
        parts_.Check(TryAddChild(layer));
    }

    if (parts_.IsGood()) {
        parts_.SetGlass(WantsGlass());
        ApplyLook();
    }

    return parts_.Take();
}

// ---- 모양 ----

bool AssistantPanel::WantsGlass() const noexcept {
    return args_.preferences.Look() == AgentChatLook::Glass;
}

void AssistantPanel::ApplyLook() noexcept {
    const ui::GlassStyle glass = AssistantStyle::PanelGlass();
    parts_.ApplyLook(*composer_, glass);
    parts_.ApplyLook(*setup_, glass);
    parts_.ApplyLook(*waiting_, glass);
    parts_.ApplyLook(*find_, glass);
    parts_.ApplyLook(*composer_->Mentions(), AssistantStyle::MenuGlass());
    for (const SharedPtr<AssistantRequestCard>& card : requests_) {
        parts_.ApplyLook(*card, glass);
    }

    titleBar_->ApplyLook(parts_);
    transcript_->ApplyLook();
    ReadPaintOrder();
}

void AssistantPanel::ReadPaintOrder() noexcept {
    painted_.Clear();
    if (parts_.IsGlass()) {
        for (const SharedPtr<ui::Element>& child : Element::PaintChildren()) {
            if (child == titleBar_) {
                continue;
            }

            parts_.Check(painted_.TryPushBack(child));
            if (child == transcript_) {
                parts_.Check(painted_.TryPushBack(titleBar_));
            }
        }
    }

    InvalidatePaintPlan();
    NoteInputPathChanged();
}

Span<const SharedPtr<ui::Element>> AssistantPanel::PaintChildren() const noexcept {
    return painted_.IsEmpty() ? Element::PaintChildren() : painted_.View();
}

// ---- 맞추기 ----

AgentChat* AssistantPanel::Chat() const noexcept {
    AgentChatSession* const session = args_.library.Current();
    return session != nullptr ? session->Chat() : nullptr;
}

uint64 AssistantPanel::Seen() const noexcept {
    // 모두 커지기만 하는 수라 더해도 바뀐 것을 놓치지 않는다. 대화를 지우면 목록의 수가 커지지만
    // 그 대화의 수가 빠지므로 목록의 수는 크게 센다.
    uint64 seen = (args_.library.Revision() + args_.agents.Revision()) << 32;
    for (const UniquePtr<AgentChatSession>& session : args_.library.Chats()) {
        seen += session->Chat() != nullptr ? session->Chat()->Revision() : 0;
    }

    return seen;
}

bool AssistantPanel::NeedsRefresh() const noexcept {
    return dirty_ || Seen() != seen_ || IsQuiet() != wasQuiet_ || EditorLink() != linkSeen_ ||
           ChangesStamp() != changesSeen_ || LinksStamp() != linksSeen_ ||
           args_.preferences.AttachesSelection() != attachesSelection_ ||
           WantsGlass() != parts_.IsGlass() ||
           (attachesSelection_ && attachments_.SelectionSerial() != selectionSeen_);
}

bool AssistantPanel::IsQuiet() const noexcept {
    const AgentChat* const chat = Chat();
    return chat != nullptr && chat->SilentFor() >= AssistantWorking::QuietMilliseconds;
}

void AssistantPanel::PlaceSidebar() noexcept {
    if (const bool covers = Covers(); covers != isSidebarOnTop_) {
        isSidebarOnTop_ = covers;
        const usize last = ChildCount() - 1;
        MoveChildWithin(covers ? 0 : last, covers ? last : 0);
        ReadPaintOrder();
    }
}

void AssistantPanel::AnnounceEnd(const AgentChat* chat) noexcept {
    const uint64 turn =
        chat != nullptr && chat->IsWorking() ? chat->Turns()[chat->Turns().Size() - 1].number : 0;
    const uint64 ended = watchedTurn_ != turn ? watchedTurn_ : 0;
    watchedTurn_ = turn;
    const AgentChatTurn* const done = chat != nullptr ? chat->Turn(ended) : nullptr;
    const ui::Application* const application = ui::Application::Find(*this);
    // 사용자가 멈춘 것은 스스로 안다.
    if (done == nullptr || application == nullptr ||
        (done->state != AgentChatTurnState::Completed &&
         done->state != AgentChatTurnState::Failed)) {
        return;
    }

    if (done->state == AgentChatTurnState::Failed) {
        application->Announce(
            Text::Format(Loc("EditorAgent.Announce.Failed", "{Agent} stopped because of a problem"),
                         {{"Agent", Text::FromValue(agent_.View())}}));
        return;
    }

    StringBuilder<1024> answer(allocator_);
    WriteAgentChatAnswer(*chat, ended, answer);
    application->Announce(Text::Format(
        Loc("EditorAgent.Announce.Done", "{Agent} answered. {Answer}"),
        {{"Agent", Text::FromValue(agent_.View())},
         {"Answer", Text::FromValue(answer.View().LeftBytesAtCodePoint(MaxAnnouncedBytes))}}));
}

void AssistantPanel::ForgetChats() noexcept {
    if (composer_) {
        composer_->ForgetChat();
    }

    dirty_ = true;
}

void AssistantPanel::ReadSelection() noexcept {
    const bool attaches = args_.preferences.AttachesSelection();
    const uint64 serial = attachments_.SelectionSerial();
    if (attaches == attachesSelection_ && serial == selectionSeen_) {
        return;
    }

    attachesSelection_ = attaches;
    selectionSeen_ = serial;
    selection_.Clear();
    if (attaches) {
        attachments_.AddSelection(selection_);
    }
}

void AssistantPanel::ShowChat(const AgentChatSession* session) noexcept {
    const StringView id = session != nullptr ? session->Record().id.View() : StringView();
    const StringView agent =
        session != nullptr ? session->Record().agent.View() : args_.library.Agent();
    if (opened_ && id == shownChat_.View() && agent == agent_.View()) {
        return;
    }

    const bool another = !opened_ || id != shownChat_.View();
    if (IsFinding()) {
        SetShown(find_, false);
    }

    if (AgentChatSession* const before = Find(shownChat_.View()); opened_ && before != nullptr) {
        before->place = transcript_->Here();
    }

    opened_ = true;
    sendsWhenReady_ = sendsWhenReady_ && !another;
    parts_.Check(shownChat_.TryAssign(id));
    parts_.Check(agent_.TryAssign(agent));
    view_.agent = agent_.View();
    // 에이전트의 이름이 든 카드들도 다시 만든다.
    transcript_->Clear();
    if (session != nullptr && session->place) {
        transcript_->GoTo(*session->place);
    }

    while (asks_->ChildCount() > 0) {
        asks_->RemoveSlot(*asks_->ChildAt(asks_->ChildCount() - 1));
    }

    requests_.Clear();
    if (another) {
        watchedTurn_ = 0;
        composer_->ReadDraft();
        warmed_ = false;
    }
}

void AssistantPanel::ShowTitle(const AgentChatSession* session) noexcept {
    const bool shows = args_.preferences.ShowsChats();
    parts_.SetIcon(toggleIcon_,
                   shows ? assistant_icons::SidebarClose : assistant_icons::SidebarOpen,
                   AssistantStyle::IconSize, ui::ColorRef{ui::ColorSource::Foreground});
    titleBar_->SetCentered(!shows);
    // 접힌 옆줄은 색만으로 나뉜다.
    edge_->SetVisibility(shows ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    if (title_->IsInEditMode()) {
        return;
    }

    String said(allocator_);
    if (session != nullptr) {
        parts_.Check(ResolveDisplayText(AssistantText::ChatTitle(*session), said));
    }

    if (said.View() != title_->GetText()) {
        parts_.Check(title_->SetText(said.View()));
    }

    title_->SetReadOnly(session == nullptr);
}

void AssistantPanel::ShowContext(const AgentChat* chat) noexcept {
    const uint64 size = chat != nullptr ? chat->ContextSize() : 0;
    const uint32 percent =
        size > 0 ? static_cast<uint32>(math::Min<uint64>(100, chat->ContextUsed() * 100 / size))
                 : 0;
    const uint32 shown = percent >= ContextWarningPercent ? percent : 0;
    if (shown == shownContext_) {
        return;
    }

    shownContext_ = shown;
    SetShown(contextUse_, shown > 0);
    if (shown == 0) {
        return;
    }

    parts_.SetText(contextUse_,
                   Text::Format(Loc("EditorAgent.Title.Context", "{Percent}% full"),
                                {{"Percent", Text::Integer(shown)}}),
                   AssistantStyle::Small());
    parts_.ToolTip(contextUse_,
                   Loc("EditorAgent.Title.ContextTip",
                       "How much of the chat the agent can still remember. When it is full the "
                       "agent shortens the older part. A new chat starts empty."));
}

void AssistantPanel::ShowRequests(const AgentChat* chat) noexcept {
    const Span<const AgentChatRequest> wanted =
        chat != nullptr ? chat->Requests() : Span<const AgentChatRequest>();
    for (usize index = requests_.Size(); index-- > 0;) {
        bool open = false;
        for (const AgentChatRequest& request : wanted) {
            open = open || request.number == requests_[index]->Request();
        }

        if (!open) {
            asks_->RemoveSlot(*requests_[index]);
            static_cast<void>(requests_.TryRemoveAt(index));
        }
    }

    for (const AgentChatRequest& request : wanted) {
        bool shown = false;
        for (const SharedPtr<AssistantRequestCard>& card : requests_) {
            shown = shown || card->Request() == request.number;
        }

        if (shown) {
            continue;
        }

        auto card = parts_.Make<AssistantRequestCard>(view_, request.number);
        if (card) {
            parts_.Check(card->Build());
            parts_.ApplyLook(*card, AssistantStyle::PanelGlass());
            parts_.Add(asks_, card);
            parts_.Check(requests_.TryPushBack(card));
            // 카드는 초점을 빼앗지 않으므로 보지 않는 사용자에게는 말로 알린다.
            if (const ui::Application* const application = ui::Application::Find(*this);
                application != nullptr) {
                application->Announce(AssistantText::RequestTitle(request, agent_.View()));
            }
        }
    }

    for (const SharedPtr<AssistantRequestCard>& card : requests_) {
        parts_.Check(card->Refresh(*chat));
    }

    SetShown(asks_, !requests_.IsEmpty());
}

void AssistantPanel::WarmUp() noexcept {
    const AgentChatSession* const session = args_.library.Current();
    if (session != nullptr && session->Chat() != nullptr &&
        session->Chat()->Problem() == AgentChatProblem::None) {
        warmed_ = true;
        args_.library.WarmUp();
    }

    dirty_ = true;
}

void AssistantPanel::Refresh() noexcept {
    if (!sidebar_ || !NeedsRefresh()) {
        return;
    }

    dirty_ = false;
    if (WantsGlass() != parts_.IsGlass()) {
        parts_.SetGlass(WantsGlass());
        ApplyLook();
    }

    AgentChatSession* const session = args_.library.Current();
    AgentChat* const chat = session != nullptr ? session->Chat() : nullptr;
    ShowChat(session);
    AnnounceEnd(chat);
    PlaceSidebar();
    ReadSelection();
    // 화면에 붙어 있을 때만 본 것이고, 볼 때만 프로그램을 미리 띄운다.
    if (chat != nullptr && ui::Application::Find(*this) != nullptr) {
        chat->MarkSeen();
        if (!warmed_ && !session->IsSaved()) {
            warmed_ = true;
            args_.library.WarmUp();
        }
    }

    const AgentChatAccess access = session != nullptr ? session->Access() : AgentChatAccess::Open;
    const bool fresh = chat == nullptr || chat->Entries().IsEmpty();
    fresh_ = fresh;
    SetShown(transcript_, !fresh);
    SetShown(heading_, fresh);
    SetShown(tip_, fresh);
    ShowTitle(session);
    ShowContext(chat);
    parts_.Check(sidebar_->Refresh(!args_.preferences.ShowsChats(), DateTime::UtcNow()));
    if (!fresh) {
        parts_.Check(transcript_->Refresh(*chat));
        if (IsFinding()) {
            find_->ShowResult(transcript_->FindResult());
        }
    } else if (IsFinding()) {
        CloseFind();
    }

    const AgentChatProblem problem = chat != nullptr ? chat->Problem() : AgentChatProblem::None;
    parts_.Check(setup_->Refresh(
        {.problem = problem,
         .access = access,
         .agent = agent_.View(),
         .chosen = args_.library.Agent(),
         .detail = problem == AgentChatProblem::NotInstalled
                       ? AgentChatSelection::InstallHelp(agent_.View())
                   : problem == AgentChatProblem::NotAllowed ? chat->ProgramShown()
                                                             : StringView(),
         .folder = chat != nullptr ? chat->ProgramFolder() : StringView(),
         .command = session != nullptr ? session->Record().command.View() : StringView()}));
    ShowRequests(chat);
    parts_.Check(
        waiting_->Refresh(chat, chat != nullptr && !chat->IsWorking() && !session->mayContinue));
    parts_.Check(composer_->Refresh({.chat = chat,
                                     .selection = selection_.View(),
                                     .sendKey = args_.preferences.SendKey(),
                                     .open = chat != nullptr && access == AgentChatAccess::Open,
                                     .fresh = fresh}));
    seen_ = Seen();
    wasQuiet_ = IsQuiet();
    linkSeen_ = EditorLink();
    changesSeen_ = ChangesStamp();
    linksSeen_ = LinksStamp();
    InvalidateArrangement();
    if (auto drawn = parts_.Take(); !drawn) {
        Log::Error(LogEditorAgent, "The Assistant window could not be updated ({Error})",
                   ErrorCodeName(drawn.Error()));
    }
}

// ---- 배치 ----

Vec2 AssistantPanel::ComputeDesiredSize(float) const noexcept {
    return {AssistantStyle::MinChatWidth, AssistantStyle::MinChatWidth};
}

bool AssistantPanel::Covers() const noexcept {
    return args_.preferences.ShowsChats() &&
           GetGeometry().size.x < AssistantStyle::SidebarWidth + AssistantStyle::MinChatWidth;
}

Result<void> AssistantPanel::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!sidebar_) {
        return Result<void>::Success();
    }

    // 폭이 바뀌어 덮거나 덮지 않게 됐으면 다음 Refresh가 순서를 옮긴다.
    dirty_ = dirty_ || Covers() != isSidebarOnTop_;
    const Vec2 size = geometry.size;
    const bool shows = args_.preferences.ShowsChats();
    // 옆줄이 덮어도 닫는 단추는 보여야 한다.
    const float sideWidth =
        shows ? math::Min(AssistantStyle::SidebarWidth, size.x - AssistantStyle::TitleHeight)
              : AssistantStyle::RailWidth;
    const float left = Covers() ? AssistantStyle::RailWidth : sideWidth;
    const float top = AssistantStyle::TitleHeight;
    const float width = math::Max(0.0f, size.x - left);
    const float height = math::Max(0.0f, size.y - top);
    const float column = math::Max(0.0f, math::Min(width, AssistantStyle::MaxColumnWidth) -
                                             AssistantStyle::ChatMargin * 2);
    // 대화의 글과 같은 자리다(AssistantTranscriptRow).
    const float columnLeft = left + math::Round((width - column) * 0.5f);

    Result<void> placed = Place(sidebar_, geometry, {0, 0}, {sideWidth, size.y});
    if (placed) {
        placed = Place(ground_, geometry, {left, 0}, {width, size.y});
    }

    if (placed) {
        placed = Place(titleBar_, geometry, {sideWidth, 0}, {size.x - sideWidth, top});
    }

    if (placed) {
        placed = Place(edge_, geometry, {sideWidth, 0}, {AssistantStyle::Outline, size.y});
    }

    const float footHeight = foot_->MeasureForWidth(column).y;
    float footTop = size.y - footHeight - AssistantStyle::ChatMargin;
    if (fresh_) {
        // 좁으면 제목도 줄을 바꾼다.
        const float headingHeight = heading_->MeasureForWidth(column).y;
        const float tipHeight = tip_->MeasureForWidth(column).y;
        const float total = headingHeight + footHeight + tipHeight + HeadingGap + TipGap;
        const float start = top + math::Max(AssistantStyle::ChatMargin, (height - total) * 0.5f);
        footTop = math::Round(start + headingHeight + HeadingGap);
        if (placed) {
            placed = Place(heading_, geometry, {columnLeft, footTop - HeadingGap - headingHeight},
                           {column, headingHeight});
        }

        if (placed) {
            placed = Place(tip_, geometry, {columnLeft, footTop + footHeight + TipGap},
                           {column, tipHeight});
        }
    } else if (placed) {
        const float room = math::Max(0.0f, footTop - top - AssistantStyle::ChatMargin * 0.5f);
        if (parts_.IsGlass()) {
            // 대화가 떠 있는 것들 밑으로 지나간다. 입력 칸의 아래로는 나오지 않는다.
            const float glassHeight =
                size.y - AssistantStyle::ChatMargin - AssistantStyle::ComposerRadius;
            transcript_->SetInsets(top, math::Max(0.0f, glassHeight - top - room));
            placed = Place(transcript_, geometry, {left, 0}, {width, glassHeight});
        } else {
            transcript_->SetInsets(0, 0);
            placed = Place(transcript_, geometry, {left, top}, {width, room});
        }

        if (placed) {
            const float findWidth = math::Min(FindWidth, width - FindMargin * 2);
            placed =
                Place(find_, geometry,
                      {left + width - findWidth - FindMargin - FindScrollBar, top + FindMargin},
                      {findWidth, find_->GetDesiredSize().y});
        }
    }

    if (placed) {
        placed = Place(foot_, geometry, {columnLeft, footTop}, {column, footHeight});
    }

    if (!placed) {
        return placed;
    }

    const SharedPtr<AssistantMentionList>& mentions = composer_->Mentions();
    const float mentionHeight = mentions->GetDesiredSize().y;
    const float composerTop = footTop + footHeight - composer_->GetGeometry().size.y;
    // 위에 자리가 없으면(시작 화면) 입력 칸 아래에 놓는다.
    const float above = composerTop - MentionGap - mentionHeight;
    const float mentionTop = above >= top ? above : footTop + footHeight + MentionGap;
    return Place(mentions, geometry, {columnLeft, mentionTop}, {column, mentionHeight});
}

// ---- 찾기 ----

SharedPtr<AssistantFindBar> AssistantPanel::MakeFindBar() noexcept {
    return parts_.Make<AssistantFindBar>(
        parts_,
        AssistantFindBar::Args{
            .onText = Delegate<void(StringView)>::CreateLambda([this](StringView text) noexcept {
                // 닫은 뒤에 늦게 온 글은 버린다. 다시 열면 칸의 글로 찾는다.
                if (const AgentChat* const chat = Chat(); chat != nullptr && IsFinding()) {
                    parts_.Check(transcript_->Find(text, *chat));
                    find_->ShowResult(transcript_->FindResult());
                }
            }),
            .onStep = Delegate<void(bool)>::CreateLambda([this](bool forward) noexcept {
                transcript_->StepFind(forward);
                find_->ShowResult(transcript_->FindResult());
            }),
            .onClose = Delegate<void()>::CreateLambda([this]() noexcept {
                CloseFind();
                composer_->Focus();
            })});
}

bool AssistantPanel::IsFinding() const noexcept {
    return find_ && find_->GetVisibility() != ui::Visibility::Collapsed;
}

void AssistantPanel::OpenFind(uint32 user) noexcept {
    // 보이는 대화를 방금 바꿨을 수 있다.
    dirty_ = true;
    Refresh();
    const AgentChat* const chat = Chat();
    if (fresh_ || chat == nullptr) {
        return;
    }

    if (!IsFinding()) {
        SetShown(find_, true);
        parts_.Check(transcript_->Find(find_->Search().GetText(), *chat));
        find_->ShowResult(transcript_->FindResult());
        InvalidateArrangement();
    }

    find_->Focus(user);
}

void AssistantPanel::CloseFind() noexcept {
    SetShown(find_, false);
    if (const AgentChat* const chat = Chat(); chat != nullptr) {
        parts_.Check(transcript_->Find({}, *chat));
    }
}

ui::KeyReply AssistantPanel::OnKeyEvent(const ui::KeyEvent& key) noexcept {
    const AgentChat* const chat = Chat();
    if (key.input.type == input::InputEventType::KeyDown &&
        key.chord == ui::KeyChord{.key = input::Key::Escape} && chat != nullptr &&
        chat->IsWorking()) {
        // 누르고 있는 동안 온 것으로 프로그램까지 끝내지 않는다.
        if (!key.input.repeat) {
            StopWork();
        }

        return ui::KeyReply::Handled();
    }

    return Element::OnKeyEvent(key);
}

bool AssistantPanel::ScrollByKey(input::Key key, bool command) noexcept {
    // 입력 칸은 몇 줄뿐이라 PageUp과 PageDown은 늘 대화의 것이다.
    if (!command && (key == input::Key::PageUp || key == input::Key::PageDown)) {
        transcript_->ScrollPage(key == input::Key::PageDown);
        return true;
    }

    // Ctrl+Home과 Ctrl+End는 글을 쓰는 칸에서 그 글의 처음과 끝이다.
    const ui::Application* const application = ui::Application::Find(*this);
    if (!command || application == nullptr || !application->IsFocusWithin(*transcript_)) {
        return false;
    }

    if (key == input::Key::Home) {
        transcript_->ScrollToStart();
    } else if (key == input::Key::End) {
        transcript_->Follow();
    }

    return key == input::Key::Home || key == input::Key::End;
}

bool AssistantPanel::OnPreviewKeyChord(uint32 user, const input::InputEvent& event,
                                       ui::KeyChord chord) noexcept {
    if (event.type == input::InputEventType::KeyDown && !chord.alt) {
        const bool command = chord.control || chord.super;
        if (event.key == input::Key::F && command && !chord.shift && !fresh_) {
            OpenFind(user);
            return true;
        }

        if (event.key == input::Key::F3 && !command && IsFinding()) {
            transcript_->StepFind(!chord.shift);
            find_->ShowResult(transcript_->FindResult());
            return true;
        }

        if (!fresh_ && !chord.shift && ScrollByKey(event.key, command)) {
            return true;
        }
    }

    return Element::OnPreviewKeyChord(user, event, chord);
}

// ---- 끌어 놓기 ----

ui::DragOverReply AssistantPanel::OnDragOver(const ui::DragEvent& event) noexcept {
    const ui::DragOperation* const drag = event.operation.Get();
    if (Attached() == nullptr || drag == nullptr) {
        return ui::DragOverReply::Unhandled;
    }

    return drag->IsA<AssetDragOperation>() || drag->IsA<OutlinerDragOperation>() ||
                   drag->IsA<ui::OsFileDragOperation>()
               ? ui::DragOverReply::Accept
               : ui::DragOverReply::Unhandled;
}

bool AssistantPanel::OnDrop(const ui::DragEvent& event) noexcept {
    Array<AgentChatAttachment>* const attached = Attached();
    ui::DragOperation* const drag = event.operation.Get();
    if (attached == nullptr || drag == nullptr) {
        return false;
    }

    if (const auto* assets = ui::DragOperationCast<AssetDragOperation>(drag)) {
        for (const StringView path : assets->Paths()) {
            static_cast<void>(attachments_.AddAsset(path, *attached));
        }
    } else if (const auto* actors = ui::DragOperationCast<OutlinerDragOperation>(drag)) {
        for (const ObjectHandle actor : actors->Actors()) {
            static_cast<void>(attachments_.AddActor(actor, *attached));
        }
    } else if (const auto* files = ui::DragOperationCast<ui::OsFileDragOperation>(drag)) {
        for (const String& path : files->Paths()) {
            AttachFile(path.View(), *attached);
        }
    } else {
        return false;
    }

    dirty_ = true;
    composer_->Focus();
    return true;
}

} // namespace rocks::editor
