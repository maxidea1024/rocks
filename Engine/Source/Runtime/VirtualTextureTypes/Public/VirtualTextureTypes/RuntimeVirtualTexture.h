#pragma once

#include <AssetRuntime/Package.h>
#include <Base/Types.h>
#include <Core/Math/Vector4.h>
#include <Meta/Annotations.h>
#include <RenderData/RuntimeVirtualTextureValues.h>
#include <RenderData/VirtualTextureEnums.h>

// 런타임 가상 텍스처 에셋이다(Docs/Design/VirtualTexture 5.1절, UE 5.8 URuntimeVirtualTexture).
// 픽셀은 없고 설정만 있다. 물체와 지형이 자기 머티리얼의 결과를 여기에 그리고, 다른 머티리얼이
// 읽는다. 세계의 어디를 덮는지는 VirtualTextureVolumeComponent가 정한다.
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. Values의 결과는 값 타입이다.
namespace rocks {

ROCKS_CLASS(ScriptType)
class ROCKS_VIRTUALTEXTURETYPES_API RuntimeVirtualTexture final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit RuntimeVirtualTexture(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 긴 축의 타일 수(log2)다. 짧은 축은 볼륨의 가로세로 비로 정한다.
    ROCKS_PROPERTY(Edit, Category = "Size", Max = 12, DisplayName = "Tile Count (log2)",
                   Help = "Number of tiles along the longest side of the volume, as a power of "
                          "two. The shorter side follows the aspect ratio of the volume.")
    uint32 tileCountLog2 = 8;
    ROCKS_PROPERTY(Edit, Category = "Size", Help = "Texels along each side of a tile.")
    VirtualTextureTileSize tileSize = VirtualTextureTileSize::Texels256;
    ROCKS_PROPERTY(Edit, Category = "Size",
                   Help = "Border texels around each tile. A wider border allows more anisotropic "
                          "filtering.")
    VirtualTextureTileBorder tileBorder = VirtualTextureTileBorder::Texels4;

    ROCKS_PROPERTY(Edit, Category = "Layout",
                   Help = "The material attributes the virtual texture stores.")
    VirtualTextureContent content = VirtualTextureContent::BaseColorNormalSpecular;
    ROCKS_PROPERTY(Edit, Category = "Layout",
                   Help = "Store tiles in block compressed formats. Turn off only to compare "
                          "quality.")
    bool compressTextures = true;
    ROCKS_PROPERTY(Edit, Category = "Layout", Advanced, Max = 5,
                   Help = "Number of the coarsest levels to leave out. This lowers the peak update "
                          "cost and makes shimmering in the distance more likely.")
    uint32 removeLowMips = 0;
    ROCKS_PROPERTY(Edit, Category = "Layout", Advanced,
                   Help = "Clear a tile before drawing into it. Turn off only when the primitives "
                          "always cover the whole volume.")
    bool clearTextures = true;
    ROCKS_PROPERTY(Edit, Category = "Layout", Advanced,
                   Help = "Keep redrawing tiles that are already in use, a few each frame.")
    bool continuousUpdate = false;

    ROCKS_PROPERTY(Edit, Category = "Performance",
                   EnableIf = "content == VirtualTextureContent::BaseColorNormalRoughness && "
                              "compressTextures",
                   Help = "Store both layers as 16-bit color instead of compressing them.")
    bool useLowQualityCompression = false;
    ROCKS_PROPERTY(Edit, Category = "Performance", Advanced, InlineToggle)
    bool useCustomPriority = false;
    // 끄면 종류가 정한다(RuntimeVirtualTexturePriority).
    ROCKS_PROPERTY(Edit, Category = "Performance", Advanced, EnableIf = "useCustomPriority",
                   Help = "Priority of this texture when several virtual textures wait for tiles.")
    VirtualTexturePriority customPriority = VirtualTexturePriority::Normal;

    // 이 가상 텍스처에 그리는 머티리얼이 읽는다(RuntimeVirtualTextureCustomData 노드).
    ROCKS_PROPERTY(Edit, Category = "Settings",
                   Help = "Custom value that materials drawing into this virtual texture can read.")
    Vec4 customMaterialData{0.0f, 0.0f, 0.0f, 0.0f};

    // 필드의 사본이다. 값을 검사하지 않는다(CheckRuntimeVirtualTexture).
    //
    // 사용 예:
    //   const RuntimeVirtualTextureValues values = texture.Values();
    //   const IntVec2 tiles = RuntimeVirtualTextureTiles(values, 20000.0, 5000.0);   // (256, 64)
    RuntimeVirtualTextureValues Values() const noexcept;
};

} // namespace rocks
