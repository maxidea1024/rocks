#include <WorldIntegration/Rendering/RenderClothUpdateBuild.h>

#include <Core/Math/Matrix4.h>
#include <Platform/Memory.h>
#include <RenderData/RenderClothData.h>
#include <RenderData/RenderSkinBone.h>

namespace rocks {

namespace {

// 결과 i가 렌더 자료 후보인가다(위치 있음, 같은 LOD, 메시 천 섹션에 그 dataIndex — 섹션을
// 돌려준다, 아니면 nullptr).
const render::RenderMeshClothSection*
FindClothResultSection(const ClothSimResult& result, uint32 dataIndex,
                       Span<const render::RenderMeshClothSection> sections, uint32 lod) noexcept {
    if (result.positions.IsEmpty() || result.lod < 0 || static_cast<uint32>(result.lod) != lod) {
        return nullptr;
    }

    for (const render::RenderMeshClothSection& section : sections) {
        if (section.dataIndex == dataIndex) {
            return &section;
        }
    }

    return nullptr;
}

// 렌더러 계약(Renderer 38.5e절 결정 4)을 지키는 결과인가다.
bool IsClothResultValid(const ClothSimResult& result,
                        const render::RenderMeshClothSection& section) noexcept {
    if (result.normals.Size() != result.positions.Size() ||
        result.positions.Size() < section.requiredSimVertices ||
        !result.componentRelativeTransform.IsValid()) {
        return false;
    }

    for (usize index = 0; index < result.positions.Size(); ++index) {
        if (!result.positions[index].IsFinite() || !result.normals[index].IsFinite()) {
            return false;
        }
    }

    return true;
}

// Vec3 배열을 arena에 복사한다.
Result<Span<const Vec3>> CopyClothVectors(FrameArena& arena, Span<const Vec3> source) noexcept {
    auto copied = arena.TryNewArray<Vec3>(source.Size());
    if (!copied) {
        return Result<Span<const Vec3>>::Failure(copied.Error());
    }

    if (!source.IsEmpty()) {
        platform::MemoryCopy(copied.Value().Data(), source.Data(), source.Size() * sizeof(Vec3));
    }

    return Result<Span<const Vec3>>::Success(
        Span<const Vec3>(copied.Value().Data(), source.Size()));
}

// 행 벡터 affine 행렬의 열 셋이다(RenderSkinBone — 성분 i = dot(float4(p, 1), columns[i])).
render::RenderSkinBone ClothRenderColumns(const Mat4d& matrix) noexcept {
    render::RenderSkinBone bone;
    for (int column = 0; column < 3; ++column) {
        for (int row = 0; row < 4; ++row) {
            bone.columns[column][row] = static_cast<float>(matrix.At(row, column));
        }
    }

    return bone;
}

} // namespace

Result<usize> BuildRenderClothUpdate(FrameArena& arena, const ClothSimulationUpdate& cloth,
                                     Span<const render::RenderMeshClothSection> sections,
                                     uint32 lod, render::RenderClothUpdate& out) noexcept {
    usize count = 0;
    usize invalid = 0;
    for (usize index = 0; index < cloth.results.Size(); ++index) {
        const ClothSimResult& result = cloth.results[index];
        const render::RenderMeshClothSection* section =
            FindClothResultSection(result, static_cast<uint32>(index), sections, lod);
        if (section == nullptr) {
            continue;
        }

        const bool valid = IsClothResultValid(result, *section);
        count += valid ? 1u : 0u;
        invalid += valid ? 0u : 1u;
    }

    Span<render::RenderClothData> data;
    if (count != 0) {
        auto made = arena.TryNewArray<render::RenderClothData>(count);
        if (!made) {
            return Result<usize>::Failure(made.Error());
        }

        data = made.Value();
    }

    usize written = 0;
    for (usize index = 0; index < cloth.results.Size(); ++index) {
        const ClothSimResult& result = cloth.results[index];
        const render::RenderMeshClothSection* section =
            FindClothResultSection(result, static_cast<uint32>(index), sections, lod);
        if (section == nullptr || !IsClothResultValid(result, *section)) {
            continue;
        }

        auto positions = CopyClothVectors(arena, result.positions.View());
        auto normals = CopyClothVectors(arena, result.normals.View());
        if (!positions || !normals) {
            return Result<usize>::Failure(!positions ? positions.Error() : normals.Error());
        }

        render::RenderClothData& entry = data[written++];
        entry.dataIndex = static_cast<uint32>(index);
        entry.positions = positions.Value();
        entry.normals = normals.Value();
        entry.clothToLocal = ClothRenderColumns(result.componentRelativeTransform.ToMatrix());
    }

    out.data = Span<const render::RenderClothData>(data.Data(), written);
    out.blendWeight = cloth.blendWeight;
    out.worldScale = Vec3(static_cast<float>(cloth.componentToWorld.scale.x),
                          static_cast<float>(cloth.componentToWorld.scale.y),
                          static_cast<float>(cloth.componentToWorld.scale.z));
    return Result<usize>::Success(invalid);
}

} // namespace rocks
