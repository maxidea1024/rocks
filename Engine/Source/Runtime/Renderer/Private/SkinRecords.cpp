#include <Renderer/SkinRecords.h>

#include <Renderer/RenderMeshTable.h>
#include <Renderer/RenderScene.h>

// skinned 인스턴스의 skin 레코드다(Docs/Design/Renderer 38.5a절 RS12a).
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

} // namespace

Result<void> BuildSkinRecords(const RenderScene& scene, const RenderMeshTable& meshes, uint64 frame,
                              uint64 maxElements, Array<float>& data,
                              Array<uint32>& records) noexcept {
    data.Clear();
    records.Clear();
    const uint32 rows = scene.RowCount();
    if (auto sized = records.TryResize(rows); !sized) {
        return sized;
    }

    // 원소 합을 먼저 센다(넘침이면 아무것도 쓰지 않는다).
    uint64 elements = 0;
    for (uint32 row = 0; row < rows; ++row) {
        records[row] = NoSkinRecord;
        if (!scene.IsRowAlive(row) || scene.Kind(row) != RenderInstanceKind::SkinnedMesh) {
            continue;
        }

        const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
        if (mesh == nullptr || mesh->boneCount == 0) {
            continue;
        }

        elements += SkinRecordHeaderElements +
                    2ull * SkinRecordBoneElements * static_cast<uint64>(mesh->boneCount);
    }

    if (elements > maxElements) {
        records.Clear();
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto reserved =
            data.TryEnsureCapacity(static_cast<usize>(elements) * SkinRecordElementFloats);
        !reserved) {
        records.Clear();
        return reserved;
    }

    const RenderSkinBone identity = IdentitySkinBone();
    for (uint32 row = 0; row < rows; ++row) {
        if (!scene.IsRowAlive(row) || scene.Kind(row) != RenderInstanceKind::SkinnedMesh) {
            continue;
        }

        const RenderMesh* mesh = meshes.Find(scene.Mesh(row));
        if (mesh == nullptr || mesh->boneCount == 0) {
            continue;
        }

        const uint32 bones = mesh->boneCount;
        const uint32 header = static_cast<uint32>(data.Size() / SkinRecordElementFloats);
        const uint32 current = header + SkinRecordHeaderElements;
        const uint32 previous = current + bones * SkinRecordBoneElements;
        records[row] = header;
        (void)data.TryPushBack(static_cast<float>(current));
        (void)data.TryPushBack(static_cast<float>(previous));
        (void)data.TryPushBack(static_cast<float>(bones));
        (void)data.TryPushBack(SkinNoMorph);
        const Span<const RenderSkinBone> pose = scene.SkinBones(row);
        const Span<const RenderSkinBone> before = scene.PreviousSkinBones(row, frame);
        for (uint32 bone = 0; bone < bones; ++bone) {
            AppendSkinBone(data, pose.Size() == bones ? pose[bone] : identity);
        }

        for (uint32 bone = 0; bone < bones; ++bone) {
            AppendSkinBone(data, before.Size() == bones ? before[bone] : identity);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::render
