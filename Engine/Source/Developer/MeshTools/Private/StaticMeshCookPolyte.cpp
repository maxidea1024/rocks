#include "StaticMeshCookPolyte.h"

#include <AssetNugget/NuggetKey.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <PolyteData/PolytePageView.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/StaticMesh/StaticMeshPolyteValidation.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <MeshTools/StaticMeshCook.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>
#include <PolyteBuild/PolyteDag.h>

#include "MeshCookCommon.h"
#include "StaticMeshCookReference.h"

namespace rocks::mesh_cook {

namespace {

namespace static_mesh_cook_polyte {

constexpr LogCategory LogPolyteCook{"StaticMeshCook"};
// 너겟 머리의 형식 버전이다(배치가 바뀌면 올린다).
constexpr uint32 PolyteHeaderVersion = 2;
// 이보다 오래 걸린 빌드를 로그에 남긴다.
constexpr uint64 PolyteSlowBuildNs = 1'000'000'000;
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

Result<ContentHash> PolyteKey(const CookContext& context, const PolyteCookInput& input,
                              const ReferencedMeshInput& source) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, StaticMeshPolyteNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(MeshLightmapUvLayoutVersion);
    writer.WriteU32(StaticMeshVertexOrderVersion);
    writer.WriteU32(PolyteBuildVersion);
    writer.WriteU32(PolytePageLayoutVersion);
    writer.WriteU32(static_cast<uint32>(input.color));
    writer.WriteDigest(source.key);
    writer.WriteList(input.slotNames.Size());
    for (const StringView slot : input.slotNames) {
        writer.WriteString(slot);
    }

    const VirtualGeometrySettings& settings = input.settings;
    writer.WriteBool(settings.explicitTangents);
    writer.WriteBool(settings.lerpUvs);
    writer.WriteU32(static_cast<uint32>(settings.shapePreservation));
    writer.WriteI64(settings.positionPrecision);
    writer.WriteI64(settings.normalPrecision);
    writer.WriteI64(settings.tangentPrecision);
    writer.WriteU32(settings.targetMinimumResidencyInKb);
    writer.WriteF32(settings.keepPercentTriangles);
    writer.WriteF32(settings.trimRelativeError);
    writer.WriteU32(static_cast<uint32>(settings.fallbackTarget));
    writer.WriteF32(settings.fallbackPercentTriangles);
    writer.WriteF32(settings.fallbackRelativeError);
    writer.WriteF32(settings.maxEdgeLengthFactor);
    return writer.Finish();
}

// 머리: 버전, 까닭, 루트 cluster 수, shape의 수들, page마다 byte 수, 대체 메시가 있는지와 그
// 배치다.
Result<void> WritePolyteHeader(const CookedPolyte& cooked, Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    const StaticMeshPolyte& shape = cooked.shape;
    writer.WriteU32LE(PolyteHeaderVersion);
    writer.WriteU8(static_cast<uint8>(cooked.issue));
    writer.WriteU32LE(cooked.rootClusters);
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
    writer.WriteU32LE(shape.hierarchyDepth);
    writer.WriteU32LE(shape.clusterCount);
    writer.WriteU32LE(shape.triangleCount);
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
    valid = valid && issue <= static_cast<uint8>(PolyteCookIssue::PositionRange);
    out.issue = static_cast<PolyteCookIssue>(issue);
    out.rootClusters = reader.ReadU32LE();
    StaticMeshPolyte& shape = out.shape;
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
    shape.hierarchyDepth = reader.ReadU32LE();
    shape.clusterCount = reader.ReadU32LE();
    shape.triangleCount = reader.ReadU32LE();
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
            cooked.shape.sectionCount);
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
Result<bool> ValidShape(const CookedPolyte& cooked, uint32 sectionCount) noexcept {
    StaticMeshPolyte shape(cooked.pageBytes.GetAllocator());
    shape.positionPrecision = cooked.shape.positionPrecision;
    shape.normalBits = cooked.shape.normalBits;
    shape.tangentBits = cooked.shape.tangentBits;
    shape.texCoordChannels = cooked.shape.texCoordChannels;
    shape.colors = cooked.shape.colors;
    shape.sectionCount = cooked.shape.sectionCount;
    shape.rootPageCount = cooked.shape.rootPageCount;
    shape.partCount = cooked.shape.partCount;
    shape.groupCount = cooked.shape.groupCount;
    shape.dependencyCount = cooked.shape.dependencyCount;
    shape.parentCount = cooked.shape.parentCount;
    shape.nodeCount = cooked.shape.nodeCount;
    shape.hierarchyDepth = cooked.shape.hierarchyDepth;
    shape.clusterCount = cooked.shape.clusterCount;
    shape.triangleCount = cooked.shape.triangleCount;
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
    if (!ValidateStaticMeshPolyte(shape, sectionCount)) {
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
Result<bool> AcceptPolyte(const NuggetCacheGetResult& got, uint32 sectionCount,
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

    auto shape = ValidShape(cooked, sectionCount);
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

// 만든 것의 수를 옮기고 표와 page를 가져온다.
Result<void> TakeEncoded(StaticMeshPolyteBuild& built, uint32 sectionCount,
                         CookedPolyte& out) noexcept {
    PolyteEncodedMesh& encoded = built.encoded;
    const PolyteTableCounts counts = PolyteTableCountsOf(encoded);
    StaticMeshPolyte& shape = out.shape;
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
    shape.hierarchyDepth = encoded.hierarchyDepth;
    shape.clusterCount = encoded.clusterCount;
    shape.triangleCount = built.leafTriangles;
    out.rootClusters = built.rootClusters;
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
    return Result<void>::Success();
}

void LogBuild(const CookContext& context, const CookedPolyte& cooked,
              const StaticMeshPolyteBuild& built, uint64 elapsedNs) noexcept {
    if (elapsedNs <= PolyteSlowBuildNs || !cooked.IsPresent()) {
        return;
    }

    Log::Info(LogPolyteCook,
              "Built the Polyte data of {Path} in {Milliseconds} ms ({Triangles} triangles, "
              "{Clusters} clusters, {Pages} pages, {Bytes} bytes, {Fallback} fallback triangles)",
              context.entry->path.View(), elapsedNs / 1'000'000, cooked.shape.triangleCount,
              cooked.shape.clusterCount, cooked.pageBytes.Size(),
              cooked.pageWords.Size() * sizeof(uint32),
              built.reducesFallback ? built.fallback.indices.Size() / 3 : 0);
}

Result<void> BuildPolyte(CookContext& context, NamePool& names, const PolyteCookInput& input,
                         const ReferencedMeshInput& source, CookedPolyte& out) noexcept {
    Allocator& allocator = *context.allocator;
    const uint64 started = platform::MonotonicNanoseconds();
    StaticMeshBuildResult rebuilt(allocator);
    const StaticMeshBuildResult* mesh = input.built;
    if (mesh == nullptr) {
        Array<MeshSectionInfo> sections(allocator);
        if (auto done = BuildReferencedLod(context, names, source, rebuilt, sections); !done) {
            return done;
        }

        mesh = &rebuilt;
    }

    const bool threaded = context.scheduler != nullptr && context.scratch != nullptr;
    StaticMeshPolyteBuild built(allocator);
    if (auto done =
            BuildStaticMeshPolyte(*mesh, input.settings, threaded ? context.scheduler : nullptr,
                                  threaded ? context.scratch : &allocator, built);
        !done) {
        return CookFail(context, AssetDiagnosticCode::None, done.Error());
    }

    out.issue = built.issue;
    if (built.issue != PolyteCookIssue::None) {
        return Result<void>::Success();
    }

    if (auto taken = TakeEncoded(built, static_cast<uint32>(mesh->sections.Size()), out); !taken) {
        return CookFail(context, AssetDiagnosticCode::None, taken.Error());
    }

    if (built.reducesFallback) {
        if (auto ordered = OptimizeStaticMeshOrder(built.fallback, allocator); !ordered) {
            return CookFail(context, AssetDiagnosticCode::None, ordered.Error());
        }

        if (auto packed = PackStaticMeshLod(built.fallback, *input.build, input.sections,
                                            input.color, out.fallbackBytes, out.fallback);
            !packed) {
            return CookFail(context, AssetDiagnosticCode::None, packed.Error());
        }

        out.fallback.data.rawBytes = out.fallbackBytes.Size();
        out.fallback.data.bulkId = PendingBulkId;
        out.hasFallback = true;
    }

    LogBuild(context, out, built, platform::MonotonicNanoseconds() - started);
    return Result<void>::Success();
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
    case PolyteCookIssue::None:
    case PolyteCookIssue::Empty:
        break;
    }

    if (warned && cooked.rootClusters > PolyteRootClusterWarning) {
        warned = CookWarn(context, AssetDiagnosticCode::PolyteUnreducible, cooked.rootClusters);
    }

    return warned ? Result<void>::Success()
                  : CookFail(context, AssetDiagnosticCode::None, warned.Error());
}

} // namespace static_mesh_cook_polyte

} // namespace

bool CooksStaticMeshPolyte(const TargetProfile& profile,
                           const VirtualGeometrySettings& settings) noexcept {
    return profile.polyte && settings.enabled && StaticMeshProfileHasDevice(profile);
}

Result<void> CookStaticMeshPolyte(CookContext& context, NamePool& names,
                                  const PolyteCookInput& input, CookedPolyte& out,
                                  uint64& builds) noexcept {
    using namespace static_mesh_cook_polyte;
    if (!CooksStaticMeshPolyte(*context.profile, input.settings)) {
        return Result<void>::Success();
    }

    if (input.settings.shapePreservation == VirtualGeometryShapePreservation::Voxelize) {
        Log::Info(LogPolyteCook,
                  "Voxel shape preservation is not available yet, {Path} keeps its area instead",
                  context.entry->path.View());
    }

    ReferencedMeshInput source;
    if (auto resolved = ResolveReferencedMesh(context, names, input.profileName, input.mesh,
                                              input.mesh, ReferencedMeshLod::Own, source);
        !resolved) {
        return resolved;
    }

    Allocator& allocator = *context.allocator;
    NuggetCacheGetResult got(allocator);
    ContentHash key{};
    CookedPolyte cooked(allocator);
    bool hit = false;
    if (context.nuggets != nullptr) {
        auto localKey = PolyteKey(context, input, source);
        if (!localKey) {
            return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
        }

        if (auto found = FindNugget(context, NuggetBucketPolyte, localKey.Value(), key, got);
            !found) {
            return found;
        }

        if (got.status == NuggetStatus::Hit) {
            auto accepted = AcceptPolyte(got, static_cast<uint32>(input.sections.Size()), cooked);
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
        if (auto made = BuildPolyte(context, names, input, source, built); !made) {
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

        if (context.nuggets != nullptr && !hit) {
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

Result<void> StoreStaticMeshPolyte(const CookedPolyte& cooked, CookChainedBulkSource& bulk,
                                   StaticMeshPolyte& out) noexcept {
    out.Reset();
    if (!cooked.IsPresent()) {
        return Result<void>::Success();
    }

    const StaticMeshPolyte& shape = cooked.shape;
    out.positionPrecision = shape.positionPrecision;
    out.normalBits = shape.normalBits;
    out.tangentBits = shape.tangentBits;
    out.texCoordChannels = shape.texCoordChannels;
    out.colors = shape.colors;
    out.sectionCount = shape.sectionCount;
    out.rootPageCount = shape.rootPageCount;
    out.partCount = shape.partCount;
    out.groupCount = shape.groupCount;
    out.dependencyCount = shape.dependencyCount;
    out.parentCount = shape.parentCount;
    out.nodeCount = shape.nodeCount;
    out.hierarchyDepth = shape.hierarchyDepth;
    out.clusterCount = shape.clusterCount;
    out.triangleCount = shape.triangleCount;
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
