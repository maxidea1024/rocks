#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>
#include <UiCore/VectorImageKey.h>

namespace rocks {

class TextLiteral;

} // namespace rocks

namespace rocks::ui {

class Button;

} // namespace rocks::ui

namespace rocks::editor {

class AssetBrowserRowHost;
struct AssetPreview;

// 타일 썸네일 위의 재생·정지 단추다(Docs/Design/AudioSystem 3.60.5절 — UE
// UAssetDefinition_SoundBase::GetSoundBaseThumbnailOverlay). 종류에 미리듣기(preview)가 있는
// 에셋에만 있다. 마우스가 썸네일 위에 있으면 재생 단추가,
// 재생 중이면 마우스와 상관없이 정지 단추가 보인다. 단추를 누르면 그 에셋을 toggle하고 선택은
// 바꾸지 않는다. 단추 밖을 누르면 처리하지 않으므로 타일의 선택·끌기가 그대로 된다.
//
// 어느 단추를 보일지는 화면 갱신마다 isPlaying으로 정한다(재생이 끝나면 저절로 돌아온다).
// host는 이 부품보다 오래 산다. UI 스레드 전용이다.
class AssetPreviewOverlay final : public ui::Element {
    ROCKS_UI_ELEMENT(AssetPreviewOverlay, ui::Element)

public:
    AssetPreviewOverlay(Allocator& allocator, AssetBrowserRowHost& host) noexcept;
    ~AssetPreviewOverlay() noexcept override;

    // 두 단추를 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // 목록 부품 키의 에셋을 맡는다. 미리듣기가 없는 종류나 폴더 카드면 접는다.
    void Bind(uint64 key) noexcept;

    // 두 단추다(시험·self-test — Initialize 전이면 null).
    ui::Button* PlayButton() const noexcept;
    ui::Button* StopButton() const noexcept;

    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<ui::Button>> MakeButton(ui::VectorImageKey icon, const TextLiteral& toolTip,
                                             bool playing) noexcept;
    // 지금 이 에셋의 미리듣기다(없으면 null).
    const AssetPreview* Preview() const noexcept;
    bool IsPlaying() const noexcept;
    void Toggle() noexcept;

    Allocator& allocator_;
    AssetBrowserRowHost& host_;
    SharedPtr<ui::Button> play_;
    SharedPtr<ui::Button> stop_;
    TypeId type_{};
    AssetId asset_{};
    // 썸네일 위에 있는 마우스 수다(사용자마다 하나).
    uint32 hoverCount_ = 0;
};

} // namespace rocks::editor
