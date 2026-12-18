#include <MeshTools/StaticMeshCook.h>

#include <AssetCooker/CookBulkSource.h>
#include <AssetNugget/NuggetReflected.h>
#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/OutermostPackage.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Encoding/ByteReader.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Text/NamePool.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Mesh/MeshBuildSettings.generated.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsSettings.generated.h>
#include <Physics/PhysicsShapeCook.h>
#include <Platform/Memory.h>

#include "CookPhysicsSettings.h"
#include "MeshCookCommon.h"

// 정적 메시 쿠킹 처리기다(Docs/Design/MeshAnimationAssets 5.5.2절 — MA2b2).
namespace rocks {
namespace {

using mesh_cook::CookFail;
using mesh_cook::PendingBulkId;
using reflection_text::AssignmentTarget;

// 정적 메시 쿠킹 설정 로그 범주다(문구는 영어).
constexpr LogCategory LogStaticMeshCook{"StaticMeshCook"};
// 머리의 고정부(버전·LOD 수·bounds·경고 수)다(나머지는 MeshCookCommon.h 단계가 본다).
constexpr usize HeaderFixedBytes = 4 + 4 + mesh_cook::HeaderBoundsBytes + 4;
// 쿠킹 LOD 하나의 입력이다(원본 LOD 번호, baked를 쓰는지, 유효 빌드 설정).
struct LodInput {
    uint32 sourceLod = 0;
    bool baked = false;
    MeshBuildSettings build;
    float screenSize = 0.0f;
};

// convex 하나의 물리 쿠킹 입력이다(PhysicsModule 7.1.30절 PH6e3b — 점·index bulk와 원소
// transform).
struct ConvexInput {
    BulkDataRef vertices;
    BulkDataRef indices;
    Transform transform;
};

const MeshSourceData& InputData(const StaticMesh& mesh, const LodInput& input) noexcept {
    const StaticMeshSourceLod& lod = mesh.sourceLods[input.sourceLod];
    return input.baked ? lod.bakedSource : lod.source;
}

// 쿠킹 LOD 입력을 고른다(5.5.2절 5 — 생성 LOD이고 baked 원본이 있으면 그것, 원본 없는 LOD는 뺀다).
// selection이 있으면 입력 선택 경고를 쿠킹 LOD 번호로 더한다(뺀 LOD는 다음 쿠킹 LOD, 마지막 LOD를
// 뺐으면 마지막 쿠킹 LOD). 입력이 비면 호출자가 InvalidSource로 다룬다. 오류: 할당 실패.
Result<void> SelectLodInputs(const StaticMesh& mesh, Name profileName, Array<LodInput>& inputs,
                             Array<MeshCookWarning>* selection) noexcept {
    for (uint32 index = 0; index < mesh.sourceLods.Size(); ++index) {
        const StaticMeshSourceLod& lod = mesh.sourceLods[index];
        LodInput input;
        input.sourceLod = index;
        input.build = lod.build;
        input.screenSize = lod.screenSize.Resolve(profileName);
        const bool generated = IsStaticMeshLodGenerated(lod);
        if (generated && lod.hasBakedSource) {
            // 교환 경로의 baked는 크기·법선·tangent와 UE가 만든 라이트맵 UV 채널이 이미 들어
            // 있다(5.5.2절 5, Docs/Design/Ignis 14.7.2절).
            input.baked = true;
            input.build.buildScale = Vec3d(1.0, 1.0, 1.0);
            input.build.recomputeNormals = false;
            input.build.recomputeTangents = false;
            input.build.generateLightmapUVs = false;
        } else if (!lod.hasSource || generated) {
            // 뺀 LOD·축소 없이 빌드한 LOD의 경고다(쿠킹 LOD 번호 — 뺀 LOD는 다음 쿠킹 LOD).
            if (selection != nullptr) {
                const MeshCookWarning warning{AssetDiagnosticCode::UnsupportedSetting,
                                              static_cast<uint32>(inputs.Size())};
                if (auto pushed = selection->TryPushBack(warning); !pushed) {
                    return pushed;
                }
            }

            if (!lod.hasSource) {
                continue;
            }
        }

        if (auto pushed = inputs.TryPushBack(input); !pushed) {
            return pushed;
        }
    }

    // 마지막 LOD를 뺀 경고는 마지막 쿠킹 LOD에 둔다.
    if (selection != nullptr && !inputs.IsEmpty()) {
        for (MeshCookWarning& warning : *selection) {
            if (warning.lod >= inputs.Size()) {
                warning.lod = static_cast<uint32>(inputs.Size() - 1);
            }
        }
    }

    return Result<void>::Success();
}

// 유효 빌드 설정을 키에 쓴다(리플렉션 값 — 지역 키와 complex 충돌 메시 키가 같이 쓴다).
Result<void> WriteBuildSettingsKey(const CookContext& context, NuggetKeyWriter& writer,
                                   const MeshBuildSettings& settings) noexcept {
    auto lease = context.registry->Types().AcquireValueType(GeneratedType<MeshBuildSettings>::Id(),
                                                            TypeKind::Struct);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    MeshBuildSettings keyed = settings;
    const AssignmentTarget target = AssignmentTarget::Value(
        *context.registry, context.access, lease.Value(), &keyed, *context.allocator);
    return WriteReflected(writer, target);
}

// complex 충돌 메시 쿠킹 입력이다(PhysicsModule 7.1.30절 PH6e5a — UE ComplexCollisionMesh). mesh가
// null이면 없다(이 메시 충돌 LOD를 쓴다).
struct ComplexMeshInput {
    ObjectHandle mesh{};
    AssetId asset{};
    PackageBulkSource* bulk = nullptr;
    // 대상 메시 충돌 LOD의 쿠킹 입력이다(대상 lodForCollision을 대상 쿠킹 LOD 번호로 옮겨 자름).
    LodInput input;
    // 대상 입력의 키 조각이다(asset id·원본 정체성·유효 빌드 설정·섹션 키·lodForCollision).
    ContentHash key{};
};

// complex 충돌 메시 실패다(CookFail에 진단 related = 대상 패키지 id — 이 메시 실패와 가른다).
Result<void> ComplexFail(const CookContext& context, AssetId target, AssetDiagnosticCode code,
                         ErrorCode error, uint64 detail = 0) noexcept {
    auto failed = CookFail(context, code, error, detail);
    if (context.failure != nullptr) {
        context.failure->related = target;
    }

    return failed;
}

// complexCollisionMesh를 푼다(주 메시 읽기 Borrow 밖에서 — 의존 Open이 패키지를 연다): 비었거나 이
// 메시 자신(self)이면 없음이다. 같은 패키지의 다른 StaticMesh면 이 패키지 bulk 원본, 다른 패키지면
// 그 bulk 원본(Build 의존 — 없으면 Open)과 대상 충돌 LOD 입력·키 조각을 채운다(UE
// ComplexCollisionMesh != this — 패키지와 무관). 오류(진단은 context.failure, related = 대상 패키지
// id): 의존을 열 수 없음·dependencies 없음·대상이 StaticMesh가 아님·패키지 밖 객체
// MissingDependency, 대상 원본 LOD 수 상한 초과 InvalidSetting, 대상 LOD 입력 없음 InvalidSource,
// Registry·할당 오류.
Result<void> ResolveComplexMesh(CookContext& context, NamePool& names, Name profileName,
                                ObjectHandle self, ObjectHandle complex,
                                ComplexMeshInput& out) noexcept {
    out = ComplexMeshInput{};
    if (complex.IsNull() || complex == self) {
        return Result<void>::Success();
    }

    ObjectRegistry& registry = *context.registry;
    const ObjectAccessContext& access = context.access;
    auto id = OutermostPackageId(registry, access, complex);
    if (!id) {
        return CookFail(context, AssetDiagnosticCode::MissingDependency, id.Error());
    }

    if (id.Value().IsNull()) {
        return CookFail(context, AssetDiagnosticCode::MissingDependency,
                        ErrorCode::InvalidArgument);
    }

    const AssetId target = id.Value();
    auto outermost = registry.GetOutermost(access, complex);
    if (!outermost) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           outermost.Error());
    }

    PackageBulkSource* bulk = nullptr;
    if (outermost.Value() == context.package) {
        bulk = context.bulkSource;
    } else if (context.dependencies == nullptr) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           ErrorCode::InvalidArgument);
    } else {
        bulk = context.dependencies->BulkSource(target);
        if (bulk == nullptr) {
            AssetDiagnostic failure;
            if (auto opened = context.dependencies->Open(target, &failure); !opened) {
                return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                                   opened.Error());
            }

            bulk = context.dependencies->BulkSource(target);
        }
    }

    if (bulk == nullptr) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           ErrorCode::NotFound);
    }

    auto type = registry.AcquireType(access, complex);
    if (!type || type.Value().Id() != TypeIdOf<StaticMesh>()) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           type ? ErrorCode::TypeMismatch : type.Error());
    }

    auto borrowed = registry.Resolve<StaticMesh>(access, complex);
    if (!borrowed) {
        return ComplexFail(context, target, AssetDiagnosticCode::MissingDependency,
                           borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, value.Error());
    }

    const StaticMesh& mesh = *value.Value();
    Array<LodInput> inputs(*context.allocator);
    if (mesh.sourceLods.Size() > StaticMeshMaxLods) {
        return ComplexFail(context, target, AssetDiagnosticCode::InvalidSetting,
                           ErrorCode::InvalidArgument, mesh.sourceLods.Size());
    }

    if (auto selected = SelectLodInputs(mesh, profileName, inputs, nullptr); !selected) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, selected.Error());
    }

    if (inputs.IsEmpty()) {
        return ComplexFail(context, target, AssetDiagnosticCode::InvalidSource,
                           ErrorCode::InvalidArgument);
    }

    const uint32 collision = StaticMeshCollisionLod(
        mesh_cook::MapLod(inputs.View(), mesh.lodForCollision), inputs.Size());
    out.input = inputs[collision];
    // 충돌용 빌드에는 라이트맵 UV가 필요 없다(그 경고가 이 메시 쿠킹에 섞이지 않게 —
    // Docs/Design/Ignis 14.7.2절).
    out.input.build.generateLightmapUVs = false;
    NuggetKeyWriter writer;
    writer.WriteGuid(target.value);
    writer.WriteBool(out.input.baked);
    const MeshSourceData& data = InputData(mesh, out.input);
    if (auto written = mesh_cook::WriteSourceKey(writer, names, data); !written) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, written.Error());
    }

    if (auto written = WriteBuildSettingsKey(context, writer, out.input.build); !written) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, written.Error());
    }

    mesh_cook::WriteSectionKey(writer, mesh.sectionInfo.View(), out.input.sourceLod,
                               data.polygonGroupCount);
    writer.WriteI64(mesh.lodForCollision);
    auto key = writer.Finish();
    if (!key) {
        return ComplexFail(context, target, AssetDiagnosticCode::None, key.Error());
    }

    out.mesh = complex;
    out.asset = target;
    out.bulk = bulk;
    out.key = key.Value();
    return Result<void>::Success();
}

// 지역 키다(5.5.2절 10 — 머리, TypeId, 버전들, 색 형식·장치, 쿠킹 LOD마다 원본 정체성·유효 설정·
// 슬롯 이름·섹션 정보). mesh는 읽기 Borrow 안의 객체다.
// 물리 쿠킹 형상 입력(7.1.30절 PH6e3b — 물리 형식 필드 전부, convex마다 bulk 정체성·transform bit,
// lodForCollision, complex 삼각형을 쓰는지, complex 충돌 메시 키 조각)도 든다.
Result<ContentHash> LocalKey(const CookContext& context, NamePool& names, const StaticMesh& mesh,
                             Span<const LodInput> inputs, Span<const StringView> slots,
                             MeshColorFormat color, bool device, Span<const ConvexInput> convexes,
                             bool complexTriangles, const ComplexMeshInput& complex,
                             const PhysicsSettings& physics) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, StaticMeshNuggetProcessorId, context.nuggets->ProjectGeneration());
    writer.WriteGuid(TypeIdOf<StaticMesh>());
    writer.WriteU32(StaticMeshBuildVersion);
    writer.WriteU32(MeshMikkTSpacePatchVersion);
    writer.WriteU32(MeshBuildThresholdVersion);
    writer.WriteU32(MeshLightmapUvLayoutVersion);
    writer.WriteU32(static_cast<uint32>(color));
    writer.WriteBool(device);
    writer.WriteList(slots.Size());
    for (StringView slot : slots) {
        writer.WriteString(slot);
    }

    writer.WriteList(inputs.Size());
    for (const LodInput& input : inputs) {
        const MeshSourceData& data = InputData(mesh, input);
        writer.WriteBool(input.baked);
        if (auto written = mesh_cook::WriteSourceKey(writer, names, data); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        if (auto written = WriteBuildSettingsKey(context, writer, input.build); !written) {
            return Result<ContentHash>::Failure(written.Error());
        }

        mesh_cook::WriteSectionKey(writer, mesh.sectionInfo.View(), input.sourceLod,
                                   data.polygonGroupCount);
    }

    const CookedShapeFormat format =
        CurrentCookedShapeFormat(physics.collisionMarginFraction, physics.collisionMarginMax);
    writer.WriteU64(format.libraryVersion);
    writer.WriteU64(format.libraryCommit);
    writer.WriteU32(format.libraryPatch);
    writer.WriteU32(format.schema);
    writer.WriteU32(format.axisMapping);
    writer.WriteU32(format.unitConversion);
    writer.WriteF32(format.collisionMarginFraction);
    writer.WriteF32(format.collisionMarginMax);
    writer.WriteI64(mesh.lodForCollision);
    writer.WriteBool(complexTriangles);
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

    return writer.Finish();
}

// 쿠킹 LOD 하나의 결과다(빌드·패킹 또는 적중 값 — bytes는 data 덩어리).
struct CookedLod {
    explicit CookedLod(Allocator& allocator) noexcept : lod(allocator), bytes(allocator) {
    }

    StaticMeshRenderLod lod;
    Array<uint8> bytes;
};

// 쿠킹 결과 전체다.
struct CookedMesh {
    explicit CookedMesh(Allocator& allocator) noexcept
        : allocator(&allocator), lods(allocator), warnings(allocator), convexShapes(allocator),
          triangleShape(allocator), triangleSlots(allocator) {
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
    // 충돌 삼각형이 있어야 했는지다(삼각형 경고 — 머리에 실린다).
    bool trianglesExpected = false;
};

// 충돌 LOD(쿠킹 형식으로 패킹한 byte)의 삼각형을 쿠킹해 out에 둔다(7.1.30절 PH6e3b — 이 메시
// LOD와 complex 충돌 메시 LOD가 같이 쓴다). 충돌 삼각형이 없으면 아무것도 하지 않는다. 실행 중과
// 같은 거부(InvalidArgument)는 빈 형상(경고는 경고 단계), 그 밖은 오류다(일시 오류를 너겟에 굳히지
// 않는다). 오류: 할당·쿠킹 오류.
Result<void> CookCollisionTriangles(const StaticMeshRenderLod& lod, Span<const uint8> bytes,
                                    const PhysicsSettings& settings, Allocator& allocator,
                                    CookedMesh& out) noexcept {
    if (StaticMeshCollisionTriangleCount(lod) == 0) {
        return Result<void>::Success();
    }

    out.trianglesExpected = true;
    Array<Vec3d> vertices(allocator);
    Array<uint32> indices(allocator);
    Array<uint16> slots(allocator);
    if (auto extracted = ExtractStaticMeshCollisionTriangles(lod, bytes, vertices, indices, &slots);
        !extracted) {
        return extracted;
    }

    CookedShape shape(allocator);
    auto made =
        CookTriangleMeshShape(vertices.View(), indices.View(), settings, shape, slots.View());
    if (made) {
        out.triangleShape = Move(shape.bytes);
        out.triangleSlots = Move(shape.materialSlots);
        return Result<void>::Success();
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

// 장치 없는 프로파일: stream·data를 비운다(섹션·정점 수·bounds는 남는다 — 5.5.2절 3).
void StripStreams(StaticMeshRenderLod& lod) noexcept {
    lod.data = BulkDataRef{};
    lod.positions = MeshRenderStream{};
    lod.tangentBasis = MeshRenderStream{};
    lod.colors = MeshRenderStream{};
    lod.indices = MeshRenderStream{};
    lod.indexFormat = 0;
    lod.texCoords.Clear();
}

// 적중 값을 받아들일 수 있으면 cooked에 채운다(5.5.2절 10 — 아니면 false). 오류는 할당 실패뿐이다.
// 물리 부분(7.1.30절 PH6e3b)은 LOD 값 뒤 0이 아닌 크기만 convex 순서, 삼각형 순이고 convex 수가
// convexCount여야 한다.
Result<bool> AcceptHit(const NuggetCacheGetResult& got, usize lodCount, bool device,
                       usize convexCount, Allocator& allocator, CookedMesh& cooked) noexcept {
    if (got.values.IsEmpty() || got.values[0].id != NuggetSccValueId(0, 0)) {
        return Result<bool>::Success(false);
    }

    StaticMeshRenderData shape(allocator);
    Array<MeshCookWarning> warnings(allocator);
    StaticMeshNuggetPhysics physics(allocator);
    if (auto read =
            ReadStaticMeshNuggetHeader(got.values[0].bytes.View(), shape, warnings, physics);
        !read) {
        return read.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(read.Error())
                                                      : Result<bool>::Success(false);
    }

    usize physicsParts = physics.triangleBytes != 0 ? 1 : 0;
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
    int32 minLod = 0;
    int32 numStreamedLods = 0;
    int32 lodForCollision = 0;
    int32 lightMapResolution = 0;
    int32 lightMapCoordinateIndex = 0;
};

// 에디터 객체의 renderData·플랫폼 값을 되돌린다(할당하지 않는다). 에디터 패키지의 renderData는 늘
// 비어 있으므로(쿠킹 데이터 — 임포트가 비운다) 빈 값으로 되돌린다(텍스처 platformData와 같다).
Result<void> Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                     ObjectHandle handle, const SavedFields& saved) noexcept {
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
    mesh.minLod.defaultValue = saved.minLod;
    mesh.numStreamedLods.defaultValue = saved.numStreamedLods;
    mesh.lodForCollision = saved.lodForCollision;
    mesh.lightMapResolution = saved.lightMapResolution;
    mesh.lightMapCoordinateIndex = saved.lightMapCoordinateIndex;
    return Result<void>::Success();
}

} // namespace

Result<void> WriteStaticMeshNuggetHeader(const StaticMeshRenderData& renderData,
                                         Span<const MeshCookWarning> warnings,
                                         const StaticMeshNuggetPhysics& physics,
                                         Array<uint8>& out) noexcept {
    out.Clear();
    if (renderData.lods.Size() > StaticMeshMaxLods ||
        warnings.Size() > mesh_cook::HeaderMaxWarnings ||
        physics.convexBytes.Size() > CollisionMaxElements) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ByteWriter writer(out);
    writer.WriteU32LE(StaticMeshNuggetHeaderVersion);
    writer.WriteU32LE(static_cast<uint32>(renderData.lods.Size()));
    mesh_cook::PutHeaderBounds(writer, renderData.box, renderData.sphereRadius);
    mesh_cook::PutHeaderWarnings(writer, warnings);
    for (const StaticMeshRenderLod& lod : renderData.lods) {
        if (!mesh_cook::FitsHeaderLod(lod)) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        mesh_cook::PutHeaderLodStreams(writer, lod);
        mesh_cook::PutHeaderLodIndices(writer, lod);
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

    return writer.Status();
}

Result<void> ReadStaticMeshNuggetHeader(Span<const uint8> bytes, StaticMeshRenderData& out,
                                        Array<MeshCookWarning>& warnings,
                                        StaticMeshNuggetPhysics& physics) noexcept {
    out.lods.Clear();
    warnings.Clear();
    physics.convexBytes.Clear();
    physics.triangleBytes = 0;
    physics.trianglesExpected = false;
    physics.triangleSlots.Clear();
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

    for (uint32 index = 0; index < lodCount; ++index) {
        StaticMeshRenderLod lod(out.lods.GetAllocator());
        if (auto read = mesh_cook::ReadHeaderLodStreams(reader, lod); !read) {
            return read;
        }

        if (auto read = mesh_cook::ReadHeaderLodIndices(reader, lod); !read) {
            return read;
        }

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

void StaticMeshAutoScreenSizes(Span<float> out) noexcept {
    float power = 1.0f;
    for (usize index = 0; index < out.Size(); ++index) {
        if (index == 0) {
            out[index] = StaticMeshLod0ScreenSize;
            continue;
        }

        power *= StaticMeshAutoLodPowerBase;
        out[index] = power > out[index - 1] ? out[index - 1] / 2.0f : power;
    }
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
    ComplexMeshInput complex;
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
        }

        if (complexTriangles) {
            if (auto resolved = ResolveComplexMesh(context, *names, profileName, asset.Value(),
                                                   complexHandle, complex);
                !resolved) {
                return resolved;
            }
        }
    }

    // 2. LOD 입력·키·조회·(미적중이면) 원본 로드 — 읽기 Borrow 안.
    Array<LodInput> inputs(allocator);
    Array<MeshCookWarning> selection(allocator);
    Array<NameLease> slotLeases(allocator);
    Array<StringView> slots(allocator);
    Array<MeshSource> sources(allocator);
    Array<ConvexInput> convexInputs(allocator);
    Array<Array<MeshBuildSectionInfo>> buildSections(allocator);
    Array<Array<MeshSectionInfo>> packSections(allocator);
    SavedFields saved;
    bool autoScreen = true;
    int32 minLod = 0;
    int32 numStreamed = 0;
    int32 lodForCollision = 0;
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

        saved.minLod = mesh.minLod.defaultValue;
        saved.numStreamedLods = mesh.numStreamedLods.defaultValue;
        saved.lodForCollision = mesh.lodForCollision;
        saved.lightMapResolution = mesh.lightMapResolution;
        saved.lightMapCoordinateIndex = mesh.lightMapCoordinateIndex;
        autoScreen = mesh.autoComputeLodScreenSize;
        minLod = mesh.minLod.Resolve(profileName);
        numStreamed = mesh.numStreamedLods.Resolve(profileName);
        lodForCollision = mesh.lodForCollision;
        if (auto selected = SelectLodInputs(mesh, profileName, inputs, &selection); !selected) {
            return CookFail(context, AssetDiagnosticCode::None, selected.Error());
        }

        if (inputs.IsEmpty()) {
            return CookFail(context, AssetDiagnosticCode::InvalidSource,
                            ErrorCode::InvalidArgument);
        }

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
            if (auto chosen = mesh_cook::ChooseSections(mesh.sectionInfo.View(), input.sourceLod,
                                                        InputData(mesh, input).polygonGroupCount,
                                                        build, pack);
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
                         convexInputs.View(), complexTriangles, complex, physics_);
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
                if (auto loaded =
                        source.Load(InputData(mesh, input), *context.bulkSource, *names, &failure);
                    !loaded) {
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
    // 충돌 LOD(쿠킹 LOD 번호 — 쿠킹 패키지의 lodForCollision을 로드가 자르는 값과 같다).
    const uint32 collisionLod =
        StaticMeshCollisionLod(mesh_cook::MapLod(inputs.View(), lodForCollision), inputs.Size());
    const PhysicsSettings& physicsSettings = physics_;
    if (rebuild) {
        if (auto reserved = builtMesh.lods.TryReserve(inputs.Size()); !reserved) {
            return CookFail(context, AssetDiagnosticCode::None, reserved.Error());
        }

        for (usize index = 0; index < inputs.Size(); ++index) {
            StaticMeshBuildInput build;
            build.source = &sources[index];
            build.settings = inputs[index].build;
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
            if (auto done = BuildStaticMeshLod(build, built, &failure); !done) {
                return CookFail(context, failure.code, done.Error(), index);
            }

            for (const MeshDiagnostic& warning : built.warnings) {
                if (auto pushed = builtMesh.warnings.TryPushBack(
                        MeshCookWarning{warning.code, static_cast<uint32>(index)});
                    !pushed) {
                    return CookFail(context, AssetDiagnosticCode::None, pushed.Error());
                }
            }

            CookedLod lod(allocator);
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
                if (auto cookedTriangles = CookCollisionTriangles(
                        lod.lod, lod.bytes.View(), physicsSettings, allocator, builtMesh);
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

        // complex 충돌 메시 충돌 LOD를 그 패키지 bulk로 빌드·패킹해 삼각형을 굽는다(7.1.30절
        // PH6e5a — 그 메시의 섹션 정보·빌드 설정, 색 형식은 이 처리기 값).
        if (!complex.mesh.IsNull()) {
            MeshSource source(allocator);
            Array<MeshBuildSectionInfo> build(allocator);
            Array<MeshSectionInfo> pack(allocator);
            Array<NameLease> complexLeases(allocator);
            Array<StringView> complexSlots(allocator);
            {
                auto borrowed = registry.Resolve<StaticMesh>(access, complex.mesh);
                if (!borrowed) {
                    return ComplexFail(context, complex.asset,
                                       AssetDiagnosticCode::MissingDependency, borrowed.Error());
                }

                auto value = borrowed.Value().Get();
                if (!value) {
                    return ComplexFail(context, complex.asset, AssetDiagnosticCode::None,
                                       value.Error());
                }

                const StaticMesh& target = *value.Value();
                const MeshSourceData& data = InputData(target, complex.input);
                MeshDiagnostic failure;
                if (auto loaded = source.Load(data, *complex.bulk, *names, &failure); !loaded) {
                    return ComplexFail(context, complex.asset, AssetDiagnosticCode::InvalidSource,
                                       loaded.Error(), complex.input.sourceLod);
                }

                if (auto acquired = mesh_cook::AcquireSlotNames(*names, target.materialSlots,
                                                                complexLeases, complexSlots);
                    !acquired) {
                    return CookFail(context, AssetDiagnosticCode::None, acquired.Error());
                }

                if (auto chosen = mesh_cook::ChooseSections(target.sectionInfo.View(),
                                                            complex.input.sourceLod,
                                                            data.polygonGroupCount, build, pack);
                    !chosen) {
                    return CookFail(context, AssetDiagnosticCode::None, chosen.Error());
                }
            }

            StaticMeshBuildInput input;
            input.source = &source;
            input.settings = complex.input.build;
            input.slotNames = complexSlots.View();
            input.sectionInfo = build.View();
            input.scratch = &allocator;
            StaticMeshBuildResult built(allocator);
            MeshDiagnostic failure;
            // 대상 LOD 빌드도 빌드 수에 센다(적중이면 오르지 않는다 — 시험이 본다).
            ++builds_;
            if (auto done = BuildStaticMeshLod(input, built, &failure); !done) {
                return ComplexFail(context, complex.asset, failure.code, done.Error(),
                                   complex.input.sourceLod);
            }

            CookedLod packed(allocator);
            if (auto made = PackStaticMeshLod(built, complex.input.build, pack.View(), color,
                                              packed.bytes, packed.lod);
                !made) {
                return CookFail(context, AssetDiagnosticCode::None, made.Error());
            }

            if (auto cookedTriangles = CookCollisionTriangles(
                    packed.lod, packed.bytes.View(), physicsSettings, allocator, builtMesh);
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

        if (auto written = WriteStaticMeshNuggetHeader(shape, builtMesh.warnings.View(),
                                                       physicsSizes, builtHeader);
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

    // 5. 화면 크기(너겟 밖 — 5.5.2절 8).
    float screenSizes[StaticMeshMaxLods] = {};
    const Span<float> screens(screenSizes, cooked.lods.Size());
    if (autoScreen) {
        StaticMeshAutoScreenSizes(screens);
    } else {
        for (usize index = 0; index < cooked.lods.Size(); ++index) {
            screens[index] = inputs[index].screenSize;
        }
    }

    // 6. renderData·플랫폼 값을 채우고 쓰고, 성공·실패 모두 되돌린다.
    CookChainedBulkSource bulk(allocator, context.bulkSource);
    Result<void> filled = Result<void>::Success();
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
        // 버려 채널 수를 셀 수 없고 라이트맵을 그리지도 않으므로 값을 그대로 둔다.
        if (device) {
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

        mesh.minLod.defaultValue = mesh_cook::MapLod(inputs.View(), minLod);
        mesh.numStreamedLods.defaultValue = numStreamed;
        mesh.lodForCollision = mesh_cook::MapLod(inputs.View(), lodForCollision);
        StaticMeshRenderData& data = mesh.renderData;
        data.lods.Clear();
        data.box = cooked.box;
        data.sphereRadius = cooked.sphereRadius;
        if (filled) {
            filled = data.lods.TryReserve(cooked.lods.Size());
        }

        for (usize index = 0; filled && index < cooked.lods.Size(); ++index) {
            CookedLod& source = cooked.lods[index];
            StaticMeshRenderLod lod = Move(source.lod);
            lod.screenSize = screens[index];
            if (device) {
                auto added = bulk.Add(source.bytes.View());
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
                filled = physics.triangleSlots.TryAppend(cooked.triangleSlots.View());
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
        written = CookFail(context, AssetDiagnosticCode::None, filled.Error());
    }

    Result<void> restored = Restore(registry, access, asset.Value(), saved);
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
            values.TryReserve(builtMesh.lods.Size() + builtMesh.convexShapes.Size() + 2);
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

    // 물리 부분은 LOD 값 뒤 0이 아닌 것만 convex 순서, 삼각형 순이다(머리 판 3이 크기를 담는다).
    for (usize index = 0; index <= builtMesh.convexShapes.Size(); ++index) {
        Array<uint8>& bytes = index == builtMesh.convexShapes.Size()
                                  ? builtMesh.triangleShape
                                  : builtMesh.convexShapes[index];
        if (bytes.IsEmpty()) {
            continue;
        }

        NuggetValue part(allocator);
        part.id = NuggetSccValueId(0, static_cast<uint32>(values.Size()));
        part.bytes = Move(bytes);
        (void)values.TryPushBack(Move(part));
    }

    return mesh_cook::PutNuggets(context, sccKey, assetId, values.View());
}

void StaticMeshCookProcessor::WriteSettingsKey(NuggetKeyWriter& writer,
                                               const AssetIndexEntry& entry) const noexcept {
    (void)entry;
    cook_physics::WriteCookedShapeFormatKey(writer, physics_);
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
