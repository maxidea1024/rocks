#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector4.h>
#include <RenderData/VirtualTextureEnums.h>

// 런타임 가상 텍스처 에셋의 값과 크기 계산이다(Docs/Design/VirtualTexture 5.1절). 에셋, 에디터,
// 렌더러가 같은 함수로 센다. 모두 값 타입과 순수 함수라 아무 스레드에서나 쓴다.
namespace rocks {

// 긴 축의 타일 수(log2)의 상한이다. 페이지 테이블의 한 변 4096칸이다.
inline constexpr uint32 VirtualTextureMaxTileCountLog2 = 12;
// adaptive인 것의 상한이다. 페이지 테이블을 칸으로 나누어 필요한 곳만 둔다(11장).
inline constexpr uint32 VirtualTextureMaxAdaptiveTileCountLog2 = 20;
// 빼는 거친 level 수의 상한이다.
inline constexpr uint32 VirtualTextureMaxRemovedLowMips = 5;

// 에셋 RuntimeVirtualTexture의 필드 사본이다(객체를 빌리지 않는다). 뜻과 기본값은 에셋과 같다.
struct RuntimeVirtualTextureValues {
    VirtualTextureContent content = VirtualTextureContent::BaseColorNormalSpecular;
    // 긴 축의 타일 수(log2)다.
    uint32 tileCountLog2 = 8;
    // 긴 축이 2^11개 이상이면 페이지 테이블을 칸으로 나눈다. 읽는 머티리얼의 셰이더가 달라진다.
    bool isAdaptive = false;
    VirtualTextureTileSize tileSize = VirtualTextureTileSize::Texels256;
    VirtualTextureTileBorder tileBorder = VirtualTextureTileBorder::Texels4;
    uint32 removeLowMips = 0;
    bool continuousUpdate = false;
    bool compressTextures = true;
    // BaseColorNormalRoughness에서만 쓴다.
    bool useLowQualityCompression = false;
    bool clearTextures = true;
    bool useCustomPriority = false;
    VirtualTexturePriority customPriority = VirtualTexturePriority::Normal;
    // 이 가상 텍스처에 그리는 머티리얼이 읽는 값이다.
    Vec4 customMaterialData{0.0f, 0.0f, 0.0f, 0.0f};

    bool operator==(const RuntimeVirtualTextureValues&) const noexcept = default;
};

// 값으로 가상 텍스처를 만들 수 없는 까닭이다.
enum class RuntimeVirtualTextureIssue : uint8 {
    None,
    // tileCountLog2나 removeLowMips가 상한을 넘는다.
    Range,
    // 목록에 없는 열거 값이다.
    Value,
    // customMaterialData가 유한하지 않다.
    CustomData,
};

// tileCountLog2의 상한이다.
ROCKS_RENDERDATA_API uint32
RuntimeVirtualTextureMaxTileCountLog2(const RuntimeVirtualTextureValues& values) noexcept;

// adaptive인 가상 텍스처의 칸 하나가 맡는 level 수다(11.2절). 칸의 한 변은 level 0의 타일
// 2^(이 값)개다. 0이면 칸으로 나누지 않는다. tiles는 축마다 2의 제곱이다.
ROCKS_RENDERDATA_API uint32 AdaptiveVirtualTextureCellLevels(IntVec2 tiles) noexcept;

// 진단에 쓰는 이름이다("Range" 등).
ROCKS_RENDERDATA_API const char*
RuntimeVirtualTextureIssueName(RuntimeVirtualTextureIssue issue) noexcept;

// values로 가상 텍스처를 만들 수 있는지 본다. 까닭이 여럿이면 enum 순서로 첫 번째다.
//
// 사용 예:
//   if (CheckRuntimeVirtualTexture(values) != RuntimeVirtualTextureIssue::None) {
//       return Result<void>::Failure(ErrorCode::InvalidArgument);
//   }
ROCKS_RENDERDATA_API RuntimeVirtualTextureIssue
CheckRuntimeVirtualTexture(const RuntimeVirtualTextureValues& values) noexcept;

// 축마다의 타일 수다(x = U, y = V — 2의 제곱). 긴 축이 2^(tileCountLog2 + countBias)이고(지수를 0과
// 상한 사이로 자른다) 짧은 축은 볼륨의 가로세로 비에 가장 가까운 2의 제곱이다. volumeSizeX와 Y는
// 볼륨의 크기(cm)이고 부호를 보지 않는다. 0에 가까우면 0.0001로 본다.
//
// 예: 기본값(256칸)에 200 m × 50 m 볼륨이면 (256, 64)다.
ROCKS_RENDERDATA_API IntVec2 RuntimeVirtualTextureTiles(const RuntimeVirtualTextureValues& values,
                                                        double volumeSizeX, double volumeSizeY,
                                                        int32 countBias = 0) noexcept;

// 가장 거친 level의 번호다. 전체가 한 타일이 되는 level에서 removeLowMips를 뺀다(0보다 작아지지
// 않는다). 칸으로 나누는 것은 칸 전체가 한 타일인 level보다 작아지지 않는다. tiles는
// RuntimeVirtualTextureTiles의 결과다.
ROCKS_RENDERDATA_API uint32 RuntimeVirtualTextureMaxLevel(const RuntimeVirtualTextureValues& values,
                                                          IntVec2 tiles) noexcept;

// 페이지를 만드는 우선순위다. useCustomPriority가 꺼졌으면 종류가 정한다: 색은 High, Mask4는
// BelowNormal, 높이는 Low, 변위는 Lower다.
ROCKS_RENDERDATA_API VirtualTexturePriority
RuntimeVirtualTexturePriority(const RuntimeVirtualTextureValues& values) noexcept;

// 진단에 쓰는 이름이다("BaseColor" 등). 목록에 없는 종류면 "Unknown"이다.
ROCKS_RENDERDATA_API const char* VirtualTextureContentName(VirtualTextureContent content) noexcept;

// 종류의 layer 수(1–3)다. 목록에 없는 종류면 0이다.
ROCKS_RENDERDATA_API uint32 RuntimeVirtualTextureLayerCount(VirtualTextureContent content) noexcept;

} // namespace rocks
