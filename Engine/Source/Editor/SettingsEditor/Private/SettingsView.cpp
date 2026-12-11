#include "SettingsView.h"

#include "SettingsEditorLog.h"
#include "SettingsSession.h"
#include "SettingsTreeRow.h"
#include "SettingsTreeSource.h"

#include <Core/Diagnostics/Log.h>
#include <Inspector/InspectorView.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Splitter.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Lists/TreeView.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::editor {

namespace {

// 안내 글이다(31장 STD131·STD138·세부 13).
constexpr TextLiteral SettingsViewNoProjectText =
    Loc("SettingsEditor.View.NoProject", "Open a project to change settings");
constexpr TextLiteral SettingsViewUnavailableText =
    Loc("SettingsEditor.View.Unavailable", "Settings type is not available");
constexpr TextLiteral SettingsViewOpenFailedText =
    Loc("SettingsEditor.View.OpenFailed", "The settings could not be opened");
constexpr TextLiteral SettingsViewEmptyText =
    Loc("SettingsEditor.View.Empty", "No settings in this container");

// 왼쪽 트리 몫과 최소 폭이다(UE 설정 사이드바처럼 좁은 열).
constexpr float SettingsViewTreeShare = 0.25f;
constexpr float SettingsViewTreeMinWidth = 160.0f;
// 오른쪽 머리 여백이다(제목·설명·안내 줄 위아래와 양옆).
constexpr float SettingsViewHeaderMargin = 8.0f;
constexpr float SettingsViewHeaderGap = 4.0f;
// 머리 설명 줄 바꿈 폭이다(넓은 패널에서도 읽기 좋은 길이).
constexpr float SettingsViewDescriptionWrap = 720.0f;

// key가 절 키면 카탈로그 번호다(아니면 거짓).
bool SettingsViewSectionIndex(uint64 key, uint32& index) noexcept {
    if ((key & SettingsTreeCategoryBit) != 0 || key == 0) {
        return false;
    }

    index = static_cast<uint32>(key - 1);
    return true;
}

} // namespace

SettingsView::SettingsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                           ui::Platform platform) noexcept
    : Element(allocator), allocator_(allocator), shaper_(Move(shaper)), platform_(platform),
      categoryLabels_(allocator), categoryFirst_(allocator), categoryCount_(allocator),
      categorySections_(allocator), sectionLabels_(allocator) {
}

SettingsView::~SettingsView() noexcept {
    Release();
}

Result<void> SettingsView::Initialize(const SettingsViewArgs& args) noexcept {
    if (initialized_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (args.session == nullptr || args.editors == nullptr || !shaper_ ||
        !args.session->IsStarted()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    args_ = args;
    if (auto built = BuildModel(); !built) {
        return built;
    }

    if (auto built = BuildParts(); !built) {
        return built;
    }

    initialized_ = true;
    if (categorySections_.IsEmpty()) {
        (void)inspector_->ShowMessage(Text(SettingsViewEmptyText));
        return Result<void>::Success();
    }

    const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
    return Select(sections[categorySections_[0]].type);
}

Result<void> SettingsView::BuildModel() noexcept {
    const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
    if (auto sized = sectionLabels_.TryResize(sections.Size()); !sized) {
        return sized;
    }

    // 카탈로그는 컨테이너 → 범주 → 표시 이름 순이라 같은 범주가 이어진다.
    StringView category{};
    for (usize index = 0; index < sections.Size(); ++index) {
        const SettingsCatalogSection& section = sections[index];
        if (section.container != args_.container) {
            continue;
        }

        if (categoryLabels_.IsEmpty() || section.category.View() != category) {
            category = section.category.View();
            if (!categoryLabels_.TryPushBack(Text::FromValue(category)) ||
                !categoryFirst_.TryPushBack(static_cast<uint32>(categorySections_.Size())) ||
                !categoryCount_.TryPushBack(0)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (!categorySections_.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        ++categoryCount_[categoryCount_.Size() - 1];
        sectionLabels_[index] = Text::FromValue(section.displayName.View());
    }

    return Result<void>::Success();
}

Result<void> SettingsView::BuildParts() noexcept {
    auto source = SharedPtr<SettingsTreeSource>::TryMake(allocator_, *this);
    auto splitter = SharedPtr<ui::Splitter>::TryMake(allocator_, allocator_);
    auto details = SharedPtr<ui::VerticalStack>::TryMake(allocator_, allocator_);
    auto title = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto description = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto notice = SharedPtr<ui::TextLabel>::TryMake(allocator_, allocator_);
    auto inspector = SharedPtr<InspectorView>::TryMake(allocator_, allocator_, shaper_, platform_);
    if (!source || !splitter || !details || !title || !description || !notice || !inspector) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    source_ = source.Value();
    auto tree = SharedPtr<ui::TreeView>::TryMake(allocator_, allocator_, *source_);
    if (!tree) {
        return Result<void>::Failure(tree.Error());
    }

    auto ready = tree.Value()->SetRowHeight(SettingsTreeRowHeight);
    if (ready) {
        ready = inspector.Value()->Initialize({.editors = args_.editors,
                                               .viewId = args_.viewId,
                                               .layouts = args_.layouts,
                                               .defaults = args_.session,
                                               .editGate = args_.session});
    }

    if (ready) {
        ready = description.Value()->SetWrapping(SettingsViewDescriptionWrap,
                                                 text::TextAlignment::Left);
    }

    description.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::White25));
    notice.Value()->SetColor(ui::ColorRef::FromTheme(ui::ThemeSlot::Warning));
    notice.Value()->SetVisibility(ui::Visibility::Collapsed);
    const ui::StackSlot header{.before = SettingsViewHeaderMargin,
                               .crossBefore = SettingsViewHeaderMargin,
                               .crossAfter = SettingsViewHeaderMargin};
    const ui::StackSlot line{.before = SettingsViewHeaderGap,
                             .crossBefore = SettingsViewHeaderMargin,
                             .crossAfter = SettingsViewHeaderMargin};
    if (ready) {
        ready = details.Value()->TryAddSlot(title.Value(), header);
    }

    if (ready) {
        ready = details.Value()->TryAddSlot(description.Value(), line);
    }

    if (ready) {
        ready = details.Value()->TryAddSlot(notice.Value(), line);
    }

    if (ready) {
        ui::StackSlot fill = ui::Fill(1);
        fill.before = SettingsViewHeaderMargin;
        ready = details.Value()->TryAddSlot(inspector.Value(), fill);
    }

    splitter.Value()->SetOrientation(ui::StackDirection::Horizontal);
    if (ready) {
        ready = splitter.Value()->AddSlot(
            tree.Value(), {.value = SettingsViewTreeShare, .minSize = SettingsViewTreeMinWidth});
    }

    if (ready) {
        ready = splitter.Value()->AddSlot(details.Value(), {.value = 1 - SettingsViewTreeShare});
    }

    if (ready) {
        ready = TryAddChild(splitter.Value());
    }

    if (!ready) {
        return ready;
    }

    tree_ = tree.Value();
    splitter_ = splitter.Value();
    details_ = details.Value();
    title_ = title.Value();
    description_ = description.Value();
    noticeLabel_ = notice.Value();
    inspector_ = inspector.Value();
    if (auto expanded = tree_->ExpandAll(); !expanded) {
        return expanded;
    }

    SettingsView* self = this;
    tree_->SetOnSelectionChanged(
        Delegate<void()>::CreateLambda([self]() noexcept { self->OnTreeSelection(); }));
    return Result<void>::Success();
}

Result<void> SettingsView::Select(TypeId type) noexcept {
    if (!initialized_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
    for (const uint32 index : categorySections_) {
        if (sections[index].type != type) {
            continue;
        }

        syncingTree_ = true;
        tree_->ClearSelection();
        auto selected = tree_->SetItemSelection(uint64{index} + 1, true);
        syncingTree_ = false;
        if (!selected) {
            Log::Warning(LogSettingsEditor,
                         "The settings tree could not select {Section} ({Error})",
                         sections[index].section, ErrorCodeName(selected.Error()));
        }

        ShowSection(index);
        return Result<void>::Success();
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void SettingsView::OnTreeSelection() noexcept {
    if (syncingTree_) {
        return;
    }

    const Optional<uint64> key = tree_->SelectedKey();
    if (!key) {
        return;
    }

    uint32 index = 0;
    if (SettingsViewSectionIndex(*key, index)) {
        if (index < sectionLabels_.Size()) {
            ShowSection(index);
        }

        return;
    }

    // 범주를 고르면 그 범주의 첫 절을 보인다.
    if (CategorySectionCount(*key) != 0) {
        const uint64 first = CategorySectionKey(*key, 0);
        const Span<const SettingsCatalogSection> sections = args_.session->Catalog().Sections();
        (void)Select(sections[static_cast<uint32>(first - 1)].type);
    }
}

void SettingsView::ShowSection(uint32 index) noexcept {
    SettingsSession& session = *args_.session;
    const SettingsCatalogSection& section = session.Catalog().Sections()[index];
    selected_ = section.type;
    editable_ = false;
    shown_ = ObjectHandle{};
    BindLabel(*title_, sectionLabels_[index], ui::LargeFontSize);
    if (section.description.IsEmpty()) {
        description_->SetVisibility(ui::Visibility::Collapsed);
    } else {
        description_->SetVisibility(ui::Visibility::Visible);
        BindLabel(*description_, Text::FromValue(section.description.View()), ui::NormalFontSize);
    }

    if (!section.available) {
        SetNotice(Text{});
        (void)inspector_->ShowMessage(Text(SettingsViewUnavailableText));
        return;
    }

    auto opened = session.Open(section.type);
    if (!opened) {
        SetNotice(Text{});
        (void)inspector_->ShowMessage(Text(SettingsViewOpenFailedText));
        return;
    }

    shown_ = opened.Value();
    const SettingsDocument::Proxy* proxy = session.Document().Find(shown_);
    editable_ = proxy != nullptr && proxy->writable;
    SetNotice(editable_ ? Text{} : Text(SettingsViewNoProjectText));
    // 쓸 수 없는 절은 명령 없이 보인다(모든 행이 읽기 전용 — 31장 세부 13).
    auto shown = inspector_->SetTargets({.document = &session.Document(),
                                         .commands = editable_ ? &session.Commands() : nullptr,
                                         .objects = Span<const ObjectHandle>(&shown_, 1)});
    if (!shown) {
        Log::Warning(LogSettingsEditor, "Settings {Branch}.{Section} could not be shown ({Error})",
                     section.branch, section.section, ErrorCodeName(shown.Error()));
    }
}

void SettingsView::SetNotice(const Text& text) noexcept {
    notice_ = text.IsValid() ? text.Clone() : Text{};
    if (!notice_.IsValid() || notice_.IsEmpty()) {
        noticeLabel_->SetVisibility(ui::Visibility::Collapsed);
        return;
    }

    noticeLabel_->SetVisibility(ui::Visibility::Visible);
    BindLabel(*noticeLabel_, notice_, ui::NormalFontSize);
}

void SettingsView::BindLabel(ui::TextLabel& label, const Text& text, float fontSize) noexcept {
    if (auto bound = ui::BindPlainLabel(label, shaper_, text, fontSize); !bound) {
        Log::Warning(LogSettingsEditor, "A settings view label could not be shaped ({Error})",
                     ErrorCodeName(bound.Error()));
    }
}

void SettingsView::Release() noexcept {
    if (inspector_) {
        (void)inspector_->SetTargets({});
    }

    shown_ = ObjectHandle{};
    editable_ = false;
}

uint32 SettingsView::CategorySectionCount(uint64 key) const noexcept {
    if ((key & SettingsTreeCategoryBit) == 0) {
        return 0;
    }

    const uint64 category = key & ~SettingsTreeCategoryBit;
    return category < categoryCount_.Size() ? categoryCount_[static_cast<usize>(category)] : 0;
}

uint64 SettingsView::CategorySectionKey(uint64 key, uint32 index) const noexcept {
    if (index >= CategorySectionCount(key)) {
        return 0;
    }

    const usize category = static_cast<usize>(key & ~SettingsTreeCategoryBit);
    return uint64{categorySections_[categoryFirst_[category] + index]} + 1;
}

const Text* SettingsView::TreeLabel(uint64 key) const noexcept {
    if ((key & SettingsTreeCategoryBit) != 0) {
        const uint64 category = key & ~SettingsTreeCategoryBit;
        return category < categoryLabels_.Size() ? &categoryLabels_[static_cast<usize>(category)]
                                                 : nullptr;
    }

    uint32 index = 0;
    return SettingsViewSectionIndex(key, index) && index < sectionLabels_.Size() &&
                   sectionLabels_[index].IsValid()
               ? &sectionLabels_[index]
               : nullptr;
}

Vec2 SettingsView::ComputeDesiredSize(float) const noexcept {
    return splitter_ ? splitter_->GetDesiredSize() : Vec2{};
}

Result<void> SettingsView::Arrange(const ui::Geometry& geometry) noexcept {
    SetGeometry(geometry);
    if (!splitter_) {
        return Result<void>::Success();
    }

    return splitter_->ArrangeIfNeeded(
        geometry.MakeChild(geometry.size, {1, 0, 0, 1, 0, 0}, {}, {}));
}

} // namespace rocks::editor
