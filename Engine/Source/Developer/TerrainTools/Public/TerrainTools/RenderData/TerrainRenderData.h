#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <TerrainTools/RenderData/TerrainComponentTexels.h>
#include <TerrainTools/RenderData/TerrainHeightmapPlacement.h>
#include <TerrainTools/RenderData/TerrainMipKind.h>
#include <TerrainTools/RenderData/TerrainWeightmapComponentLayers.h>
#include <TerrainTools/RenderData/TerrainWeightmapTexture.h>

namespace rocks {

// 병합 결과에서 렌더 데이터를 만든다(Docs/Design/Terrain 2.4절 렌더 데이터 규칙, TN1d).
// 에디터는 메모리에 만들어 렌더러에 보내고 쿠커는 같은 함수로 쿠킹 bulk를 만든다.
// 같은 입력이면 늘 같은 byte다.
//
// texel byte 순서는 B·G·R·A(UE FColor)다. heightmap은 B = 법선 X, G = 높이 하위 8 bit, R = 높이
// 상위 8 bit, A = 법선 Y다.
//
// 사용 예(component 하나 → 공유 텍스처에 넣기, texture는 0으로 채운 사슬):
//   Array<uint8> component(allocator);
//   if (!component.TryResize(texels.MipChainByteSize())) { return ErrorCode::OutOfMemory; }
//   auto built = TerrainRenderData::BuildHeightmapMips(texels, heights, normalX, normalY,
//                                                      component.View());
//   if (!built) { return built.Error(); }
//   Array<double> deltas(allocator);
//   if (!deltas.TryResize(texels.MipToMipMaxDeltaCount())) { return ErrorCode::OutOfMemory; }
//   auto box = TerrainRenderData::ComputeHeightBounds(texels, component.View(), deltas.View());
//   auto copied = TerrainRenderData::CopyComponentMips(texels, component.View(), placement,
//                                                      textureSize, texture.View());
//
// 병행: 함수는 상태가 없다. 서로 다른 출력에는 여러 스레드에서 동시에 불러도 된다.
struct ROCKS_TERRAINTOOLS_API TerrainRenderData {
    // heightmap texel byte 자리다(B·G·R·A).
    static constexpr usize NormalXByte = 0;
    static constexpr usize HeightLowByte = 1;
    static constexpr usize HeightHighByte = 2;
    static constexpr usize NormalYByte = 3;

    // weightmap texel 하나의 channel 수(R·G·B·A)다.
    static constexpr int32 WeightChannelCount = TerrainWeightmapTexture::ChannelCount;

    // weightmap channel 0 – 3(R·G·B·A)의 byte 자리다(UE ChannelOffsets —
    // LandscapeEditInterface.cpp:31). channel이 0 – 3 밖이면 assert로 멈춘다(모든 빌드).
    static usize WeightChannelByte(int32 channel) noexcept;

    // component 정점 격자(행 우선, (componentSizeQuads + 1)²)의 병합 높이·법선 X·Y byte로 mip 0을
    // 채우고(subsection 경계 정점은 두 texel — 규칙 1) 나머지 mip을 만든다(규칙 3). mipChain은
    // texels.MipChainByteSize() byte다.
    // 실패: 무효 texels·평면 길이가 정점 수와 다름·mipChain 길이가 다름은
    // InvalidArgument(mipChain은 바뀌지 않는다).
    static Result<void> BuildHeightmapMips(const TerrainComponentTexels& texels,
                                           Span<const uint16> heights, Span<const uint8> normalX,
                                           Span<const uint8> normalY,
                                           Span<uint8> mipChain) noexcept;

    // weightmap 텍스처 한 장(TerrainWeightmapLayout::Textures의 값)의 mip 사슬을 만든다(규칙 5).
    // channel c(c < texture.channelsInUse)의 mip 0은 주인 component(components[componentIndex])의
    // 칠 layer 평면(layers[layerIndex])을 규칙 1 배치로 놓은 것이고, 쓰지 않는 channel은 0이다.
    // 나머지 mip은 GenerateMips(Weightmap)다. components는 배치를 만든 입력 그대로다. mipChain은
    // texels.MipChainByteSize() byte다. 사용 예는 TerrainWeightmapLayout.h에 있다(배치를 만든 뒤
    // Textures()마다 부른다).
    // 수명: texture·components·평면은 호출 동안만 빌려 보고, 결과는 mipChain에만 쓴다.
    // 실패: 무효 texels·channelsInUse가 0 – 4 밖·쓰는 channel의 주인 번호가 입력 밖·쓰지 않는
    // channel에 주인이 있음·평면 길이가 정점 수와 다름·mipChain 길이가 다름은
    // InvalidArgument(mipChain은 바뀌지 않는다).
    static Result<void> BuildWeightmapMips(const TerrainComponentTexels& texels,
                                           const TerrainWeightmapTexture& texture,
                                           Span<const TerrainWeightmapComponentLayers> components,
                                           Span<uint8> mipChain) noexcept;

    // weightmap 사슬 mip 0의 channel 하나에 weight 평면을 규칙 1 배치로 쓴다. 다른 channel과 나머지
    // mip은 그대로다. 바뀐 channel을 모두 쓴 뒤 GenerateMips(Weightmap)를 한 번 부른다(여러
    // component가 나누는 텍스처의 한 몫만 고칠 때 쓴다).
    // 실패: 무효 texels·channel이 0 – 3 밖·평면 길이가 정점 수와 다름·mipChain 길이가 다름은
    // InvalidArgument(mipChain은 바뀌지 않는다).
    static Result<void> WriteWeightmapChannel(const TerrainComponentTexels& texels, int32 channel,
                                              Span<const uint8> weights,
                                              Span<uint8> mipChain) noexcept;

    // mip 0이 채워진 사슬에서 mip 1 – M − 1을 만든다(UE GenerateMipsPS — subsection 안 2×2 표본,
    // 경계 texel은 경계 줄 샘플만, 마지막 mip은 넷 모두 — 규칙 3). mip 0은 읽기만 한다.
    // 실패: 무효 texels·알 수 없는 kind·mipChain 길이가 다름은 InvalidArgument.
    static Result<void> GenerateMips(const TerrainComponentTexels& texels, TerrainMipKind kind,
                                     Span<uint8> mipChain) noexcept;

    // heightmap mip 사슬에서 cachedLocalBox(규칙 7 — X·Y 0 – componentSizeQuads, Z는 mip 0 로컬
    // 높이 최소·최대, 같으면 ±1)를 돌려주고 mipToMipMaxDeltas(규칙 8)를 쓴다. mipToMipMaxDeltas는
    // texels.MipToMipMaxDeltaCount()개이고 자리는 texels.MipToMipMaxDeltaIndex다.
    // 전제: 사슬은 BuildHeightmapMips 출력이다(subsection 경계 texel 쌍이 같은 값 — UE는 정점
    // 좌표로 읽으므로 이 전제에서만 같은 값이 나온다).
    // 실패: 무효 texels·사슬 길이·mipToMipMaxDeltas 길이가 다름은 InvalidArgument
    // (출력은 바뀌지 않는다).
    static Result<Box<double>> ComputeHeightBounds(const TerrainComponentTexels& texels,
                                                   Span<const uint8> heightmapMipChain,
                                                   Span<double> mipToMipMaxDeltas) noexcept;

    // heightmap mip 사슬의 mip 0에서 높이 묶음마다 local 높이의 (최소, 최대)를 쓴다(가장자리 정점
    // 포함 — 배치는 RenderData/TerrainHeightBlocks.h, Docs/Design/Renderer 45.2.12절). 높이가 모두
    // 같아도 넓히지 않는다. heightBlocks는 texels.HeightBlockCount()개다.
    // 실패: 무효 texels·사슬 길이·heightBlocks 길이가 다름은 InvalidArgument(출력은 바뀌지 않는다).
    static Result<void> ComputeHeightBlocks(const TerrainComponentTexels& texels,
                                            Span<const uint8> heightmapMipChain,
                                            Span<Vec2> heightBlocks) noexcept;

    // 공유 텍스처(mip 0 크기 textureSize, mip mipCount개)의 mip 사슬 byte 수와 mip 시작 byte다.
    // 크기는 TerrainHeightmapSharing::TextureSize 값(양의 2의 거듭제곱)이고 mip은 0 이상, 마지막
    // mip 크기는 1 이상이어야 한다(각 mip 크기 = textureSize >> mip). 어기면 assert로 멈춘다.
    static usize TextureMipChainByteSize(IntVec2 textureSize, int32 mipCount) noexcept;
    static usize TextureMipByteOffset(IntVec2 textureSize, int32 mip) noexcept;

    // component mip 사슬을 공유 텍스처 사슬의 자리(placement.texelOffset >> mip)에 mip마다
    // 복사한다. 다른 자리 byte는 건드리지 않는다. 규칙 4의 "component가 없는 자리는 0"은 호출자가
    // 지킨다: 텍스처 사슬을 0으로 채운 뒤(Array::TryResize는 0으로 채운다) 묶음의 component마다
    // 부른다. 실패: 무효 texels·component 사슬 길이·텍스처 사슬
    // 길이(TextureMipChainByteSize(textureSize, M))가 다름·textureSize가 2의 거듭제곱이
    // 아님·오프셋이 T의 배수가 아니거나 영역이 텍스처 밖은 InvalidArgument(텍스처는 바뀌지 않는다).
    static Result<void> CopyComponentMips(const TerrainComponentTexels& texels,
                                          Span<const uint8> componentMipChain,
                                          const TerrainHeightmapPlacement& placement,
                                          IntVec2 textureSize,
                                          Span<uint8> textureMipChain) noexcept;
};

} // namespace rocks
