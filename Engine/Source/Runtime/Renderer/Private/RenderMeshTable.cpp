#include <Renderer/RenderMeshTable.h>

#include <Core/Math/MathUtility.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>
#include <Renderer/MeshDistanceFieldData.h>
#include <Renderer/RenderMeshPolyteData.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace {

constexpr uint32 TriangleIndexCount = 3;
// 정점 stream 시작 byte 정렬이다(정점 원소 4 byte 단위 — 장치 정점 버퍼 offset 규칙, 메시 쿠킹 16).
constexpr uint64 VertexStreamOffsetAlignment = 4;

bool IsNonNegativeVector(const Vec3d& value) noexcept {
    return value.x >= 0.0 && value.y >= 0.0 && value.z >= 0.0;
}

void ClearMeshLists(RenderMesh& mesh) noexcept {
    mesh.streams.Clear();
    mesh.sections.Clear();
    mesh.clusters.Clear();
    mesh.firstClusters.Clear();
    mesh.clusterGroups.Clear();
    mesh.firstClusterGroups.Clear();
    mesh.clothSections.Clear();
    mesh.polyteUvDensities.Clear();
}

// Polyte의 섹션마다의 UV 밀도를 GPU 표의 word로 바꾼다. half에 담지 못하는 큰 값은 가장 큰 half로
// 자른다.
Result<void> PackPolyteUvDensities(Span<const float> densities, Array<uint32>& out) noexcept {
    static_assert(polyte_layout::PolyteSectionDensityChannels == RenderMeshPolyteUvChannels &&
                  polyte_layout::PolyteSectionDensityWords * 2 == RenderMeshPolyteUvChannels);
    constexpr float LargestHalf = 65504.0f;
    if (auto reserved = out.TryReserve(densities.Size() / 2); !reserved) {
        return reserved;
    }

    for (usize index = 0; index + 1 < densities.Size(); index += 2) {
        const auto half = [&](usize at) noexcept {
            return uint32{
                platform::PlatformMath::FloatToHalf(math::Min(densities[at], LargestHalf))};
        };
        (void)out.TryPushBack(half(index) | half(index + 1) << 16u);
    }

    return Result<void>::Success();
}

// desc의 묶음을 복사하고 section 첫 번호와 묶음 무리 상자를 만든다.
Result<void> CopyClusters(const RenderMeshDesc& desc, RenderMesh& mesh) noexcept {
    if (desc.clusters.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize groups = desc.clusters.Size() / RenderMeshClustersPerGroup + desc.sections.Size();
    if (auto copied = mesh.clusters.TryAppend(desc.clusters); !copied) {
        return copied;
    }

    if (auto reserved = mesh.firstClusters.TryReserve(desc.sections.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = mesh.firstClusterGroups.TryReserve(desc.sections.Size()); !reserved) {
        return reserved;
    }

    if (auto reserved = mesh.clusterGroups.TryReserve(groups); !reserved) {
        return reserved;
    }

    uint32 first = 0;
    for (const RenderMeshSection& section : desc.sections) {
        (void)mesh.firstClusters.TryPushBack(first);
        (void)mesh.firstClusterGroups.TryPushBack(static_cast<uint32>(mesh.clusterGroups.Size()));
        const uint32 count = RenderMeshClusterCount(section.indexCount / TriangleIndexCount);
        RenderMeshCluster group;
        for (uint32 index = 0; index < count; ++index) {
            const RenderMeshCluster& cluster = desc.clusters[first + index];
            const bool begins = index % RenderMeshClustersPerGroup == 0;
            group.min = begins ? cluster.min : ComponentMin(group.min, cluster.min);
            group.max = begins ? cluster.max : ComponentMax(group.max, cluster.max);
            if (index + 1 == count || (index + 1) % RenderMeshClustersPerGroup == 0) {
                (void)mesh.clusterGroups.TryPushBack(group);
            }
        }

        first += count;
    }

    return Result<void>::Success();
}

// 천 섹션 목록 계약이다(38.5e절 RS12e).
bool AreClothSectionsValid(const RenderMeshDesc& desc) noexcept {
    if (desc.clothSections.IsEmpty()) {
        return true;
    }

    if (desc.boneCount == 0 || desc.vertexCount == 0) {
        return false;
    }

    for (usize i = 0; i < desc.clothSections.Size(); ++i) {
        const RenderMeshClothSection& cloth = desc.clothSections[i];
        if (cloth.section >= desc.sections.Size() ||
            (i > 0 && cloth.section <= desc.clothSections[i - 1].section) ||
            (cloth.influenceCount != RenderClothInfluencesSingle &&
             cloth.influenceCount != RenderClothInfluencesMultiple) ||
            cloth.vertexCount == 0 ||
            static_cast<uint64>(cloth.firstVertex) + cloth.vertexCount > desc.vertexCount ||
            cloth.requiredSimVertices == 0 || cloth.mappingsBuffer.IsNull() ||
            cloth.mappingsOffset % RenderClothMappingAlignment != 0) {
            return false;
        }

        for (usize j = 0; j < i; ++j) {
            if (desc.clothSections[j].dataIndex == cloth.dataIndex) {
                return false;
            }
        }
    }

    return true;
}

// 삼각형 묶음 계약이다(36.7.2절 VC8b).
bool AreClustersValid(const RenderMeshDesc& desc) noexcept {
    if (desc.clusters.IsEmpty()) {
        return true;
    }

    usize count = 0;
    for (const RenderMeshSection& section : desc.sections) {
        count += RenderMeshClusterCount(section.indexCount / TriangleIndexCount);
    }

    if (desc.boneCount != 0 || desc.clusters.Size() != count) {
        return false;
    }

    for (const RenderMeshCluster& cluster : desc.clusters) {
        if (!cluster.min.IsFinite() || !cluster.max.IsFinite() || cluster.min.x > cluster.max.x ||
            cluster.min.y > cluster.max.y || cluster.min.z > cluster.max.z) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> ValidateRenderMeshDesc(const RenderMeshDesc& desc) noexcept {
    uint32 usedLocations = 0;
    bool hasPosition = false;
    for (const RenderVertexStreamDesc& stream : desc.streams) {
        if (stream.location >= RenderMeshMaxStreams ||
            (usedLocations & (1u << stream.location)) != 0 || stream.buffer.IsNull() ||
            stream.stride == 0 || stream.offset % VertexStreamOffsetAlignment != 0 ||
            !graphics::IsValidVertexFormat(stream.format)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        usedLocations |= 1u << stream.location;
        if (stream.location == RenderMeshPositionLocation) {
            if (stream.format != graphics::VertexFormat::Float3) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            hasPosition = true;
        }
    }

    if (!hasPosition || desc.indices.buffer.IsNull() ||
        !graphics::IsValidIndexFormat(desc.indices.format) ||
        desc.indices.offset % graphics::IndexFormatSize(desc.indices.format) != 0 ||
        desc.sections.IsEmpty() || desc.texCoordCount > RenderMeshMaxTexCoords) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    bool hasTriangles = false;
    for (const RenderMeshSection& section : desc.sections) {
        if (section.indexCount % TriangleIndexCount != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        hasTriangles = hasTriangles || section.indexCount != 0;
    }

    if (!hasTriangles) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // skin 메시(38.5a절 RS12a): 본 1개 이상·영향 4·8, 영향 번호는 uint 형식·가중치는 Unorm 형식이고
    // 영향 8개만 둘째 벌을 갖는다. 정적 메시는 영향 location을 쓰지 않는다.
    const uint32 skinLocations =
        (1u << RenderMeshBoneIndicesLocation) | (1u << RenderMeshBoneWeightsLocation) |
        (1u << RenderMeshBoneIndicesExtraLocation) | (1u << RenderMeshBoneWeightsExtraLocation);
    if (desc.boneCount == 0) {
        if (desc.influencesPerVertex != 0 || (usedLocations & skinLocations) != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    } else {
        const bool high = desc.influencesPerVertex == RenderMeshInfluencesHigh;
        if (desc.influencesPerVertex != RenderMeshInfluencesLow && !high) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint32 expected =
            high ? skinLocations
                 : (1u << RenderMeshBoneIndicesLocation) | (1u << RenderMeshBoneWeightsLocation);
        if ((usedLocations & skinLocations) != expected) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (const RenderVertexStreamDesc& stream : desc.streams) {
            const bool indices = stream.location == RenderMeshBoneIndicesLocation ||
                                 stream.location == RenderMeshBoneIndicesExtraLocation;
            const bool weights = stream.location == RenderMeshBoneWeightsLocation ||
                                 stream.location == RenderMeshBoneWeightsExtraLocation;
            if ((indices && stream.format != graphics::VertexFormat::UByte4 &&
                 stream.format != graphics::VertexFormat::UShort4) ||
                (weights && stream.format != graphics::VertexFormat::UByte4Unorm &&
                 stream.format != graphics::VertexFormat::UShort4Unorm)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // morph(38.5c절 RS12c): skinned 메시만, 수와 두 버퍼가 함께 있고 정점 수가 있어야 한다.
    const bool morphBuffers =
        !desc.morphOffsets.buffer.IsNull() || !desc.morphEntries.buffer.IsNull();
    if (desc.morphTargetCount == 0) {
        if (morphBuffers) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    } else if (desc.boneCount == 0 || desc.vertexCount == 0 || desc.morphOffsets.buffer.IsNull() ||
               desc.morphEntries.buffer.IsNull() ||
               desc.morphOffsets.offset % RenderMorphOffsetBytes != 0 ||
               desc.morphEntries.offset % RenderMorphEntryBytes != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!AreClustersValid(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!AreClothSectionsValid(desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (desc.distanceField != nullptr) {
        if (desc.boneCount != 0) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateRenderMeshDistanceField(*desc.distanceField); !valid) {
            return valid;
        }
    }

    if (desc.cards != nullptr) {
        if (desc.distanceField == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateRenderMeshCards(*desc.cards); !valid) {
            return valid;
        }
    }

    if (desc.polyte != nullptr) {
        // Polyte 정점에는 morph와 천 시뮬레이션이 닿지 않는다(Docs/Design/Polyte 8.1절).
        if (desc.polyte->counts.bones != desc.boneCount || desc.morphTargetCount != 0 ||
            !desc.clothSections.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto valid = ValidateRenderMeshPolyte(*desc.polyte, desc.sections.Size()); !valid) {
            return valid;
        }
    }

    // 미리 구운 모양은 바뀐 정점과 어긋난다(Docs/Design/DynamicMesh 4.4절).
    if (desc.hasDynamicVertices &&
        (desc.boneCount != 0 || !desc.clusters.IsEmpty() || desc.distanceField != nullptr ||
         desc.cards != nullptr || desc.polyte != nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const RenderLocalBounds& bounds = desc.bounds;
    if (!bounds.center.IsFinite() || !bounds.extent.IsFinite() ||
        !IsNonNegativeVector(bounds.extent) || !math::IsFinite(bounds.sphereRadius) ||
        bounds.sphereRadius < 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

RenderMeshTable::RenderMeshTable(Allocator& allocator) noexcept
    : allocator_(&allocator), generations_(allocator), alive_(allocator), users_(allocator),
      meshes_(allocator) {
}

Result<void> RenderMeshTable::Reserve(Span<const RenderMeshAdd> adds) noexcept {
    usize rows = meshes_.Size();
    for (const RenderMeshAdd& add : adds) {
        if (!add.id.IsNull() && add.id.slot.index < RenderIdIndexLimit &&
            add.id.slot.index >= rows) {
            rows = static_cast<usize>(add.id.slot.index) + 1;
        }
    }

    if (auto reserved = generations_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = alive_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    if (auto reserved = users_.TryEnsureCapacity(rows); !reserved) {
        return reserved;
    }

    return meshes_.TryEnsureCapacity(rows);
}

Result<void> RenderMeshTable::Add(RenderMeshId id, const RenderMeshDesc& desc) noexcept {
    if (id.IsNull() || id.slot.index >= RenderIdIndexLimit) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto valid = ValidateRenderMeshDesc(desc); !valid) {
        return valid;
    }

    const uint32 index = id.slot.index;
    if (index < meshes_.Size()) {
        if (alive_[index]) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }

        if (id.slot.generation <= generations_[index]) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }
    }

    // 행을 늘린다(실패하면 늘어난 빈 행만 남는다 — 살아 있는 행은 그대로).
    while (meshes_.Size() <= index) {
        if (auto reserved = generations_.TryEnsureCapacity(generations_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto reserved = alive_.TryEnsureCapacity(alive_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto reserved = users_.TryEnsureCapacity(users_.Size() + 1); !reserved) {
            return reserved;
        }

        if (auto pushed = meshes_.TryPushBack(RenderMesh(*allocator_)); !pushed) {
            return pushed;
        }

        (void)generations_.TryPushBack(0u);
        (void)alive_.TryPushBack(false);
        (void)users_.TryPushBack(0u);
    }

    RenderMesh& mesh = meshes_[index];
    ClearMeshLists(mesh);
    if (auto copied = mesh.streams.TryAppend(desc.streams); !copied) {
        ClearMeshLists(mesh);
        return copied;
    }

    if (auto copied = mesh.sections.TryAppend(desc.sections); !copied) {
        ClearMeshLists(mesh);
        return copied;
    }

    if (auto copied = CopyClusters(desc, mesh); !copied) {
        ClearMeshLists(mesh);
        return copied;
    }

    if (auto copied = mesh.clothSections.TryAppend(desc.clothSections); !copied) {
        ClearMeshLists(mesh);
        return copied;
    }

    if (desc.polyte != nullptr) {
        if (auto packed = PackPolyteUvDensities(desc.polyte->uvDensities, mesh.polyteUvDensities);
            !packed) {
            ClearMeshLists(mesh);
            return packed;
        }
    }

    mesh.indices = desc.indices;
    mesh.bounds = desc.bounds;
    mesh.texCoordCount = desc.texCoordCount;
    mesh.vertexCount = desc.vertexCount;
    mesh.boneCount = desc.boneCount;
    mesh.influencesPerVertex = desc.influencesPerVertex;
    mesh.morphTargetCount = desc.morphTargetCount;
    mesh.morphOffsets = desc.morphOffsets;
    mesh.morphEntries = desc.morphEntries;
    mesh.polyteRow = NoPolyteMesh;
    mesh.polyteAttachments = 0;
    mesh.hasDynamicVertices = desc.hasDynamicVertices;
    generations_[index] = id.slot.generation;
    alive_[index] = true;
    users_[index] = 0;
    ++liveCount_;
    return Result<void>::Success();
}

Result<void> RenderMeshTable::Remove(RenderMeshId id) noexcept {
    if (!IsLive(id)) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 index = id.slot.index;
    if (users_[index] != 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    alive_[index] = false;
    ClearMeshLists(meshes_[index]);
    --liveCount_;
    return Result<void>::Success();
}

const RenderMesh* RenderMeshTable::Find(RenderMeshId id) const noexcept {
    return IsLive(id) ? &meshes_[id.slot.index] : nullptr;
}

void RenderMeshTable::SetPolyteRow(RenderMeshId id, uint32 row, uint32 attachments) noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderMeshTable::SetPolyteRow called with a mesh id that is not live");
    }

    meshes_[id.slot.index].polyteRow = row;
    meshes_[id.slot.index].polyteAttachments = attachments;
}

void RenderMeshTable::AddUser(RenderMeshId id) noexcept {
    if (!IsLive(id)) {
        platform::Fatal("RenderMeshTable::AddUser called with a mesh id that is not live");
    }

    ++users_[id.slot.index];
}

void RenderMeshTable::RemoveUser(RenderMeshId id) noexcept {
    if (!IsLive(id) || users_[id.slot.index] == 0) {
        platform::Fatal("RenderMeshTable::RemoveUser called with a mesh id that has no users");
    }

    --users_[id.slot.index];
}

uint32 RenderMeshTable::UserCount(RenderMeshId id) const noexcept {
    return IsLive(id) ? users_[id.slot.index] : 0;
}

bool RenderMeshTable::IsLive(RenderMeshId id) const noexcept {
    return !id.IsNull() && id.slot.index < meshes_.Size() && alive_[id.slot.index] &&
           generations_[id.slot.index] == id.slot.generation;
}

} // namespace rocks::render
