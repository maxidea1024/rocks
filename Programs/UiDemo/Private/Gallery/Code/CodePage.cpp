#include "CodePage.h"

#include <UiWindowHost/Text/FontTextShaper.h>

#include <Localization/Loc.h>

#include <ToolElements/Code/CFamilyTokenizer.h>
#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui::gallery {

namespace {

constexpr Vec2 CodeSampleSize{760, 250};
constexpr Vec2 DiagnosticSampleSize{760, 150};

constexpr StringView CodeSampleKeywords[] = {"break",  "cbuffer", "const",  "else",   "for",
                                             "if",     "in",      "inout",  "out",    "register",
                                             "return", "static",  "struct", "switch", "while"};
constexpr StringView CodeSampleTypes[] = {"Texture2D", "SamplerState", "bool",   "float",
                                          "float2",    "float3",       "float4", "float4x4",
                                          "int",       "uint",         "void"};

constexpr StringView ShaderSample = R"(// Lambert lighting with a tinted texture.
#include "Common.hlsl"

Texture2D BaseColor : register(t0);
SamplerState Linear : register(s0);

cbuffer Light : register(b0) {
    float3 lightDirection;
    float intensity;
};

/* Runs once per pixel. */
float4 MainPS(float2 uv : TEXCOORD0, float3 normal : NORMAL) : SV_Target {
    const float4 color = BaseColor.Sample(Linear, uv);
    float lit = saturate(dot(normalize(normal), -lightDirection));
    if (color.a < 0.5f) {
        discard;
    }

    return float4(color.rgb * lit * intensity, color.a);
}
)";

constexpr StringView BrokenSample = R"(float4 MainPS(float2 uv : TEXCOORD0) : SV_Target {
    float unused = 1.0f;
    float4 color = BaseColour.Sample(Linear, uv);
    color.rgb = pow(color.rgb, 2.2f)
    return color;
}
)";

Result<SharedPtr<CodeEditor>> MakeEditor(Allocator& allocator, const SharedPtr<TextShaper>& shaper,
                                         const SharedPtr<const CodeTokenizer>& tokenizer,
                                         StringView text, bool readOnly = false) noexcept {
    auto editor = SharedPtr<CodeEditor>::TryMake(allocator, allocator, shaper, Platform{});
    if (!editor) {
        return editor;
    }

    auto ready = editor.Value()->Initialize({.tokenizer = tokenizer, .readOnly = readOnly});
    if (ready) {
        ready = editor.Value()->View().SetText(text);
    }

    return ready ? Move(editor) : Result<SharedPtr<CodeEditor>>::Failure(ready.Error());
}

Result<void> MarkBroken(CodeView& view) noexcept {
    const CodeDiagnostic found[CodePage::DiagnosticCount] = {
        {.range = {{1, 10}, {1, 16}},
         .severity = CodeDiagnosticSeverity::Info,
         .message = Invariant("'unused' is never read")},
        {.range = {{2, 19}, {2, 29}}, .message = Invariant("undeclared identifier 'BaseColour'")},
        {.range = {{3, 0}, {3, 0}},
         .severity = CodeDiagnosticSeverity::Warning,
         .message = Invariant("pow(f, e) will not work for negative f")}};
    return view.SetDiagnostics(found);
}

ColorRef Gray(uint8 value) noexcept {
    return ColorRef::Specified(LinearColor::FromSRGB({value, value, value, 255}));
}

// 밝은 테마를 쓰는 앱이 등록할 스타일이다. 테마 색을 따르던 칸도 밝은 바탕에 맞춘다.
CodeEditorStyle LightStyle() noexcept {
    CodeEditorStyle style = DefaultCodeEditorStyle();
    style.background = Gray(250);
    style.currentLine = Gray(0);
    style.selection = ColorRef::Specified(LinearColor::FromSRGB({173, 214, 255, 255}));
    style.inactiveSelection = Gray(215);
    style.caret = Gray(0);
    style.composition = Gray(0);
    style.lineNumber = Gray(130);
    style.currentLineNumber = Gray(20);
    style.syntax = LightCodeSyntaxColors();
    return style;
}

Result<void> AppendNumber(String& out, usize value) noexcept {
    char digits[20] = {};
    usize at = sizeof(digits);
    do {
        digits[--at] = static_cast<char>('0' + value % 10);
        value /= 10;
    } while (value > 0);

    return out.TryAppend(StringView(digits + at, sizeof(digits) - at));
}

Result<void> FillLarge(String& out) noexcept {
    constexpr usize BytesPerLine = 48;
    auto added = out.TryReserve(CodePage::LargeLineCount * BytesPerLine);
    for (usize i = 0; added && i < CodePage::LargeLineCount; ++i) {
        added = out.TryAppend(i == 0 ? "float Value" : "\nfloat Value");
        if (added) {
            added = AppendNumber(out, i);
        }

        if (added) {
            added = out.TryAppend("(float x) { return x * ");
        }

        if (added) {
            added = AppendNumber(out, i);
        }

        if (added) {
            added = out.TryAppend("; }");
        }
    }

    return added;
}

} // namespace

Result<CodePage> BuildCodePage(GalleryContext& context) noexcept {
    Allocator& allocator = context.allocator;
    CodePage page;
    auto grid = UniquePtr<GalleryGrid>::TryMake(allocator, context, 1u);
    auto shaped = SharedPtr<FontTextShaper>::TryMake(allocator, allocator, context.text);
    auto tokens = SharedPtr<CFamilyTokenizer>::TryMake(allocator, allocator);
    if (const ErrorCode error = FirstError(grid, shaped, tokens); error != ErrorCode::None) {
        return Result<CodePage>::Failure(error);
    }

    page.grid = Move(grid.Value());
    const SharedPtr<TextShaper> shaper = shaped.Value();
    const SharedPtr<const CodeTokenizer> tokenizer = tokens.Value();
    BuildStatus build;
    auto ready =
        tokens.Value()->Initialize({.keywords = CodeSampleKeywords, .types = CodeSampleTypes});
    build.Take(ready, "code tokenizer");
    const auto addRow = [&](StringView name, StringView usage, const SharedPtr<CodeEditor>& editor,
                            Vec2 size) noexcept {
        auto sized = Sized(context, editor, size);
        if (build.Take(sized, name)) {
            page.grid->AddRow(name, usage, sized.Value());
        }
    };

    if (build.Ok()) {
        auto editor = MakeEditor(allocator, shaper, tokenizer, ShaderSample);
        if (build.Take(editor, "code editor")) {
            page.editor = editor.Value();
            addRow("Code Editor", "CodeEditor + CFamilyTokenizer (Ctrl+F, Ctrl+H, Ctrl+G)",
                   page.editor, CodeSampleSize);
        }
    }

    if (build.Ok()) {
        auto editor = MakeEditor(allocator, shaper, tokenizer, BrokenSample, true);
        if (build.Take(editor, "code diagnostics")) {
            page.diagnostics = editor.Value();
            auto marked = MarkBroken(page.diagnostics->View());
            build.Take(marked, "code diagnostics");
            addRow("Diagnostics", "CodeView SetDiagnostics, read only", page.diagnostics,
                   DiagnosticSampleSize);
        }
    }

    if (build.Ok()) {
        auto editor = MakeEditor(allocator, shaper, tokenizer, ShaderSample);
        if (build.Take(editor, "light code editor")) {
            page.light = editor.Value();
            auto styled = page.light->SetStyle(LightStyle());
            build.Take(styled, "light code editor");
            addRow("Light Colors", "CodeEditorStyle with LightCodeSyntaxColors()", page.light,
                   DiagnosticSampleSize);
        }
    }

    if (build.Ok()) {
        String text(allocator);
        auto filled = FillLarge(text);
        build.Take(filled, "large document");
        auto editor = MakeEditor(allocator, shaper, tokenizer, text.View());
        if (build.Take(editor, "large document")) {
            page.large = editor.Value();
            addRow("Large Document", "CodeEditor with 100,000 lines", page.large,
                   DiagnosticSampleSize);
        }
    }

    if (!build.Ok()) {
        return Result<CodePage>::Failure(build.Error());
    }

    auto root = page.grid->Finish();
    if (!root) {
        return Result<CodePage>::Failure(root.Error());
    }

    page.root = root.Value();
    return Result<CodePage>::Success(Move(page));
}

} // namespace rocks::ui::gallery
