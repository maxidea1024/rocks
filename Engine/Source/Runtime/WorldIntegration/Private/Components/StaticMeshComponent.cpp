#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 정적 메시 컴포넌트다(Docs/Design/EngineRuntime 30.3절, D2b). 메시 로드는 33장
// ComponentAssetLoader다. 렌더·충돌 연결은 30.6절이다.
namespace rocks {

namespace {

constexpr LogCategory LogStaticMeshLoad{"WorldIntegration.StaticMeshLoad"};

// 메시 형상 공통 값을 원소에 옮긴다(UE FKShapeElem — 7.1.26절).
template <class Shape>
BodyShapeElement WithShapeFlags(BodyShapeElement element, const Shape& shape) noexcept {
    element.collisionEnabled = shape.collisionEnabled;
    element.contributeToMass = shape.contributeToMass;
    return element;
}

// Release 구성(UE Shipping)은 실행 중 convex hull을 만들지 않는다(계획 16.4절 — 쿠킹 형상 PH6e
// 전까지 미룬다, 7.1.27절).
constexpr bool RuntimeConvexHulls = !ROCKS_BUILD_RELEASE;

// 쿠킹 형상 하나를 읽는다(PhysicsModule 7.1.30절 PH6e3b — 형식·byte 사본·해시 = bulk 해시).
// 오류: bulk를 못 읽음(그 오류 — Warning), 할당 실패.
Result<SharedPtr<CookedShape>> ReadCookedShape(const StaticMeshCookedCollision& cooked,
                                               const BulkDataRef& ref, const Package& package,
                                               Allocator& allocator, const char* what, usize index,
                                               Span<const uint16> materialSlots = {}) noexcept {
    using ShapeResult = Result<SharedPtr<CookedShape>>;
    auto bytes = package.BulkBytes(ref);
    if (!bytes) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh cooked {What} shape {Index} bulk could not be read: {Error}",
                     what, static_cast<uint64>(index), ErrorCodeName(bytes.Error()));
        return ShapeResult::Failure(bytes.Error());
    }

    auto made = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    if (!made) {
        return ShapeResult::Failure(made.Error());
    }

    if (auto copied = made.Value()->bytes.TryAppend(bytes.Value()); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    made.Value()->format = cooked.format;
    made.Value()->hash = ref.hash;
    if (auto copied = made.Value()->materialSlots.TryAppend(materialSlots); !copied) {
        return ShapeResult::Failure(copied.Error());
    }

    return ShapeResult::Success(Move(made.Value()));
}

// convex 하나를 원소로 바꾼다. 점은 bulk에서 읽고 UE 쿠킹처럼 원소 transform을 구워 메시 공간으로
// 둔다(UE GetCookInfoConvex — BodySetup.cpp:285-296, 쿠킹과 같은 BakeConvexPoints). transform이
// 유효하지 않으면 UE처럼 단위 transform이고 Warning이다. shape는 그 convex의 쿠킹 형상(없으면
// 빈다 — 7.1.30절 PH6e3b)이고 원천 점과 함께 원소에 붙는다(개발 구성 — 불일치 대체 원천).
// 실행 중 hull을 만드는 구성(RuntimeConvexHulls — Release 아님)에서만 부른다.
[[maybe_unused]] Result<void> ReadConvexElement(const CollisionConvex& convex, usize index,
                                                const Package& package,
                                                SharedPtr<CookedShape> shape,
                                                StaticMeshLoadInfo& out) noexcept {
    Allocator& allocator = out.collisionElements.GetAllocator();
    ConvexGeometry geometry(allocator);
    CollisionDiagnostic failure;
    if (auto loaded = LoadConvexGeometry(convex, package, geometry, &failure); !loaded) {
        // 손상 원인(issue·관련 번호)을 남긴다. 로드 실패 Warning은 통지가 따로 남긴다.
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh convex element {Index} bulk could not be read: {Error} "
                     "({Issue}, related {Related})",
                     static_cast<uint64>(index), ErrorCodeName(loaded.Error()),
                     CollisionIssueName(failure.issue), failure.related);
        return loaded;
    }

    auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    bool identity = false;
    if (auto baked = BakeConvexPoints(convex, geometry, points.Value()->points, identity); !baked) {
        return baked;
    }

    if (identity) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh convex element has an invalid transform; using identity");
    }

    BodyShapeElement element = BodyShapeElement::Convex(Move(points.Value()));
    element.cooked = Move(shape);
    return out.collisionElements.TryPushBack(WithShapeFlags(element, convex));
}

// Release 구성은 실행 중 메시 형상을 만들지 않으므로 삼각형도 읽지 않는다(7.1.29절 PH6d1b).
constexpr bool RuntimeTriangleMeshes = !ROCKS_BUILD_RELEASE;

const char* TriangleMeshDeferralName(TriangleMeshDeferral deferral) noexcept {
    switch (deferral) {
    case TriangleMeshDeferral::None:
        return "None";
    case TriangleMeshDeferral::RuntimeCooking:
        return "RuntimeCooking";
    case TriangleMeshDeferral::StreamedLod:
        return "StreamedLod";
    case TriangleMeshDeferral::NoRenderStreams:
        return "NoRenderStreams";
    case TriangleMeshDeferral::NoRenderLods:
        return "NoRenderLods";
    }

    return "Unknown";
}

// 렌더 데이터 손상을 남기고 그 오류를 돌려준다. 손상 LOD는 진단의 index(LOD 수·bounds면
// MeshNoIndex)이고 collisionLod는 읽던 충돌 LOD다.
Result<void> ReportCorruptRenderData(Result<void> failed, uint32 collisionLod,
                                     const MeshDiagnostic& failure) noexcept {
    Log::Warning(LogStaticMeshLoad,
                 "Static mesh render data is corrupt while reading collision LOD {CollisionLod}: "
                 "{Error} ({Issue}, LOD {Lod}, item {Item})",
                 collisionLod, ErrorCodeName(failed.Error()), MeshIssueName(failure.issue),
                 failure.index, failure.count);
    return failed;
}

// 충돌 LOD의 충돌 켠 섹션 삼각형을 읽는다(7.1.29절 PH6d1b — UE GetPhysicsTriMeshData). 정점은
// LOD 위치 전부, 삼각형은 v0·v1을 바꾼 기하 앞면 순서다(쿠킹과 같은
// ExtractStaticMeshCollisionTriangles — UE bFlipNormals, StaticMesh.cpp:9343).
Result<void> ReadTriangleSource(const StaticMesh& mesh, const Package* package,
                                StaticMeshLoadInfo& out) noexcept {
    const Array<StaticMeshRenderLod>& lods = mesh.renderData.lods;
    if (lods.IsEmpty()) {
        out.deferredTriangles = TriangleMeshDeferral::NoRenderLods;
        return Result<void>::Success();
    }

    MeshDiagnostic failure;
    const uint32 lodIndex = StaticMeshCollisionLod(mesh.lodForCollision, lods.Size());
    if (auto valid = ValidateStaticMeshRenderData(mesh.renderData, &failure); !valid) {
        return ReportCorruptRenderData(Move(valid), lodIndex, failure);
    }

    const StaticMeshRenderLod& lod = lods[lodIndex];
    if (StaticMeshCollisionTriangleCount(lod) == 0) {
        return Result<void>::Success();
    }

    if (lod.data.IsEmpty()) {
        out.deferredTriangles = TriangleMeshDeferral::NoRenderStreams;
        return Result<void>::Success();
    }

    if constexpr (!RuntimeTriangleMeshes) {
        out.deferredTriangles = TriangleMeshDeferral::RuntimeCooking;
        return Result<void>::Success();
    }

    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto bytes = package->BulkBytes(lod.data);
    if (!bytes) {
        // 스트리밍 bulk는 메모리에 없다(쿠킹 삼각형이 없을 때 — 범위 읽기는 PH6e4).
        if (bytes.Error() == ErrorCode::Unsupported) {
            out.deferredTriangles = TriangleMeshDeferral::StreamedLod;
            return Result<void>::Success();
        }

        Log::Warning(LogStaticMeshLoad,
                     "Static mesh collision LOD {Lod} bulk could not be read: {Error}", lodIndex,
                     ErrorCodeName(bytes.Error()));
        return Result<void>::Failure(bytes.Error());
    }

    const Span<const uint8> data = bytes.Value();
    if (auto checked = ValidateStaticMeshIndices(lod, lodIndex, data, &failure); !checked) {
        return ReportCorruptRenderData(Move(checked), lodIndex, failure);
    }

    Allocator& allocator = out.collisionElements.GetAllocator();
    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TriangleMeshData& triangles = *made.Value();
    if (auto extracted = ExtractStaticMeshCollisionTriangles(
            lod, data, triangles.vertices, triangles.indices, &triangles.materialSlots);
        !extracted) {
        return extracted;
    }

    out.triangles = Move(made.Value());
    return Result<void>::Success();
}

// 메시 complex 삼각형을 읽는다(7.1.29절 PH6d1b, 쿠킹 형상 7.1.30절 PH6e3b). 쿠킹 삼각형이 있으면
// 쿠킹 형상을 붙이고 미룸이 없다(스트리밍 LOD·stream 없는 LOD·Release에서도). 개발 구성은 LOD
// 삼각형을 읽을 수 있으면 원천으로 함께 둔다(못 읽는 미룸 이유는 원천 없음으로 끝난다).
Result<void> ReadTriangleMesh(const StaticMesh& mesh, const Package* package,
                              StaticMeshLoadInfo& out) noexcept {
    // SimpleAsComplex에 단순 형상이 있으면 complex 형상을 만들지 않는다(쿠킹과 같은 판정).
    if (!StaticMeshUsesComplexTriangles(mesh.complexity, mesh.simpleCollision)) {
        return Result<void>::Success();
    }

    const StaticMeshCookedCollision& cooked = mesh.cookedCollision;
    if (!cooked.IsPresent() || cooked.triangles.IsEmpty()) {
        return ReadTriangleSource(mesh, package, out);
    }

    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto shape =
        ReadCookedShape(cooked, cooked.triangles, *package, out.collisionElements.GetAllocator(),
                        "triangle mesh", 0, cooked.triangleSlots.View());
    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    out.cookedTriangles = Move(shape.Value());
    if constexpr (!RuntimeTriangleMeshes) {
        return Result<void>::Success();
    }

    if (auto read = ReadTriangleSource(mesh, package, out); !read) {
        return read;
    }

    out.deferredTriangles = TriangleMeshDeferral::None;
    return Result<void>::Success();
}

// 삼각형을 target에 넣는다. 원천이 allocator 것이면 포인터를 나누고(바꾸지 않는 원천 — 같은 메시
// 컴포넌트들의 body가 물리 장면 공유 형상 하나를 쓴다, PhysicsModule 7.1.30절 PH6e2), 다른
// 할당기 것(호출자 지역 할당기 — 시험·도구)이면 allocator의 새 버퍼로 깊게 복사한다(원천 수명이 그
// 할당기에 묶이지 않게). source가 비면 target도 빈다.
Result<void> ShareOrCopyTriangles(const SharedPtr<TriangleMeshData>& source, Allocator& allocator,
                                  SharedPtr<TriangleMeshData>& target) noexcept {
    target.Reset();
    if (!source) {
        return Result<void>::Success();
    }

    if (&source->vertices.GetAllocator() == &allocator) {
        target = source;
        return Result<void>::Success();
    }

    auto made = SharedPtr<TriangleMeshData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto copied = made.Value()->vertices.TryAppend(source->vertices.View()); !copied) {
        return copied;
    }

    if (auto copied = made.Value()->indices.TryAppend(source->indices.View()); !copied) {
        return copied;
    }

    if (auto copied = made.Value()->materialSlots.TryAppend(source->materialSlots.View());
        !copied) {
        return copied;
    }

    target = Move(made.Value());
    return Result<void>::Success();
}

// 쿠킹 형상을 target에 넣는다(삼각형과 같은 규칙 — allocator 것이면 포인터를 나누고, 아니면
// 형식·byte·해시를 깊게 복사한다, PhysicsModule 7.1.30절 PH6e3b). source가 비면 target도 빈다.
Result<void> ShareOrCopyCooked(const SharedPtr<CookedShape>& source, Allocator& allocator,
                               SharedPtr<CookedShape>& target) noexcept {
    target.Reset();
    if (!source) {
        return Result<void>::Success();
    }

    if (&source->bytes.GetAllocator() == &allocator) {
        target = source;
        return Result<void>::Success();
    }

    auto made = SharedPtr<CookedShape>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto copied = made.Value()->bytes.TryAppend(source->bytes.View()); !copied) {
        return copied;
    }

    made.Value()->format = source->format;
    made.Value()->hash = source->hash;
    if (auto copied = made.Value()->materialSlots.TryAppend(source->materialSlots.View());
        !copied) {
        return copied;
    }

    target = Move(made.Value());
    return Result<void>::Success();
}

// 원소 배열을 target 할당기로 복사한다. convex 점·쿠킹 형상은 삼각형과 같은 규칙이다(target
// 할당기 것이면 포인터를 나누고, 아니면 깊게 복사한다).
Result<void> CopyCollisionElements(const Array<BodyShapeElement>& source,
                                   Array<BodyShapeElement>& target) noexcept {
    if (auto reserved = target.TryReserve(source.Size()); !reserved) {
        return reserved;
    }

    Allocator& allocator = target.GetAllocator();
    for (const BodyShapeElement& element : source) {
        BodyShapeElement copy = element;
        if (element.convex && &element.convex->points.GetAllocator() != &allocator) {
            auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
            if (!points) {
                return Result<void>::Failure(points.Error());
            }

            if (auto appended = points.Value()->points.TryAppend(element.convex->points.View());
                !appended) {
                return appended;
            }

            copy.convex = Move(points.Value());
        }

        if (auto cooked = ShareOrCopyCooked(element.cooked, allocator, copy.cooked); !cooked) {
            return cooked;
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)target.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

// 메시 슬롯 머티리얼마다 사슬의 물리 재질 값을 읽는다(PhysicsModule 7.1.32절 PH7b1b — 슬롯
// 머티리얼·사슬·물리 재질은 hard라 메시와 함께 상주). 머티리얼·물리 재질이 없으면 기본 재질이고,
// 쓸 수 없으면(다른 클래스·범위 밖 값) 그 슬롯만 기본 재질과 Warning이다. 오류: 할당 실패.
Result<void> ReadSlotMaterials(ObjectRegistry& registry, const StaticMesh& mesh, AssetId asset,
                               StaticMeshLoadInfo& info) noexcept {
    info.slotMaterials.Clear();
    info.renderSlotMaterials.Clear();
    if (!info.slotMaterials.TryReserve(mesh.materialSlots.Size()) ||
        !info.renderSlotMaterials.TryReserve(mesh.materialSlots.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < mesh.materialSlots.Size(); ++index) {
        BodyMaterial value;
        const ObjectHandle material = mesh.materialSlots[index].material.Handle();
        // 렌더 몫: 슬롯 머티리얼 에셋 id다(머티리얼은 Asset — 대표 에셋이면 id, 아니면 null).
        AssetId renderMaterial{};
        if (!material.IsNull()) {
            auto resolved = registry.Resolve<MaterialBase>(registry.OwnerAccess(), material);
            auto value = resolved ? resolved.Value().Get()
                                  : Result<MaterialBase*>::Failure(resolved.Error());
            if (value) {
                renderMaterial = value.Value()->Id();
            }
        }

        (void)info.renderSlotMaterials.TryPushBack(renderMaterial);
        if (!material.IsNull()) {
            ErrorCode error = ErrorCode::None;
            auto physical =
                ResolveMaterialPhysicalMaterial(registry, registry.OwnerAccess(), material);
            if (!physical) {
                error = physical.Error();
            } else if (!physical.Value().IsNull()) {
                BodyMaterial read;
                if (auto made = ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(),
                                                         physical.Value(), read);
                    made) {
                    value = read;
                } else {
                    error = made.Error();
                }
            }

            if (error != ErrorCode::None) {
                Log::Warning(LogStaticMeshLoad,
                             "Static mesh {Asset} material slot {Slot} physical material is not "
                             "used: {Error} ({Code})",
                             asset, static_cast<uint64>(index), ErrorCodeName(error),
                             DiagPhysMaterialUnresolved);
            }
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)info.slotMaterials.TryPushBack(value);
    }

    return Result<void>::Success();
}

// 같은 메시 객체를 읽은 통지들이 나누는 로드 사본이다(33.5절 공유 값, PhysicsModule 7.1.30절
// PH6e2 — UE 컴포넌트들이 메시의 BodySetup 하나를 쓰는 자리). 넣은 뒤 바꾸지 않는다.
struct SharedStaticMeshLoadInfo final : ComponentAssetShared {
    explicit SharedStaticMeshLoadInfo(Allocator& allocator) noexcept : info(allocator) {
    }

    StaticMeshLoadInfo info;
};

// 메시 객체의 로드 사본을 읽어 공유 값으로 넣는다. 에셋 범위 안에서 읽는다(33.4절). 오류: 메시·
// 패키지 열기·읽기 오류(그 통지만 실패 — 공유하지 않는다), 할당 실패. 공유 값 넣기 실패는
// Warning을 남기고 읽은 사본을 돌려준다(그 통지만 나누지 못한다).
Result<SharedPtr<const SharedStaticMeshLoadInfo>>
ReadSharedMeshLoadInfo(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const SharedStaticMeshLoadInfo>>;
    auto made = SharedPtr<SharedStaticMeshLoadInfo>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    ErrorCode error = ErrorCode::None;
    StaticMeshLoadInfo& info = made.Value()->info;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        auto mesh = registry.Resolve<StaticMesh>(registry.OwnerAccess(), object);
        if (!mesh) {
            error = mesh.Error();
            return;
        }

        auto value = mesh.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        // convex 점 bulk를 읽을 outermost Package다(33.5절 — 패키지는 이미 상주).
        auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
        if (!outermost) {
            error = outermost.Error();
            return;
        }

        auto package = registry.Resolve<Package>(registry.OwnerAccess(), outermost.Value());
        if (!package) {
            error = package.Error();
            return;
        }

        auto packageValue = package.Value().Get();
        if (!packageValue) {
            error = packageValue.Error();
            return;
        }

        if (auto read = ReadStaticMeshLoadInfo(*value.Value(), packageValue.Value(), info); !read) {
            error = read.Error();
            return;
        }

        if (auto slots = ReadSlotMaterials(registry, *value.Value(), ready.asset, info); !slots) {
            error = slots.Error();
            return;
        }

        // 메시 물리 재질이다(hard 참조라 메시와 함께 상주 — PhysicsModule 7.1.31절 PH7a2). 쓸 수
        // 없으면(다른 클래스·범위 밖 값) 메시 로드는 계속하고 기본 재질로 둔다(Warning).
        const ObjectHandle material = value.Value()->physicalMaterial.Handle();
        if (!material.IsNull()) {
            if (auto read = ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), material,
                                                     info.bodyMaterial);
                !read) {
                Log::Warning(LogStaticMeshLoad,
                             "Static mesh {Asset} physical material is not used: {Error} ({Code})",
                             ready.asset, ErrorCodeName(read.Error()), DiagPhysMaterialUnresolved);
            }
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        return ReadResult::Failure(error);
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogStaticMeshLoad, "Static mesh {Asset} load copy is not shared: {Error}",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const SharedStaticMeshLoadInfo>(Move(made.Value())));
}

// 메시 단순 충돌을 원소로 바꾼다(UE CreateGeometry 순서 — ChaosInterfaceUtils.cpp:137–296).
// 쿠킹 형상이 있는 convex는 형상을 붙이고(Release는 쿠킹 형상만 — 7.1.30절 PH6e3b), 없는 convex는
// 개발 구성에서 점으로 만들고 Release에서 미룬다. 쿠킹 convex 수가 다르면 CorruptData다.
Result<void> ReadCollisionElements(const SimpleCollision& collision,
                                   const StaticMeshCookedCollision& cooked, const Package* package,
                                   StaticMeshLoadInfo& out) noexcept {
    const bool hasCooked = cooked.IsPresent();
    if (!hasCooked && (!cooked.convexes.IsEmpty() || !cooked.triangles.IsEmpty())) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh cooked collision has shapes but no cooked format");
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (hasCooked && cooked.convexes.Size() != collision.convexes.Size()) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh cooked collision has {Cooked} convex shapes for {Convexes} "
                     "convex elements",
                     static_cast<uint64>(cooked.convexes.Size()),
                     static_cast<uint64>(collision.convexes.Size()));
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    usize convexes = 0;
    for (usize index = 0; index < collision.convexes.Size(); ++index) {
        const bool cookedConvex = hasCooked && !cooked.convexes[index].IsEmpty();
        convexes += cookedConvex || RuntimeConvexHulls ? 1 : 0;
    }

    if (convexes != 0 && package == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize elements = collision.spheres.Size() + collision.boxes.Size() +
                           collision.capsules.Size() + collision.taperedCapsules.Size() +
                           collision.cylinders.Size() + convexes;
    if (auto reserved = out.collisionElements.TryReserve(elements); !reserved) {
        return reserved;
    }

    for (const CollisionSphere& sphere : collision.spheres) {
        BodyShapeElement element = BodyShapeElement::Sphere(static_cast<double>(sphere.radius));
        element.center = sphere.center;
        if (auto added = out.collisionElements.TryPushBack(WithShapeFlags(element, sphere));
            !added) {
            return added;
        }
    }

    for (const CollisionBox& box : collision.boxes) {
        BodyShapeElement element = BodyShapeElement::Box(box.size * 0.5);
        element.center = box.center;
        element.rotation = box.rotation.ToQuaternion();
        if (auto added = out.collisionElements.TryPushBack(WithShapeFlags(element, box)); !added) {
            return added;
        }
    }

    // 캡슐 반높이는 반구 포함이다(UE FKSphylElem — Length/2 + Radius).
    for (const CollisionCapsule& capsule : collision.capsules) {
        const double radius = static_cast<double>(capsule.radius);
        BodyShapeElement element =
            BodyShapeElement::Capsule(radius, static_cast<double>(capsule.length) * 0.5 + radius);
        element.center = capsule.center;
        element.rotation = capsule.rotation.ToQuaternion();
        if (auto added = out.collisionElements.TryPushBack(WithShapeFlags(element, capsule));
            !added) {
            return added;
        }
    }

    // 테이퍼드 캡슐 반높이는 (Length + Radius0 + Radius1)/2다(7.1.21절).
    for (const CollisionTaperedCapsule& tapered : collision.taperedCapsules) {
        const double radius0 = static_cast<double>(tapered.radius0);
        const double radius1 = static_cast<double>(tapered.radius1);
        BodyShapeElement element = BodyShapeElement::TaperedCapsule(
            radius0, radius1, (static_cast<double>(tapered.length) + radius0 + radius1) * 0.5);
        element.center = tapered.center;
        element.rotation = tapered.rotation.ToQuaternion();
        if (auto added = out.collisionElements.TryPushBack(WithShapeFlags(element, tapered));
            !added) {
            return added;
        }
    }

    // 원기둥(Rocks 추가 — CylinderShape 4.5절 CY2): length는 끝면 사이 전체 길이다.
    for (const CollisionCylinder& cylinder : collision.cylinders) {
        BodyShapeElement element = BodyShapeElement::Cylinder(
            static_cast<double>(cylinder.radius), static_cast<double>(cylinder.length) * 0.5);
        element.center = cylinder.center;
        element.rotation = cylinder.rotation.ToQuaternion();
        if (auto added = out.collisionElements.TryPushBack(WithShapeFlags(element, cylinder));
            !added) {
            return added;
        }
    }

    Allocator& allocator = out.collisionElements.GetAllocator();
    for (usize index = 0; index < collision.convexes.Size(); ++index) {
        const CollisionConvex& convex = collision.convexes[index];
        SharedPtr<CookedShape> shape;
        if (hasCooked && !cooked.convexes[index].IsEmpty()) {
            auto read = ReadCookedShape(cooked, cooked.convexes[index], *package, allocator,
                                        "convex", index);
            if (!read) {
                return Result<void>::Failure(read.Error());
            }

            shape = Move(read.Value());
        }

        if constexpr (RuntimeConvexHulls) {
            if (auto read = ReadConvexElement(convex, index, *package, Move(shape), out); !read) {
                return read;
            }
        } else if (shape) {
            if (auto added = out.collisionElements.TryPushBack(
                    WithShapeFlags(BodyShapeElement::CookedConvex(Move(shape)), convex));
                !added) {
                return added;
            }
        }
    }

    out.deferredConvexes = collision.convexes.Size() - convexes;
    return Result<void>::Success();
}

} // namespace

static_assert(MeshComponent::MaxMaterialSlots == static_cast<int32>(StaticMeshMaxMaterialSlots),
              "MeshComponent slot limit must match the static mesh material slot limit");

Result<void> ReadStaticMeshLoadInfo(const StaticMesh& mesh, const Package* package,
                                    StaticMeshLoadInfo& out) noexcept {
    out.Reset();
    const MeshBounds bounds = StaticMeshExtendedBounds(mesh);
    out.bounds.origin = (bounds.box.min + bounds.box.max) * 0.5;
    out.bounds.boxExtent = (bounds.box.max - bounds.box.min) * 0.5;
    out.bounds.sphereRadius = bounds.sphereRadius;
    out.materialSlotCount = mesh.materialSlots.Size();
    out.complexity = mesh.complexity;
    out.doubleSidedGeometry = mesh.doubleSidedGeometry;
    if (auto copied = CopyBodyCollisionDefaults(mesh.defaultCollision, out.defaultCollision);
        !copied) {
        return copied;
    }

    if (auto read = ReadCollisionElements(mesh.simpleCollision, mesh.cookedCollision, package, out);
        !read) {
        return read;
    }

    return ReadTriangleMesh(mesh, package, out);
}

Result<void> StaticMeshComponent::SetStaticMesh(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    if (auto valid = mesh.Validate(); !valid) {
        return valid;
    }

    if (staticMesh_ == mesh) {
        return Result<void>::Success();
    }

    // UE SetStaticMesh(StaticMeshComponent.cpp:2370) — 게임이 시작된 Static 컴포넌트는 바꾸지
    // 않는다.
    if (auto allowed = CheckDynamicDataChange("staticMesh", false); !allowed) {
        return allowed;
    }

    if (auto assigned = staticMesh_.TryAssign(mesh); !assigned) {
        return assigned;
    }

    // 옛 요청을 놓고 사본을 지운 뒤 새 메시를 요청한다(33.3절 3 — 등록된 동안만).
    ReleaseMeshLoad();
    ClearLoadedMeshInfo();
    MarkRenderStateDirtyIfPresent();
    if (IsRegistered()) {
        RequestMeshLoad();
    }

    return Result<void>::Success();
}

Result<void> StaticMeshComponent::ApplyLoadedMeshInfo(AssetId requested,
                                                      const StaticMeshLoadInfo& info) noexcept {
    // 늦게 끝난 옛 요청이 새 메시에 옛 사본을 붙이지 않게 지금 참조(경로 없는 대표 에셋)와
    // 대조한다(ERD64).
    if (requested.IsNull() || staticMesh_.asset != requested ||
        staticMesh_.objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    // 배열은 컴포넌트 할당기로 복사한다. convex 점·삼각형 원천은 컴포넌트 할당기(= World 할당기 —
    // loader 공유 사본도 같다) 것이면 포인터를 나누고, 아니면 깊게 복사한다(33.5절 공유 값,
    // PhysicsModule 7.1.30절 PH6e2).
    loadedMesh_.Reset();
    if (auto copied = CopyCollisionElements(info.collisionElements, loadedMesh_.collisionElements);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    if (auto copied = ShareOrCopyTriangles(
            info.triangles, loadedMesh_.collisionElements.GetAllocator(), loadedMesh_.triangles);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    if (auto copied =
            ShareOrCopyCooked(info.cookedTriangles, loadedMesh_.collisionElements.GetAllocator(),
                              loadedMesh_.cookedTriangles);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    loadedMesh_.bounds = info.bounds;
    loadedMesh_.materialSlotCount = info.materialSlotCount;
    loadedMesh_.complexity = info.complexity;
    loadedMesh_.deferredConvexes = info.deferredConvexes;
    loadedMesh_.deferredTriangles = info.deferredTriangles;
    loadedMesh_.doubleSidedGeometry = info.doubleSidedGeometry;
    loadedMesh_.bodyMaterial = info.bodyMaterial;
    if (!loadedMesh_.slotMaterials.TryAppend(info.slotMaterials.View()) ||
        !loadedMesh_.renderSlotMaterials.TryAppend(info.renderSlotMaterials.View())) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }
    if (auto copied =
            CopyBodyCollisionDefaults(info.defaultCollision, loadedMesh_.defaultCollision);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    loadedMeshInfo_ = true;
    // 메시 기본 충돌을 자기 값으로 들인다(UE UpdateCollisionFromStaticMesh — Rocks는 사본이
    // 들어올 때가 그 자리다). 아래 물리 재생성이 새 값으로 body를 만든다.
    if (useDefaultCollision_) {
        if (auto used = UseExternalCollision(loadedMesh_.defaultCollision); !used) {
            Log::Warning(LogStaticMeshLoad,
                         "Static mesh {Asset} default collision was not applied: {Error}",
                         requested, ErrorCodeName(used.Error()));
        }
    }

    OnLoadedMeshChanged();
    return Result<void>::Success();
}

BodyMaterial StaticMeshComponent::FallbackBodyMaterial() const noexcept {
    if (!loadedMeshInfo_) {
        return BodyMaterial{};
    }

    // 메시 물리 재질(원천이 있으면 재질이 있다 — 기본 재질은 원천 null)이 먼저다.
    if (!loadedMesh_.bodyMaterial.source.IsNull()) {
        return loadedMesh_.bodyMaterial;
    }

    // 머티리얼 슬롯 0이다(UE GetMaterial(0) — override 머티리얼, 없으면 메시 슬롯 머티리얼).
    if (const BodyMaterial* overridden = OverrideSlotBodyMaterial(0)) {
        return *overridden;
    }

    return loadedMesh_.slotMaterials.IsEmpty() ? BodyMaterial{} : loadedMesh_.slotMaterials[0];
}

Result<void> StaticMeshComponent::BuildTriangleMaterials(Array<BodyMaterial>& out) const noexcept {
    const bool triangles =
        static_cast<bool>(loadedMesh_.triangles) || static_cast<bool>(loadedMesh_.cookedTriangles);
    if (!loadedMeshInfo_ || !triangles || HasOverrideBodyMaterial()) {
        return Result<void>::Success();
    }

    if (auto reserved = out.TryEnsureCapacity(out.Size() + loadedMesh_.slotMaterials.Size());
        !reserved) {
        return reserved;
    }

    for (usize slot = 0; slot < loadedMesh_.slotMaterials.Size(); ++slot) {
        const BodyMaterial* overridden = OverrideSlotBodyMaterial(slot);
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)out.TryPushBack(overridden != nullptr ? *overridden
                                                    : loadedMesh_.slotMaterials[slot]);
    }

    return Result<void>::Success();
}

void StaticMeshComponent::ClearLoadedMeshInfo() noexcept {
    if (!loadedMeshInfo_) {
        return;
    }

    loadedMeshInfo_ = false;
    loadedMesh_.Reset();
    OnLoadedMeshChanged();
}

void StaticMeshComponent::OnLoadedMeshChanged() noexcept {
    // UE SetStaticMesh(StaticMeshComponent.cpp:2407·2414·2418·2427): bounds 갱신, 렌더 상태가
    // 있으면 표시·없으면 다시 만들기, 물리 상태 다시 만들기(없던 상태도 원하면 만든다 — 메시가
    // 들어와 형상이 생긴 경우, 33.4절). 등록 전·해제 뒤에는 RecreateSystemStateNow가 무동작이다.
    // 메시 물리 재질이 바뀌었을 수 있으므로 실효 재질 값을 먼저 다시 정한다(PhysicsModule 7.1.31절
    // PH7a2 — 곧 지울 옛 body에는 보내지 않고, 다시 만드는 body가 새 재질을 쓴다).
    InvalidateBounds();
    UpdateBodyMaterialValue();
    if (HasSystemState(SystemStateKind::Render) || !WantsSystemState(SystemStateKind::Render)) {
        MarkRenderStateDirtyIfPresent();
    } else {
        RecreateLoadedMeshState(SystemStateKind::Render);
    }

    RecreateLoadedMeshState(SystemStateKind::Physics);
}

void StaticMeshComponent::RecreateLoadedMeshState(SystemStateKind kind) noexcept {
    if (auto recreated = RecreateSystemStateNow(kind); !recreated) {
        Log::Warning(
            LogStaticMeshLoad, "Static mesh {Asset} system state {Kind} was not recreated: {Error}",
            staticMesh_.asset, static_cast<uint32>(kind), ErrorCodeName(recreated.Error()));
    }
}

bool StaticMeshComponent::IsMeshLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), StaticMeshAssetSlot);
}

AssetId StaticMeshComponent::RenderMaterialAsset(uint32 slot) const noexcept {
    if (const SoftObjectRef<MaterialBase>* material = OverrideMaterial(static_cast<int32>(slot));
        material != nullptr && !material->asset.IsNull()) {
        return material->asset;
    }

    if (loadedMeshInfo_ && slot < loadedMesh_.renderSlotMaterials.Size()) {
        return loadedMesh_.renderSlotMaterials[slot];
    }

    return AssetId{};
}

bool StaticMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || MeshComponent::WantsSystemState(kind);
}

Result<void> StaticMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return MeshComponent::CreateSystemState(kind);
    }

    // 숨은 컴포넌트는 장면에 넣지 않는다 — 숨은 그림자 caster(castHiddenShadow)는 그림자만 그리게
    // 넣는다(UE ShouldComponentAddToScene, Renderer 26.7절). 가시성이 바뀌면 Render 상태를 다시
    // 만든다.
    auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
    const bool hiddenCaster = CastsHiddenShadow() && CastsShadow() && CastsDynamicShadow();
    if (scene == nullptr || !(IsVisible() || hiddenCaster) || staticMesh_.IsNull()) {
        return Result<void>::Success();
    }

    auto added = scene->AddPrimitive(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderPrimitiveIndex_ = added.Value().slot.index;
    renderPrimitiveGeneration_ = added.Value().slot.generation;
    return Result<void>::Success();
}

void StaticMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        MeshComponent::DestroySystemState(kind);
        return;
    }

    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->RemovePrimitive(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }

    renderPrimitiveIndex_ = 0;
    renderPrimitiveGeneration_ = 0;
}

void StaticMeshComponent::OnTransformUpdated() noexcept {
    MeshComponent::OnTransformUpdated();
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->MarkTransformDirty(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }
}

Result<void> StaticMeshComponent::OnRegister() noexcept {
    if (auto registered = MeshComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestMeshLoad();
    return Result<void>::Success();
}

void StaticMeshComponent::OnUnregister() noexcept {
    ReleaseMeshLoad();
    ClearLoadedMeshInfo();
    MeshComponent::OnUnregister();
}

Result<void> StaticMeshComponent::BuildBodyGeometry(BodyGeometry& geometry) const noexcept {
    if (!loadedMeshInfo_) {
        return Result<void>::Success();
    }

    // 형상 질의 표지다(UE BuildBodyFilterData — BodyInstance.cpp:4871-4877, 형상 만들기
    // ChaosInterfaceUtils.cpp:91). ComplexAsSimple은 UE처럼 단순 형상을 쓰지 않지만 Jolt 메시는
    // 동적 body에서 시뮬레이션하지 않으므로, 단순 형상은 Dynamic body에서만 쓰고 그때 메시는 단순
    // 역할이 없다(운동 규칙 — Physics가 body 운동으로 적용, weld면 루트 body, UE는 PIE 경고
    // SimComplexAsSimple — BodyInstance.cpp:2702).
    const CollisionComplexity complexity = ResolveCollisionComplexity(loadedMesh_.complexity);
    const bool triangles =
        static_cast<bool>(loadedMesh_.triangles) || static_cast<bool>(loadedMesh_.cookedTriangles);
    const bool complexAsSimple = complexity == CollisionComplexity::ComplexAsSimple && triangles;
    for (const BodyShapeElement& element : loadedMesh_.collisionElements) {
        BodyShapeElement simple = element;
        simple.simpleQuery = true;
        simple.complexQuery = complexity == CollisionComplexity::SimpleAsComplex;
        simple.motionRule =
            complexAsSimple ? BodyElementMotionRule::DynamicOnly : BodyElementMotionRule::None;
        if (auto added = geometry.Add(simple); !added) {
            return added;
        }
    }

    if (triangles) {
        // 원천 삼각형이 없으면 쿠킹 형상만, 있으면 쿠킹 형상을 함께 붙인다(원천은 개발 구성의
        // 불일치 대체 — 7.1.30절 PH6e3b).
        BodyShapeElement mesh =
            loadedMesh_.triangles
                ? BodyShapeElement::TriangleMesh(loadedMesh_.triangles)
                : BodyShapeElement::CookedTriangleMesh(loadedMesh_.cookedTriangles);
        mesh.cooked = loadedMesh_.cookedTriangles;
        mesh.simpleQuery = complexAsSimple;
        mesh.complexQuery = true;
        mesh.doubleSided = loadedMesh_.doubleSidedGeometry;
        mesh.motionRule = complexAsSimple ? BodyElementMotionRule::NoSimpleWhenDynamic
                                          : BodyElementMotionRule::None;
        if (auto added = geometry.Add(mesh); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void StaticMeshComponent::RequestMeshLoad() noexcept {
    if (staticMesh_.IsNull()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // loader가 없거나 AssetManager에 묶이지 않은 것은 호스트 구성 문제라 프로세스에서 처음
        // 한 번만 남긴다(33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogStaticMeshLoad,
                         "Static mesh {Asset} is not loaded: the world has no ComponentAssetLoader "
                         "bound to an AssetManager",
                         staticMesh_.asset);
        }

        return;
    }

    if (staticMesh_.objectPath.ByteCount() != 0) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh {Asset} is not loaded: sub-object paths are not supported",
                     staticMesh_.asset);
        return;
    }

    auto requested = loader->Request(Handle(), StaticMeshAssetSlot, staticMesh_.asset,
                                     GeneratedType<StaticMesh>::Id(), &OnMeshReady);
    if (!requested) {
        Log::Warning(LogStaticMeshLoad, "Static mesh {Asset} could not be requested: {Error}",
                     staticMesh_.asset, ErrorCodeName(requested.Error()));
    }
}

void StaticMeshComponent::ReleaseMeshLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), StaticMeshAssetSlot);
    }
}

void StaticMeshComponent::OnMeshReady(const ComponentAssetReady& ready) noexcept {
    // 1) 같은 메시 객체의 공유 사본을 찾고, 없으면 에셋 범위에서 읽어 넣는다(33.4·33.5절 — 에셋
    // 객체와 World 객체는 범위가 겹치지 않게, 읽기는 객체마다 한 번).
    ErrorCode error = ready.error;
    SharedPtr<const SharedStaticMeshLoadInfo> shared;
    if (error == ErrorCode::None) {
        shared = ready.loader->FindShared<SharedStaticMeshLoadInfo>(ready);
        if (!shared) {
            auto read = ReadSharedMeshLoadInfo(ready);
            if (read) {
                shared = Move(read.Value());
            } else {
                error = read.Error();
            }
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<StaticMeshComponent>(
        ready.component, [&](StaticMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(사본 없이 시작 — UE의 메시 없는 컴포넌트, ERD78).
                Log::Warning(LogStaticMeshLoad, "Static mesh {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                return;
            }

            const StaticMeshLoadInfo& info = shared->info;
            if (auto applied = component.ApplyLoadedMeshInfo(ready.asset, info); !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 InvalidArgument면 계약 위반이다(ERD77).
                Log::Error(LogStaticMeshLoad, "Static mesh {Asset} load copy was rejected: {Error}",
                           ready.asset, ErrorCodeName(applied.Error()));
                return;
            }

            // 아직 원소로 만들지 않는 형상은 조용히 빠지지 않게 넣은 컴포넌트마다 알린다(7.1.26절).
            if (info.deferredConvexes != 0) {
                Log::Warning(
                    LogStaticMeshLoad,
                    "Static mesh {Asset} collision skips {Convexes} convex shapes that have "
                    "no cooked shape in this build",
                    ready.asset, static_cast<uint64>(info.deferredConvexes));
            }

            if (info.deferredTriangles != TriangleMeshDeferral::None) {
                Log::Warning(
                    LogStaticMeshLoad,
                    "Static mesh {Asset} complex collision triangles are skipped: {Reason}",
                    ready.asset, TriangleMeshDeferralName(info.deferredTriangles));
            }
        });
}

Result<void> StaticMeshComponent::SetForcedLodModel(int32 model) noexcept {
    if (model < 0) {
        return component_checks::Invalid();
    }

    Change(forcedLodModel_, model);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetMinLod(int32 lod) noexcept {
    if (lod < 0) {
        return component_checks::Invalid();
    }

    Change(minLod_, lod);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetWorldPositionOffsetDisableDistance(int32 distance) noexcept {
    if (distance < 0) {
        return component_checks::Invalid();
    }

    Change(worldPositionOffsetDisableDistance_, distance);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetNanitePixelProgrammableDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    Change(nanitePixelProgrammableDistance_, distance);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetOverriddenLightMapRes(int32 resolution) noexcept {
    if (resolution < MinOverriddenLightMapRes || resolution > MaxOverriddenLightMapRes ||
        resolution % OverriddenLightMapResAlignment != 0) {
        return component_checks::Invalid();
    }

    Change(overriddenLightMapRes_, resolution);
    return Result<void>::Success();
}

Result<void>
StaticMeshComponent::SetDistanceFieldIndirectShadowMinVisibility(float visibility) noexcept {
    if (!component_checks::InRange(visibility, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    Change(distanceFieldIndirectShadowMinVisibility_, visibility);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetDistanceFieldSelfShadowBias(float bias) noexcept {
    if (!component_checks::NonNegative(bias)) {
        return component_checks::Invalid();
    }

    Change(distanceFieldSelfShadowBias_, bias);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetSubDivisionStepSize(int32 step) noexcept {
    if (step < MinSubDivisionStepSize || step > MaxSubDivisionStepSize) {
        return component_checks::Invalid();
    }

    Change(subDivisionStepSize_, step);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetStreamingDistanceMultiplier(float multiplier) noexcept {
    if (!component_checks::NonNegative(multiplier)) {
        return component_checks::Invalid();
    }

    Change(streamingDistanceMultiplier_, multiplier);
    return Result<void>::Success();
}

ComponentBounds StaticMeshComponent::CalcBounds(const Transform& world) const noexcept {
    ComponentBounds local;
    if (!TryLocalBounds(local)) {
        return MeshComponent::CalcBounds(world);
    }

    return TransformComponentBounds(local, world.ToMatrix());
}

bool StaticMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!loadedMeshInfo_) {
        return false;
    }

    // UE는 TransformBy 뒤 extent·반지름에 BoundsScale을 곱한다. 두 변환이 extent에 선형이므로 지역
    // 값에 먼저 곱해도 같다(30.3절).
    const double scale = static_cast<double>(boundsScale_);
    local = loadedMesh_.bounds;
    local.boxExtent = local.boxExtent * scale;
    local.sphereRadius = local.sphereRadius * scale;
    return true;
}

} // namespace rocks
