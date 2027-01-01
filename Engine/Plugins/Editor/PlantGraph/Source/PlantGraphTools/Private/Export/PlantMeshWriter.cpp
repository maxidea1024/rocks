#include "PlantMeshWriter.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks::plant {

namespace {

// 세 정점이 서로 다른지다. 메시 원본은 다른 삼각형을 받지 않는다.
bool IsWholeTriangle(Span<const uint32> corners) noexcept {
    return corners[0] != corners[1] && corners[1] != corners[2] && corners[2] != corners[0];
}

} // namespace

Result<void> PlantMeshWriter::Begin(uint32 uvChannels, bool hasColors, bool hasWeights) noexcept {
    uvChannels_ = uvChannels;
    for (usize slot = 0; slot < slots_.Size(); ++slot) {
        if (auto added = groups_.TryPushBack(MeshNoIndex); !added) {
            return added;
        }
    }

    struct Request {
        bool isWanted;
        MeshElement element;
        StringView name;
        MeshValueType type;
        uint32 channels;
        uint32& attribute;
    };
    const Request requests[] = {
        {true, MeshElement::Corner, MeshAttributeName::Normal, MeshValueType::Vec3, 1, normal_},
        {true, MeshElement::Corner, MeshAttributeName::TexCoord, MeshValueType::Vec2, uvChannels,
         texCoord_},
        {hasColors, MeshElement::Corner, MeshAttributeName::Color, MeshValueType::Vec4, 1, color_},
        {hasWeights, MeshElement::Vertex, MeshAttributeName::SkinWeights,
         MeshValueType::BoneInfluences, 1, weight_},
        {true, MeshElement::PolygonGroup, MeshAttributeName::MaterialSlotName, MeshValueType::Name,
         1, slotName_},
    };
    for (const Request& request : requests) {
        if (!request.isWanted) {
            continue;
        }

        auto added = mesh_.AddAttribute(request.element, request.name, request.type,
                                        static_cast<uint8>(request.channels));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        request.attribute = added.Value();
    }

    return Result<void>::Success();
}

Result<void> PlantMeshWriter::AddTrunk(const PlantBody& body, Span<const uint32> slots,
                                       Span<const PlantBoneWeights> weights) noexcept {
    for (usize index = 0; index < body.mesh.vertices.Size(); ++index) {
        const PlantTrunkVertex& vertex = body.mesh.vertices[index];
        if (auto added = AddVertex(vertex.position, vertex.normal); !added) {
            return added;
        }

        const auto at = static_cast<uint32>(index);
        for (uint32 channel = 0; channel < PlantTrunkVertex::UvCount; ++channel) {
            mesh_.SetVec2(texCoord_, channel, at, vertex.uvs[channel]);
        }

        if (weights.IsEmpty()) {
            continue;
        }

        BoneInfluence influences[PlantBoneWeights::Count];
        usize count = 0;
        for (usize slot = 0; slot < PlantBoneWeights::Count; ++slot) {
            if (weights[index].weights[slot] > 0) {
                influences[count++] = {.boneIndex = weights[index].bones[slot],
                                       .weight = weights[index].weights[slot]};
            }
        }

        const Span<const BoneInfluence> used(influences, count);
        if (auto set = mesh_.SetInfluences(weight_, at, used); !set) {
            return set;
        }
    }

    // 가지는 정점을 나눠 쓰지 않으므로 변을 한 번에 모은다. 가지마다 모으면 굵은 줄기 때문에 커진
    // 집합을 작은 가지마다 비우게 된다.
    auto edges = CollectEdges(body.mesh.indices.View());
    if (edges) {
        edges = AddEdges(0);
    }

    if (!edges) {
        return edges;
    }

    for (const PlantTrunkPart& part : body.mesh.parts) {
        if (part.indexCount == 0) {
            continue;
        }

        auto group = GroupOf(slots[part.slot]);
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        const auto indices = body.mesh.indices.View().Slice(part.firstIndex, part.indexCount);
        if (auto added = AddTriangles(indices, 0, group.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PlantMeshWriter::BeginLeaves(const PlantLeafGeometry& geometry,
                                          Span<const uint32> slots) noexcept {
    leaf_ = &geometry;
    leafSlots_ = slots;
    return CollectEdges(geometry.indices.View());
}

Result<void> PlantMeshWriter::AddLeaf(const PlantLeaf& leaf, uint32 bone) noexcept {
    const uint32 first = mesh_.Count(MeshElement::Vertex);
    const usize count = leaf_->positions.Size();
    const uint32 channels = math::Min(leaf_->uvChannels, uvChannels_);
    for (usize index = 0; index < count; ++index) {
        const Vec3 position =
            leaf.position + leaf.rotation.RotateVector(leaf_->positions[index] * leaf.scale);
        if (auto added = AddVertex(position, leaf.rotation.RotateVector(leaf_->normals[index]));
            !added) {
            return added;
        }

        const uint32 at = first + static_cast<uint32>(index);
        for (uint32 channel = 0; channel < channels; ++channel) {
            mesh_.SetVec2(texCoord_, channel, at, leaf_->uvs[channel * count + index]);
        }

        if (color_ != MeshNoAttribute && !leaf_->colors.IsEmpty()) {
            mesh_.SetVec4(color_, 0, at, leaf_->colors[index]);
        }

        if (weight_ != MeshNoAttribute) {
            const BoneInfluence influence[] = {
                {.boneIndex = static_cast<uint16>(bone), .weight = BoneWeightTotal}};
            if (auto set = mesh_.SetInfluences(weight_, at, influence); !set) {
                return set;
            }
        }
    }

    if (auto added = AddEdges(first); !added) {
        return added;
    }

    for (const PlantLeafSection& section : leaf_->sections) {
        auto group = GroupOf(leafSlots_[section.slot]);
        if (!group) {
            return Result<void>::Failure(group.Error());
        }

        const auto indices = leaf_->indices.View().Slice(section.firstIndex, section.indexCount);
        if (auto added = AddTriangles(indices, first, group.Value()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<uint32> PlantMeshWriter::GroupOf(uint32 slot) noexcept {
    if (groups_[slot] != MeshNoIndex) {
        return Result<uint32>::Success(groups_[slot]);
    }

    auto group = mesh_.AddPolygonGroup();
    if (!group) {
        return group;
    }

    if (auto named = mesh_.SetNameValue(slotName_, 0, group.Value(), slots_[slot].name.View());
        !named) {
        return Result<uint32>::Failure(named.Error());
    }

    groups_[slot] = group.Value();
    return group;
}

Result<void> PlantMeshWriter::AddVertex(const Vec3& position, const Vec3& normal) noexcept {
    auto vertex = mesh_.AddVertex(position);
    if (!vertex) {
        return Result<void>::Failure(vertex.Error());
    }

    auto corner = mesh_.AddCorner(vertex.Value());
    if (!corner) {
        return Result<void>::Failure(corner.Error());
    }

    mesh_.SetVec3(normal_, 0, corner.Value(), normal);
    return Result<void>::Success();
}

Result<void> PlantMeshWriter::CollectEdges(Span<const uint32> indices) noexcept {
    edges_.Clear();
    edgeList_.Clear();
    for (usize first = 0; first < indices.Size(); first += 3) {
        const Span<const uint32> corners = indices.Slice(first, 3);
        if (!IsWholeTriangle(corners)) {
            continue;
        }

        for (usize side = 0; side < 3; ++side) {
            const uint32 low = math::Min(corners[side], corners[(side + 1) % 3]);
            const uint32 high = math::Max(corners[side], corners[(side + 1) % 3]);
            auto added = edges_.Add((static_cast<uint64>(high) << 32) | low);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                continue;
            }

            if (auto kept = edgeList_.TryPushBack({.first = low, .second = high}); !kept) {
                return kept;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PlantMeshWriter::AddEdges(uint32 first) noexcept {
    for (const MeshEdgeVertices& edge : edgeList_) {
        if (auto added = mesh_.AddEdge(first + edge.first, first + edge.second); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> PlantMeshWriter::AddTriangles(Span<const uint32> indices, uint32 first,
                                           uint32 group) noexcept {
    for (usize at = 0; at < indices.Size(); at += 3) {
        const Span<const uint32> source = indices.Slice(at, 3);
        if (!IsWholeTriangle(source)) {
            continue;
        }

        const uint32 corners[] = {first + source[0], first + source[1], first + source[2]};
        auto polygon = mesh_.AddPolygon(corners, group);
        if (!polygon) {
            return Result<void>::Failure(polygon.Error());
        }

        if (auto added = mesh_.AddTriangle(corners[0], corners[1], corners[2], polygon.Value());
            !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::plant
