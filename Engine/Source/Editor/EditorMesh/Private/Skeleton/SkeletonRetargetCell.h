#pragma once

#include <Animation/Skeleton.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class ComboButton;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Skeleton 트리의 "Translation Retargeting" 열의 칸이다(Docs/Design/MeshEditor 17.9절 MX9e2 — UE
// FSkeletonTreeBoneItem): 본의 방식을 보이는 단추와, 다섯 방식을 고르는 메뉴. 행이 칸을 다시
// 쓰므로 Bind가 값을 바꾼다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto cell = SharedPtr<SkeletonRetargetCell>::TryMake(allocator, allocator);
//   ROCKS_RETURN_IF_ERROR(cell.Value()->Initialize({.shaper = shaper, .onPicked = ...}));
//   ROCKS_RETURN_IF_ERROR(cell.Value()->Bind({.bone = name, .mode = mode, .enabled = true}));
class SkeletonRetargetCell final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonRetargetCell, ui::Element)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        // 메뉴에서 고른 본과 방식이다. 지금 방식을 다시 골라도 부른다.
        Delegate<void(Name, BoneTranslationRetarget)> onPicked{};
    };

    struct Shown {
        Name bone{};
        BoneTranslationRetarget mode = BoneTranslationRetarget::Animation;
        ui::ColorRef color{ui::ColorSource::Foreground};
        // 거짓이면 단추가 꺼진다.
        bool enabled = false;
    };

    explicit SkeletonRetargetCell(Allocator& allocator) noexcept;
    ~SkeletonRetargetCell() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // shown을 보인다. 다른 본이면 열린 메뉴를 닫는다. 오류: Initialize 전 NotReady, 글자의 오류.
    Result<void> Bind(const Shown& shown) noexcept;
    // 보일 본이 없는 행이 부른다. 열린 메뉴를 닫는다.
    void Reset() noexcept;

    // 시험이 보는 부품이다.
    ui::ComboButton* Combo() const noexcept;
    ui::TextLabel* Label() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;
    void Pick(BoneTranslationRetarget mode) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::ComboButton> combo_;
    SharedPtr<ui::TextLabel> label_;
    Shown shown_{};
};

} // namespace rocks::editor
