#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialTextureUsage.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

// 텍스처마다 쓰인 수를 보이는 표다(Docs/Design/MaterialEditor 13.5절 MED75 — UE
// SMaterialExpressionsOverviewPanel). 제목 "Textures" 아래 이름과 수의 두 열이다. UI 스레드
// 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<MaterialTextureList>::TryMake(allocator, allocator, shaper);
//   if (!list || !list.Value()->Initialize()) { ... }
//   list.Value()->SetUses(Move(uses));
class MaterialTextureList final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialTextureList, Element)

public:
    // 줄을 눌렀다(부르는 동안만 유효하다).
    using ClickedHandler = Delegate<void(const MaterialTextureUse&)>;

    MaterialTextureList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MaterialTextureList() noexcept override;

    MaterialTextureList(const MaterialTextureList&) = delete;
    MaterialTextureList& operator=(const MaterialTextureList&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 보일 줄을 바꾼다. 고른 텍스처가 남아 있으면 그대로 고른다.
    void SetUses(Array<MaterialTextureUse>&& uses) noexcept;
    Span<const MaterialTextureUse> Uses() const noexcept;

    void SetOnClicked(ClickedHandler&& handler) noexcept {
        onClicked_ = Move(handler);
    }

    // 부품이다(Initialize 전이면 null).
    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    class Rows;

    // 목록 키의 줄이다(없으면 null).
    const MaterialTextureUse* FindUse(uint64 key) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<Rows> rows_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    ClickedHandler onClicked_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
