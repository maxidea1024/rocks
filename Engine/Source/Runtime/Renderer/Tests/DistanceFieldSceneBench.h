#pragma once

#include "MeshDistanceFieldTestData.h"
#include "RendererTestInstances.h"
#include "RendererTestMaterials.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/SystemAllocator.h>
#include <RenderData/RenderIds.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/DistanceFieldScene.h>
#include <Renderer/GpuScene.h>
#include <Renderer/MeshDistanceFieldStreaming.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Shared/DistanceFieldSceneLayout.h>

// 장면 거리장 객체 테이블 시험들이 함께 쓰는 장면이다(Docs/Design/Renderer 37.5b절 4).
//
// 사용 예:
//   renderer_test::DistanceFieldBench bench;
//   REQUIRE(bench.ready && bench.Add(adds));
//   const uint32 object = bench.objects.ObjectOf(0);
namespace rocks::renderer_test {

// 반 크기 50 cm 구 메시 0(거리장 있음)과 메시 1(거리장 없음)이 있는 장면이다.
struct DistanceFieldBench {
    explicit DistanceFieldBench(uint32 capacity = 64,
                                uint32 maxObjects = render::DistanceFieldMaxObjects) noexcept
        : field(allocator), source(allocator, field), mesh(50.0), meshes(allocator),
          materials(allocator), scene(allocator, SceneId),
          gpu(allocator, render::GpuSceneDesc{capacity, FrameSlots}), streaming(allocator),
          objects(allocator, maxObjects) {
        streaming.SetAtlasDepthLimit(32);
        ready = materials.ready && field.BuildSphere(50.0, 0.8, 4, 3) &&
                meshes.Add(BoxMeshId(), mesh.desc).IsOk() &&
                meshes.Add(BoxMeshId(1), mesh.desc).IsOk() &&
                streaming.Track(0, field.Desc(&source)).IsOk();
    }

    ~DistanceFieldBench() {
        source.CompleteAll();
        objects.Clear(streaming);
        scene.Clear(meshes, materials);
    }

    // 장면만 적용한다.
    bool ApplyScene(const render::SceneChangeList& changes) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame) ||
            !gpu.Update(scene, meshes, frame)) {
            return false;
        }

        gpu.MarkUploaded();
        return true;
    }

    bool Apply(const render::SceneChangeList& changes) noexcept {
        if (!ApplyScene(changes)) {
            return false;
        }

        render::DistanceFieldSceneInput input;
        input.views = views;
        input.surfaceExpand = surfaceExpand;
        return objects.Update(scene, gpu, streaming, input).IsOk();
    }

    bool Add(Span<const render::RenderInstanceAdd> adds) noexcept {
        render::SceneChangeList changes;
        changes.adds = adds;
        return Apply(changes);
    }

    bool Remove(uint32 index) noexcept {
        const render::RenderInstanceId id = InstanceId(index);
        render::SceneChangeList changes;
        changes.removes = Span<const render::RenderInstanceId>(&id, 1);
        return Apply(changes);
    }

    bool Move(uint32 index, const Mat4d& localToWorld) noexcept {
        render::RenderInstanceTransform transform;
        transform.id = InstanceId(index);
        transform.localToWorld = localToWorld;
        transform.actorWorldPosition = localToWorld.GetTranslation();
        render::SceneChangeList changes;
        changes.transforms = Span<const render::RenderInstanceTransform>(&transform, 1);
        return Apply(changes);
    }

    // 객체 하나의 칸이다.
    Span<const shader::ShaderFloat4> RowOf(uint32 object) const noexcept {
        return objects.Rows().Slice(usize{object} * render::DistanceFieldObjectFloat4Count,
                                    render::DistanceFieldObjectFloat4Count);
    }

    static constexpr render::RenderSceneId SceneId{11, 1, 0};
    static constexpr uint32 FrameSlots = 2;

    SystemAllocator allocator;
    distance_field_test::Field field;
    distance_field_test::FieldSource source;
    BoxMesh mesh;
    render::RenderMeshTable meshes;
    ReadyMaterials materials;
    render::RenderScene scene;
    render::GpuScene gpu;
    render::MeshDistanceFieldStreaming streaming;
    render::DistanceFieldScene objects;
    Span<const render::DistanceFieldViewRange> views;
    float surfaceExpand = 0.25f;
    uint64 frame = 0;
    bool ready = false;
};

} // namespace rocks::renderer_test
