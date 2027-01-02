#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/ElementAttribute.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/LabelAttribute.h>

namespace rocks::ui {

class ComboButton;
class CommandList;
class Slider;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class TextureEditorPreferences;
class TexturePreviewPanel;

// 텍스처 편집기 툴바의 배율 칸이다(Docs/Design/TextureEditor.ko.md 3장 2 — UE
// MakeZoomControlWidget): "Zoom" 글, 로그 눈금 슬라이더, 지금 배율을 보이는 콤보(25–400%, Scale To
// Fit, Scale To Fill). 슬라이더와 글은 프레임마다 화면을 따르므로 휠로 바꾼 배율도 바로 보인다.
//
// 사용 예:
//   auto control = SharedPtr<TextureZoomControl>::TryMake(allocator, allocator, shaper, panel,
//                                                         commands, &preferences);
//   (void)control.Value()->Initialize();
//
// 화면은 약하게 잡는다. preferences와 allocator는 요소보다 오래 산다. UI 스레드 전용이다.
class TextureZoomControl final : public ui::SizeBox {
    ROCKS_UI_ELEMENT(TextureZoomControl, SizeBox)

public:
    TextureZoomControl(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                       const SharedPtr<TexturePreviewPanel>& panel,
                       SharedPtr<ui::CommandList> commands,
                       TextureEditorPreferences* preferences) noexcept;

    // 내용을 짓는다. 한 번만 부른다. 오류: 두 번 AlreadyExists, shaper·commands·preferences가 없음
    // InvalidArgument, 요소 만들기의 오류.
    Result<void> Initialize() noexcept;

    // 안의 막대와 콤보다(시험 — Initialize 전이면 null).
    ui::Slider* ZoomSlider() const noexcept {
        return slider_.Get();
    }

    ui::ComboButton* ZoomCombo() const noexcept {
        return combo_.Get();
    }

private:
    // 막대의 자리를 화면의 배율에 묶는다.
    class SliderAttribute final : public ui::AttributeBinding {
    public:
        explicit SliderAttribute(TextureZoomControl& owner) noexcept;

        void Start() noexcept;

    private:
        void EvaluateValue() noexcept override;

        TextureZoomControl& control_;
    };

    Result<void> BuildSlider() noexcept;
    Result<void> BuildCombo() noexcept;
    Result<SharedPtr<ui::Element>> MakeZoomMenu() noexcept;
    void SyncSlider() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    WeakPtr<TexturePreviewPanel> panel_;
    SharedPtr<ui::CommandList> commands_;
    TextureEditorPreferences* preferences_ = nullptr;
    SharedPtr<ui::Slider> slider_;
    SharedPtr<ui::ComboButton> combo_;
    SliderAttribute sliderValue_{*this};
    ui::LabelAttribute percent_{*this};
};

} // namespace rocks::editor
