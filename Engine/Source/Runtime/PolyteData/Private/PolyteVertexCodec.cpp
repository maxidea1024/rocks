#include <PolyteData/PolyteVertexCodec.h>

#include <Platform/Memory.h>
#include <Core/Math/MathUtility.h>
#include <Shared/PolyteLayout.h>

namespace rocks {

using namespace polyte_layout;

namespace {

namespace polyte_vertex_codec {

constexpr uint32 FloatOne = 0x3f800000u;
constexpr uint32 FloatHalf = 0x3f000000u;
constexpr uint32 FloatInfinity = 0x7f800000u;
constexpr uint32 FloatMantissaBits = 23;
constexpr uint32 MagnitudeMask = (1u << PolyteUvSignShift) - 1u;

float SignOf(float value) noexcept {
    return value >= 0.0f ? 1.0f : -1.0f;
}

} // namespace polyte_vertex_codec

} // namespace

uint32 EncodePolyteUv(float value) noexcept {
    using namespace polyte_vertex_codec;

    const uint32 bits = platform::BitCast<uint32>(value);
    const uint32 magnitudeBits = bits & 0x7fffffffu;
    if (magnitudeBits >= FloatInfinity) {
        return 1u << PolyteUvSignShift;
    }

    uint32 magnitude = 0;
    if (magnitudeBits < FloatOne) {
        const float scaled = platform::BitCast<float>(magnitudeBits) *
                             static_cast<float>(1u << PolyteUvMantissaBits);
        // double이라 0.5를 더해도 bit를 잃지 않는다. 올라가면 1.0의 부호가 되고 그것이 맞다.
        magnitude = static_cast<uint32>(static_cast<double>(scaled) + 0.5);
    } else {
        constexpr uint32 Shift = FloatMantissaBits - PolyteUvMantissaBits;
        magnitude = (magnitudeBits - FloatHalf + (1u << (Shift - 1))) >> Shift;
        magnitude = magnitude < MagnitudeMask ? magnitude : MagnitudeMask;
    }

    const bool negative = (bits >> 31) != 0 && magnitude != 0;
    return negative ? MagnitudeMask - magnitude : (1u << PolyteUvSignShift) + magnitude;
}

float DecodePolyteUv(uint32 code) noexcept {
    using namespace polyte_vertex_codec;

    const bool negative = (code >> PolyteUvSignShift) == 0;
    const uint32 magnitude = (negative ? ~code : code) & MagnitudeMask;
    const float value =
        magnitude < (1u << PolyteUvMantissaBits)
            ? static_cast<float>(magnitude) / static_cast<float>(1u << PolyteUvMantissaBits)
            : platform::BitCast<float>((magnitude << (FloatMantissaBits - PolyteUvMantissaBits)) +
                                       FloatHalf);
    return negative ? -value : value;
}

uint32 EncodePolyteNormal(const Vec3& normal, uint32 bits) noexcept {
    using namespace polyte_vertex_codec;

    Vec3 direction = normal;
    const float length = direction.Length();
    direction = length > 0.0f && length - length == 0.0f ? direction * (1.0f / length)
                                                         : Vec3(0.0f, 0.0f, 1.0f);

    const float sum = math::Abs(direction.x) + math::Abs(direction.y) + math::Abs(direction.z);
    float x = direction.x / sum;
    float y = direction.y / sum;
    if (direction.z < 0.0f) {
        const float wrapped = (1.0f - math::Abs(y)) * SignOf(x);
        y = (1.0f - math::Abs(x)) * SignOf(y);
        x = wrapped;
    }

    const uint32 last = (1u << bits) - 1u;
    const auto lower = [last](float coordinate) noexcept {
        const float place = (coordinate * 0.5f + 0.5f) * static_cast<float>(last);
        const float clamped = place > 0.0f ? place : 0.0f;
        const uint32 cell = static_cast<uint32>(clamped);
        return cell < last ? cell : last;
    };
    const uint32 baseX = lower(x);
    const uint32 baseY = lower(y);
    uint32 best = baseX | (baseY << bits);
    float bestDistance = 8.0f;
    for (uint32 corner = 0; corner < 4; ++corner) {
        const uint32 cornerX = baseX + (corner & 1u);
        const uint32 cornerY = baseY + (corner >> 1);
        if (cornerX > last || cornerY > last) {
            continue;
        }

        // 가까운 방향끼리는 cos 차이가 float 간격보다 작으므로 거리로 견준다.
        const uint32 code = cornerX | (cornerY << bits);
        const float distance = (DecodePolyteNormal(code, bits) - direction).LengthSquared();
        if (distance < bestDistance) {
            bestDistance = distance;
            best = code;
        }
    }

    return best;
}

Vec3 DecodePolyteNormal(uint32 code, uint32 bits) noexcept {
    using namespace polyte_vertex_codec;

    const uint32 last = (1u << bits) - 1u;
    const float scale = 2.0f / static_cast<float>(last);
    float x = static_cast<float>(code & last) * scale - 1.0f;
    float y = static_cast<float>((code >> bits) & last) * scale - 1.0f;
    const float z = 1.0f - math::Abs(x) - math::Abs(y);
    const float wrap = z < 0.0f ? -z : 0.0f;
    x -= wrap * SignOf(x);
    y -= wrap * SignOf(y);
    const Vec3 normal(x, y, z);
    return normal * (1.0f / normal.Length());
}

PolyteTangentFrame PolyteTangentFrameOf(const Vec3& normal) noexcept {
    // |x|가 |z| 이상이 되게 바꿔 두면 (−y, x, 0)의 길이가 0이 되지 않는다.
    const bool swapped = math::Abs(normal.z) > math::Abs(normal.x);
    const Vec3 local = swapped ? Vec3(normal.z, normal.y, normal.x) : normal;
    Vec3 x(-local.y, local.x, 0.0f);
    x = x * (1.0f / x.Length());
    Vec3 y = Cross(local, x);
    if (swapped) {
        x = Vec3(x.z, x.y, x.x);
        y = Vec3(y.z, y.y, y.x);
    }

    return PolyteTangentFrame{x, y};
}

Vec3 DecodePolyteTangent(uint32 angle, const Vec3& normal, uint32 bits) noexcept {
    const PolyteTangentFrame frame = PolyteTangentFrameOf(normal);
    const float radians =
        static_cast<float>(angle) * (2.0f * math::Pi<float> / static_cast<float>(1u << bits));
    return frame.x * math::Cos(radians) + frame.y * math::Sin(radians);
}

} // namespace rocks
