// 지형 높이·법선 부호(Docs/Design/Terrain 2.1절 6·7 — UE LandscapeDataAccess.h:30–71).
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Terrain/TerrainHeightCodec.h>

namespace rocks {

namespace {

// UE GetSafeNormal의 기본 허용 오차(길이 제곱 — UE_SMALL_NUMBER = 1.e-8f)다. float 상수를 double
// 인자로 넘기므로 값은 1e-8의 float 근사(9.99999993922529e-9)다.
constexpr double SafeNormalTolerance = static_cast<double>(1.0e-8f);
constexpr double MaxNormalByte = 255.0;
constexpr float HalfStep = 0.5f;

} // namespace

uint16 TerrainHeightCodec::FromLocalHeight(float localHeight) noexcept {
    ROCKS_ASSERT(!math::IsNaN(localHeight));
    // UE GetTexHeight: Clamp<float>(Height * LANDSCAPE_INV_ZSCALE + MidValue, 0, MaxValue)를
    // RoundToInt(float) = FloorToInt32(F + 0.5f)로 반올림한다(float 연산 그대로).
    const float scaled = math::Clamp(localHeight * InverseHeightScale + MidValue, 0.0f, MaxValue);
    return static_cast<uint16>(math::FloorToInt32(scaled + HalfStep));
}

TerrainPackedNormal TerrainHeightCodec::PackNormal(const Vec3d& normal) noexcept {
    // UE FVector::GetSafeNormal: 길이 제곱이 정확히 1이면 그대로, 허용 오차보다 작으면 0 벡터,
    // 아니면 1/sqrt를 곱한다.
    const double squareSum = normal.x * normal.x + normal.y * normal.y + normal.z * normal.z;
    Vec3d unit = normal;
    if (squareSum != 1.0) {
        if (squareSum < SafeNormalTolerance) {
            unit = Vec3d(0.0, 0.0, 0.0);
        } else {
            const double scale = 1.0 / math::Sqrt(squareSum);
            unit = Vec3d(normal.x * scale, normal.y * scale, normal.z * scale);
        }
    }

    TerrainPackedNormal packed;
    packed.x = static_cast<uint8>(math::Clamp(unit.x * NormalMid + NormalMid, 0.0, MaxNormalByte));
    packed.y = static_cast<uint8>(math::Clamp(unit.y * NormalMid + NormalMid, 0.0, MaxNormalByte));
    return packed;
}

Vec3d TerrainHeightCodec::UnpackNormal(TerrainPackedNormal packed) noexcept {
    // UE UnpackNormal: X·Y는 float 식으로 구해 double FVector에 담고, Z는 그 double 값으로
    // 계산한다.
    constexpr float ByteMax = 255.0f;
    const double x = 2.0f * static_cast<float>(packed.x) / ByteMax - 1.0f;
    const double y = 2.0f * static_cast<float>(packed.y) / ByteMax - 1.0f;
    const double z = math::Sqrt(math::Max(1.0 - (x * x + y * y), 0.0));
    return Vec3d(x, y, z);
}

} // namespace rocks
