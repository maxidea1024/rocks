#include "StaticMeshCookDistanceField.h"

#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/InitializerList.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Math/MathUtility.h>
#include <Material/MaterialSurfaceSidesResolution.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshDistanceFieldValidation.h>
#include <Mesh/StaticMesh/StaticMeshLodGeometry.h>
#include <MeshTools/StaticMeshCook.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <Platform/Memory.h>

#include "MeshCookCommon.h"
#include "StaticMeshCookReference.h"

// 정적 메시 쿠킹의 거리장 단계다(StaticMeshCookDistanceField.h).
namespace rocks::mesh_cook {
namespace {

constexpr LogCategory LogDistanceFieldCook{"StaticMeshCook"};
// 너겟 머리의 형식 버전이다(배치가 바뀌면 올린다).
constexpr uint32 DistanceFieldHeaderVersion = 1;
// 이보다 오래 걸린 빌드를 로그에 남긴다.
constexpr uint64 DistanceFieldSlowBuildNs = 1'000'000'000;

// 섹션마다의 값이다(원래 메시의 쿠킹 LOD 0 섹션 번호로 찾는다).
struct DistanceFieldSectionValues {
    bool included = false;
    bool twoSided = false;
};

// 너겟에 담는 값이다.
struct CookedDistanceField {
    explicit CookedDistanceField(Allocator& allocator) noexcept : field(allocator) {
    }

    MeshDistanceFieldResult field;
    // 대체 메시에 원래 메시에 없는 섹션이 있었다(경고 — 적중에서도 같게 남긴다).
    bool sectionsSkipped = false;
};

// 메시에서 읽는 값이다(읽기 Borrow 밖에서 쓴다).
struct DistanceFieldMeshValues {
    explicit DistanceFieldMeshValues(Allocator& allocator) noexcept : materials(allocator) {
    }

    bool generate = false;
    ObjectHandle replacement{};
    // 쿠킹 LOD 0 섹션마다의 머티리얼이다(슬롯이 없거나 비었으면 null).
    Array<ObjectHandle> materials;
};

Result<void> ReadMeshValues(const CookContext& context, const DistanceFieldCookInput& input,
                            DistanceFieldMeshValues& out) noexcept {
    auto borrowed = context.registry->Resolve<StaticMesh>(context.access, input.mesh);
    if (!borrowed) {
        return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return CookFail(context, AssetDiagnosticCode::None, value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    out.generate = mesh.generateMeshDistanceField;
    out.replacement = mesh.distanceFieldReplacementMesh.Handle();
    if (auto reserved = out.materials.TryReserve(input.lod->sections.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (const MeshRenderSection& section : input.lod->sections) {
        const bool found = section.materialIndex < mesh.materialSlots.Size();
        (void)out.materials.TryPushBack(
            found ? mesh.materialSlots[section.materialIndex].material.Handle() : ObjectHandle{});
    }

    return Result<void>::Success();
}

// 섹션마다 거리장에 넣을지와 양면인지를 정한다. 그리지 않는 섹션도 뺀다.
Result<void> ResolveSectionValues(const CookContext& context, const DistanceFieldCookInput& input,
                                  Span<const ObjectHandle> materials,
                                  Array<DistanceFieldSectionValues>& out) noexcept {
    if (auto reserved = out.TryReserve(materials.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index = 0; index < materials.Size(); ++index) {
        // 머티리얼이 없으면 불투명·한 면이다.
        MaterialSurfaceSides sides;
        if (!materials[index].IsNull()) {
            auto resolved =
                ResolveMaterialSurfaceSides(*context.registry, context.access, materials[index]);
            if (!resolved) {
                auto id = OutermostPackageId(*context.registry, context.access, materials[index]);
                return ReferencedMeshFail(context, id ? id.Value() : AssetId{},
                                          AssetDiagnosticCode::MissingDependency, resolved.Error());
            }

            sides = resolved.Value();
        }

        const MeshRenderSection& section = input.lod->sections[index];
        DistanceFieldSectionValues values;
        values.included =
            section.affectDistanceFieldLighting && !section.disabled &&
            (sides.blendMode == BlendMode::Opaque || sides.blendMode == BlendMode::Masked);
        values.twoSided = sides.twoSided;
        (void)out.TryPushBack(values);
    }

    return Result<void>::Success();
}

void WriteStreamKey(NuggetKeyWriter& writer, const MeshRenderStream& stream) noexcept {
    writer.WriteU32(stream.vertexFormat);
    writer.WriteU64(stream.offset);
    writer.WriteU64(stream.byteSize);
}

Result<ContentHash> DistanceFieldKey(const CookContext& context,
                                     const DistanceFieldCookInput& input,
                                     const ReferencedMeshInput& replacement,
                                     Span<const DistanceFieldSectionValues> sections) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, StaticMeshDistanceFieldNuggetProcessorId,
                         context.nuggets->ProjectGeneration());
    writer.WriteU32(MeshDistanceFieldBuildVersion);
    writer.WriteBool(!replacement.mesh.IsNull());
    if (replacement.mesh.IsNull()) {
        // 쿠킹한 LOD 0 자체가 입력이다: 위치·index byte와 그 배치, 섹션 구간, 메시 상자.
        writer.WriteDigest(ContentHasher::Hash(input.lodBytes));
        writer.WriteU32(input.lod->vertexCount);
        WriteStreamKey(writer, input.lod->positions);
        WriteStreamKey(writer, input.lod->indices);
        writer.WriteU32(input.lod->indexFormat);
        const double box[] = {input.box.min.x, input.box.min.y, input.box.min.z,
                              input.box.max.x, input.box.max.y, input.box.max.z};
        for (const double component : box) {
            writer.WriteF64(component);
        }

        for (const MeshRenderSection& section : input.lod->sections) {
            writer.WriteU32(section.firstIndex);
            writer.WriteU32(section.triangleCount);
        }
    } else {
        writer.WriteU32(StaticMeshBuildVersion);
        writer.WriteU32(MeshMikkTSpacePatchVersion);
        writer.WriteU32(MeshBuildThresholdVersion);
        writer.WriteDigest(replacement.key);
    }

    writer.WriteList(sections.Size());
    for (const DistanceFieldSectionValues& section : sections) {
        writer.WriteBool(section.included);
        writer.WriteBool(section.twoSided);
    }

    writer.WriteBool(input.build->generateDistanceFieldAsIfTwoSided);
    writer.WriteF32(input.build->distanceFieldResolutionScale);
    const MeshDistanceFieldSettings& settings = context.profile->meshDistanceFields;
    writer.WriteU32(settings.maxMeshResolution);
    writer.WriteF32(settings.voxelDensity);
    return writer.Finish();
}

// 머리: 버전, 뺀 섹션이 있었는지, 거의 양면인지, 상자 6 double, mip 수, mip마다 크기 셋과 brick
// 수다.
Result<void> WriteDistanceFieldHeader(const CookedDistanceField& cooked,
                                      Array<uint8>& out) noexcept {
    out.Clear();
    ByteWriter writer(out);
    writer.WriteU32LE(DistanceFieldHeaderVersion);
    writer.WriteU8(cooked.sectionsSkipped ? 1 : 0);
    writer.WriteU8(cooked.field.mostlyTwoSided ? 1 : 0);
    const Box<double>& bounds = cooked.field.bounds;
    for (const Vec3d& corner : {bounds.min, bounds.max}) {
        PutF64(writer, corner.x);
        PutF64(writer, corner.y);
        PutF64(writer, corner.z);
    }

    writer.WriteU32LE(static_cast<uint32>(cooked.field.mips.Size()));
    for (const MeshDistanceFieldMipData& mip : cooked.field.mips) {
        writer.WriteU32LE(mip.brickCountX);
        writer.WriteU32LE(mip.brickCountY);
        writer.WriteU32LE(mip.brickCountZ);
        writer.WriteU32LE(mip.brickCount);
    }

    return writer.Status();
}

bool ReadHeaderFlag(ByteReader& reader, bool& valid) noexcept {
    const uint8 value = reader.ReadU8();
    valid = valid && value <= 1;
    return value != 0;
}

// 적중 값을 받아들일 수 있으면 cooked에 채운다(아니면 거짓). 오류는 할당 실패뿐이다.
Result<bool> AcceptDistanceField(const NuggetCacheGetResult& got,
                                 CookedDistanceField& cooked) noexcept {
    Allocator& allocator = cooked.field.mips.GetAllocator();
    if (got.values.IsEmpty() || got.values[0].id != NuggetSccValueId(0, 0)) {
        return Result<bool>::Success(false);
    }

    ByteReader reader(got.values[0].bytes.View());
    bool valid = reader.ReadU32LE() == DistanceFieldHeaderVersion;
    cooked.sectionsSkipped = ReadHeaderFlag(reader, valid);
    // 로드 검증을 그대로 쓰도록 쿠킹 데이터 모양으로 읽는다.
    StaticMeshDistanceField shape(allocator);
    shape.mostlyTwoSided = ReadHeaderFlag(reader, valid);
    for (Vec3d* corner : {&shape.bounds.min, &shape.bounds.max}) {
        corner->x = reader.ReadF64LE();
        corner->y = reader.ReadF64LE();
        corner->z = reader.ReadF64LE();
    }

    const uint32 mips = reader.ReadU32LE();
    if (!valid || reader.Failed() || (mips != 0 && mips != MeshDistanceFieldMips) ||
        got.values.Size() != 1 + usize{mips}) {
        return Result<bool>::Success(false);
    }

    for (uint32 index = 0; index < mips; ++index) {
        const NuggetValue& value = got.values[index + 1];
        StaticMeshDistanceFieldMip mip;
        mip.brickCountX = reader.ReadU32LE();
        mip.brickCountY = reader.ReadU32LE();
        mip.brickCountZ = reader.ReadU32LE();
        mip.brickCount = reader.ReadU32LE();
        mip.data.bulkId = PendingBulkId;
        mip.data.rawBytes = value.bytes.Size();
        if (value.id != NuggetSccValueId(0, index + 1)) {
            return Result<bool>::Success(false);
        }

        if (auto pushed = shape.mips.TryPushBack(mip); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    if (reader.Failed() || reader.Remaining() != 0 || !ValidateStaticMeshDistanceField(shape)) {
        return Result<bool>::Success(false);
    }

    for (uint32 index = 0; index < mips; ++index) {
        if (!ValidateMeshDistanceFieldMipData(shape.mips[index], index,
                                              got.values[index + 1].bytes.View())) {
            return Result<bool>::Success(false);
        }
    }

    cooked.field.bounds = shape.bounds;
    cooked.field.mostlyTwoSided = shape.mostlyTwoSided;
    for (uint32 index = 0; index < mips; ++index) {
        const StaticMeshDistanceFieldMip& source = shape.mips[index];
        MeshDistanceFieldMipData mip(allocator);
        mip.brickCountX = source.brickCountX;
        mip.brickCountY = source.brickCountY;
        mip.brickCountZ = source.brickCountZ;
        mip.brickCount = source.brickCount;
        if (auto copied = mip.bytes.TryAppend(got.values[index + 1].bytes.View()); !copied) {
            return Result<bool>::Failure(copied.Error());
        }

        if (auto pushed = cooked.field.mips.TryPushBack(Move(mip)); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }

    return Result<bool>::Success(true);
}

bool SameDistanceField(const NuggetCacheGetResult& got, Span<const uint8> header,
                       const CookedDistanceField& built) noexcept {
    const auto same = [](Span<const uint8> left, Span<const uint8> right) noexcept {
        return left.Size() == right.Size() &&
               platform::MemoryEquals(left.Data(), right.Data(), left.Size());
    };
    if (got.values.Size() != built.field.mips.Size() + 1 ||
        !same(got.values[0].bytes.View(), header)) {
        return false;
    }

    for (usize index = 0; index < built.field.mips.Size(); ++index) {
        if (!same(got.values[index + 1].bytes.View(), built.field.mips[index].bytes.View())) {
            return false;
        }
    }

    return true;
}

// 느린 빌드를 로그에 남긴다(UE도 1초를 넘으면 남긴다).
void LogSlowBuild(const CookContext& context, const MeshDistanceFieldResult& field,
                  uint32 triangles, uint64 elapsedNs) noexcept {
    if (elapsedNs <= DistanceFieldSlowBuildNs || !field.IsPresent()) {
        return;
    }

    uint64 bytes = 0;
    for (const MeshDistanceFieldMipData& mip : field.mips) {
        bytes += mip.bytes.Size();
    }

    const MeshDistanceFieldMipData& finest = field.mips[0];
    Log::Info(LogDistanceFieldCook,
              "Built the distance field of {Path} in {Milliseconds} ms ({X}x{Y}x{Z} bricks, "
              "{Bricks} stored, {Bytes} bytes, {Triangles} triangles)",
              context.entry->path.View(), elapsedNs / 1'000'000, finest.brickCountX,
              finest.brickCountY, finest.brickCountZ, finest.brickCount, bytes, triangles);
}

Result<void> BuildDistanceField(CookContext& context, NamePool& names,
                                const DistanceFieldCookInput& input,
                                const ReferencedMeshInput& replacement,
                                Span<const DistanceFieldSectionValues> values,
                                CookedDistanceField& out) noexcept {
    Allocator& allocator = *context.allocator;
    const uint64 started = platform::MonotonicNanoseconds();
    StaticMeshRenderLod replacedLod(allocator);
    Array<uint8> replacedBytes(allocator);
    const StaticMeshRenderLod* lod = input.lod;
    Span<const uint8> bytes = input.lodBytes;
    Box<double> box = input.box;
    if (!replacement.mesh.IsNull()) {
        MeshBuildBounds bounds;
        if (auto built =
                BuildReferencedMesh(context, names, replacement, MeshColorFormat::Bgra8Unorm,
                                    replacedLod, replacedBytes, bounds);
            !built) {
            return built;
        }

        lod = &replacedLod;
        bytes = replacedBytes.View();
        box = Box<double>(bounds.boxMin, bounds.boxMax);
    }

    Array<Vec3> positions(allocator);
    Array<uint32> indices(allocator);
    if (auto read = ReadStaticMeshLodGeometry(*lod, bytes, positions, indices); !read) {
        return CookFail(context, AssetDiagnosticCode::None, read.Error());
    }

    // 대체 메시의 섹션은 원래 메시의 같은 번호 섹션 값을 쓰고, 그런 섹션이 없으면 뺀다.
    Array<MeshDistanceFieldSection> sections(allocator);
    if (auto reserved = sections.TryReserve(lod->sections.Size()); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    uint32 triangles = 0;
    for (usize index = 0; index < lod->sections.Size(); ++index) {
        if (index >= values.Size()) {
            out.sectionsSkipped = true;
            break;
        }

        MeshDistanceFieldSection section;
        section.firstIndex = lod->sections[index].firstIndex;
        section.triangleCount = lod->sections[index].triangleCount;
        section.included = values[index].included;
        section.twoSided = values[index].twoSided;
        triangles += section.included ? section.triangleCount : 0;
        (void)sections.TryPushBack(section);
    }

    const MeshDistanceFieldSettings& settings = context.profile->meshDistanceFields;
    MeshDistanceFieldInput build;
    build.positions = positions.View();
    build.indices = indices.View();
    build.sections = sections.View();
    build.bounds = box;
    build.resolutionScale = input.build->distanceFieldResolutionScale;
    build.asIfTwoSided = input.build->generateDistanceFieldAsIfTwoSided;
    build.maxMeshResolution = settings.maxMeshResolution;
    build.voxelDensity = settings.voxelDensity;
    // worker와 나눠도 결과 byte는 같다(키에 넣지 않는다).
    if (context.scheduler != nullptr && context.scratch != nullptr) {
        build.scheduler = context.scheduler;
        build.scratch = context.scratch;
    }

    if (auto built = BuildMeshDistanceField(build, out.field); !built) {
        return CookFail(context, AssetDiagnosticCode::None, built.Error());
    }

    LogSlowBuild(context, out.field, triangles, platform::MonotonicNanoseconds() - started);
    return Result<void>::Success();
}

// 만든 값을 너겟에 넣는다. 쓰기에 쓸 byte라 옮기지 않고 복사한다.
Result<void> PutDistanceField(const CookContext& context, const ContentHash& key,
                              Array<uint8>&& header,
                              const MeshDistanceFieldResult& field) noexcept {
    Allocator& allocator = *context.allocator;
    Array<NuggetValue> values(allocator);
    if (auto reserved = values.TryReserve(field.mips.Size() + 1); !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    NuggetValue head(allocator);
    head.id = NuggetSccValueId(0, 0);
    head.bytes = Move(header);
    (void)values.TryPushBack(Move(head));
    for (usize index = 0; index < field.mips.Size(); ++index) {
        NuggetValue part(allocator);
        part.id = NuggetSccValueId(0, static_cast<uint32>(index + 1));
        if (auto copied = part.bytes.TryAppend(field.mips[index].bytes.View()); !copied) {
            return CookFail(context, AssetDiagnosticCode::None, copied.Error());
        }

        (void)values.TryPushBack(Move(part));
    }

    return PutNuggets(context, key, context.entry->id, values.View(),
                      NuggetBucketMeshDistanceField);
}

} // namespace

Result<void> CookStaticMeshDistanceField(CookContext& context, NamePool& names,
                                         const DistanceFieldCookInput& input,
                                         MeshDistanceFieldResult& out, uint64& builds) noexcept {
    Allocator& allocator = *context.allocator;
    const float scale = input.build->distanceFieldResolutionScale;
    if (!StaticMeshProfileHasDevice(*context.profile) || !math::IsFinite(scale) ||
        !(scale > 0.0f)) {
        return Result<void>::Success();
    }

    DistanceFieldMeshValues mesh(allocator);
    if (auto read = ReadMeshValues(context, input, mesh); !read) {
        return read;
    }

    if (!mesh.generate && !context.profile->meshDistanceFields.generate) {
        return Result<void>::Success();
    }

    Array<DistanceFieldSectionValues> sections(allocator);
    if (auto resolved = ResolveSectionValues(context, input, mesh.materials.View(), sections);
        !resolved) {
        return resolved;
    }

    ReferencedMeshInput replacement;
    if (auto resolved =
            ResolveReferencedMesh(context, names, input.profileName, input.mesh, mesh.replacement,
                                  ReferencedMeshLod::First, replacement);
        !resolved) {
        return resolved;
    }

    NuggetCache* nuggets = context.nuggets;
    const AssetId assetId = context.entry->id;
    ContentHash sccKey{};
    NuggetCacheGetResult got(allocator);
    CookedDistanceField cooked(allocator);
    bool hit = false;
    if (nuggets != nullptr) {
        auto localKey = DistanceFieldKey(context, input, replacement, sections.View());
        if (!localKey) {
            return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
        }

        const NuggetSccMember member{assetId, localKey.Value()};
        auto key = NuggetSccKey(allocator, Span<const NuggetSccMember>(&member, 1), {});
        if (!key) {
            return CookFail(context, AssetDiagnosticCode::None, key.Error());
        }

        sccKey = key.Value();
        got = nuggets->GetSccMember(NuggetBucketMeshDistanceField, sccKey, assetId);
        if (got.failed && nuggets->IsRequired()) {
            return CookFail(context, AssetDiagnosticCode::None,
                            got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
        }

        if (got.status == NuggetStatus::Hit) {
            auto accepted = AcceptDistanceField(got, cooked);
            if (!accepted) {
                return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
            }

            hit = accepted.Value();
            if (!hit) {
                auto rejected = nuggets->Reject(NuggetBucketMeshDistanceField, sccKey, got.digest);
                if (!rejected && nuggets->IsRequired()) {
                    return CookFail(context, AssetDiagnosticCode::None, rejected.Error());
                }
            }
        }
    }

    if (!hit || context.verifyNuggets) {
        CookedDistanceField built(allocator);
        ++builds;
        if (auto made =
                BuildDistanceField(context, names, input, replacement, sections.View(), built);
            !made) {
            return made;
        }

        Array<uint8> header(allocator);
        if (auto written = WriteDistanceFieldHeader(built, header); !written) {
            return CookFail(context, AssetDiagnosticCode::None, written.Error());
        }

        if (hit && !SameDistanceField(got, header.View(), built)) {
            return CookFail(context, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }

        if (nuggets != nullptr && !hit) {
            if (auto put = PutDistanceField(context, sccKey, Move(header), built.field); !put) {
                return put;
            }
        }

        cooked = Move(built);
    }

    if (cooked.sectionsSkipped) {
        if (auto warned = CookWarn(context, AssetDiagnosticCode::InvalidSetting,
                                   StaticMeshDistanceFieldSectionWarningSetting);
            !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    out = Move(cooked.field);
    return Result<void>::Success();
}

Result<void> StoreStaticMeshDistanceField(const MeshDistanceFieldResult& field,
                                          CookChainedBulkSource& bulk,
                                          StaticMeshDistanceField& out) noexcept {
    out.Reset();
    if (auto reserved = out.mips.TryReserve(field.mips.Size()); !reserved) {
        return reserved;
    }

    // 가장 거친 mip은 메시와 함께 읽고, 나머지는 렌더러가 따로 스트리밍한다(Renderer 37.5b절).
    for (const MeshDistanceFieldMipData& source : field.mips) {
        const bool coarsest = &source == &field.mips.Last();
        auto added = bulk.Add(source.bytes.View(), coarsest ? PackageBulkPlacement::Package
                                                            : PackageBulkPlacement::Sidecar);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        StaticMeshDistanceFieldMip mip;
        mip.brickCountX = source.brickCountX;
        mip.brickCountY = source.brickCountY;
        mip.brickCountZ = source.brickCountZ;
        mip.brickCount = source.brickCount;
        mip.data = added.Value();
        (void)out.mips.TryPushBack(mip);
    }

    out.bounds = field.bounds;
    out.mostlyTwoSided = field.mostlyTwoSided;
    return Result<void>::Success();
}

} // namespace rocks::mesh_cook
