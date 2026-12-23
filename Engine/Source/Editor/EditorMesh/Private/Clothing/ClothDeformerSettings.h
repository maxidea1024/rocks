#pragma once

#include "ClothSnapshot.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

class CheckBox;
class NumericEntryBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ClothingState;

// 고른 천 LOD의 렌더 매핑 설정 세 칸이다(Docs/Design/MeshEditor 12.5절 4 — UE SClothAssetSelector의
// "Mesh Proxy Deformer"): Use Multiple Influences, Search Radius(여러 영향을 켰을 때만), Smooth
// Transition. 숫자는 확정할 때 한 번 쓴다. 고른 천 LOD가 없으면 모두 꺼진다. 소유 스레드 전용이다.
class ClothDeformerSettings final : public ui::StackPanel {
    ROCKS_UI_ELEMENT(ClothDeformerSettings, ui::StackPanel)

public:
    ClothDeformerSettings(Allocator& allocator, SharedPtr<ClothingState> state) noexcept;

    // 칸을 만들고 지금 값을 보인다. 오류: 두 번 AlreadyExists, 할당·셰이핑의 오류.
    Result<void> Initialize(const SharedPtr<ui::TextShaper>& shaper,
                            const ui::Platform& platform) noexcept;
    // 상태의 값을 보인다.
    void Sync() noexcept;

    ui::CheckBox* MultipleInfluences() const noexcept;
    ui::NumericEntryBox* SearchRadius() const noexcept;
    ui::CheckBox* SmoothTransition() const noexcept;

private:
    // 고른 천 LOD의 설정에서 change가 고친 것을 쓰고 칸을 맞춘다.
    template <class Change>
    void Write(const Change& change) noexcept;

    Allocator& allocator_;
    SharedPtr<ClothingState> state_;
    SharedPtr<ui::CheckBox> multiple_;
    SharedPtr<ui::NumericEntryBox> radius_;
    SharedPtr<ui::CheckBox> smooth_;
    // 반경 칸이 보이는 천과 LOD다. 고치는 동안은 바뀌지 않는다.
    uint32 radiusCloth_ = NumericLimits<uint32>::Max();
    uint32 radiusLod_ = NumericLimits<uint32>::Max();
};

} // namespace rocks::editor
