#include "FoliageToolPreferences.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Foliage/FoliageAllocator.h>
#include <Foliage/FoliageSettings.generated.h>
#include <Foliage/FoliageSettings.h>
#include <FoliageEditor/FoliageEditorUserSettings.generated.h>
#include <FoliageEditor/FoliageEditorUserSettings.h>
#include <Platform/File.h>

namespace rocks {

namespace {

// FoliageEditorUserSettings의 branch, 절, 필드 이름이다.
constexpr StringView FoliagePreferencesBranch = "Editor";
constexpr StringView FoliagePreferencesSection = "FoliageEditor";
// 사용자 층 입력의 출처 이름이다(진단에 보인다).
constexpr StringView FoliagePreferencesSource = "<Foliage Tools>";
// 입력 글의 처음 칸이다.
constexpr usize FoliagePreferencesTextBytes = 512;

Result<void> FoliagePreferencesFailed(StringView what, ErrorCode error) noexcept {
    Log::Error(LogFoliageEditor, "The foliage tool settings could not be {What}: {Error}", what,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// `{"FoliageEditor":{"brushSize":250,...}}`을 쓴다.
Result<void> WriteFoliagePreferences(StringBuilderBase& out, const FoliageToolValues& values,
                                     const FoliagePaletteLook& look,
                                     Span<const AssetId> turnedOff) noexcept {
    JsonWriter writer(out);
    Result<void> written = writer.BeginObject();
    const auto next = [&written](Result<void>&& result) noexcept {
        if (written && !result) {
            written = Move(result);
        }
    };
    const auto number = [&](StringView name, float value) noexcept {
        next(writer.Key(name));
        next(writer.Float(value));
    };
    const auto flag = [&](StringView name, bool value) noexcept {
        next(writer.Key(name));
        next(writer.Bool(value));
    };
    next(writer.Key(FoliagePreferencesSection));
    next(writer.BeginObject());
    number("brushSize", values.brushSize);
    number("paintDensity", values.paintDensity);
    number("eraseDensity", values.eraseDensity);
    flag("filterFoliage", values.filter.foliage);
    flag("filterTerrain", values.filter.terrain);
    flag("filterStaticMeshes", values.filter.staticMeshes);
    flag("filterTranslucent", values.filter.translucent);
    flag("paletteShowsList", look.showsList);
    number("paletteThumbnailScale", look.thumbnailScale);
    flag("paletteShowsToolTips", look.showsToolTips);
    flag("paletteShowsDetails", look.showsDetails);
    number("paletteDetailsShare", look.detailsShare);
    next(writer.Key("turnedOffTypes"));
    next(writer.BeginArray());
    for (const AssetId& type : turnedOff) {
        auto id = TryFormat(FoliageAllocator(), "{}", type);
        next(id ? writer.String(id.Value().View()) : Result<void>::Failure(id.Error()));
    }

    next(writer.EndArray());
    next(writer.EndObject());
    next(writer.EndObject());
    next(writer.Finish());
    return written;
}

bool IsSameList(Span<const AssetId> a, Span<const AssetId> b) noexcept {
    for (usize index = 0; index < a.Size() && index < b.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return a.Size() == b.Size();
}

} // namespace

FoliageToolPreferences::FoliageToolPreferences(config::ConfigContext* config,
                                               platform::FileSystem& files) noexcept
    : config_(config), files_(files) {
}

const FoliageEditorUserSettings* FoliageToolPreferences::UserSettings() const noexcept {
    return config_ == nullptr ? nullptr
                              : static_cast<const FoliageEditorUserSettings*>(config_->FindSettings(
                                    GeneratedType<FoliageEditorUserSettings>::Id()));
}

FoliageToolValues FoliageToolPreferences::Load() noexcept {
    loaded_ = FoliageToolValues{};
    if (const FoliageEditorUserSettings* user = UserSettings()) {
        loaded_.brushSize = user->brushSize;
        loaded_.paintDensity = user->paintDensity;
        loaded_.eraseDensity = user->eraseDensity;
        loaded_.filter = {.foliage = user->filterFoliage,
                          .terrain = user->filterTerrain,
                          .staticMeshes = user->filterStaticMeshes,
                          .translucent = user->filterTranslucent};
        loaded_ = loaded_.Clamped();
    }

    return loaded_;
}

FoliagePaletteLook FoliageToolPreferences::Look() const noexcept {
    const FoliageEditorUserSettings* const user = UserSettings();
    return user == nullptr ? FoliagePaletteLook{}
                           : FoliagePaletteLook{.showsList = user->paletteShowsList,
                                                .thumbnailScale = user->paletteThumbnailScale,
                                                .showsToolTips = user->paletteShowsToolTips,
                                                .showsDetails = user->paletteShowsDetails,
                                                .detailsShare = user->paletteDetailsShare}
                                 .Clamped();
}

Result<void> FoliageToolPreferences::AppendTurnedOff(Array<AssetId>& out) const noexcept {
    const FoliageEditorUserSettings* const user = UserSettings();
    if (user == nullptr) {
        return Result<void>::Success();
    }

    for (const String& text : user->turnedOffTypes) {
        if (const auto type = AssetId::TryParse(text.View()); type) {
            if (auto added = out.TryPushBack(type.Value()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> FoliageToolPreferences::Save(const FoliageToolValues& values,
                                          const FoliagePaletteLook& look,
                                          Span<const AssetId> turnedOff) noexcept {
    // 저장하지 않는 값은 견주지 않는다.
    FoliageToolValues stored = values.Clamped();
    stored.placesOne = loaded_.placesOne;
    stored.cyclesTypes = loaded_.cyclesTypes;
    if (config_ == nullptr) {
        return Result<void>::Success();
    }

    Array<AssetId> savedOff(FoliageAllocator());
    if (auto read = AppendTurnedOff(savedOff); !read) {
        return FoliagePreferencesFailed("compared", read.Error());
    }

    if (stored == loaded_ && look == Look() && IsSameList(savedOff.View(), turnedOff)) {
        return Result<void>::Success();
    }

    StringBuilder<FoliagePreferencesTextBytes> text(FoliageAllocator());
    if (auto written = WriteFoliagePreferences(text, stored, look, turnedOff); !written) {
        return FoliagePreferencesFailed("written", written.Error());
    }

    // 전용 태그로 앞 입력을 바꾼다. 모드를 끌 때마다 입력이 쌓이지 않는다.
    if (auto added = config_->ReplaceLayerText(config::ConfigLayer::User, FoliageToolPreferencesTag,
                                               FoliagePreferencesBranch, FoliagePreferencesSource,
                                               text.View());
        !added) {
        return FoliagePreferencesFailed("written", added.Error());
    }

    if (auto synced = config_->Sync(); !synced) {
        return FoliagePreferencesFailed("applied", synced.Error());
    }

    loaded_ = stored;
    if (auto saved = config::SaveUserConfig(*config_, files_); !saved) {
        if (saved.Error() != ErrorCode::Unsupported) {
            return FoliagePreferencesFailed("saved", saved.Error());
        }

        if (!isUnsavedNoted_) {
            Log::Info(LogFoliageEditor, "There is no user settings folder; the foliage tool "
                                        "settings are kept until Rocks Strata exits");
            isUnsavedNoted_ = true;
        }
    }

    return Result<void>::Success();
}

FoliageEditorControlType FoliageToolPreferences::ControlType() const noexcept {
    const FoliageEditorUserSettings* user = UserSettings();
    return user == nullptr ? FoliageEditorControlType::IgnoreCtrl : user->foliageEditorControlType;
}

float FoliageToolPreferences::BrushOpacity() const noexcept {
    const FoliageEditorUserSettings defaults(FoliageAllocator());
    const FoliageEditorUserSettings* user = UserSettings();
    const float opacity = user == nullptr ? defaults.brushOpacity : user->brushOpacity;
    return math::IsFinite(opacity) ? math::Clamp(opacity, 0.0f, 1.0f) : defaults.brushOpacity;
}

int32 FoliageToolPreferences::GridSize() const noexcept {
    const auto* project = config_ == nullptr
                              ? nullptr
                              : static_cast<const FoliageSettings*>(
                                    config_->FindSettings(GeneratedType<FoliageSettings>::Id()));
    return project == nullptr ? FoliageSettings::DefaultGridSize : project->gridSize;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
