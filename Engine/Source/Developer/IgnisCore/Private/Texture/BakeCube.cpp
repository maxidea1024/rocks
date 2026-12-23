#include <IgnisCore/Texture/BakeCube.h>

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <IgnisCore/Texture/BakeTextureBlend.h>

namespace rocks::bake_texture {

namespace bake_cube_file {

namespace {

// 면 밖 texel의 이웃 면 대응에 쓰는 바깥 거리다(texel 반 — 대응이 이웃 면 가장자리 texel 안쪽에
// 떨어진다).
constexpr double EdgeOffsetTexels = 0.5;

// [−1, 1] 좌표의 texel 번호다(면 안으로 자른다 — 좌표가 정확히 1이면 마지막 칸).
uint32 TexelIndex(double coordinate, uint32 size) noexcept {
    const double index = deterministic::Floor((coordinate + 1.0) * 0.5 * size);
    return static_cast<uint32>(math::Clamp(index, 0.0, static_cast<double>(size - 1)));
}

const LinearColor& FaceTexel(const LinearColor* faces, uint32 size, uint32 face, uint32 x,
                             uint32 y) noexcept {
    return faces[(static_cast<usize>(face) * size + y) * size + x];
}

// 가장 큰 축의 면이다(같으면 Z, Y, X 순).
uint32 MajorFace(const Vec3d& direction) noexcept {
    constexpr uint32 PositiveX = 0;
    constexpr uint32 PositiveY = 2;
    constexpr uint32 PositiveZ = 4;
    const double ax = math::Abs(direction.x);
    const double ay = math::Abs(direction.y);
    const double az = math::Abs(direction.z);
    if (az >= ax && az >= ay) {
        return PositiveZ + (direction.z >= 0.0 ? 0u : 1u);
    }

    if (ay >= ax) {
        return PositiveY + (direction.y >= 0.0 ? 0u : 1u);
    }

    return PositiveX + (direction.x >= 0.0 ? 0u : 1u);
}

} // namespace

} // namespace bake_cube_file

Vec3d BakeCubeDirection(uint32 face, double u, double v) noexcept {
    switch (face) {
    case 0:
        return Vec3d(1.0, -v, -u);
    case 1:
        return Vec3d(-1.0, -v, u);
    case 2:
        return Vec3d(u, 1.0, v);
    case 3:
        return Vec3d(u, -1.0, -v);
    case 4:
        return Vec3d(u, -v, 1.0);
    default:
        break;
    }

    return Vec3d(-u, -v, -1.0);
}

Vec3d BakeCubeFaceAxes(uint32 face, const Vec3d& vector) noexcept {
    switch (face) {
    case 0:
        return Vec3d(-vector.z, -vector.y, vector.x);
    case 1:
        return Vec3d(vector.z, -vector.y, -vector.x);
    case 2:
        return Vec3d(vector.x, vector.z, vector.y);
    case 3:
        return Vec3d(vector.x, -vector.z, -vector.y);
    case 4:
        return Vec3d(vector.x, -vector.y, vector.z);
    default:
        break;
    }

    return Vec3d(-vector.x, -vector.y, -vector.z);
}

BakeCubePoint BakeCubePointOf(const Vec3d& direction) noexcept {
    const bool finite =
        math::IsFinite(direction.x) && math::IsFinite(direction.y) && math::IsFinite(direction.z);
    if (!finite || (direction.x == 0.0 && direction.y == 0.0 && direction.z == 0.0)) {
        return BakeCubePoint{};
    }

    const uint32 face = bake_cube_file::MajorFace(direction);
    const Vec3d axes = BakeCubeFaceAxes(face, direction);
    return BakeCubePoint{face, axes.x / axes.z, axes.y / axes.z};
}

LinearColor FetchBakeCubeTexel(const LinearColor* faces, uint32 size, uint32 face, int64 x,
                               int64 y) noexcept {
    using namespace bake_cube_file;
    const int64 last = static_cast<int64>(size) - 1;
    const bool outX = x < 0 || x > last;
    const bool outY = y < 0 || y > last;
    if (!outX && !outY) {
        return FaceTexel(faces, size, face, static_cast<uint32>(x), static_cast<uint32>(y));
    }

    if (outX && outY) {
        const int64 cx = x < 0 ? 0 : last;
        const int64 cy = y < 0 ? 0 : last;
        const LinearColor a =
            FaceTexel(faces, size, face, static_cast<uint32>(cx), static_cast<uint32>(cy));
        const LinearColor b = FetchBakeCubeTexel(faces, size, face, x, cy);
        const LinearColor c = FetchBakeCubeTexel(faces, size, face, cx, y);
        constexpr float Third = 1.0f / 3.0f;
        return LinearColor((a.r + b.r + c.r) * Third, (a.g + b.g + c.g) * Third,
                           (a.b + b.b + c.b) * Third, (a.a + b.a + c.a) * Third);
    }

    // 벗어난 축을 면 밖 texel 반 거리에, 다른 축을 texel 중심에 둔 방향이 닿는 이웃 면 texel이다.
    const double extent = static_cast<double>(size);
    const double offset = 1.0 + EdgeOffsetTexels * 2.0 / extent;
    const double step = 2.0 / extent;
    const double u =
        outX ? (x < 0 ? -offset : offset) : (static_cast<double>(x) + 0.5) * step - 1.0;
    const double v =
        outY ? (y < 0 ? -offset : offset) : (static_cast<double>(y) + 0.5) * step - 1.0;
    const BakeCubePoint point = BakeCubePointOf(BakeCubeDirection(face, u, v));
    return FaceTexel(faces, size, point.face, TexelIndex(point.u, size), TexelIndex(point.v, size));
}

LinearColor SampleBakeCubeMip(const LinearColor* faces, uint32 size, const BakeCubePoint& point,
                              BakeTextureFilter filter) noexcept {
    using namespace bake_cube_file;
    if (filter == BakeTextureFilter::Point) {
        return FaceTexel(faces, size, point.face, TexelIndex(point.u, size),
                         TexelIndex(point.v, size));
    }

    const double sx = (point.u + 1.0) * 0.5 * size - 0.5;
    const double sy = (point.v + 1.0) * 0.5 * size - 0.5;
    const double floorX = deterministic::Floor(sx);
    const double floorY = deterministic::Floor(sy);
    const int64 x = static_cast<int64>(floorX);
    const int64 y = static_cast<int64>(floorY);
    const float weightX = static_cast<float>(sx - floorX);
    const float weightY = static_cast<float>(sy - floorY);
    const LinearColor top =
        BlendBakeTexel(FetchBakeCubeTexel(faces, size, point.face, x, y),
                       FetchBakeCubeTexel(faces, size, point.face, x + 1, y), weightX);
    const LinearColor bottom =
        BlendBakeTexel(FetchBakeCubeTexel(faces, size, point.face, x, y + 1),
                       FetchBakeCubeTexel(faces, size, point.face, x + 1, y + 1), weightX);
    return BlendBakeTexel(top, bottom, weightY);
}

} // namespace rocks::bake_texture
