#pragma once

#include "InspectorAssetMenu.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Layout/Overlay.h>

namespace rocks::ui {

class Frame;

} // namespace rocks::ui

namespace rocks::editor {

class AssetThumbnail;

// 에셋 칸 왼쪽의 썸네일이다(Docs/Design/RocksStrata 52.4절 10 — UE SPropertyEditorAsset의
// ThumbnailSize 48·테두리). 값이 없거나 대상마다 다르면 빈 바탕이다. 마우스를 올리면 테두리가
// 밝아지고, 두 번 누르면 에셋을 연다(메뉴 Edit와 같다).
//
// 수명: menu의 썸네일 서비스는 이 요소보다 오래 산다. UI 스레드 전용이다.
class InspectorAssetThumbnail final : public ui::Overlay {
    ROCKS_UI_ELEMENT(InspectorAssetThumbnail, ui::Overlay)

public:
    // 지금 값으로 맞춰 둔다. 오류: 할당·테두리 스타일 실패.
    static Result<SharedPtr<InspectorAssetThumbnail>>
    Make(Allocator& allocator, const SharedPtr<InspectorAssetMenu>& menu) noexcept;

    // Make가 쓴다.
    InspectorAssetThumbnail(Allocator& allocator, SharedPtr<InspectorAssetMenu> menu) noexcept;
    ~InspectorAssetThumbnail() noexcept override;

    // 지금 값의 그림으로 바꾼다. 요청하지 못하면 종류 그림이고 Warning이다.
    void Refresh() noexcept;

    // 그림 요소다(시험).
    const AssetThumbnail& Picture() const noexcept {
        return *picture_;
    }

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    Result<void> Build(Allocator& allocator) noexcept;
    void SetBorder(bool isHovered) noexcept;

    SharedPtr<InspectorAssetMenu> menu_;
    SharedPtr<AssetThumbnail> picture_;
    SharedPtr<ui::Frame> border_;
};

} // namespace rocks::editor
