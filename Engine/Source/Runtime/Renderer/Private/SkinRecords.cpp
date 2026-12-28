#include <Renderer/SkinRecords.h>

#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

// skinned 인스턴스의 skin 레코드다(Docs/Design/Renderer 38.5a절 RS12a, morph 38.5c절 RS12c).
namespace rocks::render {

namespace {

// 본 하나(열 셋)를 data 끝에 붙인다. 용량은 호출자가 확보했다.
void AppendSkinBone(Array<float>& data, const RenderSkinBone& bone) noexcept {
    for (const auto& column : bone.columns) {
        for (const float value : column) {
            (void)data.TryPushBack(value);
        }
    }
}

// 단위 행렬 본(bind pose)이다.
RenderSkinBone IdentitySkinBone() noexcept {
    RenderSkinBone bone;
    bone.columns[0][0] = 1.0f;
    bone.columns[1][1] = 1.0f;
    bone.columns[2][2] = 1.0f;
    return bone;
}

// 0이 아닌 가중치가 있는가다.
bool AnyWeight(Span<const float> weights) noexcept {
    for (const float weight : weights) {
        if (weight != 0.0f) {
            return true;
        }
    }

    return false;
}

// 두 가중치 목록이 같은가다(빈 목록은 모두 0이다).
bool SameWeights(Span<const float> left, Span<const float> right) noexcept {
    if (left.Size() != right.Size()) {
        return !AnyWeight(left) && !AnyWeight(right);
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 행의 morph 몫이다(그리지 않으면 active가 거짓).
struct RowMorph {
    bool active = false;
    bool moving = false;
};

RowMorph MorphOf(const RenderScene& scene, const RenderMesh& mesh, uint32 row,
                 uint64 frame) noexcept {
    RowMorph result;
    if (mesh.morphTargetCount == 0) {
        return result;
    }

    const Span<const float> current = scene.SkinMorphWeights(row);
    const Span<const float> previous = scene.PreviousSkinMorphWeights(row, frame);
    result.active = AnyWeight(current) || AnyWeight(previous);
    result.moving = result.active && !SameWeights(current, previous);
    return result;
}

// 가중치 목록을 morph 수만큼 붙인다(빈 목록은 0).
void AppendWeights(Array<float>& weights, Span<const float> values, uint32 count) noexcept {
    for (uint32 index = 0; index < count; ++index) {
        (void)weights.TryPushBack(index < values.Size() ? values[index] : 0.0f);
    }
}

} // namespace

Result<void> BuildSkinRecords(const RenderScene& scene, const RenderMeshTable& meshes, uint64 frame,
                              uint64 maxElements, uint64 maxMorphElements, Array<float>& data,
                              Array<uint32>& records, MorphFrameData& morph) noexcept {
    data.Clear();
    records.Clear();
    morph.weights.Clear();
    morph.jobs.Clear();
    morph.deltaElements = 0;
    const uint32 rows = scene.RowCount();
    if (auto sized = records.TryResize(rows); !sized) {
        return sized;
    }

    // 원소 합을 먼저 센다(넘침이면 아무것도 쓰지 않는다). 헤더는 빈 자리까지 모두 있다.
    const uint32 slots = scene.SkinSlotCount();
    uint64 elements = uint64{slots} * SkinRecordHeaderElements;
    uint64 deltaElements = 0;
    uint64 weightCount = 0;
    usize jobCount = 0;
    for (uint32 row = 0; row < rows; ++row) {
        records[row] = NoSkinRecord;
        if (!scene.IsRowAlive(row) || scene.Kind(row) != RenderInstanceKind::SkinnedMesh) {
            continue;
        }

        const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
        if (mesh == nullptr || mesh->boneCount == 0) {
            continue;
        }

        const RowMorph rowMorph = MorphOf(scene, *mesh, row, frame);
        elements += (rowMorph.active ? SkinRecordMorphElements : 0u) +
                    2ull * SkinRecordBoneElements * static_cast<uint64>(mesh->boneCount);
        if (rowMorph.active) {
            const uint64 sets = rowMorph.moving ? 2u : 1u;
            deltaElements += sets * MorphDeltaUintsPerVertex * mesh->vertexCount;
            weightCount += sets * mesh->morphTargetCount;
            jobCount += static_cast<usize>(sets);
        }
    }

    if (elements > maxElements || deltaElements > maxMorphElements ||
        weightCount > maxMorphElements) {
        records.Clear();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto reserved =
            data.TryEnsureCapacity(static_cast<usize>(elements) * SkinRecordElementFloats);
        !reserved) {
        records.Clear();
        return reserved;
    }

    if (auto reserved = morph.weights.TryEnsureCapacity(static_cast<usize>(weightCount));
        !reserved) {
        records.Clear();
        data.Clear();
        return reserved;
    }

    if (auto reserved = morph.jobs.TryEnsureCapacity(jobCount); !reserved) {
        records.Clear();
        data.Clear();
        return reserved;
    }

    // 용량은 위에서 확보했다. 행이 채우지 않는 헤더는 0으로 남는다.
    (void)data.TryResize(usize{slots} * SkinRecordHeaderElements * SkinRecordElementFloats);
    const RenderSkinBone identity = IdentitySkinBone();
    uint32 deltaFirst = 0;
    for (uint32 row = 0; row < rows; ++row) {
        if (!scene.IsRowAlive(row) || scene.Kind(row) != RenderInstanceKind::SkinnedMesh) {
            continue;
        }

        const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
        if (mesh == nullptr || mesh->boneCount == 0) {
            continue;
        }

        const RowMorph rowMorph = MorphOf(scene, *mesh, row, frame);
        const uint32 bones = mesh->boneCount;
        const uint32 header = scene.SkinSlot(row) * SkinRecordHeaderElements;
        const uint32 morphHeader = static_cast<uint32>(data.Size() / SkinRecordElementFloats);
        const uint32 current = morphHeader + (rowMorph.active ? SkinRecordMorphElements : 0u);
        const uint32 previous = current + bones * SkinRecordBoneElements;
        records[row] = header;
        float* const headerValues = data.Data() + usize{header} * SkinRecordElementFloats;
        headerValues[0] = static_cast<float>(current);
        headerValues[1] = static_cast<float>(previous);
        headerValues[2] = static_cast<float>(bones);
        headerValues[3] = rowMorph.active ? static_cast<float>(morphHeader) : SkinNoMorph;
        if (rowMorph.active) {
            const uint32 setElements = MorphDeltaUintsPerVertex * mesh->vertexCount;
            const uint32 currentDelta = deltaFirst;
            const uint32 previousDelta = rowMorph.moving ? deltaFirst + setElements : deltaFirst;
            (void)data.TryPushBack(static_cast<float>(currentDelta));
            (void)data.TryPushBack(static_cast<float>(previousDelta));
            (void)data.TryPushBack(static_cast<float>(mesh->vertexCount));
            (void)data.TryPushBack(0.0f);
            const uint32 count = mesh->morphTargetCount;
            const uint32 weightFirst = static_cast<uint32>(morph.weights.Size());
            AppendWeights(morph.weights, scene.SkinMorphWeights(row), count);
            (void)morph.jobs.TryPushBack(MorphGatherJob{row, scene.Mesh(row), mesh->vertexCount,
                                                        count, weightFirst, currentDelta});
            if (rowMorph.moving) {
                const uint32 previousWeights = static_cast<uint32>(morph.weights.Size());
                AppendWeights(morph.weights, scene.PreviousSkinMorphWeights(row, frame), count);
                (void)morph.jobs.TryPushBack(MorphGatherJob{row, scene.Mesh(row), mesh->vertexCount,
                                                            count, previousWeights, previousDelta});
            }

            deltaFirst += (rowMorph.moving ? 2u : 1u) * setElements;
        }

        const Span<const RenderSkinBone> pose = scene.SkinBones(row);
        const Span<const RenderSkinBone> before = scene.PreviousSkinBones(row, frame);
        for (uint32 bone = 0; bone < bones; ++bone) {
            AppendSkinBone(data, pose.Size() == bones ? pose[bone] : identity);
        }

        for (uint32 bone = 0; bone < bones; ++bone) {
            AppendSkinBone(data, before.Size() == bones ? before[bone] : identity);
        }
    }

    morph.deltaElements = deltaFirst;
    return Result<void>::Success();
}

Result<void> BuildEmptySkinRecords(uint32 slotCount, Array<float>& data) noexcept {
    data.Clear();
    return data.TryResize(usize{slotCount} * SkinRecordHeaderElements * SkinRecordElementFloats);
}

} // namespace rocks::render
