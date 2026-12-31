#include "../Private/Rendering/VirtualTexturePageTexels.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/Test.h>

// 가상 텍스처의 페이지에 필요한 텍스처의 크기를 정하는 식의 시험이다(Docs/Design/TextureStreaming
// 5.10.6절).
using namespace rocks;

namespace rocks::virtual_texture_page_texels_tests_file {

constexpr AssetId PageTexture{Guid{0x5654505400000000ull, 1}};

// 타일이 기본값(긴 축 256개, 256 texel)이고 크기가 x × y × z cm인 볼륨이다.
render::RenderVirtualTextureVolumeDesc PageVolume(double x, double y, double z = 1000.0) noexcept {
    render::RenderVirtualTextureVolumeDesc desc;
    desc.texture = render::RenderVirtualTextureId{PageTexture};
    desc.localToWorld.scale = Vec3d(x, y, z);
    desc.order = 1;
    return desc;
}

bool IsNear(double value, double expected) noexcept {
    return math::Abs(value - expected) <= expected * 1.0e-9;
}

} // namespace rocks::virtual_texture_page_texels_tests_file

using namespace rocks::virtual_texture_page_texels_tests_file;

// 두 축 가운데 texel이 더 짧은 쪽이다. 짧은 축의 타일 수는 2의 제곱으로 맞추므로 축마다 다르다.
TEST(WorldIntegration_PageTexelLengthTakesTheShorterAxis) {
    const render::RenderVirtualTextureTileSettings settings;
    CHECK(IsNear(VirtualTexturePageTexelLength(PageVolume(20000.0, 20000.0), settings),
                 20000.0 / 65536.0));
    // 타일이 256 × 64다. 4000 ÷ 16384가 짧고, 6000 ÷ 16384는 길다.
    CHECK(IsNear(VirtualTexturePageTexelLength(PageVolume(20000.0, 4000.0), settings),
                 4000.0 / 16384.0));
    CHECK(IsNear(VirtualTexturePageTexelLength(PageVolume(4000.0, 20000.0), settings),
                 4000.0 / 16384.0));
    CHECK(IsNear(VirtualTexturePageTexelLength(PageVolume(20000.0, 6000.0), settings),
                 20000.0 / 65536.0));
}

// 에셋의 타일 수와 타일 크기, 볼륨의 그룹에 맞는 bias를 쓴다.
TEST(WorldIntegration_PageTexelLengthFollowsTiles) {
    render::RenderVirtualTextureTileSettings settings;
    settings.tileCountBias[0] = 1;
    settings.tileCountBias[2] = -2;
    render::RenderVirtualTextureVolumeDesc volume = PageVolume(20000.0, 20000.0);
    volume.values.tileCountLog2 = 6;
    volume.values.tileSize = VirtualTextureTileSize::Texels128;
    const double plain = 20000.0 / (64.0 * 128.0);
    CHECK(IsNear(VirtualTexturePageTexelLength(volume, settings), plain));
    volume.scalabilityGroup = 0;
    CHECK(IsNear(VirtualTexturePageTexelLength(volume, settings), plain / 2.0));
    volume.scalabilityGroup = 1;
    CHECK(IsNear(VirtualTexturePageTexelLength(volume, settings), plain));
    volume.scalabilityGroup = 2;
    CHECK(IsNear(VirtualTexturePageTexelLength(volume, settings), plain * 4.0));
}

// 가상 텍스처를 만들지 않는 볼륨은 0이다. Polyte에만 만드는 볼륨은 만드는 것으로 본다.
TEST(WorldIntegration_PageTexelLengthWithoutTexture) {
    render::RenderVirtualTextureTileSettings settings;
    for (const Vec3d& size : {Vec3d(0.0, 100.0, 100.0), Vec3d(100.0, -100.0, 100.0),
                              Vec3d(100.0, 100.0, 0.0), Vec3d(-1.0, -1.0, 1.0)}) {
        CHECK(VirtualTexturePageTexelLength(PageVolume(size.x, size.y, size.z), settings) == 0.0);
    }

    render::RenderVirtualTextureVolumeDesc volume = PageVolume(100.0, 100.0);
    volume.values.tileCountLog2 = VirtualTextureMaxTileCountLog2 + 1;
    CHECK(VirtualTexturePageTexelLength(volume, settings) == 0.0);
    volume = PageVolume(100.0, 100.0);
    volume.polyteOnly = true;
    CHECK(VirtualTexturePageTexelLength(volume, settings) > 0.0);
    settings.enabled = false;
    CHECK(VirtualTexturePageTexelLength(volume, settings) == 0.0);
}

// 볼륨의 Z축과 up이 이루는 각의 cos다. 뒤집혀도 같고, up이 0이면 1이다.
TEST(WorldIntegration_VirtualTextureTilt) {
    Transform volume;
    volume.scale = Vec3d(2.0, 3.0, 4.0);
    const Vec3d up(0.0, 0.0, 1.0);
    CHECK(IsNear(VirtualTextureTiltScale(volume, up), 1.0));
    CHECK(IsNear(VirtualTextureTiltScale(volume, Vec3d(0.0, 0.0, -1.0)), 1.0));
    volume.rotation = Quatd::FromUnitAxisAngle(Vec3d(1.0, 0.0, 0.0), math::Pi<double> / 3.0);
    CHECK(IsNear(VirtualTextureTiltScale(volume, up), 0.5));
    CHECK(VirtualTextureTiltScale(volume, Vec3d(0.0, 0.0, 0.0)) == 1.0);
    volume.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 1.0, 0.0), math::Pi<double> / 2.0);
    CHECK(VirtualTextureTiltScale(volume, up) < 1.0e-9);
}
