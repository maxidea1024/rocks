#pragma once

#include "InstanceGroupBench.h"
#include "RendererTestInstances.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <RenderData/RenderSplineMeshDesc.h>
#include <RenderData/RenderSplineMeshUpdate.h>
#include <RenderData/SceneChangeList.h>
#include <Shared/SplineMeshLayout.h>

// 스플라인 메시 시험이 같이 쓰는 값이다(Docs/Design/Renderer 56장).
//
//   const render::RenderInstanceAdd add = SplineAddOf(0, Mat4d::Identity(), BentSpline(400.0f));
//   changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
namespace rocks::renderer_test {

// 끝이 x = length인 활이다. length로 값을 알아본다.
inline render::RenderSplineMeshDesc BentSpline(float length) noexcept {
    render::RenderSplineMeshDesc spline;
    spline.endPosition = Vec3(length, 0.0f, 0.0f);
    spline.startTangent = Vec3(length, 0.0f, 100.0f);
    spline.endTangent = Vec3(length, 0.0f, -100.0f);
    spline.meshLow = -9.0f;
    spline.meshRange = 20.0f;
    return spline;
}

// BentSpline(length)를 감싸는 상자다. 메시 상자와 다르다.
inline render::RenderLocalBounds BentBounds(float length) noexcept {
    render::RenderLocalBounds bounds;
    bounds.center = Vec3d(length * 0.5, 0.0, 12.0);
    bounds.extent = Vec3d(length * 0.5, 22.0, 45.0);
    bounds.sphereRadius = bounds.extent.Length();
    return bounds;
}

inline render::RenderInstanceAdd SplineAddOf(uint32 index, const Mat4d& localToWorld,
                                             const render::RenderSplineMeshDesc& spline,
                                             uint32 flags = PlainInstanceFlags,
                                             uint32 generation = 1) noexcept {
    render::RenderInstanceAdd add = InstanceAddOf(index, localToWorld, flags);
    add.id = InstanceId(index, generation);
    add.desc.kind = render::RenderInstanceKind::SplineMesh;
    add.desc.splineMesh = spline;
    add.desc.localBounds = BentBounds(spline.endPosition.x);
    return add;
}

inline render::RenderSplineMeshUpdate SplineUpdateOf(uint32 index,
                                                     const render::RenderSplineMeshDesc& spline,
                                                     uint32 generation = 1) noexcept {
    return render::RenderSplineMeshUpdate{InstanceId(index, generation), spline,
                                          BentBounds(spline.endPosition.x)};
}

// 장면, GPU Scene과 장치 버퍼 사본에 스플라인 메시를 넣고 바꾼다.
struct SplineBench : GroupBench {
    explicit SplineBench(uint32 maxRows = 4096, uint32 growthRows = 4096) noexcept
        : GroupBench(maxRows, growthRows) {
    }

    bool AddAll(Span<const render::RenderInstanceAdd> adds) noexcept {
        render::SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool AddOne(const render::RenderInstanceAdd& add) noexcept {
        return AddAll(Span<const render::RenderInstanceAdd>(&add, 1));
    }

    bool Bend(uint32 index, const render::RenderSplineMeshDesc& spline,
              uint32 generation = 1) noexcept {
        const render::RenderSplineMeshUpdate update = SplineUpdateOf(index, spline, generation);
        render::SceneChangeList changes;
        changes.splineMeshUpdates = Span<const render::RenderSplineMeshUpdate>(&update, 1);
        return Apply(changes);
    }

    bool RemoveOne(uint32 index, uint32 generation = 1) noexcept {
        const render::RenderInstanceId id = InstanceId(index, generation);
        render::SceneChangeList changes;
        changes.removes = Span<const render::RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    bool Idle() noexcept {
        return Apply(render::SceneChangeList{});
    }

    // 장치 사본에서 행의 곡선 끝 x를 읽는다. previous면 이전 프레임 값이다.
    float StoredLength(uint32 index, bool previous = false) const noexcept {
        const uint32 first = gpu.Groups().SplineElementOf(index);
        const uint32 values = previous ? render::SplineMeshFloat4Count : 0u;
        const Span<const shader::ShaderFloat4> elements = custom.Float4s();
        const usize at = usize{first} + values + render::SplineMeshEndPositionFloat4;
        return at < elements.Size() ? elements[at].x : -1.0f;
    }

    // GPU 행이 자기 곡선의 자리를 가리키는가다.
    bool LinksItsCurve(uint32 index) const noexcept {
        const uint32 gpuRow = gpu.GpuRowOf(index);
        const uint32 first = gpu.Groups().SplineElementOf(index);
        return gpuRow != render::NoGpuSceneRow && first != render::NoSplineMeshElement &&
               Row(gpuRow)[render::GpuSceneBoundsExtentFloat4].w == -static_cast<float>(first + 1);
    }
};

} // namespace rocks::renderer_test
