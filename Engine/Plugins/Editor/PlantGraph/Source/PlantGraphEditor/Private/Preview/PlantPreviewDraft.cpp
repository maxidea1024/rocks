// 노드의 결과를 화면에 놓을 모양으로 바꾼다(Docs/Design/Foliage 21.5절).
#include "PlantPreviewDraft.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <PlantGraphTools/Body/PlantBody.h>
#include <PlantGraphTools/Body/PlantFoliage.h>
#include <PlantGraphTools/Bones/PlantBones.h>
#include <PlantGraphTools/Export/PlantExportDraft.h>
#include <ProceduralMesh/MeshTangents.h>

namespace rocks::plant {

namespace {

// 취소를 이만큼의 가지나 잎마다 본다.
constexpr usize ItemsPerCheck = 1024;

class PreviewBuilder {
public:
    PreviewBuilder(const CancelToken& cancel, PlantPreviewDraft& out) noexcept
        : cancel_(cancel), out_(out), allocator_(out.trunks.GetAllocator()) {
    }

    Result<void> AddSeeds(const PlantSeeds& seeds) noexcept {
        if (auto sized = out_.seeds.TryReserve(seeds.points.Size()); !sized) {
            return sized;
        }

        for (const PlantSeedPoint& seed : seeds.points) {
            out_.bounds = out_.bounds.ExpandedToInclude(seed.position);
            if (auto added = out_.seeds.TryPushBack(seed.position); !added) {
                return added;
            }
        }

        out_.counts.points = seeds.points.Size();
        return Result<void>::Success();
    }

    Result<void> AddSkeleton(const PlantSkeleton& skeleton) noexcept {
        out_.counts.points = skeleton.points.Size();
        out_.counts.branches = skeleton.branches.Size();
        for (const PlantPoint& point : skeleton.points) {
            out_.bounds = out_.bounds.ExpandedToInclude(point.position);
        }

        usize lines = 0;
        for (const PlantBranch& branch : skeleton.branches) {
            lines += branch.pointCount > 1 ? branch.pointCount - 1 : 0;
        }

        if (lines > PlantPreviewDraft::MaxLines) {
            out_.hasTooManyLines = true;
            return Result<void>::Success();
        }

        if (auto sized = out_.branches.TryReserve(lines); !sized) {
            return sized;
        }

        for (const PlantBranch& branch : skeleton.branches) {
            const Span<const uint32> points = skeleton.PointsOf(branch);
            for (usize index = 1; index < points.Size(); ++index) {
                // 자리를 미리 잡았다.
                (void)out_.branches.TryPushBack({skeleton.points[points[index - 1]].position,
                                                 skeleton.points[points[index]].position});
            }
        }

        return GatherPlantValues(skeleton, out_);
    }

    // 본마다 부모에서 오는 선 하나다. 뿌리 본은 점이라 없다.
    Result<void> AddBones(const PlantBones& bones) noexcept {
        out_.counts.bones = bones.bones.Size();
        if (auto sized = out_.bones.TryReserve(bones.bones.Size()); !sized) {
            return sized;
        }

        for (const PlantBone& bone : bones.bones) {
            if (bone.parent != PlantBone::None) {
                (void)out_.bones.TryPushBack({bones.bones[bone.parent].position, bone.position});
            }
        }

        return Result<void>::Success();
    }

    // 가지마다 여섯 모난 원통 하나다.
    Result<void> AddTubes(const PlantSkeleton& skeleton) noexcept {
        constexpr usize Sides = PlantPreviewDraft::TubeSides;
        usize rings = 0;
        usize spans = 0;
        for (const PlantBranch& branch : skeleton.branches) {
            if (branch.pointCount > 1) {
                rings += branch.pointCount;
                spans += branch.pointCount - 1;
            }
        }

        if (spans == 0) {
            return Result<void>::Success();
        }

        if (rings * Sides > PlantPreviewDraft::MaxVertices) {
            out_.isTooLarge = true;
            return Result<void>::Success();
        }

        PlantPreviewTrunk trunk(allocator_);
        if (auto sized = trunk.section.vertices.TryReserve(rings * Sides); !sized) {
            return sized;
        }

        if (auto sized = trunk.section.indices.TryReserve(spans * Sides * 6); !sized) {
            return sized;
        }

        for (usize index = 0; index < skeleton.branches.Size(); ++index) {
            if (index % ItemsPerCheck == 0) {
                if (auto going = cancel_.CheckCancelled(); !going) {
                    return going;
                }
            }

            if (skeleton.branches[index].pointCount < 2) {
                continue;
            }

            if (auto added = AddTube(skeleton, skeleton.branches[index], trunk.section); !added) {
                return added;
            }
        }

        out_.counts.trunkTriangles = trunk.section.indices.Size() / 3;
        return out_.trunks.TryPushBack(Move(trunk));
    }

    Result<void> AddTrunk(const PlantBody& body) noexcept {
        out_.counts.trunkTriangles = body.mesh.indices.Size() / 3;
        for (uint32 slot = 0; slot < body.materials.Size(); ++slot) {
            if (auto added = AddSlot(body, slot); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    Result<void> AddLeaves(const PlantFoliage& foliage) noexcept {
        const usize first = out_.leaves.Size();
        for (const SoftObjectRef<StaticMesh>& mesh : foliage.meshes) {
            PlantPreviewLeaves made(allocator_);
            if (auto copied = made.mesh.TryAssign(mesh.asset, mesh.objectPath.View()); !copied) {
                return copied;
            }

            if (auto added = out_.leaves.TryPushBack(Move(made)); !added) {
                return added;
            }
        }

        for (usize index = 0; index < foliage.leaves.Size(); ++index) {
            if (index % ItemsPerCheck == 0) {
                if (auto going = cancel_.CheckCancelled(); !going) {
                    return going;
                }
            }

            // 내보내기가 빼는 잎은 화면에도 없다.
            const PlantLeaf& leaf = foliage.leaves[index];
            if (!(leaf.scale > PlantExportDraft::MinLeafScale)) {
                continue;
            }

            ++out_.counts.leaves;
            out_.bounds = out_.bounds.ExpandedToInclude(leaf.position);
            auto added = out_.leaves[first + leaf.mesh].transforms.TryPushBack(
                Transform(Quatd(leaf.rotation), Vec3d(leaf.position),
                          Vec3d::Splat(static_cast<double>(leaf.scale))));
            if (!added) {
                return added;
            }
        }

        // 놓은 잎이 없는 메시는 뺀다.
        usize kept = first;
        for (usize index = first; index < out_.leaves.Size(); ++index) {
            if (out_.leaves[index].transforms.IsEmpty()) {
                continue;
            }

            if (kept != index) {
                out_.leaves[kept] = Move(out_.leaves[index]);
            }

            ++kept;
        }

        while (out_.leaves.Size() > kept) {
            (void)out_.leaves.TryPopBack();
        }

        return Result<void>::Success();
    }

private:
    Result<void> AddTube(const PlantSkeleton& skeleton, const PlantBranch& branch,
                         ProceduralMeshSection& section) noexcept {
        constexpr uint32 Sides = PlantPreviewDraft::TubeSides;
        const Span<const uint32> points = skeleton.PointsOf(branch);
        const auto first = static_cast<uint32>(section.vertices.Size());
        const auto at = [&](usize index) noexcept -> const PlantPoint& {
            return skeleton.points[points[index]];
        };
        Vec3 tangent = Vec3::Up();
        Vec3 side = Vec3(1.0f, 0.0f, 0.0f);
        for (usize index = 0; index < points.Size(); ++index) {
            const usize before = index > 0 ? index - 1 : 0;
            const usize after = math::Min(index + 1, points.Size() - 1);
            tangent = (at(after).position - at(before).position).NormalizedOr(tangent);
            // 앞 고리의 옆 방향을 이어 쓰면 원통이 꼬이지 않는다.
            const Vec3 other =
                math::Abs(tangent.x) < 0.9f ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f);
            const Vec3 fallback = Cross(tangent, other).NormalizedOr(other);
            side = (side - tangent * Dot(side, tangent)).NormalizedOr(fallback);
            const Vec3 across = Cross(tangent, side);
            // 줄기가 아닌 가지의 첫 점에는 부모의 굵기가 적혀 있다.
            const usize thick = index == 0 && !branch.IsTrunk() ? 1 : index;
            const float radius = math::Max(at(thick).radius, 0.05f);
            for (uint32 corner = 0; corner < Sides; ++corner) {
                constexpr float Cosines[Sides] = {1.0f, 0.5f, -0.5f, -1.0f, -0.5f, 0.5f};
                constexpr float Half = 0.8660254f;
                constexpr float Sines[Sides] = {0.0f, Half, Half, 0.0f, -Half, -Half};
                const Vec3 outward = side * Cosines[corner] + across * Sines[corner];
                ProceduralMeshVertex vertex;
                vertex.position = at(index).position + outward * radius;
                vertex.normal = outward;
                vertex.tangent = ProceduralMeshTangent(tangent);
                if (auto added = section.vertices.TryPushBack(vertex); !added) {
                    return added;
                }
            }
        }

        for (uint32 ring = 0; ring + 1 < points.Size(); ++ring) {
            for (uint32 corner = 0; corner < Sides; ++corner) {
                const uint32 a = first + ring * Sides + corner;
                const uint32 b = first + ring * Sides + (corner + 1) % Sides;
                const uint32 corners[] = {a, a + Sides, b, b, a + Sides, b + Sides};
                if (auto added = section.indices.TryAppend(Span<const uint32>(corners)); !added) {
                    return added;
                }
            }
        }

        return Result<void>::Success();
    }

    // slot의 가지들을 모은다.
    Result<void> AddSlot(const PlantBody& body, uint32 slot) noexcept {
        if (auto going = cancel_.CheckCancelled(); !going) {
            return going;
        }

        const PlantTrunkMesh& mesh = body.mesh;
        usize vertexCount = 0;
        usize indexCount = 0;
        for (const PlantTrunkPart& part : mesh.parts) {
            if (part.slot == slot) {
                vertexCount += part.vertexCount;
                indexCount += part.indexCount;
            }
        }

        if (indexCount == 0) {
            return Result<void>::Success();
        }

        PlantPreviewTrunk trunk(allocator_);
        const SoftObjectRef<MaterialBase>& material = body.materials[slot];
        if (auto copied = trunk.material.TryAssign(material.asset, material.objectPath.View());
            !copied) {
            return copied;
        }

        Array<Vec3> positions(allocator_);
        Array<Vec2> uvs(allocator_);
        ProceduralMeshSection& section = trunk.section;
        if (!section.vertices.TryReserve(vertexCount) || !section.indices.TryReserve(indexCount) ||
            !positions.TryReserve(vertexCount) || !uvs.TryReserve(vertexCount)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PlantTrunkPart& part : mesh.parts) {
            if (part.slot != slot || part.indexCount == 0) {
                continue;
            }

            const auto base = static_cast<uint32>(section.vertices.Size());
            for (const PlantTrunkVertex& from :
                 mesh.vertices.View().Slice(part.firstVertex, part.vertexCount)) {
                ProceduralMeshVertex vertex;
                vertex.position = from.position;
                vertex.normal = from.normal;
                vertex.uv0 = from.uvs[0];
                vertex.uv1 = from.uvs[1];
                vertex.uv2 = from.uvs[2];
                if (!section.vertices.TryPushBack(vertex) ||
                    !positions.TryPushBack(from.position) || !uvs.TryPushBack(from.uvs[0])) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                out_.bounds = out_.bounds.ExpandedToInclude(from.position);
            }

            for (const uint32 index : mesh.indices.View().Slice(part.firstIndex, part.indexCount)) {
                if (auto added = section.indices.TryPushBack(index - part.firstVertex + base);
                    !added) {
                    return added;
                }
            }
        }

        Array<Vec3> normals(allocator_);
        Array<ProceduralMeshTangent> tangents(allocator_);
        if (auto made = CalculateMeshTangents(positions.View(), section.indices.View(), uvs.View(),
                                              normals, tangents);
            !made) {
            return made;
        }

        for (usize index = 0; index < tangents.Size(); ++index) {
            section.vertices[index].tangent = tangents[index];
        }

        return out_.trunks.TryPushBack(Move(trunk));
    }

    const CancelToken& cancel_;
    PlantPreviewDraft& out_;
    Allocator& allocator_;
};

} // namespace

Result<void> BuildPlantPreview(const PlantValue& value, const CancelToken& cancel,
                               PlantPreviewDraft& out) noexcept {
    PreviewBuilder builder(cancel, out);
    if (value.Is(PlantPinType::Seeds)) {
        return builder.AddSeeds(value.Seeds());
    }

    if (value.Is(PlantPinType::Skeleton)) {
        if (auto added = builder.AddSkeleton(value.Skeleton()); !added) {
            return added;
        }

        return builder.AddTubes(value.Skeleton());
    }

    if (!value.Is(PlantPinType::Mesh)) {
        return Result<void>::Success();
    }

    if (auto added = builder.AddSkeleton(value.Body().skeleton); !added) {
        return added;
    }

    if (const PlantBones* const bones = value.Bones(); bones != nullptr) {
        if (auto added = builder.AddBones(*bones); !added) {
            return added;
        }
    }

    if (auto added = builder.AddTrunk(value.Body()); !added) {
        return added;
    }

    return value.Foliage() != nullptr ? builder.AddLeaves(*value.Foliage())
                                      : Result<void>::Success();
}

} // namespace rocks::plant
