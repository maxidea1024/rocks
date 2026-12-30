#include "MaterialSceneMotionVectorOffset.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

// cube 앞면까지의 거리와 반 폭(cm)이다.
constexpr double OffsetFaceDistance = 450.0;
constexpr double OffsetCubeHalf = 50.0;
// 첫 프레임의 중심 y(cm)다. 앞의 둘 사이에 틈이 있고(움직인 뒤 15 cm) offset이 그 틈을 넘는다. 틈은
// 화면 가운데에 둔다. 옆으로 벗어나면 틈으로 배경이 아니라 cube의 옆면이 보인다.
constexpr double OffsetCenters[] = {-57.5, 52.5, 212.5};
constexpr double OffsetMoveStep = 5.0;
// M_MotionVectorOffset의 offset(+Y cm)이다.
constexpr double MaterialOffset = 30.0;
// 경계에서 이만큼(cm) 안의 화소는 대조하지 않는다(화소 하나가 약 3.5 cm다).
constexpr double OffsetMargin = 5.0;
constexpr double OffsetVelocityTolerance = 1.0e-4;

constexpr uint32 OffsetObjectCount = static_cast<uint32>(MotionVectorOffsetObject::Count);
static_assert(sizeof(OffsetCenters) / sizeof(OffsetCenters[0]) == OffsetObjectCount,
              "OffsetCenters has one entry per object");

// offset이 닿는 자리마다 센 결과다.
enum class OffsetLanding : uint8 {
    OwnFace,
    Background,
    NeighborFace,
    // offset이 없는 물체의 화소다.
    None,
    Count
};

constexpr uint32 OffsetLandingCount = static_cast<uint32>(OffsetLanding::Count);

struct OffsetStatistics {
    uint32 pixels = 0;
    uint32 unwritten = 0;
    uint32 flagged = 0;
    double motionError = 0.0;
    double ratioError = 0.0;
};

double ObjectMove(MotionVectorOffsetObject object) noexcept {
    return object == MotionVectorOffsetObject::Still ? 0.0 : OffsetMoveStep;
}

double ObjectCenter(MotionVectorOffsetObject object, uint32 step) noexcept {
    return OffsetCenters[static_cast<uint32>(object)] +
           ObjectMove(object) * static_cast<double>(step);
}

Mat4d OffsetObjectTransform(uint32 index, uint32 step) noexcept {
    return Mat4d::Translation(
        Vec3d(OffsetFaceDistance + OffsetCubeHalf,
              ObjectCenter(static_cast<MotionVectorOffsetObject>(index), step), 0.0));
}

double OffsetHalfAt(const Array<uint8>& bytes, usize index) noexcept {
    uint16 half = 0;
    platform::MemoryCopy(&half, bytes.Data() + index * sizeof(half), sizeof(half));
    return static_cast<double>(platform::PlatformMath::HalfToFloat(half));
}

// 앞면 평면의 자리 y가 둘째 프레임의 object 앞면 안(margin만큼 안쪽)인가다.
bool InsideFace(MotionVectorOffsetObject object, double y, double margin) noexcept {
    return math::Abs(y - ObjectCenter(object, 1)) <= OffsetCubeHalf - margin;
}

// y의 offset이 닿는 자리다. 경계에 가까우면 거짓이다.
bool LandingAt(MotionVectorOffsetObject object, double y, OffsetLanding& out) noexcept {
    if (object == MotionVectorOffsetObject::Neighbor) {
        out = OffsetLanding::None;
        return true;
    }

    const double landed = y + MaterialOffset;
    if (InsideFace(object, landed, OffsetMargin)) {
        out = OffsetLanding::OwnFace;
        return true;
    }

    if (InsideFace(MotionVectorOffsetObject::Neighbor, landed, OffsetMargin)) {
        out = OffsetLanding::NeighborFace;
        return true;
    }

    for (uint32 index = 0; index < OffsetObjectCount; ++index) {
        if (InsideFace(static_cast<MotionVectorOffsetObject>(index), landed, -OffsetMargin)) {
            return false;
        }
    }

    out = OffsetLanding::Background;
    return true;
}

void MeasureOffsetObject(const VelocitySceneReadback& read, MotionVectorOffsetObject object,
                         OffsetStatistics (&out)[OffsetLandingCount]) noexcept {
    const double aspect =
        static_cast<double>(VelocitySceneSize.x) / static_cast<double>(VelocitySceneSize.y);
    // 화면 이동 = 앞면 평면의 이동 ÷ 거리 ÷ 2다(수평 화각 90°).
    const double toUv = 0.5 / OffsetFaceDistance;
    for (int32 y = 0; y < VelocitySceneSize.y; ++y) {
        const double ndcY = 1.0 - (y + 0.5) / static_cast<double>(VelocitySceneSize.y) * 2.0;
        const double worldZ = ndcY * OffsetFaceDistance / aspect;
        for (int32 x = 0; x < VelocitySceneSize.x; ++x) {
            const double ndcX = (x + 0.5) / static_cast<double>(VelocitySceneSize.x) * 2.0 - 1.0;
            const double worldY = ndcX * OffsetFaceDistance;
            OffsetLanding landing = OffsetLanding::None;
            if (math::Abs(worldZ) > OffsetCubeHalf - OffsetMargin ||
                !InsideFace(object, worldY, OffsetMargin) || !LandingAt(object, worldY, landing)) {
                continue;
            }

            // 닿은 화소의 이동을 잇는다. 배경은 카메라가 서 있어 0이고 device Z가 0이라 비가
            // −1이다.
            const double landedMove = landing == OffsetLanding::Background     ? 0.0
                                      : landing == OffsetLanding::NeighborFace ? OffsetMoveStep
                                                                               : ObjectMove(object);
            const double offset = landing == OffsetLanding::None ? 0.0 : MaterialOffset;
            const double expected = (offset - landedMove) * toUv;
            const usize at = static_cast<usize>(y) * static_cast<usize>(VelocitySceneSize.x) +
                             static_cast<usize>(x);
            OffsetStatistics& statistics = out[static_cast<uint32>(landing)];
            ++statistics.pixels;
            const double motionX = OffsetHalfAt(read.velocity, at * 2);
            const double motionY = OffsetHalfAt(read.velocity, at * 2 + 1);
            if (motionX >= static_cast<double>(render::RendererVelocityNotWrittenMarker)) {
                ++statistics.unwritten;
                continue;
            }

            statistics.motionError =
                math::Max(statistics.motionError,
                          math::Max(math::Abs(motionX - expected), math::Abs(motionY)));
            if (!read.velocityDepth.IsEmpty()) {
                const double ratio = landing == OffsetLanding::Background ? -1.0 : 0.0;
                statistics.ratioError =
                    math::Max(statistics.ratioError,
                              math::Abs(OffsetHalfAt(read.velocityDepth, at * 2) - ratio));
                statistics.flagged += OffsetHalfAt(read.velocityDepth, at * 2 + 1) != 0.0 ? 1u : 0u;
            }
        }
    }
}

void CheckMotionVectorOffsetScene(const VelocitySceneReadback& read,
                                  VelocitySceneCheck check) noexcept {
    const usize pixels =
        static_cast<usize>(VelocitySceneSize.x) * static_cast<usize>(VelocitySceneSize.y);
    const bool sized =
        read.velocity.Size() == pixels * 2 * sizeof(uint16) &&
        (read.velocityDepth.IsEmpty() || read.velocityDepth.Size() == read.velocity.Size());
    check(sized, "scene MV velocity has the view size");
    if (!sized) {
        return;
    }

    const struct {
        MotionVectorOffsetObject object;
        OffsetLanding landing;
        const char* what;
    } cases[] = {{MotionVectorOffsetObject::Still, OffsetLanding::OwnFace,
                  "scene MV a still mesh writes its motion vector offset"},
                 {MotionVectorOffsetObject::Still, OffsetLanding::Background,
                  "scene MV an offset onto the background adds the camera motion"},
                 {MotionVectorOffsetObject::Still, OffsetLanding::NeighborFace,
                  "scene MV an offset onto a moving mesh adds the velocity of that mesh"},
                 {MotionVectorOffsetObject::Neighbor, OffsetLanding::None,
                  "scene MV a mesh without an offset keeps its own velocity"},
                 {MotionVectorOffsetObject::Moving, OffsetLanding::OwnFace,
                  "scene MV a moving mesh adds its own velocity to its offset"},
                 {MotionVectorOffsetObject::Moving, OffsetLanding::Background,
                  "scene MV a moving mesh drops its own velocity where the offset leaves it"}};
    OffsetStatistics statistics[OffsetObjectCount][OffsetLandingCount];
    for (uint32 index = 0; index < OffsetObjectCount; ++index) {
        MeasureOffsetObject(read, static_cast<MotionVectorOffsetObject>(index), statistics[index]);
    }

    for (const auto& item : cases) {
        const OffsetStatistics& measured =
            statistics[static_cast<uint32>(item.object)][static_cast<uint32>(item.landing)];
        printf("    scene MV object %u landing %u: %u pixels, unwritten %u, motion error %.6f, "
               "depth ratio error %.6f, flagged %u\n",
               static_cast<uint32>(item.object), static_cast<uint32>(item.landing), measured.pixels,
               measured.unwritten, measured.motionError, measured.ratioError, measured.flagged);
        check(measured.pixels > 0 && measured.unwritten == 0 &&
                  measured.motionError <= OffsetVelocityTolerance &&
                  measured.ratioError <= OffsetVelocityTolerance && measured.flagged == 0,
              item.what);
    }
}

} // namespace

VelocitySceneCase MotionVectorOffsetSceneCase() noexcept {
    VelocitySceneCase result;
    result.name = "scene MV";
    result.id = render::RenderSceneId{72, 1, 0};
    result.objectCount = OffsetObjectCount;
    result.transform = &OffsetObjectTransform;
    result.check = &CheckMotionVectorOffsetScene;
    return result;
}

} // namespace sandbox
