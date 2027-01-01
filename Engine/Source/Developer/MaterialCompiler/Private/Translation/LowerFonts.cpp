#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <MaterialCompiler/MaterialFontFacts.h>
#include <Object/AssetId.h>

#include "LoweringContext.h"
#include "LoweringTable.h"
#include "ParameterValues.h"
#include "TextureInputs.h"

// 글꼴 노드 lowering이다(Docs/Design/MaterialSystem 6.15절 4항). 글꼴의 페이지 하나를 골라 보통
// 텍스처로 읽는다. 검사 순서는 UE와 같다(UMaterialExpressionFontSample·FontSampleParameter::Compile
// — MaterialExpressions.cpp:11975·12093).
namespace rocks::material::detail {

namespace {

// 글꼴 노드가 고른 값이다.
struct FontSelection {
    Guid font;
    int32 page = 0;
};

// 고른 페이지의 텍스처다. 읽을 페이지가 없으면 까닭을 진단하고 null이다.
Result<Guid> FontPageTexture(LoweringContext& context, const FontSelection& selection) noexcept {
    const MaterialFontFacts* font =
        selection.font == Guid{} ? nullptr : context.FindFont(selection.font);
    const Guid page = font != nullptr ? MaterialFontPage(*font, selection.page) : Guid{};
    if (!(page == Guid{})) {
        return Result<Guid>::Success(page);
    }

    MaterialDiagnosticCode code = MaterialDiagnosticCode::InvalidProperty;
    SystemAllocator scratch;
    StringBuilder<> message(scratch);
    if (selection.font == Guid{}) {
        code = MaterialDiagnosticCode::MissingInput;
        message << "Missing input Font";
    } else if (font == nullptr) {
        message << "Could not resolve referenced font '" << AssetId{selection.font} << "'.";
    } else if (!font->isPrebaked) {
        message << "Font " << AssetId{selection.font}
                << " draws its glyphs on demand, but only prebaked fonts can be sampled";
    } else if (selection.page < 0 || static_cast<usize>(selection.page) >= font->pages.Size()) {
        message << "Font page " << selection.page << " does not exist; the font has "
                << font->pages.Size() << " pages";
    } else {
        message << "Font page " << selection.page << " has no texture; reimport the font";
    }

    if (auto status = message.Status(); !status) {
        return Result<Guid>::Failure(status.Error());
    }

    auto reported = context.Error(code, StringView(), message.View());
    return reported ? Result<Guid>::Success(Guid{}) : Result<Guid>::Failure(reported.Error());
}

Result<void> LowerFont(LoweringContext& context, bool isParameterNode) noexcept {
    FontSelection selection;
    int64 page = 0;
    const Result<bool> reads[] = {context.ReadAssetReference("font", selection.font),
                                  context.ReadInteger("fontTexturePage", 0, page)};
    for (const Result<bool>& read : reads) {
        if (!read || !read.Value()) {
            return read ? Result<void>::Success() : Result<void>::Failure(read.Error());
        }
    }

    selection.page = static_cast<int32>(page);
    bool isParameter = false;
    if (isParameterNode) {
        // 이름이 없으면 FontSample과 같다.
        auto named = HasParameterName(context);
        if (!named) {
            return Result<void>::Failure(named.Error());
        }

        isParameter = named.Value();
    }

    if (isParameter) {
        // 편차: UE 번역기는 글꼴 파라미터를 Texture 종류로 찾아(HLSLMaterialTranslator.cpp:8576)
        // 함수 인스턴스의 글꼴 값이 효과가 없다.
        auto overridden = context.FunctionOverride(MaterialParameterType::Font);
        if (!overridden) {
            return Result<void>::Failure(overridden.Error());
        }

        if (const MaterialFunctionParameterOverride* value = overridden.Value()) {
            selection = FontSelection{value->texture, value->fontPage};
        }
    }

    auto texture = FontPageTexture(context, selection);
    if (!texture || texture.Value() == Guid{}) {
        return texture ? Result<void>::Success() : Result<void>::Failure(texture.Error());
    }

    auto sample = SampleFontPage(context, texture.Value(), isParameter);
    if (!sample || sample.Value() == NoIrValue) {
        return sample ? Result<void>::Success() : Result<void>::Failure(sample.Error());
    }

    return EmitResultOutputs(context, sample.Value());
}

Result<void> LowerFontSample(LoweringContext& context) noexcept {
    return LowerFont(context, false);
}

Result<void> LowerFontSampleParameter(LoweringContext& context) noexcept {
    return LowerFont(context, true);
}

constexpr LoweringEntry FontEntries[] = {
    {"Material.FontSample", &LowerFontSample},
    {"Material.FontSampleParameter", &LowerFontSampleParameter},
};

} // namespace

Span<const LoweringEntry> FontLowerings() noexcept {
    return FontEntries;
}

} // namespace rocks::material::detail
