#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshDetailsCheck.h"
#include "MeshDetailsLayout.h"
#include "Preview/MeshPreviewState.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Localization/Loc.h>
#include <UiFramework/Layout/StackPanel.h>
#include <UiFramework/Popups/TextToolTip.h>
#include <UiFramework/Text/PlainLabel.h>
#include <UiFramework/Text/TextLabel.h>

// 섹션·슬롯 행 이름 칸의 Highlight·Isolate 체크다(Docs/Design/MeshEditor 13.5절 2 — UE
// PersonaMeshDetails OnGenerateCustomNameWidgetsForSection·…ForMaterialArray). 값은 창의
// MeshPreviewState이고 문서를 고치지 않는다.
namespace rocks::editor {

namespace {

constexpr TextLiteral MarkHighlightText = Loc("MeshEditor.Details.Highlight", "Highlight");
constexpr TextLiteral MarkIsolateText = Loc("MeshEditor.Details.Isolate", "Isolate");
constexpr TextLiteral MarkHighlightSectionToolTip =
    Loc("MeshEditor.Details.Highlight.SectionToolTip", "Highlights this section in the viewport");
constexpr TextLiteral MarkIsolateSectionToolTip =
    Loc("MeshEditor.Details.Isolate.SectionToolTip", "Isolates this section in the viewport");
constexpr TextLiteral MarkHighlightSlotToolTip =
    Loc("MeshEditor.Details.Highlight.SlotToolTip", "Highlights this material in the viewport");
constexpr TextLiteral MarkIsolateSlotToolTip =
    Loc("MeshEditor.Details.Isolate.SlotToolTip", "Isolates this material in the viewport");

// 체크 줄 위 여백이다(UE Padding(0, 2, 0, 0)).
constexpr float MarkCheckGap = 2.0f;

template <class T>
bool MarkIs(const Optional<T>& mark, const T& value) noexcept {
    return mark.HasValue() && mark.Value() == value;
}

} // namespace

Result<void> MeshDetailsLayout::AddMarkChecks(Allocator& allocator, ui::StackPanel& column,
                                              const MarkTarget& target,
                                              MarkWidgets& widgets) noexcept {
    const bool slot = target.slot;
    for (const bool isolate : {false, true}) {
        const Text toolTip =
            isolate ? Text(slot ? MarkIsolateSlotToolTip : MarkIsolateSectionToolTip)
                    : Text(slot ? MarkHighlightSlotToolTip : MarkHighlightSectionToolTip);
        auto check = MakeMeshCheck(
            allocator, rowUi_, Text(isolate ? MarkIsolateText : MarkHighlightText), true,
            IsMarked(target, isolate),
            Delegate<void(ui::CheckState)>::CreateLambda(
                [weak = WeakFromThis(), target, isolate](ui::CheckState state) noexcept {
                    if (const SharedPtr<MeshDetailsLayout> layout = weak.Lock()) {
                        layout->SetMarked(target, isolate, state == ui::CheckState::Checked);
                    }
                }));
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        if (auto tipped = ui::SetTextToolTip(*check.Value(), allocator, rowUi_.shaper, toolTip);
            !tipped) {
            return tipped;
        }

        if (auto placed = column.TryAddSlot(check.Value(), {.before = MarkCheckGap}); !placed) {
            return placed;
        }

        check.Value()->SetEnabled(CanMark(target));
        (isolate ? widgets.isolate : widgets.highlight) = check.Value();
    }

    return Result<void>::Success();
}

Result<SharedPtr<ui::Element>> MeshDetailsLayout::MakeSlotName(Allocator& allocator, uint32 slot,
                                                               const Text& name) noexcept {
    using ElementResult = Result<SharedPtr<ui::Element>>;
    if (!started_ || slot >= slotWidgets_.Size()) {
        return ElementResult::Failure(!started_ ? ErrorCode::NotReady : ErrorCode::InvalidArgument);
    }

    auto column =
        SharedPtr<ui::StackPanel>::TryMake(allocator, allocator, ui::StackDirection::Vertical);
    auto label = ui::MakePlainLabel(allocator, rowUi_.shaper, name, rowUi_.fontSize);
    if (!column || !label) {
        return ElementResult::Failure(!column ? column.Error() : label.Error());
    }

    auto made = column.Value()->TryAddSlot(label.Value(), {});
    if (made) {
        made = AddMarkChecks(allocator, *column.Value(), {.index = slot, .slot = true},
                             slotWidgets_[slot].marks);
    }

    return made ? ElementResult::Success(column.Value()) : ElementResult::Failure(made.Error());
}

bool MeshDetailsLayout::CanMark(const MarkTarget& target) const noexcept {
    return target.slot || (preview_ != nullptr && target.lod >= preview_->MinimumLod());
}

bool MeshDetailsLayout::IsMarked(const MarkTarget& target, bool isolate) const noexcept {
    if (preview_ == nullptr) {
        return false;
    }

    if (target.slot) {
        return MarkIs(isolate ? preview_->IsolatedSlot() : preview_->HighlightedSlot(),
                      target.index);
    }

    return MarkIs(isolate ? preview_->IsolatedSection() : preview_->HighlightedSection(),
                  MeshSectionRef{target.lod, target.index});
}

void MeshDetailsLayout::SetMarked(const MarkTarget& target, bool isolate, bool on) noexcept {
    const bool known =
        target.slot ? target.index < shape_.slots : target.index < SectionCount(target.lod);
    if (!started_ || !known) {
        return;
    }

    if (!on) {
        // 이미 다른 것이 표시돼 있으면 그대로 둔다(늦게 온 체크).
        if (IsMarked(target, isolate)) {
            isolate ? preview_->ClearIsolate() : preview_->ClearHighlight();
        }

        return;
    }

    if (target.slot) {
        isolate ? preview_->IsolateSlot(target.index) : preview_->HighlightSlot(target.index);
        return;
    }

    const MeshSectionRef section{target.lod, target.index};
    isolate ? preview_->IsolateSection(section) : preview_->HighlightSection(section);
}

void MeshDetailsLayout::SyncMarks() noexcept {
    const auto sync = [this](const MarkTarget& target, const MarkWidgets& widgets) noexcept {
        for (const bool isolate : {false, true}) {
            const SharedPtr<ui::CheckBox> check =
                (isolate ? widgets.isolate : widgets.highlight).Lock();
            if (!check) {
                continue;
            }

            check->SetEnabled(CanMark(target));
            if (auto set = check->SetState(MeshCheckState(IsMarked(target, isolate))); !set) {
                Warn("refresh a highlight check", set.Error());
            }
        }
    };
    for (usize slot = 0; slot < slotWidgets_.Size(); ++slot) {
        sync({.index = static_cast<uint32>(slot), .slot = true}, slotWidgets_[slot].marks);
    }

    for (usize lod = 0; lod < sectionWidgets_.Size(); ++lod) {
        for (usize section = 0; section < sectionWidgets_[lod].Size(); ++section) {
            sync({.lod = static_cast<uint32>(lod), .index = static_cast<uint32>(section)},
                 sectionWidgets_[lod][section].marks);
        }
    }
}

Result<void> MeshDetailsLayout::DropMissingMarks() noexcept {
    Array<uint32> sections(allocator_);
    if (auto reserved = sections.TryReserve(shape_.lods.Size()); !reserved) {
        return reserved;
    }

    for (uint32 lod = 0; lod < LodCount(); ++lod) {
        (void)sections.TryPushBack(SectionCount(lod));
    }

    preview_->KeepMarksWithin(sections.View(), shape_.slots);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
