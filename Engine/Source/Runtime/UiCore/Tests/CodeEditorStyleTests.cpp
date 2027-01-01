#include <Base/InitializerList.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiCore/ColorRef.h>
#include <UiCore/Styles/CoreStyles.h>

// 밝은 바탕의 구문 색 시험이다(Docs/Design/UiToolkit 53.13.7절).

namespace rocks::ui {

namespace code_editor_style_tests_file {

// WCAG 명암비다. 밝은 쪽이 바탕이다.
float Contrast(LinearColor light, LinearColor dark) noexcept {
    return (light.Luminance() + 0.05f) / (dark.Luminance() + 0.05f);
}

TEST(UiCore_LightCodeSyntaxColorsAreReadable) {
    const LinearColor paper = LinearColor::FromSRGB({240, 240, 240, 255});
    const CodeSyntaxColors& light = LightCodeSyntaxColors();
    for (const ColorRef* color :
         {&light.text, &light.operators, &light.keyword, &light.type, &light.property,
          &light.string, &light.number, &light.comment, &light.preprocessor, &light.error}) {
        CHECK(Contrast(paper, color->Resolve({}, {})) >= 4.5f);
    }

    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.syntax = light;
    CHECK(IsValidCodeEditorStyle(style));
    style.diagnosticError =
        ColorRef::Specified({platform::PlatformMath::QuietNaN<float>(), 0, 0, 1});
    CHECK(!IsValidCodeEditorStyle(style));
}

} // namespace code_editor_style_tests_file

} // namespace rocks::ui
