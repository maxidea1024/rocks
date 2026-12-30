#pragma once

#include "DragCandidateLink.h"
#include "DragDropStatus.h"

namespace rocks::ui::gallery {

// 놓을 곳 크기다.
inline constexpr Vec2 DropZoneSize{170, 64};

// 놓을 곳이다(Docs/Design/UiToolkit 29.6절). "Colors only"는 칩(ChipDragOperation)만, "Anything"은
// 갤러리 연산 모두를 받는다. osFilesOnly면 갤러리 끌기는 받지 않고 OS 파일만 받는다(36.10절 DT3 —
// 외부 끌기가 OnDragOver·OnDrop으로 온다). 끄는 것이 위에 있으면 테두리가 판정 색(받음
// Primary·거부 Error)이고, 받으면 놓인 이름을 보인다. 이동(Ctrl 없음)으로 받으면 원천에서 뺀다.
// 끌기 후보(받을 수 있는 끌기가 진행 중)이면 옅게 강조한다.
//
// 사용 예:
//   auto zone = SharedPtr<DropZone>::TryMake(allocator, context, status, true);
//   (void)zone.Value()->Initialize("Colors only");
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
    void OnDropHintChanged(DropHintState state) noexcept override;
    // OS에서 놓은 파일 이름(경로 끝)을 보이고 상태 줄에 알린다(osFilesOnly 칸 — 놓은 수를 센다).
    void ShowFiles(Span<const String> paths) noexcept;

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
    String title_;
    String contents_;
    usize drops_ = 0;
    Optional<bool> verdict_{};
    SharedPtr<TextLabel> titleLabel_;
    SharedPtr<TextLabel> contentsLabel_;
    DragCandidateLink candidateLink_;
};

} // namespace rocks::ui::gallery
