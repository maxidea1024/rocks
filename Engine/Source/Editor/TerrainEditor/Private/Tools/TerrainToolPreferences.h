#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "Spline/TerrainSplineOptions.h"
#include "TerrainLayerInfoFolder.h"

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <TerrainEditor/Tools/TerrainEditorControlType.h>
#include <TerrainEditor/Tools/TerrainRegionToolValues.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/World/TerrainAlphamapType.h>
#include <TerrainTools/World/TerrainImportTransform.h>
#include <TerrainTools/World/TerrainMirrorValues.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

class AssetService;
class ObjectRegistry;
struct TerrainPaintRules;
struct TerrainSettings;

namespace config {

class ConfigContext;

} // namespace config

namespace platform {

class FileSystem;

} // namespace platform

// 지형 도구 설정 입력의 사용자 층 태그다(ReplaceLayerText).
inline constexpr StringView TerrainToolPreferencesTag = "terrain-tools";

// 사용자 층에 저장하는 지형 도구 값(TerrainEditorUserSettings)을 읽고 쓴다(Docs/Design/Terrain
// 7.9.4절 — UE ULandscapeEditorObject::Load·Save). 모드가 켤 때 Load, 끝낼 때 Save를 부른다. 설정
// 문맥이 없으면(시험) 기본값이고 저장하지 않는다. 소유 스레드(편집기 UI 스레드) 전용이다.
//
// 사용 예:
//   TerrainToolPreferences preferences(services.settings, platform::PhysicalFileSystem(), index,
//                                      world.Objects());
//   const TerrainToolPreferences::Values loaded = preferences.Load();
//   ...
//   (void)preferences.Save(now);   // loaded와 같으면 아무것도 쓰지 않는다
class TerrainToolPreferences final {
public:
    struct Values {
        AssetId material{};
        int32 brushComponentSize = 1;
        bool brushComponentIncludesBorder = true;
        AssetId brushTexture = TerrainToolSettings::DefaultBrushTexture;
        TerrainBrushImageValues brushImage{};
        TerrainSculptValues sculpt{};
        TerrainPaintValues paint{};
        TerrainMirrorValues mirror{};
        TerrainRegionToolValues region{};
        int32 newRegionGridSize = TerrainRegionGrid::DefaultSize;
        TerrainResizeMode resizeMode = TerrainResizeMode::Expand;
        TerrainImportTransform importTransform = TerrainImportTransform::Expand;
        TerrainAlphamapType alphamapType = TerrainAlphamapType::Additive;
        // 멈춘 채 누르고 있어도 이어서 적용한다. 탭마다 하나다.
        bool applyWithoutMovingSculpt = true;
        bool applyWithoutMovingPaint = true;
        // 칠하지 않은 layer도 목록에 보인다.
        bool showsUnusedLayers = true;
        TerrainSplineOptions splines{};

        friend bool operator==(const Values&, const Values&) noexcept = default;
    };

    // config와 assets는 null일 수 있다. objects는 struct 값을 글자로 쓸 때 타입을 찾는
    // Registry다(TerrainTools 타입이 등록돼 있다). 넷 다 이 객체보다 오래 산다.
    TerrainToolPreferences(config::ConfigContext* config, platform::FileSystem& files,
                           AssetService* assets, ObjectRegistry& objects) noexcept;

    // 저장된 값이다. 머티리얼 경로가 비었으면 프로젝트 설정 defaultTerrainMaterial이고, 붓 텍스처
    // 경로가 비었으면 엔진의 기본 텍스처다. 찾지 못한 경로는 Warning을 남기고 비운다(옮긴 에셋의 옛
    // 경로는 찾는다). 수는 범위로 자른다. Sculpt 값, Paint 값, 붓 그림 값에 유한하지 않은 수가
    // 있으면 Warning을 남기고 그 묶음을 모두 기본값으로 한다.
    Values Load() noexcept;

    // Load가 읽은 layer info 폴더 설정이다. Save가 바꾼 값을 따른다.
    const TerrainLayerInfoFolder& LayerInfoFolder() const noexcept {
        return folder_;
    }

    // values와 folder가 Load가 읽은 값과 다르면 사용자 층에 쓰고 저장한다. 사용자 층 폴더가
    // 없으면(프로젝트 없음) 메모리에만 두고 Info를 한 번 남긴다. 머티리얼이나 붓 텍스처가 그 사이
    // 지워졌으면 Warning을 남기고 그 경로만 비운다. 오류(Error 로그): 층 입력 거부,
    // Sync 실패, 저장 실패, 할당 실패.
    Result<void> Save(const Values& values, const TerrainLayerInfoFolder& folder) noexcept;
    // 폴더 설정은 그대로 두고 저장한다.
    Result<void> Save(const Values& values) noexcept {
        return Save(values, folder_);
    }

    // 지금 Ctrl 규칙이다(설정 화면에서 바꾸면 바로 따른다).
    TerrainEditorControlType ControlType() const noexcept;

    // 키와 끌기로 키울 수 있는 붓 반경의 최대값(cm)이다(프로젝트 설정
    // TerrainSettings::brushSizeUiMax).
    float BrushSizeUiMax() const noexcept;

    // 칸에 넣을 수 있는 붓 반경의 최대값(cm)이다(프로젝트 설정 TerrainSettings::brushSizeClampMax.
    // TerrainSculptValues의 범위를 넘지 않는다).
    float BrushSizeClampMax() const noexcept;

    // 칠하기의 프로젝트 설정이다. 누르기 시작할 때 읽는다.
    TerrainPaintRules PaintRules() const noexcept;

    // 프로젝트 설정이다. 설정 문맥이 없으면(시험) null이다. 설정이 바뀌면 다시 읽는다(쥐지 않는다).
    const TerrainSettings* ProjectSettings() const noexcept;

private:
    // path의 에셋이다. 옮긴 에셋의 옛 경로도 찾는다. what은 못 찾았을 때 로그에 적을 이름이다.
    AssetId FindAsset(StringView path, StringView what) const noexcept;
    // asset의 패키지 경로다. null이면 비어 있다. 색인에 없으면 Warning을 남기고 비운다. what은
    // 로그에 적을 이름이다. 오류: 색인을 읽지 못한 그 밖의 오류.
    Result<StringView> PathOf(const AssetId& asset, StringView what) const noexcept;
    // values를 사용자 층 입력 글로 쓴다.
    Result<void> Write(StringBuilderBase& out, StringView material, StringView texture,
                       const Values& values, const TerrainLayerInfoFolder& folder) const noexcept;

    config::ConfigContext* config_;
    platform::FileSystem& files_;
    AssetService* assets_;
    ObjectRegistry& objects_;
    Values loaded_;
    TerrainLayerInfoFolder folder_;
    bool unsavedNoted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
