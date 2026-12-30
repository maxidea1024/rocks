#include "MeshPolyteBuild.h"

#include <Base/NumericLimits.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <PolyteBuild/PolyteCut.h>
#include <PolyteBuild/PolyteDisplace.h>
#include <PolyteBuild/PolyteFallback.h>

#include "MeshBuildInternal.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_polyte_build {

constexpr uint32 NoVertex = MeshNoIndex;
constexpr float ColorByteMax = 255.0f;
// 광선은 16개씩 묶어 쏜다.
constexpr uint32 VoxelRayPacket = 16;
constexpr uint32 VoxelMaxRays = 1024;

// 계층의 입력으로 옮긴 배열이다.
struct SourceArrays {
    explicit SourceArrays(Allocator& allocator) noexcept : colors(allocator), sections(allocator) {
    }

    Array<Vec4> colors;
    Array<uint16> sections;
};

// 정점 색은 메시 정점과 같이 sRGB로 부호화한 8 bit 값을 0–1로 두고, 섹션 번호는 삼각형마다 둔다.
Result<void> FillSourceArrays(const StaticMeshBuildResult& mesh, SourceArrays& out) noexcept {
    if (!out.colors.TryReserve(mesh.colors.Size()) ||
        !out.sections.TryResize(mesh.indices.Size() / 3)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const Vec4& color : mesh.colors) {
        const Color encoded = LinearColor(color.x, color.y, color.z, color.w).ToSRGB();
        (void)out.colors.TryPushBack(Vec4(static_cast<float>(encoded.r) / ColorByteMax,
                                          static_cast<float>(encoded.g) / ColorByteMax,
                                          static_cast<float>(encoded.b) / ColorByteMax,
                                          static_cast<float>(encoded.a) / ColorByteMax));
    }

    for (usize number = 0; number < mesh.sections.Size(); ++number) {
        const MeshBuildSection& section = mesh.sections[number];
        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            out.sections[section.firstIndex / 3 + triangle] = static_cast<uint16>(number);
        }
    }

    return Result<void>::Success();
}

// mesh와 source의 배열을 가리키는 입력이다. 본의 영향은 비운다.
PolyteSourceVertices SourceVertices(const StaticMeshBuildResult& mesh,
                                    const SourceArrays& source) noexcept {
    PolyteSourceVertices vertices;
    vertices.positions = mesh.positions.View();
    vertices.normals = mesh.normals.View();
    vertices.tangents = mesh.tangents.View();
    vertices.binormalSigns = mesh.binormalSigns.View();
    vertices.texCoordChannels = mesh.texCoordChannels;
    vertices.texCoords = mesh.texCoords.View();
    vertices.colors = source.colors.View();
    return vertices;
}

bool ValidSections(const StaticMeshBuildResult& mesh) noexcept {
    if (mesh.sections.Size() > PolyteMaxSections || mesh.indices.Size() % 3 != 0) {
        return false;
    }

    for (const MeshBuildSection& section : mesh.sections) {
        if (section.firstIndex % 3 != 0 ||
            uint64{section.firstIndex} + uint64{section.triangleCount} * 3 > mesh.indices.Size()) {
            return false;
        }
    }

    return true;
}

// 대체 메시는 삼각형뿐이므로 Voxelize에서도 넓이를 지킨다(10.5절).
bool FallbackKeepsArea(const VirtualGeometrySettings& settings) noexcept {
    return settings.shapePreservation != VirtualGeometryShapePreservation::None;
}

// 삼각형 수의 percent(0–1)만큼이다. 붙임을 센 수는 32 bit를 넘을 수 있다.
uint32 ShareOf(uint64 triangles, float percent) noexcept {
    const double share =
        static_cast<double>(triangles) * static_cast<double>(math::Clamp(percent, 0.0f, 1.0f));
    return static_cast<uint32>(math::Min(share, static_cast<double>(NumericLimits<uint32>::Max())));
}

bool TrimsHierarchy(const VirtualGeometrySettings& settings) noexcept {
    return settings.keepPercentTriangles < 1.0f || settings.trimRelativeError > 0.0f;
}

// 설정이 원본에서 버릴 만큼을 버린다(UE bTrimmed).
Result<void> TrimToSettings(const VirtualGeometrySettings& settings, PolyteDag& dag) noexcept {
    if (!TrimsHierarchy(settings)) {
        return Result<void>::Success();
    }

    PolyteCutTarget target;
    target.triangles = ShareOf(dag.leafTriangles, settings.keepPercentTriangles);
    target.error = math::Max(settings.trimRelativeError, 0.0f) * PolyteRelativeErrorUnit(dag);
    return TrimPolyteDag(dag, target);
}

// 대체 메시의 목표다. 줄이지 않으면 거짓이다(UE bFallbackIsReduced). 계층을 잘랐으면 대체 메시도
// 자른 계층에서 얻는다. 원본을 쓰면 Polyte보다 자세한 메시가 LOD 0에 남는다.
bool ChooseFallback(const VirtualGeometrySettings& settings, const PolyteDag& dag,
                    PolyteFallbackSettings& out) noexcept {
    float percent = 1.0f;
    float relativeError = 0.0f;
    switch (settings.fallbackTarget) {
    case VirtualGeometryFallbackTarget::Auto:
        relativeError = 1.0f;
        break;
    case VirtualGeometryFallbackTarget::PercentTriangles:
        percent = settings.fallbackPercentTriangles;
        break;
    case VirtualGeometryFallbackTarget::RelativeError:
        relativeError = math::Max(settings.fallbackRelativeError, 0.0f);
        break;
    }

    out.targetTriangles = ShareOf(dag.leafTriangles, percent);
    out.targetError = relativeError * PolyteRelativeErrorUnit(dag);
    out.lerpUvs = settings.lerpUvs;
    out.preserveArea = FallbackKeepsArea(settings);
    return percent < 1.0f || relativeError > 0.0f || TrimsHierarchy(settings);
}

// 정점과 삼각형을 빌드 결과로 옮긴다. 섹션 정보는 원본에서 가져온다. 형식에 tangent가 없으면
// tangent는 비어 있다.
Result<void> CopyVertices(const PolyteFallbackMesh& fallback, const StaticMeshBuildResult& mesh,
                          StaticMeshBuildResult& out) noexcept {
    const PolyteVertexFormat& format = fallback.format;
    const usize stride = format.Stride();
    const usize vertices = fallback.positions.Size();
    out.texCoordChannels = format.texCoordChannels;
    if (!out.positions.TryAppend(fallback.positions.View()) || !out.normals.TryReserve(vertices) ||
        !out.tangents.TryReserve(vertices) || !out.binormalSigns.TryReserve(vertices) ||
        !out.texCoords.TryReserve(vertices * format.texCoordChannels) ||
        !out.colors.TryReserve(format.colors ? vertices : 0) ||
        !out.indices.TryAppend(fallback.indices.View()) ||
        !out.sections.TryReserve(mesh.sections.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize vertex = 0; vertex < vertices; ++vertex) {
        const float* const values = &fallback.attributes[vertex * stride];
        (void)out.normals.TryPushBack(Vec3(values[0], values[1], values[2]));
        if (format.tangents) {
            const float* const tangent = values + PolyteVertexFormat::TangentAt;
            (void)out.tangents.TryPushBack(Vec3(tangent[0], tangent[1], tangent[2]));
            (void)out.binormalSigns.TryPushBack(tangent[3]);
        }

        if (format.colors) {
            const float* const color = values + format.ColorAt();
            const auto byte = [&](uint32 at) noexcept {
                return static_cast<uint8>(math::Round(color[at] * ColorByteMax));
            };
            const LinearColor linear =
                LinearColor::FromSRGB(Color(byte(0), byte(1), byte(2), byte(3)));
            (void)out.colors.TryPushBack(Vec4(linear.r, linear.g, linear.b, linear.a));
        }
    }

    for (uint32 channel = 0; channel < format.texCoordChannels; ++channel) {
        for (usize vertex = 0; vertex < vertices; ++vertex) {
            const float* const uv = &fallback.attributes[vertex * stride + format.UvAt(channel)];
            (void)out.texCoords.TryPushBack(Vec2(uv[0], uv[1]));
        }
    }

    usize next = 0;
    for (uint32 number = 0; number < mesh.sections.Size(); ++number) {
        MeshBuildSection section;
        section.materialIndex = mesh.sections[number].materialIndex;
        section.castShadow = mesh.sections[number].castShadow;
        if (next < fallback.sections.Size() && fallback.sections[next].section == number) {
            section.firstIndex = fallback.sections[next].firstIndex;
            section.triangleCount = fallback.sections[next].triangleCount;
            ++next;
        }

        (void)out.sections.TryPushBack(section);
    }

    return Result<void>::Success();
}

// vertex의 사본을 끝에 더한다. UV는 채널마다 이어져 있으므로 uvs에 정점마다 모아 둔다.
Result<void> AppendCopy(uint32 vertex, StaticMeshBuildResult& mesh,
                        Array<uint32>& sources) noexcept {
    const Vec3 position = mesh.positions[vertex];
    const Vec3 normal = mesh.normals[vertex];
    if (!mesh.positions.TryPushBack(position) || !mesh.normals.TryPushBack(normal) ||
        !sources.TryPushBack(sources[vertex])) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!mesh.colors.IsEmpty()) {
        const Vec4 color = mesh.colors[vertex];
        if (auto added = mesh.colors.TryPushBack(color); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 줄인 메시의 tangent를 다시 구한다. 꼭짓점마다 다르면 정점을 나눈다(UE는 나누지 않아 UV가 거울처럼
// 뒤집히는 경계의 tangent가 한쪽 것이 된다).
Result<void> RebuildTangents(StaticMeshBuildResult& mesh, Allocator& scratch) noexcept {
    Array<Vec3> cornerTangents(scratch);
    Array<float> cornerSigns(scratch);
    if (!cornerTangents.TryResize(mesh.indices.Size()) ||
        !cornerSigns.TryResize(mesh.indices.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto made = mesh_build::ComputeIndexedTangents(mesh, scratch, cornerTangents.View(),
                                                       cornerSigns.View());
        !made) {
        return made;
    }

    const uint32 vertices = mesh.VertexCount();
    mesh.tangents.Clear();
    mesh.binormalSigns.Clear();
    // 정점마다 갈라져 나온 다음 정점과 처음 정점이다.
    Array<uint32> nextCopy(scratch);
    Array<uint32> sources(scratch);
    Array<uint8> assigned(scratch);
    if (!mesh.tangents.TryResize(vertices) || !mesh.binormalSigns.TryResize(vertices) ||
        !nextCopy.TryResize(vertices) || !sources.TryResize(vertices) ||
        !assigned.TryResize(vertices)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 vertex = 0; vertex < vertices; ++vertex) {
        nextCopy[vertex] = NoVertex;
        sources[vertex] = vertex;
    }

    for (usize corner = 0; corner < mesh.indices.Size(); ++corner) {
        const Vec3& tangent = cornerTangents[corner];
        const float sign = cornerSigns[corner];
        uint32 vertex = mesh.indices[corner];
        if (assigned[vertex] == 0) {
            assigned[vertex] = 1;
            mesh.tangents[vertex] = tangent;
            mesh.binormalSigns[vertex] = sign;
            continue;
        }

        const auto same = [&](uint32 other) noexcept {
            return mesh.binormalSigns[other] == sign &&
                   mesh_build::PointsEqual(mesh.tangents[other], tangent, MeshNormalsSameThreshold);
        };
        while (!same(vertex) && nextCopy[vertex] != NoVertex) {
            vertex = nextCopy[vertex];
        }

        if (!same(vertex)) {
            const uint32 copy = mesh.VertexCount();
            if (auto added = AppendCopy(vertex, mesh, sources); !added) {
                return added;
            }

            nextCopy[vertex] = copy;
            if (!mesh.tangents.TryPushBack(tangent) || !mesh.binormalSigns.TryPushBack(sign) ||
                !nextCopy.TryPushBack(NoVertex)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            vertex = copy;
        }

        mesh.indices[corner] = vertex;
    }

    if (mesh.VertexCount() == vertices) {
        return Result<void>::Success();
    }

    // UV는 채널마다 정점 수만큼 이어져 있으므로 새 정점 수에 맞춰 다시 놓는다.
    Array<Vec2> texCoords(mesh.texCoords.GetAllocator());
    if (auto reserved = texCoords.TryReserve(sources.Size() * mesh.texCoordChannels); !reserved) {
        return reserved;
    }

    for (uint32 channel = 0; channel < mesh.texCoordChannels; ++channel) {
        for (const uint32 source : sources) {
            (void)texCoords.TryPushBack(
                mesh.texCoords[static_cast<usize>(channel) * vertices + source]);
        }
    }

    mesh.texCoords = Move(texCoords);
    return Result<void>::Success();
}

void FinishSections(StaticMeshBuildResult& mesh) noexcept {
    for (MeshBuildSection& section : mesh.sections) {
        if (section.triangleCount == 0) {
            continue;
        }

        section.minVertex = NoVertex;
        section.maxVertex = 0;
        for (uint32 at = 0; at < section.triangleCount * 3; ++at) {
            const uint32 vertex = mesh.indices[section.firstIndex + at];
            section.minVertex = math::Min(section.minVertex, vertex);
            section.maxVertex = math::Max(section.maxVertex, vertex);
        }
    }

    mesh.bounds = mesh_build::ComputeBounds(mesh.positions.View(), Vec3d(0.0, 0.0, 0.0),
                                            Vec3d(0.0, 0.0, 0.0));
}

// built를 메시 빌드 결과로 옮겨 마무리한다. 섹션의 수와 차례는 원본과 같다.
Result<void> TakeMesh(const PolyteFallbackMesh& built, const StaticMeshBuildResult& mesh,
                      Allocator& scratch, StaticMeshBuildResult& out) noexcept {
    if (auto copied = CopyVertices(built, mesh, out); !copied) {
        return copied;
    }

    if (!built.format.tangents) {
        if (auto made = RebuildTangents(out, scratch); !made) {
            return made;
        }
    }

    FinishSections(out);
    return Result<void>::Success();
}

// 섹션마다의 높이 그림을 모으고 하나라도 있는지 알린다.
Result<bool> ChooseSectionMaps(const StaticMeshBuildResult& mesh,
                               Span<const PolyteHeightMap* const> slots,
                               Array<const PolyteHeightMap*>& out) noexcept {
    if (auto reserved = out.TryReserve(mesh.sections.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    bool any = false;
    for (const MeshBuildSection& section : mesh.sections) {
        const usize slot = static_cast<usize>(section.materialIndex);
        const PolyteHeightMap* const map = slot < slots.Size() ? slots[slot] : nullptr;
        any = any || (map != nullptr && section.triangleCount != 0);
        (void)out.TryPushBack(map);
    }

    return Result<bool>::Success(any);
}

// 나누고 민 메시를 displaced에 쓴다(9.8.3절). 밀 섹션이 없으면 out.displaced가 거짓이다.
Result<void> DisplaceMesh(const StaticMeshBuildResult& mesh,
                          const VirtualGeometrySettings& settings,
                          Span<const PolyteHeightMap* const> slots, WorkerScheduler* scheduler,
                          Allocator& temporary, StaticMeshBuildResult& displaced,
                          MeshPolyteBuild& out) noexcept {
    if (slots.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!ValidSections(mesh) || settings.displacementUvChannel < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<const PolyteHeightMap*> maps(temporary);
    auto chosen = ChooseSectionMaps(mesh, slots, maps);
    if (!chosen) {
        return Result<void>::Failure(chosen.Error());
    }

    if (!chosen.Value()) {
        return Result<void>::Success();
    }

    SourceArrays source(temporary);
    if (auto filled = FillSourceArrays(mesh, source); !filled) {
        return filled;
    }

    PolyteDisplaceInput input;
    input.vertices = SourceVertices(mesh, source);
    input.indices = mesh.indices.View();
    input.triangleSections = source.sections.View();
    input.maps = maps.View();
    input.texCoordChannel = static_cast<uint32>(settings.displacementUvChannel);
    input.relativeError = settings.trimRelativeError;
    input.scheduler = scheduler;
    input.scratch = &temporary;
    PolyteFallbackMesh moved(temporary);
    PolyteDisplaceStats stats;
    if (auto done = DisplacePolyteMesh(input, moved, &stats); !done) {
        return done;
    }

    if (auto taken = TakeMesh(moved, mesh, temporary, displaced); !taken) {
        return taken;
    }

    displaced.maxDeviation = mesh.maxDeviation;
    out.displaced = true;
    out.displacedBounds = displaced.bounds;
    out.displacementTruncated = stats.truncated;
    return Result<void>::Success();
}

Result<void> BuildFallback(const PolyteDag& dag, const StaticMeshBuildResult& mesh,
                           const PolyteFallbackSettings& settings, Allocator& scratch,
                           MeshPolyteBuild& out) noexcept {
    PolyteFallbackMesh fallback(scratch);
    if (auto built = BuildPolyteFallback(dag, settings, fallback); !built) {
        return built;
    }

    // 모두 없어지면 줄이지 않은 것을 쓴다.
    if (fallback.indices.IsEmpty()) {
        return Result<void>::Success();
    }

    if (auto taken = TakeMesh(fallback, mesh, scratch, out.fallback); !taken) {
        return taken;
    }

    out.fallback.maxDeviation = fallback.error;
    out.fallbackError = fallback.error;
    out.hasFallback = true;
    return Result<void>::Success();
}

// 섹션의 넓이와 UV 넓이의 비로 밀도를 구한다. UV 넓이가 없는 채널은 0이다. UE UpdateUVChannelData는
// 삼각형마다의 밀도에서 양 끝을 버리고 평균하지만, 여기서는 변위의 mip만 정하므로 넓이의 비로
// 충분하다.
Result<void> MeasureUvDensities(const StaticMeshBuildResult& mesh, Array<float>& out) noexcept {
    if (auto sized = out.TryResize(mesh.sections.Size() * MeshUvDensityChannels); !sized) {
        return sized;
    }

    const usize vertices = mesh.positions.Size();
    const uint32 channels = math::Min(mesh.texCoordChannels, MeshUvDensityChannels);
    for (usize number = 0; number < mesh.sections.Size(); ++number) {
        const MeshBuildSection& section = mesh.sections[number];
        double area = 0.0;
        double uvAreas[MeshUvDensityChannels] = {};
        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const uint32* const corners =
                mesh.indices.Data() + section.firstIndex + usize{triangle} * 3;
            const Vec3d origin(mesh.positions[corners[0]]);
            const Vec3d first = Vec3d(mesh.positions[corners[1]]) - origin;
            const Vec3d second = Vec3d(mesh.positions[corners[2]]) - origin;
            area += Cross(first, second).Length();
            for (uint32 channel = 0; channel < channels; ++channel) {
                const Vec2* const uvs = mesh.texCoords.Data() + channel * vertices;
                const Vec2 uv = uvs[corners[0]];
                const double firstU = static_cast<double>(uvs[corners[1]].x) - uv.x;
                const double firstV = static_cast<double>(uvs[corners[1]].y) - uv.y;
                const double secondU = static_cast<double>(uvs[corners[2]].x) - uv.x;
                const double secondV = static_cast<double>(uvs[corners[2]].y) - uv.y;
                uvAreas[channel] += math::Abs(firstU * secondV - firstV * secondU);
            }
        }

        for (uint32 channel = 0; channel < channels; ++channel) {
            const double density =
                uvAreas[channel] > 0.0 ? math::Sqrt(area / uvAreas[channel]) : 0.0;
            const float stored = static_cast<float>(density);
            out[number * MeshUvDensityChannels + channel] = math::IsFinite(stored) ? stored : 0.0f;
        }
    }

    return Result<void>::Success();
}

PolyteCookIssue IssueOf(PolyteEncodeIssue issue) noexcept {
    return issue == PolyteEncodeIssue::TooLarge        ? PolyteCookIssue::TooLarge
           : issue == PolyteEncodeIssue::PositionRange ? PolyteCookIssue::PositionRange
           : issue == PolyteEncodeIssue::TooDeep       ? PolyteCookIssue::TooDeep
                                                       : PolyteCookIssue::None;
}

// 본의 영향을 본 번호와 가중치로 나눈 것이다. 정적 메시는 비어 있다.
struct SkinArrays {
    explicit SkinArrays(Allocator& allocator) noexcept : bones(allocator), weights(allocator) {
    }

    uint32 influencesPerVertex = 0;
    uint32 boneCount = 0;
    Array<uint16> bones;
    Array<uint16> weights;
};

Result<void> FillSkinArrays(const SkinnedMeshBuildResult& mesh, SkinArrays& out) noexcept {
    out.influencesPerVertex = mesh.influencesPerVertex;
    out.boneCount = static_cast<uint32>(mesh.boneMap.Size());
    if (!out.bones.TryReserve(mesh.influences.Size()) ||
        !out.weights.TryReserve(mesh.influences.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const BoneInfluence& influence : mesh.influences) {
        (void)out.bones.TryPushBack(influence.boneIndex);
        (void)out.weights.TryPushBack(influence.weight);
    }

    return Result<void>::Success();
}

// 계층을 만들고 적는다. 만들 수 없는 메시면 out.issue를 채우고 성공이다.
Result<void> BuildHierarchy(const StaticMeshBuildResult& mesh, const SkinArrays& skin,
                            const VirtualGeometrySettings& settings, WorkerScheduler* scheduler,
                            Allocator& temporary, PolyteDag& dag, MeshPolyteBuild& out) noexcept {
    if (!ValidSections(mesh) || !AreMeshVoxelSettingsValid(settings)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    SourceArrays source(temporary);
    if (auto filled = FillSourceArrays(mesh, source); !filled) {
        return filled;
    }

    PolyteDagInput input;
    input.vertices = SourceVertices(mesh, source);
    input.vertices.influencesPerVertex = skin.influencesPerVertex;
    input.vertices.boneCount = skin.boneCount;
    input.vertices.bones = skin.bones.View();
    input.vertices.boneWeights = skin.weights.View();
    input.indices = mesh.indices.View();
    input.triangleSections = source.sections.View();
    input.explicitTangents = settings.explicitTangents;
    input.lerpUvs = settings.lerpUvs;
    // voxel 단계의 오차는 부풀리지 않은 삼각형과 견준 것이라 둘을 함께 쓰지 않는다(10.3절).
    input.preserveArea =
        settings.shapePreservation == VirtualGeometryShapePreservation::PreserveArea;
    input.voxels = MeshVoxelSettings(settings);
    input.maxEdgeLengthFactor = math::Max(settings.maxEdgeLengthFactor, 0.0f);
    input.scheduler = scheduler;
    input.scratch = &temporary;
    PolyteDagIssue dagIssue = PolyteDagIssue::None;
    if (auto built = BuildPolyteDag(input, dag, &dagIssue); !built) {
        if (dagIssue != PolyteDagIssue::TooManyMaterials) {
            return built;
        }

        out.issue = PolyteCookIssue::TooManyMaterials;
        return Result<void>::Success();
    }

    if (dag.leafTriangles == 0) {
        out.issue = PolyteCookIssue::Empty;
        return Result<void>::Success();
    }

    if (auto trimmed = TrimToSettings(settings, dag); !trimmed) {
        return trimmed;
    }

    PolyteEncodeSettings encode;
    encode.positionPrecision = settings.positionPrecision;
    encode.normalPrecision = settings.normalPrecision;
    encode.tangentPrecision = settings.tangentPrecision;
    encode.boneWeightPrecision = settings.boneWeightPrecision;
    encode.minimumResidencyKb = settings.targetMinimumResidencyInKb;
    encode.scheduler = scheduler;
    encode.scratch = &temporary;
    PolyteEncodeIssue encodeIssue = PolyteEncodeIssue::None;
    if (auto encoded = EncodePolyteDag(dag, encode, out.encoded, &encodeIssue); !encoded) {
        out.issue = IssueOf(encodeIssue);
        return out.issue == PolyteCookIssue::None ? Move(encoded) : Result<void>::Success();
    }

    out.leafTriangles = dag.leafTriangles;
    out.rootClusters = dag.rootClusters;
    return MeasureUvDensities(mesh, out.uvDensities);
}

} // namespace mesh_polyte_build

} // namespace

bool AreMeshVoxelSettingsValid(const VirtualGeometrySettings& settings) noexcept {
    return settings.shapePreservation != VirtualGeometryShapePreservation::Voxelize ||
           (settings.voxelLevel >= 0 && settings.numRays >= 0 && settings.rayBackUp >= 0.0f &&
            math::IsFinite(settings.rayBackUp));
}

PolyteVoxelSettings MeshVoxelSettings(const VirtualGeometrySettings& settings) noexcept {
    using namespace mesh_polyte_build;
    PolyteVoxelSettings voxels;
    if (settings.shapePreservation != VirtualGeometryShapePreservation::Voxelize) {
        return voxels;
    }

    const uint32 rays =
        math::Clamp(static_cast<uint32>(math::Max(settings.numRays, 0)), 1u, VoxelMaxRays);
    voxels.enabled = true;
    voxels.level = static_cast<uint32>(settings.voxelLevel);
    voxels.rayCount = rays == 1 ? 1 : (rays + VoxelRayPacket - 1) / VoxelRayPacket * VoxelRayPacket;
    voxels.separable = settings.separable;
    voxels.rayBackUp = settings.rayBackUp;
    voxels.normalDistribution = settings.voxelNdf;
    voxels.opacity = settings.voxelOpacity;
    return voxels;
}

Result<void> BuildStaticMeshPolyte(const StaticMeshBuildResult& mesh,
                                   const VirtualGeometrySettings& settings,
                                   WorkerScheduler* scheduler, Allocator* scratch,
                                   MeshPolyteBuild& out,
                                   Span<const PolyteHeightMap* const> heightMaps) noexcept {
    using namespace mesh_polyte_build;
    Allocator& allocator = out.fallback.positions.GetAllocator();
    Allocator& temporary = scratch != nullptr ? *scratch : allocator;
    out = MeshPolyteBuild(allocator);
    StaticMeshBuildResult displaced(allocator);
    if (auto done = DisplaceMesh(mesh, settings, heightMaps, scheduler, temporary, displaced, out);
        !done) {
        return done;
    }

    const StaticMeshBuildResult& shape = out.displaced ? displaced : mesh;
    PolyteDag dag(temporary);
    if (auto built =
            BuildHierarchy(shape, SkinArrays(temporary), settings, scheduler, temporary, dag, out);
        !built || out.issue != PolyteCookIssue::None) {
        return built;
    }

    PolyteFallbackSettings fallback;
    fallback.scratch = &temporary;
    if (ChooseFallback(settings, dag, fallback)) {
        if (auto built = BuildFallback(dag, shape, fallback, temporary, out); !built) {
            return built;
        }
    }

    // 대체 메시가 비더라도 민 모양이 LOD 0이 되어야 Polyte를 쓰지 않는 장치에서도 보인다(PYD66).
    if (out.displaced && !out.hasFallback) {
        out.fallback = Move(displaced);
        out.hasFallback = true;
    }

    return Result<void>::Success();
}

Result<void> BuildSkinnedMeshPolyte(const SkinnedMeshBuildResult& mesh,
                                    const VirtualGeometrySettings& settings,
                                    WorkerScheduler* scheduler, Allocator* scratch,
                                    MeshPolyteBuild& out) noexcept {
    using namespace mesh_polyte_build;
    Allocator& allocator = out.fallback.positions.GetAllocator();
    Allocator& temporary = scratch != nullptr ? *scratch : allocator;
    out = MeshPolyteBuild(allocator);
    SkinArrays skin(temporary);
    if (auto filled = FillSkinArrays(mesh, skin); !filled) {
        return filled;
    }

    PolyteDag dag(temporary);
    return BuildHierarchy(mesh.mesh, skin, settings, scheduler, temporary, dag, out);
}

} // namespace rocks::mesh_cook
