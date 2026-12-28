// 편집 표시의 머티리얼과 색 테이블이다(Docs/Design/Terrain 7.8.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Assert.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>

namespace rocks {

namespace {

constexpr StringView DisplayColorNames[] = {"Color"};
constexpr StringView DisplayDataTextureNames[] = {"DataTexture"};
constexpr StringView DisplayDebugMaskNames[] = {"RedMask", "GreenMask", "BlueMask"};
constexpr StringView DisplayDebugTextureNames[] = {"RedTexture", "GreenTexture", "BlueTexture"};
constexpr StringView DisplayUsageColorNames[] = {
    "Color0", "Color1", "Color2",  "Color3",  "Color4",  "Color5",  "Color6",  "Color7",
    "Color8", "Color9", "Color10", "Color11", "Color12", "Color13", "Color14", "Color15"};
constexpr StringView DisplayUsageScalarNames[] = {"StripeCount", "StripeQuads", "Vertical",
                                                  "Origin"};
constexpr StringView DisplayHighlightNames[] = {"HighlightColor"};
constexpr StringView DisplayMaskScalarNames[] = {"Inverted"};
constexpr StringView DisplayBrushVectorNames[] = {"Center"};
constexpr StringView DisplayImageBrushVectorNames[] = {"Center", "ImageCenter", "ImageAxes",
                                                       "ImageClip"};
constexpr StringView DisplayImageBrushTextureNames[] = {"BrushImage"};
constexpr StringView DisplayBrushScalarNames[] = {"Radius", "Falloff", "Shape", "CanPaint"};

// TerrainDisplayMaterial 순서다. id는 import_terrain_editor.sh의 값이다.
constexpr TerrainDisplayMaterialInfo DisplayMaterialInfos[] = {
    {AssetId{Guid{0x4aedba7c0a5b5b92ull, 0x9859bfc7272f002eull}},
     "/Engine/Editor/Terrain/M_TerrainFlatColor",
     DisplayColorNames,
     {},
     {}},
    {AssetId{Guid{0x30539339df0d5d70ull, 0x874d9fcf62c34d78ull}},
     "/Engine/Editor/Terrain/M_TerrainWireframe",
     DisplayColorNames,
     {},
     {}},
    {AssetId{Guid{0x421ac6833abb5419ull, 0xb3f70d3e29909674ull}},
     "/Engine/Editor/Terrain/M_TerrainLayerDebug",
     DisplayDebugMaskNames,
     {},
     DisplayDebugTextureNames},
    {AssetId{Guid{0xbab2f8ebbc115aa1ull, 0xa5f57cac73716f0full}},
     "/Engine/Editor/Terrain/M_TerrainLayerUsage",
     DisplayUsageColorNames,
     DisplayUsageScalarNames,
     {}},
    {AssetId{Guid{0x40df011879f851fcull, 0x886b9c21b41ea717ull}},
     "/Engine/Editor/Terrain/M_TerrainSelectedRegion",
     DisplayHighlightNames,
     {},
     DisplayDataTextureNames},
    {AssetId{Guid{0x68089b59bd1e5762ull, 0x9c372c2beb90d500ull}},
     "/Engine/Editor/Terrain/M_TerrainSelectedComponent",
     DisplayColorNames,
     {},
     {}},
    {AssetId{Guid{0x96684c845e9052ffull, 0xa2c13b7ab945dcbfull}},
     "/Engine/Editor/Terrain/M_TerrainMask",
     {},
     DisplayMaskScalarNames,
     DisplayDataTextureNames},
    {AssetId{Guid{0x054f19483a555297ull, 0x9e03b1a7eab3716bull}},
     "/Engine/Editor/Terrain/M_TerrainContribution",
     {},
     {},
     DisplayDataTextureNames},
    {AssetId{Guid{0x26e200cb94e95937ull, 0x8f1361227ef9da80ull}},
     "/Engine/Editor/Terrain/M_TerrainBrush",
     DisplayBrushVectorNames,
     DisplayBrushScalarNames,
     {}},
    {AssetId{Guid{0xd3413b18136f53b2ull, 0x9bb9936d069d9981ull}},
     "/Engine/Editor/Terrain/M_TerrainImageBrush", DisplayImageBrushVectorNames,
     DisplayBrushScalarNames, DisplayImageBrushTextureNames},
};
static_assert(sizeof(DisplayMaterialInfos) / sizeof(DisplayMaterialInfos[0]) ==
              static_cast<usize>(TerrainDisplayMaterial::Count));
static_assert(sizeof(DisplayUsageColorNames) / sizeof(DisplayUsageColorNames[0]) ==
              TerrainDisplayMaterials::MaxUsageColors);

// UE ShaderComplexityColors다(BaseEngine.ini:233–241).
constexpr LinearColor DisplayDensityColors[] = {
    LinearColor(0.0f, 1.0f, 0.127f, 1.0f),  LinearColor(0.0f, 1.0f, 0.0f, 1.0f),
    LinearColor(0.046f, 0.52f, 0.0f, 1.0f), LinearColor(0.215f, 0.215f, 0.0f, 1.0f),
    LinearColor(0.52f, 0.046f, 0.0f, 1.0f), LinearColor(0.7f, 0.0f, 0.0f, 1.0f),
    LinearColor(1.0f, 0.0f, 0.0f, 1.0f),    LinearColor(1.0f, 0.0f, 0.5f, 1.0f),
    LinearColor(1.0f, 0.9f, 0.9f, 1.0f)};

// UE LODColorationColors다(BaseEngine.ini): 흰, 빨강, 초록, 파랑, 노랑, 자홍, 청록, 보라.
constexpr LinearColor DisplayLodColors[TerrainDisplayMaterials::LodColorCount] = {
    LinearColor(1.0f, 1.0f, 1.0f, 1.0f), LinearColor(1.0f, 0.0f, 0.0f, 1.0f),
    LinearColor(0.0f, 1.0f, 0.0f, 1.0f), LinearColor(0.0f, 0.0f, 1.0f, 1.0f),
    LinearColor(1.0f, 1.0f, 0.0f, 1.0f), LinearColor(1.0f, 0.0f, 1.0f, 1.0f),
    LinearColor(0.0f, 1.0f, 1.0f, 1.0f), LinearColor(0.5f, 0.0f, 0.5f, 1.0f)};
constexpr float DisplayLodScale = 0.2f;

} // namespace

const TerrainDisplayMaterialInfo&
TerrainDisplayMaterials::Info(TerrainDisplayMaterial material) noexcept {
    ROCKS_ASSERT(material < TerrainDisplayMaterial::Count);
    return DisplayMaterialInfos[static_cast<usize>(material)];
}

LinearColor TerrainDisplayMaterials::DensityColor(usize layerCount) noexcept {
    constexpr usize ColorCount = sizeof(DisplayDensityColors) / sizeof(DisplayDensityColors[0]);
    if (layerCount == 0) {
        return LinearColor(0.0f, 0.0f, 0.0f, 1.0f);
    }

    return DisplayDensityColors[(layerCount < ColorCount ? layerCount : ColorCount) - 1];
}

LinearColor TerrainDisplayMaterials::LodColor(usize lod, bool forced) noexcept {
    ROCKS_ASSERT(lod < LodColorCount);
    const LinearColor& color = DisplayLodColors[lod];
    const float scale = forced ? 1.0f : DisplayLodScale;
    return LinearColor(color.r * scale, color.g * scale, color.b * scale, 1.0f);
}

LinearColor TerrainDisplayMaterials::ComponentBrushColor(bool canPaint) noexcept {
    return canPaint ? LinearColor(0.1f, 0.55f, 1.0f, 1.0f) : LinearColor(1.0f, 0.05f, 0.02f, 1.0f);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
