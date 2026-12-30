#include "ShapeDirectionalRun.h"

#include <Core/Text/Unicode.h>
#include <TextLayout/Utf8.h>

namespace rocks::text::detail {

namespace {

// 1/1000 em 단위(UE LetterSpacing)다.
constexpr float LetterSpacingUnitsPerEm = 1000.0f;

// 공백류(Zs)·탭은 face를 고르지 않고 앞 face를 이어 쓴다(UE SlateTextShaper 26–32행).
bool IsWhitespace(char32_t codePoint) noexcept {
    return codePoint == '\t' || GetGeneralCategory(codePoint) == GeneralCategory::Zs;
}

// face 하나로 shaping할 묶음이다.
struct FaceRun {
    usize start = 0;
    usize length = 0;
    FontFaceId face = {};
    float scalingFactor = 1.0f;
};

} // namespace

Result<void> ShapeDirectionalRun(TextBackend& backend, ResolvedCompositeFont& font, StringView utf8,
                                 usize start, usize end, bool rightToLeft,
                                 Span<const usize> graphemeEnds, const ShapeOptions& options,
                                 StringView language, bool withContext,
                                 Array<ShapedGlyph>& out) noexcept {
    (void)backend;
    Allocator& allocator = out.GetAllocator();
    Array<FaceRun> faceRuns(allocator);
    Array<ShapedGlyph> runGlyphs(allocator);
    // run 안 grapheme을 처음부터 찾는다(시각 순서 run은 start가 오름차순이 아니다).
    usize graphemeIndex = 0;
    bool multiCodePointGrapheme = false;
    usize graphemeStart = start;
    while (graphemeIndex < graphemeEnds.Size() && graphemeEnds[graphemeIndex] <= start) {
        ++graphemeIndex;
    }

    while (graphemeStart < end) {
        usize graphemeEnd = graphemeIndex < graphemeEnds.Size() ? graphemeEnds[graphemeIndex] : end;
        if (graphemeEnd > end) {
            graphemeEnd = end;
        } else {
            ++graphemeIndex;
        }

        char32_t first = 0;
        const usize firstLength = DecodeUtf8(utf8, graphemeStart, first);
        if (firstLength == 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        multiCodePointGrapheme =
            multiCodePointGrapheme || graphemeEnd - graphemeStart > firstLength;
        FontSelection selection;
        if (IsWhitespace(first) && faceRuns.Size() != 0) {
            selection.face = faceRuns[faceRuns.Size() - 1].face;
            selection.scalingFactor = faceRuns[faceRuns.Size() - 1].scalingFactor;
        } else {
            selection = font.Select(first, options.typeface, options.fallback);
            if (selection.face.IsNull()) {
                return Result<void>::Failure(selection.error);
            }
        }

        if (faceRuns.Size() != 0 && faceRuns[faceRuns.Size() - 1].face == selection.face &&
            faceRuns[faceRuns.Size() - 1].scalingFactor == selection.scalingFactor) {
            faceRuns[faceRuns.Size() - 1].length += graphemeEnd - graphemeStart;
        } else if (auto added = faceRuns.TryPushBack({graphemeStart, graphemeEnd - graphemeStart,
                                                      selection.face, selection.scalingFactor});
                   !added) {
            return added;
        }

        graphemeStart = graphemeEnd;
    }

    const bool spacing = options.letterSpacing != 0 && !rightToLeft && !multiCodePointGrapheme;
    const usize glyphStart = out.Size();
    // RTL run은 face 묶음을 시각 순서(뒤에서 앞으로)로 잇는다. 묶음 안 글리프는 backend가 시각
    // 순서로 낸다.
    for (usize step = 0; step < faceRuns.Size(); ++step) {
        const FaceRun& run = faceRuns[rightToLeft ? faceRuns.Size() - 1 - step : step];
        auto face = font.Faces().Open(run.face);
        if (!face) {
            return Result<void>::Failure(face.Error());
        }

        const StringView text(utf8.Data() + run.start, run.length);
        const bool full = options.method == TextShapingMethod::FullShaping ||
                          (options.method == TextShapingMethod::Auto &&
                           (rightToLeft || RequiresFullShaping(text)));
        ShapeRunRequest request;
        request.text = text;
        request.clusterBase = static_cast<uint32>(run.start);
        request.size = options.size * run.scalingFactor;
        request.scale = options.scale;
        request.rightToLeft = rightToLeft;
        request.fullShaping = full;
        request.disableLigatures = options.letterSpacing != 0;
        request.language = language;
        if (withContext) {
            request.context = utf8;
            request.contextOffset = static_cast<uint32>(run.start);
        }

        runGlyphs.Clear();
        if (auto shaped = face.Value()->Shape(request, runGlyphs); !shaped) {
            return shaped;
        }

        for (ShapedGlyph& glyph : runGlyphs) {
            glyph.face = run.face;
        }

        if (auto appended =
                out.TryAppend(Span<const ShapedGlyph>(runGlyphs.Data(), runGlyphs.Size()));
            !appended) {
            return appended;
        }
    }

    const float letterAdvance = static_cast<float>(options.letterSpacing) * options.scale *
                                options.size / LetterSpacingUnitsPerEm;
    const float monoAdvance = options.monospacedWidth * options.size * options.scale;
    for (usize index = glyphStart; index < out.Size(); ++index) {
        if (options.monospaced) {
            out[index].advance = monoAdvance;
        }

        if (spacing) {
            out[index].advance += letterAdvance;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::text::detail
