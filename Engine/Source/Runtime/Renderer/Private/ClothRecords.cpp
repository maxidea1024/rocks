#include <Renderer/ClothRecords.h>

#include <Core/Math/MathUtility.h>
#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>
#include <Renderer/SkinRecords.h>

// skinned 인스턴스 천 섹션의 레코드·천 변형 작업이다(Docs/Design/Renderer 38.5e절 RS12e).
namespace rocks::render {

namespace {

// 작업 번호·원소 번호를 담는 uint32의 상한이다(texelBufferElements가 더 커도 여기서 자른다).
constexpr uint64 ClothElementIndexLimit = 0xFFFF'FFFFull;
// float로 담는 번호(묶음 머리 원소·천 결과 quad)의 상한이다(float가 정확히 담는 정수 2^24).
constexpr uint64 ClothFloatIndexLimit = 1ull << 24;

// 행 레코드를 쓸 수 있는 천 섹션 행인가다(그렇다면 메시를 돌려준다).
const RenderMesh* ClothRowMesh(const RenderScene& scene, const RenderMeshTable& meshes,
                               Span<const uint32> skinRecords, uint32 row) noexcept {
    if (!scene.IsRowAlive(row) || scene.Kind(row) != RenderInstanceKind::SkinnedMesh ||
        row >= skinRecords.Size() || skinRecords[row] == NoSkinRecord) {
        return nullptr;
    }

    const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
    return mesh != nullptr && !mesh->clothSections.IsEmpty() ? mesh : nullptr;
}

void PushClothFloat4(Array<float>& values, float x, float y, float z, float w) noexcept {
    (void)values.TryPushBack(x);
    (void)values.TryPushBack(y);
    (void)values.TryPushBack(z);
    (void)values.TryPushBack(w);
}

// 작업 하나의 시뮬레이션 자료(머리 + 정점마다 위치·법선)를 붙인다. 용량은 호출자가 확보했다.
void AppendClothSim(Array<float>& simData, const RenderClothSlot& slot, const Vec3& worldScale,
                    float blendWeight) noexcept {
    for (const auto& column : slot.clothToLocal.columns) {
        PushClothFloat4(simData, column[0], column[1], column[2], column[3]);
    }

    PushClothFloat4(simData, math::Abs(worldScale.x), math::Abs(worldScale.y),
                    math::Abs(worldScale.z), blendWeight);
    for (usize vertex = 0; vertex < slot.positions.Size(); ++vertex) {
        const Vec3& position = slot.positions[vertex];
        const Vec3& normal = slot.normals[vertex];
        PushClothFloat4(simData, position.x, position.y, position.z, 0.0f);
        PushClothFloat4(simData, normal.x, normal.y, normal.z, 0.0f);
    }
}

} // namespace

Result<void> BuildClothRecords(const RenderScene& scene, const RenderMeshTable& meshes,
                               uint64 frame, uint64 maxElements, Span<const uint32> skinRecords,
                               Array<float>& data, ClothFrameData& cloth) noexcept {
    cloth.simData.Clear();
    cloth.jobs.Clear();
    cloth.records.Clear();
    cloth.vertexElements = 0;
    const usize dataStart = data.Size();
    const uint32 rows = scene.RowCount();
    const uint64 limit =
        maxElements < ClothElementIndexLimit ? maxElements : ClothElementIndexLimit;

    // 원소 합을 먼저 센다(넘침이면 아무것도 쓰지 않는다).
    uint64 recordElements = 0;
    uint64 simElements = 0;
    uint64 vertexElements = 0;
    usize jobCount = 0;
    usize recordCount = 0;
    for (uint32 row = 0; row < rows; ++row) {
        const RenderMesh* mesh = ClothRowMesh(scene, meshes, skinRecords, row);
        if (mesh == nullptr) {
            continue;
        }

        for (const RenderMeshClothSection& section : mesh->clothSections) {
            recordElements += ClothRecordElements;
            ++recordCount;
            const uint32 slot = scene.FindClothSlot(row, section.dataIndex);
            if (slot == RenderNoClothSlot) {
                continue;
            }

            const uint64 simVertices = scene.ClothSlot(row, slot).positions.Size();
            const bool moving = scene.IsClothSlotMoving(row, slot, frame);
            const uint64 sets = moving ? 2u : 1u;
            simElements += sets * (ClothSimHeaderElements + ClothSimVertexElements * simVertices);
            vertexElements += uint64{section.vertexCount} * ClothVertexQuadUints *
                              (ClothVertexCurrentQuads + (moving ? ClothVertexPreviousQuads : 0u));
            jobCount += static_cast<usize>(sets);
        }
    }

    const uint64 dataElements = dataStart / SkinRecordElementFloats + recordElements;
    if (dataElements > limit || dataElements > ClothFloatIndexLimit || simElements > limit ||
        vertexElements > limit || vertexElements / ClothVertexQuadUints > ClothFloatIndexLimit) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto reserved = data.TryEnsureCapacity(dataStart + static_cast<usize>(recordElements) *
                                                               SkinRecordElementFloats);
        !reserved) {
        return reserved;
    }

    if (auto reserved = cloth.simData.TryEnsureCapacity(static_cast<usize>(simElements) *
                                                        SkinRecordElementFloats);
        !reserved) {
        return reserved;
    }

    if (auto reserved = cloth.jobs.TryEnsureCapacity(jobCount); !reserved) {
        return reserved;
    }

    if (auto reserved = cloth.records.TryEnsureCapacity(recordCount); !reserved) {
        return reserved;
    }

    uint32 vertexCursor = 0;
    for (uint32 row = 0; row < rows; ++row) {
        const RenderMesh* mesh = ClothRowMesh(scene, meshes, skinRecords, row);
        if (mesh == nullptr) {
            continue;
        }

        const usize header = static_cast<usize>(skinRecords[row]) * SkinRecordElementFloats;
        const float currentBone = data[header];
        const float previousBone = data[header + 1];
        const float boneCount = data[header + 2];
        const float blendWeight = scene.ClothBlendWeight(row);
        const Vec3& worldScale = scene.ClothWorldScale(row);
        for (uint32 index = 0; index < mesh->clothSections.Size(); ++index) {
            const RenderMeshClothSection& section = mesh->clothSections[index];
            const uint32 block = static_cast<uint32>(data.Size() / SkinRecordElementFloats);
            (void)cloth.records.TryPushBack(ClothSectionRecord{row, section.section, block});
            const uint32 slot = scene.FindClothSlot(row, section.dataIndex);
            if (slot == RenderNoClothSlot) {
                PushClothFloat4(data, currentBone, previousBone, boneCount, ClothNoData);
                PushClothFloat4(data, 0.0f, 0.0f, 0.0f, 0.0f);
                continue;
            }

            const bool moving = scene.IsClothSlotMoving(row, slot, frame);
            const uint32 currentFirst = vertexCursor;
            const uint32 currentUints =
                section.vertexCount * ClothVertexCurrentQuads * ClothVertexQuadUints;
            const uint32 previousFirst = moving ? currentFirst + currentUints : currentFirst;
            const uint32 previousStride =
                moving ? ClothVertexPreviousQuads : ClothVertexCurrentQuads;
            PushClothFloat4(data, currentBone, previousBone, boneCount,
                            static_cast<float>(block + 1));
            PushClothFloat4(data, static_cast<float>(currentFirst / ClothVertexQuadUints),
                            static_cast<float>(previousFirst / ClothVertexQuadUints),
                            static_cast<float>(section.firstVertex),
                            static_cast<float>(previousStride));

            const RenderClothSlot current = scene.ClothSlot(row, slot);
            const uint32 simVertices = static_cast<uint32>(current.positions.Size());
            const uint32 currentSim =
                static_cast<uint32>(cloth.simData.Size() / SkinRecordElementFloats);
            AppendClothSim(cloth.simData, current, worldScale, blendWeight);
            (void)cloth.jobs.TryPushBack(ClothDeformJob{
                row, scene.Mesh(row), index, section.vertexCount, section.influenceCount,
                currentSim, simVertices, currentFirst, ClothVertexCurrentQuads});
            vertexCursor = currentFirst + currentUints;
            if (moving) {
                const RenderClothSlot previous = scene.PreviousClothSlot(row, slot, frame);
                const uint32 previousSim =
                    static_cast<uint32>(cloth.simData.Size() / SkinRecordElementFloats);
                AppendClothSim(cloth.simData, previous, worldScale, blendWeight);
                (void)cloth.jobs.TryPushBack(ClothDeformJob{
                    row, scene.Mesh(row), index, section.vertexCount, section.influenceCount,
                    previousSim, simVertices, previousFirst, ClothVertexPreviousQuads});
                vertexCursor = previousFirst + section.vertexCount * ClothVertexPreviousQuads *
                                                   ClothVertexQuadUints;
            }
        }
    }

    cloth.vertexElements = vertexCursor;
    return Result<void>::Success();
}

uint32 ClothSectionSkinRecord(const ClothFrameData& cloth, Span<const uint32> skinRecords,
                              uint32 row, uint32 section) noexcept {
    // records는 (행, section) 오름차순이다.
    usize low = 0;
    usize high = cloth.records.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        const ClothSectionRecord& record = cloth.records[middle];
        if (record.row < row || (record.row == row && record.section < section)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < cloth.records.Size() && cloth.records[low].row == row &&
        cloth.records[low].section == section) {
        return cloth.records[low].record;
    }

    return row < skinRecords.Size() ? skinRecords[row] : NoSkinRecord;
}

} // namespace rocks::render
