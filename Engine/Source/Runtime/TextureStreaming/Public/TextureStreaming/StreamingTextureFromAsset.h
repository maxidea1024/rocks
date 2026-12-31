#pragma once

#include <TextureStreaming/StreamingTextureDesc.h>
#include <TextureStreaming/TextureGroupLimits.h>

namespace rocks {
class Texture;
struct TextureStreamingMeta;
} // namespace rocks

namespace rocks::streaming {

// 에셋을 desc로 바꿀 때 에셋 밖에서 정하는 값이다.
struct StreamingTextureOptions {
    // 텍스처 내용의 판이다(StreamingTextureDesc::revision).
    uint64 revision = 0;
    // 패키지의 선택 payload를 지금 읽을 수 있는지다.
    bool optionalMipsAvailable = false;
    // 시네마틱 mip을 쓰는 텍스처인지다. 강제 상주와 함께일 때만 듣는다.
    bool useCinematicMips = false;
    // 크기 계수다. 라이트맵과 섀도맵 그룹은 둘 가운데 작은 값을 쓴다(UE 기본 0.2).
    float assetScale = DefaultStreamingAssetScale;
    float lightmapScale = 0.2f;
    float shadowmapScale = 0.2f;
};

// texture를 스트리밍할 수 있는지다(Docs/Design/TextureStreaming 4.3절). 거짓이면 모든 mip을
// 상주시킨다. 다음은 스트리밍하지 않는다:
// - neverStream을 켠 것, UI 그룹, 가상 텍스처, CPU에만 두는 것, 첫 mip만 쓰는 것(OnlyFirstMip)
// - mip이 1개이거나 상주 꼬리가 전체인 것
// - Cube와 Cube 배열, 그리고 어느 변이든 2의 거듭제곱이 아닌 것(볼륨은 깊이도 본다)
// - 아직 쿠킹 데이터가 없는 것
ROCKS_TEXTURESTREAMING_API bool IsStreamingTexture(const Texture& texture) noexcept;

// texture의 쿠킹 메타와 저장 설정으로 desc를 만든다. mip 크기는 쿠킹 바이트의 합이다. 장치 할당
// 크기로 바꾸려면 돌려받은 desc의 mipBytes를 고친다. 등급이 정하는 값(mipBias, groupMaxMips,
// globalMipBias)은 0이다. MakeTextureGroupLimits와 SelectTextureMipLimit으로 정한다.
//
//   if (IsStreamingTexture(texture)) {
//       auto desc = MakeStreamingTextureDesc(texture, {.revision = revision});
//       if (desc) {
//           auto handle = planner.AddTexture(desc.Value(), tailMips);
//       }
//   }
//
// 오류: 스트리밍하지 않는 텍스처와 규칙에 맞지 않는 options는 InvalidArgument, 앞뒤가 맞지 않는
// 쿠킹 메타(mip 목록의 수, 상주 꼬리, 선택 mip 수)는 CorruptData, mip이 MaxStreamingMips보다 많으면
// Unsupported다.
ROCKS_TEXTURESTREAMING_API Result<StreamingTextureDesc>
MakeStreamingTextureDesc(const Texture& texture,
                         const StreamingTextureOptions& options = {}) noexcept;

// 쿠킹이 적은 그룹의 등급별 값이다. 메모리 등급의 bias에서 쿠킹이 이미 뺀 lodBias는 덜어 낸다.
// Smallest에 값이 없으면 Smaller의 값을 쓴다.
ROCKS_TEXTURESTREAMING_API TextureGroupLimits
MakeTextureGroupLimits(const TextureStreamingMeta& meta) noexcept;

// 스트리밍하지 않는 텍스처를 장치에 만들 때 건너뛸 위쪽 mip의 수다(Docs/Design/TextureStreaming
// 5.10.2절). 만든 뒤에는 바꿀 수 없으므로 실행 중에 바뀌는 levels.quality는 보지 않는다. UI 그룹과
// mip이 하나인 텍스처는 0이다. levels는 범위 안이어야 한다.
ROCKS_TEXTURESTREAMING_API uint32 TopMipsToSkip(const Texture& texture,
                                                const TextureGroupLevels& levels) noexcept;

} // namespace rocks::streaming
