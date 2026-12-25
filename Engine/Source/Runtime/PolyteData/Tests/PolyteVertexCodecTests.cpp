#include <Platform/PlatformMath.h>
#include <Core/Math/MathUtility.h>
#include <PolyteData/PolyteVertexCodec.h>
#include <TestSupport/Test.h>

// Polyte 정점 값 인코딩의 시험이다(Docs/Design/Polyte 3.2절).
using namespace rocks;

namespace polyte_vertex_codec_tests_file {
namespace {

// 구 위에 고르게 흩은 방향이다.
Vec3 Direction(uint32 index, uint32 count) noexcept {
    const float z = 1.0f - 2.0f * (static_cast<float>(index) + 0.5f) / static_cast<float>(count);
    const float ring = math::Sqrt(1.0f - z * z);
    const float angle = static_cast<float>(index) * 2.39996323f;
    return Vec3(ring * math::Cos(angle), ring * math::Sin(angle), z);
}

} // namespace

TEST(PolyteVertexCodec_UvKeepsOrderAndPrecision) {
    CHECK(DecodePolyteUv(EncodePolyteUv(0.0f)) == 0.0f);
    CHECK(DecodePolyteUv(EncodePolyteUv(-0.0f)) == 0.0f);
    CHECK(DecodePolyteUv(EncodePolyteUv(1.0f)) == 1.0f);
    CHECK(DecodePolyteUv(EncodePolyteUv(-1.0f)) == -1.0f);
    CHECK(DecodePolyteUv(EncodePolyteUv(0.5f)) == 0.5f);
    CHECK(DecodePolyteUv(EncodePolyteUv(-37.25f)) == -37.25f);
    // 1에 아주 가까운 값은 1로 올라간다.
    CHECK(DecodePolyteUv(EncodePolyteUv(0.99999f)) == 1.0f);

    uint32 last = 0;
    for (int32 step = -4000; step <= 4000; ++step) {
        const float value = static_cast<float>(step) * 0.0037f;
        const uint32 code = EncodePolyteUv(value);
        CHECK(code < (1u << 20));
        CHECK(step == -4000 || code > last);
        last = code;
        const float restored = DecodePolyteUv(code);
        const float magnitude = math::Abs(value);
        CHECK(math::Abs(restored - value) <= (magnitude < 1.0f ? 1.0f : magnitude) / 32768.0f);
        CHECK(EncodePolyteUv(restored) == code);
    }

    // 표현하지 못하는 값이다.
    const float largest = DecodePolyteUv(EncodePolyteUv(1.0e20f));
    CHECK(largest > 2.0e9f && largest < 2147483648.0f);
    CHECK(DecodePolyteUv(EncodePolyteUv(-1.0e20f)) == -largest);
    CHECK(DecodePolyteUv(EncodePolyteUv(platform::PlatformMath::Infinity<float>())) == 0.0f);
    CHECK(DecodePolyteUv(EncodePolyteUv(platform::PlatformMath::QuietNaN<float>())) == 0.0f);
}

TEST(PolyteVertexCodec_NormalErrorFollowsTheBits) {
    constexpr uint32 Count = 4000;
    constexpr uint32 Bits[] = {8, 11, 15};
    // 네 격자점 가운데 가장 가까운 것을 고르므로 오차는 격자 간격의 반 대각선 이하다.
    constexpr float Limits[] = {0.0112f, 0.0014f, 0.0002f};
    for (uint32 part = 0; part < 3; ++part) {
        float worst = 0.0f;
        for (uint32 index = 0; index < Count; ++index) {
            const Vec3 direction = Direction(index, Count);
            const uint32 code = EncodePolyteNormal(direction, Bits[part]);
            CHECK(code < (1u << (Bits[part] * 2)));
            const Vec3 restored = DecodePolyteNormal(code, Bits[part]);
            CHECK(math::Abs(restored.Length() - 1.0f) < 1.0e-5f);
            worst = math::Max(worst, (restored - direction).Length());
        }

        CHECK(worst < Limits[part]);
        CHECK(worst > Limits[part] * 0.25f);
    }

    const Vec3 up = DecodePolyteNormal(EncodePolyteNormal(Vec3(), 8), 8);
    CHECK(up.z > 0.999f);
    const Vec3 scaled = DecodePolyteNormal(EncodePolyteNormal(Vec3(0.0f, 5.0f, 0.0f), 8), 8);
    CHECK(scaled.y > 0.999f);
}

TEST(PolyteVertexCodec_TangentStaysPerpendicular) {
    constexpr uint32 Count = 500;
    constexpr uint32 Bits = 7;
    for (uint32 index = 0; index < Count; ++index) {
        const Vec3 normal = Direction(index, Count);
        const PolyteTangentFrame frame = PolyteTangentFrameOf(normal);
        CHECK(math::Abs(Dot(frame.x, normal)) < 1.0e-5f);
        CHECK(math::Abs(Dot(frame.y, normal)) < 1.0e-5f);
        CHECK(math::Abs(Dot(frame.x, frame.y)) < 1.0e-5f);
        for (uint32 angle = 0; angle < (1u << Bits); angle += 5) {
            const Vec3 tangent = DecodePolyteTangent(angle, normal, Bits);
            CHECK(math::Abs(tangent.Length() - 1.0f) < 1.0e-5f);
            CHECK(math::Abs(Dot(tangent, normal)) < 1.0e-5f);
        }
    }

    // 축에 나란한 법선에서도 축을 만든다.
    constexpr Vec3 Axes[] = {Vec3(1.0f, 0.0f, 0.0f), Vec3(0.0f, 1.0f, 0.0f),
                             Vec3(0.0f, 0.0f, -1.0f)};
    for (const Vec3& axis : Axes) {
        const PolyteTangentFrame frame = PolyteTangentFrameOf(axis);
        CHECK(math::Abs(frame.x.Length() - 1.0f) < 1.0e-5f);
        CHECK(math::Abs(Dot(frame.x, axis)) < 1.0e-5f);
    }
}
} // namespace polyte_vertex_codec_tests_file
