#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshPreviewState.h"

#include <Base/InitializerList.h>

// 메시 편집기 창의 미리보기 값이다(Docs/Design/MeshEditor 13.2절 MXD32).
namespace rocks::editor {

MeshPreviewState::MeshPreviewState(Allocator& allocator) noexcept : changed_(allocator) {
}

void MeshPreviewState::SetLod(int32 lod) noexcept {
    const int32 next = lod < AutoLod ? AutoLod : lod;
    const uint32 drawn = next == AutoLod ? 0 : static_cast<uint32>(next);
    Marks marks = marks_;
    if (drawn != DrawnLod()) {
        marks.highlightedSection.Reset();
        marks.isolatedSection.Reset();
    }

    Change(next, marks);
}

void MeshPreviewState::KeepLodBelow(uint32 count) noexcept {
    if (lod_ != AutoLod && static_cast<uint32>(lod_) >= count) {
        SetLod(AutoLod);
    }
}

void MeshPreviewState::HighlightSection(MeshSectionRef section) noexcept {
    Marks marks;
    marks.highlightedSection = section;
    if (marks_.isolatedSection.HasValue() && marks_.isolatedSection.Value() == section) {
        marks.isolatedSection = section;
    }

    Change(LodToDraw(section.lod), marks);
}

void MeshPreviewState::IsolateSection(MeshSectionRef section) noexcept {
    Marks marks;
    marks.isolatedSection = section;
    if (marks_.highlightedSection.HasValue() && marks_.highlightedSection.Value() == section) {
        marks.highlightedSection = section;
    }

    Change(LodToDraw(section.lod), marks);
}

void MeshPreviewState::HighlightSlot(uint32 slot) noexcept {
    Marks marks;
    marks.highlightedSlot = slot;
    if (marks_.isolatedSlot.HasValue() && marks_.isolatedSlot.Value() == slot) {
        marks.isolatedSlot = slot;
    }

    Change(lod_, marks);
}

void MeshPreviewState::IsolateSlot(uint32 slot) noexcept {
    Marks marks;
    marks.isolatedSlot = slot;
    if (marks_.highlightedSlot.HasValue() && marks_.highlightedSlot.Value() == slot) {
        marks.highlightedSlot = slot;
    }

    Change(lod_, marks);
}

void MeshPreviewState::ClearHighlight() noexcept {
    Marks marks = marks_;
    marks.highlightedSection.Reset();
    marks.highlightedSlot.Reset();
    Change(lod_, marks);
}

void MeshPreviewState::ClearIsolate() noexcept {
    Marks marks = marks_;
    marks.isolatedSection.Reset();
    marks.isolatedSlot.Reset();
    Change(lod_, marks);
}

void MeshPreviewState::ClearMarks() noexcept {
    Change(lod_, Marks{});
}

void MeshPreviewState::KeepMarksWithin(Span<const uint32> sectionCounts,
                                       uint32 slotCount) noexcept {
    Marks marks = marks_;
    for (Optional<MeshSectionRef>* section : {&marks.highlightedSection, &marks.isolatedSection}) {
        if (section->HasValue() &&
            (section->Value().lod >= sectionCounts.Size() ||
             section->Value().section >= sectionCounts[section->Value().lod])) {
            section->Reset();
        }
    }

    for (Optional<uint32>* slot : {&marks.highlightedSlot, &marks.isolatedSlot}) {
        if (slot->HasValue() && slot->Value() >= slotCount) {
            slot->Reset();
        }
    }

    Change(lod_, marks);
}

void MeshPreviewState::Change(int32 lod, const Marks& marks) noexcept {
    if (lod_ == lod && marks_ == marks) {
        return;
    }

    lod_ = lod;
    marks_ = marks;
    changed_.Broadcast();
}

int32 MeshPreviewState::LodToDraw(uint32 lod) const noexcept {
    return lod == DrawnLod() ? lod_ : static_cast<int32>(lod);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
