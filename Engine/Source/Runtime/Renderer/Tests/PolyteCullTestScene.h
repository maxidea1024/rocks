#pragma once

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Renderer/PolyteCullReference.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/PolytePageStreaming.h>
#include <Shared/GpuSceneLayout.h>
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

// 스트리밍한 구 하나와 그 GPU 사본이다.
struct CullScene {
    // loadAll이 거짓이면 SetRequests로 요청한 page만 올린다.
    explicit CullScene(Allocator& allocator, bool loadAll = true)
        : mesh(allocator), source(allocator, mesh), streaming(allocator), gpu(allocator),
          scene(allocator) {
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

    PolyteCullReferenceInputs Inputs(const PolyteCullView& view) const {
        PolyteCullReferenceInputs inputs;
        inputs.tables.pages = gpu.pages.View();
        inputs.tables.hierarchy = gpu.hierarchy.View();
        inputs.tables.meshes = gpu.rows.View();
        inputs.tables.leaves = gpu.leaves.View();
        inputs.scene = scene.View();
        inputs.candidates = Span<const PolyteCullCandidate>(&candidate, 1);
        inputs.views = Span<const PolyteCullView>(&view, 1);
        return inputs;
    }

    StreamedMesh mesh;
    PageSource source;
    PolytePageStreaming streaming;
    GpuMirror gpu;
    Array<shader::ShaderFloat4> scene;
    PolyteCullCandidate candidate;
};

} // namespace rocks::polyte_cull_test
