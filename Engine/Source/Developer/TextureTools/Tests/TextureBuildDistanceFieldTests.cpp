#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <RasterCodec/RasterDistanceField.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureBuild.h>

#include <math.h>
#include <stdio.h>

// 텍스처 거리장 쿠킹 시험이다(Docs/Design/AssetSystem 12.18 TP8 — Rocks 확장): 결과가 같은 덮임
// 격자로 직접 부른 raster::BuildSignedDistanceField의 half 값과 byte가 같고, 채널 선택·최대 크기
// 뒤 여백·잘못된 설정·빈 모양·크기 상한·해석 규칙·플랫폼 데이터 메타 검증·할당 실패를 본다.
using namespace rocks;
namespace texture_build_distance_field_tests_file {

namespace {

using graphics::PixelFormat;

constexpr uint32 Spread = 4;
constexpr uint32 Side = 8;
// 상자 [BoxMin, BoxMax)²가 불투명하다.
constexpr uint32 BoxMin = 2;
constexpr uint32 BoxMax = 6;
constexpr uint32 RgbaBytes = 4;
constexpr uint8 Opaque = 255;

// RGBA8 side×side 원본이다. 상자 안 texel은 inside, 밖은 outside(채널 순서 RGBA)다.
Array<uint8> BoxPixels(Allocator& allocator, const uint8 (&inside)[RgbaBytes],
                       const uint8 (&outside)[RgbaBytes]) noexcept {
    Array<uint8> pixels(allocator);
    if (!pixels.TryResize(usize{Side} * Side * RgbaBytes)) {
        return pixels;
    }

    for (uint32 y = 0; y < Side; ++y) {
        for (uint32 x = 0; x < Side; ++x) {
            const bool in = x >= BoxMin && x < BoxMax && y >= BoxMin && y < BoxMax;
            for (uint32 c = 0; c < RgbaBytes; ++c) {
                pixels[(usize{y} * Side + x) * RgbaBytes + c] = in ? inside[c] : outside[c];
            }
        }
    }

    return pixels;
}

Array<uint8> AlphaBox(Allocator& allocator) noexcept {
    return BoxPixels(allocator, {0, 0, 0, Opaque}, {0, 0, 0, 0});
}

// 거리장 빌드 설정이다(해석이 쓰는 조합 — HalfFloat·NoMipmaps·선형).
TextureBuildSettings
FieldSettings(uint32 x, uint32 y,
              TextureDistanceFieldChannel channel = TextureDistanceFieldChannel::Alpha) noexcept {
    TextureBuildSettings settings;
    settings.format = TextureSourceFormat::RGBA8;
    settings.sizeX = x;
    settings.sizeY = y;
    settings.numSlices = 1;
    settings.srgb = false;
    settings.compression = TextureCompressionSettings::HalfFloat;
    settings.mipGenSettings = TextureMipGenSettings::NoMipmaps;
    settings.distanceFieldSpread = Spread;
    settings.distanceFieldChannel = channel;
    return settings;
}

// 상자 덮임(안 1, 밖 0)을 둘레 Spread만큼 넓혀 직접 만든 거리장의 half bit다.
bool ExpectedBoxField(Allocator& allocator, Array<uint16>& out) noexcept {
    const uint32 wide = Side + Spread * 2;
    Array<float> coverage(allocator);
    Array<float> distances(allocator);
    if (!coverage.TryResize(usize{wide} * wide) || !distances.TryResize(usize{wide} * wide) ||
        !out.TryResize(usize{wide} * wide)) {
        return false;
    }

    for (uint32 y = BoxMin; y < BoxMax; ++y) {
        for (uint32 x = BoxMin; x < BoxMax; ++x) {
            coverage[usize{y + Spread} * wide + x + Spread] = 1.0f;
        }
    }

    if (!raster::BuildSignedDistanceField(coverage.View(), wide, wide, distances.View())) {
        return false;
    }

    for (usize index = 0; index < distances.Size(); ++index) {
        out[index] = Float16::FromFloat(distances[index]).bits;
    }

    return true;
}

uint16 Le16(const Array<uint8>& bytes, usize at) noexcept {
    return static_cast<uint16>(bytes[at] | (bytes[at + 1] << 8));
}

// 결과 mip 0 texel (x, y)의 거리다.
float FieldAt(const TextureBuildResult& result, uint32 x, uint32 y) noexcept {
    const usize at = (usize{y} * result.mips[0].sizeX + x) * 2;
    return Float16::FromBits(Le16(result.mips[0].bytes, at)).ToFloat();
}

bool SameAsExpected(const TextureBuildResult& result, const Array<uint16>& expected) noexcept {
    if (result.mips.Size() != 1 || result.mips[0].bytes.Size() != expected.Size() * 2) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (Le16(result.mips[0].bytes, index * 2) != expected[index]) {
            return false;
        }
    }

    return true;
}

} // namespace

// 상자 알파(12.18 TP8 4·5): 16×16 R16F 한 mip(선형)이고 값은 직접 만든 거리장과 byte가 같다. 0·1
// 경계 바로 안·밖 texel은 ∓0.5, 상자 가운데는 음수, 여백 모서리는 양수다.
TEST(TextureBuild_DistanceFieldBox) {
    SystemAllocator allocator;
    const Array<uint8> pixels = AlphaBox(allocator);
    REQUIRE(pixels.Size() == usize{Side} * Side * RgbaBytes);
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, FieldSettings(Side, Side), pixels.View(), result));
    REQUIRE(result.mips.Size() == 1);
    CHECK(result.pixelFormat == PixelFormat::R16Float && !result.srgb &&
          result.mips[0].sizeX == Side + Spread * 2 && result.mips[0].sizeY == Side + Spread * 2);
    Array<uint16> expected(allocator);
    REQUIRE(ExpectedBoxField(allocator, expected));
    CHECK(SameAsExpected(result, expected));
    // 상자 왼쪽 변: 넓힌 격자 x = BoxMin + Spread가 첫 안쪽 texel이다.
    const uint32 edge = BoxMin + Spread;
    const uint32 middle = (BoxMin + BoxMax) / 2 + Spread;
    CHECK(FieldAt(result, edge, middle) == -0.5f);
    CHECK(FieldAt(result, edge - 1, middle) == 0.5f);
    CHECK(FieldAt(result, middle, middle) < 0.0f);
    CHECK(FieldAt(result, 0, 0) > 0.0f);
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    REQUIRE(TextureBuildTopMipSize(FieldSettings(Side, Side), sizeX, sizeY));
    CHECK(sizeX == Side + Spread * 2 && sizeY == Side + Spread * 2);
    // 꺼진 설정(같은 원본·HalfFloat)은 원래 크기의 R16F다.
    TextureBuildSettings plain = FieldSettings(Side, Side);
    plain.distanceFieldSpread = 0;
    TextureBuildResult unchanged(allocator);
    REQUIRE(BuildTexture(allocator, plain, pixels.View(), unchanged));
    CHECK(unchanged.mips[0].sizeX == Side && unchanged.mips[0].sizeY == Side);
}

// 채널(12.18 TP8 1): Red 상자는 알파 상자와 같은 byte이고, 알파가 모두 1이면 원본 사각형 모양,
// 덮임이 모두 0인 채널은 빈 모양(InvalidSource·InvalidArgument)이다.
TEST(TextureBuild_DistanceFieldChannels) {
    SystemAllocator allocator;
    const Array<uint8> pixels = BoxPixels(allocator, {Opaque, 0, 0, Opaque}, {0, 0, 0, Opaque});
    Array<uint16> expected(allocator);
    REQUIRE(ExpectedBoxField(allocator, expected));
    TextureBuildResult red(allocator);
    REQUIRE(BuildTexture(allocator, FieldSettings(Side, Side, TextureDistanceFieldChannel::Red),
                         pixels.View(), red));
    CHECK(SameAsExpected(red, expected));

    TextureBuildResult alpha(allocator);
    REQUIRE(BuildTexture(allocator, FieldSettings(Side, Side), pixels.View(), alpha));
    CHECK(!SameAsExpected(alpha, expected));
    // 원본 전체가 안쪽: 첫 원본 texel(넓힌 격자 Spread)은 −0.5, 그 바깥은 +0.5다.
    CHECK(FieldAt(alpha, Spread, Spread + 1) == -0.5f &&
          FieldAt(alpha, Spread - 1, Spread + 1) == 0.5f);

    TextureBuildResult green(allocator);
    CHECK(!BuildTexture(allocator, FieldSettings(Side, Side, TextureDistanceFieldChannel::Green),
                        pixels.View(), green));
    CHECK(green.failure.code == AssetDiagnosticCode::InvalidSource &&
          green.failure.error == ErrorCode::InvalidArgument && green.mips.IsEmpty());
    // 덮임이 모두 0.5 이하(127/255)도 경계가 없다.
    const Array<uint8> faint = BoxPixels(allocator, {0, 0, 0, 127}, {0, 0, 0, 0});
    TextureBuildResult empty(allocator);
    CHECK(!BuildTexture(allocator, FieldSettings(Side, Side), faint.View(), empty) &&
          empty.failure.code == AssetDiagnosticCode::InvalidSource);
}

// 최대 크기(12.18 TP8 4): 처리 크기는 출력 상한 − 여백에 맞추고 여백을 더한 출력은 출력 상한
// 이하다. 상한이 여백 이하면 InvalidSetting이고, 한 변 상한(16384) 원본도 줄여서 성공한다.
TEST(TextureBuild_DistanceFieldMaxSize) {
    SystemAllocator allocator;
    constexpr uint32 Large = 32;
    constexpr int32 Maximum = 16;
    Array<uint8> pixels(allocator);
    REQUIRE(pixels.TryResize(usize{Large} * Large * RgbaBytes));
    for (uint32 y = Large / 4; y < Large * 3 / 4; ++y) {
        for (uint32 x = Large / 4; x < Large * 3 / 4; ++x) {
            pixels[(usize{y} * Large + x) * RgbaBytes + 3] = Opaque;
        }
    }

    TextureBuildSettings settings = FieldSettings(Large, Large);
    settings.maxTextureSize = Maximum;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, pixels.View(), result));
    REQUIRE(result.mips.Size() == 1);
    // 32 → 16 → 8(상한 16 − 여백 8), 출력 8 + 8 = 16.
    CHECK(result.mips[0].sizeX == static_cast<uint32>(Maximum) &&
          result.mips[0].sizeY == static_cast<uint32>(Maximum));
    uint32 sizeX = 0;
    uint32 sizeY = 0;
    REQUIRE(TextureBuildTopMipSize(settings, sizeX, sizeY));
    CHECK(sizeX == result.mips[0].sizeX && sizeY == result.mips[0].sizeY);

    // 상한이 원본 크기와 같으면 여백 때문에 절반으로 준다(32 → 16, 출력 24 — Texture.h 안내).
    settings.maxTextureSize = static_cast<int32>(Large);
    TextureBuildResult halved(allocator);
    REQUIRE(BuildTexture(allocator, settings, pixels.View(), halved));
    CHECK(halved.mips[0].sizeX == Large / 2 + Spread * 2);

    settings.maxTextureSize = static_cast<int32>(Spread * 2);
    TextureBuildResult tight(allocator);
    CHECK(!BuildTexture(allocator, settings, pixels.View(), tight) &&
          tight.failure.code == AssetDiagnosticCode::InvalidSetting);

    // 16384×1 불투명 행: 16376 상한에 맞춰 8192×1로 줄고 출력은 (8192 + 8)×(1 + 8)이다.
    Array<uint8> wide(allocator);
    REQUIRE(wide.TryResize(usize{raster::MaxDistanceFieldDimension} * RgbaBytes));
    for (usize index = 3; index < wide.Size(); index += RgbaBytes) {
        wide[index] = Opaque;
    }

    TextureBuildResult capped(allocator);
    REQUIRE(BuildTexture(allocator, FieldSettings(raster::MaxDistanceFieldDimension, 1),
                         wide.View(), capped));
    CHECK(capped.mips[0].sizeX == raster::MaxDistanceFieldDimension / 2 + Spread * 2 &&
          capped.mips[0].sizeY == 1 + Spread * 2);
}

// PowerOfTwoMode Pad(12.18 TP8 5): 여백 전에 채우므로 채움 색의 덮임 채널이 모양에 들어간다(채움
// 알파 255면 채운 칸이 안쪽, 0이면 바깥).
TEST(TextureBuild_DistanceFieldAfterPad) {
    SystemAllocator allocator;
    constexpr uint32 Odd = 6;
    Array<uint8> pixels(allocator);
    REQUIRE(pixels.TryResize(usize{Odd} * Odd * RgbaBytes));
    for (uint32 y = 2; y < 4; ++y) {
        for (uint32 x = 2; x < 4; ++x) {
            pixels[(usize{y} * Odd + x) * RgbaBytes + 3] = Opaque;
        }
    }

    TextureBuildSettings settings = FieldSettings(Odd, Odd);
    settings.powerOfTwoMode = TexturePowerOfTwoSetting::PadToPowerOfTwo;
    settings.paddingColor = Color{0, 0, 0, Opaque};
    TextureBuildResult opaque(allocator);
    REQUIRE(BuildTexture(allocator, settings, pixels.View(), opaque));
    REQUIRE(opaque.mips[0].sizeX == Side + Spread * 2);
    // 채운 열 x = 7(넓힌 격자 7 + Spread)은 안쪽, 원본 칸 (0, 0)은 바깥이다.
    CHECK(FieldAt(opaque, Side - 1 + Spread, Spread) < 0.0f);
    CHECK(FieldAt(opaque, Spread, Spread) > 0.0f);

    settings.paddingColor = Color{0, 0, 0, 0};
    TextureBuildResult clear(allocator);
    REQUIRE(BuildTexture(allocator, settings, pixels.View(), clear));
    CHECK(FieldAt(clear, Side - 1 + Spread, Spread) > 0.0f);
}

// 먼 띠 정확도(12.18 TP8 시험): 0·1 상자에서 여백 64 texel까지 모든 texel이 참 거리(texel 중심에서
// 상자까지 — 안쪽은 가장 가까운 변까지의 음수)와 허용 오차 안이다. 오차는 half 정밀도(64 부근 간격
// 1/32)와 RasterCodec 퍼뜨리기 오차의 합이다.
TEST(TextureBuild_DistanceFieldFarBand) {
    SystemAllocator allocator;
    constexpr uint32 FarSpread = 64;
    constexpr float FarTolerance = 0.05f;
    const Array<uint8> pixels = AlphaBox(allocator);
    TextureBuildSettings settings = FieldSettings(Side, Side);
    settings.distanceFieldSpread = FarSpread;
    TextureBuildResult result(allocator);
    REQUIRE(BuildTexture(allocator, settings, pixels.View(), result));
    const uint32 wide = Side + FarSpread * 2;
    REQUIRE(result.mips[0].sizeX == wide && result.mips[0].sizeY == wide);
    const float low = static_cast<float>(BoxMin + FarSpread);
    const float high = static_cast<float>(BoxMax + FarSpread);
    float worst = 0.0f;
    for (uint32 y = 0; y < wide; ++y) {
        for (uint32 x = 0; x < wide; ++x) {
            const float cx = static_cast<float>(x) + 0.5f;
            const float cy = static_cast<float>(y) + 0.5f;
            const float dx = cx < low ? low - cx : (cx > high ? cx - high : 0.0f);
            const float dy = cy < low ? low - cy : (cy > high ? cy - high : 0.0f);
            float truth = sqrtf(dx * dx + dy * dy);
            if (dx == 0.0f && dy == 0.0f) {
                const float toX = cx - low < high - cx ? cx - low : high - cx;
                const float toY = cy - low < high - cy ? cy - low : high - cy;
                truth = -(toX < toY ? toX : toY);
            }

            const float error = fabsf(FieldAt(result, x, y) - truth);
            worst = error > worst ? error : worst;
        }
    }

    if (!(worst <= FarTolerance)) {
        fprintf(stderr, "distance field far band worst error %f\n", static_cast<double>(worst));
    }

    CHECK(worst <= FarTolerance);
}

// 잘못된 설정(12.18 TP8 3): 해석이 만들지 않는 조합은 InvalidSetting이다.
TEST(TextureBuild_DistanceFieldInvalidSettings) {
    SystemAllocator allocator;
    const Array<uint8> pixels = AlphaBox(allocator);
    const auto rejects = [&](auto edit) noexcept {
        TextureBuildSettings settings = FieldSettings(Side, Side);
        edit(settings);
        TextureBuildResult result(allocator);
        return !BuildTexture(allocator, settings, pixels.View(), result) &&
               result.failure.code == AssetDiagnosticCode::InvalidSetting &&
               result.failure.error == ErrorCode::InvalidArgument;
    };
    CHECK(rejects(
        [](TextureBuildSettings& s) noexcept { s.dimension = TextureDimension::Texture2DArray; }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept {
        s.compression = TextureCompressionSettings::Default;
    }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept {
        s.mipGenSettings = TextureMipGenSettings::SimpleAverage;
    }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept { s.srgb = true; }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept {
        s.encodingOverride = TextureSourceEncoding::sRGB;
    }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept {
        s.distanceFieldSpread = TextureDistanceFieldMaxSpread + 1;
    }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept {
        s.distanceFieldChannel = static_cast<TextureDistanceFieldChannel>(4);
    }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept { s.normalizeNormals = true; }));
    CHECK(rejects([](TextureBuildSettings& s) noexcept { s.applyYCoCgBlockScale = true; }));
    // 선형 덮어쓰기는 저장 값 그대로라 받는다.
    TextureBuildSettings linear = FieldSettings(Side, Side);
    linear.encodingOverride = TextureSourceEncoding::Linear;
    TextureBuildResult linearResult(allocator);
    CHECK(BuildTexture(allocator, linear, pixels.View(), linearResult));
    // CPU 텍스처(비압축 강제)도 R16F다.
    TextureBuildSettings uncompressed = FieldSettings(Side, Side);
    uncompressed.compressionNone = true;
    TextureBuildResult uncompressedResult(allocator);
    REQUIRE(BuildTexture(allocator, uncompressed, pixels.View(), uncompressedResult));
    CHECK(uncompressedResult.pixelFormat == PixelFormat::R16Float);
}

// 할당 실패(12.18 TP8 시험): 덮임·거리·결과 mip을 포함한 모든 할당 지점이 OutOfMemory로 끝난다.
TEST(TextureBuild_DistanceFieldAllocationFailures) {
    SystemAllocator allocator;
    const Array<uint8> pixels = AlphaBox(allocator);
    const TextureBuildSettings settings = FieldSettings(Side, Side);
    test::NFailAllocator failing(allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        TextureBuildResult result(failing);
        failing.FailOnAttempt(attempt);
        auto built = BuildTexture(failing, settings, pixels.View(), result);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            CHECK(built);
            break;
        }

        CHECK(!built && built.Error() == ErrorCode::OutOfMemory &&
              result.failure.code == AssetDiagnosticCode::None);
        ++failures;
    }

    CHECK(failures > 0);
}

// 해석(12.18 TP8 2): Texture2D distanceField면 spread·채널과 HalfFloat·NoMipmaps·선형, 합성·법선
// 정규화·YCoCg 끔이고, 끄면 spread 0에 텍스처 설정 그대로다. 잘못된 spread·채널은 InvalidSetting,
// 2D가 아닌 차원은 거리장을 보지 않는다.
TEST(TextureBuild_DistanceFieldResolve) {
    SystemAllocator objects;
    TypeRegistry types(objects);
    ModuleRegistration registration(types, objects);
    REQUIRE(RegisterTextureTypes(registration));
    {
        ObjectRegistry registry(objects, types, ContextId{0x54584446ull, 1});
        auto created = registry.NewObject<Texture>(registry.OwnerAccess(), TypeIdOf<Texture2D>());
        REQUIRE(created);
        auto borrowed =
            registry.ResolveForWrite<Texture>(registry.OwnerAccess(), created.Value().Handle());
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        auto& texture = static_cast<Texture2D&>(*value.Value());
        texture.source.format = TextureSourceFormat::RGBA8;
        texture.source.sizeX = Side;
        texture.source.sizeY = Side;
        texture.source.numSlices = 1;
        texture.srgb = 1;
        texture.compressionSettings = TextureCompressionSettings::Normalmap;
        texture.normalizeNormals = 1;
        texture.compressionYCoCg = 1;
        texture.mipGenSettings = TextureMipGenSettings::SimpleAverage;
        texture.sourceColorSettings.encodingOverride = TextureSourceEncoding::sRGB;
        texture.doScaleMipsForAlphaCoverage = true;
        texture.alphaCoverageThresholds.w = 0.5;
        texture.downscale.defaultValue = 2.0f;
        TextureLodGroupValues group;
        TextureBuildSettings settings;
        TextureBuildResult result(objects);
        REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                            result));
        CHECK(settings.distanceFieldSpread == 0 &&
              settings.compression == TextureCompressionSettings::Normalmap && settings.srgb &&
              settings.normalizeNormals && settings.applyYCoCgBlockScale &&
              settings.mipGenSettings == TextureMipGenSettings::SimpleAverage &&
              settings.encodingOverride == TextureSourceEncoding::sRGB && settings.alphaCoverage &&
              settings.ignoredDownscale == 2.0f);

        texture.distanceField = true;
        texture.distanceFieldSpread = 8;
        texture.distanceFieldChannel = TextureDistanceFieldChannel::Red;
        REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                            result));
        CHECK(settings.distanceFieldSpread == 8 &&
              settings.distanceFieldChannel == TextureDistanceFieldChannel::Red &&
              settings.compression == TextureCompressionSettings::HalfFloat && !settings.srgb &&
              !settings.normalizeNormals && !settings.applyYCoCgBlockScale &&
              settings.mipGenSettings == TextureMipGenSettings::NoMipmaps &&
              settings.compositeMode == TextureCompositeMode::Disabled &&
              settings.encodingOverride == TextureSourceEncoding::None && !settings.alphaCoverage);
        // mip을 끄는 덮어쓰기가 Downscale 해석보다 먼저라 Downscale이 적용되고 경고 입력이 없다.
        CHECK(settings.downscale == 2.0f && settings.ignoredDownscale == 0.0f);
        // CPU에서 읽는 텍스처도 거리장이다(비압축 강제 — R16F는 비압축).
        texture.availability = TextureAvailability::CPU;
        REQUIRE(ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                            result));
        CHECK(settings.distanceFieldSpread == 8 && settings.compressionNone &&
              settings.compression == TextureCompressionSettings::HalfFloat);
        texture.availability = TextureAvailability::GPU;

        texture.distanceFieldSpread = 0;
        CHECK(!ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                           result) &&
              result.failure.code == AssetDiagnosticCode::InvalidSetting);
        texture.distanceFieldSpread = TextureDistanceFieldMaxSpread + 1;
        CHECK(!ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                           result) &&
              result.failure.code == AssetDiagnosticCode::InvalidSetting);
        texture.distanceFieldSpread = Spread;
        texture.distanceFieldChannel = static_cast<TextureDistanceFieldChannel>(4);
        CHECK(!ResolveTextureBuildSettings(texture, TextureDimension::Texture2D, group, settings,
                                           result) &&
              result.failure.code == AssetDiagnosticCode::InvalidSetting);
    }

    CHECK(registration.Unregister());
}

// 플랫폼 데이터 메타 검증(12.18 TP8 6): 맞는 거리장 메타는 통과하고, 형식·mip 수·크기·차원이 맞지
// 않거나 거리장이 아닌데 원래 크기가 있으면 InvalidArgument다.
TEST(TextureBuild_DistanceFieldMetaValidate) {
    SystemAllocator allocator;
    const auto validWith = [&](auto edit) noexcept {
        TexturePlatformData data(allocator);
        data.dimension = TextureDimension::Texture2D;
        data.pixelFormat = static_cast<uint8>(PixelFormat::R16Float);
        data.sizeX = Side + Spread * 2;
        data.sizeY = Side / 2 + Spread * 2;
        data.sizeZ = 1;
        data.numMips = 1;
        data.numSlices = 1;
        data.distanceField.spread = Spread;
        data.distanceField.contentSizeX = Side;
        data.distanceField.contentSizeY = Side / 2;
        edit(data);
        return static_cast<bool>(TexturePlatformData::Validate(data));
    };
    CHECK(validWith([](TexturePlatformData&) noexcept {}));
    CHECK(!validWith([](TexturePlatformData& d) noexcept {
        d.pixelFormat = static_cast<uint8>(PixelFormat::R32Float);
    }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept { d.numMips = 2; }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept { d.sizeX += 1; }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept { d.distanceField.contentSizeY += 1; }));
    CHECK(!validWith(
        [](TexturePlatformData& d) noexcept { d.dimension = TextureDimension::Texture2DArray; }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept {
        d.distanceField.contentSizeX = 0;
        d.sizeX = Spread * 2;
    }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept { d.distanceField.spread = 0; }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept {
        d.distanceField.spread = TextureDistanceFieldMaxSpread + 1;
        d.sizeX = Side + d.distanceField.spread * 2;
        d.sizeY = Side / 2 + d.distanceField.spread * 2;
    }));
    // 거리장이 아니면 메타는 모두 0이다.
    CHECK(validWith(
        [](TexturePlatformData& d) noexcept { d.distanceField = TextureDistanceFieldMeta{}; }));
    // 쿠킹 전(형식 0) 데이터도 메타는 기본값이어야 한다.
    CHECK(validWith([](TexturePlatformData& d) noexcept {
        d.pixelFormat = 0;
        d.distanceField = TextureDistanceFieldMeta{};
    }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept { d.pixelFormat = 0; }));
    CHECK(!validWith([](TexturePlatformData& d) noexcept {
        d.pixelFormat = 0;
        d.distanceField.spread = 0;
    }));
}

} // namespace texture_build_distance_field_tests_file
