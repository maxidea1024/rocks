#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <RenderData/MaterialEnums.h>
#include <Renderer/GBufferEncoding.h>
#include <TestSupport/Test.h>

// RS2a GBuffer 인코딩 시험이다(Docs/Design/Renderer 25.3절·25.5절): 법선 10 bit 왕복(축·대각·구
// 표본의 각 오차 상한, 해독 단위 길이), base color sRGB 8 bit 왕복(모든 byte와 선형 값),
// metallic·specular· roughness 8 bit, shading model 0–15(4 bit mask), Unlit 인코딩(UE
// SetGBufferForUnlit), UNORM 자르기 (범위 밖·NaN), RGB10A2 bit 배치.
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
        const GBufferSurface decoded = DecodeGBuffer(EncodeGBuffer(Lit(normal)));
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
            const GBufferSurface decoded = DecodeGBuffer(EncodeGBuffer(Lit(normal)));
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
        const GBufferTexels texels = EncodeGBuffer(surface);
        CHECK(texels.c[0] == value);
        CHECK(texels.c[1] == value);
        CHECK(texels.c[2] == value);
        CHECK(texels.c[3] == value);
        const GBufferSurface decoded = DecodeGBuffer(texels);
        CHECK(decoded.baseColor.x == linear.r);
        CHECK(math::Abs(decoded.ambientOcclusion - surface.ambientOcclusion) <= 1e-6f);
    }

    const float linears[] = {0.0f, 0.001f, 0.0031308f, 0.02f, 0.18f, 0.5f, 0.73f, 1.0f};
    for (const float value : linears) {
        GBufferSurface surface = Lit(Vec3(0.0f, 0.0f, 1.0f));
        surface.baseColor = Vec3(value, value, value);
        const GBufferTexels texels = EncodeGBuffer(surface);
        const LinearColor reference(value, value, value, 1.0f);
        CHECK(texels.c[0] == reference.ToSRGB().r);
        const GBufferSurface decoded = DecodeGBuffer(texels);
        // sRGB 공간 반 단계 안이다(선형 공간에서 재면 어두운 쪽 단계가 더 작다).
        const float encoded =
            LinearColor(decoded.baseColor.x, 0.0f, 0.0f, 1.0f).ToSRGB().r / 255.0f;
        CHECK(math::Abs(encoded - static_cast<float>(texels.c[0]) / 255.0f) <= 1e-6f);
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
        const GBufferSurface decoded = DecodeGBuffer(EncodeGBuffer(surface));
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
    const GBufferTexels texels = EncodeGBuffer(clamped);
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
        const GBufferTexels texels = EncodeGBuffer(surface);
        CHECK(texels.b[3] == model);
        CHECK(DecodeGBuffer(texels).shadingModel == model);
    }

    GBufferSurface masked = Lit(Vec3(0.0f, 0.0f, 1.0f));
    masked.shadingModel = MaxShadingModelCount + static_cast<uint32>(ShadingModel::DefaultLit);
    CHECK(DecodeGBuffer(EncodeGBuffer(masked)).shadingModel ==
          static_cast<uint32>(ShadingModel::DefaultLit));

    GBufferSurface unlit = Lit(Vec3(0.0f, 1.0f, 0.0f));
    unlit.shadingModel = static_cast<uint32>(ShadingModel::Unlit);
    unlit.metallic = 1.0f;
    unlit.ambientOcclusion = 0.5f;
    const GBufferTexels texels = EncodeGBuffer(unlit);
    CHECK(texels.a == 0);
    for (uint32 channel = 0; channel < 4; ++channel) {
        CHECK(texels.b[channel] == 0);
        CHECK(texels.c[channel] == 0);
    }

    const GBufferSurface decoded = DecodeGBuffer(GBufferTexels{});
    CHECK(decoded.shadingModel == static_cast<uint32>(ShadingModel::Unlit));
    CHECK(decoded.baseColor.x == 0.0f);
}

// RGB10A2 배치는 r bit 0–9, g 10–19, b 20–29, a 30–31이다(DXGI R10G10B10A2_UNORM).
TEST(GBufferEncoding_NormalBitLayout) {
    GBufferSurface surface = Lit(Vec3(1.0f, 0.0f, -1.0f));
    surface.perObjectData = 1.0f;
    const GBufferTexels texels = EncodeGBuffer(surface);
    CHECK((texels.a & render::GBufferNormalMax) == render::GBufferNormalMax);
    CHECK(((texels.a >> 10) & render::GBufferNormalMax) == 512u);
    CHECK(((texels.a >> 20) & render::GBufferNormalMax) == 0u);
    CHECK((texels.a >> 30) == render::GBufferAlphaMax);
    CHECK(DecodeGBuffer(texels).perObjectData == 1.0f);
}

} // namespace gbuffer_encoding_tests_file
