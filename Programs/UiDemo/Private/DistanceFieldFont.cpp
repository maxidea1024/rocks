#include "DistanceFieldFont.h"

#include "DemoLog.h"

#include <Core/Diagnostics/Log.h>
#include <TextLayoutBackend/TextLayoutBackend.h>
#include <UiWindowHost/Text/FontText.h>

namespace rocks::ui {

namespace {

// 도구 글꼴 묶음에서 typeface의 face다(없으면 null).
const text::CompositeTypefaceEntry* FindDistanceFieldFontFace(const text::CompositeFontSpec& spec,
                                                              StringView name) noexcept {
    for (const text::CompositeTypefaceEntry& entry : spec.defaultTypeface) {
        if (entry.name == name) {
            return &entry;
        }
    }

    return nullptr;
}

} // namespace

Result<void> InitializeDistanceFieldFont(Allocator& allocator, FontText& font,
                                         const text::CompositeFontSpec& toolFonts) noexcept {
    const StringView regularName = TypefaceName(Typeface::Regular);
    const text::CompositeTypefaceEntry* regular = FindDistanceFieldFontFace(toolFonts, regularName);
    if (regular == nullptr) {
        Log::Error(LogUiDemo,
                   "The tool font set has no {Typeface} typeface for the distance "
                   "field sample",
                   regularName);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    text::FontFaceDesc msdf = regular->face;
    msdf.distanceField.enabled = true;
    text::FontFaceDesc sdf = msdf;
    sdf.distanceField.overrideModes = true;
    sdf.distanceField.modeOverride.msdf = text::FontRasterMode::Sdf;
    text::FontFaceDesc bitmap = regular->face;
    bitmap.distanceField.enabled = false;
    const text::CompositeTypefaceEntry entries[] = {
        {.name = TypefaceName(DistanceFieldMsdfTypeface), .face = msdf},
        {.name = TypefaceName(DistanceFieldSdfTypeface), .face = sdf},
        {.name = TypefaceName(DistanceFieldBitmapTypeface), .face = bitmap}};

    auto backend = text::CreateTextBackend({.allocator = &allocator});
    if (!backend) {
        return Result<void>::Failure(backend.Error());
    }

    if (auto initialized =
            font.Initialize(Move(backend.Value()),
                            {.defaultTypeface = entries, .lastResort = toolFonts.lastResort});
        !initialized) {
        return initialized;
    }

    if (auto opened = font.OpenAllFaces(); !opened) {
        return opened;
    }

    // 정책은 견본이 정한다(거리장 설정이 켜진 face만 거리장이다).
    text::FontRasterPolicy policy;
    policy.mode = text::FontRasterMode::Msdf;
    font.SetRasterPolicy(policy);
    return Result<void>::Success();
}

} // namespace rocks::ui
