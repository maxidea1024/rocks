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
// 흐린 글은 본문보다 옅게 섞어 그린다(ColorSource::SubduedForeground).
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

// 유리 셰이더가 에디터 화면(sRGB 값)에서 내는 색이다. 가장자리의 반사는 글이 놓이지 않는 자리라
// 뺀다.
LinearColor SeenThrough(const ui::GlassStyle& glass, LinearColor fill,
                        LinearColor behind) noexcept {
    const float luma =
        Encode(behind.r) * 0.2126f + Encode(behind.g) * 0.7152f + Encode(behind.b) * 0.0722f;
    const auto channel = [&](float back, float tint) noexcept {
        const float shown = (luma + (Encode(back) - luma) * glass.saturation) * glass.brightness;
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
    const LinearColor behinds[] = {{1, 1, 1, 1}, {1, 1, 0, 1}, {0, 1, 0, 1},
                                   {0, 1, 1, 1}, {1, 0, 0, 1}, {0, 0, 0, 1}};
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
    }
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
