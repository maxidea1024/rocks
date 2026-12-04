#include "DropZone.h"

#include "ChipDragOperation.h"
#include "DragDropReport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Text/Path.h>
#include <UiCore/DragEvent.h>
#include <UiCore/OsFileDragOperation.h>
#include <UiCore/PaintList.h>

namespace rocks::ui::gallery {

namespace {

constexpr LogCategory LogDropZone{"UiDemo.DragDrop"};
constexpr float DropZoneRadius = 4;
constexpr float DropZoneOutline = 1;
// 판정 테두리 두께다(끄는 것이 위에 있을 때).
constexpr float DropZoneVerdictOutline = 2;
// 후보 테두리는 Primary를 조금 흐리게, 바탕은 Primary 쪽으로 이만큼 섞는다(받음 판정이면 더
// 진하게).
constexpr float DropZoneCandidateOutlineAlpha = 0.8f;
constexpr float DropZoneCandidateTint = 0.14f;
constexpr float DropZoneAcceptTint = 0.28f;
constexpr Vec2 DropZoneTitleAt{8, 6};
constexpr Vec2 DropZoneContentsAt{8, 30};
constexpr StringView EmptyContents = "(empty)";
constexpr StringView ContentsSeparator = ", ";

} // namespace

DropZone::DropZone(GalleryContext& context, SharedPtr<DragDropStatus> status, bool colorsOnly,
                   bool osFilesOnly) noexcept
    : Element(context.allocator), context_(context), status_(Move(status)), colorsOnly_(colorsOnly),
      osFilesOnly_(osFilesOnly), title_(context.allocator), contents_(context.allocator) {
    SetClipToBounds(true);
}

DropZone::~DropZone() noexcept {
    candidateLink_.Detach(*this);
}

void DropZone::OnUiHostServicesChanged() noexcept {
    Element::OnUiHostServicesChanged();
    candidateLink_.Attach(*this);
}

Result<void> DropZone::Initialize(StringView title) noexcept {
    auto titleLabel = MakeText(context_, title, NormalBoldFont);
    auto contentsLabel =
        MakeText(context_, EmptyContents, SmallFont, ColorRef::FromTheme(ThemeSlot::Foreground));
    if (!titleLabel || !contentsLabel) {
        return Result<void>::Failure(!titleLabel ? titleLabel.Error() : contentsLabel.Error());
    }

    auto added = TryAddChild(titleLabel.Value());
    if (added) {
        added = TryAddChild(contentsLabel.Value());
    }

    if (added) {
        added = title_.TryAssign(title);
    }

    if (!added) {
        return added;
    }

    titleLabel_ = titleLabel.Value();
    contentsLabel_ = contentsLabel.Value();
    return Result<void>::Success();
}

void DropZone::Clear() noexcept {
    contents_.Clear();
    drops_ = 0;
    ShowContents();
}

void DropZone::ShowFiles(Span<const String> paths) noexcept {
    contents_.Clear();
    for (const String& path : paths) {
        const auto name = Path::FileName(path.View());
        if (!name) {
            Log::Warning(LogDropZone, "A dropped path could not be split ({Error}): {Path}",
                         ErrorCodeName(name.Error()), path.View());
            continue;
        }

        if ((!contents_.IsEmpty() && !contents_.TryAppend(ContentsSeparator)) ||
            !contents_.TryAppend(name.Value())) {
            Log::Warning(LogDropZone, "Dropped file names could not be displayed");
            break;
        }
    }

    drops_ += paths.Size();
    ShowContents();
    status_->Report(contents_.View());
}

void DropZone::SetOsFileDragOver(bool over) noexcept {
    if (!osFilesOnly_) {
        return;
    }

    if (over == verdict_.HasValue() && (!over || verdict_.Value())) {
        return;
    }

    if (over) {
        verdict_ = true;
    } else {
        verdict_.Reset();
    }

    InvalidatePaint();
}

void DropZone::SetOsFileDragCandidate(bool candidate) noexcept {
    if (osFilesOnly_ && osCandidate_ != candidate) {
        osCandidate_ = candidate;
        InvalidatePaint();
    }
}

usize DropZone::DropCount() const noexcept {
    return drops_;
}

Optional<bool> DropZone::Verdict() const noexcept {
    return verdict_;
}

Vec2 DropZone::ComputeDesiredSize(float) const noexcept {
    return DropZoneSize;
}

Result<void> DropZone::Arrange(const Geometry& geometry) noexcept {
    SetGeometry(geometry);
    const auto place = [&geometry](Element* child, Vec2 at) noexcept {
        return child ? child->ArrangeIfNeeded(geometry.MakeChild(child->GetDesiredSize(),
                                                                 {1, 0, 0, 1, at.x, at.y}, {}, {}))
                     : Result<void>::Success();
    };
    auto arranged = place(titleLabel_.Get(), DropZoneTitleAt);
    if (arranged) {
        arranged = place(contentsLabel_.Get(), DropZoneContentsAt);
    }

    return arranged;
}

Result<void> DropZone::OnPaint(PaintList& list, int32 layer) const noexcept {
    // 바탕은 Recessed, 테두리는 평소 DropdownOutline·판정이면 Primary(받음)·Error(거부)다.
    const ThemeColors& theme = list.Theme();
    LinearColor outline = theme.Get(ThemeSlot::DropdownOutline);
    float width = DropZoneOutline;
    if (candidate_ || osCandidate_) {
        outline = theme.Get(ThemeSlot::Primary);
        outline.a *= DropZoneCandidateOutlineAlpha;
        width = DropZoneVerdictOutline;
    }

    if (verdict_) {
        outline = theme.Get(verdict_.Value() ? ThemeSlot::Primary : ThemeSlot::Error);
        width = DropZoneVerdictOutline;
    }

    LinearColor fill = theme.Get(ThemeSlot::Recessed);
    if (candidate_ || osCandidate_ || (osFilesOnly_ && verdict_ && verdict_.Value())) {
        const LinearColor accent = theme.Get(ThemeSlot::Primary);
        const float strength =
            verdict_ && verdict_.Value() ? DropZoneAcceptTint : DropZoneCandidateTint;
        const float alpha = fill.a;
        fill = LinearColor::Lerp(fill, accent, strength);
        fill.a = alpha;
    }

    const Brush box = Brush::RoundedBox(fill, DropZoneRadius, outline, width);
    return list.TryAddBrush(GetGeometry(), box, LinearColor{1, 1, 1, 1}, layer);
}

bool DropZone::Accepts(const DragOperation* operation) const noexcept {
    return !osFilesOnly_ &&
           (colorsOnly_ ? DragOperationCast<ChipDragOperation>(operation) != nullptr
                        : DragOperationCast<GalleryDragOperation>(operation) != nullptr);
}

bool DropZone::CanAcceptDragCandidate(const DragOperation& operation) const noexcept {
    return osFilesOnly_ ? operation.IsA<OsFileDragOperation>() : Accepts(&operation);
}

void DropZone::OnDragCandidateChanged(bool candidate) noexcept {
    if (candidate_ != candidate) {
        candidate_ = candidate;
        InvalidatePaint();
    }
}

void DropZone::OnDragEnter(const DragEvent& event) noexcept {
    verdict_ = Accepts(event.operation.Get());
    InvalidatePaint();
}

void DropZone::OnDragLeave(const DragEvent& event) noexcept {
    verdict_.Reset();
    InvalidatePaint();
    if (auto* operation = DragOperationCast<GalleryDragOperation>(event.operation.Get())) {
        operation->SetVerdict({});
    }
}

DragOverReply DropZone::OnDragOver(const DragEvent& event) noexcept {
    const bool accepts = Accepts(event.operation.Get());
    if (auto* operation = DragOperationCast<GalleryDragOperation>(event.operation.Get())) {
        operation->Observe(event);
        operation->SetVerdict(accepts);
    }

    return accepts ? DragOverReply::Accept : DragOverReply::Reject;
}

bool DropZone::OnDrop(const DragEvent& event) noexcept {
    auto* operation = DragOperationCast<GalleryDragOperation>(event.operation.Get());
    if (!operation || !Accepts(operation)) {
        return false;
    }

    // 놓인 이름을 이어 붙인다. 이동이면 원천에서 뺀다.
    auto appended =
        contents_.IsEmpty() ? Result<void>::Success() : contents_.TryAppend(ContentsSeparator);
    if (appended) {
        appended = contents_.TryAppend(operation->Name());
    }

    if (!appended) {
        Log::Warning(LogDropZone, "A dropped name could not be shown: {Error}",
                     ErrorCodeName(appended.Error()));
    }

    ++drops_;
    ShowContents();
    const bool copy = event.modifiers.control;
    if (!copy) {
        operation->RemoveFromSource();
    }

    ReportDrop(*status_, operation->Name(), title_.View(), copy);
    return true;
}

void DropZone::ShowContents() noexcept {
    if (!contentsLabel_) {
        return;
    }

    const StringView shown = contents_.IsEmpty() ? EmptyContents : contents_.View();
    if (auto set = context_.text.SetText(*contentsLabel_, shown, SmallFont); !set) {
        Log::Warning(LogDropZone, "Drop zone contents could not be shaped: {Error}",
                     ErrorCodeName(set.Error()));
    }
}

} // namespace rocks::ui::gallery
