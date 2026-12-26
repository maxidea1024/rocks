#pragma once

#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class InlineEditableText;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// Skeleton 트리의 "Blend Profile" 열의 머리글이다(Docs/Design/MeshEditor 17.9절 MX9e3 — UE
// SSkeletonTree BlendProfileHeader): 고른 프로필의 이름이나 "NoBlend"를 보이고, 이름을 그 자리에서
// 고친다. 고른 것이 없을 때 이름 칸을 열면 새 이름을 빈 칸에서 친다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto header = SharedPtr<SkeletonBlendHeader>::TryMake(allocator, allocator);
//   ROCKS_RETURN_IF_ERROR(header.Value()->Initialize({.shaper = shaper, .onVerify = ...,
//                                                     .onCommitted = ...}));
//   ROCKS_RETURN_IF_ERROR(header.Value()->Show("FastArm", true));
class SkeletonBlendHeader final : public ui::Element {
    ROCKS_UI_ELEMENT(SkeletonBlendHeader, ui::Element)

public:
    struct Args {
        SharedPtr<ui::TextShaper> shaper{};
        ui::Platform platform{};
        // 이름으로 쓸 수 있는 글인지다. 아니면 까닭을 준다.
        Delegate<bool(StringView, Text&)> onVerify{};
        // 보인 이름과 다른 글로 확정했다. 취소와 바꾸지 않은 확정은 알리지 않는다.
        Delegate<void(StringView)> onCommitted{};
    };

    explicit SkeletonBlendHeader(Allocator& allocator) noexcept;
    ~SkeletonBlendHeader() noexcept override;

    // 오류: 두 번 AlreadyExists, 재료가 모자람 InvalidArgument, 할당·셰이핑의 오류.
    Result<void> Initialize(Args&& args) noexcept;
    // name을 보인다. 비면 "NoBlend"다. 고치던 글은 버린다. 오류: Initialize 전 NotReady, 글자의
    // 오류.
    Result<void> Show(StringView name, bool editable) noexcept;
    // 고치던 글을 버린다. 알리지 않는다.
    void Cancel() noexcept;
    bool IsEditing() const noexcept;

    // 이름 칸이다. EnterEditingMode로 연다(Initialize 전이면 null).
    ui::InlineEditableText* Editor() const noexcept;
    // "NoBlend"다. 이름을 보이거나 고치는 동안에는 접혀 있다.
    ui::TextLabel* EmptyLabel() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // editing이거나 이름이 있으면 이름 칸을, 아니면 "NoBlend"를 보인다.
    void SyncParts(bool editing) noexcept;

    Allocator& allocator_;
    Args args_{};
    SharedPtr<ui::TextLabel> empty_;
    SharedPtr<ui::InlineEditableText> editor_;
};

} // namespace rocks::editor
