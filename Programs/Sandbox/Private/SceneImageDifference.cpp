#include "SceneImageDifference.h"

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/RendererGpu.h>

namespace sandbox {

namespace {

using namespace rocks;

constexpr double DisplayTolerance = 3.0;
constexpr double DepthTolerance = 2.0e-6;
constexpr double VelocityTolerance = 1.0e-4;
constexpr double AtlasTolerance = 2.0;
// 벽의 역 z보다 이만큼 크면 벽 앞이다.
constexpr float WallDepthMargin = 1.05f;

double SceneUnorm16At(const Array<uint8>& bytes, usize at) noexcept {
    return bytes[at] | (bytes[at + 1] << 8);
}

} // namespace

void SceneImageDifference::Add(double left, double right, double tolerance) noexcept {
    const double difference = math::Abs(left - right);
    any += left != right ? 1u : 0u;
    beyond += difference <= tolerance ? 0u : 1u;
    largest = math::Max(largest, difference);
}

SceneImageDifference CompareSceneDisplay(const Array<uint8>& left,
                                         const Array<uint8>& right) noexcept {
    SceneImageDifference result;
    for (usize index = 0; index < left.Size(); ++index) {
        result.Add(left[index], right[index], DisplayTolerance);
    }

    return result;
}

SceneImageDifference CompareSceneDepth(const Array<float>& left,
                                       const Array<float>& right) noexcept {
    SceneImageDifference result;
    for (usize index = 0; index < left.Size(); ++index) {
        result.Add(static_cast<double>(left[index]), static_cast<double>(right[index]),
                   DepthTolerance);
    }

    return result;
}

SceneImageDifference CompareSceneVelocity(const Array<uint8>& left,
                                          const Array<uint8>& right) noexcept {
    SceneImageDifference result;
    for (usize index = 0; index < left.Size() / sizeof(uint16); ++index) {
        result.Add(SceneHalfAt(left, index), SceneHalfAt(right, index), VelocityTolerance);
    }

    return result;
}

SceneImageDifference CompareSceneShadowAtlas(const Array<uint8>& left,
                                             const Array<uint8>& right) noexcept {
    SceneImageDifference result;
    for (usize at = 0; at + 1 < left.Size(); at += 2) {
        result.Add(SceneUnorm16At(left, at), SceneUnorm16At(right, at), AtlasTolerance);
    }

    return result;
}

double SceneHalfAt(const Array<uint8>& bytes, usize index) noexcept {
    const uint16* const halves = reinterpret_cast<const uint16*>(bytes.Data());
    return static_cast<double>(platform::PlatformMath::HalfToFloat(halves[index]));
}

usize CountWrittenVelocity(const Array<uint8>& velocity) noexcept {
    usize written = 0;
    for (usize pixel = 0; pixel < velocity.Size() / (2 * sizeof(uint16)); ++pixel) {
        written += SceneHalfAt(velocity, pixel * 2) <
                           static_cast<double>(render::RendererVelocityNotWrittenMarker)
                       ? 1u
                       : 0u;
    }

    return written;
}

usize CountPixelsBeforeWall(const Array<float>& depth) noexcept {
    const float wall = depth.IsEmpty() ? 0.0f : depth[0];
    usize count = 0;
    for (const float value : depth) {
        count += value > wall * WallDepthMargin ? 1u : 0u;
    }

    return count;
}

usize CountUncoveredPixels(const Array<float>& covered, const Array<float>& depth) noexcept {
    const float coveredWall = covered.IsEmpty() ? 0.0f : covered[0] * WallDepthMargin;
    const float wall = depth.IsEmpty() ? 0.0f : depth[0] * WallDepthMargin;
    usize count = 0;
    for (usize pixel = 0; pixel < covered.Size() && pixel < depth.Size(); ++pixel) {
        count += covered[pixel] > coveredWall && depth[pixel] <= wall ? 1u : 0u;
    }

    return count;
}

} // namespace sandbox
