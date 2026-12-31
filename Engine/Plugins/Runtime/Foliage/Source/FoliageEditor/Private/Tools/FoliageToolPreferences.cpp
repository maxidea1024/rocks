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
Result<void> WriteFoliagePreferences(StringBuilderBase& out,
                                     const FoliageToolValues& values) noexcept {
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
    next(writer.EndObject());
    next(writer.EndObject());
    next(writer.Finish());
    return written;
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

Result<void> FoliageToolPreferences::Save(const FoliageToolValues& values) noexcept {
    // 저장하지 않는 값은 견주지 않는다.
    FoliageToolValues stored = values.Clamped();
    stored.placesOne = loaded_.placesOne;
    stored.cyclesTypes = loaded_.cyclesTypes;
    if (config_ == nullptr || stored == loaded_) {
        return Result<void>::Success();
    }

    StringBuilder<FoliagePreferencesTextBytes> text(FoliageAllocator());
    if (auto written = WriteFoliagePreferences(text, stored); !written) {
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
    const FoliageEditorUserSettings defaults;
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
