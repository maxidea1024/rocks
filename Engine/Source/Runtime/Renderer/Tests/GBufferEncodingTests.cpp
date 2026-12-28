#include <Base/InitializerList.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/PlatformMath.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <TestSupport/Test.h>

// RS2a GBuffer 인코딩 시험이다(Docs/Design/Renderer 25.3절·25.5절): 법선 10 bit 왕복(축·대각·구
// 표본의 각 오차 상한, 해독 단위 길이), base color sRGB 8 bit 왕복(모든 byte와 선형 값),
// metallic·specular· roughness 8 bit, shading model 0–15(4 bit mask), Unlit 인코딩(UE
// SetGBufferForUnlit), UNORM 자르기 (범위 밖·NaN), RGB10A2 bit 배치, GBuffer D
// 모델(SubsurfaceProfile 행·opacity와 문턱 — 32.6.5절 RS9b1b3)과 표면 규칙.
using namespace rocks;

namespace gbuffer_encoding_tests_file {

using render::DecodeGBuffer;
using render::EncodeGBuffer;
using render::GBufferSurface;
using render::GBufferTexels;

namespace {

// 10 bit 양자화의 법선 성분 오차는 1/1023 이하(인코딩 공간 반 단계 × 2)다. 각 오차는 세 성분 오차의
// 길이(√3/1023 rad ≈ 0.0017)에 정규화 여유를 더한 상한으로 본다.
constexpr float NormalAngleBound = 0.002f;
constexpr float ByteHalfStep = 0.5f / 255.0f + 1e-6f;

float Angle(const Vec3& left, const Vec3& right) noexcept {
    const float cosine =
        math::Clamp(Dot(left, right) / (left.Length() * right.Length()), -1.0f, 1.0f);
    return math::Acos(cosine);
}

GBufferSurface Lit(const Vec3& normal) noexcept {
    GBufferSurface surface;
    surface.normal = normal;
    surface.baseColor = Vec3(0.25f, 0.5f, 0.75f);
    return surface;
}

} // namespace

// 축·대각 법선과 구 위 표본(위도·경도 격자)이 10 bit 양자화 오차 안에서 되돌아오고 해독 법선은 단위
// 길이다. 정규화하지 않은 법선(길이 2)도 방향이 같다(해독이 정규화한다 — UE와 같다).
TEST(GBufferEncoding_NormalRoundTrip) {
    const Vec3 fixed[] = {{1.0f, 0.0f, 0.0f},
                          {-1.0f, 0.0f, 0.0f},
                          {0.0f, 1.0f, 0.0f},
                          {0.0f, -1.0f, 0.0f},
                          {0.0f, 0.0f, 1.0f},
                          {0.0f, 0.0f, -1.0f},
                          {0.57735f, 0.57735f, 0.57735f},
                          {-0.57735f, 0.57735f, -0.57735f},
                          {0.70711f, -0.70711f, 0.0f},
                          {0.0f, 1.4f, 1.4f}};
    for (const Vec3& normal : fixed) {
        const GBufferSurface decoded = DecodeGBuffer(EncodeGBuffer(Lit(normal), {}), {});
        CHECK(Angle(decoded.normal, normal) <= NormalAngleBound);
        CHECK(math::Abs(decoded.normal.Length() - 1.0f) <= 1e-5f);
    }

    constexpr uint32 Latitudes = 33;
    constexpr uint32 Longitudes = 64;
    float worst = 0.0f;
    for (uint32 latitude = 0; latitude < Latitudes; ++latitude) {
        const float theta = math::Pi<float> * static_cast<float>(latitude) / (Latitudes - 1);
        for (uint32 longitude = 0; longitude < Longitudes; ++longitude) {
            const float phi = 2.0f * math::Pi<float> * static_cast<float>(longitude) / Longitudes;
            const Vec3 normal(math::Sin(theta) * math::Cos(phi), math::Sin(theta) * math::Sin(phi),
                              math::Cos(theta));
            const GBufferSurface decoded = DecodeGBuffer(EncodeGBuffer(Lit(normal), {}), {});
            worst = math::Max(worst, Angle(decoded.normal, normal));
        }
    }

    CHECK(worst <= NormalAngleBound);
    // 양자화가 실제로 일어난다(0 오차 경로가 아니다).
    CHECK(worst > 0.0f);
}

// 모든 sRGB byte의 선형 값은 같은 byte로 인코딩되고(왕복 일치), 임의 선형 값의 해독은 sRGB byte 반
// 단계 안이다. AO는 선형 8 bit다.
TEST(GBufferEncoding_BaseColorSrgbRoundTrip) {
    for (uint32 byte = 0; byte < 256; ++byte) {
        const uint8 value = static_cast<uint8>(byte);
        const LinearColor linear = LinearColor::FromSRGB(Color(value, value, value, value));
        GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
        surface.baseColor = Vec3(linear.r, linear.g, linear.b);
        surface.ambientOcclusion = static_cast<float>(byte) / 255.0f;
        const GBufferTexels texels = EncodeGBuffer(surface, {});
        CHECK(texels.c[0] == value);
        CHECK(texels.c[1] == value);
        CHECK(texels.c[2] == value);
        CHECK(texels.c[3] == value);
        const GBufferSurface decoded = DecodeGBuffer(texels, {});
        CHECK(decoded.baseColor.x == linear.r);
        CHECK(math::Abs(decoded.ambientOcclusion - surface.ambientOcclusion) <= 1e-6f);
    }

    const float linears[] = {0.0f, 0.001f, 0.0031308f, 0.02f, 0.18f, 0.5f, 0.73f, 1.0f};
    for (const float value : linears) {
        GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
        surface.baseColor = Vec3(value, value, value);
        const GBufferTexels texels = EncodeGBuffer(surface, {});
        const LinearColor reference(value, value, value, 1.0f);
        CHECK(texels.c[0] == reference.ToSRGB().r);
        const GBufferSurface decoded = DecodeGBuffer(texels, {});
        // sRGB 공간 반 단계 안이다(선형 공간에서 재면 어두운 쪽 단계가 더 작다).
        const float encoded =
            LinearColor(decoded.baseColor.x, 0.0f, 0.0f, 1.0f).ToSRGB().r / 255.0f;
        CHECK(math::Abs(encoded - static_cast<float>(texels.c[0]) / 255.0f) <= 1e-6f);
    }
}

// 구운 조명이 있는 view의 C 알파는 AO를 곱한 간접 조도다(30.6.8절 RS7e3). 노출을 곱한 값의 로그 한
// 칸 (2^(16/255) − 1 ≈ 4.4 %) 안에서 되돌아오고, 0은 byte 0이며 정확히 0으로 풀린다. 다른 byte는 끈
// view와 같다.
TEST(GBufferEncoding_BakedIrradiance) {
    const float exposures[] = {0.05f, 1.0f, 8.0f};
    const float irradiances[] = {0.0f, 0.02f, 0.3f, 1.0f, 12.0f};
    for (const float exposure : exposures) {
        render::GBufferShaderSettings settings;
        settings.bakedLighting = true;
        settings.preExposure = exposure;
        for (const float irradiance : irradiances) {
            GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
            surface.ambientOcclusion = 0.5f;
            surface.indirectIrradiance = irradiance;
            const GBufferTexels texels = EncodeGBuffer(surface, settings);
            const GBufferSurface decoded = DecodeGBuffer(texels, settings);
            CHECK(decoded.ambientOcclusion == 1.0f);
            if (irradiance == 0.0f) {
                CHECK(texels.c[3] == 0);
                CHECK(decoded.indirectIrradiance == 0.0f);
            } else {
                // 어두운 쪽은 로그의 하한 2^-8까지 더한 값이 한 칸 안이다.
                constexpr float HalfStep = 0.0222f;
                constexpr float BlackPoint = 1.0f / 256.0f;
                const float expected = irradiance * 0.5f;
                CHECK(math::Abs(decoded.indirectIrradiance - expected) <=
                      HalfStep * (expected + BlackPoint / exposure));
            }

            const GBufferTexels plain = EncodeGBuffer(surface, {});
            CHECK(plain.c[3] == 128);
            CHECK(plain.a == texels.a);
            for (uint32 channel = 0; channel < 4; ++channel) {
                CHECK(plain.b[channel] == texels.b[channel]);
                CHECK(plain.d[channel] == texels.d[channel]);
                CHECK((channel == 3 || plain.c[channel] == texels.c[channel]));
            }

            // 끈 view의 해독은 간접 조도를 1로 낸다.
            CHECK(DecodeGBuffer(plain, {}).indirectIrradiance == 1.0f);
        }
    }
}

// metallic·specular·roughness는 8 bit UNORM 반 단계 안이고, 범위 밖·NaN은 UNORM 변환처럼 자른다.
TEST(GBufferEncoding_MaterialChannels) {
    const float values[] = {0.0f, 0.04f, 0.45f, 0.5f, 0.999f, 1.0f};
    for (const float value : values) {
        GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
        surface.metallic = value;
        surface.specular = 1.0f - value;
        surface.roughness = value * 0.5f;
        const GBufferSurface decoded = DecodeGBuffer(EncodeGBuffer(surface, {}), {});
        CHECK(math::Abs(decoded.metallic - surface.metallic) <= ByteHalfStep);
        CHECK(math::Abs(decoded.specular - surface.specular) <= ByteHalfStep);
        CHECK(math::Abs(decoded.roughness - surface.roughness) <= ByteHalfStep);
    }

    GBufferSurface clamped = Lit(Vec3(0.0f, 0.0f, 1.0f));
    clamped.metallic = 2.0f;
    clamped.specular = -1.0f;
    clamped.roughness = platform::PlatformMath::QuietNaN<float>();
    clamped.baseColor = Vec3(4.0f, -1.0f, 0.5f);
    clamped.ambientOcclusion = 3.0f;
    const GBufferTexels texels = EncodeGBuffer(clamped, {});
    CHECK(texels.b[0] == 255);
    CHECK(texels.b[1] == 0);
    CHECK(texels.b[2] == 0);
    CHECK(texels.c[0] == 255);
    CHECK(texels.c[1] == 0);
    CHECK(texels.c[3] == 255);
}

// shading model 1–15는 4 bit 칸으로 되돌아오고 16 이상은 mask된다. Unlit(0)은 UE
// SetGBufferForUnlit처럼 A·C가 0이고 B가 (0, 0, 0, Unlit)이다 — 지운 GBuffer(전부 0)와 같아 조명
// pass가 건너뛴다.
TEST(GBufferEncoding_ShadingModelAndUnlit) {
    for (uint32 model = 1; model < MaxShadingModelCount; ++model) {
        GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
        surface.shadingModel = model;
        const GBufferTexels texels = EncodeGBuffer(surface, {});
        CHECK(texels.b[3] == model);
        CHECK(DecodeGBuffer(texels, {}).shadingModel == model);
        CHECK(DecodeGBuffer(texels, {}).staticLightingMarks == 0);
        // 정적 조명 표지는 모델 칸을 바꾸지 않고 서로 섞이지 않는다(30.6.7절 RS7e1·30.6.10절
        // RS7e4c).
        for (const uint32 marks :
             {render::GBufferStaticLightingBit, render::GBufferBaseSkyDiffuseBit,
              render::GBufferSingleSampleShadowBit, render::GBufferStaticLightingMarksMask}) {
            surface.staticLightingMarks = marks;
            const GBufferTexels marked = EncodeGBuffer(surface, {});
            CHECK(marked.b[3] == (marks | model));
            CHECK(DecodeGBuffer(marked, {}).shadingModel == model);
            CHECK(DecodeGBuffer(marked, {}).staticLightingMarks == marks);
        }

        // 표지 칸 밖의 bit는 싣지 않는다.
        surface.staticLightingMarks = ~render::GBufferStaticLightingMarksMask;
        CHECK(EncodeGBuffer(surface, {}).b[3] == model);
    }

    GBufferSurface masked = Lit(Vec3(0.0f, 0.0f, 1.0f));
    masked.shadingModel = MaxShadingModelCount + static_cast<uint32>(ShadingModel::DefaultLit);
    CHECK(DecodeGBuffer(EncodeGBuffer(masked, {}), {}).shadingModel ==
          static_cast<uint32>(ShadingModel::DefaultLit));

    GBufferSurface unlit = Lit(Vec3(0.0f, 1.0f, 0.0f));
    unlit.shadingModel = static_cast<uint32>(ShadingModel::Unlit);
    unlit.metallic = 1.0f;
    unlit.ambientOcclusion = 0.5f;
    unlit.staticLightingMarks = render::GBufferStaticLightingMarksMask;
    const GBufferTexels texels = EncodeGBuffer(unlit, {});
    CHECK(texels.a == 0);
    for (uint32 channel = 0; channel < 4; ++channel) {
        CHECK(texels.b[channel] == 0);
        CHECK(texels.c[channel] == 0);
    }

    const GBufferSurface decoded = DecodeGBuffer(GBufferTexels{}, {});
    CHECK(decoded.shadingModel == static_cast<uint32>(ShadingModel::Unlit));
    CHECK(decoded.baseColor.x == 0.0f);
}

// RGB10A2 배치는 r bit 0–9, g 10–19, b 20–29, a 30–31이다(DXGI R10G10B10A2_UNORM).
TEST(GBufferEncoding_NormalBitLayout) {
    GBufferSurface surface = Lit(Vec3(1.0f, 0.0f, -1.0f));
    surface.perObjectData = 1.0f;
    const GBufferTexels texels = EncodeGBuffer(surface, {});
    CHECK((texels.a & render::GBufferNormalMax) == render::GBufferNormalMax);
    CHECK(((texels.a >> 10) & render::GBufferNormalMax) == 512u);
    CHECK(((texels.a >> 20) & render::GBufferNormalMax) == 0u);
    CHECK((texels.a >> 30) == render::GBufferAlphaMax);
    CHECK(DecodeGBuffer(texels, {}).perObjectData == 1.0f);
}

// GBuffer D(32.3절 RS9a1 — UE SetGBufferForShadingModel 배치): Subsurface·TwoSidedFoliage rgb =
// √색·a = opacity, ClearCoat (coat, coat roughness, 0, 0), Cloth rgb = √fuzz·a = cloth, 나머지
// 모델은 0이고 해독도 D를 읽지 않는다. 해독 색은 byte 제곱이라 √ 공간 반 단계 안이다.
TEST(GBufferEncoding_CustomData) {
    for (uint32 model = 0; model < MaxShadingModelCount; ++model) {
        const bool expected = model == static_cast<uint32>(ShadingModel::Subsurface) ||
                              model == static_cast<uint32>(ShadingModel::ClearCoat) ||
                              model == static_cast<uint32>(ShadingModel::SubsurfaceProfile) ||
                              model == static_cast<uint32>(ShadingModel::TwoSidedFoliage) ||
                              model == static_cast<uint32>(ShadingModel::Cloth) ||
                              model == static_cast<uint32>(ShadingModel::Eye) ||
                              model == static_cast<uint32>(ShadingModel::Hair) ||
                              model == static_cast<uint32>(ShadingModel::Toon);
        CHECK(render::ShadingModelUsesGBufferD(model) == expected);
    }

    CHECK(!render::ShadingModelUsesGBufferD(MaxShadingModelCount));

    GBufferSurface subsurface = Lit(Vec3(0.0f, 0.0f, 1.0f));
    subsurface.shadingModel = static_cast<uint32>(ShadingModel::Subsurface);
    subsurface.subsurfaceColor = Vec3(0.25f, 1.0f, 0.0f);
    subsurface.opacity = 0.5f;
    GBufferTexels texels = EncodeGBuffer(subsurface, {});
    CHECK(texels.d[0] == 128 && texels.d[1] == 255 && texels.d[2] == 0 && texels.d[3] == 128);
    GBufferSurface decoded = DecodeGBuffer(texels, {});
    CHECK(math::Abs(math::Sqrt(decoded.subsurfaceColor.x) - 0.5f) <= ByteHalfStep);
    CHECK(decoded.subsurfaceColor.y == 1.0f && decoded.subsurfaceColor.z == 0.0f);
    CHECK(math::Abs(decoded.opacity - 0.5f) <= ByteHalfStep);

    subsurface.shadingModel = static_cast<uint32>(ShadingModel::TwoSidedFoliage);
    subsurface.subsurfaceColor = Vec3(2.0f, -1.0f, 0.36f);
    texels = EncodeGBuffer(subsurface, {});
    CHECK(texels.d[0] == 255 && texels.d[1] == 0 && texels.d[2] == 153);

    GBufferSurface coat = Lit(Vec3(0.0f, 0.0f, 1.0f));
    coat.shadingModel = static_cast<uint32>(ShadingModel::ClearCoat);
    coat.customData0 = 1.0f;
    coat.customData1 = 0.2f;
    coat.subsurfaceColor = Vec3(1.0f, 1.0f, 1.0f);
    texels = EncodeGBuffer(coat, {});
    CHECK(texels.d[0] == 255 && texels.d[1] == 51 && texels.d[2] == 0 && texels.d[3] == 0);
    decoded = DecodeGBuffer(texels, {});
    CHECK(decoded.customData0 == 1.0f && math::Abs(decoded.customData1 - 0.2f) <= ByteHalfStep);
    CHECK(decoded.subsurfaceColor.x == 0.0f && decoded.opacity == 0.0f);

    GBufferSurface cloth = Lit(Vec3(0.0f, 0.0f, 1.0f));
    cloth.shadingModel = static_cast<uint32>(ShadingModel::Cloth);
    cloth.subsurfaceColor = Vec3(1.0f, 0.0f, 1.0f);
    cloth.customData0 = 0.75f;
    cloth.opacity = 1.0f;
    texels = EncodeGBuffer(cloth, {});
    CHECK(texels.d[0] == 255 && texels.d[1] == 0 && texels.d[3] == 191);
    decoded = DecodeGBuffer(texels, {});
    CHECK(math::Abs(decoded.customData0 - 0.75f) <= ByteHalfStep && decoded.opacity == 0.0f);

    // D를 쓰지 않는 모델은 0이고 D byte가 있어도 해독이 읽지 않는다(UE HasCustomGBufferData).
    GBufferSurface lit = Lit(Vec3(0.0f, 0.0f, 1.0f));
    lit.subsurfaceColor = Vec3(1.0f, 1.0f, 1.0f);
    lit.opacity = 1.0f;
    texels = EncodeGBuffer(lit, {});
    CHECK(texels.d[0] == 0 && texels.d[3] == 0);
    texels.d[0] = 255;
    texels.d[3] = 255;
    decoded = DecodeGBuffer(texels, {});
    CHECK(decoded.subsurfaceColor.x == 0.0f && decoded.opacity == 0.0f);
}

// SubsurfaceProfile D(32.6.5절 RS9b1b3 — UE EncodeSubsurfaceProfile): r = profile 행 / 255(행 번호
// 그대로 byte), g·b = 0, a = opacity. 해독은 행 값과 opacity를 되돌리고 subsurface 색은 읽지
// 않는다.
TEST(GBufferEncoding_SubsurfaceProfile) {
    const uint32 rows[] = {0, 1, 7, 128, 255};
    for (const uint32 row : rows) {
        GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
        surface.shadingModel = static_cast<uint32>(ShadingModel::SubsurfaceProfile);
        surface.subsurfaceProfile = static_cast<float>(row) / 255.0f;
        surface.opacity = 0.75f;
        surface.subsurfaceColor = Vec3(1.0f, 1.0f, 1.0f);
        const GBufferTexels texels = EncodeGBuffer(surface, {});
        CHECK(texels.b[3] == static_cast<uint8>(ShadingModel::SubsurfaceProfile));
        CHECK(texels.d[0] == row && texels.d[1] == 0 && texels.d[2] == 0 && texels.d[3] == 191);
        const GBufferSurface decoded = DecodeGBuffer(texels, {});
        CHECK(decoded.shadingModel == static_cast<uint32>(ShadingModel::SubsurfaceProfile));
        CHECK(decoded.subsurfaceProfile == static_cast<float>(row) / 255.0f);
        CHECK(math::Abs(decoded.opacity - 0.75f) <= ByteHalfStep);
        CHECK(decoded.subsurfaceColor.x == 0.0f && decoded.customData0 == 0.0f);
    }

    // 다른 모델은 profile 값을 쓰지도 읽지도 않는다.
    GBufferSurface lit = Lit(Vec3(0.0f, 0.0f, 1.0f));
    lit.subsurfaceProfile = 1.0f;
    GBufferTexels texels = EncodeGBuffer(lit, {});
    CHECK(texels.d[0] == 0);
    texels.d[0] = 200;
    CHECK(DecodeGBuffer(texels, {}).subsurfaceProfile == 0.0f);
}

// Eye D(32.10절 RS9b5a — UE ShadingModelsMaterial.ush:148–196, IRIS_NORMAL 0): r = profile, g·b =
// IrisPlaneNormal 팔면체 코드, a = 1 − IrisMask, B r = IrisDistance(저장 metallic). 해독은 IrisMask
// = 1 − D.a, IrisDistance = B r을 되돌린다. 표면 규칙은 두 칸을 [0, 1]로 자르고 opacity 문턱 규칙은
// 없다.
TEST(GBufferEncoding_Eye) {
    GBufferSurface eye = Lit(Vec3(0.0f, 0.0f, 1.0f));
    eye.shadingModel = static_cast<uint32>(ShadingModel::Eye);
    eye.metallic = 0.9f;
    eye.subsurfaceProfile = 5.0f / 255.0f;
    eye.irisPlaneNormalCode = Vec2(0.25f, 0.75f);
    eye.customData0 = 0.75f;
    eye.customData1 = 0.6f;
    eye.opacity = 0.0f;
    const GBufferSurface ruled = render::ApplyShadingModelSurfaceRules(eye);
    CHECK(ruled.shadingModel == static_cast<uint32>(ShadingModel::Eye));
    const GBufferTexels texels = EncodeGBuffer(ruled, {});
    CHECK(texels.b[3] == static_cast<uint8>(ShadingModel::Eye));
    CHECK(texels.b[0] == 153);
    CHECK(texels.d[0] == 5 && texels.d[1] == 64 && texels.d[2] == 191 && texels.d[3] == 64);
    const GBufferSurface decoded = DecodeGBuffer(texels, {});
    CHECK(decoded.subsurfaceProfile == 5.0f / 255.0f);
    CHECK(math::Abs(decoded.irisPlaneNormalCode.x - 0.25f) <= ByteHalfStep &&
          math::Abs(decoded.irisPlaneNormalCode.y - 0.75f) <= ByteHalfStep);
    CHECK(math::Abs(decoded.customData0 - 0.75f) <= ByteHalfStep);
    CHECK(math::Abs(decoded.customData1 - 0.6f) <= ByteHalfStep);
    CHECK(decoded.customData1 == decoded.metallic);

    // 범위 밖 IrisMask·IrisDistance는 [0, 1]로 잘리고 Eye 그대로다(문턱 없음).
    eye.customData0 = 2.0f;
    eye.customData1 = -1.0f;
    const GBufferSurface clamped = render::ApplyShadingModelSurfaceRules(eye);
    CHECK(clamped.shadingModel == static_cast<uint32>(ShadingModel::Eye));
    CHECK(clamped.customData0 == 1.0f && clamped.customData1 == 0.0f);
    const GBufferTexels clampedTexels = EncodeGBuffer(clamped, {});
    CHECK(clampedTexels.d[3] == 0 && clampedTexels.b[0] == 0);
}

// Hair D(32.11절 RS9c — UE ShadingModelsMaterial.ush:132–137): xy = oct(법선) × 0.5 + 0.5, z =
// Backlit, w = 0. 해독은 Backlit만 되돌린다. 표면 규칙은 Backlit을 [0, 1]로 자른다.
TEST(GBufferEncoding_Hair) {
    GBufferSurface hair = Lit(Vec3(0.0f, 0.0f, 1.0f));
    hair.shadingModel = static_cast<uint32>(ShadingModel::Hair);
    hair.customData0 = 0.5f;
    GBufferTexels texels = EncodeGBuffer(render::ApplyShadingModelSurfaceRules(hair), {});
    CHECK(texels.d[0] == 128 && texels.d[1] == 128 && texels.d[2] == 128 && texels.d[3] == 0);
    CHECK(math::Abs(DecodeGBuffer(texels, {}).customData0 - 0.5f) <= ByteHalfStep);
    // 법선 (1, 0, 0)은 oct (1, 0) → (255, 128), 아래 반구 (0, 0, −1)은 접혀 (1, 1) → (255, 255)다.
    hair.normal = Vec3(1.0f, 0.0f, 0.0f);
    texels = EncodeGBuffer(hair, {});
    CHECK(texels.d[0] == 255 && texels.d[1] == 128);
    hair.normal = Vec3(0.0f, 0.0f, -1.0f);
    texels = EncodeGBuffer(hair, {});
    CHECK(texels.d[0] == 255 && texels.d[1] == 255);
    hair.customData0 = 2.0f;
    CHECK(render::ApplyShadingModelSurfaceRules(hair).customData0 == 1.0f);
}

// Toon D(Docs/Design/ToonShading 6.4절): 네 byte가 U 12 bit, V 12 bit, profile 번호 8 bit의 little
// endian 묶음이다. 패턴 UV는 반 단계 안, 번호는 그대로이고 푼 값을 다시 담아도 byte가 같다.
TEST(GBufferEncoding_Toon) {
    GBufferSurface toon = Lit(Vec3(0.0f, 0.0f, 1.0f));
    toon.shadingModel = static_cast<uint32>(ShadingModel::Toon);
    toon.customData0 = 1.0f;
    toon.customData1 = 0.0f;
    toon.subsurfaceProfile = 45.0f / 255.0f;
    GBufferTexels texels = EncodeGBuffer(render::ApplyShadingModelSurfaceRules(toon), {});
    CHECK(texels.b[3] == static_cast<uint8>(ShadingModel::Toon));
    CHECK(texels.d[0] == 0xFF && texels.d[1] == 0x0F && texels.d[2] == 0 && texels.d[3] == 45);

    // V 0x801 = 2049 / 4095는 가운데 byte의 위 네 bit와 셋째 byte에 나뉜다.
    toon.customData0 = 0.0f;
    toon.customData1 = 2049.0f / 4095.0f;
    texels = EncodeGBuffer(toon, {});
    CHECK(texels.d[0] == 0 && texels.d[1] == 0x10 && texels.d[2] == 0x80);

    constexpr float PatternHalfStep = 0.5f / 4095.0f + 1.0e-6f;
    for (uint32 step = 0; step <= 64; ++step) {
        toon.customData0 = static_cast<float>(step) / 64.0f;
        toon.customData1 = 1.0f - toon.customData0 * 0.7f;
        toon.subsurfaceProfile = static_cast<float>(step * 3) / 255.0f;
        texels = EncodeGBuffer(toon, {});
        const GBufferSurface decoded = DecodeGBuffer(texels, {});
        CHECK(math::Abs(decoded.customData0 - toon.customData0) <= PatternHalfStep);
        CHECK(math::Abs(decoded.customData1 - toon.customData1) <= PatternHalfStep);
        CHECK(decoded.subsurfaceProfile == toon.subsurfaceProfile);
        CHECK(decoded.opacity == 0.0f && decoded.subsurfaceColor.x == 0.0f);
        const GBufferTexels again = EncodeGBuffer(decoded, {});
        for (usize index = 0; index < 4; ++index) {
            CHECK(again.d[index] == texels.d[index]);
        }
    }

    toon.customData0 = 2.0f;
    toon.customData1 = -1.0f;
    toon.subsurfaceProfile = 3.0f;
    const GBufferSurface clamped = render::ApplyShadingModelSurfaceRules(toon);
    CHECK(clamped.shadingModel == static_cast<uint32>(ShadingModel::Toon));
    CHECK(clamped.customData0 == 1.0f && clamped.customData1 == 0.0f);
    CHECK(clamped.subsurfaceProfile == 1.0f);
}

// Eye 홍채 법선 설정(32.10.4절 RS9b5b — UE IRIS_NORMAL): B r·g = caustic 코드, D g·b = 홍채
// 코드(차이 코드 그대로), a = 1 − IrisMask. 해독은 caustic 코드 = (B r, B g), specular 0.25,
// IrisDistance 0이다. 설정을 끈 해독은 같은 byte를 IrisDistance·specular로 읽는다.
TEST(GBufferEncoding_EyeIrisNormal) {
    GBufferSurface eye = Lit(Vec3(0.0f, 0.0f, 1.0f));
    eye.shadingModel = static_cast<uint32>(ShadingModel::Eye);
    eye.specular = render::IrisNormalSpecular;
    eye.subsurfaceProfile = 2.0f / 255.0f;
    eye.customData0 = 0.5f;
    eye.customData1 = 0.6f;
    eye.irisCausticCode = Vec2(render::IrisNormalEncodeBias, 0.75f);
    eye.irisPlaneNormalCode = Vec2(0.25f, render::IrisNormalEncodeBias);
    const GBufferTexels texels = EncodeGBuffer(eye, {false, true});
    CHECK(texels.b[0] == 128 && texels.b[1] == 191);
    CHECK(texels.d[0] == 2 && texels.d[1] == 64 && texels.d[2] == 128 && texels.d[3] == 128);
    const GBufferSurface decoded = DecodeGBuffer(texels, {false, true});
    CHECK(decoded.specular == render::IrisNormalSpecular && decoded.customData1 == 0.0f);
    CHECK(math::Abs(decoded.irisCausticCode.x - render::IrisNormalEncodeBias) <= ByteHalfStep &&
          math::Abs(decoded.irisCausticCode.y - 0.75f) <= ByteHalfStep);
    CHECK(math::Abs(decoded.irisPlaneNormalCode.x - 0.25f) <= ByteHalfStep);
    CHECK(math::Abs(decoded.customData0 - 0.5f) <= ByteHalfStep);
    const GBufferSurface off = DecodeGBuffer(texels, {});
    CHECK(off.customData1 == off.metallic && off.specular == 191.0f / 255.0f);
}

// 표면 규칙(셰이더 ApplyShadingModelSurfaceRules와 같다): SubsurfaceProfile은 opacity가 문턱 0.1
// 이하이면 DefaultLit이 되어 D가 0이고(UE SSSS_OPACITY_THRESHOLD_EPS — 같은 float 값에서 경계),
// 넘으면 그대로다. profile·opacity는 [0, 1]로, ClearCoat·Cloth 칸과 바닥층 roughness도 자른다.
TEST(GBufferEncoding_SurfaceRules) {
    CHECK(render::SubsurfaceProfileOpacityThreshold == 0.1f);
    GBufferSurface profile = Lit(Vec3(0.0f, 0.0f, 1.0f));
    profile.shadingModel = static_cast<uint32>(ShadingModel::SubsurfaceProfile);
    profile.subsurfaceProfile = 3.0f / 255.0f;

    const float below[] = {0.0f, 0.05f, 0.1f, -1.0f};
    for (const float opacity : below) {
        profile.opacity = opacity;
        const GBufferSurface ruled = render::ApplyShadingModelSurfaceRules(profile);
        CHECK(ruled.shadingModel == static_cast<uint32>(ShadingModel::DefaultLit));
        const GBufferTexels texels = EncodeGBuffer(ruled, {});
        CHECK(texels.b[3] == static_cast<uint8>(ShadingModel::DefaultLit));
        CHECK(texels.d[0] == 0 && texels.d[1] == 0 && texels.d[2] == 0 && texels.d[3] == 0);
    }

    const float above[] = {0.1001f, 0.5f, 1.0f};
    for (const float opacity : above) {
        profile.opacity = opacity;
        const GBufferSurface ruled = render::ApplyShadingModelSurfaceRules(profile);
        CHECK(ruled.shadingModel == static_cast<uint32>(ShadingModel::SubsurfaceProfile));
        CHECK(ruled.opacity == opacity);
        const GBufferTexels texels = EncodeGBuffer(ruled, {});
        CHECK(texels.d[0] == 3 && texels.d[3] == static_cast<uint8>(opacity * 255.0f + 0.5f));
    }

    // NaN opacity는 0으로 잘려 문턱 아래다(DefaultLit·D 0). 범위 밖 profile·opacity는 [0, 1]이다.
    profile.opacity = platform::PlatformMath::QuietNaN<float>();
    const GBufferSurface nanRuled = render::ApplyShadingModelSurfaceRules(profile);
    CHECK(nanRuled.shadingModel == static_cast<uint32>(ShadingModel::DefaultLit));
    const GBufferTexels nanTexels = EncodeGBuffer(nanRuled, {});
    CHECK(nanTexels.d[0] == 0 && nanTexels.d[1] == 0 && nanTexels.d[2] == 0 && nanTexels.d[3] == 0);
    profile.opacity = 2.0f;
    profile.subsurfaceProfile = 1.5f;
    GBufferSurface ruled = render::ApplyShadingModelSurfaceRules(profile);
    CHECK(ruled.opacity == 1.0f && ruled.subsurfaceProfile == 1.0f);

    GBufferSurface coat = Lit(Vec3(0.0f, 0.0f, 1.0f));
    coat.shadingModel = static_cast<uint32>(ShadingModel::ClearCoat);
    coat.customData0 = 1.5f;
    coat.customData1 = -0.5f;
    coat.roughness = 1.0f;
    ruled = render::ApplyShadingModelSurfaceRules(coat);
    CHECK(ruled.customData0 == 1.0f && ruled.customData1 == 0.0f);
    CHECK(ruled.roughness == 254.0f / 255.0f);
    // NaN roughness는 셰이더 clamp(fmax → fmin)처럼 0이다.
    coat.roughness = platform::PlatformMath::QuietNaN<float>();
    CHECK(render::ApplyShadingModelSurfaceRules(coat).roughness == 0.0f);

    GBufferSurface cloth = Lit(Vec3(0.0f, 0.0f, 1.0f));
    cloth.shadingModel = static_cast<uint32>(ShadingModel::Cloth);
    cloth.customData0 = 3.0f;
    cloth.subsurfaceColor = Vec3(2.0f, -1.0f, 0.5f);
    ruled = render::ApplyShadingModelSurfaceRules(cloth);
    CHECK(ruled.customData0 == 1.0f);
    CHECK(ruled.subsurfaceColor.x == 1.0f && ruled.subsurfaceColor.y == 0.0f &&
          ruled.subsurfaceColor.z == 0.5f);

    // DefaultLit은 그대로다(D 칸 값도 자르지 않는다 — 셰이더와 같다).
    GBufferSurface lit = Lit(Vec3(0.0f, 0.0f, 1.0f));
    lit.opacity = 5.0f;
    lit.roughness = 1.0f;
    ruled = render::ApplyShadingModelSurfaceRules(lit);
    CHECK(ruled.opacity == 5.0f && ruled.roughness == 1.0f);
}

// ClearCoat 아래 법선(32.4절 RS9a2 — UE r.ClearCoatNormal): 저장 값은 (oct(아래) − oct(위)) × 0.25
// + 128/255이고 a = x, z = y다. 같은 법선은 128/255(byte 128)이고 해독이 위 법선을 되돌린다. 차이가
// 크면 UNORM이 자른다. 설정이 꺼지면 z·a는 0이고 해독 아래 법선은 위 법선이다. 인코딩은 양자화 전
// 위 법선, 해독은 GBuffer A 해독 법선 기준이다(비대칭 — 오차는 byte 반 단계 × 4의 팔면체 거리 안).
TEST(GBufferEncoding_ClearCoatBottomNormal) {
    constexpr float CodeTolerance = 1e-6f;
    constexpr float CenterCode = 128.0f / 255.0f;
    // byte 반 단계(0.5/255) × 해독 배율 4의 팔면체 좌표 오차에 GBuffer A 위 법선 오차와 팔면체
    // 사상의 늘어남을 더한 각 상한이다(표본 구에서 잰 최댓값 약 0.029 rad).
    constexpr float BottomNormalAngleBound = 0.035f;
    // 위 법선이 아래 반구의 팔면체 접힘 선(x = 0·y = 0) 가까이면 GBuffer A 10 bit 양자화가 접힘
    // 쪽을 바꿔 oct(위)가 크게 달라진다 — 인코딩·해독 비대칭이 UE에서도 아래 법선을 크게 틀리게
    // 하는 자리다(32.4.3절). 적도는 팔면체 사상이 연속이라 해당하지 않는다. 그 거리(성분 범위
    // [−1, 1]의 10 bit 한 code 단계 — 뒤집힘이 생기는 반 단계를 덮는다) 안의 표본은 상한 대조에서
    // 뺀다.
    constexpr float FoldSeamDistance = 2.0f / 1023.0f;
    const Vec3 up(0.0f, 0.0f, 1.0f);

    const render::ClearCoatBottomNormalCode same = render::EncodeClearCoatBottomNormal(up, up);
    CHECK(math::Abs(same.a - CenterCode) <= CodeTolerance);
    CHECK(math::Abs(same.z - CenterCode) <= CodeTolerance);
    CHECK(Angle(render::DecodeClearCoatBottomNormal(same, up), up) <= 1e-6f);

    // oct((0.35, −0.25, 0.9)) = (0.35, −0.25) / 1.5, oct(+Z) = 0.
    const Vec3 tilted = Vec3(0.35f, -0.25f, 0.9f) / Vec3(0.35f, -0.25f, 0.9f).Length();
    const render::ClearCoatBottomNormalCode code = render::EncodeClearCoatBottomNormal(tilted, up);
    CHECK(math::Abs(code.a - (0.35f / 1.5f * 0.25f + CenterCode)) <= CodeTolerance);
    CHECK(math::Abs(code.z - (-0.25f / 1.5f * 0.25f + CenterCode)) <= CodeTolerance);
    CHECK(Angle(render::DecodeClearCoatBottomNormal(code, up), tilted) <= 1e-5f);
    // 정규화하지 않은 아래 법선도 같은 값이다(팔면체 사상의 L1 정규화).
    const render::ClearCoatBottomNormalCode scaled =
        render::EncodeClearCoatBottomNormal(tilted * 3.0f, up);
    CHECK(math::Abs(scaled.a - code.a) <= CodeTolerance);

    GBufferSurface coat = Lit(up);
    coat.shadingModel = static_cast<uint32>(ShadingModel::ClearCoat);
    coat.customData0 = 1.0f;
    coat.customData1 = 0.2f;
    coat.clearCoatBottomNormal = up;
    GBufferTexels texels = EncodeGBuffer(coat, {true});
    CHECK(texels.d[0] == 255 && texels.d[1] == 51 && texels.d[2] == 128 && texels.d[3] == 128);
    GBufferSurface decoded = DecodeGBuffer(texels, {true});
    CHECK(Angle(decoded.clearCoatBottomNormal, decoded.normal) <= 1e-5f);

    // 설정이 꺼지면 z·a는 0이고(UE 기본) 해독 아래 법선은 위 법선이다.
    coat.clearCoatBottomNormal = tilted;
    texels = EncodeGBuffer(coat, {});
    CHECK(texels.d[2] == 0 && texels.d[3] == 0);
    decoded = DecodeGBuffer(texels, {});
    CHECK(decoded.clearCoatBottomNormal.x == decoded.normal.x &&
          decoded.clearCoatBottomNormal.y == decoded.normal.y &&
          decoded.clearCoatBottomNormal.z == decoded.normal.z);
    texels = EncodeGBuffer(coat, {true});
    decoded = DecodeGBuffer(texels, {true});
    CHECK(Angle(decoded.clearCoatBottomNormal, tilted) <= BottomNormalAngleBound);
    // ClearCoat가 아닌 모델은 설정이 켜져도 D z·a를 쓰지 않고 아래 법선은 위 법선이다.
    GBufferSurface lit = Lit(up);
    lit.clearCoatBottomNormal = tilted;
    texels = EncodeGBuffer(lit, {true});
    CHECK(texels.d[2] == 0 && texels.d[3] == 0);
    CHECK(DecodeGBuffer(texels, {true}).clearCoatBottomNormal.z ==
          DecodeGBuffer(texels, {}).normal.z);

    // 차이가 범위를 넘으면 UNORM이 자른다: oct(−X) = (−1, 0), oct(+X) = (1, 0) — 차이 2면 저장 값
    // 0.5 + 128/255 > 1이다(차이 −2는 0.5/255라 아래로는 잘리지 않는다).
    coat.normal = Vec3(-1.0f, 0.0f, 0.0f);
    coat.clearCoatBottomNormal = Vec3(1.0f, 0.0f, 0.0f);
    CHECK(render::EncodeClearCoatBottomNormal(coat.clearCoatBottomNormal, coat.normal).a > 1.0f);
    texels = EncodeGBuffer(coat, {true});
    CHECK(texels.d[3] == 255 && texels.d[2] == 128);

    // 구 위 위 법선과 기울인 아래 법선의 GBuffer 왕복(인코딩은 양자화 전 위 법선, 해독은 GBuffer A
    // 해독 법선)이다. 저장 값이 잘리는 표본과 접힘 선 가까운 위 법선은 건너뛴다.
    constexpr uint32 Latitudes = 17;
    constexpr uint32 Longitudes = 32;
    const Vec3 offset(0.2f, -0.15f, 0.1f);
    float worst = 0.0f;
    uint32 compared = 0;
    for (uint32 latitude = 0; latitude < Latitudes; ++latitude) {
        const float theta = math::Pi<float> * static_cast<float>(latitude) / (Latitudes - 1);
        for (uint32 longitude = 0; longitude < Longitudes; ++longitude) {
            const float phi = 2.0f * math::Pi<float> * static_cast<float>(longitude) / Longitudes;
            const Vec3 top(math::Sin(theta) * math::Cos(phi), math::Sin(theta) * math::Sin(phi),
                           math::Cos(theta));
            const Vec3 bottom = (top + offset) / (top + offset).Length();
            const render::ClearCoatBottomNormalCode raw =
                render::EncodeClearCoatBottomNormal(bottom, top);
            const bool foldSeam =
                top.z < 0.0f && math::Min(math::Abs(top.x), math::Abs(top.y)) < FoldSeamDistance;
            if (raw.a < 0.0f || raw.a > 1.0f || raw.z < 0.0f || raw.z > 1.0f || foldSeam) {
                continue;
            }

            coat.normal = top;
            coat.clearCoatBottomNormal = bottom;
            const GBufferSurface stored = DecodeGBuffer(EncodeGBuffer(coat, {true}), {true});
            worst = math::Max(worst, Angle(stored.clearCoatBottomNormal, bottom));
            ++compared;
        }
    }

    CHECK(compared >= Latitudes * Longitudes / 2);
    CHECK(worst <= BottomNormalAngleBound);
    CHECK(worst > 0.0f);
}

} // namespace gbuffer_encoding_tests_file
