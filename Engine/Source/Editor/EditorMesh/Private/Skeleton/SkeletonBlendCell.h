#pragma once

#include <Animation/BoneBlendProfileMode.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <SkeletonView/SkeletonItemRef.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class SpinBox;
class TextShaper;
enum class SpinCommitReason : uint8;

} // namespace rocks::ui

namespace rocks::editor {

// Skeleton 트리의 "Blend Profile" 열의 칸이다(Docs/Design/MeshEditor 17.9절 MX9e3 — UE
// FSkeletonTreeBoneItem): 고른 프로필에서 본 하나의 값을 고친다. 끄는 동안에는 칸만 바뀌고 확정할
// 때 한 번 알린다. 행이 칸을 다시 쓰므로 Bind가 값을 바꾼다. 소유 스레드 전용이다.
//
// 고치는 중(끌기나 글)에 다시 묶으면 고치던 것은 앞의 본과 프로필에 확정하고, 그 뒤에 새 값을
// 보인다.
//
// 사용 예:
//   auto cell = SharedPtr<SkeletonBlendCell>::TryMake(allocator, allocator);
//   ROCKS_RETURN_IF_ERROR(cell.Value()->Initialize({.shaper = shaper, .onCommitted = ...}));
//   ROCKS_RETURN_IF_ERROR(cell.Value()->Bind({.profile = arm, .joint = bone, .scale = 0.5f}));
class SkeletonBlendCell final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonBlendCell, ui::Element)

public:
    // 프로필, 본이나 가상 본, 새 값, 끌어서 바꾼 것인지다. 에셋을 바꿨으면 참을 돌려준다.
    using CommitHandler = Delegate<bool(Name, const SkeletonItemRef&, float, bool)>;

    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 값이 그대로인 확정과 그만둔 끌기는 알리지 않는다.
        CommitHandler onCommitted{};
    };

    struct Shown {
        Name profile{};
        SkeletonItemRef joint{};
        float scale = 1.0f;
        // 끄는 범위를 정한다.
        BoneBlendProfileMode mode = BoneBlendProfileMode::WeightFactor;
        // 거짓이면 칸이 꺼진다.
        bool enabled = false;
    };

    explicit SkeletonBlendCell(Allocator& allocator) noexcept;
    ~SkeletonBlendCell() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // 오류: Initialize 전 NotReady, 칸의 오류.
    Result<void> Bind(const Shown& shown) noexcept;
    // 고치던 값(끌기나 글)을 알리지 않고 버리고 마지막에 묶은 값을 보인다. 초점과 capture를 놓는다.
    // 알리는 동안에 부르면 아무것도 하지 않는다.
    void CancelEditing() noexcept;
    // 글로 값을 치는 중인지다.
    bool IsTyping() const noexcept;

    // 시험이 보는 부품이다.
    ui::SpinBox* Box() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 고치는 중이 아니면 shown_을 칸에 보인다.
    Result<void> Show() noexcept;
    void HandleCommitted(double value, ui::SpinCommitReason reason) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::SpinBox> box_;
    Shown shown_{};
    // 칸에 보인 것이다. 고치는 동안에는 shown_이 바뀌어도 그대로다.
    Shown active_{};
    bool canceled_ = false;
    // 고치던 것을 버리는 중이다. 초점을 놓는 일이 미뤄지면 늦게 오는 확정까지 남는다.
    bool discarding_ = false;
    bool committing_ = false;
};

} // namespace rocks::editor
