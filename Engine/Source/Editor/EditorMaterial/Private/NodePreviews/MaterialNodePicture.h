#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class MaterialBrush;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 그림 한 변과 둘레 여백이다(UE SGraphNodeMaterialBase — ExpressionPreviewSize 96, 여백 5).
inline constexpr float MaterialNodePictureSize = 96.0f;
inline constexpr float MaterialNodePicturePadding = 5.0f;
inline constexpr float MaterialNodeBodySize =
    MaterialNodePictureSize + 2.0f * MaterialNodePicturePadding;

// 머티리얼 노드 안의 결과 그림이다(Docs/Design/MaterialEditor 12.5b절). 그리지 못하면 경고 그림을
// 가운데 두고 까닭을 툴팁으로 보인다. 아직 준비하지 않았으면 어두운 바탕만 있다. 무엇을 그릴지는
// MaterialNodePreviews가 정한다.
//
// 사용 예:
//   auto picture = SharedPtr<MaterialNodePicture>::TryMake(allocator, allocator, shaper);
//   picture.Value()->ShowBrush(brush);
//   picture.Value()->ShowProblem(Text(MaterialNodeNoResultText));
//
// 스레드: UI 스레드 전용이다.
class MaterialNodePicture final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialNodePicture, ui::Element)

public:
    MaterialNodePicture(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MaterialNodePicture() noexcept override;

    void ShowBrush(SharedPtr<ui::MaterialBrush> brush) noexcept;
    void ShowProblem(const Text& reason) noexcept;
    // 바탕만 남긴다.
    void Clear() noexcept;

    bool HasBrush() const noexcept {
        return static_cast<bool>(brush_);
    }

    bool HasProblem() const noexcept {
        return hasProblem_;
    }

    // 한 번이라도 화면에 그렸는가다. 보이지 않는 노드는 그림을 만들지 않는다.
    bool WasPainted() const noexcept {
        return wasPainted_;
    }

    // 마지막으로 물은 뒤 그렸는가다(실시간 그림을 보이는 동안만 이어 그린다).
    bool TakePainted() noexcept;
    bool IsPainted() const noexcept {
        return isPainted_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    void SetReason(const Text& reason) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::MaterialBrush> brush_;
    bool hasProblem_ = false;
    mutable bool wasPainted_ = false;
    mutable bool isPainted_ = false;
};

} // namespace rocks::editor
