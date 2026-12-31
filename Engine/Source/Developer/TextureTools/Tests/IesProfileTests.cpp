#include "TextureImportTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Math/Float16.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Math/MathUtility.h>
#include <Texture/TextureLightProfile.generated.h>
#include <Texture/TextureLightProfile.h>
#include <TextureTools/IesProfile.h>

// IES profile 해석·표본·임포트 시험이다(Docs/Design/Renderer 32.14.6절 RS9e3a — UE IESLoader 규칙):
// 판 넷·END·CR LF, 실패 일곱, 밝기, 대칭 0·90·180·360·첫 값 > 0 표본(손으로 푼 값), Type A 축
// 바꿈, 수 토큰(atof 앞부분), 256² texel 값·결정성, 임포터 설정·다시 임포트·실패 진단.
using namespace rocks;
namespace ies_profile_tests_file {

using namespace rocks::texture_import_test;

namespace {

Span<const uint8> Bytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

// 축 대칭(수평각 하나): 수직 0·90·180 = 100·50·0, LM-63-2002, CR LF, END.
constexpr StringView AxialProfile = "IESNA:LM-63-2002\r\n[TEST] axial\r\nTILT=NONE\r\n"
                                    "1 1000 1 3 1 1 2 0 0 0\r\n1 1 100\r\n0 90 180\r\n0\r\n"
                                    "100 50 0\r\nEND\r\n";
// 사분면 대칭(수평 0·90): h0 = 10 20, h90 = 30 40, LM-63-1995, LF, END 없음.
constexpr StringView QuadrantProfile = "IESNA:LM-63-1995\nTILT=NONE\n1 -1 1 2 2 1 2 0 0 0\n"
                                       "1 1 50\n0 90\n0 90\n10 20\n30 40\n";
// 0–180 면 대칭(수평 0·90·180): h = 1 2 3(수직 0 하나), IESNA91.
constexpr StringView HalfProfile = "IESNA91\nTILT=NONE\n1 -1 1 1 3 1 2 0 0 0\n1 1 50\n0\n"
                                   "0 90 180\n1\n2\n3\n";
// 대칭 없음(수평 0·90·180·270·360), 1986(판 줄 없음), candela 배율 2.
constexpr StringView FullProfile =
    "[TEST] no symmetry\nTILT=NONE\n1 -1 2 1 5 1 2 0 0 0\n1 1 50\n0\n"
    "0 90 180 270 360\n1\n2\n3\n4\n5\n";
// 90–270 면 대칭(첫 값 90).
constexpr StringView OffsetProfile =
    "IESNA:LM-63-2002\nTILT=NONE\n1 -1 1 1 2 1 2 0 0 0\n1 1 50\n0\n"
    "90 270\n4\n8\n";
// Type A(종류 3): 수평·수직 −90·0·90, candela h−90 = 1 2 3, h0 = 4 5 6, h90 = 7 8 9.
constexpr StringView TypeAProfile = "IESNA:LM-63-2002\nTILT=NONE\n1 -1 1 3 3 3 2 0 0 0\n1 1 50\n"
                                    "-90 0 90\n-90 0 90\n1 2 3\n4 5 6\n7 8 9\n";

struct Parsed {
    Parsed(Allocator& allocator, StringView text) noexcept : profile(allocator) {
        ok = static_cast<bool>(ParseIesProfile(Bytes(text), profile, reason));
    }

    IesProfile profile;
    StringView reason;
    bool ok = false;
};

bool FailsWith(Allocator& allocator, StringView text, StringView message) noexcept {
    Parsed parsed(allocator, text);
    return !parsed.ok && parsed.reason == message;
}

bool Near(float a, float b, float tolerance = 1.0e-4f) noexcept {
    return math::Abs(a - b) <= tolerance;
}

} // namespace

// 판 넷(2002·1995·1991·1986)과 CR LF·LF, END 있음·없음: 각 목록·candela(배율 곱)·종류·밝기.
TEST(IesProfile_ParseVersions) {
    SystemAllocator allocator;
    Parsed axial(allocator, AxialProfile);
    REQUIRE(axial.ok);
    CHECK(axial.profile.type == IesPhotometricType::TypeC);
    REQUIRE(axial.profile.verticalAngles.Size() == 3 && axial.profile.horizontalAngles.Size() == 1);
    CHECK(axial.profile.verticalAngles[1] == 90.0f && axial.profile.candela[1] == 50.0f);
    CHECK(axial.profile.brightness == 100.0f);

    Parsed quadrant(allocator, QuadrantProfile);
    REQUIRE(quadrant.ok);
    REQUIRE(quadrant.profile.candela.Size() == 4);
    CHECK(quadrant.profile.candela[2] == 30.0f && quadrant.profile.brightness == 40.0f);

    Parsed half(allocator, HalfProfile);
    REQUIRE(half.ok);
    CHECK(half.profile.horizontalAngles.Size() == 3 && half.profile.brightness == 3.0f);

    // 1986: 판 줄이 없어 처음부터 TILT를 찾는다. candela 배율 2.
    Parsed full(allocator, FullProfile);
    REQUIRE(full.ok);
    CHECK(full.profile.candela[4] == 10.0f && full.profile.brightness == 10.0f);

    Parsed typeA(allocator, TypeAProfile);
    REQUIRE(typeA.ok);
    CHECK(typeA.profile.type == IesPhotometricType::TypeA);

    // 범위 밖 종류(7)는 Type C 그대로다.
    Parsed other(allocator, "TILT=NONE\n1 -1 1 1 1 7 2 0 0 0\n1 1 50\n0\n0\n5\n");
    REQUIRE(other.ok);
    CHECK(other.profile.type == IesPhotometricType::TypeC && other.profile.candela[0] == 5.0f);
}

// 실패 일곱: TILT 파일, TILT 없음(광원 수 0으로 읽힘), 광원 수 0, 음수 배율, 각 수 0, 내림차순
// 수직·수평, END 뒤 내용. 문구는 UE 그대로다.
TEST(IesProfile_ParseFailures) {
    SystemAllocator allocator;
    CHECK(FailsWith(allocator, "IESNA:LM-63-2002\nTILT=INCLUDE\n1 1 1 1 1 1 2 0 0 0\n",
                    "HeaderError"));
    CHECK(FailsWith(allocator, "IESNA:LM-63-2002\n[TEST] none\n",
                    "Light count needs to be positive."));
    CHECK(FailsWith(allocator, "TILT=NONE\n0 -1 1 1 1 1 2 0 0 0\n1 1 50\n0\n0\n5\n",
                    "Light count needs to be positive."));
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 -2 1 1 1 2 0 0 0\n1 1 50\n0\n0\n5\n",
                    "CandelaMult is negative"));
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 1 0 1 1 2 0 0 0\n1 1 50\n0\n",
                    "VAnglesNum is not valid"));
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 1 1 0 1 2 0 0 0\n1 1 50\n0\n",
                    "HAnglesNum is not valid"));
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 1 2 1 1 2 0 0 0\n1 1 50\n90 0\n0\n5 6\n",
                    "V Values are not in increasing order"));
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 1 1 2 1 2 0 0 0\n1 1 50\n0\n90 0\n5\n6\n",
                    "H Values are not in increasing order"));
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 1 1 1 1 2 0 0 0\n1 1 50\n0\n0\n5\nEND\nmore\n",
                    "Unexpected content after END."));
    // UE는 candela 뒤 토큰 하나를 END 자리로 읽고 버린다 — 하나는 통과, 둘이면 실패다.
    CHECK(Parsed(allocator, "TILT=NONE\n1 -1 1 1 1 1 2 0 0 0\n1 1 50\n0\n0\n5\n6\n").ok);
    CHECK(FailsWith(allocator, "TILT=NONE\n1 -1 1 1 1 1 2 0 0 0\n1 1 50\n0\n0\n5\n6 7\n",
                    "Unexpected content after END."));
}

// 수 토큰은 atof·atoi 앞부분이다("5." = 5, ".5" = 0.5, "1e1" = 10, "12abc" = 12, 숫자 없음 = 0).
// 최대 candela가 0이면 밝기는 1000이다.
TEST(IesProfile_TokensAndBrightness) {
    SystemAllocator allocator;
    Parsed tokens(allocator, "TILT=NONE\n1 -1 1 5 1 1 2 0 0 0\n1 1 50\n0 10 20 30 40\n0\n"
                             "5. .5 1e1 12abc x\n");
    REQUIRE(tokens.ok);
    CHECK(tokens.profile.candela[0] == 5.0f && tokens.profile.candela[1] == 0.5f &&
          tokens.profile.candela[2] == 10.0f && tokens.profile.candela[3] == 12.0f &&
          tokens.profile.candela[4] == 0.0f);
    CHECK(tokens.profile.brightness == 12.0f);

    Parsed dark(allocator, "TILT=NONE\n1 -1 1 1 1 1 2 0 0 0\n1 1 50\n0\n0\n0\n");
    REQUIRE(dark.ok);
    CHECK(dark.profile.brightness == IesProfileFallbackBrightness);
    static uint16 texels[IesProfileTextureTexels];
    REQUIRE(BuildIesProfileTexels(dark.profile, Span<uint16>(texels, IesProfileTextureTexels)));
    CHECK(texels[0] == 0 && texels[IesProfileTextureTexels - 1] == 0);
}

// 대칭 표본(손으로 푼 값): 축 대칭은 수평각과 무관, 사분면은 1·3 사분면에서 뒤집고 2에서 감고,
// 0–180 면은 180 너머를 뒤집고, 대칭 없음은 그대로, 첫 값 > 0은 마지막 − 첫 값 − 각이다.
TEST(IesProfile_SampleSymmetry) {
    SystemAllocator allocator;
    Parsed axial(allocator, AxialProfile);
    Parsed quadrant(allocator, QuadrantProfile);
    Parsed half(allocator, HalfProfile);
    Parsed full(allocator, FullProfile);
    Parsed offset(allocator, OffsetProfile);
    REQUIRE(axial.ok && quadrant.ok && half.ok && full.ok && offset.ok);

    CHECK(axial.profile.Sample(0.0f, 45.0f) == 75.0f);
    CHECK(axial.profile.Sample(250.0f, 45.0f) == 75.0f);
    CHECK(axial.profile.Sample(0.0f, 180.0f) == 0.0f);

    // 135°: 사분면 1 → 90 − 45 = 45 → u 0.5 → (10 + 30)/2.
    CHECK(quadrant.profile.Sample(135.0f, 0.0f) == 20.0f);
    // 200°: 사분면 2 → fmod 20 → u = 2/9 → 10 + 20 × 2/9.
    CHECK(Near(quadrant.profile.Sample(200.0f, 0.0f), 10.0f + 20.0f * (20.0f / 90.0f)));
    // 300°: 사분면 3 → 90 − 30 = 60 → u = 2/3, 수직 90 → 20 + 20 × 2/3.
    CHECK(Near(quadrant.profile.Sample(300.0f, 90.0f), 20.0f + 20.0f * (60.0f / 90.0f)));

    // 270°: 사분면 1(270/180) → 180 − 90 = 90 → 2.
    CHECK(half.profile.Sample(270.0f, 0.0f) == 2.0f);
    CHECK(half.profile.Sample(45.0f, 0.0f) == 1.5f);

    // 대칭 없음(배율 2): 315° = 270·360 사이 가운데 → (8 + 10)/2.
    CHECK(full.profile.Sample(315.0f, 0.0f) == 9.0f);

    // 첫 값 90: 45° → 270 − 90 − 45 = 135 → u = 45/180 → 4 + 4 × 0.25. 300°: 마지막 너머 → 사분면
    // 1(300/270) → 270 − 30 = 240 → u = 150/180.
    CHECK(offset.profile.Sample(45.0f, 0.0f) == 5.0f);
    CHECK(Near(offset.profile.Sample(300.0f, 0.0f), 4.0f + 4.0f * (150.0f / 180.0f)));
}

// Type A는 축을 바꿔 읽는다: (0, 0)은 가운데 칸, (90, 45)는 수평 −45·수직 ≈ 0 자리다. 같은 각을
// Type C로 읽으면 다른 값이다.
TEST(IesProfile_SampleTypeA) {
    SystemAllocator allocator;
    Parsed typeA(allocator, TypeAProfile);
    REQUIRE(typeA.ok);
    CHECK(typeA.profile.Sample(0.0f, 0.0f) == 5.0f);
    CHECK(Near(typeA.profile.Sample(90.0f, 45.0f), 3.5f, 1.0e-3f));
    typeA.profile.type = IesPhotometricType::TypeC;
    CHECK(typeA.profile.Sample(90.0f, 45.0f) == 8.5f);
}

// 256² texel: 행 y = 수평 360 × y/256, 열 x = 수직 180 × x/256, 값 ÷ 최대 candela(half). 두 번
// 만들면 byte가 같다. 크기가 다르면 InvalidArgument.
TEST(IesProfile_Texels) {
    SystemAllocator allocator;
    Parsed axial(allocator, AxialProfile);
    Parsed quadrant(allocator, QuadrantProfile);
    REQUIRE(axial.ok && quadrant.ok);
    static uint16 texels[IesProfileTextureTexels];
    static uint16 again[IesProfileTextureTexels];
    const Span<uint16> out(texels, IesProfileTextureTexels);
    REQUIRE(BuildIesProfileTexels(axial.profile, out));
    CHECK(texels[0] == Float16::FromFloat(1.0f).bits);
    CHECK(texels[64] == Float16::FromFloat(0.75f).bits);
    CHECK(texels[128] == Float16::FromFloat(0.5f).bits);
    // 열 255 = 수직 179.296875 → 위치 1 + 89.296875/90 → 50 × (1 − 0.9921875) ÷ 100.
    CHECK(texels[255] == Float16::FromFloat(0.00390625f).bits);
    // 축 대칭이라 행이 모두 같다.
    CHECK(texels[usize{200} * IesProfileTextureSize + 64] == texels[64]);
    REQUIRE(BuildIesProfileTexels(axial.profile, Span<uint16>(again, IesProfileTextureTexels)));
    bool same = true;
    for (usize index = 0; index < IesProfileTextureTexels; ++index) {
        same = same && texels[index] == again[index];
    }

    CHECK(same);

    // 사분면: 행 96 = 135° → 수직 0 값 20 ÷ 40.
    REQUIRE(BuildIesProfileTexels(quadrant.profile, out));
    CHECK(texels[usize{96} * IesProfileTextureSize] == Float16::FromFloat(0.5f).bits);
    CHECK(BuildIesProfileTexels(axial.profile, Span<uint16>(texels, 4)).Error() ==
          ErrorCode::InvalidArgument);
}

// 임포터 `texture_light_profile`: TextureLightProfile 출력, R16F 256² 원본(bulk = texel), UE 설정
// (clamp·HalfFloat·sRGB 끔·NoMipmaps·LOD 그룹·밝기·배율 1). 다시 임포트는 mipGen을 둔다. 해석
// 실패는 InvalidSource·CorruptData다.
TEST(IesProfile_Import) {
    TextureEnv env;
    REQUIRE(env.ready);
    const TextureImporter importer(TextureImportKind::LightProfile);
    CHECK(importer.Info().name == "texture_light_profile" &&
          importer.Info().outputType == TypeIdOf<TextureLightProfile>() &&
          importer.Info().optionsType == TypeId{});
    REQUIRE(importer.Info().extensions.Size() == 1);
    CHECK(importer.Info().extensions[0] == "ies");

    const AssetImportSource sources[] = {
        AssetImportSource{DefaultImportSourceRole, "a.ies", Bytes(AxialProfile)}};
    FakeImportContext context(env, sources, nullptr);
    TextureImporter run(TextureImportKind::LightProfile);
    REQUIRE(run.Import(context));
    CHECK(context.outputType == TypeIdOf<TextureLightProfile>());
    auto* profile = static_cast<TextureLightProfile*>(context.Imported());
    REQUIRE(profile != nullptr);
    CHECK(profile->source.format == TextureSourceFormat::R16F &&
          profile->source.sizeX == IesProfileTextureSize &&
          profile->source.sizeY == IesProfileTextureSize && profile->source.numSlices == 1 &&
          profile->source.numMips == 1);
    REQUIRE(context.bulk.Size() == IesProfileTextureTexels * sizeof(uint16));
    const uint16 first = static_cast<uint16>(context.bulk[0] | (context.bulk[1] << 8));
    CHECK(first == Float16::FromFloat(1.0f).bits);
    CHECK(profile->addressX == TextureAddress::Clamp &&
          profile->addressY == TextureAddress::Clamp &&
          profile->compressionSettings == TextureCompressionSettings::HalfFloat &&
          profile->srgb == 0 && profile->lodGroup == TextureGroup::IESLightProfile &&
          profile->mipGenSettings == TextureMipGenSettings::NoMipmaps && profile->neverStream == 1);
    CHECK(profile->brightness == 100.0f && profile->textureMultiplier == 1.0f);

    profile->mipGenSettings = TextureMipGenSettings::Sharpen4;
    FakeImportContext again(env, sources, nullptr, context.output);
    REQUIRE(run.Import(again));
    CHECK(profile->mipGenSettings == TextureMipGenSettings::Sharpen4);

    const AssetImportSource broken[] = {AssetImportSource{
        DefaultImportSourceRole, "b.ies", Bytes("TILT=NONE\n0 -1 1 1 1 1 2 0 0 0\n")}};
    FakeImportContext failed(env, broken, nullptr);
    CHECK(!run.Import(failed));
    CHECK(failed.failCode == AssetDiagnosticCode::InvalidSource && failed.failDetail == 0);
}

} // namespace ies_profile_tests_file
