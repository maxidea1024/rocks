#include "PropertyGridText.h"

#include <Core/Diagnostics/Log.h>
#include <Localization/Loc.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/ToolElementsLog.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Layout/VerticalStack.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Text/PlainLabel.h>

// 디테일 격자의 구획 단추 줄이다(Docs/Design/UiToolkit 35.24절 — UE SDetailsView의
// RebuildSectionSelector·OnSectionCheckedChanged).
namespace rocks::ui {

namespace {

constexpr TextLiteral GridAllSection = Loc("ToolElements.PropertyGrid.AllSection", "All");
constexpr TextLiteral GridModifiedSection =
    Loc("ToolElements.PropertyGrid.ModifiedSection", "Modified");

bool ContainsId(Span<const String> ids, StringView id) noexcept {
    for (const String& known : ids) {
        if (known.View() == id) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> PropertyGrid::BuildSectionRow() noexcept {
    auto row = SharedPtr<WrapStack>::TryMake(allocator_, allocator_);
    auto frame = SharedPtr<Frame>::TryMake(allocator_, allocator_);
    if (!row || !frame) {
        return Result<void>::Failure(!row ? row.Error() : frame.Error());
    }

    // 받은 폭에서 줄을 바꾼다(UE SWrapBox UseAllottedSize).
    row.Value()->SetUseAllottedSize(true);
    auto built = row.Value()->SetSpacing({spacing_.sectionGap, spacing_.sectionGap});
    if (built) {
        built = frame.Value()->Construct({.content = row.Value(),
                                          .brush = TransparentBrush(),
                                          .padding = spacing_.sectionPadding});
    }

    if (built) {
        frame.Value()->SetVisibility(Visibility::Collapsed);
        built = stack_->TryAddSlot(frame.Value(), {});
    }

    if (built) {
        sectionRow_ = row.Value();
        sectionFrame_ = frame.Value();
    }

    return built;
}

Result<void> PropertyGrid::UpdateSections() noexcept {
    if (!sectionRow_) {
        return Result<void>::Success();
    }

    Array<PropertyGridSection> sections(allocator_);
    if (options_.showSections && source_->OffersSections()) {
        if (auto listed = source_->ListSections(sections); !listed) {
            return listed;
        }
    }

    // 구획이 하나도 없으면 All만 남기지 않고 줄을 숨긴다(UE와 같다).
    if (!sections.IsEmpty()) {
        auto all = sections.TryPushBack({.id = PropertyGridAllSectionId, .name = GridAllSection});
        if (all && options_.showHelperSections) {
            all = sections.TryPushBack(
                {.id = PropertyGridModifiedSectionId, .name = GridModifiedSection});
        }

        if (!all) {
            return all;
        }
    }

    selectedSections_.Clear();
    if (!sections.IsEmpty()) {
        if (auto read = source_->SelectedSections(selectedSections_); !read) {
            return read;
        }
    }

    // 같은 구획이면 단추를 그대로 둔다(누르는 중인 단추를 잃지 않는다).
    bool same = sections.Size() == sectionIds_.Size();
    for (usize index = 0; same && index < sections.Size(); ++index) {
        same = sectionIds_[index].View() == sections[index].id;
    }

    if (!same) {
        if (auto made = MakeSectionButtons(sections.View()); !made) {
            // 반쯤 만든 줄을 보이지 않는다.
            ClearSectionButtons();
            selectedSections_.Clear();
            sectionFrame_->SetVisibility(Visibility::Collapsed);
            return made;
        }
    }

    sectionFrame_->SetVisibility(sections.IsEmpty() ? Visibility::Collapsed : Visibility::Visible);
    return Result<void>::Success();
}

void PropertyGrid::ClearSectionButtons() noexcept {
    sectionIds_.Clear();
    while (sectionRow_->ChildCount() > 0) {
        if (!sectionRow_->RemoveChild(*sectionRow_->ChildAt(sectionRow_->ChildCount() - 1))) {
            Log::Error(LogToolElements, "The property grid could not remove its section buttons");
            return;
        }
    }
}

Result<void> PropertyGrid::MakeSectionButtons(Span<const PropertyGridSection> sections) noexcept {
    ClearSectionButtons();
    PropertyGrid* self = this;
    for (usize index = 0; index < sections.Size(); ++index) {
        String id(allocator_);
        if (auto named = id.TryAssign(sections[index].id); !named) {
            return named;
        }

        if (auto stored = sectionIds_.TryPushBack(Move(id)); !stored) {
            return stored;
        }

        auto button = SharedPtr<CheckBox>::TryMake(allocator_, allocator_);
        auto label = MakePlainLabel(allocator_, shaper_, sections[index].name.text, SmallFontSize);
        if (!button || !label) {
            return Result<void>::Failure(!button ? button.Error() : label.Error());
        }

        label.Value()->SetVisibility(Visibility::HitTestInvisible);
        auto built = button.Value()->SetThemeCheckBoxStyle(BasicFilterButtonStyleName,
                                                           DefaultBasicFilterButtonStyle);
        if (built) {
            built = button.Value()->TryAddChild(label.Value());
        }

        if (!built) {
            return built;
        }

        button.Value()->BindState(Delegate<CheckState()>::CreateLambda([self, index]() noexcept {
            return index < self->sectionIds_.Size() &&
                           self->IsSectionShown(self->sectionIds_[index].View())
                       ? CheckState::Checked
                       : CheckState::Unchecked;
        }));
        CheckBox* pressed = button.Value().Get();
        button.Value()->SetOnChanged(
            Delegate<void(CheckState)>::CreateLambda([self, pressed, index](CheckState) noexcept {
                const Application* app = Application::Find(*self);
                self->SectionPressed(index, app != nullptr &&
                                                app->IsControlDown(pressed->ActivatingUser()));
            }));
        if (built = sectionRow_->TryAddChild(button.Value()); !built) {
            return built;
        }
    }

    return Result<void>::Success();
}

bool PropertyGrid::FiltersSections() const noexcept {
    // 기억한 고름이 지금 보이는 단추에 하나도 없으면 All과 같다. 격자가 까닭 없이 비어 보이지
    // 않는다.
    for (const String& id : selectedSections_) {
        if (ContainsId(sectionIds_.View(), id.View())) {
            return true;
        }
    }

    return false;
}

bool PropertyGrid::IsSectionShown(StringView id) const noexcept {
    return id == PropertyGridAllSectionId
               ? !FiltersSections()
               : ContainsId(sectionIds_.View(), id) && ContainsId(selectedSections_.View(), id);
}

bool PropertyGrid::ShowsOnlyModified() const noexcept {
    return options_.showOnlyModified || IsSectionShown(PropertyGridModifiedSectionId);
}

bool PropertyGrid::PassesSections(uint64 categoryKey) const noexcept {
    // 검색 중에는 구획으로 거르지 않는다(UE FDetailCategoryImpl::FilterNode). Modified는 모든
    // 구획의 바뀐 속성을 보인다.
    if (!words_.IsEmpty() || !FiltersSections() || IsSectionShown(PropertyGridModifiedSectionId)) {
        return true;
    }

    for (const String& id : selectedSections_) {
        if (ContainsId(sectionIds_.View(), id.View()) &&
            source_->IsInSection(categoryKey, id.View())) {
            return true;
        }
    }

    return false;
}

void PropertyGrid::SectionPressed(usize index, bool additive) noexcept {
    if (index >= sectionIds_.Size()) {
        return;
    }

    const StringView id = sectionIds_[index].View();
    const bool selected = ContainsId(selectedSections_.View(), id);
    Result<void> changed = Result<void>::Success();
    if (!additive) {
        selectedSections_.Clear();
    } else if (selected) {
        for (usize slot = selectedSections_.Size(); slot > 0; --slot) {
            if (selectedSections_[slot - 1].View() == id) {
                changed = selectedSections_.TryRemoveAt(slot - 1);
            }
        }
    }

    // 고른 단추를 그냥 다시 누르면 그 단추 하나만 남고, Ctrl과 함께 누르면 빠진다(UE와 같다).
    if (changed && id != PropertyGridAllSectionId && !(additive && selected)) {
        String added(allocator_);
        changed = added.TryAssign(id);
        if (changed) {
            changed = selectedSections_.TryPushBack(Move(added));
        }
    }

    if (changed) {
        source_->OnSectionsSelected(selectedSections_.View());
        changed = ApplyFilter();
    }

    if (!changed) {
        Log::Warning(LogToolElements, "The property grid could not change its sections: {Error}",
                     ErrorCodeName(changed.Error()));
    }
}

WrapStack* PropertyGrid::SectionRow() const noexcept {
    return sectionRow_.Get();
}

CheckBox* PropertyGrid::SectionButton(StringView id) const noexcept {
    for (usize index = 0; index < sectionIds_.Size(); ++index) {
        if (sectionIds_[index].View() == id) {
            return ElementCast<CheckBox>(sectionRow_->ChildAt(index));
        }
    }

    return nullptr;
}

} // namespace rocks::ui
