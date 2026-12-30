#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Terrain/Render/TerrainPackedTextureInfo.h>

namespace rocks {

// 지형 heightmap과 weightmap의 mip 사슬을 무손실로 압축하고 푼다(Docs/Design/Terrain 9.7.2절).
// 쿠킹이 압축해 레벨 패키지에 싣고, 쿠킹한 게임은 렌더러에 올릴 때 푼다. 같은 입력은 늘 같은
// byte다.
//
// 사용 예:
//   const TerrainPackedTextureInfo info{TerrainPackedTextureKind::Heightmap, IntVec2(128, 128), 7};
//   Array<uint8> packed(allocator);
//   if (auto done = TerrainTextureCodec::TryPack(info, chain.View(), packed); !done) { ... }
//   Array<uint8> unpacked(allocator);
//   if (auto done = TerrainTextureCodec::TryUnpack(packed.View(), unpacked); !done) { ... }
//   // unpacked는 chain과 같다.
struct ROCKS_TERRAIN_API TerrainTextureCodec {
    // 압축 결과의 판이다. 같은 입력에 다른 byte가 나오게 고치면 올린다(쿠킹 키에 든다).
    static constexpr uint32 Version = 1;

    // 텍스처 한 변 texel 수의 상한이다. 손상된 헤더가 큰 할당을 부르지 않게 한다.
    static constexpr int32 MaxSide = 8192;

    // chain(mip 0부터 이은 BGRA8 — TerrainRenderTexture::MipChainByteSize byte)을 압축해 out 끝에
    // 덧붙인다. 오류: 크기나 mip 수가 범위 밖, 알 수 없는 종류, byte 수가 다름
    // InvalidArgument(out은 그대로), 할당 실패 OutOfMemory(out 끝에 일부가 남을 수 있다).
    static Result<void> TryPack(const TerrainPackedTextureInfo& info, Span<const uint8> chain,
                                Array<uint8>& out) noexcept;

    // 헤더만 읽는다. 압축을 풀기 전에 기대한 텍스처인지 볼 때 쓴다. packed는 텍스처 하나의 byte
    // 전체다. 오류: 잘림, 모르는 값, 크기 범위 밖, 헤더에 적은 길이와 다름 CorruptData.
    static Result<TerrainPackedTextureInfo> ReadInfo(Span<const uint8> packed) noexcept;

    // 풀어서 chain을 바꾼다. 오류: ReadInfo의 오류, 압축 byte 손상 CorruptData, 할당 실패
    // OutOfMemory. 실패하면 chain은 비어 있다.
    static Result<void> TryUnpack(Span<const uint8> packed, Array<uint8>& chain) noexcept;
};

} // namespace rocks
