#include <MeshTools/StaticMeshCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <MeshTools/CookedShapeFormatKey.h>
#include <MeshTools/StaticMeshAreaSamplingBuild.h>
#include <MeshTools/StaticMeshLightmapRules.h>
#include <MeshTools/StaticMeshLodAdjustment.h>
#include <MeshTools/StaticMeshLodGroup.h>
#include <MeshTools/StaticMeshReduction.h>
#include <MeshTools/StaticMeshVertexOrder.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsShapeCook.h>
#include <Platform/Memory.h>

#include "CookPhysicsSettings.h"
#include "MeshBuildInternal.h"
#include "MeshBuildSettingsKey.h"
#include "MeshCookCommon.h"
#include "MeshCookVersions.h"
#include "MeshUvDensityCook.h"
#include "StaticMeshCookAssembly.h"
#include "StaticMeshCookCards.h"
#include "StaticMeshCookDistanceField.h"
#include "StaticMeshCookPolyte.h"
#include "StaticMeshCookReference.h"
#include "StaticMeshLodBuild.h"
#include "StaticMeshLodInputs.h"

// 정적 메시 쿠킹 처리기다(Docs/Design/MeshAnimationAssets 5.5.2절 — MA2b2).
namespace rocks {
namespace {

using mesh_cook::CookFail;
using mesh_cook::InputData;
using mesh_cook::LodInput;
using mesh_cook::PendingBulkId;
using mesh_cook::ReferencedMeshInput;
using mesh_cook::SelectLodInputs;

// 정적 메시 쿠킹 설정 로그 범주다(문구는 영어).
constexpr LogCategory LogStaticMeshCook{"StaticMeshCook"};
// 삼각형 하나가 UV 채널마다 쓰는 byte 수다(모서리 셋의 float 둘).
constexpr uint64 TriangleUvBytes = 3 * 2 * sizeof(float);
// 머리의 고정부(버전·LOD 수·bounds·경고 수)다(나머지는 MeshCookCommon.h 단계가 본다).
constexpr usize HeaderFixedBytes = 4 + 4 + mesh_cook::HeaderBoundsBytes + 4;
// convex 하나의 물리 쿠킹 입력이다(PhysicsModule 7.1.30절 PH6e3b — 점·index bulk와 원소
// transform).
struct ConvexInput {
    BulkDataRef vertices;
    BulkDataRef indices;
    Transform transform;
};

// 지역 키다(5.5.2절 10 — 머리, TypeId, 버전들, 색 형식·장치, 쿠킹 LOD마다 원본 정체성·유효 설정·
// 슬롯 이름·섹션 정보). mesh는 읽기 Borrow 안의 객체다.
// 물리 쿠킹 형상 입력(7.1.30절 PH6e3b — 물리 형식 필드 전부, convex마다 bulk 정체성·transform bit,
// lodForCollision, complex 삼각형을 쓰는지, complex 충돌 메시 키 조각)도 든다. displacement는 민
// 대체 메시에서 뒤 LOD나 충돌 삼각형을 만들 때와 조립 메시일 때만 준다.
Result<ContentHash> LocalKey(const CookContext& context, NamePool& names, const StaticMesh& mesh,
                             Span<const LodInput> inputs, Span<const StringView> slots,
                             MeshColorFormat color, bool device, Span<const ConvexInput> convexes,
                             bool complexTriangles, const ReferencedMeshInput& complex,
                             const PhysicsSettings& physics,
                             Span<const mesh_cook::MeshDisplacementSource> displacement,
                             const mesh_cook::MeshAssemblyInput& assembly) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, StaticMeshNuggetProcessorId, context.nuggets->ProjectGeneration());
    writer.WriteGuid(TypeIdOf<StaticMesh>());
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(MeshLightmapUvLayoutVersion);
    writer.WriteU32(StaticMeshVertexOrderVersion);
    writer.WriteU32(static_cast<uint32>(color));
    writer.WriteBool(device);
    writer.WriteList(slots.Size());
    for (StringView slot : slots) {
        writer.WriteString(slot);
    }

    writer.WriteList(inputs.Size());
    for (const LodInput& input : inputs) {
        writer.WriteBool(input.baked);
        if (auto written = input.empty
                               ? Result<void>::Success()
                               : mesh_cook::WriteSourceKey(writer, names, InputData(mesh, input));
            !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        if (auto written = mesh_cook::WriteBuildSettingsKey(
                *context.registry, context.access, *context.allocator, writer, input.build);
            !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        mesh_cook::WriteSectionKey(writer, mesh.sectionInfo.View(), input.sectionLod,
                                   mesh_cook::InputGroupCount(mesh, input));
        mesh_cook::WriteReductionKey(writer, input);
    }

    WriteCookedShapeFormatKey(writer, physics);
    writer.WriteI64(mesh.lodForCollision);
    writer.WriteBool(complexTriangles);
    writer.WriteBool(mesh.supportPhysicalMaterialMasks || physics.supportUvFromHitResults);
    // complex 충돌 메시(7.1.30절 PH6e5a — 없으면 표지만).
    writer.WriteBool(!complex.mesh.IsNull());
    if (!complex.mesh.IsNull()) {
        writer.WriteDigest(complex.key);
    }

    writer.WriteList(convexes.Size());
    for (const ConvexInput& convex : convexes) {
        writer.WriteU64(convex.vertices.rawBytes);
        writer.WriteDigest(convex.vertices.hash);
        writer.WriteU64(convex.indices.rawBytes);
        writer.WriteDigest(convex.indices.hash);
        const Transform& transform = convex.transform;
        const double values[] = {transform.translation.x, transform.translation.y,
                                 transform.translation.z, transform.rotation.x,
                                 transform.rotation.y,    transform.rotation.z,
                                 transform.rotation.w,    transform.scale.x,
                                 transform.scale.y,       transform.scale.z};
        for (const double value : values) {
            writer.WriteF64(value);
        }
    }

    if (!displacement.IsEmpty() || !assembly.IsEmpty()) {
        mesh_cook::WriteStaticMeshShapeKey(writer, mesh.virtualGeometry, displacement, assembly);
    }

    if (!displacement.IsEmpty()) {
        writer.WriteU32(mesh_cook::ReferencedMeshVersion);
    }

    return writer.Finish();
}

// 쿠킹 LOD 하나의 결과다(빌드·패킹 또는 적중 값 — bytes는 data 덩어리).
struct CookedLod {
    explicit CookedLod(Allocator& allocator) noexcept : lod(allocator), bytes(allocator) {
    }

    StaticMeshRenderLod lod;
    Array<uint8> bytes;
    // 축소가 만든 오차(cm)다(자동 화면 크기 — 5.5.2절 8).
    float maxDeviation = 0.0f;
};

// 쿠킹 결과 전체다.
struct CookedMesh {
    explicit CookedMesh(Allocator& allocator) noexcept
        : allocator(&allocator), lods(allocator), warnings(allocator), convexShapes(allocator),
          triangleShape(allocator), triangleSlots(allocator), triangleUvs(allocator) {
    }

    Allocator* allocator;
    Array<CookedLod> lods;
    Box<double> box{};
    double sphereRadius = 0.0;
    Array<MeshCookWarning> warnings;
    // 물리 쿠킹 형상 byte다(7.1.30절 PH6e3b — convex마다(빈 것 = 쿠킹 못 함), 충돌 삼각형(빈 것 =
    // 없음)).
    Array<Array<uint8>> convexShapes;
    Array<uint8> triangleShape;
    // 쿠킹 삼각형의 압축 재질 번호 → 머티리얼 슬롯 표다(7.1.32절 PH7b2b).
    Array<uint16> triangleSlots;
    // 삼각형마다 모서리 UV의 byte와 채널 수다(14.6절). 마스크를 쓰지 않는 메시면 빈다.
    Array<uint8> triangleUvs;
    uint32 triangleUvChannels = 0;
    // 충돌 삼각형이 있어야 했는지다(삼각형 경고 — 머리에 실린다).
    bool trianglesExpected = false;
};

// 충돌 LOD(쿠킹 형식으로 패킹한 byte)의 삼각형을 쿠킹해 out에 둔다(7.1.30절 PH6e3b — 이 메시
// LOD와 complex 충돌 메시 LOD가 같이 쓴다). 충돌 삼각형이 없으면 아무것도 하지 않는다. 실행 중과
// 같은 거부(InvalidArgument)는 빈 형상(경고는 경고 단계), 그 밖은 오류다(일시 오류를 너겟에 굳히지
// 않는다). keepUvs면 삼각형의 모서리 UV도 둔다(14.6절). 오류: 할당·쿠킹 오류.
Result<void> CookCollisionTriangles(const StaticMeshRenderLod& lod, Span<const uint8> bytes,
                                    const PhysicsSettings& settings, bool keepUvs,
                                    Allocator& allocator, CookedMesh& out) noexcept {
    if (StaticMeshCollisionTriangleCount(lod) == 0) {
        return Result<void>::Success();
    }

    out.trianglesExpected = true;
    Array<Vec3d> vertices(allocator);
    Array<uint32> indices(allocator);
    Array<uint16> slots(allocator);
    Array<Vec2> uvs(allocator);
    if (auto extracted = ExtractStaticMeshCollisionTriangles(lod, bytes, vertices, indices, &slots,
                                                             keepUvs ? &uvs : nullptr);
        !extracted) {
        return extracted;
    }

    CookedShape shape(allocator);
    auto made =
        CookTriangleMeshShape(vertices.View(), indices.View(), settings, shape, slots.View());
    if (made) {
        out.triangleShape = Move(shape.bytes);
        out.triangleSlots = Move(shape.materialSlots);
        // UV가 없는 메시는 채널도 없다.
        out.triangleUvChannels = uvs.IsEmpty() ? 0 : StaticMeshRenderLodTexCoordCount(lod);
        return EncodeTriangleUvs(uvs.View(), out.triangleUvs);
    }

    return made.Error() == ErrorCode::InvalidArgument ? Result<void>::Success()
                                                      : Result<void>::Failure(made.Error());
}

// 머리의 물리 크기다.
Result<void> PhysicsSizes(const CookedMesh& cooked, StaticMeshNuggetPhysics& out) noexcept {
    out.convexBytes.Clear();
    if (auto reserved = out.convexBytes.TryReserve(cooked.convexShapes.Size()); !reserved) {
        return reserved;
    }

    for (const Array<uint8>& shape : cooked.convexShapes) {
        (void)out.convexBytes.TryPushBack(shape.Size());
    }

    out.triangleBytes = cooked.triangleShape.Size();
    out.trianglesExpected = cooked.trianglesExpected;
    out.triangleUvBytes = cooked.triangleUvs.Size();
    out.triangleUvChannels = cooked.triangleUvChannels;
    out.triangleSlots.Clear();
    return out.triangleSlots.TryAppend(cooked.triangleSlots.View());
}

// 메시 객체 renderData와 같은 모양의 값(머리 쓰기·검증용 — data는 크기만)을 만든다.
Result<void> ShapeOf(const CookedMesh& cooked, StaticMeshRenderData& out) noexcept {
    out.lods.Clear();
    if (auto reserved = out.lods.TryReserve(cooked.lods.Size()); !reserved) {
        return reserved;
    }

    for (const CookedLod& source : cooked.lods) {
        StaticMeshRenderLod lod(*cooked.allocator);
        lod.vertexCount = source.lod.vertexCount;
        lod.data.rawBytes = source.lod.data.rawBytes;
        lod.data.bulkId = source.lod.data.bulkId;
        lod.positions = source.lod.positions;
        lod.tangentBasis = source.lod.tangentBasis;
        lod.colors = source.lod.colors;
        lod.indexFormat = source.lod.indexFormat;
        lod.indices = source.lod.indices;
        lod.clusters = source.lod.clusters;
        if (auto copied = lod.texCoords.TryAppend(source.lod.texCoords.View()); !copied) {
            return copied;
        }

        if (auto copied = lod.sections.TryAppend(source.lod.sections.View()); !copied) {
            return copied;
        }

        (void)out.lods.TryPushBack(Move(lod));
    }

    out.box = cooked.box;
    out.sphereRadius = cooked.sphereRadius;
    return Result<void>::Success();
}

// 머리에 쓸 LOD마다의 축소 오차다.
Result<void> DeviationsOf(const CookedMesh& cooked, Array<float>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(cooked.lods.Size()); !reserved) {
        return reserved;
    }

    for (const CookedLod& lod : cooked.lods) {
        (void)out.TryPushBack(lod.maxDeviation);
    }

    return Result<void>::Success();
}

// 장치 없는 프로파일: stream·data를 비운다(섹션·정점 수·bounds는 남는다 — 5.5.2절 3).
void StripStreams(StaticMeshRenderLod& lod) noexcept {
    lod.data = BulkDataRef{};
    lod.positions = MeshRenderStream{};
    lod.tangentBasis = MeshRenderStream{};
    lod.colors = MeshRenderStream{};
    lod.indices = MeshRenderStream{};
    lod.clusters = MeshRenderStream{};
    lod.indexFormat = 0;
    lod.texCoords.Clear();
}

// 적중 값을 받아들일 수 있으면 cooked에 채운다(5.5.2절 10 — 아니면 false). 오류는 할당 실패뿐이다.
// 물리 부분(7.1.30절 PH6e3b)은 LOD 값 뒤 0이 아닌 크기만 convex 순서, 삼각형, 삼각형 UV 순이고
// convex 수가 convexCount여야 한다.
Result<bool> AcceptHit(const NuggetCacheGetResult& got, usize lodCount, bool device,
                       usize convexCount, Allocator& allocator, CookedMesh& cooked) noexcept {
    if (got.values.IsEmpty() || got.values[0].id != NuggetSccValueId(0, 0)) {
        return Result<bool>::Success(false);
    }

    StaticMeshRenderData shape(allocator);
    Array<float> deviations(allocator);
    Array<MeshCookWarning> warnings(allocator);
    StaticMeshNuggetPhysics physics(allocator);
    if (auto read = ReadStaticMeshNuggetHeader(got.values[0].bytes.View(), shape, deviations,
                                               warnings, physics);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    usize physicsParts =
        (physics.triangleBytes != 0 ? 1u : 0u) + (physics.triangleUvBytes != 0 ? 1u : 0u);
    for (const uint64 bytes : physics.convexBytes) {
        physicsParts += bytes != 0 ? 1 : 0;
    }

    const usize lodParts = device ? lodCount : 0;
    if (shape.lods.Size() != lodCount || physics.convexBytes.Size() != convexCount ||
        got.values.Size() != 1 + lodParts + physicsParts) {
        return Result<bool>::Success(false);
    }

    // 물리 부분의 id·크기다(LOD 값 뒤 차례 — 0인 크기는 부분이 없다).
    usize next = 1 + lodParts;
    const auto physicsPart = [&](uint64 bytes) noexcept -> const NuggetValue* {
        if (bytes == 0) {
            return nullptr;
        }

        const NuggetValue& value = got.values[next];
        const bool fits = value.id == NuggetSccValueId(0, static_cast<uint32>(next)) &&
                          value.bytes.Size() == bytes;
        ++next;
        return fits ? &value : nullptr;
    };

    Array<Array<uint8>> convexShapes(allocator);
    if (auto reserved = convexShapes.TryReserve(convexCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (const uint64 bytes : physics.convexBytes) {
        Array<uint8> shapeBytes(allocator);
        const NuggetValue* value = physicsPart(bytes);
        if (bytes != 0 && value == nullptr) {
            return Result<bool>::Success(false);
        }

        if (value != nullptr) {
            if (auto copied = shapeBytes.TryAppend(value->bytes.View()); !copied) {
                return Result<bool>::Failure(copied.Error());
            }
        }

        (void)convexShapes.TryPushBack(Move(shapeBytes));
    }

    Array<uint8> triangleShape(allocator);
    const NuggetValue* triangleValue = physicsPart(physics.triangleBytes);
    if (physics.triangleBytes != 0 && triangleValue == nullptr) {
        return Result<bool>::Success(false);
    }

    if (triangleValue != nullptr) {
        if (auto copied = triangleShape.TryAppend(triangleValue->bytes.View()); !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    Array<uint8> triangleUvs(allocator);
    const NuggetValue* uvValue = physicsPart(physics.triangleUvBytes);
    if (physics.triangleUvBytes != 0 && uvValue == nullptr) {
        return Result<bool>::Success(false);
    }

    if (uvValue != nullptr) {
        if (auto copied = triangleUvs.TryAppend(uvValue->bytes.View()); !copied) {
            return Result<bool>::Failure(copied.Error());
        }
    }

    for (usize index = 0; device && index < lodCount; ++index) {
        StaticMeshRenderLod& lod = shape.lods[index];
        const NuggetValue& value = got.values[index + 1];
        if (value.id != NuggetSccValueId(0, static_cast<uint32>(index + 1)) ||
            value.bytes.Size() != lod.data.rawBytes) {
            return Result<bool>::Success(false);
        }

        // 검증이 data를 "있음"으로 보게 임시 id를 둔다(채우기가 실제 ref로 바꾼다).
        lod.data.bulkId = PendingBulkId;
    }

    if (!ValidateStaticMeshRenderData(shape)) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; device && index < lodCount; ++index) {
        if (!ValidateStaticMeshIndices(shape.lods[index], static_cast<uint32>(index),
                                       got.values[index + 1].bytes.View())) {
            return Result<bool>::Success(false);
        }
    }

    cooked.lods.Clear();
    if (auto reserved = cooked.lods.TryReserve(lodCount); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    for (usize index = 0; index < lodCount; ++index) {
        CookedLod lod(allocator);
        lod.lod = Move(shape.lods[index]);
        lod.maxDeviation = deviations[index];
        if (device) {
            if (auto copied = lod.bytes.TryAppend(got.values[index + 1].bytes.View()); !copied) {
                return Result<bool>::Failure(copied.Error());
            }
        }

        (void)cooked.lods.TryPushBack(Move(lod));
    }

    cooked.box = shape.box;
    cooked.sphereRadius = shape.sphereRadius;
    cooked.warnings = Move(warnings);
    cooked.convexShapes = Move(convexShapes);
    cooked.triangleShape = Move(triangleShape);
    cooked.trianglesExpected = physics.trianglesExpected;
    cooked.triangleSlots = Move(physics.triangleSlots);
    cooked.triangleUvs = Move(triangleUvs);
    cooked.triangleUvChannels = physics.triangleUvChannels;
    return Result<bool>::Success(true);
}

bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

// 두 결과가 같은지다(verify — 머리 byte, LOD byte, 물리 쿠킹 형상 byte).
bool SameCooked(Span<const uint8> leftHeader, const CookedMesh& left, Span<const uint8> rightHeader,
                const CookedMesh& right) noexcept {
    if (leftHeader.Size() != rightHeader.Size() || left.lods.Size() != right.lods.Size() ||
        !platform::MemoryEquals(leftHeader.Data(), rightHeader.Data(), leftHeader.Size())) {
        return false;
    }

    for (usize index = 0; index < left.lods.Size(); ++index) {
        if (!SameBytes(left.lods[index].bytes.View(), right.lods[index].bytes.View())) {
            return false;
        }
    }

    if (left.convexShapes.Size() != right.convexShapes.Size() ||
        left.trianglesExpected != right.trianglesExpected ||
        !SameBytes(left.triangleShape.View(), right.triangleShape.View()) ||
        !SameBytes(left.triangleUvs.View(), right.triangleUvs.View()) ||
        left.triangleUvChannels != right.triangleUvChannels ||
        left.triangleSlots.Size() != right.triangleSlots.Size() ||
        !platform::MemoryEquals(left.triangleSlots.Data(), right.triangleSlots.Data(),
                                left.triangleSlots.Size() * sizeof(uint16))) {
        return false;
    }

    for (usize index = 0; index < left.convexShapes.Size(); ++index) {
        if (!SameBytes(left.convexShapes[index].View(), right.convexShapes[index].View())) {
            return false;
        }
    }

    return true;
}

// 에디터 객체의 원래 값이다(쓰기 뒤 되돌리기).
struct SavedFields {
    explicit SavedFields(Allocator& allocator) noexcept
        : minLod(allocator), numStreamedLods(allocator) {
    }

    // 덮어쓴 값의 표까지 옮겨 둔다. 표가 남으면 패키지 쓰기가 쿠킹 LOD 번호로 옮긴 값 대신 원본
    // LOD 번호의 값을 다시 고른다(PerPlatformResolver).
    PerPlatformInt32 minLod;
    PerPlatformInt32 numStreamedLods;
    int32 lodForCollision = 0;
    int32 lightMapResolution = 0;
    int32 lightMapCoordinateIndex = 0;
};

// 에디터 객체의 renderData·플랫폼 값을 되돌린다(할당하지 않는다). 에디터 패키지의 renderData는 늘
// 비어 있으므로(쿠킹 데이터 — 임포트가 비운다) 빈 값으로 되돌린다(텍스처 platformData와 같다).
// densities는 쓰는 동안 슬롯과 맞바꾼 원래 UV 밀도다.
Result<void> Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle handle, SavedFields& saved,
                     Span<MeshUvDensity> densities) noexcept {
    auto borrowed = registry.ResolveForWrite<StaticMesh>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    StaticMesh& mesh = *value.Value();
    StaticMeshRenderData empty(mesh.renderData.lods.GetAllocator());
    mesh.renderData = Move(empty);
    mesh.cookedCollision.Reset();
    mesh.distanceField.Reset();
    mesh.cards.Reset();
    mesh.polyte.Reset();
    mesh.minLod = Move(saved.minLod);
    mesh.numStreamedLods = Move(saved.numStreamedLods);
    mesh.lodForCollision = saved.lodForCollision;
    mesh.lightMapResolution = saved.lightMapResolution;
    mesh.lightMapCoordinateIndex = saved.lightMapCoordinateIndex;
    mesh_cook::SwapSlotUvDensities(mesh.materialSlots, densities);
    return Result<void>::Success();
}

} // namespace

Result<void> WriteStaticMeshNuggetHeader(const StaticMeshRenderData& renderData,
                                         Span<const float> maxDeviations,
                                         Span<const MeshCookWarning> warnings,
                                         const StaticMeshNuggetPhysics& physics,
                                         Array<uint8>& out) noexcept {
    out.Clear();
    if (renderData.lods.Size() > StaticMeshMaxLods ||
        maxDeviations.Size() != renderData.lods.Size() ||
        warnings.Size() > mesh_cook::HeaderMaxWarnings ||
        physics.convexBytes.Size() > CollisionMaxElements) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ByteWriter writer(out);
    writer.WriteU32LE(StaticMeshNuggetHeaderVersion);
    writer.WriteU32LE(static_cast<uint32>(renderData.lods.Size()));
    mesh_cook::PutHeaderBounds(writer, renderData.box, renderData.sphereRadius);
    mesh_cook::PutHeaderWarnings(writer, warnings);
    for (const float deviation : maxDeviations) {
        writer.WriteF32LE(deviation);
    }

    for (const StaticMeshRenderLod& lod : renderData.lods) {
        if (!mesh_cook::FitsHeaderLod(lod)) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        mesh_cook::PutHeaderLodStreams(writer, lod);
        mesh_cook::PutHeaderLodIndices(writer, lod);
        mesh_cook::PutHeaderStream(writer, lod.clusters);
    }

    writer.WriteU32LE(static_cast<uint32>(physics.convexBytes.Size()));
    for (const uint64 bytes : physics.convexBytes) {
        writer.WriteU64LE(bytes);
    }

    writer.WriteU64LE(physics.triangleBytes);
    writer.WriteU8(physics.trianglesExpected ? 1 : 0);
    writer.WriteU32LE(static_cast<uint32>(physics.triangleSlots.Size()));
    for (const uint16 slot : physics.triangleSlots) {
        writer.WriteU16LE(slot);
    }

    writer.WriteU64LE(physics.triangleUvBytes);
    writer.WriteU32LE(physics.triangleUvChannels);
    return writer.Status();
}

Result<void> ReadStaticMeshNuggetHeader(Span<const uint8> bytes, StaticMeshRenderData& out,
                                        Array<float>& maxDeviations,
                                        Array<MeshCookWarning>& warnings,
                                        StaticMeshNuggetPhysics& physics) noexcept {
    out.lods.Clear();
    maxDeviations.Clear();
    warnings.Clear();
    physics.convexBytes.Clear();
    physics.triangleBytes = 0;
    physics.trianglesExpected = false;
    physics.triangleSlots.Clear();
    physics.triangleUvBytes = 0;
    physics.triangleUvChannels = 0;
    ByteReader reader(bytes);
    if (bytes.Size() < HeaderFixedBytes || reader.ReadU32LE() != StaticMeshNuggetHeaderVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const uint32 lodCount = reader.ReadU32LE();
    mesh_cook::ReadHeaderBounds(reader, out.box, out.sphereRadius);
    if (lodCount > StaticMeshMaxLods) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto read = mesh_cook::ReadHeaderWarnings(reader, lodCount, warnings); !read) {
        return read;
    }

    if (auto reserved = out.lods.TryReserve(lodCount); !reserved) {
        return reserved;
    }

    if (auto reserved = maxDeviations.TryReserve(lodCount); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < lodCount; ++index) {
        const float deviation = reader.ReadF32LE();
        if (!math::IsFinite(deviation) || deviation < 0.0f) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        (void)maxDeviations.TryPushBack(deviation);
    }

    for (uint32 index = 0; index < lodCount; ++index) {
        StaticMeshRenderLod lod(out.lods.GetAllocator());
        if (auto read = mesh_cook::ReadHeaderLodStreams(reader, lod); !read) {
            return read;
        }

        if (auto read = mesh_cook::ReadHeaderLodIndices(reader, lod); !read) {
            return read;
        }

        mesh_cook::ReadHeaderStream(reader, lod.clusters);

        (void)out.lods.TryPushBack(Move(lod));
    }

    const uint32 convexes = reader.ReadU32LE();
    if (reader.Failed() || convexes > CollisionMaxElements) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = physics.convexBytes.TryReserve(convexes); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < convexes; ++index) {
        (void)physics.convexBytes.TryPushBack(reader.ReadU64LE());
    }

    physics.triangleBytes = reader.ReadU64LE();
    const uint8 expected = reader.ReadU8();
    if (expected > 1) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    physics.trianglesExpected = expected != 0;
    const uint32 slotCount = reader.ReadU32LE();
    if (reader.Failed() || slotCount > StaticMeshNuggetMaxTriangleSlots ||
        (slotCount != 0 && physics.triangleBytes == 0)) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto reserved = physics.triangleSlots.TryReserve(slotCount); !reserved) {
        return reserved;
    }

    for (uint32 index = 0; index < slotCount; ++index) {
        (void)physics.triangleSlots.TryPushBack(reader.ReadU16LE());
    }

    physics.triangleUvBytes = reader.ReadU64LE();
    physics.triangleUvChannels = reader.ReadU32LE();
    if (physics.triangleUvBytes != 0 || physics.triangleUvChannels != 0) {
        const uint32 channels = physics.triangleUvChannels;
        if (physics.triangleBytes == 0 || channels == 0 || channels > MeshMaxTexCoords ||
            physics.triangleUvBytes == 0 ||
            physics.triangleUvBytes % (TriangleUvBytes * channels) != 0) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }
    }

    return reader.Failed() || reader.Remaining() != 0
               ? Result<void>::Failure(ErrorCode::CorruptData)
               : Result<void>::Success();
}

static_assert(StaticMeshNuggetMaxTriangleSlots == MaxCookedTriangleSlots,
              "the nugget slot limit must match the physics cooked slot limit");

MeshColorFormat StaticMeshColorFormat(const TargetProfile& profile) noexcept {
    // 미리보기 OpenGL 장치도 쿠킹 메시를 그린다(GLES에 BGRA 정점 형식이 없다 — Renderer 31.10절
    // RS8c2).
    return TargetProfileServesBackend(profile, "OpenGL") ? MeshColorFormat::UByte4Unorm
                                                         : MeshColorFormat::Bgra8Unorm;
}

bool StaticMeshProfileHasDevice(const TargetProfile& profile) noexcept {
    return !profile.graphicsBackends.IsEmpty();
}

Result<void> StaticMeshCookProcessor::Cook(CookContext& context) const noexcept {
    Allocator& allocator = *context.allocator;
    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    const AssetId assetId = context.entry->id;

    // 1. 대표 에셋과 타입.
    auto asset = registry.FindChild(access, context.package, "");
    if (!asset) {
        return CookFail(context, AssetDiagnosticCode::None, asset.Error());
    }

    auto type = registry.AcquireType(access, asset.Value());
    if (!type) {
        return CookFail(context, AssetDiagnosticCode::None, type.Error());
    }

    if (type.Value().Id() != TypeIdOf<StaticMesh>()) {
        return CookFail(context, AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    NamePool* names = registry.Names();
    if (names == nullptr || context.bulkSource == nullptr) {
        return CookFail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto found = names->TryFind(context.profile->id.View());
    const Name profileName = found ? found.Value() : Name{};
    const MeshColorFormat color = StaticMeshColorFormat(*context.profile);
    const bool device = StaticMeshProfileHasDevice(*context.profile);

    // 2a. complex 삼각형 사용과 complex 충돌 메시(7.1.30절 PH6e5a — 짧은 Borrow로 값을 읽고, 대상
    // 해석(의존 Open 포함)은 Borrow 밖에서 한다). complex 삼각형을 쓰는 메시만 대상을 푼다.
    bool complexTriangles = true;
    bool keepTriangleUvs = false;
    ReferencedMeshInput complex;
    VirtualGeometrySettings polyteSettings;
    {
        ObjectHandle complexHandle{};
        {
            auto borrowed = registry.Resolve<StaticMesh>(access, asset.Value());
            if (!borrowed) {
                return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
            }

            auto value = borrowed.Value().Get();
            if (!value) {
                return CookFail(context, AssetDiagnosticCode::None, value.Error());
            }

            complexTriangles = StaticMeshUsesComplexTriangles(value.Value()->complexity,
                                                              value.Value()->simpleCollision);
            complexHandle = value.Value()->complexCollisionMesh.Handle();
            keepTriangleUvs =
                value.Value()->supportPhysicalMaterialMasks || physics_.supportUvFromHitResults;
            polyteSettings = value.Value()->virtualGeometry;
        }

        if (complexTriangles) {
            if (auto resolved = mesh_cook::ResolveReferencedMesh(
                    context, *names, profileName, asset.Value(), complexHandle,
                    mesh_cook::ReferencedMeshLod::Collision, complex);
                !resolved) {
                return resolved;
            }
        }
    }

    // 2b. 빌드할 때 굽는 변위의 높이 그림이다(Docs/Design/Polyte 9.8.4절 — 의존을 열 수 있으므로
    // Borrow 밖).
    Array<mesh_cook::MeshDisplacementSource> displacement(allocator);
    if (polyteSettings.enabled) {
        if (auto collected = mesh_cook::CollectMeshDisplacement(context, asset.Value(),
                                                                polyteSettings, displacement);
            !collected) {
            return collected;
        }
    }

    // 2c. 조립 메시의 부품과 붙임이다(Docs/Design/Polyte 11.2절). 그러면 쿠킹하는 LOD 0은 부품까지
    // 펼친 메시이고 거리장, 카드, 충돌, UV 밀도, 뒤 LOD의 축소가 모두 그것에서 나온다(11.7절).
    mesh_cook::MeshAssemblyInput assembly(allocator);
    if (auto collected =
            mesh_cook::CollectMeshAssembly(context, *names, profileName, asset.Value(), assembly);
        !collected) {
        return collected;
    }

    const bool assembled = !assembly.IsEmpty();

    // 2. LOD 입력·키·조회·(미적중이면) 원본 로드 — 읽기 Borrow 안.
    Array<LodInput> inputs(allocator);
    Array<MeshCookWarning> selection(allocator);
    Array<NameLease> slotLeases(allocator);
    Array<StringView> slots(allocator);
    Array<MeshSource> sources(allocator);
    Array<ConvexInput> convexInputs(allocator);
    Array<Array<MeshBuildSectionInfo>> buildSections(allocator);
    Array<Array<MeshSectionInfo>> packSections(allocator);
    SavedFields saved(allocator);
    bool autoScreen = true;
    int32 minLod = 0;
    int32 numStreamed = 0;
    int32 lodForCollision = 0;
    // 메시의 LOD 그룹이다(없으면 null).
    const MeshLodGroup* lodGroup = nullptr;
    bool unknownLodGroup = false;
    // 민 대체 메시에서 뒤 LOD나 충돌 삼각형을 만드는지다(UE도 대체 메시를 LOD 0의 원본으로 삼는다).
    bool sharesShape = false;
    uint32 collisionLod = 0;
    NuggetCache* nuggets = context.nuggets;
    ContentHash sccKey{};
    NuggetCacheGetResult got(allocator);
    CookedMesh hitMesh(allocator);
    bool hit = false;
    {
        auto borrowed = registry.Resolve<StaticMesh>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        const StaticMesh& mesh = *value.Value();
        if (mesh.sourceLods.Size() > StaticMeshMaxLods) {
            return CookFail(context, AssetDiagnosticCode::InvalidSetting,
                            ErrorCode::InvalidArgument, mesh.sourceLods.Size());
        }

        saved.lodForCollision = mesh.lodForCollision;
        saved.lightMapResolution = mesh.lightMapResolution;
        saved.lightMapCoordinateIndex = mesh.lightMapCoordinateIndex;
        autoScreen = mesh.autoComputeLodScreenSize;
        minLod = mesh.minLod.Resolve(profileName);
        numStreamed = mesh.numStreamedLods.Resolve(profileName);
        lodForCollision = mesh.lodForCollision;
        auto adjustment = FindStaticMeshLodAdjustment(*context.profile, *names, mesh);
        if (!adjustment) {
            return CookFail(context, AssetDiagnosticCode::None, adjustment.Error());
        }

        lodGroup = adjustment.Value().group;
        unknownLodGroup = lodGroup == nullptr && !mesh.lodGroup.IsNone();
        if (auto selected =
                SelectLodInputs(mesh, profileName, adjustment.Value(), inputs, &selection);
            !selected) {
            return CookFail(context, AssetDiagnosticCode::None, selected.Error());
        }

        // 빈 메시(원본 LOD 0개)는 LOD 없이 쿠킹한다(아래 EmptyMesh 경고 — 5.5.2절 5).
        if (inputs.IsEmpty() && !mesh.sourceLods.IsEmpty()) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource,
                            ErrorCode::InvalidArgument);
        }

        // 충돌 LOD(쿠킹 LOD 번호 — 쿠킹 패키지의 lodForCollision을 로드가 자르는 값과 같다).
        collisionLod = StaticMeshCollisionLod(mesh_cook::MapLod(inputs.View(), lodForCollision),
                                              inputs.Size());
        sharesShape = !assembled && !displacement.IsEmpty() && !inputs.IsEmpty() &&
                      (mesh_cook::IsReductionBase(inputs.View(), 0) ||
                       (complexTriangles && complex.mesh.IsNull() && collisionLod == 0));

        // 물리 쿠킹 입력(7.1.30절 PH6e3b — convex bulk·transform).
        if (auto reserved = convexInputs.TryReserve(mesh.simpleCollision.convexes.Size());
            !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (const CollisionConvex& convex : mesh.simpleCollision.convexes) {
            (void)convexInputs.TryPushBack(
                ConvexInput{convex.vertices, convex.indices, convex.transform});
        }

        if (auto acquired =
                mesh_cook::AcquireSlotNames(*names, mesh.materialSlots, slotLeases, slots);
            !acquired) {
            return CookFail(context, AssetDiagnosticCode::None, acquired.Error());
        }

        // 섹션 정보(빌드 입력 — 표에 없으면 슬롯 대응, 패킹 플래그 — 표에 없으면 기본값).
        for (const LodInput& input : inputs) {
            Array<MeshBuildSectionInfo> build(allocator);
            Array<MeshSectionInfo> pack(allocator);
            if (auto chosen =
                    mesh_cook::ChooseSections(mesh.sectionInfo.View(), input.sectionLod,
                                              mesh_cook::InputGroupCount(mesh, input), build, pack);
                !chosen) {
                return CookFail(context, AssetDiagnosticCode::None, chosen.Error());
            }

            if (!buildSections.TryPushBack(Move(build)) || !packSections.TryPushBack(Move(pack))) {
                return CookFail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
            }
        }

        if (nuggets != nullptr) {
            auto localKey =
                LocalKey(context, *names, mesh, inputs.View(), slots.View(), color, device,
                         convexInputs.View(), complexTriangles, complex, physics_,
                         sharesShape || assembled ? displacement.View()
                                                  : Span<const mesh_cook::MeshDisplacementSource>(),
                         assembly);
            if (!localKey) {
                return CookFail(context, AssetDiagnosticCode::None, localKey.Error());
            }

            const NuggetSccMember member{assetId, localKey.Value()};
            auto key = NuggetSccKey(allocator, Span<const NuggetSccMember>(&member, 1), {});
            if (!key) {
                return CookFail(context, AssetDiagnosticCode::None, key.Error());
            }

            sccKey = key.Value();
            lastKey_ = sccKey;
            got = nuggets->GetSccMember(NuggetBucketMesh, sccKey, assetId);
            if (got.failed && nuggets->IsRequired()) {
                return CookFail(context, AssetDiagnosticCode::None,
                                got.error != ErrorCode::None ? got.error : ErrorCode::IoError);
            }

            if (got.status == NuggetStatus::Hit) {
                auto accepted =
                    AcceptHit(got, inputs.Size(), device, convexInputs.Size(), allocator, hitMesh);
                if (!accepted) {
                    return CookFail(context, AssetDiagnosticCode::None, accepted.Error());
                }

                hit = accepted.Value();
                if (!hit) {
                    auto rejected = nuggets->Reject(NuggetBucketMesh, sccKey, got.digest);
                    if (!rejected && nuggets->IsRequired()) {
                        return CookFail(context, AssetDiagnosticCode::None, rejected.Error());
                    }
                }
            }
        }

        // 미적중이거나 verify면 원본을 읽는다(적중이면 원본 bulk를 읽지 않는다).
        if (!hit || context.verifyNuggets) {
            if (auto reserved = sources.TryReserve(inputs.Size()); !reserved) {
                return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
            }

            for (const LodInput& input : inputs) {
                MeshSource source(allocator);
                MeshDiagnostic failure;
                // 앞 LOD를 줄이는 LOD는 원본을 읽지 않는다.
                auto loaded = input.reduceFrom != MeshNoIndex || input.empty
                                  ? Result<void>::Success()
                                  : source.Load(InputData(mesh, input), *context.bulkSource, *names,
                                                &failure);
                if (!loaded) {
                    return CookFail(context, AssetDiagnosticCode::InvalidSource, loaded.Error(),
                                    input.sourceLod);
                }

                (void)sources.TryPushBack(Move(source));
            }
        }
    }

    // 3. 미적중이거나 verify면 빌드·패킹한다.
    CookedMesh builtMesh(allocator);
    Array<uint8> builtHeader(allocator);
    const bool rebuild = !hit || context.verifyNuggets;
    const PhysicsSettings& physicsSettings = physics_;
    // 뒤 LOD가 줄이거나 Polyte가 쓸 빌드 결과다(그 밖은 빈 결과). 정점 순서를 바꾸기 전 것이라 굽기
    // LOD와 같은 결과가 나온다.
    Array<StaticMeshBuildResult> bases(allocator);
    const bool cooksPolyte =
        !assembled &&
        (mesh_cook::CooksMeshPolyte(*context.profile, polyteSettings) || !displacement.IsEmpty());
    mesh_cook::MeshPolyteBuild pushed(allocator);
    if (rebuild) {
        if (auto reserved = builtMesh.lods.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        if (auto reserved = bases.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (usize index = 0; index < inputs.Size(); ++index) {
            const uint32 reduceFrom = inputs[index].reduceFrom;
            mesh_cook::LodBuildArgs build;
            build.input = &inputs[index];
            build.source = &sources[index];
            if (reduceFrom != MeshNoIndex) {
                build.base = reduceFrom == 0 && pushed.displaced && pushed.hasFallback
                                 ? &pushed.fallback
                                 : &bases[reduceFrom];
            }

            build.slotNames = slots.View();
            build.sectionInfo = buildSections[index].View();
            build.scratch = &allocator;
            // 라이트맵 UV 배치를 worker와 나눈다(결과 byte와 무관 — 키에 넣지 않는다).
            if (context.scheduler != nullptr && context.scratch != nullptr) {
                build.scheduler = context.scheduler;
                build.scratch = context.scratch;
            }

            StaticMeshBuildResult built(allocator);
            MeshDiagnostic failure;
            ++builds_;
            if (auto done = mesh_cook::BuildLodInput(build, built, &failure); !done) {
                return CookFail(context, failure.code, done.Error(), index);
            }

            for (const MeshDiagnostic& warning : built.warnings) {
                if (auto pushed = builtMesh.warnings.TryPushBack(
                        MeshCookWarning{warning.code, static_cast<uint32>(index)});
                    !pushed) {
                    return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            if (index == 0 && assembled) {
                StaticMeshBuildResult expanded(allocator);
                if (auto made = mesh_cook::BuildStaticMeshAssembly(
                        context, *names, built, polyteSettings, displacement.View(), assembly,
                        pushed, expanded);
                    !made) {
                    return made;
                }

                built = Move(expanded);
            }

            StaticMeshBuildResult base(allocator);
            if ((index == 0 && cooksPolyte) || mesh_cook::IsReductionBase(inputs.View(), index)) {
                if (auto copied = ReduceStaticMeshLod(built, MeshReductionSettings{}, base);
                    !copied) {
                    return CookFail(context, AssetDiagnosticCode::None, copied.Error());
                }
            }

            (void)bases.TryPushBack(Move(base));
            if (index == 0 && sharesShape) {
                if (auto made = mesh_cook::BuildStaticMeshShape(context, bases[0], polyteSettings,
                                                                displacement.View(), pushed);
                    !made) {
                    return made;
                }
            }

            if (auto ordered = OptimizeStaticMeshOrder(built, allocator); !ordered) {
                return CookFail(context, AssetDiagnosticCode::None, ordered.Error());
            }

            CookedLod lod(allocator);
            lod.maxDeviation = built.maxDeviation;
            if (auto packed =
                    PackStaticMeshLod(built, inputs[index].build, packSections[index].View(), color,
                                      lod.bytes, lod.lod);
                !packed) {
                return CookFail(context, AssetDiagnosticCode::None, packed.Error());
            }

            lod.lod.data.rawBytes = lod.bytes.Size();
            lod.lod.data.bulkId = PendingBulkId;
            // 충돌 LOD 삼각형을 stream을 비우기 전에 쿠킹한다(7.1.30절 PH6e3b — 장치 없는
            // 프로파일도 물리 형상은 남는다). complex 충돌 메시가 있으면 그 메시 LOD다(아래).
            if (complexTriangles && complex.mesh.IsNull() && index == collisionLod) {
                CookedLod moved(allocator);
                const bool usesShape = index == 0 && pushed.displaced && pushed.hasFallback;
                if (usesShape) {
                    // 충돌의 모서리 UV를 삼각형 번호로 찾으므로 삼각형 순서가 그리는 대체 메시와
                    // 같아야 한다. pushed.fallback은 뒤 LOD가 줄이는 바탕이라 사본의 순서를 바꾼다.
                    StaticMeshBuildResult shape(allocator);
                    if (auto copied =
                            ReduceStaticMeshLod(pushed.fallback, MeshReductionSettings{}, shape);
                        !copied) {
                        return CookFail(context, AssetDiagnosticCode::None, copied.Error());
                    }

                    if (auto ordered = OptimizeStaticMeshOrder(shape, allocator); !ordered) {
                        return CookFail(context, AssetDiagnosticCode::None, ordered.Error());
                    }

                    if (auto packed =
                            PackStaticMeshLod(shape, inputs[0].build, packSections[0].View(), color,
                                              moved.bytes, moved.lod);
                        !packed) {
                        return CookFail(context, AssetDiagnosticCode::None, packed.Error());
                    }
                }

                const CookedLod& collided = usesShape ? moved : lod;
                if (auto cookedTriangles =
                        CookCollisionTriangles(collided.lod, collided.bytes.View(), physicsSettings,
                                               keepTriangleUvs, allocator, builtMesh);
                    !cookedTriangles) {
                    return CookFail(context, AssetDiagnosticCode::None, cookedTriangles.Error());
                }
            }

            if (!device) {
                StripStreams(lod.lod);
                lod.bytes.Clear();
            }

            if (index == 0) {
                builtMesh.box = Box<double>(built.bounds.boxMin, built.bounds.boxMax);
                builtMesh.sphereRadius = built.bounds.sphereRadius;
            }

            (void)builtMesh.lods.TryPushBack(Move(lod));
        }

        // convex마다 점을 읽어 구워 hull을 쿠킹한다(실행 중 로드와 같은 BakeConvexPoints — 7.1.30절
        // PH6e3b). bulk를 못 읽으면 원본 오류(InvalidSource), hull 거부는 경고와 빈 형상이다.
        if (auto reserved = builtMesh.convexShapes.TryReserve(convexInputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (usize index = 0; index < convexInputs.Size(); ++index) {
            CollisionConvex convex;
            convex.vertices = convexInputs[index].vertices;
            convex.indices = convexInputs[index].indices;
            convex.transform = convexInputs[index].transform;
            ConvexGeometry geometry(allocator);
            CollisionDiagnostic failure;
            if (auto loaded = LoadConvexGeometry(convex, *context.bulkSource, geometry, &failure);
                !loaded) {
                // setting은 convex 번호다(LOD 원본 실패의 원본 LOD 번호와 다른 뜻 — 경고와 같다).
                return CookFail(context, AssetDiagnosticCode::InvalidSource, loaded.Error(), index);
            }

            Array<Vec3d> points(allocator);
            bool identity = false;
            if (auto baked = BakeConvexPoints(convex, geometry, points, identity); !baked) {
                return CookFail(context, AssetDiagnosticCode::None, baked.Error());
            }

            // 무효 transform 경고는 적중에서도 같게 아래 경고 단계가 transform으로 다시 판정한다.
            (void)identity;
            CookedShape shape(allocator);
            Array<uint8> bytes(allocator);
            if (auto made = CookConvexShape(points.View(), physicsSettings, shape); made) {
                bytes = Move(shape.bytes);
            } else if (made.Error() != ErrorCode::InvalidArgument) {
                return CookFail(context, AssetDiagnosticCode::None, made.Error());
            }

            (void)builtMesh.convexShapes.TryPushBack(Move(bytes));
        }

        // complex 충돌 메시의 충돌 LOD를 만들어 삼각형을 굽는다(7.1.30절 PH6e5a).
        if (!complex.mesh.IsNull()) {
            StaticMeshRenderLod lod(allocator);
            Array<uint8> bytes(allocator);
            MeshBuildBounds bounds;
            // 대상 LOD 빌드도 빌드 수에 센다(적중이면 오르지 않는다 — 시험이 본다).
            ++builds_;
            if (auto made = mesh_cook::BuildReferencedMesh(context, *names, complex, color, lod,
                                                           bytes, bounds);
                !made) {
                return made;
            }

            if (auto cookedTriangles = CookCollisionTriangles(
                    lod, bytes.View(), physicsSettings, keepTriangleUvs, allocator, builtMesh);
                !cookedTriangles) {
                return CookFail(context, AssetDiagnosticCode::None, cookedTriangles.Error());
            }
        }

        StaticMeshRenderData shape(allocator);
        if (auto shaped = ShapeOf(builtMesh, shape); !shaped) {
            return CookFail(context, AssetDiagnosticCode::None, shaped.Error());
        }

        StaticMeshNuggetPhysics physicsSizes(allocator);
        if (auto sized = PhysicsSizes(builtMesh, physicsSizes); !sized) {
            return CookFail(context, AssetDiagnosticCode::None, sized.Error());
        }

        Array<float> deviations(allocator);
        if (auto listed = DeviationsOf(builtMesh, deviations); !listed) {
            return CookFail(context, AssetDiagnosticCode::None, listed.Error());
        }

        if (auto written = WriteStaticMeshNuggetHeader(
                shape, deviations.View(), builtMesh.warnings.View(), physicsSizes, builtHeader);
            !written) {
            return CookFail(context, AssetDiagnosticCode::None, written.Error());
        }

        if (hit &&
            !SameCooked(got.values[0].bytes.View(), hitMesh, builtHeader.View(), builtMesh)) {
            return CookFail(context, AssetDiagnosticCode::NuggetMismatch,
                            ErrorCode::InvalidArgument);
        }
    }

    CookedMesh& cooked = rebuild ? builtMesh : hitMesh;

    // 4. 경고(쿠킹 LOD 순서 — LOD마다 입력 선택 경고, 그다음 빌드 경고. 빌드 경고는 적중이면 머리의
    // 것이다).
    if (auto warned = mesh_cook::ReportWarnings(context, static_cast<uint32>(cooked.lods.Size()),
                                                selection.View(), cooked.warnings.View());
        !warned) {
        return warned;
    }

    // 그룹 이름을 잘못 쓰면 플랫폼의 보정이 빠지므로 알린다.
    if (unknownLodGroup) {
        if (auto warned = mesh_cook::CookWarn(context, AssetDiagnosticCode::UnsupportedSetting,
                                              StaticMeshUnknownLodGroupWarningSetting);
            !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 빈 메시 경고 하나다(적중도 같다 — 5.5.2절 5).
    if (cooked.lods.IsEmpty()) {
        if (auto warned = mesh_cook::CookWarn(context, AssetDiagnosticCode::EmptyMesh, 0);
            !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 물리 쿠킹 형상 경고다(적중도 같은 경고 — 7.1.30절 PH6e3b): convex마다 무효 transform
    // (InvalidSetting — 단위 transform으로 구웠다), 쿠킹하지 못한 convex(InvalidSource, setting =
    // convex 번호), 쿠킹하지 못한 충돌 삼각형(InvalidSource,
    // StaticMeshCookedTriangleWarningSetting).
    for (usize index = 0; index < convexInputs.Size(); ++index) {
        const auto setting = static_cast<uint32>(index);
        if (ConvexBakeUsesIdentity(convexInputs[index].transform)) {
            if (auto warned =
                    mesh_cook::CookWarn(context, AssetDiagnosticCode::InvalidSetting, setting);
                !warned) {
                return CookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }

        if (index < cooked.convexShapes.Size() && cooked.convexShapes[index].IsEmpty()) {
            if (auto warned =
                    mesh_cook::CookWarn(context, AssetDiagnosticCode::InvalidSource, setting);
                !warned) {
                return CookFail(context, AssetDiagnosticCode::None, warned.Error());
            }
        }
    }

    if (cooked.trianglesExpected && cooked.triangleShape.IsEmpty()) {
        if (auto warned = mesh_cook::CookWarn(context, AssetDiagnosticCode::InvalidSource,
                                              StaticMeshCookedTriangleWarningSetting);
            !warned) {
            return CookFail(context, AssetDiagnosticCode::None, warned.Error());
        }
    }

    // 4a. 거리장과 카드(Docs/Design/Renderer 37.5a·37.5e절 — 쿠킹 LOD 0 byte에서 만든다). 빈 메시는
    // LOD 0이 없어 거리장·카드·Polyte를 만들지 않는다(빈 값 그대로 쓴다).
    MeshDistanceFieldResult distanceField(allocator);
    StaticMeshCards cards(allocator);
    if (!cooked.lods.IsEmpty()) {
        mesh_cook::DistanceFieldCookInput field;
        field.mesh = asset.Value();
        field.profileName = profileName;
        field.lod = &cooked.lods[0].lod;
        field.lodBytes = cooked.lods[0].bytes.View();
        field.box = cooked.box;
        field.build = &inputs[0].build;
        Array<mesh_cook::RepresentationSection> sections(allocator);
        if (auto done = mesh_cook::CookStaticMeshDistanceField(
                context, *names, field, distanceField, sections, distanceFieldBuilds_);
            !done) {
            return done;
        }

        if (auto done = mesh_cook::CookStaticMeshCards(context, field, distanceField,
                                                       sections.View(), cards, cardBuilds_);
            !done) {
            return done;
        }
    }

    // 4b. Polyte(Docs/Design/Polyte 3.6절). 거리장과 카드는 원래 LOD 0에서 만든다. 조립 메시의
    // 모양은 LOD 0을 만들 때 이미 나왔다.
    mesh_cook::CookedPolyte polyte(allocator);
    if (!cooked.lods.IsEmpty()) {
        mesh_cook::PolyteCookInput input;
        input.mesh = asset.Value();
        input.profileName = profileName;
        input.settings = polyteSettings;
        input.built = rebuild && !assembled ? &bases[0] : nullptr;
        input.build = &inputs[0].build;
        input.sections = packSections[0].View();
        input.slotNames = slots.View();
        input.color = color;
        input.displacement = displacement.View();
        input.assembly = &assembly;
        input.sectionCount = static_cast<uint32>(cooked.lods[0].lod.sections.Size());
        input.shape = rebuild && (sharesShape || assembled) ? &pushed : nullptr;
        if (auto done =
                mesh_cook::CookStaticMeshPolyte(context, *names, input, polyte, polyteBuilds_);
            !done) {
            return done;
        }

        if (!device && polyte.hasFallback) {
            StripStreams(polyte.fallback);
            polyte.fallbackBytes.Clear();
        }
    }

    // 민 모양까지 담는 bounds다. 자기 원본을 가진 뒤 LOD는 밀기 전 모양이라 둘을
    // 합친다(Docs/Design/Polyte 9.8.4절).
    MeshBuildBounds bounds{cooked.box.min, cooked.box.max, cooked.sphereRadius};
    if (polyte.displaced) {
        bounds = mesh_build::MergeBounds(bounds, MeshBuildBounds{polyte.displacedBox.min,
                                                                 polyte.displacedBox.max,
                                                                 polyte.displacedRadius});
    }

    // 5. 화면 크기(너겟 밖 — 5.5.2절 8).
    float screenSizes[StaticMeshMaxLods] = {};
    const Span<float> screens(screenSizes, cooked.lods.Size());
    if (autoScreen) {
        StaticMeshLodScreenError errors[StaticMeshMaxLods] = {};
        for (usize index = 0; index < cooked.lods.Size(); ++index) {
            errors[index].maxDeviation = cooked.lods[index].maxDeviation;
            errors[index].pixelError = inputs[index].reduction.pixelError;
        }

        StaticMeshAutoScreenSizes(Span<const StaticMeshLodScreenError>(errors, cooked.lods.Size()),
                                  bounds.sphereRadius, screens);
    } else {
        for (usize index = 0; index < cooked.lods.Size(); ++index) {
            screens[index] = inputs[index].screenSize;
        }
    }

    // 6. renderData·플랫폼 값을 채우고 쓰고, 성공·실패 모두 되돌린다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    Array<MeshUvDensity> densities(allocator);
    Result<void> filled = Result<void>::Success();
    // 채우기 실패의 진단 이름이다(메시 내용 탓이면 InvalidMeshData, 그 밖은 None).
    AssetDiagnosticCode fillCode = AssetDiagnosticCode::None;
    {
        auto borrowed = registry.ResolveForWrite<StaticMesh>(access, asset.Value());
        if (!borrowed) {
            return CookFail(context, AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return CookFail(context, AssetDiagnosticCode::None, value.Error());
        }

        StaticMesh& mesh = *value.Value();
        // 라이트맵 설정 제약(render 경로 — 쿠킹 LOD, Docs/Design/Ignis 14.7.3절). 쿠킹 패키지
        // 값에만 쓰고 에디터 값은 Restore가 되돌린다. 장치 없는 프로파일(서버)은 UV stream을
        // 버려 채널 수를 셀 수 없고 라이트맵을 그리지도 않으므로 값을 그대로 둔다. LOD가 없는 빈
        // 메시와, 라이트맵을 쓰지 않는 조립 메시(Docs/Design/Polyte 11.7절)도 같다.
        if (device && !assembled && !cooked.lods.IsEmpty()) {
            StaticMeshLodUvInfo uvInfo[StaticMeshMaxLods] = {};
            for (usize index = 0; index < cooked.lods.Size(); ++index) {
                uvInfo[index].vertexCount = cooked.lods[index].lod.vertexCount;
                uvInfo[index].texCoordChannels =
                    StaticMeshRenderLodTexCoordCount(cooked.lods[index].lod);
            }

            const StaticMeshLightmapSettings lightmap = EnforceStaticMeshLightmapRestrictions(
                mesh, Span<const StaticMeshLodUvInfo>(uvInfo, cooked.lods.Size()));
            if (lightmap.lightMapResolution != mesh.lightMapResolution) {
                filled = mesh_cook::CookWarn(
                    context, AssetDiagnosticCode::LightmapSettingAdjusted,
                    static_cast<uint32>(StaticMeshLightmapField::LightMapResolution));
            }

            if (filled && lightmap.lightMapCoordinateIndex != mesh.lightMapCoordinateIndex) {
                filled = mesh_cook::CookWarn(
                    context, AssetDiagnosticCode::LightmapSettingAdjusted,
                    static_cast<uint32>(StaticMeshLightmapField::LightMapCoordinateIndex));
            }

            mesh.lightMapResolution = lightmap.lightMapResolution;
            mesh.lightMapCoordinateIndex = lightmap.lightMapCoordinateIndex;
        }

        // 슬롯의 UV 밀도다(텍스처 스트리밍 — Docs/Design/TextureStreaming 5.7.1절). 장치 없는
        // 프로파일은 정점이 없고 텍스처도 올리지 않으므로 저장한 값을 둔다. Polyte 메시도 원래 LOD
        // 0에서 구한다.
        if (filled && device) {
            mesh_cook::UvDensityLod uvLods[StaticMeshMaxLods];
            for (usize index = 0; index < cooked.lods.Size(); ++index) {
                uvLods[index] = mesh_cook::UvDensityLod::Of(cooked.lods[index].lod,
                                                            cooked.lods[index].bytes.View());
            }

            filled = mesh_cook::MeasureSlotUvDensities(
                Span<const mesh_cook::UvDensityLod>(uvLods, cooked.lods.Size()), mesh.materialSlots,
                densities);
            mesh_cook::SwapSlotUvDensities(mesh.materialSlots, densities.View());
        }

        saved.minLod = Move(mesh.minLod);
        saved.numStreamedLods = Move(mesh.numStreamedLods);
        mesh.minLod.defaultValue = mesh_cook::MapLod(inputs.View(), minLod);
        mesh.numStreamedLods.defaultValue = StaticMeshStreamedLodCount(
            numStreamed, lodGroup, static_cast<uint32>(cooked.lods.Size()));
        mesh.lodForCollision = mesh_cook::MapLod(inputs.View(), lodForCollision);
        StaticMeshRenderData& data = mesh.renderData;
        data.lods.Clear();
        data.box = Box<double>(bounds.boxMin, bounds.boxMax);
        data.sphereRadius = bounds.sphereRadius;
        if (filled) {
            filled = data.lods.TryReserve(cooked.lods.Size());
        }

        const bool sharesLighting = StaticMeshLodsShareStaticLighting(mesh);
        for (usize index = 0; filled && index < cooked.lods.Size(); ++index) {
            CookedLod& source = cooked.lods[index];
            // Polyte를 쓰지 않는 경로는 LOD 0 대신 대체 메시를 그린다. 원래 LOD 0은 너겟에만
            // 남는다.
            const bool fallback = index == 0 && polyte.hasFallback;
            StaticMeshRenderLod lod = fallback ? Move(polyte.fallback) : Move(source.lod);
            lod.screenSize = screens[index];
            // 굽기도 SelectLodInputs의 순서로 번호를 매긴다(BuildStaticMeshBakeLods).
            lod.lightmapLod = sharesLighting ? 0 : static_cast<uint32>(index);
            if (device) {
                const Span<const uint8> bytes =
                    fallback ? polyte.fallbackBytes.View() : source.bytes.View();
                // 면적 가중 표는 그리는 LOD의 byte로 만든다(Docs/Design/Plume 9.20.8절 — 캐시
                // 적중도 같은 byte라 너겟 형식은 그대로다. 장치 없는 프로파일은 stream이 없어 표도
                // 없다).
                if (mesh.supportUniformlyDistributedSampling) {
                    filled = BuildStaticMeshAreaSampling(lod, bytes, allocator,
                                                         lod.areaWeightedSampling);
                    if (!filled) {
                        // 넓이가 float 범위를 넘는 위치는 메시 내용 탓이다.
                        if (filled.Error() == ErrorCode::InvalidArgument) {
                            fillCode = AssetDiagnosticCode::InvalidMeshData;
                        }

                        break;
                    }
                }

                auto added = bulk.Add(bytes);
                if (!added) {
                    filled = Result<void>::Failure(added.Error());
                    break;
                }

                lod.data = added.Value();
            } else {
                lod.data = BulkDataRef{};
            }

            (void)data.lods.TryPushBack(Move(lod));
        }

        if (filled) {
            filled =
                mesh_cook::StoreStaticMeshDistanceField(distanceField, bulk, mesh.distanceField);
        }

        mesh.cards = Move(cards);
        if (filled) {
            filled = mesh_cook::StoreMeshPolyte(polyte, bulk, mesh.polyte);
        }

        // 물리 쿠킹 형상(패키지 안 bulk — 로드 때 바로 쓴다, 7.1.30절 PH6e3b).
        StaticMeshCookedCollision& physics = mesh.cookedCollision;
        physics.Reset();
        physics.format = CurrentCookedShapeFormat(physicsSettings.collisionMarginFraction,
                                                  physicsSettings.collisionMarginMax);
        if (filled) {
            filled = physics.convexes.TryReserve(cooked.convexShapes.Size());
        }

        for (usize index = 0; filled && index < cooked.convexShapes.Size(); ++index) {
            BulkDataRef ref{};
            if (!cooked.convexShapes[index].IsEmpty()) {
                auto added = bulk.Add(cooked.convexShapes[index].View());
                if (!added) {
                    filled = Result<void>::Failure(added.Error());
                    break;
                }

                ref = added.Value();
            }

            (void)physics.convexes.TryPushBack(ref);
        }

        if (filled && !cooked.triangleShape.IsEmpty()) {
            auto added = bulk.Add(cooked.triangleShape.View());
            if (added) {
                physics.triangles = added.Value();
                physics.trianglesFromOtherMesh = !complex.mesh.IsNull();
                filled = physics.triangleSlots.TryAppend(cooked.triangleSlots.View());
            } else {
                filled = Result<void>::Failure(added.Error());
            }
        }

        if (filled && !cooked.triangleUvs.IsEmpty()) {
            auto added = bulk.Add(cooked.triangleUvs.View());
            if (added) {
                physics.triangleUvs = added.Value();
                physics.triangleUvChannels = cooked.triangleUvChannels;
            } else {
                filled = Result<void>::Failure(added.Error());
            }
        }
    }

    Result<void> written = Result<void>::Success();
    if (filled) {
        CookContext write = context;
        write.bulkSource = &bulk;
        written = WriteCookedPackage(write, StaticMeshStreamingBulkAlignment);
    } else {
        written = CookFail(context, fillCode, filled.Error());
    }

    Result<void> restored = Restore(registry, access, asset.Value(), saved, densities.View());
    if (!written) {
        return written;
    }

    if (!restored) {
        return CookFail(context, AssetDiagnosticCode::None, restored.Error());
    }

    // 7. 미적중이면 Put한다(값 byte를 옮긴다 — 쓰기가 끝난 뒤). Put 실패는 required일 때만 오류다.
    if (nuggets == nullptr || hit) {
        return Result<void>::Success();
    }

    Array<NuggetValue> values(allocator);
    if (auto reserved =
            values.TryReserve(builtMesh.lods.Size() + builtMesh.convexShapes.Size() + 3);
        !reserved) {
        return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
    }

    NuggetValue head(allocator);
    head.id = NuggetSccValueId(0, 0);
    head.bytes = Move(builtHeader);
    (void)values.TryPushBack(Move(head));
    for (usize index = 0; device && index < builtMesh.lods.Size(); ++index) {
        NuggetValue part(allocator);
        part.id = NuggetSccValueId(0, static_cast<uint32>(index + 1));
        part.bytes = Move(builtMesh.lods[index].bytes);
        (void)values.TryPushBack(Move(part));
    }

    // 물리 부분은 LOD 값 뒤 0이 아닌 것만 convex 순서, 삼각형, 삼각형 UV 순이다(머리가 크기를
    // 담는다).
    const auto addPhysics = [&](Array<uint8>& bytes) noexcept {
        if (bytes.IsEmpty()) {
            return;
        }

        NuggetValue part(allocator);
        part.id = NuggetSccValueId(0, static_cast<uint32>(values.Size()));
        part.bytes = Move(bytes);
        (void)values.TryPushBack(Move(part));
    };
    for (Array<uint8>& shape : builtMesh.convexShapes) {
        addPhysics(shape);
    }

    addPhysics(builtMesh.triangleShape);
    addPhysics(builtMesh.triangleUvs);

    return mesh_cook::PutNuggets(context, sccKey, assetId, values.View());
}

void StaticMeshCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                               const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    // 너겟 키에 넣는 빌드 규칙의 버전들이다. 여기에도 있어야 버전만 올렸을 때 이미 쿠킹한 패키지를
    // 다시 만든다.
    mesh_cook::WriteMeshCookVersions(writer, mesh_cook::StaticMeshCookVersions());
    WriteCookedShapeFormatKey(writer, physics_);
    writer.WriteBool(physics_.supportUvFromHitResults);
}

Result<void> StaticMeshCookProcessor::SetPhysicsSettings(const PhysicsSettings& settings) noexcept {
    if (auto valid = PhysicsSettings::Validate(settings); !valid) {
        return valid;
    }

    physics_ = settings;
    return Result<void>::Success();
}

Result<void> ConfigureStaticMeshCookPhysics(StaticMeshCookProcessor& processor,
                                            const config::ConfigContext* settings) noexcept {
    auto physics =
        cook_physics::FindCookPhysicsSettings(settings, LogStaticMeshCook, "static mesh");
    if (!physics) {
        return Result<void>::Failure(physics.Error());
    }

    if (auto set = processor.SetPhysicsSettings(*physics.Value()); !set) {
        Log::Error(LogStaticMeshCook, "The project physics settings are invalid ({Error})",
                   ErrorCodeName(set.Error()));
        return set;
    }

    return Result<void>::Success();
}

Result<void> RegisterStaticMeshCookProcessors(void* state, CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(TypeIdOf<StaticMesh>(),
                          *static_cast<const StaticMeshCookProcessor*>(state));
}

} // namespace rocks
