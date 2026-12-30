#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Textures/PlatformTextureSource.h>

// 쿠킹 텍스처 데이터 변환 시험이다(Docs/Design/RenderBase 18.5절 7항 "변환"·8항): 다섯 차원 대응,
// volume depth·slice 규칙, 샘플러·swizzle 값, 스트리밍 mip·꼬리 bulk 읽기, 선택 mip 건너뛰기
// (TextureStreaming 4.3절), 음성(모르는 차원·형식 번호·샘플러 enum·swizzle, mip 수 불일치, 빈 bulk
// ref, 선택 mip 수 초과, reader 오류 전달).
using namespace rocks;

namespace platform_texture_source_tests_file {

SystemAllocator& Allocator_() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// 메모리 bulk 표다(bulk id 1 = 스트리밍 mip 0, 2 = 꼬리, 3 = 스트리밍 mip 1 — 선택 mip 시험).
// failId의 읽기는 failError로 실패한다.
struct MemoryBulk {
    uint8 mip0[16] = {};
    uint8 tail[48] = {};
    uint8 mip1[16] = {};
    uint32 failId = 0;
    ErrorCode failError = ErrorCode::IoError;
    uint32 reads = 0;

    static Result<Span<const uint8>> Read(void* raw, const BulkDataRef& ref) noexcept {
        auto& self = *static_cast<MemoryBulk*>(raw);
        ++self.reads;
        if (ref.bulkId == self.failId) {
            return Result<Span<const uint8>>::Failure(self.failError);
        }

        if (ref.bulkId == 1) {
            return Result<Span<const uint8>>::Success(Span<const uint8>(self.mip0));
        }

        if (ref.bulkId == 2) {
            return Result<Span<const uint8>>::Success(Span<const uint8>(self.tail));
        }

        if (ref.bulkId == 3) {
            return Result<Span<const uint8>>::Success(Span<const uint8>(self.mip1));
        }

        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }
};

constexpr uint32 MipCount = 3;
constexpr uint32 ResidentTailMips = 2;

// 2D RGBA8 4×4·mip 셋(mip 0 스트리밍, mip 1·2 꼬리)의 플랫폼 데이터를 채운다.
void FillTwoDimensional(TexturePlatformData& data) noexcept {
    data.dimension = TextureDimension::Texture2D;
    data.pixelFormat =
        static_cast<uint8>(graphics::PixelFormatNumber(graphics::PixelFormat::RGBA8Unorm));
    data.srgb = false;
    data.sizeX = 4;
    data.sizeY = 4;
    data.sizeZ = 1;
    data.numSlices = 1;
    data.numMips = MipCount;
    data.residentTailMips = ResidentTailMips;
    data.streaming = TextureStreamingMeta{};
    data.mips.Clear();
    const uint32 sides[MipCount] = {4, 2, 1};
    const uint64 offsets[MipCount] = {0, 0, 16};
    for (uint32 level = 0; level < MipCount; ++level) {
        TextureMipData mip;
        mip.sizeX = sides[level];
        mip.sizeY = sides[level];
        mip.sizeZ = 1;
        mip.byteSize = static_cast<uint64>(sides[level]) * sides[level] * 4;
        mip.tailOffset = offsets[level];
        if (level == 0) {
            mip.bulk.bulkId = 1;
            mip.bulk.rawBytes = 16;
        }

        REQUIRE(data.mips.TryPushBack(mip));
    }

    data.tailBulk.bulkId = 2;
    data.tailBulk.rawBytes = 48;
    data.sampler.filter = TextureSamplerFilter::Trilinear;
    data.sampler.maxAniso = 8;
    data.sampler.addressU = TextureAddress::Clamp;
    data.sampler.addressV = TextureAddress::Mirror;
    data.sampler.addressW = TextureAddress::Border;
    data.sampler.borderColor = TextureBorderColor::OpaqueWhite;
    data.swizzleR = TextureSwizzle::R;
    data.swizzleG = TextureSwizzle::R;
    data.swizzleB = TextureSwizzle::R;
    data.swizzleA = TextureSwizzle::One;
}

// 2D 데이터는 스트리밍 mip을 bulk 1에서, 꼬리를 bulk 2에서 읽고 크기·샘플러·swizzle을 그대로
// 옮긴다.
TEST(WorldIntegration_PlatformTextureSourceTwoDimensional) {
    TexturePlatformData data(Allocator_());
    FillTwoDimensional(data);
    MemoryBulk bulk;
    PlatformTextureSource out(Allocator_());
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    const render::CookedTextureSource& source = out.source;
    CHECK(source.dimension == graphics::TextureDimension::Texture2D);
    CHECK(source.format == graphics::PixelFormat::RGBA8Unorm && !source.srgb);
    CHECK(source.width == 4 && source.height == 4 && source.depth == 1 && source.slices == 1);
    CHECK(source.residentTailMips == ResidentTailMips);
    REQUIRE(source.mips.Size() == MipCount);
    CHECK(source.mips[0].bulk.Data() == bulk.mip0 && source.mips[0].bulk.Size() == 16);
    CHECK(source.mips[1].bulk.IsEmpty() && source.mips[2].tailOffset == 16);
    CHECK(source.tail.Data() == bulk.tail && source.tail.Size() == 48);
    CHECK(bulk.reads == 2);
    CHECK(source.sampler.filter == graphics::Filter::Trilinear);
    CHECK(source.sampler.maxAnisotropy == 8);
    CHECK(source.sampler.addressU == graphics::AddressMode::Clamp);
    CHECK(source.sampler.addressV == graphics::AddressMode::Mirror);
    CHECK(source.sampler.addressW == graphics::AddressMode::Border);
    CHECK(source.sampler.borderColor == graphics::BorderColor::OpaqueWhite);
    CHECK(out.swizzle.red == graphics::SwizzleSource::Red &&
          out.swizzle.green == graphics::SwizzleSource::Red &&
          out.swizzle.blue == graphics::SwizzleSource::Red &&
          out.swizzle.alpha == graphics::SwizzleSource::One);
}

// 다섯 차원 대응과 volume 규칙(depth = sizeZ, slice 1), 배열·cube의 slice = numSlices.
TEST(WorldIntegration_PlatformTextureSourceDimensions) {
    struct Case {
        TextureDimension cooked;
        graphics::TextureDimension device;
    };

    const Case cases[] = {
        {TextureDimension::Texture2D, graphics::TextureDimension::Texture2D},
        {TextureDimension::TextureCube, graphics::TextureDimension::TextureCube},
        {TextureDimension::Texture2DArray, graphics::TextureDimension::Texture2DArray},
        {TextureDimension::TextureCubeArray, graphics::TextureDimension::TextureCubeArray},
        {TextureDimension::Volume, graphics::TextureDimension::Texture3D}};
    for (const Case& value : cases) {
        CHECK(GraphicsTextureDimension(value.cooked) == value.device);
    }

    CHECK(!graphics::IsValidTextureDimension(
        GraphicsTextureDimension(static_cast<TextureDimension>(0x7f))));
    TexturePlatformData data(Allocator_());
    FillTwoDimensional(data);
    MemoryBulk bulk;
    PlatformTextureSource out(Allocator_());
    data.dimension = TextureDimension::Volume;
    data.sizeZ = 4;
    data.numSlices = 7;
    for (TextureMipData& mip : data.mips) {
        mip.sizeZ = mip.sizeX;
    }

    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    CHECK(out.source.depth == 4 && out.source.slices == 1);
    CHECK(out.source.mips[0].depth == 4 && out.source.mips[2].depth == 1);
    data.dimension = TextureDimension::TextureCubeArray;
    data.numSlices = 12;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    CHECK(out.source.depth == 1 && out.source.slices == 12 && out.source.mips[0].depth == 1);
}

// 선택 mip: 위 mip O개는 건너뛰고(그 bulk를 읽지 않는다 — 선택 entry는 BulkBytes가 Unsupported)
// 맨 위 물리 mip이 mip O가 된다. O = 0은 그대로다. 스트리밍 mip 둘(mip 0·1)·꼬리 하나로 바꿔 본다.
TEST(WorldIntegration_PlatformTextureSourceSkipsOptionalMips) {
    TexturePlatformData data(Allocator_());
    FillTwoDimensional(data);
    data.residentTailMips = 1;
    data.mips[1].bulk.bulkId = 3;
    data.mips[1].bulk.rawBytes = 16;
    MemoryBulk bulk;
    PlatformTextureSource out(Allocator_());
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    CHECK(out.source.width == 4 && out.source.height == 4 && out.source.mips.Size() == MipCount);
    CHECK(out.source.mips[0].bulk.Data() == bulk.mip0 && bulk.reads == 3);

    // O = 1: mip 0의 읽기를 실패로 두어 건너뜀을 확인한다.
    data.streaming.numOptionalMips = 1;
    bulk.failId = 1;
    bulk.reads = 0;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    const render::CookedTextureSource& source = out.source;
    CHECK(source.width == 2 && source.height == 2 && source.depth == 1);
    CHECK(source.residentTailMips == 1);
    REQUIRE(source.mips.Size() == MipCount - 1);
    CHECK(source.mips[0].width == 2 && source.mips[0].bulk.Data() == bulk.mip1);
    CHECK(source.mips[1].width == 1 && source.mips[1].bulk.IsEmpty());
    CHECK(source.mips[1].tailOffset == 16 && source.tail.Data() == bulk.tail);
    CHECK(bulk.reads == 2);

    // O = 스트리밍 mip 수(2): 꼬리만 남는다.
    data.streaming.numOptionalMips = 2;
    bulk.failId = 3;
    bulk.reads = 0;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    CHECK(out.source.width == 1 && out.source.height == 1 && out.source.mips.Size() == 1);
    CHECK(out.source.mips[0].bulk.IsEmpty() && bulk.reads == 1);

    // volume은 깊이도 mip O 크기다.
    data.dimension = TextureDimension::Volume;
    data.sizeZ = 4;
    for (TextureMipData& mip : data.mips) {
        mip.sizeZ = mip.sizeX;
    }

    data.streaming.numOptionalMips = 1;
    bulk.failId = 1;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out));
    CHECK(out.source.depth == 2 && out.source.mips[0].depth == 2);
}

// 상주 mip만 만들기: firstMip 위의 mip은 읽지 않고, 선택 mip과는 큰 쪽을 쓴다. 꼬리의
// mip이면 꼬리의 나머지만 쓴다.
TEST(WorldIntegration_PlatformTextureSourceStartsAtTheResidentMip) {
    TexturePlatformData data(Allocator_());
    FillTwoDimensional(data);
    data.residentTailMips = 1;
    data.mips[1].bulk.bulkId = 3;
    data.mips[1].bulk.rawBytes = 16;
    MemoryBulk bulk;
    PlatformTextureSource out(Allocator_());
    bulk.failId = 1;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out, 1));
    CHECK(out.source.width == 2 && out.source.height == 2);
    REQUIRE(out.source.mips.Size() == MipCount - 1);
    CHECK(out.source.mips[0].bulk.Data() == bulk.mip1 && out.source.residentTailMips == 1);
    CHECK(bulk.reads == 2);

    // 꼬리만이다. 선택 mip 수보다 큰 firstMip이 이긴다.
    data.streaming.numOptionalMips = 1;
    bulk.reads = 0;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out, 2));
    CHECK(out.source.width == 1 && out.source.mips.Size() == 1 && bulk.reads == 1);

    // firstMip이 선택 mip 수보다 작으면 선택 mip 수를 쓴다.
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out, 0));
    CHECK(out.source.width == 2 && out.source.mips.Size() == MipCount - 1);

    auto past = MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out, MipCount);
    CHECK(!past && past.Error() == ErrorCode::InvalidArgument);

    data.streaming.numOptionalMips = 0;
    data.residentTailMips = 2;
    REQUIRE(MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out, 2));
    CHECK(out.source.width == 1 && out.source.mips.Size() == 1);
    CHECK(out.source.residentTailMips == 1);
    CHECK(out.source.mips[0].tailOffset == data.mips[2].tailOffset);
}

// 음성: 번호·enum 범위 밖, mip 수 불일치, 빈 bulk ref, 없는 꼬리, 선택 mip 수 > 스트리밍 mip
// 수(꼬리나 비스트리밍 mip은 선택일 수 없다)는 CorruptData이고 reader 오류는 그대로다.
TEST(WorldIntegration_PlatformTextureSourceRejectsCorruptData) {
    TexturePlatformData data(Allocator_());
    MemoryBulk bulk;
    PlatformTextureSource out(Allocator_());
    auto expect = [&](ErrorCode code) noexcept {
        auto made = MakePlatformTextureSource(data, &MemoryBulk::Read, &bulk, out);
        CHECK(!made && made.Error() == code);
        FillTwoDimensional(data);
        bulk.failId = 0;
    };

    FillTwoDimensional(data);
    data.dimension = static_cast<TextureDimension>(0x7f);
    expect(ErrorCode::CorruptData);
    data.pixelFormat = 0xff;
    expect(ErrorCode::CorruptData);
    data.sampler.filter = static_cast<TextureSamplerFilter>(0x7f);
    expect(ErrorCode::CorruptData);
    data.sampler.addressW = static_cast<TextureAddress>(0x7f);
    expect(ErrorCode::CorruptData);
    data.sampler.borderColor = static_cast<TextureBorderColor>(0x7f);
    expect(ErrorCode::CorruptData);
    data.swizzleA = static_cast<TextureSwizzle>(0x7f);
    expect(ErrorCode::CorruptData);
    data.numMips = MipCount + 1;
    expect(ErrorCode::CorruptData);
    data.mips[0].bulk = BulkDataRef{};
    expect(ErrorCode::CorruptData);
    data.tailBulk = BulkDataRef{};
    expect(ErrorCode::CorruptData);
    data.streaming.numOptionalMips = MipCount - ResidentTailMips + 1;
    expect(ErrorCode::CorruptData);
    // 꼬리가 없다. 다른 것은 모두 맞아서, 꼬리를 보지 않으면 성공한다.
    data.residentTailMips = 0;
    for (uint32 level = 1; level < MipCount; ++level) {
        data.mips[level].bulk.bulkId = 3;
        data.mips[level].bulk.rawBytes = 16;
    }

    expect(ErrorCode::CorruptData);
    bulk.failId = 1;
    bulk.failError = ErrorCode::IoError;
    expect(ErrorCode::IoError);
    bulk.failId = 2;
    bulk.failError = ErrorCode::NotFound;
    expect(ErrorCode::NotFound);
}

} // namespace platform_texture_source_tests_file
