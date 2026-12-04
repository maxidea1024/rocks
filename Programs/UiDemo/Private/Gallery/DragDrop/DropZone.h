#pragma once

#include "DragCandidateLink.h"
#include "DragDropStatus.h"

// 놓을 곳이다(Docs/Design/UiToolkit 29.6절). "Colors only"는 칩(ChipDragOperation)만, "Anything"은
// 갤러리 연산 모두를 받는다. 끄는 것이 위에 있으면 테두리가 판정 색(받음 Primary·거부 Error)이고,
// 받으면 놓인 이름을 보인다. 이동(Ctrl 없음)으로 받으면 원천에서 뺀다.
namespace rocks::ui::gallery {

// 놓을 곳 크기다.
inline constexpr Vec2 DropZoneSize{170, 64};

class DropZone final : public Element {
    ROCKS_UI_ELEMENT(DropZone, Element)

public:
    DropZone(GalleryContext& context, SharedPtr<DragDropStatus> status, bool colorsOnly,
             bool osFilesOnly = false) noexcept;
    ~DropZone() noexcept override;

    Result<void> Initialize(StringView title) noexcept;
    // 놓인 이름을 지운다(Reset).
    void Clear() noexcept;
    usize DropCount() const noexcept;
    // 끄는 것이 위에 있으면 판정(받음·거부)이다.
    Optional<bool> Verdict() const noexcept;
    bool IsDragCandidate() const noexcept {
        return candidate_;
    }

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    void OnDragEnter(const DragEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    DragOverReply OnDragOver(const DragEvent& event) noexcept override;
    bool OnDrop(const DragEvent& event) noexcept override;
    bool CanAcceptDragCandidate(const DragOperation& operation) const noexcept override;
    void OnDragCandidateChanged(bool candidate) noexcept override;
    void ShowFiles(Span<const String> paths) noexcept;
    void SetOsFileDragOver(bool over) noexcept;
    void SetOsFileDragCandidate(bool candidate) noexcept;

protected:
    // 붙은 창의 Application에 끌기 후보로 등록한다(DragCandidateLink).
    void OnUiHostServicesChanged() noexcept override;

private:
    bool Accepts(const DragOperation* operation) const noexcept;
    void ShowContents() noexcept;

    GalleryContext& context_;
    SharedPtr<DragDropStatus> status_;
    bool colorsOnly_;
    bool osFilesOnly_;
    bool candidate_ = false;
    bool osCandidate_ = false;
    String title_;
    String contents_;
    usize drops_ = 0;
    Optional<bool> verdict_{};
    SharedPtr<TextLabel> titleLabel_;
    SharedPtr<TextLabel> contentsLabel_;
    DragCandidateLink candidateLink_;
};

} // namespace rocks::ui::gallery
