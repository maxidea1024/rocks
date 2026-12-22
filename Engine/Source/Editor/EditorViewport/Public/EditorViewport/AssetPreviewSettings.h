#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::editor {

// 에셋 미리보기 조명·배경 묶음 하나다(Docs/Design/RocksStrata 48.3절 STD309 — UE
// FPreviewSceneProfile). 기본값은 UE 기본 프로필(BaseEditorPerProjectUserSettings.ini)이다. 하늘
// 그림은 /Engine/Editor/Preview의 우리 그림 하나다.
ROCKS_STRUCT()
struct AssetPreviewProfile {
    ROCKS_GENERATED_BODY()

    explicit AssetPreviewProfile(Allocator& allocator) noexcept : name(allocator) {
    }

    // 사용자에게 보이는 묶음 이름이다(비면 목록이 번호로 보인다).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Profile", DisplayName = "Profile Name")
    String name;

    // 방향광 세기(lux)·색·방향(도 — pitch 음수가 아래로)이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", Min = 0, SliderMax = 20,
                   DisplayName = "Directional Light Intensity")
    float directionalLightIntensity = 2.62f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", DisplayName = "Directional Light Color")
    LinearColor directionalLightColor{0.99f, 0.83985f, 0.7326f, 1.0f};
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", Min = -90, Max = 90,
                   DisplayName = "Directional Light Pitch")
    float directionalLightPitch = -40.0f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", SliderMin = -180, SliderMax = 180,
                   DisplayName = "Directional Light Yaw")
    float directionalLightYaw = -67.5f;

    // 하늘빛 세기와 하늘 회전(도 — 배경과 하늘빛이 함께 돈다)이다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", Min = 0, SliderMax = 20,
                   DisplayName = "Sky Light Intensity")
    float skyLightIntensity = 0.88f;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", SliderMin = 0, SliderMax = 360,
                   DisplayName = "Sky Rotation")
    float skyRotation = 109.389f;

    // 노출 보정(stop)이다. 노출은 고정이라(EV100 1) 물체 밝기에 따라 화면이 변하지 않는다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Lighting", SliderMin = -4, SliderMax = 4,
                   DisplayName = "Exposure Compensation")
    float exposureCompensation = 0.33f;

    ROCKS_PROPERTY(Edit, UserConfig, Category = "Environment", DisplayName = "Show Environment",
                   Help = "Show the sky behind the previewed asset.")
    bool showEnvironment = true;
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Environment", DisplayName = "Show Floor",
                   Help = "Show the floor grid under the previewed asset.")
    bool showFloor = true;
};

// 에셋 미리보기 사용자 설정이다(STD309 — UE UAssetViewerSettings). Editor branch의 설정 struct라
// Editor Preferences에 서고 바꾼 값은 사용자 층에 저장된다. EditorViewport 모듈이 등록한다. 고치는
// 전용 화면(Preview Scene Settings 탭)은 메시 편집기가 만든다(MeshEditor MX5).
//
// 쓰는 쪽은 ConfiguredPreviewProfile로 고른 묶음을 얻는다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "AssetPreview"), DisplayName = "Asset Preview",
             Help = "Lighting and background of asset editor preview viewports.")
struct AssetPreviewSettings {
    ROCKS_GENERATED_BODY()

    explicit AssetPreviewSettings(Allocator& allocator) noexcept : profiles(allocator) {
    }

    // 사용자가 만든 묶음이다. 비면 기본 묶음 하나(AssetPreviewProfile 기본값)를 쓴다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Preview Scene", DisplayName = "Profiles")
    Array<AssetPreviewProfile> profiles;
    // 고른 묶음 번호다(범위 밖이면 첫 묶음).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Preview Scene", Min = 0,
                   DisplayName = "Selected Profile")
    int32 selectedProfile = 0;
};

// settings에서 고른 묶음이다. 목록이 비었거나 settings가 null이면(설정 문맥에 등록 전) null이고,
// 부르는 쪽은 AssetPreviewProfile 기본값을 쓴다.
ROCKS_EDITORVIEWPORT_API const AssetPreviewProfile*
SelectedPreviewProfile(const AssetPreviewSettings* settings) noexcept;

// 설정 문맥에서 고른 묶음이다. 문맥이 null이거나 AssetPreviewSettings를 등록하지 않았거나 묶음이
// 없으면 null이다. 다음 Sync까지 유효하다.
//
// 사용 예(에셋 편집기):
//   const AssetPreviewProfile fallback(allocator);
//   const AssetPreviewProfile* profile = ConfiguredPreviewProfile(args.preview.settings);
//   auto scene = EditorPreviewScene::Create(allocator, *args.preview.worlds, "StaticMeshPreview",
//                                           profile != nullptr ? *profile : fallback);
ROCKS_EDITORVIEWPORT_API const AssetPreviewProfile*
ConfiguredPreviewProfile(const config::ConfigContext* context) noexcept;

} // namespace rocks::editor
