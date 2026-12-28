#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Platform/PlatformMath.h>
#include <RenderData/RenderSplineMeshDesc.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/SplineMeshReference.h>
#include <Renderer/SplineMeshValues.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/SplineMeshLayout.h>
#include <TestSupport/Test.h>

#include "PolyteStreamingTestData.h"

// Polyte culling과 래스터의 CPU 기준 시험이 함께 쓰는 view와 장면이다.
namespace rocks::polyte_cull_test {

using namespace rocks::render;
using namespace rocks::polyte_streaming_test;

inline constexpr float CullNearPlane = 10.0f;
inline constexpr IntVec2 CullViewSize{1280, 720};

// 원점에서 +X를 보는, 가로 90도의 무한 원근 투영이다(위는 +Z).
inline PolyteCullCamera MakeCullCamera(const Vec3& position) {
    const float aspect = static_cast<float>(CullViewSize.x) / static_cast<float>(CullViewSize.y);
    PolyteCullCamera camera;
    camera.translatedToClip[0][3] = 1.0f;
    camera.translatedToClip[1][0] = 1.0f;
    camera.translatedToClip[2][1] = aspect;
    camera.translatedToClip[3][2] = CullNearPlane;
    camera.viewToClip[0][0] = 1.0f;
    camera.viewToClip[1][1] = aspect;
    camera.viewToClip[2][3] = 1.0f;
    camera.viewToClip[3][2] = CullNearPlane;
    camera.positionLow = shader::ShaderFloat3{position.x, position.y, position.z};
    camera.viewSize = CullViewSize;
    camera.hzbSize = IntVec2{CullViewSize.x / 2, CullViewSize.y / 2};
    camera.hzbMips = 10;
    return camera;
}

inline PolyteCullView MakeCullView(const Vec3& position) {
    PolyteCullView view;
    view.current = MakeCullCamera(position);
    view.previous = view.current;
    view.forward = shader::ShaderFloat3{1.0f, 0.0f, 0.0f};
    view.nearPlane = CullNearPlane;
    return view;
}

inline PolyteCullView MakeCullOrthoView() {
    PolyteCullView view = MakeCullView(Vec3(0.0f, 0.0f, 0.0f));
    for (PolyteCullCamera* camera : {&view.current, &view.previous}) {
        camera->viewToClip = shader::ShaderFloat4x4{};
        camera->viewToClip[1][1] = 0.01f;
        camera->viewToClip[3][3] = 1.0f;
    }

    return view;
}

// 늘리고 돌린 인스턴스 하나의 GPU Scene 항목이다. 축마다의 배율은 scale이고 메시 행은 0이다.
inline void AppendCullInstance(Array<shader::ShaderFloat4>& scene, const Vec3& position,
                               const Vec3& scale) {
    const usize first = scene.Size();
    REQUIRE(scene.TryResize(first + GpuSceneInstanceFloat4Count));
    shader::ShaderFloat4* const entry = &scene[first];
    // Z 둘레로 돌린다.
    constexpr float Cosine = 0.8f;
    constexpr float Sine = 0.6f;
    entry[GpuSceneCurrentMatrixFloat4] =
        shader::ShaderFloat4{Cosine * scale.x, -Sine * scale.y, 0.0f, position.x};
    entry[GpuSceneCurrentMatrixFloat4 + 1] =
        shader::ShaderFloat4{Sine * scale.x, Cosine * scale.y, 0.0f, position.y};
    entry[GpuSceneCurrentMatrixFloat4 + 2] = shader::ShaderFloat4{0.0f, 0.0f, scale.z, position.z};
    entry[GpuSceneBoundsExtentFloat4] = shader::ShaderFloat4{101.0f, 101.0f, 101.0f, 0.0f};
    entry[GpuSceneWorldOffsetFloat4] = shader::ShaderFloat4{0.0f, 0.0f, 1.0f, 0.0f};
}

// 반지름 100 cm 구를 x축을 따라 휘지 않고 놓는 값이다. 고쳐서 쓴다.
inline RenderSplineMeshDesc StraightSphereSpline() noexcept {
    RenderSplineMeshDesc spline;
    spline.startPosition = Vec3(-100.0f, 0.0f, 0.0f);
    spline.endPosition = Vec3(100.0f, 0.0f, 0.0f);
    spline.startTangent = spline.endTangent = Vec3(200.0f, 0.0f, 0.0f);
    spline.meshLow = -100.0f;
    spline.meshRange = 200.0f;
    return spline;
}

// 활처럼 휘고 비틀며 끝이 가늘어지는 값이다.
inline RenderSplineMeshDesc BentSphereSpline() noexcept {
    RenderSplineMeshDesc spline = StraightSphereSpline();
    spline.endPosition = Vec3(80.0f, 60.0f, 20.0f);
    spline.endTangent = Vec3(80.0f, 180.0f, 40.0f);
    spline.endScale = Vec2(0.7f, 0.9f);
    spline.endOffset = Vec2(10.0f, -5.0f);
    spline.endRoll = 0.6f;
    spline.smoothInterpolation = true;
    return spline;
}

// Polyte culling 값을 촘촘히 재서 채운다. 오차 배율은 그대로 둔다. 잰 자리 사이의 몫으로 1/4을
// 더한다(실제 계산은 WorldIntegration SetSplineMeshPolyteValues다).
inline void MeasureSphereSpline(RenderSplineMeshDesc& spline) noexcept {
    shader::ShaderFloat4 rows[SplineMeshFloat4Count];
    PackSplineMesh(spline, rows);
    const SplineMeshReference bend(rows);
    constexpr int32 Steps = 200;
    constexpr double Step = 200.0 / Steps;
    constexpr double Margin = 1.25;
    double stretchSquared = 0.0;
    double bulge = 0.0;
    for (int32 index = 1; index < Steps; ++index) {
        for (int32 corner = 0; corner < 4; ++corner) {
            const Vec3d at(-100.0 + Step * index, (corner & 1) != 0 ? 100.0 : -100.0,
                           (corner & 2) != 0 ? 100.0 : -100.0);
            const Vec3d middle = bend.DeformPoint(at);
            const Vec3d before = bend.DeformPoint(at - Vec3d(Step, 0.0, 0.0));
            const Vec3d after = bend.DeformPoint(at + Vec3d(Step, 0.0, 0.0));
            const Vec3d along = (after - before) / (2.0 * Step);
            const Vec3d right = bend.DeformPoint(at + Vec3d(0.0, 1.0, 0.0)) - middle;
            const Vec3d up = bend.DeformPoint(at + Vec3d(0.0, 0.0, 1.0)) - middle;
            stretchSquared =
                math::Max(stretchSquared, Dot(along, along) + Dot(right, right) + Dot(up, up));
            // 비율에 대한 2차 미분이다: 비율의 간격은 Step / 200이다.
            const Vec3d second = (before + after - middle * 2.0) * double{Steps} * double{Steps};
            bulge = math::Max(bulge, second.MaxAbsComponent());
        }
    }

    spline.polyteMaxStretch =
        static_cast<float>(platform::PlatformMath::Sqrt(stretchSquared) * Margin);
    spline.polyteBulge = static_cast<float>(bulge * Margin);
}

// 스트리밍한 구 하나와 그 GPU 사본이다.
struct CullScene {
    // loadAll이 거짓이면 SetRequests로 요청한 page만 올린다.
    explicit CullScene(Allocator& allocator, bool loadAll = true)
        : mesh(allocator), source(allocator, mesh), streaming(allocator), gpu(allocator),
          scene(allocator), custom(allocator) {
        polyte_test::TestMesh sphere(allocator);
        polyte_test::MakeSphere(sphere, 160, 320, 2);
        mesh.Build(sphere, 2);
        streaming.SetLoadAll(loadAll);
        streaming.SetCapacity(4096, 4096);
        REQUIRE(streaming.Track(0, mesh.Desc(&source)));
        Step();
    }

    void Step() {
        REQUIRE(streaming.Update());
        gpu.Upload(streaming);
    }

    void Finish() {
        while (streaming.Stats().rootPages + streaming.Stats().streamingPages < mesh.PageCount()) {
            source.CompleteAll();
            Step();
        }
    }

    // 인스턴스 0을 spline을 따라 휜다. 행의 상자는 휜 구의 것이다. 이전 값은 0이라 읽으면 틀린다.
    void Bend(const RenderSplineMeshDesc& spline) {
        // 앞에 다른 값이 있는 자리다.
        constexpr usize First = 3;
        custom.Clear();
        REQUIRE(custom.TryResize(First + SplineMeshElementCount));
        PackSplineMesh(spline, &custom[First]);
        Vec3d center(0.0, 0.0, 0.0);
        Vec3d extent = Vec3d::Splat(101.0);
        SplineMeshReference(&custom[First]).BendBox(center, extent);
        const auto rowOf = [](const Vec3d& value, float w) noexcept {
            return shader::ShaderFloat4{static_cast<float>(value.x), static_cast<float>(value.y),
                                        static_cast<float>(value.z), w};
        };
        scene[GpuSceneBoundsCenterFloat4] = rowOf(center, 0.0f);
        scene[GpuSceneBoundsExtentFloat4] = rowOf(extent, -static_cast<float>(First + 1));
    }

    PolyteCullReferenceInputs Inputs(const PolyteCullView& view) const {
        PolyteCullReferenceInputs inputs;
        inputs.tables.pages = gpu.pages.View();
        inputs.tables.hierarchy = gpu.hierarchy.View();
        inputs.tables.meshes = gpu.rows.View();
        inputs.tables.leaves = gpu.leaves.View();
        inputs.scene = scene.View();
        inputs.instanceCustomData = custom.View();
        inputs.candidates = Span<const PolyteCullCandidate>(&candidate, 1);
        inputs.views = Span<const PolyteCullView>(&view, 1);
        return inputs;
    }

    StreamedMesh mesh;
    PageSource source;
    PolytePageStreaming streaming;
    GpuMirror gpu;
    Array<shader::ShaderFloat4> scene;
    Array<shader::ShaderFloat4> custom;
    PolyteCullCandidate candidate;
};

} // namespace rocks::polyte_cull_test
