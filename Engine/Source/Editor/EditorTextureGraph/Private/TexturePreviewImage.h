#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 계산한 그림 하나를 보이는 요소다(Docs/Design/TextureGraph.ko.md 7.3절). 노드 안 작은 그림과
// Preview 탭의 큰 그림이 함께 쓴다. 그림은 비율을 지키며 가운데에 놓인다. 계산하지 못했으면 경고
// 그림을 두고 까닭을 툴팁으로 보인다. 텍스처는 TextureGraphPreviews의 것이고, 놓기 전에 Clear를
// 부른다. UI 스레드 전용이다.
//
// 사용 예:
//   auto picture = SharedPtr<TexturePreviewImage>::TryMake(allocator, allocator, shaper, 96.0f);
//   picture.Value()->ShowTexture(texture, 1.0f);
//   picture.Value()->ShowProblem(Text(message));
class TexturePreviewImage final : public ui::Element {
    ROCKS_UI_ELEMENT(TexturePreviewImage, ui::Element)

public:
    // size는 원하는 한 변이다(논리 픽셀). 더 넓은 자리를 받으면 자리에 맞게 커진다.
    TexturePreviewImage(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        float size) noexcept;
    ~TexturePreviewImage() noexcept override;

    // aspect는 폭/높이다.
    void ShowTexture(ui::UiTextureId texture, float aspect) noexcept;
    void ShowProblem(const Text& reason) noexcept;
    // 바탕만 남긴다.
    void Clear() noexcept;

    // 가로와 세로로 두 번씩 이어 보인다.
    void SetTiled(bool tiled) noexcept;

    bool IsTiled() const noexcept {
        return tiled_;
    }

    ui::UiTextureId Texture() const noexcept {
        return texture_;
    }

    bool HasProblem() const noexcept {
        return hasProblem_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    void SetReason(const Text& reason) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    float size_;
    float aspect_ = 1.0f;
    ui::UiTextureId texture_ = ui::NoUiTexture;
    bool hasProblem_ = false;
    bool tiled_ = false;
};

} // namespace rocks::editor
