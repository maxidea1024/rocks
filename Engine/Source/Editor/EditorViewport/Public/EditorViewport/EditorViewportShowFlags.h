#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Localization/Loc.h>
#include <RenderData/ViewDesc.h>

namespace rocks::editor {

// viewport가 끌 수 있는 렌더러의 효과다(Docs/Design/RocksStrata 37.20절 — UE show flag의
// SFG_PostProcess).
enum class EditorViewportShowFlag : uint8 {
    ColorGrading = 0,
    DepthOfField = 1,
    EyeAdaptation = 2,
    Grain = 3,
    LensDistortion = 4,
    LensFlares = 5,
    MotionBlur = 6,
    SceneColorFringe = 7,
    Vignette = 8
};

inline constexpr usize EditorViewportShowFlagCount = 9;

// viewport 하나의 표시 항목이다. 기본은 모두 켬이다.
//
// 사용 예:
//   EditorViewportShowFlags flags = view.ShowFlags();
//   flags.Set(EditorViewportShowFlag::Vignette, false);
//   view.SetShowFlags(flags);
class EditorViewportShowFlags {
public:
    // 편집 view의 기본이다. motion blur만 끈다(UE 에디터 viewport의 show flag 초깃값).
    static constexpr EditorViewportShowFlags EditorDefaults() noexcept {
        EditorViewportShowFlags flags;
        flags.Set(EditorViewportShowFlag::MotionBlur, false);
        return flags;
    }

    constexpr bool IsShown(EditorViewportShowFlag flag) const noexcept {
        return (hidden_ & BitOf(flag)) == 0;
    }

    constexpr void Set(EditorViewportShowFlag flag, bool shown) noexcept {
        hidden_ = shown ? (hidden_ & ~BitOf(flag)) : (hidden_ | BitOf(flag));
    }

    friend constexpr bool operator==(const EditorViewportShowFlags&,
                                     const EditorViewportShowFlags&) noexcept = default;

private:
    static constexpr uint32 BitOf(EditorViewportShowFlag flag) noexcept {
        return 1u << static_cast<uint32>(flag);
    }

    uint32 hidden_ = 0;
};

// Show 메뉴의 항목 하나다.
struct EditorViewportShowFlagItem {
    EditorViewportShowFlag flag = EditorViewportShowFlag::ColorGrading;
    TextLiteral name;
};

// Show > Post Processing의 항목 전부다(이름 순서).
ROCKS_EDITORVIEWPORT_API Span<const EditorViewportShowFlagItem>
EditorViewportPostProcessShowFlags() noexcept;

// 끈 효과를 view에서 끈다. 켠 효과는 view에 있던 값을 그대로 둔다.
ROCKS_EDITORVIEWPORT_API void ApplyEditorViewportShowFlags(const EditorViewportShowFlags& flags,
                                                           render::ViewDesc& view) noexcept;

} // namespace rocks::editor
