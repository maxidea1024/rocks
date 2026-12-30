// 지형 도구 값의 사용자 설정(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainToolPreferences.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Platform/File.h>
#include <ReflectionText/TextAssignments.h>
#include <ReflectionText/TextCodecOptions.h>
#include <ReflectionText/TextJson.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/TerrainSettings.generated.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>
#include <TerrainEditor/Tools/TerrainRegionToolValues.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.generated.h>
#include <TerrainTools/World/TerrainAlphamapType.generated.h>
#include <TerrainTools/World/TerrainImportTransform.generated.h>
#include <TerrainTools/World/TerrainMirrorValues.generated.h>
#include <TerrainTools/World/TerrainPaintRules.h>
#include <TerrainTools/World/TerrainPaintValues.generated.h>
#include <TerrainTools/World/TerrainResizeMode.generated.h>
#include <TerrainTools/World/TerrainSculptValues.generated.h>

namespace rocks {

namespace {

// TerrainEditorUserSettings의 branch·절·필드 이름이다.
constexpr StringView ToolPreferencesBranch = "Editor";
constexpr StringView ToolPreferencesSection = "TerrainEditor";
constexpr StringView ToolPreferencesMaterial = "material";
constexpr StringView ToolPreferencesBrush = "brushComponentSize";
constexpr StringView ToolPreferencesBorder = "brushComponentIncludesBorder";
constexpr StringView ToolPreferencesTexture = "brushTexture";
constexpr StringView ToolPreferencesImage = "brushImage";
constexpr StringView ToolPreferencesSculpt = "sculpt";
constexpr StringView ToolPreferencesPaint = "paint";
constexpr StringView ToolPreferencesMirror = "mirror";
constexpr StringView ToolPreferencesRegion = "region";
constexpr StringView ToolPreferencesRegionGrid = "newRegionGridSize";
constexpr StringView ToolPreferencesResizeMode = "resizeMode";
constexpr StringView ToolPreferencesImportTransform = "importTransform";
constexpr StringView ToolPreferencesAlphamapType = "alphamapType";
constexpr StringView ToolPreferencesWithoutMoving = "applyWithoutMovingSculpt";
constexpr StringView ToolPreferencesPaintWithoutMoving = "applyWithoutMovingPaint";
constexpr StringView ToolPreferencesUsesFolder = "usesLayerInfoFolder";
constexpr StringView ToolPreferencesFolder = "layerInfoFolder";
constexpr StringView ToolPreferencesShowsUnused = "showsUnusedLayers";
constexpr StringView ToolPreferencesSplineRotates = "splineAutoRotates";
constexpr StringView ToolPreferencesSplineForward = "splineRotatesForward";
// TerrainResizeMode의 값 차례로 적은 이름이다.
constexpr StringView ToolPreferencesResizeModes[] = {"Expand", "Clip", "Resample"};
// TerrainImportTransform의 값 차례로 적은 이름이다.
constexpr StringView ToolPreferencesImportTransforms[] = {"Original", "Expand", "Resample",
                                                          "Subregion"};
// TerrainAlphamapType의 값 차례로 적은 이름이다.
constexpr StringView ToolPreferencesAlphamapTypes[] = {"Additive", "Layered"};
// 사용자 층 입력의 출처 이름이다(진단에 보인다).
constexpr StringView ToolPreferencesSource = "<Terrain Tools>";
// 입력 글의 처음 칸이다. 경로 둘(상한이 저마다 256 byte)과 묶음들의 필드가 들어간다.
constexpr usize ToolPreferencesTextBytes = 2048;
// 설정 문맥이 없을 때(시험)의 BrushSizeUiMax다. TerrainSettings::brushSizeUiMax의 기본값이다.
constexpr float ToolPreferencesBrushSizeUiMax = 8192.0f;

Result<void> ToolPreferencesFailed(StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainEditor, "The terrain tool settings could not be {What}: {Error}", what,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 리플렉션 struct 하나를 JSON 값으로 쓴다. 내보내기는 읽기만 하지만 대상은 고칠 수 있는 값을
// 받으므로 사본을 준다.
template <typename Struct>
Result<void> ToolPreferencesWriteStruct(ObjectRegistry& objects, JsonWriter& writer,
                                        Struct value) noexcept {
    const ObjectAccessContext access = objects.OwnerAccess();
    auto type = objects.Types().AcquireValueType(GeneratedType<Struct>::Id(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    return reflection_text::ExportJson(
        reflection_text::AssignmentTarget::Value(objects, access, type.Value(), &value,
                                                 TerrainAllocator()),
        writer, reflection_text::TextCodecOptions{});
}

// 범위를 자른 value다. 유한하지 않은 수가 있으면 Warning을 남기고 기본값이다.
template <typename Struct>
Struct ToolPreferencesCheck(const Struct& value, StringView what) noexcept {
    const Struct clamped = value.Clamped();
    if (clamped.IsValid()) {
        return clamped;
    }

    Log::Warning(LogTerrainEditor,
                 "The saved terrain {What} settings have a value that is not a number; the "
                 "defaults are used",
                 what);
    return Struct{};
}

} // namespace

TerrainToolPreferences::TerrainToolPreferences(config::ConfigContext* config,
                                               platform::FileSystem& files, AssetService* assets,
                                               ObjectRegistry& objects) noexcept
    : config_(config), files_(files), assets_(assets), objects_(objects),
      folder_(TerrainAllocator()) {
}

// `{"TerrainEditor":{"material":"/Game/...","brushComponentSize":1,"sculpt":{...},...}}`을 쓴다.
Result<void> TerrainToolPreferences::Write(StringBuilderBase& out, StringView material,
                                           StringView texture, const Values& values,
                                           const TerrainLayerInfoFolder& folder) const noexcept {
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
    next(writer.Key(ToolPreferencesBorder));
    next(writer.Bool(values.brushComponentIncludesBorder));
    next(writer.Key(ToolPreferencesTexture));
    next(writer.String(texture));
    next(writer.Key(ToolPreferencesImage));
    next(ToolPreferencesWriteStruct(objects_, writer, values.brushImage));
    next(writer.Key(ToolPreferencesSculpt));
    next(ToolPreferencesWriteStruct(objects_, writer, values.sculpt));
    next(writer.Key(ToolPreferencesPaint));
    next(ToolPreferencesWriteStruct(objects_, writer, values.paint));
    next(writer.Key(ToolPreferencesMirror));
    next(ToolPreferencesWriteStruct(objects_, writer, values.mirror));
    next(writer.Key(ToolPreferencesRegion));
    next(ToolPreferencesWriteStruct(objects_, writer, values.region));
    next(writer.Key(ToolPreferencesRegionGrid));
    next(writer.Int64(values.newRegionGridSize));
    next(writer.Key(ToolPreferencesResizeMode));
    next(writer.String(ToolPreferencesResizeModes[static_cast<usize>(values.resizeMode)]));
    next(writer.Key(ToolPreferencesImportTransform));
    next(
        writer.String(ToolPreferencesImportTransforms[static_cast<usize>(values.importTransform)]));
    next(writer.Key(ToolPreferencesAlphamapType));
    next(writer.String(ToolPreferencesAlphamapTypes[static_cast<usize>(values.alphamapType)]));
    next(writer.Key(ToolPreferencesWithoutMoving));
    next(writer.Bool(values.applyWithoutMovingSculpt));
    next(writer.Key(ToolPreferencesPaintWithoutMoving));
    next(writer.Bool(values.applyWithoutMovingPaint));
    next(writer.Key(ToolPreferencesShowsUnused));
    next(writer.Bool(values.showsUnusedLayers));
    next(writer.Key(ToolPreferencesSplineRotates));
    next(writer.Bool(values.splines.autoRotates));
    next(writer.Key(ToolPreferencesSplineForward));
    next(writer.Bool(values.splines.rotatesForward));
    next(writer.Key(ToolPreferencesUsesFolder));
    next(writer.Bool(folder.isUsed));
    next(writer.Key(ToolPreferencesFolder));
    next(writer.String(folder.path.View()));
    next(writer.EndObject());
    next(writer.EndObject());
    next(writer.Finish());
    return written;
}

TerrainToolPreferences::Values TerrainToolPreferences::Load() noexcept {
    loaded_ = Values{};
    folder_.isUsed = false;
    folder_.path.Clear();
    if (config_ == nullptr) {
        return loaded_;
    }

    StringView path;
    StringView texture;
    if (const auto* user = static_cast<const TerrainEditorUserSettings*>(
            config_->FindSettings(GeneratedType<TerrainEditorUserSettings>::Id()))) {
        path = user->material.View();
        texture = user->brushTexture.View();
        loaded_.brushComponentSize =
            math::Clamp(user->brushComponentSize, TerrainToolSettings::MinBrushComponentSize,
                        TerrainToolSettings::MaxBrushComponentSize);
        loaded_.applyWithoutMovingSculpt = user->applyWithoutMovingSculpt;
        loaded_.applyWithoutMovingPaint = user->applyWithoutMovingPaint;
        loaded_.showsUnusedLayers = user->showsUnusedLayers;
        loaded_.splines = {.autoRotates = user->splineAutoRotates,
                           .rotatesForward = user->splineRotatesForward};
        folder_.isUsed = user->usesLayerInfoFolder;
        if (auto copied = folder_.path.TryAssign(user->layerInfoFolder.View()); !copied) {
            Log::Warning(LogTerrainEditor, "The saved layer info folder could not be read: {Error}",
                         ErrorCodeName(copied.Error()));
        }

        loaded_.brushComponentIncludesBorder = user->brushComponentIncludesBorder;
        loaded_.brushImage = ToolPreferencesCheck(user->brushImage, "brush texture");
        loaded_.sculpt = ToolPreferencesCheck(user->sculpt, "sculpt");
        loaded_.paint = ToolPreferencesCheck(user->paint, "paint");
        loaded_.mirror = ToolPreferencesCheck(user->mirror, "mirror");
        loaded_.region = ToolPreferencesCheck(user->region, "copy and paste");
        // 0은 region이 없다는 뜻이라 새 지형의 값이 아니다.
        loaded_.newRegionGridSize =
            math::Clamp(user->newRegionGridSize, 1, TerrainRegionGrid::MaxSize);
        loaded_.resizeMode = user->resizeMode <= TerrainResizeMode::Resample
                                 ? user->resizeMode
                                 : TerrainResizeMode::Expand;
        loaded_.importTransform = user->importTransform <= TerrainImportTransform::Subregion
                                      ? user->importTransform
                                      : TerrainImportTransform::Expand;
        loaded_.alphamapType = user->alphamapType <= TerrainAlphamapType::Layered
                                   ? user->alphamapType
                                   : TerrainAlphamapType::Additive;
    }

    const TerrainSettings* project = ProjectSettings();
    if (path.IsEmpty() && project != nullptr) {
        path = project->defaultTerrainMaterial.View();
    }

    loaded_.material = FindAsset(path, "material");
    if (!texture.IsEmpty()) {
        loaded_.brushTexture = FindAsset(texture, "brush texture");
    }

    return loaded_;
}

Result<void> TerrainToolPreferences::Save(const Values& values,
                                          const TerrainLayerInfoFolder& folder) noexcept {
    const bool isSameFolder =
        folder.isUsed == folder_.isUsed && folder.path.View() == folder_.path.View();
    if (config_ == nullptr || (values == loaded_ && isSameFolder)) {
        return Result<void>::Success();
    }

    // 기본 텍스처는 비워 둔다.
    const bool isDefaultTexture = values.brushTexture == TerrainToolSettings::DefaultBrushTexture;
    const Result<StringView> material = PathOf(values.material, "material");
    const Result<StringView> texture =
        PathOf(isDefaultTexture ? AssetId{} : values.brushTexture, "brush texture");
    if (!material || !texture) {
        return ToolPreferencesFailed("saved", !material ? material.Error() : texture.Error());
    }

    StringBuilder<ToolPreferencesTextBytes> text(TerrainAllocator());
    if (auto written = Write(text, material.Value(), texture.Value(), values, folder); !written) {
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
    if (!isSameFolder) {
        folder_.isUsed = folder.isUsed;
        if (auto copied = folder_.path.TryAssign(folder.path.View()); !copied) {
            return ToolPreferencesFailed("kept", copied.Error());
        }
    }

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

TerrainPaintRules TerrainToolPreferences::PaintRules() const noexcept {
    const TerrainSettings* project = ProjectSettings();
    return project == nullptr
               ? TerrainPaintRules{}
               : TerrainPaintRules{.strengthGamma = project->paintStrengthGamma,
                                   .slowsStart = !project->disablePaintingStartupSlowdown};
}

Result<StringView> TerrainToolPreferences::PathOf(const AssetId& asset,
                                                  StringView what) const noexcept {
    if (asset.IsNull() || assets_ == nullptr) {
        return Result<StringView>::Success(StringView());
    }

    auto entry = assets_->Index().FindById(asset);
    if (entry) {
        return Result<StringView>::Success(entry.Value()->path.View());
    }

    if (entry.Error() != ErrorCode::NotFound) {
        return Result<StringView>::Failure(entry.Error());
    }

    // 지운 에셋 하나 때문에 나머지 설정을 잃지 않는다.
    Log::Warning(LogTerrainEditor,
                 "The terrain {What} {Asset} no longer exists; it was left out of the settings",
                 what, asset);
    return Result<StringView>::Success(StringView());
}

AssetId TerrainToolPreferences::FindAsset(StringView path, StringView what) const noexcept {
    if (path.IsEmpty() || assets_ == nullptr) {
        return AssetId{};
    }

    auto parsed = ParseLogicalPath(TerrainAllocator(), path);
    if (parsed) {
        if (auto entry = assets_->FindEntry(parsed.Value())) {
            return entry.Value()->id;
        }
    }

    Log::Warning(LogTerrainEditor, "The terrain {What} {Path} in the settings was not found", what,
                 path);
    return AssetId{};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
