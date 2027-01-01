#include "MeshCookPolyte.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/Common/MeshPolyteValidation.h>
#include <Mesh/Common/MeshUvDensity.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <MeshTools/StaticMeshCook.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteAssembly.h>
#include <PolyteBuild/PolyteDag.h>
#include <PolyteData/PolytePageView.h>

#include "MeshCookCommon.h"

namespace rocks::mesh_cook {

namespace {

namespace mesh_cook_polyte {

constexpr LogCategory LogPolyteCook{"MeshCookPolyte"};
// 너겟 머리의 형식 버전이다(배치가 바뀌면 올린다).
constexpr uint32 PolyteHeaderVersion = 8;
// 이보다 오래 걸린 빌드를 로그에 남긴다.
constexpr uint64 PolyteSlowBuildNs = 1'000'000'000;
// 변위를 끝까지 나누지 못한 경고의 setting이다(앞 번호는 MeshDisplacementInput.cpp가 쓴다).
constexpr uint32 TruncatedDisplacementWarning = 2;
// 가장 거친 단계의 cluster가 이보다 많으면 멀리서도 삼각형이 줄지 않는 메시다.
constexpr uint32 PolyteRootClusterWarning = 64;

enum ValuePart : uint32 {
    HeaderPart,
    TablesPart,
    PagesPart,
    FallbackPart
};

constexpr usize PartsWithoutFallback = 3;
constexpr usize PartsWithFallback = 4;

// 수와 섹션의 UV 밀도를 옮긴다. bulk 참조는 옮기지 않는다. 오류: 할당 실패.
Result<void> CopyShape(const MeshPolyte& from, MeshPolyte& to) noexcept {
    to.positionPrecision = from.positionPrecision;
    to.normalBits = from.normalBits;
    to.tangentBits = from.tangentBits;
    to.texCoordChannels = from.texCoordChannels;
    to.colors = from.colors;
    to.sectionCount = from.sectionCount;
    to.rootPageCount = from.rootPageCount;
    to.partCount = from.partCount;
    to.groupCount = from.groupCount;
    to.dependencyCount = from.dependencyCount;
    to.parentCount = from.parentCount;
    to.nodeCount = from.nodeCount;
    to.nodeBoneWordCount = from.nodeBoneWordCount;
    to.boneCount = from.boneCount;
    to.subtreeCount = from.subtreeCount;
    to.attachmentCount = from.attachmentCount;
    to.influenceRowCount = from.influenceRowCount;
    to.hierarchyDepth = from.hierarchyDepth;
    to.clusterCount = from.clusterCount;
    to.voxelClusterCount = from.voxelClusterCount;
    to.brickCount = from.brickCount;
    to.voxelCount = from.voxelCount;
    to.triangleCount = from.triangleCount;
    to.fallbackError = from.fallbackError;
    to.uvDensities.Clear();
    return to.uvDensities.TryAppend(from.uvDensities.View());
}

// 머리: 버전, 까닭, 루트 cluster 수, 민 메시인지와 그 bounds, 조립 메시와 대체 메시의 경고, shape의
// 수들과 UV 밀도, page마다 byte 수, 대체 메시가 있는지와 그 배치다.
Result<void> WritePolyteHeader(const CookedPolyte& cooked, Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    const MeshPolyte& shape = cooked.shape;
    writer.WriteU32LE(PolyteHeaderVersion);
    writer.WriteU8(static_cast<uint8>(cooked.issue));
    writer.WriteU32LE(cooked.rootClusters);
    writer.WriteU8(cooked.displaced ? 1 : 0);
    writer.WriteU8(cooked.displacementTruncated ? 1 : 0);
    PutHeaderBounds(writer, cooked.displacedBox, cooked.displacedRadius);
    writer.WriteU8(cooked.keptSmallParts ? 1 : 0);
    writer.WriteU32LE(cooked.limitedFallbackTriangles);
    writer.WriteU8(cooked.lostFallback ? 1 : 0);
    writer.WriteU32LE(static_cast<uint32>(cooked.unmergedParts.Size()));
    for (const MeshUnmergedPart& part : cooked.unmergedParts) {
        writer.WriteU32LE(part.part);
        writer.WriteU32LE(part.attachments);
    }

    writer.WriteU32LE(static_cast<uint32>(shape.positionPrecision));
    writer.WriteU32LE(shape.normalBits);
    writer.WriteU32LE(shape.tangentBits);
    writer.WriteU32LE(shape.texCoordChannels);
    writer.WriteU8(shape.colors ? 1 : 0);
    writer.WriteU32LE(shape.sectionCount);
    writer.WriteU32LE(shape.rootPageCount);
    writer.WriteU32LE(shape.partCount);
    writer.WriteU32LE(shape.groupCount);
    writer.WriteU32LE(shape.dependencyCount);
    writer.WriteU32LE(shape.parentCount);
    writer.WriteU32LE(shape.nodeCount);
    writer.WriteU32LE(shape.nodeBoneWordCount);
    writer.WriteU32LE(shape.boneCount);
    writer.WriteU32LE(shape.subtreeCount);
    writer.WriteU32LE(shape.attachmentCount);
    writer.WriteU32LE(shape.influenceRowCount);
    writer.WriteU32LE(shape.hierarchyDepth);
    writer.WriteU32LE(shape.clusterCount);
    writer.WriteU32LE(shape.voxelClusterCount);
    writer.WriteU32LE(shape.brickCount);
    writer.WriteU32LE(shape.voxelCount);
    writer.WriteU32LE(shape.triangleCount);
    writer.WriteF32LE(shape.fallbackError);
    for (const float density : shape.uvDensities) {
        writer.WriteF32LE(density);
    }

    writer.WriteU32LE(static_cast<uint32>(cooked.pageBytes.Size()));
    for (const uint32 bytes : cooked.pageBytes) {
        writer.WriteU32LE(bytes);
    }

    writer.WriteU8(cooked.hasFallback ? 1 : 0);
    if (cooked.hasFallback) {
        PutHeaderLodStreams(writer, cooked.fallback);
        PutHeaderLodIndices(writer, cooked.fallback);
        PutHeaderStream(writer, cooked.fallback.clusters);
    }

    return writer.Status();
}

bool ReadFlag(ByteReader& reader, bool& valid) noexcept {
    const uint8 value = reader.ReadU8();
    valid = valid && value <= 1;
    return value != 0;
}

// 받아들일 수 없으면 거짓이다. 오류는 할당 실패뿐이다.
Result<bool> ReadPolyteHeader(Span<const uint8> bytes, CookedPolyte& out) noexcept {
    ByteReader reader(bytes);
    bool valid = reader.ReadU32LE() == PolyteHeaderVersion;
    const uint8 issue = reader.ReadU8();
    valid = valid && issue <= static_cast<uint8>(PolyteCookIssue::TooDeep);
    out.issue = static_cast<PolyteCookIssue>(issue);
    out.rootClusters = reader.ReadU32LE();
    out.displaced = ReadFlag(reader, valid);
    out.displacementTruncated = ReadFlag(reader, valid);
    ReadHeaderBounds(reader, out.displacedBox, out.displacedRadius);
    out.keptSmallParts = ReadFlag(reader, valid);
    out.limitedFallbackTriangles = reader.ReadU32LE();
    out.lostFallback = ReadFlag(reader, valid);
    const uint32 unmerged = reader.ReadU32LE();
    if (!valid || reader.Failed() ||
        reader.Remaining() < uint64{unmerged} * sizeof(MeshUnmergedPart)) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = out.unmergedParts.TryReserve(unmerged); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 index = 0; index < unmerged; ++index) {
        MeshUnmergedPart part;
        part.part = reader.ReadU32LE();
        part.attachments = reader.ReadU32LE();
        (void)out.unmergedParts.TryPushBack(part);
    }

    MeshPolyte& shape = out.shape;
    shape.positionPrecision = static_cast<int32>(reader.ReadU32LE());
    shape.normalBits = reader.ReadU32LE();
    shape.tangentBits = reader.ReadU32LE();
    shape.texCoordChannels = reader.ReadU32LE();
    shape.colors = ReadFlag(reader, valid);
    shape.sectionCount = reader.ReadU32LE();
    shape.rootPageCount = reader.ReadU32LE();
    shape.partCount = reader.ReadU32LE();
    shape.groupCount = reader.ReadU32LE();
    shape.dependencyCount = reader.ReadU32LE();
    shape.parentCount = reader.ReadU32LE();
    shape.nodeCount = reader.ReadU32LE();
    shape.nodeBoneWordCount = reader.ReadU32LE();
    shape.boneCount = reader.ReadU32LE();
    shape.subtreeCount = reader.ReadU32LE();
    shape.attachmentCount = reader.ReadU32LE();
    shape.influenceRowCount = reader.ReadU32LE();
    shape.hierarchyDepth = reader.ReadU32LE();
    shape.clusterCount = reader.ReadU32LE();
    shape.voxelClusterCount = reader.ReadU32LE();
    shape.brickCount = reader.ReadU32LE();
    shape.voxelCount = reader.ReadU32LE();
    shape.triangleCount = reader.ReadU32LE();
    shape.fallbackError = reader.ReadF32LE();
    const uint64 densities = uint64{shape.sectionCount} * MeshUvDensityChannels;
    if (!valid || reader.Failed() || reader.Remaining() < densities * sizeof(float)) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = shape.uvDensities.TryReserve(static_cast<usize>(densities)); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint64 index = 0; index < densities; ++index) {
        (void)shape.uvDensities.TryPushBack(reader.ReadF32LE());
    }

    const uint32 pages = reader.ReadU32LE();
    if (!valid || reader.Failed() || pages > PolyteMaxPages ||
        (pages != 0) != (out.issue == PolyteCookIssue::None) ||
        reader.Remaining() < usize{pages} * sizeof(uint32)) {
        return Result<bool>::Success(false);
    }

    if (auto reserved = out.pageBytes.TryReserve(pages); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (uint32 page = 0; page < pages; ++page) {
        (void)out.pageBytes.TryPushBack(reader.ReadU32LE());
    }

    out.hasFallback = ReadFlag(reader, valid);
    if (!valid || reader.Failed() || (out.hasFallback && pages == 0)) {
        return Result<bool>::Success(false);
    }

    if (out.hasFallback) {
        auto read = ReadHeaderLodStreams(reader, out.fallback);
        if (read) {
            read = ReadHeaderLodIndices(reader, out.fallback);
        }

        if (!read) {
            return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                          : Result<bool>::Success(false);
        }

        ReadHeaderStream(reader, out.fallback.clusters);
    }

    return Result<bool>::Success(!reader.Failed() && reader.Remaining() == 0);
}

Result<bool> CopyWords(Span<const uint8> bytes, Array<uint32>& out) noexcept {
    if (bytes.Size() % sizeof(uint32) != 0) {
        return Result<bool>::Success(false);
    }

    if (auto sized = out.TryResize(bytes.Size() / sizeof(uint32)); !sized) {
        return Result<bool>::Failure(sized.Error());
    }

    if (!bytes.IsEmpty()) {
        platform::MemoryCopy(out.Data(), bytes.Data(), bytes.Size());
    }

    return Result<bool>::Success(true);
}

// page를 열고 표·머리와 맞는지 본다.
bool ValidPages(const CookedPolyte& cooked, const PolyteTablesView& tables) noexcept {
    uint64 first = 0;
    uint64 clusters = 0;
    for (uint32 page = 0; page < cooked.pageBytes.Size(); ++page) {
        const uint32 bytes = cooked.pageBytes[page];
        const uint64 words = bytes / sizeof(uint32);
        if (bytes % sizeof(uint32) != 0 || first + words > cooked.pageWords.Size()) {
            return false;
        }

        auto opened = PolytePageView::Open(
            cooked.pageWords.View().Slice(static_cast<usize>(first), static_cast<usize>(words)),
            cooked.shape.sectionCount, cooked.shape.boneCount, cooked.shape.IsAssembly());
        if (!opened || opened.Value().ClusterCount() != tables.Page(page).clusterCount) {
            return false;
        }

        first += words;
        clusters += opened.Value().ClusterCount();
    }

    return first == cooked.pageWords.Size() && clusters == cooked.shape.clusterCount &&
           tables.HierarchyDepth() == cooked.shape.hierarchyDepth;
}

// 로드 검증을 그대로 쓰도록 bulk 참조를 임시로 채운 shape를 보고 표와 page를 연다.
Result<bool> ValidShape(const CookedPolyte& cooked, const PolyteCookQuery& query) noexcept {
    MeshPolyte shape(cooked.pageBytes.GetAllocator());
    if (auto copied = CopyShape(cooked.shape, shape); !copied) {
        return Result<bool>::Failure(copied.Error());
    }

    if (auto reserved = shape.pages.TryReserve(cooked.pageBytes.Size()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const uint32 bytes : cooked.pageBytes) {
        BulkDataRef ref{};
        ref.bulkId = PendingBulkId;
        ref.rawBytes = bytes;
        (void)shape.pages.TryPushBack(ref);
    }

    shape.tables.bulkId = PendingBulkId;
    shape.tables.rawBytes = cooked.tables.Size() * sizeof(uint32);
    if (!ValidateMeshPolyte(shape, query.sectionCount, query.boneCount)) {
        return Result<bool>::Success(false);
    }

    auto tables = PolyteTablesView::Open(cooked.tables.View(), shape.TableCounts());
    return Result<bool>::Success(tables && ValidPages(cooked, tables.Value()));
}

Result<bool> ValidFallback(CookedPolyte& cooked) noexcept {
    if (!cooked.hasFallback) {
        return Result<bool>::Success(true);
    }

    if (cooked.fallback.data.rawBytes != cooked.fallbackBytes.Size() ||
        cooked.fallback.sections.Size() != cooked.shape.sectionCount) {
        return Result<bool>::Success(false);
    }

    // LOD 하나인 메시로 보고 로드 검증을 쓴다.
    cooked.fallback.data.bulkId = PendingBulkId;
    StaticMeshRenderData data(cooked.fallbackBytes.GetAllocator());
    if (auto pushed = data.lods.TryPushBack(Move(cooked.fallback)); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    data.lods[0].screenSize = 1.0f;
    const bool valid = ValidateStaticMeshRenderData(data) &&
                       ValidateStaticMeshIndices(data.lods[0], 0, cooked.fallbackBytes.View());
    cooked.fallback = Move(data.lods[0]);
    return Result<bool>::Success(valid);
}

// 적중 값을 받아들일 수 있으면 cooked에 채운다(아니면 거짓). 오류는 할당 실패뿐이다.
Result<bool> AcceptPolyte(const NuggetCacheGetResult& got, const PolyteCookQuery& query,
                          CookedPolyte& cooked) noexcept {
    for (usize index = 0; index < got.values.Size(); ++index) {
        if (got.values[index].id != NuggetSccValueId(0, static_cast<uint32>(index))) {
            return Result<bool>::Success(false);
        }
    }

    if (got.values.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    auto header = ReadPolyteHeader(got.values[HeaderPart].bytes.View(), cooked);
    if (!header || !header.Value()) {
        return header;
    }

    const usize parts = !cooked.IsPresent()  ? 1
                        : cooked.hasFallback ? PartsWithFallback
                                             : PartsWithoutFallback;
    if (got.values.Size() != parts) {
        return Result<bool>::Success(false);
    }

    if (!cooked.IsPresent()) {
        return Result<bool>::Success(true);
    }

    auto tables = CopyWords(got.values[TablesPart].bytes.View(), cooked.tables);
    if (!tables || !tables.Value()) {
        return tables;
    }

    auto pages = CopyWords(got.values[PagesPart].bytes.View(), cooked.pageWords);
    if (!pages || !pages.Value()) {
        return pages;
    }

    if (cooked.hasFallback) {
        if (auto copied = cooked.fallbackBytes.TryAppend(got.values[FallbackPart].bytes.View());
            !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    auto shape = ValidShape(cooked, query);
    if (!shape || !shape.Value()) {
        return shape;
    }

    return ValidFallback(cooked);
}

bool SamePolyte(const NuggetCacheGetResult& got, Span<const uint8> header,
                const CookedPolyte& built) noexcept {
    const Span<const uint8> parts[] = {header, AsBytes(built.tables.View()),
                                       AsBytes(built.pageWords.View()), built.fallbackBytes.View()};
    for (usize index = 0; index < got.values.Size(); ++index) {
        const Span<const uint8> value = got.values[index].bytes.View();
        if (index >= PartsWithFallback || value.Size() != parts[index].Size() ||
            !platform::MemoryEquals(value.Data(), parts[index].Data(), value.Size())) {
            return false;
        }
    }

    // 머리가 부분의 수를 정한다.
    return !got.values.IsEmpty();
}

Result<void> PutPolyte(const CookContext& context, const ContentHash& key, Span<const uint8> header,
                       const CookedPolyte& built) noexcept {
    Allocator& allocator = *context.allocator;
    const Span<const uint8> parts[] = {header, AsBytes(built.tables.View()),
                                       AsBytes(built.pageWords.View()), built.fallbackBytes.View()};
    const usize count = !built.IsPresent()  ? 1
                        : built.hasFallback ? PartsWithFallback
                                            : PartsWithoutFallback;
    Array<NuggetValue> values(allocator);
    if (auto reserved = values.TryReserve(count); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index = 0; index < count; ++index) {
        NuggetValue value(allocator);
        value.id = NuggetSccValueId(0, static_cast<uint32>(index));
        if (auto copied = value.bytes.TryAppend(parts[index]); !copied) {
            return CookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

        (void)values.TryPushBack(Move(value));
    }

    return PutNuggets(context, key, context.entry->id, values.View(), NuggetBucketPolyte);
}

void LogBuild(const CookContext& context, const CookedPolyte& cooked, const MeshPolyteBuild& built,
              uint64 elapsedNs) noexcept {
    if (elapsedNs <= PolyteSlowBuildNs || !cooked.IsPresent()) {
        return;
    }

    Log::Info(LogPolyteCook,
              "Built the Polyte data of {Path} in {Milliseconds} ms ({Triangles} triangles, "
              "{Clusters} clusters, {Pages} pages, {Bytes} bytes, {Fallback} fallback triangles)",
              context.entry->path.View(), elapsedNs / 1'000'000, cooked.shape.triangleCount,
              cooked.shape.clusterCount, cooked.pageBytes.Size(),
              cooked.pageWords.Size() * sizeof(uint32),
              built.hasFallback ? built.fallback.indices.Size() / 3 : 0);
}

// 조립 메시의 경고다(11.3절).
Result<void> WarnAssembly(const CookContext& context, const CookedPolyte& cooked) noexcept {
    for (const MeshUnmergedPart& part : cooked.unmergedParts) {
        Log::Warning(LogPolyteCook,
                     "{Path}: {Attachments} attachments of part {Part} stay at the root of the "
                     "part and do not merge into coarser levels. A distant view draws all of them",
                     context.entry->path.View(), part.attachments, part.part);
        if (auto warned = CookWarn(context, AssetDiagnosticCode::PolyteAssemblyPart, part.part);
            !warned) {
            return warned;
        }
    }

    if (cooked.keptSmallParts) {
        Log::Warning(LogPolyteCook,
                     "{Path}: the parts of {Triangles} or fewer triangles add up to more than "
                     "{Limit} triangles. Group them into larger parts",
                     context.entry->path.View(), PolyteBakedPartTriangles, PolyteMaxBakedTriangles);
        if (auto warned = CookWarn(context, AssetDiagnosticCode::PolyteAssemblyPart,
                                   NumericLimits<uint32>::Max());
            !warned) {
            return warned;
        }
    }

    return Result<void>::Success();
}

// 대체 메시를 설정대로 만들지 못했다는 경고다(3.5절). 값은 남긴 비율(%)이고, 0이면 비어서 원본을
// 쓴다.
Result<void> WarnFallback(const CookContext& context, const CookedPolyte& cooked) noexcept {
    if (cooked.lostFallback) {
        Log::Warning(LogPolyteCook,
                     "{Path}: no triangle of the fallback mesh is left after the reduction. LOD 0 "
                     "keeps all {Triangles} triangles of the source. Raise the fallback target",
                     context.entry->path.View(), cooked.shape.triangleCount);
        if (auto warned = CookWarn(context, AssetDiagnosticCode::PolyteFallbackLimited, 0);
            !warned) {
            return warned;
        }
    }

    if (cooked.limitedFallbackTriangles == 0) {
        return Result<void>::Success();
    }

    Log::Warning(LogPolyteCook,
                 "{Path}: the fallback mesh keeps {Kept} of {Triangles} triangles, fewer than the "
                 "settings ask for",
                 context.entry->path.View(), cooked.limitedFallbackTriangles,
                 cooked.shape.triangleCount);
    const uint64 percent = uint64{cooked.limitedFallbackTriangles} * 100 /
                           math::Max(cooked.shape.triangleCount, uint32{1});
    return CookWarn(context, AssetDiagnosticCode::PolyteFallbackLimited,
                    static_cast<uint32>(percent));
}

Result<void> Warn(const CookContext& context, const CookedPolyte& cooked) noexcept {
    Result<void> warned = Result<void>::Success();
    switch (cooked.issue) {
    case PolyteCookIssue::TooManyMaterials:
        warned = CookWarn(context, AssetDiagnosticCode::PolyteTooManyMaterials, 0);
        break;
    case PolyteCookIssue::TooLarge:
        warned = CookWarn(context, AssetDiagnosticCode::PolyteTooLarge, 0);
        break;
    case PolyteCookIssue::PositionRange:
        warned = CookWarn(context, AssetDiagnosticCode::PolyteTooLarge, 1);
        break;
    case PolyteCookIssue::TooDeep:
        warned = CookWarn(context, AssetDiagnosticCode::PolyteTooLarge, 2);
        break;
    case PolyteCookIssue::None:
    case PolyteCookIssue::Empty:
        break;
    }

    if (warned && cooked.rootClusters > PolyteRootClusterWarning) {
        warned = CookWarn(context, AssetDiagnosticCode::PolyteUnreducible, cooked.rootClusters);
    }

    if (warned && cooked.displacementTruncated) {
        warned = CookWarn(context, AssetDiagnosticCode::PolyteDisplacement,
                          TruncatedDisplacementWarning);
    }

    if (warned) {
        warned = WarnAssembly(context, cooked);
    }

    if (warned) {
        warned = WarnFallback(context, cooked);
    }

    return warned ? Result<void>::Success()
                  : CookFail(context, AssetDiagnosticCode::None, warned.Error());
}

} // namespace mesh_cook_polyte

} // namespace

bool CooksMeshPolyte(const TargetProfile& profile,
                     const VirtualGeometrySettings& settings) noexcept {
    return profile.polyte && settings.enabled && StaticMeshProfileHasDevice(profile);
}

void WritePolyteKey(NuggetKeyWriter& writer, const VirtualGeometrySettings& settings) noexcept {
    writer.WriteU32(mesh_cook_polyte::PolyteHeaderVersion);
    writer.WriteU32(PolyteBuildVersion);
    writer.WriteU32(PolytePageLayoutVersion);
    writer.WriteBool(settings.explicitTangents);
    writer.WriteBool(settings.lerpUvs);
    writer.WriteU32(static_cast<uint32>(settings.shapePreservation));
    writer.WriteI64(settings.positionPrecision);
    writer.WriteI64(settings.normalPrecision);
    writer.WriteI64(settings.tangentPrecision);
    writer.WriteI64(settings.boneWeightPrecision);
    writer.WriteU32(settings.targetMinimumResidencyInKb);
    writer.WriteF32(settings.keepPercentTriangles);
    writer.WriteF32(settings.trimRelativeError);
    writer.WriteF32(settings.maxEdgeLengthFactor);
    WriteVoxelKey(writer, settings);
}

void WriteVoxelKey(NuggetKeyWriter& writer, const VirtualGeometrySettings& settings) noexcept {
    const PolyteVoxelSettings voxels = MeshVoxelSettings(settings);
    if (voxels.enabled) {
        writer.WriteU32(voxels.level);
        writer.WriteU32(voxels.rayCount);
        writer.WriteBool(voxels.separable);
        writer.WriteF32(voxels.rayBackUp);
        writer.WriteBool(voxels.normalDistribution);
        writer.WriteBool(voxels.opacity);
    }
}

Result<void> CheckPolyteSettings(const CookContext& context,
                                 const VirtualGeometrySettings& settings) noexcept {
    if (AreMeshVoxelSettingsValid(settings)) {
        return Result<void>::Success();
    }

    Log::Error(mesh_cook_polyte::LogPolyteCook,
               "{Path} cannot be voxelized: voxelLevel ({Level}), numRays ({Rays}) and rayBackUp "
               "({BackUp}) must be finite and not negative",
               CookEntryPath(context), settings.voxelLevel, settings.numRays, settings.rayBackUp);
    return CookFail(context, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument);
}

Result<void> TakeEncodedPolyte(const CookContext& context, MeshPolyteBuild& built,
                               uint32 sectionCount, uint64 startedNs, CookedPolyte& out) noexcept {
    using namespace mesh_cook_polyte;
    PolyteEncodedMesh& encoded = built.encoded;
    const PolyteTableCounts counts = PolyteTableCountsOf(encoded);
    MeshPolyte& shape = out.shape;
    shape.positionPrecision = encoded.positionPrecision;
    shape.normalBits = encoded.normalBits;
    shape.tangentBits = encoded.tangentBits;
    shape.texCoordChannels = encoded.format.texCoordChannels;
    shape.colors = encoded.format.colors;
    shape.sectionCount = sectionCount;
    shape.rootPageCount = counts.rootPages;
    shape.partCount = counts.parts;
    shape.groupCount = counts.groups;
    shape.dependencyCount = counts.dependencies;
    shape.parentCount = counts.parents;
    shape.nodeCount = counts.nodes;
    shape.nodeBoneWordCount = counts.nodeBoneWords;
    shape.boneCount = counts.bones;
    shape.subtreeCount = counts.subtrees;
    shape.attachmentCount = counts.attachments;
    shape.influenceRowCount = counts.influenceRows;
    shape.hierarchyDepth = encoded.hierarchyDepth;
    shape.clusterCount = encoded.clusterCount;
    shape.voxelClusterCount = encoded.voxelClusterCount;
    shape.brickCount = encoded.brickCount;
    shape.voxelCount = encoded.voxelCount;
    // 통계다. 붙임을 센 수는 32 bit를 넘을 수 있다.
    shape.triangleCount =
        static_cast<uint32>(math::Min<uint64>(built.leafTriangles, NumericLimits<uint32>::Max()));
    shape.fallbackError = built.fallbackError;
    shape.uvDensities = Move(built.uvDensities);
    out.rootClusters = built.rootClusters;
    out.displaced = built.displaced;
    out.displacementTruncated = built.displacementTruncated;
    out.keptSmallParts = built.keptSmallParts;
    out.limitedFallbackTriangles = built.limitedFallbackTriangles;
    out.lostFallback = built.lostFallback;
    out.unmergedParts = Move(built.unmergedParts);
    out.displacedBox = Box<double>(built.displacedBounds.boxMin, built.displacedBounds.boxMax);
    out.displacedRadius = built.displacedBounds.sphereRadius;
    if (auto appended = AppendPolyteTables(encoded, out.tables); !appended) {
        return appended;
    }

    if (auto reserved = out.pageBytes.TryReserve(encoded.pages.Size()); !reserved) {
        return reserved;
    }

    for (const PolyteEncodedPage& page : encoded.pages) {
        (void)out.pageBytes.TryPushBack(page.wordCount * static_cast<uint32>(sizeof(uint32)));
    }

    out.pageWords = Move(encoded.pageWords);
    LogBuild(context, out, built, platform::MonotonicNanoseconds() - startedNs);
    return Result<void>::Success();
}

Result<void> FindOrBuildPolyte(CookContext& context, const PolyteCookQuery& query,
                               PolyteCookSource& source, CookedPolyte& out,
                               uint64& builds) noexcept {
    using namespace mesh_cook_polyte;
    Allocator& allocator = *context.allocator;
    NuggetCacheGetResult got(allocator);
    ContentHash key{};
    CookedPolyte cooked(allocator);
    bool hit = false;
    const bool cached = context.nuggets != nullptr && query.key != nullptr;
    if (cached) {
        if (auto found = FindNugget(context, NuggetBucketPolyte, *query.key, key, got); !found) {
            return found;
        }

        if (got.status == NuggetStatus::Hit) {
            auto accepted = AcceptPolyte(got, query, cooked);
            if (!accepted) {
                return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
            }

            hit = accepted.Value();
            if (!hit) {
                if (auto rejected = RejectNugget(context, NuggetBucketPolyte, key, got);
                    !rejected) {
                    return rejected;
                }
            }
        }
    }

    if (!hit || context.verifyNuggets) {
        CookedPolyte built(allocator);
        ++builds;
        if (auto made = source.Build(built); !made) {
            return made;
        }

        Array<uint8> header(allocator);
        if (auto written = WritePolyteHeader(built, header); !written) {
            return CookFail(context, AssetDiagnosticCode::None, written.Error());
        }

        if (hit && !SamePolyte(got, header.View(), built)) {
            return CookFail(context, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }

        if (cached && !hit) {
            if (auto put = PutPolyte(context, key, header.View(), built); !put) {
                return put;
            }
        }

        cooked = Move(built);
    }

    if (auto warned = Warn(context, cooked); !warned) {
        return warned;
    }

    out = Move(cooked);
    return Result<void>::Success();
}

Result<void> StoreMeshPolyte(const CookedPolyte& cooked, CookChainedBulkSource& bulk,
                             MeshPolyte& out) noexcept {
    out.Reset();
    if (!cooked.IsPresent()) {
        return Result<void>::Success();
    }

    const MeshPolyte& shape = cooked.shape;
    if (auto copied = mesh_cook_polyte::CopyShape(shape, out); !copied) {
        return copied;
    }

    auto tables = bulk.Add(AsBytes(cooked.tables.View()), PackageBulkPlacement::Package);
    if (!tables) {
        return Result<void>::Failure(tables.Error());
    }

    out.tables = tables.Value();
    if (auto reserved = out.pages.TryReserve(cooked.pageBytes.Size()); !reserved) {
        return reserved;
    }

    usize first = 0;
    for (usize page = 0; page < cooked.pageBytes.Size(); ++page) {
        const usize words = cooked.pageBytes[page] / sizeof(uint32);
        auto added = bulk.Add(AsBytes(cooked.pageWords.View().Slice(first, words)),
                              page < shape.rootPageCount ? PackageBulkPlacement::Package
                                                         : PackageBulkPlacement::Sidecar);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        (void)out.pages.TryPushBack(added.Value());
        first += words;
    }

    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
