#include "ToolPartsGallery.h"

#include <EditorFramework/EditorFrameworkLog.h>

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <UiCore/Brush.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>

namespace rocks::editor {

namespace {

ui::Brush GalleryNoBrush() noexcept {
    ui::Brush none;
    none.mode = ui::BrushMode::None;
    return none;
}

} // namespace

ToolPartsGallery::ToolPartsGallery(Allocator& allocator, ShellExtensions& extensions,
                                   const PanelContext& context, const PanelLabelFactory& makeLabel,
                                   Vec4 padding, const Text& hint, const Text& failed) noexcept
    : Element(allocator), allocator_(allocator), extensions_(extensions),
      services_{.shaper = context.shaper,
                .assets = context.assets,
                .assetEvents = context.assetEvents,
                .types = context.types,
                .kinds = context.kinds,
                .levels = context.levels,
                .worldView = context.worldView,
                .menus = context.menus,
                .commands = context.commands,
                .mainFrameCommands = context.mainFrameCommands,
                .tryout = context.tryout,
                .notifications = context.notifications,
                .assetBrowsing = context.assetBrowsing,
                .saving = context.saving,
                .settings = context.settings,
                .modules = context.modules,
                .sourceCode = context.sourceCode},
      makeLabel_(makeLabel), padding_(padding), hintText_(hint.Clone()),
      failedText_(failed.Clone()), current_(allocator) {
}

ToolPartsGallery::~ToolPartsGallery() noexcept {
    if (listening_) {
        extensions_.RemoveGalleryListener(*this);
    }
}

Result<void> ToolPartsGallery::Initialize() noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto stack = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    auto choice = SharedPtr<ui::TextComboBox>::TryMake(allocator_, allocator_, services_.shaper);
    if (!choice) {
        return Result<void>::Failure(choice.Error());
    }

    ToolPartsGallery* self = this;
    auto ready = choice.Value()->Initialize(
        {.onSelectionChanged = ui::TextComboBox::SelectionHandler::CreateLambda(
             [self](int32 index, StringView id, ui::SelectionCause) noexcept {
                 // 고름 해제(선택지에서 빠짐)는 목록 알림이 다음 쪽을 고른다.
                 if (index < 0) {
                     return;
                 }

                 if (auto shown = self->ShowPage(id); !shown) {
                     Log::Warning(LogEditorFramework,
                                  "The gallery page '{Page}' could not be shown ({Error})", id,
                                  ErrorCodeName(shown.Error()));
                 }
             }),
         .labelFor = ui::TextComboBox::LabelFactory::CreateLambda(
             [self](usize index) noexcept { return self->PageLabel(index); })});
    if (!ready) {
        return ready;
    }

    auto row = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!row) {
        return Result<void>::Failure(row.Error());
    }

    if (auto built = row.Value()->Construct(
            {.content = choice.Value(), .brush = GalleryNoBrush(), .padding = padding_});
        !built) {
        return built;
    }

    if (auto added = TryAddChild(stack.Value()); !added) {
        return added;
    }

    stack_ = stack.Value();
    choice_ = choice.Value();
    choiceRow_ = row.Value();
    if (auto added = extensions_.AddGalleryListener(*this); !added) {
        return added;
    }

    listening_ = true;
    initialized_ = true;
    if (auto refreshed = RefreshChoices(); !refreshed) {
        return refreshed;
    }

    if (extensions_.GalleryPageCount() == 0) {
        return ShowNoPages();
    }

    return ShowPage(extensions_.GalleryPageIdAt(0));
}

Result<void> ToolPartsGallery::ShowPage(StringView id) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const usize index = FindPageIndex(id);
    if (index == extensions_.GalleryPageCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!showsHint_ && current_.View() == id) {
        currentIndex_ = index;
        return Result<void>::Success();
    }

    // 앞 쪽 내용을 먼저 떼어 놓는다(새 쪽을 만드는 동안 두 쪽이 함께 살지 않게).
    if (body_) {
        (void)stack_->RemoveSlot(*body_);
        body_.Reset();
        InvalidateLayout();
    }

    if (auto copied = current_.TryAssign(id); !copied) {
        return copied;
    }

    currentIndex_ = index;
    showsHint_ = false;
    pageBuilt_ = false;
    const PanelContext context{.allocator = allocator_,
                               .shaper = services_.shaper,
                               .assets = services_.assets,
                               .assetEvents = services_.assetEvents,
                               .types = services_.types,
                               .kinds = services_.kinds,
                               .levels = services_.levels,
                               .worldView = services_.worldView,
                               .menus = services_.menus,
                               .commands = services_.commands,
                               .mainFrameCommands = services_.mainFrameCommands,
                               .tryout = services_.tryout,
                               .notifications = services_.notifications,
                               .assetBrowsing = services_.assetBrowsing,
                               .saving = services_.saving,
                               .settings = services_.settings,
                               .modules = services_.modules,
                               .sourceCode = services_.sourceCode};
    SharedPtr<ui::Element> body;
    auto content = extensions_.MakeGalleryPage(id, context);
    if (content) {
        body = content.Value();
        pageBuilt_ = true;
    } else {
        Log::Warning(LogEditorFramework,
                     "The gallery page '{Page}' could not be built ({Error}); the panel shows a "
                     "notice instead",
                     id, ErrorCodeName(content.Error()));
        auto notice = MakeNotice(failedText_);
        if (!notice) {
            return Result<void>::Failure(notice.Error());
        }

        body = notice.Value();
    }

    if (auto placed = Place(Move(body), true); !placed) {
        return placed;
    }

    // 고르기를 맞춘다(고름 사건이 다시 들어오면 보이는 쪽이라 바로 돌아간다).
    if (choice_->SelectedIndex() != static_cast<int32>(index)) {
        return choice_->Select(static_cast<int32>(index));
    }

    return Result<void>::Success();
}

ui::Element* ToolPartsGallery::PageContent() const noexcept {
    return pageBuilt_ ? body_.Get() : nullptr;
}

ui::TextComboBox* ToolPartsGallery::PageChoice() const noexcept {
    return choice_.Get();
}

bool ToolPartsGallery::RunSelfChecks(const PanelSelfCheckContext& context) noexcept {
    if (!initialized_) {
        Log::Error(LogEditorFramework, "The tool parts gallery is not initialized");
        return false;
    }

    String start(allocator_);
    if (!start.TryAssign(current_.View())) {
        return false;
    }

    bool passed = true;
    for (usize index = 0; index < extensions_.GalleryPageCount(); ++index) {
        String id(allocator_);
        if (!id.TryAssign(extensions_.GalleryPageIdAt(index))) {
            return false;
        }

        auto shown = ShowPage(id.View());
        if (!shown || PageContent() == nullptr) {
            Log::Error(LogEditorFramework, "The gallery page '{Page}' could not be built ({Error})",
                       id.View(), shown ? StringView("no content") : ErrorCodeName(shown.Error()));
            passed = false;
            continue;
        }

        if (!extensions_.RunGalleryPageCheck(id.View(), *PageContent(), context)) {
            passed = false;
        }
    }

    if (!start.IsEmpty() && FindPageIndex(start.View()) != extensions_.GalleryPageCount()) {
        if (auto back = ShowPage(start.View()); !back) {
            Log::Error(LogEditorFramework,
                       "The gallery page '{Page}' could not be shown again ({Error})", start.View(),
                       ErrorCodeName(back.Error()));
            passed = false;
        }
    }

    return passed;
}

Vec2 ToolPartsGallery::ComputeDesiredSize(float) const noexcept {
    return stack_ ? stack_->GetDesiredSize() : Vec2{};
}

Result<void> ToolPartsGallery::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!stack_) {
        return Result<void>::Success();
    }

    return stack_->ArrangeIfNeeded(geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

void ToolPartsGallery::OnGalleryPagesChanged() noexcept {
    if (auto refreshed = RefreshChoices(); !refreshed) {
        Log::Warning(LogEditorFramework,
                     "The tool parts gallery could not read the page list ({Error})",
                     ErrorCodeName(refreshed.Error()));
    }

    const usize count = extensions_.GalleryPageCount();
    Result<void> shown = Result<void>::Success();
    if (count == 0) {
        if (!showsHint_ || !body_) {
            shown = ShowNoPages();
        }
    } else if (showsHint_ || current_.IsEmpty()) {
        shown = ShowPage(extensions_.GalleryPageIdAt(0));
    } else if (const usize index = FindPageIndex(current_.View()); index != count) {
        // 보던 쪽이 남았다(앞 쪽이 빠져 자리만 바뀌었을 수 있다 — 고르기도 맞춘다).
        currentIndex_ = index;
        if (choice_->SelectedIndex() != static_cast<int32>(index)) {
            shown = choice_->Select(static_cast<int32>(index));
        }
    } else {
        // 보던 쪽이 빠졌다: 그 자리의 다음 쪽이다(맨 끝이었으면 새 끝).
        const usize next = currentIndex_ < count ? currentIndex_ : count - 1;
        shown = ShowPage(extensions_.GalleryPageIdAt(next));
    }

    if (!shown) {
        Log::Warning(LogEditorFramework,
                     "The tool parts gallery could not follow the page list ({Error})",
                     ErrorCodeName(shown.Error()));
    }
}

Result<void> ToolPartsGallery::RefreshChoices() noexcept {
    const usize count = extensions_.GalleryPageCount();
    Array<StringView> ids(allocator_);
    if (auto reserved = ids.TryReserve(count); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < count; ++index) {
        if (auto added = ids.TryPushBack(extensions_.GalleryPageIdAt(index)); !added) {
            return added;
        }
    }

    return choice_->SetOptions(Span<const StringView>(ids.Data(), ids.Size()));
}

Result<void> ToolPartsGallery::Place(SharedPtr<ui::Element> body, bool withChoice) noexcept {
    if (body_) {
        (void)stack_->RemoveSlot(*body_);
        body_.Reset();
    }

    if (choicePlaced_ && !withChoice) {
        (void)stack_->RemoveSlot(*choiceRow_);
        choicePlaced_ = false;
    }

    if (withChoice && !choicePlaced_) {
        if (auto added = stack_->TryAddSlot(choiceRow_, ui::Auto); !added) {
            return added;
        }

        choicePlaced_ = true;
    }

    if (auto added = stack_->TryAddSlot(body, ui::Fill(1)); !added) {
        InvalidateLayout();
        return added;
    }

    body_ = Move(body);
    InvalidateLayout();
    return Result<void>::Success();
}

Result<void> ToolPartsGallery::ShowNoPages() noexcept {
    auto notice = MakeNotice(hintText_);
    if (!notice) {
        return Result<void>::Failure(notice.Error());
    }

    current_.Clear();
    currentIndex_ = 0;
    pageBuilt_ = false;
    showsHint_ = true;
    return Place(notice.Value(), false);
}

Result<SharedPtr<ui::Element>> ToolPartsGallery::MakeNotice(const Text& text) noexcept {
    auto label = makeLabel_.Execute(text, ui::FontStyle{});
    if (!label) {
        return Result<SharedPtr<ui::Element>>::Failure(label.Error());
    }

    auto frame = SharedPtr<ui::Frame>::TryMake(allocator_, allocator_);
    if (!frame) {
        return Result<SharedPtr<ui::Element>>::Failure(frame.Error());
    }

    if (auto built = frame.Value()->Construct(
            {.content = label.Value(), .brush = GalleryNoBrush(), .padding = padding_});
        !built) {
        return Result<SharedPtr<ui::Element>>::Failure(built.Error());
    }

    return Result<SharedPtr<ui::Element>>::Success(frame.Value());
}

Text ToolPartsGallery::PageLabel(usize index) noexcept {
    const StringView id = choice_ ? choice_->OptionAt(index) : StringView();
    const usize page = FindPageIndex(id);
    if (page < extensions_.GalleryPageCount()) {
        return extensions_.GalleryPageNameAt(page).Clone();
    }

    return Text::FromValue(id);
}

usize ToolPartsGallery::FindPageIndex(StringView id) const noexcept {
    const usize count = extensions_.GalleryPageCount();
    for (usize index = 0; index < count; ++index) {
        if (extensions_.GalleryPageIdAt(index) == id) {
            return index;
        }
    }

    return count;
}

} // namespace rocks::editor
