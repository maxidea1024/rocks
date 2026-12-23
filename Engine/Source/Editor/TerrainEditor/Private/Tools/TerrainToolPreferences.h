#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <TerrainEditor/Tools/TerrainEditorControlType.h>
#include <TerrainTools/World/TerrainSculptValues.h>

namespace rocks {

class AssetIndex;
class ObjectRegistry;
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
        TerrainSculptValues sculpt{};
        // 멈춘 채 누르고 있어도 이어서 적용한다.
        bool applyWithoutMovingSculpt = true;

        friend bool operator==(const Values& left, const Values& right) noexcept {
            return left.material == right.material &&
                   left.brushComponentSize == right.brushComponentSize &&
                   left.sculpt == right.sculpt &&
                   left.applyWithoutMovingSculpt == right.applyWithoutMovingSculpt;
        }
    };

    // config와 index는 null일 수 있다. objects는 struct 값을 글자로 쓸 때 타입을 찾는
    // Registry다(TerrainTools 타입이 등록돼 있다). 넷 다 이 객체보다 오래 산다.
    TerrainToolPreferences(config::ConfigContext* config, platform::FileSystem& files,
                           const AssetIndex* index, ObjectRegistry& objects) noexcept;

    // 저장된 값이다. 머티리얼 경로가 비었으면 프로젝트 설정 defaultTerrainMaterial이다. 색인에 없는
    // 경로는 Warning을 남기고 비운다. 붓 크기와 Sculpt 값은 범위로 자른다. 유한하지 않은 Sculpt
    // 값이 있으면 Warning을 남기고 Sculpt 값을 모두 기본값으로 한다.
    Values Load() noexcept;

    // values가 Load가 돌려준 값과 다르면 사용자 층에 쓰고 저장한다. 사용자 층 폴더가
    // 없으면(프로젝트 없음) 메모리에만 두고 Info를 한 번 남긴다. 오류(Error 로그): 층 입력 거부,
    // Sync 실패, 저장 실패, 할당 실패.
    Result<void> Save(const Values& values) noexcept;

    // 지금 Ctrl 규칙이다(설정 화면에서 바꾸면 바로 따른다).
    TerrainEditorControlType ControlType() const noexcept;

    // 키와 끌기로 키울 수 있는 붓 반경의 최대값(cm)이다(프로젝트 설정
    // TerrainSettings::brushSizeUiMax).
    float BrushSizeUiMax() const noexcept;

    // 칸에 넣을 수 있는 붓 반경의 최대값(cm)이다(프로젝트 설정 TerrainSettings::brushSizeClampMax.
    // TerrainSculptValues의 범위를 넘지 않는다).
    float BrushSizeClampMax() const noexcept;

private:
    // 프로젝트 설정이다. 설정 문맥이 없으면(시험) null이다.
    const TerrainSettings* ProjectSettings() const noexcept;
    AssetId FindMaterial(StringView path) const noexcept;
    // values를 사용자 층 입력 글로 쓴다.
    Result<void> Write(StringBuilderBase& out, StringView material,
                       const Values& values) const noexcept;

    config::ConfigContext* config_;
    platform::FileSystem& files_;
    const AssetIndex* index_;
    ObjectRegistry& objects_;
    Values loaded_;
    bool unsavedNoted_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
