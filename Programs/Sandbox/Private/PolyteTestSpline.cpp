#include "PolyteTestSpline.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Renderer/SplineMeshReference.h>
#include <Renderer/SplineMeshValues.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/SplineMeshLayout.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Components/SplineMeshPolyteValues.h>
#include <WorldIntegration/Components/SplineMeshRenderDesc.h>

namespace sandbox {

using namespace rocks;
using shader::ShaderFloat4;

namespace {

// 구의 정점이 모두 드는 상자다.
constexpr double SphereExtent = 100.5;

ComponentBounds SphereBox() noexcept {
    ComponentBounds box;
    box.boxExtent = Vec3d::Splat(SphereExtent);
    box.sphereRadius = box.boxExtent.Length();
    return box;
}

} // namespace

render::RenderSplineMeshDesc BendPolyteTestSphere(bool mirrored) noexcept {
    SplineMeshParams params;
    params.startPos = Vec3d(-110.0, -20.0, 0.0);
    params.endPos = Vec3d(90.0, 70.0, 30.0);
    params.startTangent = Vec3d(260.0, -60.0, 20.0);
    params.endTangent = Vec3d(120.0, 200.0, -50.0);
    params.startScale = Vec2d(1.0, 0.8);
    params.endScale = Vec2d(0.6, 1.1);
    params.endOffset = Vec2d(12.0, -8.0);
    params.endRoll = 0.9;
    SplineMeshAxis axis = SplineMeshAxis::X;
    double low = 0.0;
    double high = 0.0;
    if (mirrored) {
        axis = SplineMeshAxis::Y;
        params.startScale = Vec2d(-1.0, -0.8);
        params.endScale = Vec2d(-0.7, -1.2);
        // 끝이 시작보다 작으면 메시가 곡선을 거꾸로 따라간다.
        low = SphereExtent;
        high = -SphereExtent;
    }

    const ComponentBounds box = SphereBox();
    const SplineMeshCurve curve(params, Vec3d::UnitZ(), axis, mirrored, low, high, box, box);
    render::RenderSplineMeshDesc spline = SplineMeshRenderDesc(curve);
    SetSplineMeshPolyteValues(curve, box, spline);
    return spline;
}

render::RenderSplineMeshDesc StraightPolyteTestSphere() noexcept {
    render::RenderSplineMeshDesc spline;
    spline.startPosition = Vec3(-100.0f, 0.0f, 0.0f);
    spline.endPosition = Vec3(100.0f, 0.0f, 0.0f);
    spline.startTangent = spline.endTangent = Vec3(200.0f, 0.0f, 0.0f);
    spline.meshLow = -100.0f;
    spline.meshRange = 200.0f;
    return spline;
}

bool AppendPolyteSpline(Array<ShaderFloat4>& scene, Array<ShaderFloat4>& custom,
                        const render::RenderSplineMeshDesc& current,
                        const render::RenderSplineMeshDesc& previous) noexcept {
    const usize first = custom.Size();
    if (scene.Size() < render::GpuSceneInstanceFloat4Count ||
        !custom.TryResize(first + render::SplineMeshElementCount)) {
        return false;
    }

    render::PackSplineMesh(current, &custom[first]);
    render::PackSplineMesh(previous, &custom[first + render::SplineMeshFloat4Count]);
    Vec3d center(0.0, 0.0, 0.0);
    Vec3d extent = Vec3d::Splat(SphereExtent);
    render::SplineMeshReference(&custom[first]).BendBox(center, extent);
    ShaderFloat4* const entry = &scene[scene.Size() - render::GpuSceneInstanceFloat4Count];
    entry[render::GpuSceneBoundsCenterFloat4] =
        ShaderFloat4{static_cast<float>(center.x), static_cast<float>(center.y),
                     static_cast<float>(center.z), 0.0f};
    entry[render::GpuSceneBoundsExtentFloat4] =
        ShaderFloat4{static_cast<float>(extent.x), static_cast<float>(extent.y),
                     static_cast<float>(extent.z), -static_cast<float>(first + 1)};
    return true;
}

} // namespace sandbox
