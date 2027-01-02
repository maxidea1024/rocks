#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Layout/SizeBox.h>
#include <UiFramework/Text/LabelAttribute.h>

namespace rocks::ui {

class ComboButton;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class TexturePreviewPanel;

// 텍스처 편집기 툴바의 mip 칸이다(Docs/Design/TextureEditor.ko.md 3장 2 — UE MakeLODControlWidget):
// 체크 칸, "Mip Level N" 콤보, +, −. 체크를 끄면 화면이 배율에 맞는 mip을 고르고 콤보와 단추는
// 꺼진다. 글과 켜짐은 프레임마다 화면을 따르므로 툴바를 다시 짓지 않는다.
//
// 사용 예:
//   auto control = SharedPtr<TextureMipControl>::TryMake(allocator, allocator, shaper, panel);
//   (void)control.Value()->Initialize();
//
// 화면은 약하게 잡는다(사라지면 칸 전체가 꺼진다). allocator는 요소보다 오래 산다. UI 스레드
// 전용이다.
class TextureMipControl final : public ui::SizeBox {
    ROCKS_UI_ELEMENT(TextureMipControl, SizeBox)

public:
    TextureMipControl(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                      const SharedPtr<TexturePreviewPanel>& panel) noexcept;

    // 내용을 짓는다. 한 번만 부른다. 오류: 두 번 AlreadyExists, shaper가 없음 InvalidArgument,
    // 요소 만들기의 오류.
    Result<void> Initialize() noexcept;

    // mip을 고르는 콤보다(시험 — Initialize 전이면 null).
    ui::ComboButton* LevelCombo() const noexcept {
        return combo_.Get();
    }

private:
    Result<void> BuildCombo() noexcept;
    Result<SharedPtr<ui::Element>> MakeLevelMenu() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    WeakPtr<TexturePreviewPanel> panel_;
    SharedPtr<ui::ComboButton> combo_;
    ui::LabelAttribute level_{*this};
};

} // namespace rocks::editor
