// 지형 도구 값의 사용자 설정(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainToolPreferences.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextJson.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSettings.generated.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/World/TerrainSculptValues.generated.h>

namespace rocks {

namespace {

// TerrainEditorUserSettings의 branch·절·필드 이름이다.
constexpr StringView ToolPreferencesBranch = "Editor";
constexpr StringView ToolPreferencesSection = "TerrainEditor";
constexpr StringView ToolPreferencesMaterial = "material";
constexpr StringView ToolPreferencesBrush = "brushComponentSize";
constexpr StringView ToolPreferencesSculpt = "sculpt";
constexpr StringView ToolPreferencesWithoutMoving = "applyWithoutMovingSculpt";
// 사용자 층 입력의 출처 이름이다(진단에 보인다).
constexpr StringView ToolPreferencesSource = "<Terrain Tools>";
// 입력 글의 처음 칸이다. 경로 상한(256 byte)과 Sculpt 값의 필드 스무 개가 들어간다.
constexpr usize ToolPreferencesTextBytes = 1024;
// 설정 문맥이 없을 때(시험)의 BrushSizeUiMax다. TerrainSettings::brushSizeUiMax의 기본값이다.
constexpr float ToolPreferencesBrushSizeUiMax = 8192.0f;

Result<void> ToolPreferencesFailed(StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor, "The terrain tool settings could not be {What}: {Error}", what,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

} // namespace

TerrainToolPreferences::TerrainToolPreferences(config::ConfigContext* config,
                                               platform::FileSystem& files, const AssetIndex* index,
                                               ObjectRegistry& objects) noexcept
    : config_(config), files_(files), index_(index), objects_(objects) {
}

// `{"TerrainEditor":{"material":"/Game/...","brushComponentSize":1,"sculpt":{...},...}}`을 쓴다.
Result<void> TerrainToolPreferences::Write(StringBuilderBase& out, StringView material,
                                           const Values& values) const noexcept {
    const ObjectAccessContext access = objects_.OwnerAccess();
    auto type = objects_.AcquireRegisteredType(access, GeneratedType<TerrainSculptValues>::Id());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    // 내보내기는 읽기만 하지만 대상은 고칠 수 있는 값을 받는다.
    TerrainSculptValues sculpt = values.sculpt;
    JsonWriter writer(out);
    Result<void> written = writer.BeginObject();
    const auto next = [&written](Result<void>&& result) noexcept {
        if (written && !result) {
            written = Move(result);
        }
    };
    next(writer.Key(ToolPreferencesSection));
    next(writer.BeginObject());
    next(writer.Key(ToolPreferencesMaterial));
    next(writer.String(material));
    next(writer.Key(ToolPreferencesBrush));
    next(writer.Int64(values.brushComponentSize));
    next(writer.Key(ToolPreferencesSculpt));
    next(reflection_text::ExportJson(reflection_text::AssignmentTarget::Value(objects_, access,
                                                                              type.Value(), &sculpt,
                                                                              TerrainAllocator()),
                                     writer, reflection_text::TextCodecOptions{}));
    next(writer.Key(ToolPreferencesWithoutMoving));
    next(writer.Bool(values.applyWithoutMovingSculpt));
    next(writer.EndObject());
    next(writer.EndObject());
    next(writer.Finish());
    return written;
}

TerrainToolPreferences::Values TerrainToolPreferences::Load() noexcept {
    loaded_ = Values{};
    if (config_ == nullptr) {
        return loaded_;
    }

    StringView path;
    if (const auto* user = static_cast<const TerrainEditorUserSettings*>(
            config_->FindSettings(GeneratedType<TerrainEditorUserSettings>::Id()))) {
        path = user->material.View();
        loaded_.brushComponentSize =
            math::Clamp(user->brushComponentSize, TerrainToolSettings::MinBrushComponentSize,
                        TerrainToolSettings::MaxBrushComponentSize);
        loaded_.applyWithoutMovingSculpt = user->applyWithoutMovingSculpt;
        loaded_.sculpt = user->sculpt.Clamped();
        if (!loaded_.sculpt.IsValid()) {
            Log::Warning(LogTerrainEditor, "The saved terrain sculpt settings have a value that is "
                                           "not a number; the defaults are used");
            loaded_.sculpt = TerrainSculptValues{};
        }
    }

    const TerrainSettings* project = ProjectSettings();
    if (path.IsEmpty() && project != nullptr) {
        path = project->defaultTerrainMaterial.View();
    }

    loaded_.material = FindMaterial(path);
    return loaded_;
}

Result<void> TerrainToolPreferences::Save(const Values& values) noexcept {
    if (config_ == nullptr || values == loaded_) {
        return Result<void>::Success();
    }

    StringView material;
    if (!values.material.IsNull() && index_ != nullptr) {
        auto entry = index_->FindById(values.material);
        if (!entry) {
            return ToolPreferencesFailed("saved", entry.Error());
        }

        material = entry.Value()->path.View();
    }

    StringBuilder<ToolPreferencesTextBytes> text(TerrainAllocator());
    if (auto written = Write(text, material, values); !written) {
        return ToolPreferencesFailed("written", written.Error());
    }

    // 전용 태그로 앞 입력을 바꾼다. 모드를 끝낼 때마다 입력이 쌓이지 않는다.
    if (auto added =
            config_->ReplaceLayerText(config::ConfigLayer::User, TerrainToolPreferencesTag,
                                      ToolPreferencesBranch, ToolPreferencesSource, text.View());
        !added) {
        return ToolPreferencesFailed("written", added.Error());
    }

    if (auto synced = config_->Sync(); !synced) {
        return ToolPreferencesFailed("applied", synced.Error());
    }

    loaded_ = values;
    if (auto saved = config::SaveUserConfig(*config_, files_); !saved) {
        if (saved.Error() != ErrorCode::Unsupported) {
            return ToolPreferencesFailed("saved", saved.Error());
        }

        if (!unsavedNoted_) {
            Log::Info(LogTerrainEditor, "There is no user settings folder; the terrain tool "
                                        "settings are kept until Rocks Strata exits");
            unsavedNoted_ = true;
        }
    }

    return Result<void>::Success();
}

TerrainEditorControlType TerrainToolPreferences::ControlType() const noexcept {
    const auto* user = config_ == nullptr
                           ? nullptr
                           : static_cast<const TerrainEditorUserSettings*>(config_->FindSettings(
                                 GeneratedType<TerrainEditorUserSettings>::Id()));
    return user == nullptr ? TerrainEditorControlType::IgnoreCtrl : user->terrainEditorControlType;
}

const TerrainSettings* TerrainToolPreferences::ProjectSettings() const noexcept {
    return config_ == nullptr ? nullptr
                              : static_cast<const TerrainSettings*>(
                                    config_->FindSettings(GeneratedType<TerrainSettings>::Id()));
}

float TerrainToolPreferences::BrushSizeUiMax() const noexcept {
    const TerrainSettings* project = ProjectSettings();
    return project == nullptr ? ToolPreferencesBrushSizeUiMax : project->brushSizeUiMax;
}

float TerrainToolPreferences::BrushSizeClampMax() const noexcept {
    const TerrainSettings* project = ProjectSettings();
    return project == nullptr
               ? TerrainSculptValues::MaxBrushRadius
               : math::Clamp(project->brushSizeClampMax, TerrainSculptValues::MinBrushRadius,
                             TerrainSculptValues::MaxBrushRadius);
}

AssetId TerrainToolPreferences::FindMaterial(StringView path) const noexcept {
    if (path.IsEmpty() || index_ == nullptr) {
        return AssetId{};
    }

    auto parsed = ParseLogicalPath(TerrainAllocator(), path);
    if (parsed) {
        if (auto entry = index_->FindByPath(parsed.Value())) {
            return entry.Value()->id;
        }
    }

    Log::Warning(LogTerrainEditor, "The terrain material {Path} in the settings was not found",
                 path);
    return AssetId{};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
