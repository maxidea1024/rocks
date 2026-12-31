#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <FoliageEditor/FoliageEditorControlType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사용자 층에 저장하는 식생 편집 설정이다(Docs/Design/Foliage 11.7절, 11.8절). 값은
// `<UserData>/<Project>/Config/Editor.json`에 저장된다. 모드를 켤 때 읽고 끌 때 바뀐 값을 저장한다.
// 도구 값의 저장 자리인 필드는 Edit가 아니라 설정 화면에 보이지 않는다. FoliageEditor 모듈이
// 등록한다.
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "FoliageEditor"), DisplayName = "Foliage Editor",
             Help = "How the foliage editing mode uses the mouse and draws its brush.")
struct FoliageEditorUserSettings {
    ROCKS_GENERATED_BODY()

    explicit FoliageEditorUserSettings(Allocator& allocator) noexcept : turnedOffTypes(allocator) {
    }

    // 식생 도구를 쓸 때 Ctrl을 어떻게 보는가다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Controls",
                   DisplayName = "Foliage Editor Control Type",
                   Help = "Whether the foliage tools need the Ctrl key.")
    FoliageEditorControlType foliageEditorControlType = FoliageEditorControlType::IgnoreCtrl;

    // 붓을 보이는 반구의 진하기다(0이면 원만 그린다).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Brush", Min = 0, Max = 1,
                   Help = "Opacity of the half sphere that shows the brush. 0 draws only the "
                          "circle.")
    float brushOpacity = 0.15f;

    // 붓의 반지름(cm)과 밀도다(범위 밖 값은 읽을 때 자른다).
    ROCKS_PROPERTY(UserConfig) float brushSize = 250.0f;
    ROCKS_PROPERTY(UserConfig) float paintDensity = 0.5f;
    ROCKS_PROPERTY(UserConfig) float eraseDensity = 0.0f;

    // 도구가 다루는 면이다(FoliageSurfaceFilter).
    ROCKS_PROPERTY(UserConfig) bool filterFoliage = false;
    ROCKS_PROPERTY(UserConfig) bool filterTerrain = true;
    ROCKS_PROPERTY(UserConfig) bool filterStaticMeshes = true;
    ROCKS_PROPERTY(UserConfig) bool filterTranslucent = false;

    // 팔레트에서 꺼 둔 타입의 에셋 번호다. 레벨마다 나누지 않는다. 읽을 수 없는 글은 지나간다.
    ROCKS_PROPERTY(UserConfig) Array<String> turnedOffTypes;

    // 팔레트의 보기다(FoliagePaletteLook).
    ROCKS_PROPERTY(UserConfig) bool paletteShowsList = false;
    ROCKS_PROPERTY(UserConfig) float paletteThumbnailScale = 0.3f;
    ROCKS_PROPERTY(UserConfig) bool paletteShowsToolTips = true;
    ROCKS_PROPERTY(UserConfig) bool paletteShowsDetails = true;
    ROCKS_PROPERTY(UserConfig) float paletteDetailsShare = 0.5f;
};

} // namespace rocks
