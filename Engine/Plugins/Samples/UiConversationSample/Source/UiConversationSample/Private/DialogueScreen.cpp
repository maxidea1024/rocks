#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <UiConversationSample/ConversationChoiceViewModel.generated.h>
#include <UiConversationSample/ConversationSampleNames.h>
#include <UiConversationSample/DialogueScreen.generated.h>
#include <UiConversationSample/DialogueScreen.h>
#include <UiFramework/Application/Application.h>
#include <UiScreens/Screen.generated.h>
#include <UiScreens/ScreenContainer.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Lists/ListViewWidget.generated.h>
#include <UiWidget/Text/RichTextBlockWidget.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>

namespace rocks::conversation_sample {

namespace {

constexpr LogCategory LogDialogue{"ConversationSample"};
constexpr double MillisecondsPerSecond = 1000.0;

// 대사의 사본이다(Text는 노드를 나눠 쥔다). 오류: 할당 실패.
Result<ConversationLine> CloneLine(const ConversationLine& line, Allocator& allocator) noexcept {
    ConversationLine copy(allocator);
    copy.speaker = line.speaker.Clone();
    copy.body = line.body.Clone();
    copy.next = line.next;
    for (const ConversationChoice& choice : line.choices) {
        ConversationChoice picked;
        picked.text = choice.text.Clone();
        picked.next = choice.next;
        if (auto pushed = copy.choices.TryPushBack(Move(picked)); !pushed) {
            return Result<ConversationLine>::Failure(pushed.Error());
        }
    }

    return Result<ConversationLine>::Success(Move(copy));
}

} // namespace

DialogueScreen::DialogueScreen(Allocator& allocator) noexcept
    : ui::Screen(allocator), lines_(allocator) {
    // 선택지가 없는 대사에서 화면이 초점을 가진다(보이는 focusable만 초점 후보다).
    SetFocusable(true);
    InitDefaultVisibility(ui::WidgetVisibility::Visible);
}

DialogueScreen::~DialogueScreen() = default;

Result<void> DialogueScreen::OnInitializeTree(ObjectRegistry& objects) noexcept {
    objects_ = &objects;
    SetDisplayBackInActionBar(true);
    if (auto mapped =
            SetInputMapping(AssetId{ConversationInputContextId}, ConversationInputContextPriority);
        !mapped) {
        return mapped;
    }

    // 선택지는 본문이 다 드러난 뒤에 보인다.
    if (auto hidden = [&]() noexcept -> Result<void> {
            auto list = objects.ResolveForWrite<ui::ListViewWidget>(objects.OwnerAccess(),
                                                                    FindNamed(DialogueChoicesName));
            return list ? list.Value().Get().Value()->SetVisibility(ui::WidgetVisibility::Collapsed)
                        : Result<void>::Failure(list.Error());
        }();
        !hidden) {
        Log::Error(LogDialogue, "The dialogue screen has no choice list '{Name}' ({Error})",
                   DialogueChoicesName, hidden.Error());
        return hidden;
    }

    return ui::Screen::OnInitializeTree(objects);
}

void DialogueScreen::OnInitialized() noexcept {
    ui::Screen::OnInitialized();
    if (auto bound =
            BindAction(ConversationContinueActionId,
                       Delegate<bool()>::CreateLambda([this]() noexcept { return Continue(); }));
        !bound) {
        Log::Error(LogDialogue, "Could not bind the continue action ({Error})", bound.Error());
    }

    if (objects_ == nullptr) {
        return;
    }

    // 마우스로 누른 선택지다(누르는 순간 목록이 그 항목을 골랐다).
    auto list = objects_->ResolveForWrite<ui::ListViewWidget>(objects_->OwnerAccess(),
                                                              FindNamed(DialogueChoicesName));
    if (list) {
        auto added = list.Value().Get().Value()->OnItemClicked().TryAddLambda(
            [this](uint64) noexcept { (void)Continue(); });
        if (!added) {
            Log::Error(LogDialogue, "Could not listen to choice clicks ({Error})", added.Error());
        }
    }
}

void DialogueScreen::OnActivated() noexcept {
    ui::Screen::OnActivated();
    StartRevealTimer();
}

void DialogueScreen::OnDeactivated() noexcept {
    timer_ = {};
    ui::Screen::OnDeactivated();
}

void DialogueScreen::OnHostAttached() noexcept {
    ui::Screen::OnHostAttached();
    // 붙기 전에 활성이 됐거나 다른 앱으로 옮겨 붙었다.
    timer_ = {};
    StartRevealTimer();
}

void DialogueScreen::OnDestruct() noexcept {
    timer_ = {};
    ui::Screen::OnDestruct();
}

Result<void> DialogueScreen::Start(const ConversationScript& script) noexcept {
    if (objects_ == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (auto valid = script.Validate(); !valid) {
        return valid;
    }

    Array<ConversationLine> lines(objects_->ObjectAllocator());
    for (const ConversationLine& line : script.lines) {
        auto copy = CloneLine(line, objects_->ObjectAllocator());
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        if (auto pushed = lines.TryPushBack(Move(copy.Value())); !pushed) {
            return pushed;
        }
    }

    lines_ = Move(lines);
    Log::Info(LogDialogue, "Dialogue started with {Lines} lines", lines_.Size());
    return ShowLine(0);
}

bool DialogueScreen::Continue() noexcept {
    if (line_ == ConversationScriptEnd) {
        return false;
    }

    if (revealing_) {
        FinishReveal(true);
        return true;
    }

    const ConversationLine& line = lines_[static_cast<usize>(line_)];
    int32 next = line.next;
    if (!line.choices.IsEmpty()) {
        auto list = objects_->Resolve<ui::ListViewWidget>(objects_->OwnerAccess(),
                                                          FindNamed(DialogueChoicesName));
        Optional<uint32> picked;
        if (list) {
            const ui::ListViewWidget& value = *list.Value().Get().Value();
            picked = value.FindItem(value.SelectedItem());
        }

        if (!picked || *picked >= line.choices.Size()) {
            Log::Info(LogDialogue, "Line {Line} waits for a choice", line_);
            return true;
        }

        next = line.choices[*picked].next;
        Log::Info(LogDialogue, "Line {Line}: chose {Choice}", line_, *picked);
    }

    if (auto shown = ShowLine(next); !shown) {
        Log::Error(LogDialogue, "Line {Line} could not be shown ({Error})", next, shown.Error());
    }

    return true;
}

void DialogueScreen::Advance(double seconds) noexcept {
    if (!revealing_ || !math::IsFinite(seconds) || seconds <= 0) {
        return;
    }

    ObjectAccessScope scope(objects_->OwnerAccess());
    {
        auto body = objects_->ResolveForWrite<ui::RichTextBlockWidget>(objects_->OwnerAccess(),
                                                                       FindNamed(DialogueBodyName));
        if (!body) {
            Log::Error(LogDialogue, "The dialogue body could not be written ({Error})",
                       body.Error());
            FinishReveal(false);
            return;
        }

        ui::RichTextBlockWidget& value = *body.Value().Get().Value();
        if (!value.CachedElement()) {
            return;
        }

        const usize total = value.ClusterCount();
        if (revealMilliseconds_ > 0) {
            elapsed_ += seconds * MillisecondsPerSecond;
            // 긴 프레임은 남은 수까지만 센다(정수 변환이 넘치지 않게).
            const double steps = math::Min(math::Floor(elapsed_ / revealMilliseconds_),
                                           static_cast<double>(total - revealed_));
            elapsed_ -= steps * revealMilliseconds_;
            revealed_ += static_cast<usize>(steps);
        } else {
            revealed_ = total;
        }

        if (revealed_ < total) {
            if (auto shown = value.SetRevealedClusters(revealed_); shown) {
                return;
            }

            Log::Warning(LogDialogue, "Line {Line} could not be revealed step by step", line_);
        }
    }

    FinishReveal(false);
}

Result<void> DialogueScreen::SetRevealMilliseconds(float milliseconds) noexcept {
    if (!math::IsFinite(milliseconds) || milliseconds < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    revealMilliseconds_ = milliseconds;
    return Result<void>::Success();
}

float DialogueScreen::RevealMilliseconds() const noexcept {
    return revealMilliseconds_;
}

int32 DialogueScreen::CurrentLine() const noexcept {
    return line_;
}

bool DialogueScreen::IsRevealing() const noexcept {
    return revealing_;
}

ObjectHandle DialogueScreen::FindNamed(StringView name) const noexcept {
    if (objects_ == nullptr) {
        return {};
    }

    auto tree = objects_->Resolve<ui::WidgetTree>(objects_->OwnerAccess(), Tree());
    if (!tree) {
        return {};
    }

    auto found = tree.Value().Get().Value()->FindWidget(*objects_, name);
    return found ? found.Value() : ObjectHandle{};
}

Result<void> DialogueScreen::ShowLine(int32 line) noexcept {
    const ObjectAccessContext access = objects_->OwnerAccess();
    ObjectAccessScope scope(access);
    PresentChoices(false);
    line_ = line;
    revealing_ = false;
    timer_ = {};
    if (line == ConversationScriptEnd) {
        Log::Info(LogDialogue, "Dialogue finished");
        // 올리지 않은 화면이면 닫을 것이 없다.
        if (Container() != nullptr) {
            return Dismiss();
        }

        return Result<void>::Success();
    }

    const ConversationLine& value = lines_[static_cast<usize>(line)];
    {
        auto speaker =
            objects_->ResolveForWrite<ui::TextLabelWidget>(access, FindNamed(DialogueSpeakerName));
        auto named = speaker ? speaker.Value().Get().Value()->SetText(value.speaker)
                             : Result<void>::Failure(speaker.Error());
        if (!named) {
            return named;
        }
    }

    {
        auto body =
            objects_->ResolveForWrite<ui::RichTextBlockWidget>(access, FindNamed(DialogueBodyName));
        if (!body) {
            return Result<void>::Failure(body.Error());
        }

        // 먼저 감춰 새 글자가 한 프레임 다 보이지 않게 한다.
        ui::RichTextBlockWidget& text = *body.Value().Get().Value();
        auto hidden = text.SetRevealedClusters(usize{0});
        auto written = hidden ? text.SetText(value.body) : Move(hidden);
        if (!written) {
            return written;
        }
    }

    if (auto filled = FillChoices(); !filled) {
        return filled;
    }

    revealed_ = 0;
    elapsed_ = 0;
    revealing_ = true;
    Log::Info(LogDialogue, "Line {Line} started", line);
    if (revealMilliseconds_ <= 0) {
        FinishReveal(false);
        return Result<void>::Success();
    }

    StartRevealTimer();
    return Result<void>::Success();
}

Result<void> DialogueScreen::FillChoices() noexcept {
    const ObjectAccessContext access = objects_->OwnerAccess();
    Allocator& allocator = objects_->ObjectAllocator();
    // 목록이 참조를 가질 때까지 GC에서 지킨다.
    Array<RootRef<Object>> keep(allocator);
    Array<ObjectHandle> items(allocator);
    for (const ConversationChoice& choice : lines_[static_cast<usize>(line_)].choices) {
        auto made =
            objects_->NewObject<Object>(access, GeneratedType<ConversationChoiceViewModel>::Id());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        const ObjectHandle handle = made.Value().Handle();
        if (auto kept = keep.TryPushBack(Move(made.Value())); !kept) {
            return kept;
        }

        auto item = objects_->ResolveForWrite<ConversationChoiceViewModel>(access, handle);
        auto written = item ? item.Value().Get().Value()->SetText(choice.text.Clone())
                            : Result<void>::Failure(item.Error());
        if (!written) {
            return written;
        }

        if (auto pushed = items.TryPushBack(handle); !pushed) {
            return pushed;
        }
    }

    auto list =
        objects_->ResolveForWrite<ui::ListViewWidget>(access, FindNamed(DialogueChoicesName));
    return list ? list.Value().Get().Value()->SetListItems(*objects_, items.View())
                : Result<void>::Failure(list.Error());
}

void DialogueScreen::FinishReveal(bool skipped) noexcept {
    timer_ = {};
    revealing_ = false;
    ObjectAccessScope scope(objects_->OwnerAccess());
    {
        auto body = objects_->ResolveForWrite<ui::RichTextBlockWidget>(objects_->OwnerAccess(),
                                                                       FindNamed(DialogueBodyName));
        auto shown = body ? body.Value().Get().Value()->SetRevealedClusters({})
                          : Result<void>::Failure(body.Error());
        if (!shown) {
            Log::Error(LogDialogue, "Line {Line} could not be shown in full ({Error})", line_,
                       shown.Error());
        }
    }

    if (skipped) {
        Log::Info(LogDialogue, "Line {Line} skipped to the end", line_);
    } else {
        Log::Info(LogDialogue, "Line {Line} is fully shown", line_);
    }

    if (!lines_[static_cast<usize>(line_)].choices.IsEmpty()) {
        PresentChoices(true);
    }
}

void DialogueScreen::PresentChoices(bool shown) noexcept {
    ui::ScreenContainer* const container = Container();
    {
        auto list = objects_->ResolveForWrite<ui::ListViewWidget>(objects_->OwnerAccess(),
                                                                  FindNamed(DialogueChoicesName));
        if (!list) {
            Log::Error(LogDialogue, "The choice list could not be written ({Error})", list.Error());
            return;
        }

        ui::ListViewWidget& value = *list.Value().Get().Value();
        const ObjectHandle target = shown ? list.Value().Handle() : ObjectHandle{};
        if (auto set = value.SetVisibility(shown ? ui::WidgetVisibility::Visible
                                                 : ui::WidgetVisibility::Collapsed);
            !set) {
            Log::Error(LogDialogue, "The choice list visibility was not set ({Error})",
                       set.Error());
        }

        if (auto set = SetFocusTarget(*objects_, target); !set) {
            Log::Warning(LogDialogue, "The focus target was not changed ({Error})", set.Error());
        }

        if (shown) {
            if (auto picked = value.SetSelectedItem(value.Items()[0]); !picked) {
                Log::Warning(LogDialogue, "The first choice was not selected ({Error})",
                             picked.Error());
            }

            // 떨어져 있는 목록은 나중에 화면의 초점 대상으로 받는다.
            if (container != nullptr) {
                (void)value.NavigateToIndex(0, container->UserId());
            }

            return;
        }
    }

    if (container != nullptr && IsActive()) {
        (void)container->FocusDesiredTarget();
    }
}

void DialogueScreen::StartRevealTimer() noexcept {
    if (!revealing_ || timer_ || !IsActive()) {
        return;
    }

    // 붙기 전이면 OnHostAttached가 다시 부른다.
    const SharedPtr<ui::Element> element = CachedElement();
    ui::Application* const app = element ? ui::Application::Find(*element) : nullptr;
    if (app == nullptr) {
        return;
    }

    auto timer = app->StartFrameTimer(
        element, Delegate<void(double)>::CreateRaw(this, &DialogueScreen::Advance));
    if (!timer) {
        Log::Error(LogDialogue, "Line {Line} is shown at once: the frame timer failed ({Error})",
                   line_, timer.Error());
        FinishReveal(false);
        return;
    }

    timer_ = Move(timer.Value());
}

} // namespace rocks::conversation_sample
