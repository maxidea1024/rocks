// 지형 텍스처의 무손실 압축 시험이다(Docs/Design/Terrain 9.7.2절 TN12a1): 여러 크기의 왕복,
// 지형다운 값이 줄어듦, 줄지 않는 값은 원본, 같은 입력에 같은 byte, 손상 거부, 압축한 렌더 텍스처의
// 수명.
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Terrain/Render/TerrainRenderTexture.h>
#include <Terrain/Render/TerrainTextureCodec.h>
#include <Terrain/TerrainAllocator.h>
#include <TestSupport/Test.h>

#include "TerrainRenderSendScene.h"

#include <Base/InitializerList.h>

namespace rocks::test::terrain_texture_codec_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr usize CodecTexelBytes = TerrainRenderTexture::BytesPerTexel;
// 헤더의 자리다(TerrainTextureCodec.cpp).
constexpr usize CodecStorageByte = 2;
constexpr usize CodecReservedByte = 3;
constexpr usize CodecWidthByte = 4;
constexpr usize CodecHeaderBytes = 16;

struct CodecRandom {
    uint32 state = 0x9e3779b9u;

    uint8 Byte() noexcept {
        state = state * 1664525u + 1013904223u;
        return static_cast<uint8>(state >> 24);
    }
};

TerrainPackedTextureInfo CodecInfo(TerrainPackedTextureKind kind, IntVec2 size,
                                   int32 mips) noexcept {
    TerrainPackedTextureInfo info;
    info.kind = kind;
    info.size = size;
    info.mipCount = mips;
    return info;
}

// 아무 byte나 든 사슬이다. 전처리의 넘침(mod 2^16, mod 2^8)을 모두 지난다.
void CodecFillNoise(const TerrainPackedTextureInfo& info, Array<uint8>& chain) noexcept {
    REQUIRE(chain.TryResize(TerrainRenderTexture::MipChainByteSize(info.size, info.mipCount)));
    CodecRandom random;
    for (usize index = 0; index < chain.Size(); ++index) {
        chain[index] = random.Byte();
    }
}

// 비탈과 잔 요철이 있는 heightmap 사슬이다.
void CodecFillSlope(const TerrainPackedTextureInfo& info, Array<uint8>& chain) noexcept {
    REQUIRE(chain.TryResize(TerrainRenderTexture::MipChainByteSize(info.size, info.mipCount)));
    CodecRandom random;
    usize offset = 0;
    for (int32 mip = 0; mip < info.mipCount; ++mip) {
        for (int32 y = 0; y < info.size.y >> mip; ++y) {
            for (int32 x = 0; x < info.size.x >> mip; ++x) {
                const uint32 height = 32000u + static_cast<uint32>(x * 90 + y * 37) +
                                      static_cast<uint32>(random.Byte() & 3u);
                chain[offset + 0] = static_cast<uint8>(120 + (x & 3));
                chain[offset + 1] = static_cast<uint8>(height);
                chain[offset + 2] = static_cast<uint8>(height >> 8);
                chain[offset + 3] = static_cast<uint8>(130 + (y & 3));
                offset += CodecTexelBytes;
            }
        }
    }
}

bool CodecSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

void CodecCheckRoundTrip(const TerrainPackedTextureInfo& info, const Array<uint8>& chain) noexcept {
    Array<uint8> packed(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), packed));
    auto read = TerrainTextureCodec::ReadInfo(packed.View());
    REQUIRE(read);
    CHECK(read.Value() == info);
    Array<uint8> unpacked(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryUnpack(packed.View(), unpacked));
    CHECK(CodecSameBytes(unpacked.View(), chain.View()));
}

// 손상된 byte는 헤더 읽기가 아니면 풀기에서 드러나고 앞 내용을 남기지 않는다.
void CodecCheckCorrupt(Span<const uint8> packed) noexcept {
    Array<uint8> chain(TerrainAllocator());
    REQUIRE(chain.TryResize(8));
    auto unpacked = TerrainTextureCodec::TryUnpack(packed, chain);
    CHECK(!unpacked && unpacked.Error() == ErrorCode::CorruptData);
    CHECK(chain.IsEmpty());
}

} // namespace

TEST(Terrain_TextureCodecRoundTrips) {
    constexpr IntVec2 Sizes[] = {IntVec2(1, 1), IntVec2(8, 8), IntVec2(16, 8), IntVec2(4, 32),
                                 IntVec2(128, 128)};
    for (const TerrainPackedTextureKind kind :
         {TerrainPackedTextureKind::Heightmap, TerrainPackedTextureKind::Weightmap}) {
        for (const IntVec2 size : Sizes) {
            const int32 shortSide = size.x < size.y ? size.x : size.y;
            for (int32 mips = 1; (shortSide >> (mips - 1)) >= 1; ++mips) {
                const TerrainPackedTextureInfo info = CodecInfo(kind, size, mips);
                Array<uint8> chain(TerrainAllocator());
                CodecFillNoise(info, chain);
                CodecCheckRoundTrip(info, chain);
                CodecFillSlope(info, chain);
                CodecCheckRoundTrip(info, chain);
            }
        }
    }
}

// 지형다운 높이는 전처리가 절반 아래로 줄이고, 잡음은 원본 크기에 헤더만 더한다.
TEST(Terrain_TextureCodecSizes) {
    const TerrainPackedTextureInfo info =
        CodecInfo(TerrainPackedTextureKind::Heightmap, IntVec2(128, 128), 7);
    Array<uint8> chain(TerrainAllocator());
    CodecFillSlope(info, chain);
    Array<uint8> heights(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), heights));
    CHECK(heights.Size() < chain.Size() / 2);
    TerrainPackedTextureInfo weights = info;
    weights.kind = TerrainPackedTextureKind::Weightmap;
    Array<uint8> plain(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(weights, chain.View(), plain));
    CHECK(heights.Size() < plain.Size());

    CodecFillNoise(info, chain);
    Array<uint8> noise(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), noise));
    CHECK(noise.Size() == chain.Size() + CodecHeaderBytes);
}

// 같은 입력은 같은 byte이고 out의 앞 내용은 그대로다.
TEST(Terrain_TextureCodecAppendsSameBytes) {
    const TerrainPackedTextureInfo info =
        CodecInfo(TerrainPackedTextureKind::Heightmap, IntVec2(32, 32), 5);
    Array<uint8> chain(TerrainAllocator());
    CodecFillSlope(info, chain);
    Array<uint8> first(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), first));
    Array<uint8> second(TerrainAllocator());
    REQUIRE(second.TryPushBack(42));
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), second));
    CHECK(second[0] == 42);
    CHECK(CodecSameBytes(second.View().Slice(1, second.Size() - 1), first.View()));
}

TEST(Terrain_TextureCodecRejectsArguments) {
    const TerrainPackedTextureInfo info =
        CodecInfo(TerrainPackedTextureKind::Heightmap, IntVec2(8, 8), 4);
    Array<uint8> chain(TerrainAllocator());
    CodecFillNoise(info, chain);
    Array<uint8> out(TerrainAllocator());
    const auto rejects = [&](const TerrainPackedTextureInfo& bad) noexcept {
        auto packed = TerrainTextureCodec::TryPack(bad, chain.View(), out);
        CHECK(!packed && packed.Error() == ErrorCode::InvalidArgument);
        CHECK(out.IsEmpty());
    };
    rejects(CodecInfo(info.kind, info.size, 3));
    rejects(CodecInfo(info.kind, info.size, 0));
    rejects(CodecInfo(info.kind, info.size, 5));
    rejects(CodecInfo(info.kind, IntVec2(0, 8), 1));
    rejects(CodecInfo(info.kind, IntVec2(TerrainTextureCodec::MaxSide + 1, 1), 1));
    rejects(CodecInfo(static_cast<TerrainPackedTextureKind>(3), info.size, info.mipCount));
}

TEST(Terrain_TextureCodecRejectsCorruptBytes) {
    const TerrainPackedTextureInfo info =
        CodecInfo(TerrainPackedTextureKind::Heightmap, IntVec2(32, 32), 5);
    Array<uint8> chain(TerrainAllocator());
    CodecFillSlope(info, chain);
    Array<uint8> packed(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), packed));

    // 어디서 잘려도, 뒤에 byte가 남아도 안 된다.
    for (usize size = 0; size < packed.Size(); size += size < CodecHeaderBytes ? 1 : 97) {
        CodecCheckCorrupt(packed.View().Slice(0, size));
    }

    REQUIRE(packed.TryPushBack(0));
    CodecCheckCorrupt(packed.View());
    REQUIRE(packed.TryPopBack());

    const auto withByte = [&](usize at, uint8 value) noexcept {
        const uint8 old = packed[at];
        packed[at] = value;
        CodecCheckCorrupt(packed.View());
        packed[at] = old;
    };
    withByte(0, 0);
    withByte(0, 3);
    withByte(1, 0);
    withByte(1, 7);
    withByte(CodecStorageByte, 0);
    withByte(CodecStorageByte, 2);
    withByte(CodecReservedByte, 1);
    withByte(CodecWidthByte, 31);
    withByte(CodecWidthByte + 3, 0x80);
    // 압축 내용의 첫 byte는 Zstd 마커다.
    withByte(CodecHeaderBytes, static_cast<uint8>(packed[CodecHeaderBytes] ^ 0xffu));
    CodecCheckRoundTrip(info, chain);
}

// 압축한 텍스처는 올릴 때마다 풀어 같은 내용을 내고, 값을 고치는 부름은 거부한다.
TEST(Terrain_PackedRenderTextureUploads) {
    const TerrainPackedTextureInfo info =
        CodecInfo(TerrainPackedTextureKind::Heightmap, IntVec2(32, 32), 5);
    Array<uint8> chain(TerrainAllocator());
    CodecFillSlope(info, chain);
    Array<uint8> packed(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), packed));
    const usize packedBytes = packed.Size();
    auto made = TerrainRenderTexture::CreatePacked(Move(packed));
    REQUIRE(made);
    TerrainRenderTexture& texture = *made.Value();
    CHECK(texture.IsPacked() && texture.MipChain().IsEmpty());
    CHECK(texture.StoredByteCount() == packedBytes);
    CHECK(texture.Size() == info.size && texture.MipCount() == info.mipCount);
    Array<uint8> copy(TerrainAllocator());
    REQUIRE(texture.CopyMipChain(copy));
    CHECK(CodecSameBytes(copy.View(), chain.View()));

    SendFakeScene scene;
    CHECK(texture.Acquire(scene).Error() == ErrorCode::NotReady);
    scene.Connect();
    // 놓았다 다시 쓰기, 연결이 바뀐 뒤 다시 쓰기에 디스크도 풀어 둔 사슬도 필요 없다.
    for (int32 round = 0; round < 3; ++round) {
        REQUIRE(texture.Acquire(scene));
        REQUIRE(scene.textureCount == 1);
        CHECK(CodecSameBytes(scene.textures[0].pixels.View(), chain.View()));
        if (round == 0) {
            texture.Release(&scene, scene.ConnectionSerial());
            CHECK(scene.textureCount == 0);
        } else {
            scene.Disconnect();
            scene.Connect();
        }
    }

    CHECK(texture.UpdateRegion(&scene, IntVec2(0, 0), info.size.x, chain.View()).Error() ==
          ErrorCode::Unsupported);
}

// 헤더는 맞고 내용이 손상된 텍스처는 올릴 때 드러나고 쓰는 수가 늘지 않는다.
TEST(Terrain_PackedRenderTextureReportsCorruptContent) {
    const TerrainPackedTextureInfo info =
        CodecInfo(TerrainPackedTextureKind::Weightmap, IntVec2(16, 16), 5);
    Array<uint8> chain(TerrainAllocator());
    REQUIRE(chain.TryResize(TerrainRenderTexture::MipChainByteSize(info.size, info.mipCount)));
    Array<uint8> packed(TerrainAllocator());
    REQUIRE(TerrainTextureCodec::TryPack(info, chain.View(), packed));
    packed[CodecHeaderBytes] ^= 0xffu;
    auto made = TerrainRenderTexture::CreatePacked(Move(packed));
    REQUIRE(made);
    SendFakeScene scene;
    scene.Connect();
    CHECK(made.Value()->Acquire(scene).Error() == ErrorCode::CorruptData);
    CHECK(scene.textureCount == 0 && made.Value()->UserCount() == 0);

    Array<uint8> broken(TerrainAllocator());
    REQUIRE(broken.TryResize(CodecHeaderBytes));
    CHECK(TerrainRenderTexture::CreatePacked(Move(broken)).Error() == ErrorCode::CorruptData);
    CHECK(broken.Size() == CodecHeaderBytes);
}

} // namespace rocks::test::terrain_texture_codec_tests_file
