#pragma once

#include "SkeletonBoneRows.h"

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class PropertyGrid;

} // namespace rocks::ui

namespace rocks::editor {

class SkeletonBonePose;
class SkeletonState;

// 고른 본의 Details다(Docs/Design/MeshEditor 17.13절 3). 고른 본이 없으면 비어 있다. 안내 글은
// 소켓의 패널(SkeletonDetailsPanel)이 보인다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto panel = SharedPtr<SkeletonBoneDetailsPanel>::TryMake(allocator, allocator);
//   auto ready = panel.Value()->Initialize({.state = state, .pose = pose, .source = source,
//                                           .shaper = shaper, .platform = platform});
class SkeletonBoneDetailsPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonBoneDetailsPanel, ui::Element)

public:
    struct Args {
        SharedPtr<SkeletonState> state{};
        SharedPtr<SkeletonBonePose> pose{};
        // 미리보기의 자세를 읽는다.
        SharedPtr<SkeletonPoseSource> source{};
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
    };

    explicit SkeletonBoneDetailsPanel(Allocator& allocator) noexcept;
    ~SkeletonBoneDetailsPanel() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑·구독의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 상태와 자세를 그만 듣는다. 요소가 더 살아 있어도 된다.
    void Disconnect() noexcept;

    // 미리보기가 새 자세를 그린다. 값을 다시 읽는다.
    void ShowPose() noexcept;

    SkeletonBoneRows* Rows() const noexcept {
        return rows_.Get();
    }

    ui::PropertyGrid* Grid() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 고른 것이나 두 에셋이 바뀌었다.
    void Sync() noexcept;
    void HandleAssetsRead() noexcept;
    void Rebuild() noexcept;
    void UpdateStates() noexcept;

    Allocator& allocator_;
    SharedPtr<SkeletonState> state_;
    SharedPtr<SkeletonBonePose> pose_;
    // 격자보다 오래 산다.
    SharedPtr<SkeletonBoneRows> rows_;
    SharedPtr<ui::PropertyGrid> grid_;
};

} // namespace rocks::editor
