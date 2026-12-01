#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Endian.h>
#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <GraphicsTypes/IndexFormat.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Meta/GeneratedType.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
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

// convex 하나를 원소로 바꾼다. 점은 bulk에서 읽고 UE 쿠킹처럼 원소 transform을 구워 메시 공간으로
// 둔다(UE GetCookInfoConvex — BodySetup.cpp:285-296). transform이 유효하지 않으면 UE처럼 단위
// transform이고 Warning이다.
Result<void> ReadConvexElement(const CollisionConvex& convex, usize index, const Package& package,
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

    Transform transform = convex.transform;
    if (!transform.IsValid()) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh convex element has an invalid transform; using identity");
        transform = Transform::Identity();
    }

    auto points = SharedPtr<ConvexHullPoints>::TryMake(allocator, allocator);
    if (!points) {
        return Result<void>::Failure(points.Error());
    }

    Array<Vec3d>& target = points.Value()->points;
    if (auto reserved = target.TryReserve(geometry.vertices.Size()); !reserved) {
        return reserved;
    }

    for (const Vec3d& vertex : geometry.vertices) {
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)target.TryPushBack(transform.TransformPoint(vertex));
    }

    return out.collisionElements.TryPushBack(
        WithShapeFlags(BodyShapeElement::Convex(Move(points.Value())), convex));
}

// 프로젝트 기본 complexity다(UE UPhysicsSettings DefaultShapeComplexity의 기본값 — 7.1.29절).
constexpr CollisionComplexity DefaultShapeComplexity = CollisionComplexity::SimpleAndComplex;

// Release 구성은 실행 중 메시 형상을 만들지 않으므로 삼각형도 읽지 않는다(7.1.29절 PH6d1b).
constexpr bool RuntimeTriangleMeshes = !ROCKS_BUILD_RELEASE;

// 렌더 LOD 위치 원소(Float3)의 성분 수·byte 수다(StaticMeshRenderLod 배치).
constexpr usize PositionComponents = 3;
constexpr usize PositionBytes = PositionComponents * sizeof(float);

CollisionComplexity ResolveComplexity(CollisionComplexity complexity) noexcept {
    return complexity == CollisionComplexity::Default ? DefaultShapeComplexity : complexity;
}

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
// LOD 위치 전부, 삼각형은 v0·v1을 바꾼 기하 앞면 순서다(UE bFlipNormals — StaticMesh.cpp:9343).
Result<void> ReadTriangleMesh(const StaticMesh& mesh, const Package* package,
                              StaticMeshLoadInfo& out) noexcept {
    // SimpleAsComplex에 단순 형상이 있으면 complex 형상을 만들지 않는다(UE bMakeComplexGeometry
    // — ChaosInterfaceUtils.cpp:95).
    const SimpleCollision& collision = mesh.simpleCollision;
    const usize simpleShapes = collision.spheres.Size() + collision.boxes.Size() +
                               collision.capsules.Size() + collision.taperedCapsules.Size() +
                               collision.convexes.Size();
    if (ResolveComplexity(mesh.complexity) == CollisionComplexity::SimpleAsComplex &&
        simpleShapes != 0) {
        return Result<void>::Success();
    }

    const Array<StaticMeshRenderLod>& lods = mesh.renderData.lods;
    if (lods.IsEmpty()) {
        out.deferredTriangles = TriangleMeshDeferral::NoRenderLods;
        return Result<void>::Success();
    }

    MeshDiagnostic failure;
    // [0, LOD 수 − 1]로 자른다(UE GetPhysicsTriMeshData의 LODForCollision 자르기).
    const auto lastLod = static_cast<uint32>(lods.Size() - 1);
    const uint32 lodIndex = mesh.lodForCollision <= 0
                                ? 0
                                : (static_cast<uint32>(mesh.lodForCollision) > lastLod
                                       ? lastLod
                                       : static_cast<uint32>(mesh.lodForCollision));
    if (auto valid = ValidateStaticMeshRenderData(mesh.renderData, &failure); !valid) {
        return ReportCorruptRenderData(Move(valid), lodIndex, failure);
    }

    const StaticMeshRenderLod& lod = lods[lodIndex];
    usize triangleCount = 0;
    for (const MeshRenderSection& section : lod.sections) {
        if (section.enableCollision) {
            triangleCount += section.triangleCount;
        }
    }

    if (triangleCount == 0) {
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
        // 스트리밍 bulk는 메모리에 없다(범위 읽기·쿠킹 형상은 PH6e).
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
    if (auto reserved = triangles.vertices.TryReserve(lod.vertexCount); !reserved) {
        return reserved;
    }

    if (auto reserved =
            triangles.indices.TryReserve(triangleCount * TriangleMeshIndicesPerTriangle);
        !reserved) {
        return reserved;
    }

    // 검증이 구간·형식을 보았으므로 위치는 정점 수만큼, index는 섹션 범위 안에 있다.
    const uint8* positions = data.Data() + lod.positions.offset;
    for (uint32 vertex = 0; vertex < lod.vertexCount; ++vertex) {
        const uint8* at = positions + static_cast<usize>(vertex) * PositionBytes;
        const auto x = platform::BitCast<float>(LoadLittleEndian<uint32>(at));
        const auto y = platform::BitCast<float>(LoadLittleEndian<uint32>(at + sizeof(float)));
        const auto z = platform::BitCast<float>(
            LoadLittleEndian<uint32>(at + (PositionComponents - 1) * sizeof(float)));
        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)triangles.vertices.TryPushBack(
            Vec3d(static_cast<double>(x), static_cast<double>(y), static_cast<double>(z)));
    }

    const bool wide =
        graphics::IndexFormatFromNumber(lod.indexFormat).Value() == graphics::IndexFormat::UInt32;
    const usize width = wide ? sizeof(uint32) : sizeof(uint16);
    const uint8* indices = data.Data() + lod.indices.offset;
    const auto readIndex = [&](usize position) noexcept {
        const uint8* at = indices + position * width;
        return wide ? LoadLittleEndian<uint32>(at) : uint32{LoadLittleEndian<uint16>(at)};
    };

    for (const MeshRenderSection& section : lod.sections) {
        if (!section.enableCollision) {
            continue;
        }

        for (uint32 triangle = 0; triangle < section.triangleCount; ++triangle) {
            const usize first =
                section.firstIndex + static_cast<usize>(triangle) * TriangleMeshIndicesPerTriangle;
            // 용량을 앞에서 잡았으므로 실패하지 않는다.
            (void)triangles.indices.TryPushBack(readIndex(first + 1));
            (void)triangles.indices.TryPushBack(readIndex(first));
            (void)triangles.indices.TryPushBack(readIndex(first + 2));
        }
    }

    out.triangles = Move(made.Value());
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

    target = Move(made.Value());
    return Result<void>::Success();
}

// 원소 배열을 target 할당기로 복사한다. convex 점은 삼각형과 같은 규칙이다(target 할당기 것이면
// 포인터를 나누고, 아니면 깊게 복사한다).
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

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)target.TryPushBack(Move(copy));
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
Result<void> ReadCollisionElements(const SimpleCollision& collision, const Package* package,
                                   StaticMeshLoadInfo& out) noexcept {
    const usize convexes = RuntimeConvexHulls ? collision.convexes.Size() : 0;
    if (convexes != 0 && package == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize elements = collision.spheres.Size() + collision.boxes.Size() +
                           collision.capsules.Size() + collision.taperedCapsules.Size() + convexes;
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

    for (usize index = 0; index < convexes; ++index) {
        if (auto read = ReadConvexElement(collision.convexes[index], index, *package, out); !read) {
            return read;
        }
    }

    out.deferredConvexes = collision.convexes.Size() - convexes;
    out.deferredCylinders = collision.cylinders.Size();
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

    if (auto read = ReadCollisionElements(mesh.simpleCollision, package, out); !read) {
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

    loadedMesh_.bounds = info.bounds;
    loadedMesh_.materialSlotCount = info.materialSlotCount;
    loadedMesh_.complexity = info.complexity;
    loadedMesh_.deferredConvexes = info.deferredConvexes;
    loadedMesh_.deferredCylinders = info.deferredCylinders;
    loadedMesh_.deferredTriangles = info.deferredTriangles;
    loadedMesh_.doubleSidedGeometry = info.doubleSidedGeometry;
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
    InvalidateBounds();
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
    const CollisionComplexity complexity = ResolveComplexity(loadedMesh_.complexity);
    const bool triangles = static_cast<bool>(loadedMesh_.triangles);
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
        BodyShapeElement mesh = BodyShapeElement::TriangleMesh(loadedMesh_.triangles);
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
            if (info.deferredConvexes != 0 || info.deferredCylinders != 0) {
                Log::Warning(
                    LogStaticMeshLoad,
                    "Static mesh {Asset} collision skips {Convexes} convex and {Cylinders} "
                    "cylinder shapes that are not supported yet",
                    ready.asset, static_cast<uint64>(info.deferredConvexes),
                    static_cast<uint64>(info.deferredCylinders));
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
