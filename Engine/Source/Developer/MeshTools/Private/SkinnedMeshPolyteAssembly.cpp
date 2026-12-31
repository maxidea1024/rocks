#include "SkinnedMeshPolyteAssembly.h"

#include <Core/Math/MathUtility.h>

#include "MeshPolyteEncode.h"
#include "MeshPolyteMesh.h"
#include "MeshPolyteSettings.h"
#include "MeshPolyteSource.h"
#include "MeshVertexMove.h"
#include "SkinInfluenceRebuild.h"
#include "SkinnedMeshCopy.h"

namespace rocks::mesh_cook {

namespace {

namespace skinned_mesh_polyte_assembly {

static_assert(PolyteMaxInfluences == MeshCookedInfluencesHigh);

// 붙임의 가중치를 메시의 정밀도로 바꾼다. 0이 된 영향은 뺀다.
void QuantizeAttachment(PolyteAttachment& attachment) noexcept {
    BoneInfluence influences[PolyteMaxInfluences] = {};
    for (uint32 at = 0; at < attachment.influenceCount; ++at) {
        influences[at] = BoneInfluence{attachment.bones[at], attachment.weights[at]};
    }

    QuantizeSkinWeights8(Span<BoneInfluence>(influences, attachment.influenceCount));
    uint32 count = 0;
    for (uint32 at = 0; at < PolyteMaxInfluences; ++at) {
        const bool used = at < attachment.influenceCount && influences[at].weight != 0;
        attachment.bones[at] = used ? influences[at].boneIndex : uint16{0};
        attachment.weights[at] = used ? influences[at].weight : uint16{0};
        count += used ? 1 : 0;
    }

    attachment.influenceCount = count;
}

// 바탕과 붙임이 쓰는 본을 합쳐 boneMap을 다시 만든다. places는 메시 본 번호마다의 새 자리다.
Result<void> MergeBones(Span<const PolyteAttachment> attachments, SkinnedMeshBuildResult& mesh,
                        Array<uint16>& places) noexcept {
    uint32 count = 0;
    for (const uint16 bone : mesh.boneMap) {
        count = math::Max(count, uint32{bone} + 1);
    }

    for (const PolyteAttachment& attachment : attachments) {
        for (uint32 at = 0; at < attachment.influenceCount; ++at) {
            count = math::Max(count, uint32{attachment.bones[at]} + 1);
        }
    }

    // 먼저 쓰는 본에 1을 적는다.
    if (auto sized = places.TryResize(count); !sized) {
        return sized;
    }

    for (const uint16 bone : mesh.boneMap) {
        places[bone] = 1;
    }

    for (const PolyteAttachment& attachment : attachments) {
        for (uint32 at = 0; at < attachment.influenceCount; ++at) {
            places[attachment.bones[at]] = 1;
        }
    }

    mesh.boneMap.Clear();
    for (uint32 bone = 0; bone < count; ++bone) {
        if (places[bone] == 0) {
            continue;
        }

        places[bone] = static_cast<uint16>(mesh.boneMap.Size());
        if (auto pushed = mesh.boneMap.TryPushBack(static_cast<uint16>(bone)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 영향의 본을 새 자리로 바꾸고 정점마다의 칸을 from에서 to로 넓힌다.
Result<void> RemapInfluences(Span<const uint16> oldMap, Span<const uint16> places, uint32 from,
                             uint32 to, Array<BoneInfluence>& influences) noexcept {
    Array<BoneInfluence> mapped(influences.GetAllocator());
    const usize vertices = influences.Size() / from;
    if (auto sized = mapped.TryResize(vertices * to); !sized) {
        return sized;
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        for (uint32 at = 0; at < from; ++at) {
            const BoneInfluence& influence = influences[vertex * from + at];
            if (influence.weight != 0) {
                mapped[vertex * to + at] =
                    BoneInfluence{places[oldMap[influence.boneIndex]], influence.weight};
            }
        }
    }

    influences = Move(mapped);
    return Result<void>::Success();
}

// UV를 channels개 채널로 넓히고 part의 것을 뒤에 붙인다. 없는 채널은 0이다.
Result<void> AppendTexCoords(const StaticMeshBuildResult& part,
                             StaticMeshBuildResult& mesh) noexcept {
    const uint32 channels = math::Max(mesh.texCoordChannels, part.texCoordChannels);
    const usize baseVertices = mesh.positions.Size();
    const usize partVertices = part.positions.Size();
    Array<Vec2> merged(mesh.texCoords.GetAllocator());
    if (auto sized = merged.TryResize((baseVertices + partVertices) * channels); !sized) {
        return sized;
    }

    const auto copy = [&](const StaticMeshBuildResult& from, usize vertices, usize first) noexcept {
        for (uint32 channel = 0; channel < from.texCoordChannels; ++channel) {
            for (usize vertex = 0; vertex < vertices; ++vertex) {
                merged[(baseVertices + partVertices) * channel + first + vertex] =
                    from.texCoords[vertices * channel + vertex];
            }
        }
    };
    copy(mesh, baseVertices, 0);
    copy(part, partVertices, baseVertices);
    mesh.texCoords = Move(merged);
    mesh.texCoordChannels = channels;
    return Result<void>::Success();
}

// 둘 가운데 하나라도 정점 색이 있으면 없는 쪽을 흰색으로 채운다.
Result<void> AppendColors(const StaticMeshBuildResult& part, StaticMeshBuildResult& mesh) noexcept {
    if (mesh.colors.IsEmpty() && part.colors.IsEmpty()) {
        return Result<void>::Success();
    }

    const usize baseVertices = mesh.positions.Size();
    const usize total = baseVertices + part.positions.Size();
    if (auto reserved = mesh.colors.TryReserve(total); !reserved) {
        return reserved;
    }

    while (mesh.colors.Size() < baseVertices) {
        (void)mesh.colors.TryPushBack(Vec4(1.0f, 1.0f, 1.0f, 1.0f));
    }

    for (usize vertex = 0; vertex < part.positions.Size(); ++vertex) {
        (void)mesh.colors.TryPushBack(part.colors.IsEmpty() ? Vec4(1.0f, 1.0f, 1.0f, 1.0f)
                                                            : part.colors[vertex]);
    }

    return Result<void>::Success();
}

// part의 정점과 삼각형을 mesh 뒤에 붙인다. part의 섹션은 앞 mesh.sections.Size()개가 비어 있고 그
// 뒤가 새 섹션이다.
Result<void> AppendGeometry(const StaticMeshBuildResult& part,
                            StaticMeshBuildResult& mesh) noexcept {
    const auto firstVertex = static_cast<uint32>(mesh.positions.Size());
    const auto firstIndex = static_cast<uint32>(mesh.indices.Size());
    if (auto added = AppendTexCoords(part, mesh); !added) {
        return added;
    }

    if (auto added = AppendColors(part, mesh); !added) {
        return added;
    }

    if (!mesh.positions.TryAppend(part.positions.View()) ||
        !mesh.normals.TryAppend(part.normals.View()) ||
        !mesh.tangents.TryAppend(part.tangents.View()) ||
        !mesh.binormalSigns.TryAppend(part.binormalSigns.View()) ||
        !mesh.indices.TryReserve(mesh.indices.Size() + part.indices.Size()) ||
        !mesh.sections.TryReserve(part.sections.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 index : part.indices) {
        (void)mesh.indices.TryPushBack(firstVertex + index);
    }

    for (usize number = mesh.sections.Size(); number < part.sections.Size(); ++number) {
        MeshBuildSection section = part.sections[number];
        if (section.triangleCount != 0) {
            section.firstIndex += firstIndex;
            section.minVertex += firstVertex;
            section.maxVertex += firstVertex;
        }

        (void)mesh.sections.TryPushBack(section);
    }

    return Result<void>::Success();
}

// built의 정점마다의 영향을 sources의 차례로 뒤에 붙인다.
Result<void> AppendInfluences(const PolyteFallbackMesh& built, Span<const uint32> sources,
                              uint32 influencesPerVertex,
                              Array<BoneInfluence>& influences) noexcept {
    if (auto reserved =
            influences.TryReserve(influences.Size() + sources.Size() * influencesPerVertex);
        !reserved) {
        return reserved;
    }

    const PolyteVertexFormat& format = built.format;
    for (const uint32 source : sources) {
        const float* const values = &built.attributes[usize{source} * format.Stride()];
        for (uint32 at = 0; at < influencesPerVertex; ++at) {
            BoneInfluence influence{};
            if (at < format.influences) {
                const float* const pair = values + format.InfluenceAt(at);
                influence.weight = static_cast<uint16>(pair[1]);
                influence.boneIndex =
                    influence.weight != 0 ? static_cast<uint16>(pair[0]) : uint16{0};
            }

            (void)influences.TryPushBack(influence);
        }
    }

    return Result<void>::Success();
}

// tangent를 다시 구하며 나눈 정점은 맨 뒤에 있다. 스킨 메시는 섹션마다 정점이 이어져야
// 하므로(Docs/Design/MeshAnimationAssets 6.5절 18) index가 쓰는 차례로 다시 놓는다. 섹션은 정점을
// 나눠 쓰지 않는다.
Result<void> OrderBySection(StaticMeshBuildResult& part, Array<uint32>& sources,
                            Allocator& scratch) noexcept {
    Array<uint32> newIndex(scratch);
    if (auto sized = newIndex.TryResize(part.positions.Size()); !sized) {
        return sized;
    }

    auto used = BuildVertexFetchOrder(part.indices.View(), newIndex.View());
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    if (auto moved = mesh_vertex_move::MoveMesh(part, newIndex.View(), used.Value()); !moved) {
        return moved;
    }

    return mesh_vertex_move::MoveValues(sources, newIndex.View(), used.Value(), 1);
}

// 바탕의 사본 뒤에 부품만의 메시 built를 붙인다. sections는 바탕과 부품의 섹션이다.
Result<void> AttachParts(const SkinnedMeshBuildResult& base, const PolyteFallbackMesh& built,
                         Span<const MeshBuildSection> sections, const MeshBuildBounds& bounds,
                         Allocator& scratch, SkinnedMeshBuildResult& out) noexcept {
    if (auto copied = skin_copy::CopySkinnedMeshBuild(base, out); !copied) {
        return copied;
    }

    StaticMeshBuildResult part(scratch);
    Array<uint32> sources(scratch);
    if (auto taken = TakePolyteMesh(built, sections, scratch, part, &sources); !taken) {
        return taken;
    }

    if (part.positions.Size() != built.positions.Size()) {
        if (auto ordered = OrderBySection(part, sources, scratch); !ordered) {
            return ordered;
        }
    }

    if (auto added = AppendGeometry(part, out.mesh); !added) {
        return added;
    }

    if (auto added =
            AppendInfluences(built, sources.View(), out.influencesPerVertex, out.influences);
        !added) {
        return added;
    }

    for (SkinWeightProfileBuild& profile : out.profiles) {
        if (auto added = AppendInfluences(built, sources.View(), out.influencesPerVertex,
                                          profile.influences);
            !added) {
            return added;
        }
    }

    out.mesh.maxDeviation = math::Max(out.mesh.maxDeviation, built.error);
    out.mesh.bounds = bounds;
    return Result<void>::Success();
}

// 부품을 새 섹션으로 옮긴다.
Result<void> FillSources(const SkinnedAssembly& assembly, Span<const MeshAssemblyPartShape> parts,
                         Allocator& scratch, MeshAssemblySources& out) noexcept {
    if (!HasPolyteSections(assembly.base.mesh) ||
        !HasMeshAssemblyParts(parts, assembly.attachments.View())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Array<MeshBuildSection>& sections = assembly.base.mesh.sections;
    return FillMeshAssemblySources(sections.View(), parts, static_cast<uint32>(sections.Size()),
                                   scratch, out);
}

} // namespace skinned_mesh_polyte_assembly

} // namespace

Result<void> BindSkinnedAssembly(const SkinnedMeshBuildResult& mesh,
                                 Span<const PolyteAttachment> attachments, Allocator& scratch,
                                 SkinnedAssembly& out) noexcept {
    using namespace skinned_mesh_polyte_assembly;
    if (!skin_influences::ValidSkin(mesh)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 widest = mesh.influencesPerVertex;
    if (auto appended = out.attachments.TryAppend(attachments); !appended) {
        return appended;
    }

    for (PolyteAttachment& attachment : out.attachments) {
        if (attachment.influenceCount == 0 || attachment.influenceCount > PolyteMaxInfluences) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (mesh.weightTotal == SkinWeightTotal8) {
            QuantizeAttachment(attachment);
        }

        widest = attachment.influenceCount > widest ? MeshCookedInfluencesHigh : widest;
    }

    if (auto copied = skin_copy::CopySkinnedMeshBuild(mesh, out.base); !copied) {
        return copied;
    }

    Array<uint16> places(scratch);
    if (auto merged = MergeBones(out.attachments.View(), out.base, places); !merged) {
        return merged;
    }

    if (auto mapped = RemapInfluences(mesh.boneMap.View(), places.View(), mesh.influencesPerVertex,
                                      widest, out.base.influences);
        !mapped) {
        return mapped;
    }

    for (SkinWeightProfileBuild& profile : out.base.profiles) {
        if (auto mapped = RemapInfluences(mesh.boneMap.View(), places.View(),
                                          mesh.influencesPerVertex, widest, profile.influences);
            !mapped) {
            return mapped;
        }
    }

    out.base.influencesPerVertex = widest;
    for (PolyteAttachment& attachment : out.attachments) {
        for (uint32 at = 0; at < attachment.influenceCount; ++at) {
            attachment.bones[at] = places[attachment.bones[at]];
        }
    }

    return Result<void>::Success();
}

Result<void> BuildSkinnedAssemblyLods(const SkinnedAssembly& assembly,
                                      Span<const MeshAssemblyPartShape> parts,
                                      const VirtualGeometrySettings& settings, uint32 maxTriangles,
                                      WorkerScheduler* scheduler, Allocator& scratch,
                                      SkinnedAssemblyLods& out) noexcept {
    using namespace skinned_mesh_polyte_assembly;
    MeshAssemblySources sources(scratch);
    if (auto filled = FillSources(assembly, parts, scratch, sources); !filled) {
        return filled;
    }

    // 바탕 없이 부품만의 계층이다. 바탕의 정점은 그대로 써야 morph와 천이 맞는다.
    const SkinnedMeshBuildResult& base = assembly.base;
    const VirtualGeometrySettings triangles = WithoutVoxels(settings);
    MeshAssemblyDagInput input;
    input.vertices.influencesPerVertex = base.influencesPerVertex;
    input.vertices.boneCount = static_cast<uint32>(base.boneMap.Size());
    input.sources = &sources;
    input.attachments = assembly.attachments.View();
    PolyteDag dag(scratch);
    PolyteCookIssue issue = PolyteCookIssue::None;
    if (auto built = BuildMeshAssemblyDag(input, triangles, scheduler, scratch, dag, issue);
        !built) {
        return built;
    }

    if (issue == PolyteCookIssue::TooManyMaterials) {
        out.issue = issue;
        return Result<void>::Success();
    }

    // 부품이 모두 비었으면 빈 메시를 붙인다.
    const MeshBuildBounds bounds =
        MeasureMeshAssemblyBounds(base.mesh.positions.View(), parts, assembly.attachments.View());
    PolyteFallbackMesh fallback(scratch);
    PolyteFallbackMesh expanded(scratch);
    if (issue == PolyteCookIssue::None) {
        if (auto built = BuildMeshAssemblyFallback(dag, triangles, maxTriangles, scratch, fallback,
                                                   out.limitedTriangles);
            !built) {
            return built;
        }

        if (auto built = ExpandMeshAssembly(dag, maxTriangles, scratch, expanded); !built) {
            return built;
        }

        out.lostParts = fallback.indices.IsEmpty() && !expanded.indices.IsEmpty();
    }

    if (auto attached =
            AttachParts(base, fallback, sources.sections.View(), bounds, scratch, out.lod0);
        !attached) {
        return attached;
    }

    return AttachParts(base, expanded, sources.sections.View(), bounds, scratch, out.expanded);
}

Result<void> BuildSkinnedAssemblyPolyte(const SkinnedAssembly& assembly,
                                        Span<const MeshAssemblyPartShape> parts,
                                        const StaticMeshBuildResult& expanded,
                                        const VirtualGeometrySettings& settings,
                                        WorkerScheduler* scheduler, Allocator& scratch,
                                        MeshPolyteBuild& out) noexcept {
    using namespace skinned_mesh_polyte_assembly;
    if (!AreMeshVoxelSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    MeshAssemblySources sources(scratch);
    if (auto filled = FillSources(assembly, parts, scratch, sources); !filled) {
        return filled;
    }

    const SkinnedMeshBuildResult& base = assembly.base;
    PolyteSourceArrays arrays(scratch);
    if (auto filled = FillPolyteSource(base.mesh, {}, arrays); !filled) {
        return filled;
    }

    PolyteSkinArrays skin(scratch);
    if (auto filled = FillPolyteSkin(base, skin); !filled) {
        return filled;
    }

    MeshAssemblyDagInput input;
    input.vertices = PolyteVerticesOf(base.mesh, arrays);
    SetPolyteSkin(skin, input.vertices);
    input.indices = base.mesh.indices.View();
    input.triangleSections = arrays.sections.View();
    input.sources = &sources;
    input.attachments = assembly.attachments.View();
    PolyteDag dag(scratch);
    if (auto built = BuildMeshAssemblyDag(input, settings, scheduler, scratch, dag, out.issue);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    if (auto warned = TakeMeshAssemblyWarnings(parts, assembly.attachments.View(), dag, out);
        !warned) {
        return warned;
    }

    if (auto encoded = EncodeMeshPolyte(dag, settings, scheduler, scratch, out);
        !encoded || out.issue != PolyteCookIssue::None) {
        return encoded;
    }

    return MeasurePolyteUvDensities(expanded, out.uvDensities);
}

} // namespace rocks::mesh_cook
