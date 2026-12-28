#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Material/MaterialBase.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/ClassRef.h>
#include <Object/Object.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Brushes/TerrainBrush.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainEditor/Tools/TerrainLayerFileSet.h>
#include <TerrainEditor/Tools/TerrainLayerFileSettings.h>
#include <TerrainEditor/Tools/TerrainNewLayerSettings.h>
#include <TerrainEditor/Tools/TerrainRegionToolValues.h>
#include <TerrainTools/Brush/TerrainBrushImageValues.h>
#include <TerrainTools/World/TerrainAlphamapType.h>
#include <TerrainTools/World/TerrainImportTransform.h>
#include <TerrainTools/World/TerrainMirrorValues.h>
#include <TerrainTools/World/TerrainPaintValues.h>
#include <TerrainTools/World/TerrainRegionGrid.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeMode.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <Texture/Texture.h>

namespace rocks {

// 지형 편집 모드의 도구가 읽고 패널이 보이는 값이다(Docs/Design/Terrain 7.9.4절 — UE
// ULandscapeEditorObject). 모드가 켜져 있는 동안 도구 문서(TerrainToolDocument)의 Registry에 하나만
// 있다. World나 패키지에 들지 않는다. 바꾸는 길은 그 문서의 편집 명령이고, 저장하는 값은
// TerrainEditorUserSettings에 옮겨 적는다.
ROCKS_CLASS(HiddenInPicker)
class ROCKS_TERRAINEDITOR_API TerrainToolSettings final : public Object {
    ROCKS_GENERATED_BODY()

public:
    // component 붓 한 변의 칸 수 범위다(UE BrushComponentSize).
    static constexpr int32 MinBrushComponentSize = 1;
    static constexpr int32 MaxBrushComponentSize = 64;
    static constexpr double DefaultScale = 100.0;
    // importPosition이 지형에서 떨어질 수 있는 정점 수다. 정점 좌표의 계산이 넘치지 않는다.
    static constexpr int32 MaxImportOffset = 1 << 20;
    // 엔진의 기본 붓 텍스처 `/Engine/Editor/Terrain/T_TerrainBrush`다(make_terrain_editor.py가
    // 만든다).
    static constexpr AssetId DefaultBrushTexture{
        Guid{0xbcd9156566225ab0ull, 0x86639f26710c7719ull}};

    explicit TerrainToolSettings(Allocator& allocator) noexcept
        : material(allocator), newLayers(allocator), heightmapFile(allocator),
          heightmapExportFile(allocator), layerFiles(allocator), brushTexture(allocator),
          regionHeightmapFile(allocator), regionLayerFiles(allocator), layerInfoFolder(allocator) {
        brushTexture.asset = DefaultBrushTexture;
    }

    // 새 지형의 크기 값이다(지금 필드 그대로 — 자르지 않는다).
    TerrainSizing Sizing() const noexcept {
        return TerrainSizing{.subsectionSizeQuads = quadsPerSection,
                             .numSubsections = sectionsPerComponent,
                             .componentCountX = componentCount.x,
                             .componentCountY = componentCount.y};
    }

    // 칠 layer마다의 파일 설정이다.
    const Array<TerrainLayerFileSettings>& LayerFiles(TerrainLayerFileSet set) const noexcept {
        return set == TerrainLayerFileSet::Region ? regionLayerFiles : layerFiles;
    }

    // 칠 layer의 파일 설정이다(대소문자 무시). 기본값이면 null이다.
    const TerrainLayerFileSettings*
    FindLayerFile(StringView layer,
                  TerrainLayerFileSet set = TerrainLayerFileSet::Transfer) const noexcept {
        for (const TerrainLayerFileSettings& file : LayerFiles(set)) {
            if (EqualsIgnoringAsciiCase(file.layerName.View(), layer)) {
                return &file;
            }
        }

        return nullptr;
    }

    // New 도구에서 칠 layer에 정한 값이다(대소문자 무시). 기본값이면 null이다.
    const TerrainNewLayerSettings* FindNewLayer(StringView layer) const noexcept {
        for (const TerrainNewLayerSettings& kept : newLayers) {
            if (EqualsIgnoringAsciiCase(kept.layerName.View(), layer)) {
                return &kept;
            }
        }

        return nullptr;
    }

    // Resize 도구가 만들 새 크기다.
    TerrainResize Resize() const noexcept {
        return TerrainResize{.subsectionSizeQuads = resizeQuadsPerSection,
                             .numSubsections = resizeSectionsPerComponent,
                             .mode = resizeMode,
                             .gridSizeInComponents = resizeGridSize};
    }

    // 영역 상자를 놓았는지다. 크기 0이 놓지 않음이다.
    bool HasRegion() const noexcept {
        return !(regionSize == Vec3d::Zero());
    }

    // 새 지형의 section 한 변 quad 수다(TerrainSizing의 허용 값).
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Section Size", Min = 7, Max = 255,
                   Help = "Number of quads per terrain section.")
    int32 quadsPerSection = TerrainSizing::DefaultSubsectionSizeQuads;

    // 새 지형의 component 한 변 section 수다(1이나 2).
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Sections Per Component", Min = 1,
                   Max = 2, Help = "Number of sections per terrain component.")
    int32 sectionsPerComponent = TerrainSizing::DefaultNumSubsections;

    // 새 지형의 component 수다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Number of Components", Min = 1,
                   Max = 256,
                   Help = "The number of components in the X and Y direction, determining the "
                          "overall size of the terrain.")
    IntVec2 componentCount =
        IntVec2(TerrainSizing::DefaultComponentCount, TerrainSizing::DefaultComponentCount);

    // 새 지형의 region 한 변의 component 수다(9.8.5절 — UE WorldPartitionGridSize). 월드 스트리밍을
    // 켠 레벨에서만 쓰고 보인다. 다른 레벨의 새 지형에는 region이 없다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Region Grid Size", Min = 1,
                   Max = 256,
                   Help = "Number of components per terrain region along each side. World "
                          "streaming loads and unloads a region as a whole.")
    int32 newRegionGridSize = TerrainRegionGrid::DefaultSize;

    // 새 지형 가운데의 월드 위치다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Location", Units = "Centimeters",
                   Help = "The location of the center of the new terrain.")
    Vec3d location;

    // 새 지형의 yaw다. 지형은 기울이지 않는다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Rotation", Units = "Degrees",
                   Help = "The rotation of the new terrain around the Z axis.")
    double rotation = 0.0;

    // 새 지형의 scale이다. X와 Y는 quad 한 칸의 cm이고 서로 같다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Scale",
                   Help = "The scale of the new terrain. This is the distance between each vertex "
                          "on the terrain, defaulting to 100 units.")
    Vec3d scale = Vec3d(DefaultScale, DefaultScale, DefaultScale);

    // 새 지형의 머티리얼이다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Material",
                   Help = "Material initially applied to the terrain.")
    SoftObjectRef<MaterialBase> material;

    // 새 지형에 함께 가져올 weight 파일들의 뜻이다(8.10.6절).
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Layer Alphamap Type",
                   Help = "What the values of the imported layer files mean.")
    TerrainAlphamapType alphamapType = TerrainAlphamapType::Additive;

    // 새 지형의 칠 layer마다의 값이다(8.10.6절). 기본값이 아닌 layer만 있다. 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "New Terrain", DisplayName = "Layers",
                   Help = "The layer info and the file of each paint layer of the material.")
    Array<TerrainNewLayerSettings> newLayers;

    // 가져올 높이 파일이다.
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Heightmap File",
                   Help = "The heightmap file to import.")
    String heightmapFile;

    // 타일 파일의 세로 번호를 아래에서부터 세는지다. 가져오기와 region마다의 내보내기가 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Flip Y Axis",
                   Help = "Whether to flip the Y coordinate of the tiled files that are imported "
                          "or exported.")
    bool flipYAxis = false;

    // 있는 지형에 크기가 다른 파일을 넣는 방식이다(8.9.8절).
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Import Type",
                   Help = "How the imported file is fitted to a terrain of another size.")
    TerrainImportTransform importTransform = TerrainImportTransform::Expand;

    // 파일의 첫 값이 놓이는 자리다. 지형의 최소 모서리에서 센 정점 수라서 지형마다 다른 값이고
    // 저장하지 않는다. 쓰는 쪽은 MaxImportOffset으로 자른다.
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Import Position",
                   EnableIf = "importTransform != TerrainImportTransform::Resample",
                   Help = "Where the first value of the file goes, in vertices from the first "
                          "corner of the terrain.")
    IntVec2 importPosition;

    // 높이를 내보낼 파일이다.
    ROCKS_PROPERTY(Edit, Category = "Export", DisplayName = "Heightmap Export File",
                   Help = "The file that the heights of the terrain are written to.")
    String heightmapExportFile;

    // region이 있는 지형도 파일 하나로 내보내는지다(9.8.6절). 끄면 region 격자의 칸마다 파일
    // 하나다. region이 없는 지형은 늘 파일 하나다.
    ROCKS_PROPERTY(Edit, Category = "Export", DisplayName = "Export Single File",
                   Help = "When enabled, exports the terrain as a single file. When disabled, "
                          "exports one file per region of the terrain.")
    bool exportSingleFile = false;

    // 고른 edit layer만 내보내는지다. 끄면 모든 layer를 병합한 높이다.
    ROCKS_PROPERTY(Edit, Category = "Export", DisplayName = "Export Selected Edit Layer",
                   Help = "When enabled, exports the selected edit layer. When disabled, exports "
                          "the blended result of every edit layer.")
    bool exportEditLayer = true;

    // Import/Export 도구가 높이를 가져오거나 내보낼지다(8.10.6절). 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Import or Export Heightmap",
                   Help = "Whether the heightmap is part of the import or export.")
    bool usesHeightmapFile = true;

    // Import/Export 도구가 칠 layer마다 쓰는 파일이다. 기본값이 아닌 것만 있다. 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Import", DisplayName = "Layer Files",
                   Help = "The files that the paint layers are imported from or exported to.")
    Array<TerrainLayerFileSettings> layerFiles;

    // component 붓의 한 변 칸 수다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Size", Min = 1, Max = 64,
                   Help = "Number of components X/Y to affect. 1 means 1x1, 2 means 2x2, etc.")
    int32 brushComponentSize = MinBrushComponentSize;

    // component 붓이 이웃 component와 나누어 가진 바깥 정점 줄까지 고친다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Include Border",
                   Help = "When enabled, the brush affects every vertex of the component, "
                          "including those on the border that it shares with its neighbors, so the "
                          "neighbors are affected as well.")
    bool brushComponentIncludesBorder = true;

    // Alpha와 Pattern 붓의 그림이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Texture",
                   Help = "Mask texture of the brush.")
    SoftObjectRef<Texture2D> brushTexture;

    // Alpha와 Pattern 붓이 그림을 놓는 값이다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Brush Texture")
    TerrainBrushImageValues brushImage;

    // Sculpt 도구들의 값이다. 붓 모양, 선택 영역, 잡음, 평균 반경, Flatten 방식은 Paint 도구도
    // 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Sculpt")
    TerrainSculptValues sculpt;

    // Paint 도구들이 따로 갖는 값이다. 칠 제한은 Visibility도 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Paint")
    TerrainPaintValues paint;

    // Mirror 도구의 선이 지나는 자리(정점 좌표)다. (0, 0)은 정하지 않음이다: 편집 모드가 도구를 켤
    // 때 지형 가운데로 옮긴다(UE). 지형마다 다른 값이라 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Mirror Point",
                   Help = "Location of the mirror plane, defaults to the center of the terrain. "
                          "Doesn't normally need to be changed!")
    Vec2d mirrorPoint;

    // Mirror 도구의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Mirror")
    TerrainMirrorValues mirror;

    // Copy/Paste 도구의 값이다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Region")
    TerrainRegionToolValues region;

    // 영역 상자 바닥의 가운데(World)다. 아래 다섯은 지형과 복사본마다 다른 값이라 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Location",
                   Units = "Centimeters", Help = "The center of the bottom of the region gizmo.")
    Vec3d regionLocation;

    // 영역 상자가 지형에 대해 돈 각도다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Rotation",
                   Units = "Degrees",
                   Help = "The rotation of the region gizmo around the Z axis of the terrain.")
    double regionRotation = 0.0;

    // 영역 상자의 크기다. 0이면 아직 놓지 않았고, 편집 모드가 도구를 켤 때 놓는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Size",
                   Units = "Centimeters",
                   Help = "The size of the region gizmo. A negative X or Y flips the pasted data "
                          "along that axis.")
    Vec3d regionSize;

    // 복사본의 높이를 상자에 맞추는 값이다(TerrainRegionHeightFit). 패널에는 줄이 없다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Height Base")
    double regionHeightBase = 0.0;

    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Height Scale")
    double regionHeightScale = 1.0;

    // 영역 상자로 읽어들일 높이 파일이다(8.9.8절). 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Heightmap File",
                   Help = "The heightmap file to import into the region gizmo.")
    String regionHeightmapFile;

    // 영역 상자로 칠 layer마다 읽어들일 파일이다(8.10.6절). 기본값이 아닌 것만 있고 importFile만
    // 쓴다. 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Gizmo Layer Files",
                   Help = "The files that the paint layers of the region gizmo are imported from.")
    Array<TerrainLayerFileSettings> regionLayerFiles;

    // Resize 도구가 만들 section 한 변의 quad 수다. 편집 모드가 도구를 켤 때 지금 지형의 값에서
    // 시작한다. 아래 값과 함께 지형마다 다른 값이라 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Change Component Size", DisplayName = "Section Size", Min = 7,
                   Max = 255, Help = "Number of quads per terrain section.")
    int32 resizeQuadsPerSection = TerrainSizing::DefaultSubsectionSizeQuads;

    // Resize 도구가 만들 component 한 변의 section 수다(1이나 2).
    ROCKS_PROPERTY(Edit, Category = "Change Component Size", DisplayName = "Sections Per Component",
                   Min = 1, Max = 2, Help = "Number of sections per terrain component.")
    int32 resizeSectionsPerComponent = TerrainSizing::DefaultNumSubsections;

    // Resize 도구가 만들 region 한 변의 component 수다(9.8.5절). 0이면 region이 없다.
    ROCKS_PROPERTY(Edit, Category = "Change Component Size", DisplayName = "Region Grid Size",
                   Min = 0, Max = 256,
                   Help = "Number of components per terrain region along each side. 0 keeps the "
                          "whole terrain in one actor.")
    int32 resizeGridSize = 0;

    // 새 component 크기를 지형에 맞추는 방식이다.
    ROCKS_PROPERTY(Edit, Category = "Change Component Size", DisplayName = "Resize Mode",
                   Help = "Determines how the new component size will be applied to the existing "
                          "terrain geometry.")
    TerrainResizeMode resizeMode = TerrainResizeMode::Expand;

    // Sculpt 탭의 붓이 누른 채 멈춰 있어도 이어서 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Apply Without Moving",
                   Help = "Apply the brush continuously while it is held stationary, after a small "
                          "delay.")
    bool applyWithoutMovingSculpt = true;

    // Paint 탭의 붓이 누른 채 멈춰 있어도 이어서 적용한다.
    ROCKS_PROPERTY(Edit, Category = "Brush Settings", DisplayName = "Apply Without Moving",
                   Help = "Apply the brush continuously while it is held stationary, after a small "
                          "delay.")
    bool applyWithoutMovingPaint = true;

    // 새 layer info를 아래 폴더에 둔다. 끄면 레벨 옆의 공유 에셋 폴더다(8.10.4절).
    ROCKS_PROPERTY(Edit, Category = "Target Layers", InlineToggle,
                   DisplayName = "Target Layer Asset File Path",
                   Help = "Enable to create layer info assets in a folder of your choice.")
    bool usesLayerInfoFolder = false;

    // 새 layer info를 두고, 자동으로 채울 때 찾는 폴더다(논리 경로 "/Game/Terrain/Layers").
    ROCKS_PROPERTY(Edit, Category = "Target Layers", DisplayName = "Target Layer Asset File Path",
                   EnableIf = "usesLayerInfoFolder",
                   Help = "The folder where new layer info assets are created and looked up. When "
                          "off, the shared assets folder next to the level is used.")
    String layerInfoFolder;

    // 지형에 칠하지 않은 layer도 목록에 보인다(8.10.5절).
    ROCKS_PROPERTY(Edit, Category = "Target Layers", DisplayName = "Show Unused Layers",
                   Help = "Whether layers that are not painted anywhere on the terrain are listed.")
    bool showsUnusedLayers = true;

    // Script Brush 도구가 놓을 brush다(18.10.1절). 놓으면 비운다. 사용자 설정에 저장하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Tool Settings", DisplayName = "Script Brush",
                   Help = "The brush class that the next click on the terrain places.")
    ClassRef<TerrainBrush> scriptBrush;
};

} // namespace rocks
