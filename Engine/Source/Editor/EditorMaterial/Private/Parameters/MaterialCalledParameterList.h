#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledParameters.h"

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

// 부르는 함수 안의 파라미터를 보이는 표다(Docs/Design/MaterialEditor 15.9절). 이름, 기본값, 함수의
// 세 열이고 값은 고칠 수 없다. UI 스레드 전용이다.
//
// 사용 예:
//   auto list = SharedPtr<MaterialCalledParameterList>::TryMake(allocator, allocator, shaper);
//   if (!list || !list.Value()->Initialize()) { ... }
//   list.Value()->SetOnOpened(...);
//   list.Value()->SetParameters(Move(parameters));
class MaterialCalledParameterList final : public ui::Element {
    ROCKS_UI_ELEMENT(MaterialCalledParameterList, Element)

public:
    // 줄을 두 번 눌렀다(부르는 동안만 유효하다).
    using OpenedHandler = Delegate<void(const MaterialCalledParameter&)>;

    MaterialCalledParameterList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~MaterialCalledParameterList() noexcept override;

    MaterialCalledParameterList(const MaterialCalledParameterList&) = delete;
    MaterialCalledParameterList& operator=(const MaterialCalledParameterList&) = delete;

    // 부품을 만든다. 다른 함수보다 먼저 부른다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당 실패.
    Result<void> Initialize() noexcept;

    // 보일 줄을 바꾼다. 선택은 지운다.
    void SetParameters(Array<MaterialCalledParameter>&& parameters) noexcept;
    Span<const MaterialCalledParameter> Parameters() const noexcept;

    void SetOnOpened(OpenedHandler&& handler) noexcept {
        onOpened_ = Move(handler);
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

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<Rows> rows_;
    SharedPtr<ui::TextLabel> title_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<ui::ListView> list_;
    OpenedHandler onOpened_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
