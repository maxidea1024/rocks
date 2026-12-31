#include "MaterialScenePolyteOverride.h"

#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

using namespace rocks;

namespace sandbox {

namespace {

constexpr usize PolyteOverrideTexelBytes = 8;
// 이보다 작은 차이는 같은 색이다.
constexpr double PolyteOverrideTolerance = 0.01;
// 같은 그림도 두 표면이 겹치는 픽셀에서는 그리는 순서에 따라 다를 수 있다.
constexpr double MaxSameRatio = 0.001;
// 원래와 대체는 이보다 많은 픽셀이 다르다. 두 구는 화면의 1/4쯤을 덮는다.
constexpr double MinDifferentRatio = 0.05;

double ChannelOf(const Array<uint8>& image, usize pixel, usize channel) noexcept {
    uint16 half = 0;
    platform::MemoryCopy(&half,
                         image.Data() + pixel * PolyteOverrideTexelBytes + channel * sizeof(half),
                         sizeof(half));
    return static_cast<double>(platform::PlatformMath::HalfToFloat(half));
}

// 색이 다른 픽셀의 비율이다. 크기가 view와 다르면 모두 다른 것이다.
double DifferentRatio(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    const usize pixels =
        static_cast<usize>(PolyteSceneSize.x) * static_cast<usize>(PolyteSceneSize.y);
    if (left.Size() != pixels * PolyteOverrideTexelBytes || right.Size() != left.Size()) {
        return 1.0;
    }

    usize different = 0;
    for (usize pixel = 0; pixel < pixels; ++pixel) {
        double largest = 0.0;
        for (usize channel = 0; channel < 3; ++channel) {
            largest = math::Max(largest, math::Abs(ChannelOf(left, pixel, channel) -
                                                   ChannelOf(right, pixel, channel)));
        }

        // 유한하지 않은 값도 다른 것으로 센다.
        different += largest <= PolyteOverrideTolerance ? 0u : 1u;
    }

    return static_cast<double>(different) / static_cast<double>(pixels);
}

void CheckPath(const Array<uint8>& original, const Array<uint8>& replacement,
               const Array<uint8>& both, const Array<uint8>& disabled, bool deferred,
               const PolyteOverrideRun& run, PolyteSceneCheck check) noexcept {
    const double changed = DifferentRatio(original, replacement);
    const double chosen = DifferentRatio(both, deferred ? replacement : original);
    const double restored = DifferentRatio(disabled, original);
    printf("    scene PO %s, %s: %.4f of the pixels tell the materials apart, %.5f are not the "
           "chosen material, %.5f are not the original one without overrides\n",
           run.name, deferred ? "Deferred" : "Forward+", changed, chosen, restored);
    check(original.Size() == replacement.Size() && changed >= MinDifferentRatio,
          "scene PO the original and the override materials look different");
    check(chosen <= MaxSameRatio, deferred
                                      ? "scene PO the Deferred view draws the override materials"
                                      : "scene PO the Forward+ view draws the original materials");
    check(restored <= MaxSameRatio,
          "scene PO turning the overrides off draws the original materials");
}

} // namespace

render::ViewDesc MakePolyteOverrideView(const PolyteOverrideRun& run, uint32 index) noexcept {
    // 서 있는 장면이라 모든 프레임이 같은 때다.
    render::ViewDesc view = MakePolyteSceneView(PolyteSceneRun{}, 0);
    view.id = render::ViewId{SlotHandle{index, 1}};
    view.renderPath =
        run.deferred && index == 0 ? render::RenderPath::Deferred : render::RenderPath::ForwardPlus;
    return view;
}

render::RendererSystemSettings PolyteOverrideSettings(bool usesOverrides) noexcept {
    render::RendererSystemSettings settings = PolyteSceneSettings(PolyteSceneRun{}, true);
    settings.polyte.materialOverrides = usesOverrides;
    return settings;
}

uint32 PolyteOverrideCandidates(bool deferred, PolyteOverrideLists lists,
                                bool usesOverrides) noexcept {
    if (!deferred) {
        return 0;
    }

    const bool replaces = lists == PolyteOverrideLists::Replacement ||
                          (lists == PolyteOverrideLists::Both && usesOverrides);
    return replaces ? PolyteOverrideSceneInstances : PolyteOverrideSceneInstances - 1;
}

void CheckPolyteOverrideScene(const PolyteOverrideImages& original,
                              const PolyteOverrideImages& replacement,
                              const PolyteOverrideImages& both,
                              const PolyteOverrideImages& disabled, const PolyteOverrideRun& run,
                              PolyteSceneCheck check) noexcept {
    if (run.deferred) {
        CheckPath(original.deferred, replacement.deferred, both.deferred, disabled.deferred, true,
                  run, check);
    }

    if (run.forward) {
        CheckPath(original.forward, replacement.forward, both.forward, disabled.forward, false, run,
                  check);
    }
}

} // namespace sandbox
