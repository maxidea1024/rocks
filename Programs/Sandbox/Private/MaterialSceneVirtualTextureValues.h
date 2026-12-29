#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <RenderData/ViewDesc.h>

// 장면 VT의 배치와 기대값이다(Docs/Design/VirtualTexture 7.9절). 렌더러를 쓰지 않고
// TestContent/Sources/VirtualTexture/make_virtual_texture.py의 식을 따로 계산한다.
namespace sandbox {

inline constexpr rocks::uint32 VirtualTextureColumns = 5;
inline constexpr rocks::uint32 VirtualTextureRows = 4;
inline constexpr rocks::uint32 VirtualTextureCellCount = VirtualTextureColumns * VirtualTextureRows;
inline constexpr rocks::uint32 VirtualTextureKindCount = 8;

// 칸의 번호다. 0–7은 VirtualTextureContent의 순서다.
enum class VirtualTextureCell : rocks::uint32 {
    FirstKind = 0,
    WrongKind = VirtualTextureKindCount,
    NoVolume,
    Masked,
    Translucent,
    VolumeLit,
    Decal,
    VertexHeight,
    MipAutomatic,
    MipLevel,
    MipBias,
    DerivativeUv,
    DerivativeWorld,
    Count
};
static_assert(static_cast<rocks::uint32>(VirtualTextureCell::Count) == VirtualTextureCellCount,
              "every cell of the grid has a plate");

// 장면의 가운데(cm)와 크기다.
inline constexpr rocks::Vec3d VirtualTextureSceneCenter(384000.0, -512000.0, 50.0);
inline constexpr double VirtualTexturePlateSize = 400.0;
inline constexpr double VirtualTextureCellPitch = 440.0;
// 화면 픽셀 하나의 크기다.
inline constexpr double VirtualTexturePixelSize = 4.0;
// 쓰는 판은 읽는 판보다 이만큼 낮다.
inline constexpr double VirtualTextureWriterDepth = 10.0;
// 색만 섞는 얼룩의 폭이다(판의 폭에 대한 비율).
inline constexpr double VirtualTextureStampWidth = 0.4;

// 화면을 확인하는 때의 상태다.
struct VirtualTextureStage {
    const char* name = "";
    // 거짓이면 가상 텍스처를 쓰지 않는다.
    bool isEnabled = true;
    bool isCompressed = false;
    // 얼룩의 가운데 u다. 0이면 얼룩이 없다.
    double stamp = 0.0;
    // Lit이거나 가상 텍스처의 보기 모드다(9.1.5절).
    rocks::render::RenderViewMode viewMode = rocks::render::RenderViewMode::Lit;
};

// 칸의 가운데(읽는 판의 자리)다. 행은 화면의 위에서, 열은 왼쪽에서 센다.
rocks::Vec3d VirtualTextureCellCenter(rocks::uint32 cell) noexcept;

// 칸 0–7의 볼륨이 도는 각이다.
rocks::Quatd VirtualTextureVolumeRotation(rocks::uint32 kind) noexcept;

// 화면에서 (u, v)의 자리에 보여야 할 장면 색이다. u와 v는 판의 월드 X와 Y이고 0..1이다. 거짓이면
// 값이 끊기는 자리라 견주지 않는다.
bool ExpectVirtualTexturePixel(const VirtualTextureStage& stage, rocks::uint32 cell, double u,
                               double v, double (&out)[3]) noexcept;

// Virtual Texture Pages에서 페이지의 경계선에 보여야 할 색이다. 이 칸에 선이 없으면 거짓이다.
bool ExpectVirtualTextureBorder(const VirtualTextureStage& stage, rocks::uint32 cell,
                                double (&out)[3]) noexcept;

// 이 칸에서 허용하는 차이다.
double VirtualTextureTolerance(const VirtualTextureStage& stage, rocks::uint32 cell) noexcept;

} // namespace sandbox
