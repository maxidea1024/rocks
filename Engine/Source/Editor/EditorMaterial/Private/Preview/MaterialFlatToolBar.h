#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <UiCore/VectorImageKey.h>
#include <UiFramework/Text/TextShaper.h>

namespace rocks::ui {

class Element;
class MenuBuilder;
class SpinBox;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class MaterialFlatPreview;

// 보기 메뉴의 아이콘이다.
inline constexpr ui::VectorImageKey MaterialFlatViewIcon =
    ui::VectorImageKey::FromPath("Viewport/Show");

// 평면 화면의 툴바다(Docs/Design/MaterialEditor 12.5c절 — UE SMaterialEditorUIPreviewViewport).
// 왼쪽은 "Preview Size"와 X·Y 숫자 칸, 오른쪽은 배율 글과 보기 메뉴다. 부품은 owner를 약하게
// 잡는다.
//
// 사용 예:
//   (void)toolBar.Build(allocator, shaper, WeakPtr<MaterialFlatPreview>(owner));
//   toolBar.Update(*owner);      // 프레임마다
//
// 스레드: UI 스레드 전용이다.
class MaterialFlatToolBar final {
public:
    Result<void> Build(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper,
                       const WeakPtr<MaterialFlatPreview>& owner) noexcept;

    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    // 숫자 칸과 배율 글을 지금 값으로 맞춘다.
    void Update(const MaterialFlatPreview& owner) noexcept;

    // 시험이 읽는 부품이다.
    const SharedPtr<ui::TextLabel>& ZoomLabel() const noexcept {
        return zoom_;
    }

    SharedPtr<ui::SpinBox> SizeBox(usize axis) const noexcept {
        return sizes_[axis].Lock();
    }

private:
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::Element> root_;
    SharedPtr<ui::TextLabel> zoom_;
    // 툴바에 놓인 X·Y 칸이다. 넘침 메뉴의 칸은 열 때마다 새로 만든다.
    WeakPtr<ui::SpinBox> sizes_[2];
    // 배율 글에 보인 배율이다(0이면 아직 없다).
    double shownZoom_ = 0.0;
};

// 보기 메뉴를 채운다: 100% 배율, 배경, 경계선, 설정. 오른쪽 클릭 메뉴에는 설정이 없다.
Result<void> FillMaterialFlatMenu(ui::MenuBuilder& menu,
                                  const SharedPtr<MaterialFlatPreview>& preview,
                                  bool isContextMenu) noexcept;

} // namespace rocks::editor
