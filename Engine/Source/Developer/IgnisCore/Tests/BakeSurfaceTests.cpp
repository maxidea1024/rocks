// 표면 채널 시험(Docs/Design/Ignis 14.9.7·14.9.9절 IG4a5a): blend mode마다의 채널 테이블, 격자
// 크기, 채널 표기의 왕복과 거부, 표본 함수 셋의 손 계산.
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Scene/BakeSurfaceChannelInfo.h>
#include <IgnisCore/Scene/BakeSurfaceSample.h>
#include <IgnisCore/Scene/BakeSurfaceSize.h>
#include <Serialization/Archive.h>
#include <TestSupport/Test.h>

namespace rocks::test::bake_surface_tests_file {

namespace {

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

void Put(BakeSurfaceImage& image, float value) noexcept {
    CHECK(image.values.TryPushBack(Float16::FromFloat(value).bits).IsOk());
}

// 값 넷이 (행 우선) 0·1·2·4인 2×2 격자다. 성분이 셋이면 둘째는 10배, 셋째는 −1배다.
void MakeGrid(BakeSurfaceImage& image, uint8 components) noexcept {
    image.size = 2;
    image.components = components;
    for (const float value : {0.0f, 1.0f, 2.0f, 4.0f}) {
        Put(image, value);
        if (components == 3) {
            Put(image, value * 10.0f);
            Put(image, -value);
        }
    }
}

} // namespace

// 14.9.5절 "채널" 테이블: blend mode 여덟 × castShadowAsMasked.
TEST(BakeSurface_ChannelsFollowBlendMode) {
    const BakeSurfaceChannelUse opaque{true, false, false, true, true};
    const BakeSurfaceChannelUse masked{true, true, false, true, true};
    const BakeSurfaceChannelUse coloured{false, true, true, true, false};
    // Modulate의 opacity는 alpha test 그림자만 읽는다.
    const BakeSurfaceChannelUse modulated{false, false, true, true, false};
    for (const bool castShadowAsMasked : {false, true}) {
        // Opaque·Masked는 castShadowAsMasked와 관계없다.
        CHECK(BakeChannelsOf(BakeBlendMode::Opaque, castShadowAsMasked) == opaque);
        CHECK(BakeChannelsOf(BakeBlendMode::Masked, castShadowAsMasked) == masked);
        for (const BakeBlendMode mode :
             {BakeBlendMode::Translucent, BakeBlendMode::Additive, BakeBlendMode::AlphaComposite,
              BakeBlendMode::AlphaHoldout, BakeBlendMode::TranslucentColoredTransmittance}) {
            CHECK(BakeChannelsOf(mode, castShadowAsMasked) == coloured);
        }

        CHECK(BakeChannelsOf(BakeBlendMode::Modulate, castShadowAsMasked) ==
              (castShadowAsMasked ? coloured : modulated));
    }
}

// 14.9.5절: 인스턴스 격자 한 변 = clamp(할당 × 2, 16, 4096). 큰 값도 넘치지 않는다.
TEST(BakeSurface_InstanceGridSizeIsClamped) {
    CHECK(BakeInstanceGridSize(0) == 16);
    CHECK(BakeInstanceGridSize(8) == 16);
    CHECK(BakeInstanceGridSize(9) == 18);
    CHECK(BakeInstanceGridSize(64) == 128);
    CHECK(BakeInstanceGridSize(2047) == 4094);
    CHECK(BakeInstanceGridSize(2048) == 4096);
    CHECK(BakeInstanceGridSize(NumericLimits<uint32>::Max()) == 4096);
}

// 14.9.9절: 채널 표기 왕복 — 격자·정점·없는 채널.
TEST(BakeSurface_ChannelNotationRoundTrips) {
    SystemAllocator allocator;
    for (const BakeSurfaceSampling sampling :
         {BakeSurfaceSampling::Grid, BakeSurfaceSampling::Vertex}) {
        BakeSurfaceChannels channels(allocator);
        MakeGrid(channels.emissive, 3);
        MakeGrid(channels.opacity, 1);
        if (sampling == BakeSurfaceSampling::Vertex) {
            // 값 넷은 정점 넷이다.
            channels.emissive.size = 4;
            channels.opacity.size = 4;
        }

        ArchiveWriter writer(allocator);
        REQUIRE(WriteBakeSurfaceChannels(writer, channels).IsOk());
        // 채널 머리 다섯(13 byte)과 값 16개다.
        CHECK(writer.ByteCount() == 5 * 13 + (12 + 4) * 2);

        auto reader = ArchiveReader::Create(writer.View());
        REQUIRE(reader);
        BakeSurfaceChannels loaded(allocator);
        // 이미 있던 내용은 바뀐다.
        MakeGrid(loaded.albedo, 3);
        MakeGrid(loaded.emissive, 3);
        REQUIRE(ReadBakeSurfaceChannels(reader.Value(), sampling, loaded).IsOk());
        CHECK(reader.Value().AtEnd());
        for (const BakeSurfaceChannelInfo& info : BakeSurfaceChannelTable) {
            const BakeSurfaceImage& expected = channels.*info.image;
            const BakeSurfaceImage& actual = loaded.*info.image;
            CHECK(actual.size == expected.size && actual.components == expected.components);
            REQUIRE(actual.values.Size() == expected.values.Size());
            for (usize index = 0; index < actual.values.Size(); ++index) {
                CHECK(actual.values[index] == expected.values[index]);
            }
        }
    }
}

// 14.9.9절: 표기 위반은 CorruptData다 — 잘림, 다른 방식, 성분 수, 없는 채널의 크기·값, 무한대·NaN,
// 격자 상한.
TEST(BakeSurface_InvalidNotationIsCorruptData) {
    SystemAllocator allocator;
    const auto readAs = [&](BakeSurfaceSampling sampling, usize cut, auto&& change) noexcept {
        BakeSurfaceChannels channels(allocator);
        MakeGrid(channels.opacity, 1);
        change(channels);
        ArchiveWriter writer(allocator);
        CHECK(WriteBakeSurfaceChannels(writer, channels).IsOk());
        const Span<const uint8> bytes = writer.View();
        auto reader = ArchiveReader::Create(bytes.Slice(0, bytes.Size() - cut));
        CHECK(reader.IsOk());
        BakeSurfaceChannels loaded(allocator);
        return ErrorOf(ReadBakeSurfaceChannels(reader.Value(), sampling, loaded));
    };
    const auto read = [&](auto&& change) noexcept {
        return readAs(BakeSurfaceSampling::Grid, 0, change);
    };
    const auto unchanged = [](BakeSurfaceChannels&) noexcept {};

    CHECK(read(unchanged) == ErrorCode::None);
    CHECK(readAs(BakeSurfaceSampling::Grid, 1, unchanged) == ErrorCode::CorruptData);
    // 마지막 세 채널 머리와 opacity 값 한 byte가 없다.
    CHECK(readAs(BakeSurfaceSampling::Grid, 3 * 13 + 1, unchanged) == ErrorCode::CorruptData);
    // 정점 방식이면 크기 2에 값이 둘이어야 한다.
    CHECK(readAs(BakeSurfaceSampling::Vertex, 0, unchanged) == ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept { value.opacity.components = 3; }) ==
          ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept { MakeGrid(value.albedo, 1); }) ==
          ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept { value.normal.size = 1; }) ==
          ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept { Put(value.normal, 1.0f); }) ==
          ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept { value.opacity.size = 0; }) ==
          ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept { value.opacity.size = 4097; }) ==
          ErrorCode::CorruptData);
    CHECK(read([](BakeSurfaceChannels& value) noexcept {
              value.opacity.size = NumericLimits<uint32>::Max();
          }) == ErrorCode::CorruptData);
    for (const uint16 bits : {uint16{0x7c00}, uint16{0xfc00}, uint16{0x7e01}}) {
        CHECK(read([bits](BakeSurfaceChannels& value) noexcept {
                  value.opacity.values[2] = bits;
              }) == ErrorCode::CorruptData);
    }

    // 최대 유한값은 된다.
    CHECK(read([](BakeSurfaceChannels& value) noexcept { value.opacity.values[2] = 0x7bff; }) ==
          ErrorCode::None);
}

// 14.9.9절 "표본 함수": 감아 읽기. 크기 2에서 texel 중심은 0.25·0.75다.
TEST(BakeSurface_WrapSampling) {
    SystemAllocator allocator;
    BakeSurfaceImage image(allocator);
    MakeGrid(image, 3);

    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.25f, 0.25f)) == Vec3(0.0f, 0.0f, 0.0f));
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.75f, 0.25f)) == Vec3(1.0f, 10.0f, -1.0f));
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.25f, 0.75f)) == Vec3(2.0f, 20.0f, -2.0f));
    // 가운데: 윗줄 0.5, 아랫줄 3 → 1.75.
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.5f, 0.5f)) == Vec3(1.75f, 17.5f, -1.75f));
    // x = 0.375 · 2 − 0.5 = 0.25.
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.375f, 0.25f)).x == 0.25f);
    // uv 0은 반대쪽 끝 texel과 반씩 섞인다(감김): 네 값의 평균 1.75.
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.0f, 0.0f)).x == 1.75f);
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.0f, 0.25f)).x == 0.5f);
    // x = 0.125 · 2 − 0.5 = −0.25: texel 1과 0을 0.75로 섞는다.
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.125f, 0.25f)).x == 0.25f);
    // 정수만큼 옮긴 uv와 음수.
    CHECK(SampleBakeSurfaceWrap(image, Vec2(3.75f, -1.75f)).x == 1.0f);
    // 아주 작은 음수: 소수부가 1로 반올림되어도 자리를 벗어나지 않는다(uv 0과 같다).
    CHECK(SampleBakeSurfaceWrap(image, Vec2(-1.0e-12f, 0.25f)).x == 0.5f);
    // 유한하지 않은 성분은 0이다.
    const float infinity = Float16::FromBits(0x7c00).ToFloat();
    CHECK(SampleBakeSurfaceWrap(image, Vec2(infinity, 0.25f)).x == 0.5f);
    CHECK(SampleBakeSurfaceWrap(image, Vec2(0.25f, infinity - infinity)).x == 1.0f);
}

// 14.9.9절 "표본 함수": 잘라 읽기.
TEST(BakeSurface_ClampSampling) {
    SystemAllocator allocator;
    BakeSurfaceImage image(allocator);
    MakeGrid(image, 1);

    CHECK(SampleBakeSurfaceClamp(image, Vec2(0.5f, 0.5f)) == Vec3(1.75f, 0.0f, 0.0f));
    CHECK(SampleBakeSurfaceClamp(image, Vec2(0.0f, 0.0f)).x == 0.0f);
    CHECK(SampleBakeSurfaceClamp(image, Vec2(1.0f, 0.0f)).x == 1.0f);
    CHECK(SampleBakeSurfaceClamp(image, Vec2(1.0f, 1.0f)).x == 4.0f);
    // 한쪽 축만 벗어나면 다른 축은 그대로 섞인다.
    CHECK(SampleBakeSurfaceClamp(image, Vec2(-7.0f, 0.5f)).x == 1.0f);
    CHECK(SampleBakeSurfaceClamp(image, Vec2(1.0e30f, 0.5f)).x == 2.5f);
    CHECK(SampleBakeSurfaceClamp(image, Vec2(-1.0e30f, 1.0e30f)).x == 2.0f);
    // 곱이 넘치는 유한 값도 가장자리다.
    CHECK(SampleBakeSurfaceClamp(image, Vec2(NumericLimits<float>::Max(), 0.25f)).x == 1.0f);
    const float infinity = Float16::FromBits(0x7c00).ToFloat();
    CHECK(SampleBakeSurfaceClamp(image, Vec2(infinity, 0.25f)).x == 0.0f);
}

// 14.9.9절 "표본 함수": 정점 보간과 없는 채널.
TEST(BakeSurface_VertexSamplingAndAbsentChannel) {
    SystemAllocator allocator;
    BakeSurfaceImage image(allocator);
    MakeGrid(image, 3);
    image.size = 4;
    const uint32 vertices[3] = {3, 1, 2};

    CHECK(SampleBakeSurfaceVertices(image, vertices, 0.0f, 0.0f) == Vec3(4.0f, 40.0f, -4.0f));
    CHECK(SampleBakeSurfaceVertices(image, vertices, 1.0f, 0.0f) == Vec3(1.0f, 10.0f, -1.0f));
    CHECK(SampleBakeSurfaceVertices(image, vertices, 0.0f, 1.0f) == Vec3(2.0f, 20.0f, -2.0f));
    // 4 + 0.5 · (1 − 4) + 0.25 · (2 − 4) = 2.
    CHECK(SampleBakeSurfaceVertices(image, vertices, 0.5f, 0.25f) == Vec3(2.0f, 20.0f, -2.0f));

    const BakeSurfaceImage absent(allocator);
    CHECK(!absent.IsPresent());
    const Vec3 zero(0.0f, 0.0f, 0.0f);
    CHECK(SampleBakeSurfaceWrap(absent, Vec2(0.5f, 0.5f)) == zero);
    CHECK(SampleBakeSurfaceClamp(absent, Vec2(0.5f, 0.5f)) == zero);
    CHECK(SampleBakeSurfaceVertices(absent, vertices, 0.5f, 0.25f) == zero);
}

} // namespace rocks::test::bake_surface_tests_file
