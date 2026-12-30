#include <AssetRuntime/AssetManager.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Font/EngineFontAssets.h>
#include <Platform/Fatal.h>
#include <UiCore/Styles/Typeface.h>
#include <UiWorld/EngineFontSettings.generated.h>
#include <UiWorld/EngineFontSettings.h>

// 게임의 기본 글꼴과 용도별 엔진 글꼴의 설정이다(Docs/Design/Font 15.5절).
namespace rocks {

namespace {

constexpr LogCategory LogEngineFonts{"UiWorld.EngineFonts"};

// 지정하지 않은 칸의 기본값이다(UE UnrealEngine.cpp의 GetDefaultTinyFont 등).
constexpr ui::FontStyle EngineFontTiny{.typeface = ui::Typeface::Light, .size = 8.0f};
constexpr ui::FontStyle EngineFontRegular{.typeface = ui::Typeface::Regular, .size = 10.0f};
constexpr ui::FontStyle EngineFontMono{.typeface = ui::Typeface::Mono, .size = 10.0f};

// 경로의 에셋이다. 없으면 Warning을 남기고 빈 id다.
AssetId FindFontAsset(StringView path, const AssetManager& assets) noexcept {
    auto found = assets.FindByPath(path);
    if (!found) {
        Log::Warning(LogEngineFonts,
                     "The font {Path} in the EngineFonts settings was not found ({Error}). The "
                     "default font is used. Add the font to alwaysCook if it is missing only in "
                     "cooked builds",
                     path, ErrorCodeName(found.Error()));
        return AssetId{};
    }

    return found.Value();
}

// entry를 defaults 위에 얹은 지정이다.
ui::FontStyle StyleOf(const EngineFontEntry& entry, const ui::FontStyle& defaults,
                      const AssetManager& assets) noexcept {
    ui::FontStyle style = defaults;
    if (entry.size > 0.0f) {
        style.size = entry.size;
    } else if (entry.size < 0.0f) {
        Log::Warning(LogEngineFonts,
                     "The size {Size} in the EngineFonts settings is negative. The default size is "
                     "used",
                     entry.size);
    }

    if (!entry.typeface.IsEmpty()) {
        if (auto typeface = ui::FindOrAddTypeface(entry.typeface.View()); typeface) {
            style.typeface = typeface.Value();
        } else {
            Log::Warning(LogEngineFonts,
                         "The typeface {Typeface} in the EngineFonts settings cannot be used "
                         "({Error}). The default typeface is used",
                         entry.typeface.View(), ErrorCodeName(typeface.Error()));
        }
    }

    if (!entry.font.IsEmpty()) {
        style.font = ui::UiAssetKey{FindFontAsset(entry.font.View(), assets).value};
    }

    return style;
}

} // namespace

Result<void> RegisterEngineFontSettings(config::ConfigContext& context) noexcept {
    return context.RegisterSettings<EngineFontSettings>();
}

const EngineFontSettings* FindEngineFontSettings(const config::ConfigContext* context) noexcept {
    return context != nullptr ? static_cast<const EngineFontSettings*>(
                                    context->FindSettings(GeneratedType<EngineFontSettings>::Id()))
                              : nullptr;
}

AssetId DefaultGameFont(const EngineFontSettings* settings, const AssetManager& assets) noexcept {
    if (settings == nullptr || settings->defaultFont.IsEmpty()) {
        return EngineFontId;
    }

    const AssetId found = FindFontAsset(settings->defaultFont.View(), assets);
    return found == AssetId{} ? EngineFontId : found;
}

ui::FontStyle EngineFontStyle(const EngineFontSettings* settings, EngineFontKind kind,
                              const AssetManager& assets) noexcept {
    const EngineFontEntry* entry = nullptr;
    ui::FontStyle defaults = EngineFontRegular;
    switch (kind) {
    case EngineFontKind::Tiny:
        entry = settings != nullptr ? &settings->tiny : nullptr;
        defaults = EngineFontTiny;
        break;
    case EngineFontKind::Small:
        entry = settings != nullptr ? &settings->small : nullptr;
        break;
    case EngineFontKind::Medium:
        entry = settings != nullptr ? &settings->medium : nullptr;
        break;
    case EngineFontKind::Large:
        entry = settings != nullptr ? &settings->large : nullptr;
        break;
    case EngineFontKind::Subtitle:
        entry = settings != nullptr ? &settings->subtitle : nullptr;
        break;
    case EngineFontKind::Monospace:
        entry = settings != nullptr ? &settings->monospace : nullptr;
        defaults = EngineFontMono;
        break;
    default:
        platform::Fatal("Unknown engine font kind");
    }

    return entry != nullptr ? StyleOf(*entry, defaults, assets) : defaults;
}

Result<ui::FontStyle> AdditionalFontStyle(const EngineFontSettings* settings, usize index,
                                          const AssetManager& assets) noexcept {
    if (settings == nullptr || index >= settings->additional.Size()) {
        return Result<ui::FontStyle>::Failure(ErrorCode::NotFound);
    }

    return Result<ui::FontStyle>::Success(
        StyleOf(settings->additional[index], EngineFontRegular, assets));
}

} // namespace rocks
