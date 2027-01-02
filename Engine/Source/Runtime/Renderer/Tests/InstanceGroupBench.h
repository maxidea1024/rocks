#pragma once

#include "RendererTestMaterials.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Platform/Memory.h>
#include <RenderData/RenderInstancePayload.h>
#include <RenderData/RenderInstanceSlotFlag.h>
#include <RenderData/SceneChangeList.h>
#include <Renderer/GpuScene.h>
#include <Renderer/RenderInstanceGroup.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Shared/GpuSceneLayout.h>
#include <Shared/InstanceGroupLayout.h>

#include <string.h>

// 인스턴스 묶음 시험이 같이 쓰는 도구다(Docs/Design/Renderer 55장 RSI1).
namespace rocks::renderer_test {

inline constexpr uint32 GroupBenchFrameSlots = 2;

inline render::RenderInstanceId GroupId(uint32 index, uint32 generation = 1) noexcept {
    return render::RenderInstanceId{SlotHandle{index, generation}};
}

// 행렬을 묶음의 local 3×4로 바꾼다.
inline render::RenderInstanceMatrix GroupLocal(const Mat4d& matrix) noexcept {
    render::RenderInstanceMatrix local;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            local.columns[column][row] = static_cast<float>(matrix.At(row, column));
        }
    }

    return local;
}

inline render::RenderInstanceMatrix GroupLocalAt(double x, double y, double z) noexcept {
    return GroupLocal(Mat4d::Translation(Vec3d(x, y, z)));
}

inline bool SameLocal(const render::RenderInstanceMatrix& left,
                      const render::RenderInstanceMatrix& right) noexcept {
    bool same = true;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            same = same && left.columns[column][row] == right.columns[column][row];
        }
    }

    return same;
}

// 묶음 갱신 하나의 배열을 갖는다.
//
//   GroupUpdate update(allocator, GroupId(0), values);
//   update.Place(3, GroupLocalAt(100, 0, 0));           // 표시 없음 = 이어지는 이동
//   update.Spawn(4, GroupLocalAt(200, 0, 0), 0.5f);    // 새 인스턴스
//   changes.instanceGroupUpdates = Span<const RenderInstanceGroupUpdate>(&update.View(), 1);
struct GroupUpdate {
    GroupUpdate(Allocator& allocator, render::RenderInstanceId instance,
                const render::RenderInstanceGroupValues& groupValues) noexcept
        : id(instance), values(groupValues), slots(allocator), transforms(allocator),
          flags(allocator), generations(allocator), randomSlots(allocator), randoms(allocator),
          customSlots(allocator), customData(allocator), emptied(allocator) {
    }

    void Place(uint32 slot, const render::RenderInstanceMatrix& local, uint8 slotFlags = 0,
               uint32 generation = 1) noexcept {
        Push(slots, slot);
        Push(transforms, local);
        Push(flags, slotFlags);
        Push(generations, generation);
    }

    void Spawn(uint32 slot, const render::RenderInstanceMatrix& local, float random = 0.0f,
               uint32 generation = 1) noexcept {
        Place(slot, local, render::RenderInstanceSlotReset, generation);
        Push(randomSlots, slot);
        Push(randoms, random);
    }

    void Custom(uint32 slot, Span<const float> floats) noexcept {
        Push(customSlots, slot);
        for (const float value : floats) {
            Push(customData, value);
        }
    }

    const render::RenderInstanceGroupUpdate& View() noexcept {
        view.id = id;
        view.values = values;
        view.transformSlots = slots.View();
        view.transforms = transforms.View();
        view.transformFlags = flags.View();
        view.generations = generations.View();
        view.randomSlots = randomSlots.View();
        view.randoms = randoms.View();
        view.customSlots = customSlots.View();
        view.customData = customData.View();
        view.emptied = emptied.View();
        return view;
    }

    template <typename T, typename Value>
    static void Push(Array<T>& array, const Value& value) noexcept {
        if (!array.TryPushBack(value)) {
            platform::Fatal("Test array could not grow");
        }
    }

    render::RenderInstanceId id;
    render::RenderInstanceGroupValues values;
    Array<uint32> slots;
    Array<render::RenderInstanceMatrix> transforms;
    Array<uint8> flags;
    Array<uint32> generations;
    Array<uint32> randomSlots;
    Array<float> randoms;
    Array<uint32> customSlots;
    Array<float> customData;
    Array<uint32> emptied;
    render::RenderInstanceGroupUpdate view;
};

// 모든 자리가 찬 payload다. 자리 s의 이동은 (step × s, 0, 0)이다.
inline SharedPtr<render::RenderInstancePayload>
MakeLinePayload(Allocator& allocator, uint32 slotCount, double step,
                uint32 customDataCount = 0) noexcept {
    auto created = SharedPtr<render::RenderInstancePayload>::TryMake(allocator, allocator);
    if (!created) {
        platform::Fatal("Test payload could not be created");
    }

    for (uint32 slot = 0; slot < slotCount; ++slot) {
        GroupUpdate::Push(created.Value()->transforms, GroupLocalAt(step * slot, 0.0, 0.0));
        GroupUpdate::Push(created.Value()->randoms, 0.0f);
        for (uint32 index = 0; index < customDataCount; ++index) {
            GroupUpdate::Push(created.Value()->customData, static_cast<float>(slot * 10 + index));
        }
    }

    return Move(created.Value());
}

// 모든 자리를 바꾸는 갱신이다.
inline render::RenderInstanceGroupUpdate
AllSlots(render::RenderInstanceId id, const render::RenderInstanceGroupValues& values,
         SharedPtr<render::RenderInstancePayload> payload,
         uint8 flags = render::RenderInstanceSlotReset) noexcept {
    render::RenderInstanceGroupUpdate update;
    update.id = id;
    update.values = values;
    update.all = Move(payload);
    update.allFlags = flags;
    update.allGeneration = 1;
    return update;
}

inline render::RenderInstanceGroupValues GroupValues(uint32 slotCount,
                                                     uint32 customDataCount = 0) noexcept {
    render::RenderInstanceGroupValues values;
    values.slotCount = slotCount;
    values.customDataCount = customDataCount;
    return values;
}

// 묶음 갱신 하나(와 그 묶음의 추가)만 든 변경 목록이다. 넘긴 값들이 목록보다 오래 살아야 한다.
inline render::SceneChangeList
GroupChanges(const render::RenderInstanceGroupUpdate& update,
             const render::RenderInstanceAdd* add = nullptr) noexcept {
    render::SceneChangeList changes;
    changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update, 1);
    if (add != nullptr) {
        changes.adds = Span<const render::RenderInstanceAdd>(add, 1);
    }

    return changes;
}

// 테이블 하나의 장치 쪽 사본이다. SceneTableBuffer처럼 바뀐 구간과 늘어난 끝만 옮긴다.
struct TableMirror {
    explicit TableMirror(Allocator& allocator) noexcept : bytes(allocator) {
    }

    void Apply(const render::SceneTableContents& contents) noexcept {
        const usize used = bytes.Size();
        if (!bytes.TryResize(contents.bytes.Size())) {
            platform::Fatal("Test table could not grow");
        }

        for (const render::ElementRange& range : contents.dirty) {
            const usize first = usize{range.first} * contents.strideBytes;
            Copy(contents.bytes, first, first + usize{range.count} * contents.strideBytes);
        }

        Copy(contents.bytes, used, bytes.Size());
    }

    void Copy(Span<const uint8> source, usize first, usize end) noexcept {
        const usize last = math::Min(end, bytes.Size());
        if (first < last) {
            platform::MemoryCopy(bytes.Data() + first, source.Data() + first, last - first);
        }
    }

    bool Matches(Span<const uint8> source) const noexcept {
        return bytes.Size() == source.Size() &&
               (source.IsEmpty() || memcmp(bytes.Data(), source.Data(), source.Size()) == 0);
    }

    Span<const shader::ShaderFloat4> Float4s() const noexcept {
        return Span<const shader::ShaderFloat4>(
            reinterpret_cast<const shader::ShaderFloat4*>(bytes.Data()),
            bytes.Size() / sizeof(shader::ShaderFloat4));
    }

    Array<uint8> bytes;
};

// 장면과 GPU Scene, 그리고 장치 버퍼를 흉내 낸 사본이다. 프레임마다 장면 적용 → GPU Scene 갱신 →
// 업로드 → 버퍼 늘리기다(RendererGpu::UploadScene의 순서).
struct GroupBench {
    explicit GroupBench(uint32 maxRows = 4096, uint32 growthRows = 4096) noexcept
        : meshes(allocator), materials(allocator), scene(allocator, SceneId),
          gpu(allocator, render::GpuSceneDesc{maxRows, GroupBenchFrameSlots, 0, growthRows}),
          rows(allocator), values(allocator), custom(allocator) {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        mesh.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        mesh.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        mesh.sections = Span<const render::RenderMeshSection>(&section, 1);
        mesh.bounds.center = Vec3d(1.0, 2.0, 3.0);
        mesh.bounds.extent = Vec3d(10.0, 20.0, 30.0);
        mesh.bounds.sphereRadius = 40.0;
        ready = materials.ready && meshes.Add(MeshId, mesh).IsOk();
    }

    ~GroupBench() {
        scene.Clear(meshes, materials);
    }

    render::RenderInstanceDesc
    Desc(const Mat4d& localToWorld,
         render::RenderInstanceKind kind =
             render::RenderInstanceKind::InstancedStaticMesh) const noexcept {
        render::RenderInstanceDesc desc;
        desc.kind = kind;
        desc.mesh = MeshId;
        desc.localToWorld = localToWorld;
        desc.actorWorldPosition = localToWorld.GetTranslation();
        desc.sectionMaterials = DrawSectionMaterials;
        return desc;
    }

    // 렌더러 프레임 하나다.
    bool Apply(const render::SceneChangeList& changes) noexcept {
        ++frame;
        if (!scene.ApplyInstanceChanges(changes, meshes, materials, frame) ||
            !gpu.Update(scene, meshes, frame)) {
            return false;
        }

        Upload();
        return true;
    }

    bool ApplyUpdate(const render::RenderInstanceGroupUpdate& update) noexcept {
        render::SceneChangeList changes;
        changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update, 1);
        return Apply(changes);
    }

    // 묶음 하나를 추가하고 갱신을 함께 보낸다.
    bool Add(render::RenderInstanceId id, const Mat4d& localToWorld,
             const render::RenderInstanceGroupUpdate& update) noexcept {
        const render::RenderInstanceAdd add{id, Desc(localToWorld)};
        render::SceneChangeList changes;
        changes.adds = Span<const render::RenderInstanceAdd>(&add, 1);
        changes.instanceGroupUpdates = Span<const render::RenderInstanceGroupUpdate>(&update, 1);
        return Apply(changes);
    }

    void Upload() noexcept {
        if (bufferRows == 0) {
            bufferRows = gpu.Capacity();
            Refill(bufferRows);
            gpu.SetBufferRows(bufferRows);
        }

        if (gpu.Capacity() > bufferRows) {
            if (gpu.Capacity() != nextRows) {
                platform::Fatal("GPU Scene uses more rows than the prepared buffer has");
            }

            // 렌더러처럼 옛 행을 새 버퍼로 옮긴다. 나머지는 쓰지 않은 값이다.
            bufferRows = nextRows;
            Refill(bufferRows);
        }

        for (const render::GpuSceneUploadRange& range : gpu.UploadRanges()) {
            if (range.firstRow + range.rowCount > bufferRows) {
                platform::Fatal("GPU Scene uploads past the end of its buffer");
            }

            const usize first = usize{range.firstRow} * render::GpuSceneInstanceFloat4Count;
            for (usize index = 0;
                 index < usize{range.rowCount} * render::GpuSceneInstanceFloat4Count; ++index) {
                rows[first + index] = gpu.UploadData()[range.firstFloat4 + index];
            }

            uploadedRows += range.rowCount;
        }

        gpu.MarkUploaded();
        if (gpu.WantedRows() > gpu.Capacity()) {
            if (growthFails) {
                gpu.NoteGrowthFailed();
                ++failedGrowths;
            } else {
                nextRows = gpu.WantedRows();
                gpu.SetBufferRows(nextRows);
            }
        }

        values.Apply(gpu.Groups().Values());
        gpu.Groups().MarkValuesUploaded();
        custom.Apply(gpu.Groups().Custom());
        gpu.Groups().MarkCustomUploaded();
    }

    // 버퍼를 rowCount행으로 늘린다. 앞의 내용은 그대로 두고 늘어난 행을 알아볼 수 있는 값으로
    // 채운다.
    void Refill(uint32 rowCount) noexcept {
        const usize kept = rows.Size();
        if (!rows.TryResize(usize{rowCount} * render::GpuSceneInstanceFloat4Count)) {
            platform::Fatal("Test buffer could not grow");
        }

        for (usize index = kept; index < rows.Size(); ++index) {
            rows[index] = {Unwritten, Unwritten, Unwritten, Unwritten};
        }
    }

    // 장치 버퍼의 행이다.
    const shader::ShaderFloat4* Row(uint32 gpuRow) const noexcept {
        return rows.Data() + usize{gpuRow} * render::GpuSceneInstanceFloat4Count;
    }

    // 묶음 자리의 장치 행이다.
    const shader::ShaderFloat4* SlotRow(uint32 sceneRow, uint32 slot) const noexcept {
        return Row(gpu.GroupRowsOf(sceneRow).first + slot);
    }

    bool IsFree(uint32 gpuRow) const noexcept {
        return Row(gpuRow)[render::GpuSceneCurrentPositionFloat4].w ==
               static_cast<float>(render::GpuSceneInstanceFlagFree);
    }

    static constexpr render::RenderSceneId SceneId{9, 3, 0};
    static constexpr render::RenderMeshId MeshId{SlotHandle{0, 1}};
    static constexpr float Unwritten = -777.0f;

    SystemAllocator allocator;
    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc mesh;
    render::RenderMeshTable meshes;
    ReadyMaterials materials;
    render::RenderScene scene;
    render::GpuScene gpu;
    // 장치 버퍼 사본과 그 행 수, 다음에 쓸 버퍼의 행 수다.
    Array<shader::ShaderFloat4> rows;
    uint32 bufferRows = 0;
    uint32 nextRows = 0;
    TableMirror values;
    TableMirror custom;
    uint64 frame = 0;
    uint64 uploadedRows = 0;
    uint32 failedGrowths = 0;
    bool growthFails = false;
    bool ready = false;
};

} // namespace rocks::renderer_test
