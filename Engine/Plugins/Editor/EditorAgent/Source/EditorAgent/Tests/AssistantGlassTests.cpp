#include "../Private/AssistantStyle.h"
#include "../Private/AssistantTitleBar.h"
#include "AssistantBlockScene.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/ThemeColors.h>
#include <UiFramework/Layout/Frame.h>

// 유리 모양의 시험이다(Docs/Design/EditorAgent 1.12절): 무엇이 뒤로 지나가도 글이 읽히는지, 떠 있는
// 것과 메뉴가 고른 모양을 따르는지.

namespace rocks::editor {

namespace assistant_glass_tests_file {

constexpr float MinContrast = 4.5f;
// 가장 옅은 글은 본문을 바탕에 섞어 그린다(AssistantStyle::Faint).
constexpr float MinDimContrast = 3.0f;
constexpr float DimShare = 0.6f;

float Encode(float linear) noexcept {
    return linear <= 0.0031308f ? linear * 12.92f
                                : 1.055f * platform::PlatformMath::Pow(linear, 1 / 2.4f) - 0.055f;
}

float Decode(float encoded) noexcept {
    return encoded <= 0.04045f ? encoded / 12.92f
                               : platform::PlatformMath::Pow((encoded + 0.055f) / 1.055f, 2.4f);
}

float Luminance(LinearColor linear) noexcept {
    return linear.r * 0.2126f + linear.g * 0.7152f + linear.b * 0.0722f;
}

// 밝은 배경을 누르는 배율이다(ui::GlassHighlightScale과 같은 식).
float HighlightScale(float r, float g, float b, float limit) noexcept {
    const auto square = [](float value) noexcept { return value > 0 ? value * value : 0.0f; };
    const float level = platform::PlatformMath::Sqrt(Luminance({square(r), square(g), square(b)}));
    return platform::PlatformMath::Pow(1 + platform::PlatformMath::Pow(level / limit, 3.0f),
                                       -1.0f / 3.0f);
}

// 유리 셰이더가 에디터 화면(sRGB 값)에서 내는 색이다. 가장자리의 반사는 글이 놓이지 않는 자리라
// 뺀다.
LinearColor SeenThrough(const ui::GlassStyle& glass, LinearColor fill,
                        LinearColor behind) noexcept {
    const float luma =
        Encode(behind.r) * 0.2126f + Encode(behind.g) * 0.7152f + Encode(behind.b) * 0.0722f;
    const auto shownOf = [&](float back) noexcept {
        return (luma + (Encode(back) - luma) * glass.saturation) * glass.brightness;
    };
    const float scale = HighlightScale(shownOf(behind.r), shownOf(behind.g), shownOf(behind.b),
                                       glass.highlightLimit);
    const auto channel = [&](float back, float tint) noexcept {
        const float shown = shownOf(back) * scale;
        const float mixed = shown + (Encode(tint) - shown) * glass.tint.a;
        return Decode(math::Clamp(mixed, 0.0f, 1.0f));
    };
    return {channel(behind.r, fill.r), channel(behind.g, fill.g), channel(behind.b, fill.b), 1};
}

float Contrast(LinearColor text, LinearColor ground) noexcept {
    return (Luminance(text) + 0.05f) / (Luminance(ground) + 0.05f);
}

// 흐린 글이 ground 위에서 보이는 색이다.
LinearColor Dimmed(LinearColor text, LinearColor ground) noexcept {
    const auto channel = [](float over, float under) noexcept {
        return Decode(Encode(under) + (Encode(over) - Encode(under)) * DimShare);
    };
    return {channel(text.r, ground.r), channel(text.g, ground.g), channel(text.b, ground.b), 1};
}

} // namespace assistant_glass_tests_file

using namespace assistant_glass_tests_file;

// 흰 그림이나 밝은 색이 뒤로 지나가도 본문 글과 흐린 글의 대비가 남는다.
TEST(AssistantGlass_KeepsTheTextReadable) {
    const ui::ThemeColors theme;
    const LinearColor text = theme.Get(ui::ThemeSlot::Foreground);
    const LinearColor behinds[] = {{1, 1, 1, 1}, {1, 1, 0, 1}, {0, 1, 0, 1}, {0, 1, 1, 1},
                                   {1, 0, 0, 1}, {0, 0, 1, 1}, {1, 0, 1, 1}, {0, 0, 0, 1}};
    for (const LinearColor& behind : behinds) {
        const LinearColor panel = theme.Get(ui::ThemeSlot::Panel);
        const LinearColor menu = theme.Get(ui::ThemeSlot::Dropdown);
        CHECK(Contrast(text, SeenThrough(AssistantStyle::PanelGlass(), panel, behind)) >=
              MinContrast);
        CHECK(Contrast(text, SeenThrough(AssistantStyle::BarGlass(), panel, behind)) >=
              MinContrast);
        CHECK(Contrast(text, SeenThrough(AssistantStyle::MenuGlass(), menu, behind)) >=
              MinContrast);
        const LinearColor box = SeenThrough(AssistantStyle::PanelGlass(), panel, behind);
        CHECK(Contrast(Dimmed(text, box), box) >= MinDimContrast);
        const LinearColor list = SeenThrough(AssistantStyle::MenuGlass(), menu, behind);
        CHECK(Contrast(Dimmed(text, list), list) >= MinDimContrast);
        // 보조 글은 단색이라 섞지 않고 견준다. 가장 옅은 글보다 잘 읽힌다.
        const LinearColor dim = AssistantStyle::Dim().Resolve(theme, {});
        CHECK(Luminance(dim) < Luminance(text));
        CHECK(Contrast(dim, box) > Contrast(Dimmed(text, box), box));
        CHECK(Contrast(dim, list) > Contrast(Dimmed(text, list), list));
    }
}

// 어두운 뷰포트 위에서도 유리다: 뒤의 밝고 어두운 차이가 판에 남는다. 판을 고르게 칠한 것과
// 구별되지 않으면 유리를 고른 뜻이 없다.
TEST(AssistantGlass_ShowsWhatIsBehindInTheDark) {
    constexpr float MinDifference = 0.06f;
    const LinearColor fill = ui::ThemeColors().Get(ui::ThemeSlot::Panel);
    const auto seen = [&](float encoded) noexcept {
        const float back = Decode(encoded);
        return Encode(SeenThrough(AssistantStyle::PanelGlass(), fill, {back, back, back, 1}).g);
    };
    CHECK(seen(0.22f) - seen(0.06f) >= MinDifference);
    CHECK(seen(0.4f) - seen(0.22f) >= MinDifference / 2);
}

// 메뉴와 떠 있는 상자는 고른 모양이다. 되돌리면 단색이다.
TEST(AssistantGlass_FollowsTheChosenLook) {
    CHECK(IsValidGlassStyle(AssistantStyle::PanelGlass()));
    CHECK(IsValidGlassStyle(AssistantStyle::MenuGlass()));
    CHECK(IsValidGlassStyle(AssistantStyle::BarGlass()));
    CHECK(AssistantStyle::Menu(false, true).glass && !AssistantStyle::Menu(false, false).glass);

    assistant_test::BlockScene scene;
    AssistantParts& parts = scene.parts;
    auto name = parts.Make<ui::InlineEditableText>(parts.Shaper(), parts.GetPlatform());
    auto bar = parts.Make<AssistantTitleBar>();
    auto box = parts.Pad({}, {});
    REQUIRE(parts.IsGood() && name->Initialize({.text = "Title", .fontSize = 8.0f}));
    REQUIRE(bar->Build(parts, {}, name, {}));
    const auto* const ground = ui::ElementCast<ui::Frame>(bar->ChildAt(0));
    REQUIRE(ground != nullptr && ground->GetGlass() == nullptr);

    parts.SetGlass(true);
    parts.ApplyLook(*box, AssistantStyle::PanelGlass());
    bar->ApplyLook(parts);
    REQUIRE(parts.Take() && box->GetGlass() != nullptr && ground->GetGlass() != nullptr);
    CHECK(*box->GetGlass() == AssistantStyle::PanelGlass());
    CHECK(*ground->GetGlass() == AssistantStyle::BarGlass());

    parts.SetGlass(false);
    parts.ApplyLook(*box, AssistantStyle::PanelGlass());
    bar->ApplyLook(parts);
    CHECK(parts.Take() && box->GetGlass() == nullptr && ground->GetGlass() == nullptr);
}

} // namespace rocks::editor
