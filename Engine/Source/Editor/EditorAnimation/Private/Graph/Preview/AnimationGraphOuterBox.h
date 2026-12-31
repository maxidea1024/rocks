#pragma once

#include "../../Details/AnimationCells.h"

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ExpandableArea;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationGraphPreview;
class InspectorAssetEntryBox;

// Preview Scene Settings 탭의 "Animation Graph" 묶음이다(Docs/Design/AnimationGraph 27.5절): 이
// 그래프를 끼워 볼 바깥 그래프와 그 안의 Layer. 고르면 에셋에 바로 적는다. 미리 보기를 세게
// 잡으므로 Release로 놓는다. 칸은 미리 보기를 약하게 잡는다. UI 스레드 전용이다.
//
// 사용 예(창):
//   auto box = SharedPtr<AnimationGraphOuterBox>::TryMake(allocator, allocator);
//   (void)box.Value()->Initialize({.preview = preview, .ui = ui});
//   if (box.Value()->NeedsUpdate()) { box.Value()->Update(); }   // preview->Update() 뒤
//   box.Value()->Release();                                      // preview->Release() 전
class AnimationGraphOuterBox final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationGraphOuterBox, ui::Element)

public:
    struct Args {
        SharedPtr<AnimationGraphPreview> preview{};
        InspectorRowUi ui{};
    };

    explicit AnimationGraphOuterBox(Allocator& allocator) noexcept;
    ~AnimationGraphOuterBox() noexcept override;

    // 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists, 할당과 칸의 오류.
    Result<void> Initialize(Args&& args) noexcept;

    // 고를 수 있는 Layer가 바뀌었으면 그 줄을 다시 짓고, 아니면 칸을 맞춘다.
    void Update() noexcept;
    bool NeedsUpdate() const noexcept;

    // 미리 보기를 놓는다. 그 뒤 칸의 입력은 아무 일도 하지 않는다. 요소는 탭이 더 쥘 수 있다.
    void Release() noexcept;

    // 바깥 그래프를 고르는 칸이다. Initialize 전이면 null이다(시험).
    InspectorAssetEntryBox* GraphBox() const noexcept {
        return graphBox_.Get();
    }

    // Layer를 고르는 칸이다. Initialize 전이면 null이다(시험).
    ui::Element* LayerBox() const noexcept {
        return layerBox_.Get();
    }

    // Layer 줄의 툴팁이다. 고를 수 없으면 그 까닭이다.
    Text LayerToolTip() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildGraph() noexcept;
    Result<void> BuildLayer() noexcept;
    // 이름과 칸이 있는 줄이다. toolTip은 이름과 칸에 함께 단다.
    Result<SharedPtr<ui::Element>> MakeLine(const TextLiteral& name,
                                            const SharedPtr<ui::Element>& value,
                                            Delegate<Text()>&& toolTip) noexcept;

    Allocator& allocator_;
    Args args_{};
    AnimationCells cells_;
    SharedPtr<ui::ExpandableArea> area_;
    SharedPtr<ui::VerticalStack> lines_;
    SharedPtr<InspectorAssetEntryBox> graphBox_;
    SharedPtr<ui::Element> layerBox_;
    // lines_에 놓은 Layer 줄이다.
    SharedPtr<ui::Element> layerLine_;
    // 화면에 보이는 AnimationGraphPreviewOuter::Revision이다.
    uint64 seen_ = 0;
};

} // namespace rocks::editor
