#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Localization/Loc.h>
#include <RenderData/ViewDesc.h>

// viewport가 장면 대신 보이는 렌더러의 시각화다(Docs/Design/Polyte 6.5.4절 — UE View Modes 메뉴의
// Nanite Visualization·Lumen 하위 메뉴).
namespace rocks::editor {

// 시각화를 그리는 렌더러의 기능이다.
enum class EditorViewportVisualizationKind : uint8 {
    None = 0,
    DistanceField = 1,
    Radia = 2,
    Polyte = 3,
    Layered = 4,
    RayScene = 5,
    VirtualShadow = 6
};

// 보일 시각화 하나다. value는 kind가 가리키는 enum(render::DistanceFieldVisualization ·
// render::RadiaVisualization · render::PolyteVisualization · render::LayeredVisualization ·
// render::RaySceneVisualization · render::VirtualShadowVisualization)의 값이고, 없으면 둘 다 0이다.
struct EditorViewportVisualization {
    EditorViewportVisualizationKind kind = EditorViewportVisualizationKind::None;
    uint8 value = 0;

    static constexpr EditorViewportVisualization
    Of(render::DistanceFieldVisualization mode) noexcept {
        return Make(EditorViewportVisualizationKind::DistanceField, static_cast<uint8>(mode));
    }

    static constexpr EditorViewportVisualization Of(render::RadiaVisualization mode) noexcept {
        return Make(EditorViewportVisualizationKind::Radia, static_cast<uint8>(mode));
    }

    static constexpr EditorViewportVisualization Of(render::PolyteVisualization mode) noexcept {
        return Make(EditorViewportVisualizationKind::Polyte, static_cast<uint8>(mode));
    }

    static constexpr EditorViewportVisualization Of(render::LayeredVisualization mode) noexcept {
        return Make(EditorViewportVisualizationKind::Layered, static_cast<uint8>(mode));
    }

    static constexpr EditorViewportVisualization Of(render::RaySceneVisualization mode) noexcept {
        return Make(EditorViewportVisualizationKind::RayScene, static_cast<uint8>(mode));
    }

    static constexpr EditorViewportVisualization
    Of(render::VirtualShadowVisualization mode) noexcept {
        return Make(EditorViewportVisualizationKind::VirtualShadow, static_cast<uint8>(mode));
    }

    constexpr bool IsNone() const noexcept {
        return kind == EditorViewportVisualizationKind::None;
    }

    // 포인터 아래 픽셀을 보이는 시각화인가다. 포인터가 움직이면 다시 그려야 한다.
    constexpr bool FollowsPointer() const noexcept {
        return *this == Of(render::LayeredVisualization::Properties);
    }

    friend constexpr bool operator==(const EditorViewportVisualization&,
                                     const EditorViewportVisualization&) noexcept = default;

private:
    static constexpr EditorViewportVisualization Make(EditorViewportVisualizationKind kind,
                                                      uint8 value) noexcept {
        return value == 0 ? EditorViewportVisualization{}
                          : EditorViewportVisualization{kind, value};
    }
};

// 메뉴의 항목 하나다. name은 툴바 콤보 글이기도 하다.
struct EditorViewportVisualizationItem {
    EditorViewportVisualization visualization;
    TextLiteral name;
    TextLiteral description;
};

// 기능 하나의 하위 메뉴다.
struct EditorViewportVisualizationMenu {
    EditorViewportVisualizationKind kind = EditorViewportVisualizationKind::None;
    TextLiteral label;
    TextLiteral description;
    // 보이는 차례다.
    Span<const EditorViewportVisualizationItem> items;
};

// 하위 메뉴 전부다(메뉴 순서).
ROCKS_EDITORVIEWPORT_API Span<const EditorViewportVisualizationMenu>
EditorViewportVisualizationMenus() noexcept;

// visualization의 항목이다. 없음이거나 모르는 값이면 null이다.
ROCKS_EDITORVIEWPORT_API const EditorViewportVisualizationItem*
FindEditorViewportVisualization(const EditorViewportVisualization& visualization) noexcept;

// 시각화 칸들을 채운다. 고르지 않은 기능의 칸은 None이 된다.
//
//   ApplyEditorViewportVisualization(
//       EditorViewportVisualization::Of(render::PolyteVisualization::Clusters), view);
ROCKS_EDITORVIEWPORT_API void
ApplyEditorViewportVisualization(const EditorViewportVisualization& visualization,
                                 render::ViewDesc& view) noexcept;

} // namespace rocks::editor
