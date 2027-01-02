#include <Base/Compiler.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMeshCollisionSource.h>
#include <Mesh/StaticMesh/StaticMeshLightmapRestrictions.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

#include "../Physics/ClothEnvironmentGeometryRead.h"
#include "../Physics/SimpleCollisionElements.h"
#include "../RenderLodSettings.h"
#include "MeshSlotBodyMaterial.h"
#include "MeshSlotMaterialMask.h"
#include "MeshSlotRenderMaterial.h"

// 정적 메시 컴포넌트다(Docs/Design/EngineRuntime 30.3절, D2b). 메시 로드는 33장
// ComponentAssetLoader다. 렌더·충돌 연결은 30.6절이다.
namespace rocks {

namespace {

constexpr LogCategory LogStaticMeshLoad{"WorldIntegration.StaticMeshLoad"};

// 쿠킹 형상 하나를 읽는다(PhysicsModule 7.1.30절 PH6e3b — 형식·byte 사본·해시 = bulk 해시).
// 오류: bulk를 못 읽음(그 오류 — Warning), 할당 실패.
// Release 구성은 실행 중 메시 형상을 만들지 않으므로 삼각형도 읽지 않는다(7.1.29절 PH6d1b).
constexpr bool RuntimeTriangleMeshes = !ROCKS_BUILD_RELEASE;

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

// 모서리 UV를 로드 사본에 둔다. uvs는 비지 않았고 길이가 channelCount × 3의 배수다.
Result<void> KeepTriangleUvs(Array<Vec2>&& uvs, uint32 channelCount,
                             StaticMeshLoadInfo& out) noexcept {
    Allocator& allocator = out.collisionElements.GetAllocator();
    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TriangleUvData& data = *made.Value();
    data.channelCount = channelCount;
    data.triangleCount =
        static_cast<uint32>(uvs.Size() / (TriangleMeshIndicesPerTriangle * channelCount));
    data.uvs = Move(uvs);
    out.triangleUvs = SharedPtr<const TriangleUvData>(Move(made.Value()));
    return Result<void>::Success();
}

// 충돌 LOD의 충돌 켠 섹션 삼각형을 읽는다(7.1.29절 PH6d1b — UE GetPhysicsTriMeshData). 정점은
// LOD 위치 전부, 삼각형은 v0·v1을 바꾼 기하 앞면 순서다(쿠킹과 같은
// ExtractStaticMeshCollisionTriangles — UE bFlipNormals, StaticMesh.cpp:9343).
Result<void> ReadTriangleSource(const StaticMesh& mesh, const Package* package,
                                StaticMeshLoadInfo& out) noexcept {
    const Array<StaticMeshRenderLod>& lods = mesh.renderData.lods;
    if (lods.IsEmpty()) {
        // 쿠킹된 빈 메시(원본 LOD 0개 — MeshAnimationAssets 5.5.2절 5)는 삼각형이 원래 없다.
        // 쿠킹하지 않은 메시만 알린다.
        if (!mesh.cookedCollision.IsPresent()) {
            out.deferredTriangles = TriangleMeshDeferral::NoRenderLods;
        }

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
    // 쿠킹한 UV가 있으면 그것을 쓴다.
    Array<Vec2> uvs(allocator);
    const bool readsUvs = mesh.supportPhysicalMaterialMasks && !out.triangleUvs;
    if (auto extracted = ExtractStaticMeshCollisionTriangles(
            lod, data, triangles.vertices, triangles.indices, &triangles.materialSlots,
            readsUvs ? &uvs : nullptr);
        !extracted) {
        return extracted;
    }

    const usize triangleCount = triangles.indices.Size() / TriangleMeshIndicesPerTriangle;
    if (!uvs.IsEmpty()) {
        if (auto kept = KeepTriangleUvs(Move(uvs), StaticMeshRenderLodTexCoordCount(lod), out);
            !kept) {
            return kept;
        }
    } else if (out.triangleUvs && out.triangleUvs->triangleCount != triangleCount) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh cooked collision has UVs of {Cooked} triangles for {Triangles} "
                     "triangles",
                     out.triangleUvs->triangleCount, static_cast<uint64>(triangleCount));
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    out.triangles = Move(made.Value());
    return Result<void>::Success();
}

// 쿠킹한 삼각형의 모서리 UV를 읽는다(PhysicsModule 14.6절). 없으면 아무것도 하지 않는다.
Result<void> ReadCookedTriangleUvs(const StaticMeshCookedCollision& cooked, const Package& package,
                                   StaticMeshLoadInfo& out) noexcept {
    if (cooked.triangleUvs.IsEmpty() && cooked.triangleUvChannels == 0) {
        return Result<void>::Success();
    }

    auto bytes = package.BulkBytes(cooked.triangleUvs);
    if (!bytes) {
        Log::Warning(LogStaticMeshLoad, "Static mesh collision UV bulk could not be read: {Error}",
                     ErrorCodeName(bytes.Error()));
        return Result<void>::Failure(bytes.Error());
    }

    Array<Vec2> uvs(out.collisionElements.GetAllocator());
    if (auto decoded = DecodeTriangleUvs(bytes.Value(), cooked.triangleUvChannels, uvs); !decoded) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh collision UVs are not valid: {Error} ({Bytes} bytes, {Channels} "
                     "channels)",
                     ErrorCodeName(decoded.Error()), static_cast<uint64>(bytes.Value().Size()),
                     cooked.triangleUvChannels);
        return decoded;
    }

    return KeepTriangleUvs(Move(uvs), cooked.triangleUvChannels, out);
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
        if (mesh.polyte.IsPresent()) {
            Log::Warning(LogStaticMeshLoad,
                         "A Polyte mesh has no cooked complex collision; its reduced fallback mesh "
                         "is used for complex collision");
        }

        return ReadTriangleSource(mesh, package, out);
    }

    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto shape = ReadCookedShapeBulk(
        cooked.format, cooked.triangles, *package, out.collisionElements.GetAllocator(),
        LogStaticMeshLoad, "Static mesh", "triangle mesh", 0, cooked.triangleSlots.View());
    if (!shape) {
        return Result<void>::Failure(shape.Error());
    }

    out.cookedTriangles = Move(shape.Value());
    if (auto read = ReadCookedTriangleUvs(cooked, *package, out); !read) {
        return read;
    }

    if constexpr (!RuntimeTriangleMeshes) {
        return Result<void>::Success();
    }

    // Polyte 메시의 LOD 0은 줄인 메시다. 쿠킹 형상은 줄이기 전에서 만들었으므로 대신할 수 없다.
    const bool reduced =
        mesh.polyte.IsPresent() &&
        StaticMeshCollisionLod(mesh.lodForCollision, mesh.renderData.lods.Size()) == 0;
    // 다른 메시의 삼각형으로 만든 쿠킹 형상도 이 메시의 LOD가 소스가 아니다.
    if (!reduced && !cooked.trianglesFromOtherMesh) {
        if (auto read = ReadTriangleSource(mesh, package, out); !read) {
            return read;
        }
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

// 모서리 UV를 target에 넣는다(삼각형과 같은 규칙). source가 비면 target도 빈다.
Result<void> ShareOrCopyTriangleUvs(const SharedPtr<const TriangleUvData>& source,
                                    Allocator& allocator,
                                    SharedPtr<const TriangleUvData>& target) noexcept {
    target.Reset();
    if (!source) {
        return Result<void>::Success();
    }

    if (&source->uvs.GetAllocator() == &allocator) {
        target = source;
        return Result<void>::Success();
    }

    auto made = SharedPtr<TriangleUvData>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->triangleCount = source->triangleCount;
    made.Value()->channelCount = source->channelCount;
    if (auto copied = made.Value()->uvs.TryAppend(source->uvs.View()); !copied) {
        return copied;
    }

    target = SharedPtr<const TriangleUvData>(Move(made.Value()));
    return Result<void>::Success();
}

// 슬롯 마스크 표를 target에 넣는다(삼각형과 같은 규칙 — 텍셀이 target 할당기 것이면 나누고,
// 아니면 깊게 복사한다).
Result<void> ShareOrCopySlotMasks(const Array<SharedPtr<const TriangleMaterialMask>>& source,
                                  Array<SharedPtr<const TriangleMaterialMask>>& target) noexcept {
    target.Clear();
    if (auto sized = target.TryResize(source.Size()); !sized) {
        return sized;
    }

    Allocator& allocator = target.GetAllocator();
    for (usize slot = 0; slot < source.Size(); ++slot) {
        const SharedPtr<const TriangleMaterialMask>& mask = source[slot];
        if (!mask || !mask->mask || &mask->mask->cells.GetAllocator() == &allocator) {
            target[slot] = mask;
            continue;
        }

        auto texels = SharedPtr<MaterialMaskData>::TryMake(allocator, allocator);
        if (!texels) {
            return Result<void>::Failure(texels.Error());
        }

        MaterialMaskData& data = *texels.Value();
        data.width = mask->mask->width;
        data.height = mask->mask->height;
        data.uvChannel = mask->mask->uvChannel;
        data.addressX = mask->mask->addressX;
        data.addressY = mask->mask->addressY;
        if (auto copied = data.cells.TryAppend(mask->mask->cells.View()); !copied) {
            return copied;
        }

        auto made = SharedPtr<TriangleMaterialMask>::TryMake(allocator, *mask);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        made.Value()->mask = SharedPtr<const MaterialMaskData>(Move(texels.Value()));
        target[slot] = SharedPtr<const TriangleMaterialMask>(Move(made.Value()));
    }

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
        // 렌더 몫: 슬롯 머티리얼 에셋 id다(공용 도우미 — 38.5절과 같다).
        (void)info.renderSlotMaterials.TryPushBack(MeshSlotRenderMaterialAsset(registry, material));
        if (const ErrorCode error = ReadMeshSlotBodyMaterial(registry, material, value);
            error != ErrorCode::None) {
            Log::Warning(LogStaticMeshLoad,
                         "Static mesh {Asset} material slot {Slot} physical material is not "
                         "used: {Error} ({Code})",
                         asset, static_cast<uint64>(index), ErrorCodeName(error),
                         DiagPhysMaterialUnresolved);
        }

        // 용량을 앞에서 잡았으므로 실패하지 않는다.
        (void)info.slotMaterials.TryPushBack(value);
    }

    return Result<void>::Success();
}

// 메시 슬롯 머티리얼의 물리 재질 마스크를 읽는다(PhysicsModule 14.8절). 삼각형 충돌이 없는 메시는
// 읽지 않는다. 이 메시의 UV로 쓸 수 없는 마스크는 Warning을 남기고 버린다. 오류: 할당 실패.
Result<void> ReadSlotMasks(const MeshSlotMaskContext& context, const StaticMesh& mesh,
                           StaticMeshLoadInfo& info) noexcept {
    info.slotMasks.Clear();
    if (!info.triangles && !info.cookedTriangles) {
        return Result<void>::Success();
    }

    const TriangleUvData* uvs = info.triangleUvs.Get();
    for (usize slot = 0; slot < mesh.materialSlots.Size(); ++slot) {
        SharedPtr<const TriangleMaterialMask> mask =
            ReadMeshSlotMaterialMask(context, mesh.materialSlots[slot].material.Handle());
        if (!mask) {
            continue;
        }

        if (!HasMaskUvs(*mask, uvs)) {
            WarnMissingMaskUvs(context.category, context.asset, slot, *mask, uvs);
            continue;
        }

        if (auto sized = info.slotMasks.TryResize(mesh.materialSlots.Size()); !sized) {
            return sized;
        }

        info.slotMasks[slot] = Move(mask);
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

        if (NamePool* const names = registry.Names(); names != nullptr) {
            // 소켓을 읽지 못해도 메시는 쓴다.
            if (auto read = ReadStaticMeshSockets(*value.Value(), *names, info); !read) {
                Log::Warning(LogStaticMeshLoad, "Static mesh {Asset} sockets are not used: {Error}",
                             ready.asset, ErrorCodeName(read.Error()));
            }
        }

        const MeshSlotMaskContext masks{registry, *ready.loader, *ready.allocator,
                                        LogStaticMeshLoad, ready.asset};
        if (auto read = ReadSlotMasks(masks, *value.Value(), info); !read) {
            error = read.Error();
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

// 메시 단순 충돌을 원소로 바꾼다(UE CreateGeometry 순서 — 공용 ReadSimpleCollisionElements,
// PhysicsModule 9.3절). 쿠킹 형상이 있는 convex는 형상을 붙이고(Release는 쿠킹 형상만 — 7.1.30절
// PH6e3b), 없는 convex는 개발 구성에서 점으로 만들고 Release에서 미룬다. 쿠킹 convex 수가 다르면
// CorruptData다.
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

    // convex마다 쿠킹 형상이다(없는 convex는 null).
    Allocator& allocator = out.collisionElements.GetAllocator();
    Array<SharedPtr<CookedShape>> shapes(allocator);
    if (hasCooked) {
        if (auto read = ReadCookedConvexShapes(cooked.format, cooked.convexes.View(), package,
                                               allocator, LogStaticMeshLoad, "Static mesh", shapes);
            !read) {
            return read;
        }
    }

    return ReadSimpleCollisionElements(collision, shapes.View(), package, LogStaticMeshLoad,
                                       "Static mesh", out.collisionElements, out.deferredConvexes);
}

// 천 환경 몫을 만든다(Docs/Design/ClothSimulation 13.4.7절 — CXD43, 읽기 규칙은
// ReadClothEnvironmentGeometry). 오류: ReadClothEnvironmentGeometry의 오류, 할당 실패.
Result<void> ReadStaticMeshClothEnvironment(const StaticMesh& mesh, const Package* package,
                                            StaticMeshLoadInfo& out) noexcept {
    Allocator& allocator = out.collisionElements.GetAllocator();
    auto made = SharedPtr<ClothEnvironmentGeometry>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    ClothEnvironmentGeometry& environment = *made.Value();
    if (auto read = ReadClothEnvironmentGeometry(mesh.simpleCollision, package, LogStaticMeshLoad,
                                                 "Static mesh", environment);
        !read) {
        return read;
    }

    environment.triangleMeshCount =
        static_cast<bool>(out.triangles) || static_cast<bool>(out.cookedTriangles) ? 1u : 0u;
    out.clothEnvironment = SharedPtr<const ClothEnvironmentGeometry>(Move(made.Value()));
    return Result<void>::Success();
}

// 천 환경 몫을 컴포넌트 할당기 것이면 나누고, 아니면 깊게 복사한다(삼각형 원천과 같은 규칙).
Result<void>
ShareOrCopyClothEnvironment(const SharedPtr<const ClothEnvironmentGeometry>& source,
                            Allocator& allocator,
                            SharedPtr<const ClothEnvironmentGeometry>& target) noexcept {
    target.Reset();
    if (!source) {
        return Result<void>::Success();
    }

    if (&source->convexes.GetAllocator() == &allocator) {
        target = source;
        return Result<void>::Success();
    }

    auto made = SharedPtr<ClothEnvironmentGeometry>::TryMake(allocator, allocator);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto copied = CopyClothEnvironmentGeometry(*source, *made.Value()); !copied) {
        return copied;
    }

    target = SharedPtr<const ClothEnvironmentGeometry>(Move(made.Value()));
    return Result<void>::Success();
}

} // namespace

static_assert(MeshComponent::MaxMaterialSlots == static_cast<int32>(StaticMeshMaxMaterialSlots),
              "MeshComponent slot limit must match the static mesh material slot limit");

ComponentBounds StaticMeshComponentBounds(const Box<double>& box, double sphereRadius) noexcept {
    ComponentBounds bounds;
    bounds.origin = (box.min + box.max) * 0.5;
    bounds.boxExtent = (box.max - box.min) * 0.5;
    bounds.sphereRadius = sphereRadius;
    return bounds;
}

namespace {

// 화면 크기로 LOD를 고르는 데 드는 값이다(Docs/Design/EngineRuntime 30.9.3절).
Result<void> ReadStaticMeshLods(const StaticMesh& mesh, StaticMeshLoadInfo& out) noexcept {
    const Array<StaticMeshRenderLod>& lods = mesh.renderData.lods;
    out.renderLodCount = static_cast<uint32>(lods.Size());
    out.minLod = mesh.minLod.defaultValue;
    out.hasPolyte = mesh.polyte.IsPresent();
    if (auto reserved = out.lodScreenSizes.TryReserve(lods.Size()); !reserved) {
        return reserved;
    }

    bool found = false;
    for (usize index = 0; index < lods.Size(); ++index) {
        // 용량을 앞에서 잡았다.
        (void)out.lodScreenSizes.TryPushBack(lods[index].screenSize);
        if (!found) {
            out.firstLodWithData = static_cast<uint32>(index);
            found = lods[index].vertexCount > 0;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ReadStaticMeshLoadInfo(const StaticMesh& mesh, const Package* package,
                                    StaticMeshLoadInfo& out) noexcept {
    out.Reset();
    const MeshBounds bounds = StaticMeshExtendedBounds(mesh);
    out.bounds = StaticMeshComponentBounds(bounds.box, bounds.sphereRadius);
    out.sourceBounds = StaticMeshComponentBounds(mesh.renderData.box, mesh.renderData.sphereRadius);
    out.materialSlotCount = mesh.materialSlots.Size();
    if (auto read = ReadStaticMeshLods(mesh, out); !read) {
        return read;
    }

    out.complexity = mesh.complexity;
    out.doubleSidedGeometry = mesh.doubleSidedGeometry;
    // 음수와 유한하지 않은 값은 0으로 본다(UE는 proxy가 0 이상으로 자른다).
    out.distanceFieldSelfShadowBias =
        component_checks::NonNegative(mesh.distanceFieldSelfShadowBias)
            ? mesh.distanceFieldSelfShadowBias
            : 0.0f;
    if (auto copied = CopyBodyCollisionDefaults(mesh.defaultCollision, out.defaultCollision);
        !copied) {
        return copied;
    }

    if (auto read = ReadCollisionElements(mesh.simpleCollision, mesh.cookedCollision, package, out);
        !read) {
        return read;
    }

    if (auto read = ReadTriangleMesh(mesh, package, out); !read) {
        return read;
    }

    return ReadStaticMeshClothEnvironment(mesh, package, out);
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

    RestartMeshLoad();
    return NotifyChanged<&StaticMeshComponent::staticMesh_>();
}

Result<void> StaticMeshComponent::AlignOwnCollision() noexcept {
    if (!useDefaultCollision_) {
        return MeshComponent::AlignOwnCollision();
    }

    return loadedMeshInfo_ ? CopyExternalCollision(loadedMesh_.defaultCollision)
                           : Result<void>::Success();
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> StaticMeshComponent::AddLinkedFields(Guid field, EditCompanions& out) const noexcept {
    const Guid useDefault =
        GeneratedType<StaticMeshComponent>::NotifyId<&StaticMeshComponent::useDefaultCollision_>();
    if (field == useDefault) {
        // 켜면 메시 값이 자기 값으로 들어온다.
        return AddCollisionFields(out);
    }

    if (IsCollisionProfileField(field)) {
        if (auto added = out.Add(useDefault); !added) {
            return added;
        }
    } else if (useDefaultCollision_) {
        // bodySettings를 쓰면 메시 값을 다시 옮기며 profile 이름도 맞춘다(AlignOwnCollision).
        if (field == PrimitiveComponent::BodySettingsField()) {
            return AddCollisionFields(out);
        }
    }

    return MeshComponent::AddLinkedFields(field, out);
}

Result<void> StaticMeshComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<StaticMeshComponent>;
    if (field == Type::NotifyId<&StaticMeshComponent::forcedLodModel_>()) {
        return AssignForcedLodModel(math::Max(forcedLodModel_, 0));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::minLod_>()) {
        return AssignMinLod(math::Max(minLod_, 0));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::worldPositionOffsetDisableDistance_>()) {
        return AssignWorldPositionOffsetDisableDistance(
            math::Max(worldPositionOffsetDisableDistance_, 0));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::nanitePixelProgrammableDistance_>()) {
        return AssignNanitePixelProgrammableDistance(
            math::Max(nanitePixelProgrammableDistance_, 0.0f));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::overriddenLightMapRes_>()) {
        // UE StaticMeshComponent.cpp:1956: 4의 배수로 올린다.
        const int32 clamped =
            math::Clamp(overriddenLightMapRes_, MinOverriddenLightMapRes, MaxOverriddenLightMapRes);
        return AssignOverriddenLightMapRes((clamped + OverriddenLightMapResAlignment - 1) /
                                           OverriddenLightMapResAlignment *
                                           OverriddenLightMapResAlignment);
    }

    if (field ==
        Type::NotifyId<&StaticMeshComponent::distanceFieldIndirectShadowMinVisibility_>()) {
        return AssignDistanceFieldIndirectShadowMinVisibility(
            math::Clamp(distanceFieldIndirectShadowMinVisibility_, 0.0f, 1.0f));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::distanceFieldSelfShadowBias_>()) {
        return AssignDistanceFieldSelfShadowBias(math::Max(distanceFieldSelfShadowBias_, 0.0f));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::subDivisionStepSize_>()) {
        return AssignSubDivisionStepSize(
            math::Clamp(subDivisionStepSize_, MinSubDivisionStepSize, MaxSubDivisionStepSize));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::streamingDistanceMultiplier_>()) {
        return AssignStreamingDistanceMultiplier(math::Max(streamingDistanceMultiplier_, 0.0f));
    }

    if (field == Type::NotifyId<&StaticMeshComponent::useDefaultCollision_>() &&
        useDefaultCollision_) {
        return AlignOwnCollision();
    }

    return MeshComponent::SettleEditedField(field);
}
#endif

void StaticMeshComponent::RestartMeshLoad() noexcept {
    NotifyNavigationGeometryReplaced();
    // 옛 요청을 놓고 사본을 지운 뒤 새 메시를 요청한다(33.3절 3 — 등록된 동안만).
    ReleaseMeshLoad();
    ClearLoadedMeshInfo();
    MarkRenderStateDirtyIfPresent();
    if (IsRegistered()) {
        RequestMeshLoad();
    }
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

    if (auto copied =
            ShareOrCopyTriangleUvs(info.triangleUvs, loadedMesh_.collisionElements.GetAllocator(),
                                   loadedMesh_.triangleUvs);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    if (auto copied = ShareOrCopySlotMasks(info.slotMasks, loadedMesh_.slotMasks); !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    if (auto copied = ShareOrCopyClothEnvironment(info.clothEnvironment,
                                                  loadedMesh_.collisionElements.GetAllocator(),
                                                  loadedMesh_.clothEnvironment);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    if (auto copied = ShareOrCopySockets(info.sockets, loadedMesh_.collisionElements.GetAllocator(),
                                         loadedMesh_.sockets);
        !copied) {
        loadedMesh_.Reset();
        ClearLoadedMeshInfo();
        return copied;
    }

    loadedMesh_.bounds = info.bounds;
    loadedMesh_.sourceBounds = info.sourceBounds;
    loadedMesh_.materialSlotCount = info.materialSlotCount;
    loadedMesh_.distanceFieldSelfShadowBias = info.distanceFieldSelfShadowBias;
    loadedMesh_.renderLodCount = info.renderLodCount;
    loadedMesh_.firstLodWithData = info.firstLodWithData;
    loadedMesh_.minLod = info.minLod;
    loadedMesh_.hasPolyte = info.hasPolyte;
    loadedMesh_.complexity = info.complexity;
    loadedMesh_.deferredConvexes = info.deferredConvexes;
    loadedMesh_.deferredTriangles = info.deferredTriangles;
    loadedMesh_.doubleSidedGeometry = info.doubleSidedGeometry;
    loadedMesh_.bodyMaterial = info.bodyMaterial;
    if (!loadedMesh_.slotMaterials.TryAppend(info.slotMaterials.View()) ||
        !loadedMesh_.renderSlotMaterials.TryAppend(info.renderSlotMaterials.View()) ||
        !loadedMesh_.lodScreenSizes.TryAppend(info.lodScreenSizes.View())) {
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
    OnMeshInfoChanged();
    // 여기서 나가는 navigation 통지는 기다리던 형상이 온 것이다(Docs/Design/Navigation 15.4절).
    ArriveNavigationGeometry([&]() noexcept {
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
    });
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
    if (!loadedMeshInfo_ || HasOverrideBodyMaterial()) {
        return Result<void>::Success();
    }

    const Result<StaticMeshCollisionShapes> shapes = CollisionShapes();
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    if (!shapes.Value().HasTriangles()) {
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

uint64 StaticMeshComponent::UnusableMaskKey() const noexcept {
    const TriangleUvData* uvs = loadedMesh_.triangleUvs.Get();
    uint64 key = 0;
    for (usize slot = 0; slot < loadedMesh_.slotMaterials.Size(); ++slot) {
        const SharedPtr<const TriangleMaterialMask> mask = OverrideSlotMaterialMask(slot);
        if (!mask || HasMaskUvs(*mask, uvs)) {
            continue;
        }

        const SoftObjectRef<MaterialBase>* material = OverrideMaterial(static_cast<int32>(slot));
        key = HashCombine(key, MixHash(static_cast<uint64>(slot) + 1));
        key = HashCombine(key, Hash<Guid>{}(staticMesh_.asset.value));
        key = HashCombine(key, material != nullptr ? Hash<Guid>{}(material->asset.value) : 0);
        key = HashCombine(key, MixHash(mask->mask ? mask->mask->uvChannel : 0u));
        key = HashCombine(key, MixHash(uvs != nullptr ? uvs->channelCount : 0u));
    }

    return key;
}

Result<void> StaticMeshComponent::BuildTriangleMasks(
    Array<SharedPtr<const TriangleMaterialMask>>& out) const noexcept {
    if (!loadedMeshInfo_ || HasOverrideBodyMaterial()) {
        return Result<void>::Success();
    }

    const Result<StaticMeshCollisionShapes> shapes = CollisionShapes();
    if (!shapes) {
        return Result<void>::Failure(shapes.Error());
    }

    if (!shapes.Value().HasTriangles()) {
        return Result<void>::Success();
    }

    const TriangleUvData* uvs = loadedMesh_.triangleUvs.Get();
    const uint64 unusable = UnusableMaskKey();
    const bool reports = unusable != 0 && unusable != reportedMaskKey_;
    if (reports) {
        reportedMaskKey_ = unusable;
    }

    const usize first = out.Size();
    for (usize slot = 0; slot < loadedMesh_.slotMaterials.Size(); ++slot) {
        // override 머티리얼이 있으면 마스크가 없어도 메시 슬롯의 마스크를 쓰지 않는다.
        const bool overridden = OverrideSlotBodyMaterial(slot) != nullptr;
        const SharedPtr<const TriangleMaterialMask> mask =
            overridden                            ? OverrideSlotMaterialMask(slot)
            : slot < loadedMesh_.slotMasks.Size() ? loadedMesh_.slotMasks[slot]
                                                  : SharedPtr<const TriangleMaterialMask>();
        if (!mask) {
            continue;
        }

        if (!HasMaskUvs(*mask, uvs)) {
            if (reports) {
                WarnMissingMaskUvs(LogStaticMeshLoad, staticMesh_.asset, slot, *mask, uvs);
            }

            continue;
        }

        if (auto sized = out.TryResize(first + loadedMesh_.slotMaterials.Size()); !sized) {
            return sized;
        }

        out[first + slot] = mask;
    }

    return Result<void>::Success();
}

void StaticMeshComponent::ClearLoadedMeshInfo() noexcept {
    if (!loadedMeshInfo_) {
        return;
    }

    loadedMeshInfo_ = false;
    loadedMesh_.Reset();
    OnMeshInfoChanged();
    OnLoadedMeshChanged();
}

Result<StaticMeshCollisionShapes> StaticMeshComponent::CollisionShapes() const noexcept {
    StaticMeshCollisionShapes shapes;
    shapes.elements = loadedMesh_.collisionElements.View();
    shapes.triangles = loadedMesh_.triangles;
    shapes.cookedTriangles = loadedMesh_.cookedTriangles;
    shapes.triangleUvs = loadedMesh_.triangleUvs;
    return Result<StaticMeshCollisionShapes>::Success(Move(shapes));
}

void StaticMeshComponent::OnLoadedMeshChanged(LoadedMeshRenderChange change) noexcept {
    // UE SetStaticMesh(StaticMeshComponent.cpp:2407·2414·2418·2427): bounds 갱신, 렌더 상태가
    // 있으면 표시·없으면 다시 만들기, 물리 상태 다시 만들기(없던 상태도 원하면 만든다 — 메시가
    // 들어와 형상이 생긴 경우, 33.4절). 등록 전·해제 뒤에는 RecreateSystemStateNow가 무동작이다.
    // 메시 물리 재질이 바뀌었을 수 있으므로 실효 재질 값을 먼저 다시 정한다(PhysicsModule 7.1.31절
    // PH7a2 — 곧 지울 옛 body에는 보내지 않고, 다시 만드는 body가 새 재질을 쓴다).
    InvalidateBounds();
    NotifySocketsMoved();
    UpdateBodyMaterialValue();
    if (change == LoadedMeshRenderChange::Recreate) {
        if (HasSystemState(SystemStateKind::Render) || !WantsSystemState(SystemStateKind::Render)) {
            MarkRenderStateDirtyIfPresent();
        } else {
            RecreateLoadedMeshState(SystemStateKind::Render);
        }
    }

    RecreateLoadedMeshState(SystemStateKind::Physics);
    // 늦게 읽힌 메시도 navmesh에 들게 알린다(Docs/Design/Navigation 4.6절 NV2a).
    NotifyNavigationDataChanged();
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

AssetId StaticMeshComponent::MeshSlotMaterial(uint32 slot) const noexcept {
    return loadedMeshInfo_ && slot < loadedMesh_.renderSlotMaterials.Size()
               ? loadedMesh_.renderSlotMaterials[slot]
               : AssetId{};
}

bool StaticMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || MeshComponent::WantsSystemState(kind);
}

Result<void> StaticMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return MeshComponent::CreateSystemState(kind);
    }

    return CreateRenderPrimitive(!staticMesh_.IsNull());
}

void StaticMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        MeshComponent::DestroySystemState(kind);
        return;
    }

    DestroyRenderPrimitive();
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
    // 없어지는 컴포넌트다. 남은 자식은 함께 없어지거나 이미 다른 부모로 옮겨졌다.
    hadSockets_ = false;
    loadedMesh_.sockets.Reset();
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
    const Result<StaticMeshCollisionShapes> read = CollisionShapes();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const StaticMeshCollisionShapes& shapes = read.Value();
    const CollisionComplexity complexity = ResolveCollisionComplexity(loadedMesh_.complexity);
    const bool triangles = shapes.HasTriangles();
    const bool complexAsSimple = complexity == CollisionComplexity::ComplexAsSimple && triangles;
    for (const BodyShapeElement& element : shapes.elements) {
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
        BodyShapeElement mesh = shapes.triangles
                                    ? BodyShapeElement::TriangleMesh(shapes.triangles)
                                    : BodyShapeElement::CookedTriangleMesh(shapes.cookedTriangles);
        mesh.cooked = shapes.cookedTriangles;
        mesh.triangleUvs = shapes.triangleUvs;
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

    // 새 판을 읽지 못하면 옛 사본을 쥔 채 옛 판으로 돌아간다(로더가 Error를 남긴다).
    if (error != ErrorCode::None && ready.refreshed) {
        ready.loader->KeepCurrentVersion(ready, error);
        return;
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

    return AssignForcedLodModel(model);
}

int32 StaticMeshComponent::ComputeMinLod() const noexcept {
    const int32 count = static_cast<int32>(loadedMesh_.renderLodCount);
    if (count == 0) {
        return 0;
    }

    const int32 requested = overrideMinLod_ ? minLod_ : loadedMesh_.minLod;
    return math::Clamp(requested, static_cast<int32>(loadedMesh_.firstLodWithData), count - 1);
}

int32 StaticMeshComponent::RenderLod() const noexcept {
    const int32 count = static_cast<int32>(loadedMesh_.renderLodCount);
    if (count == 0) {
        return 0;
    }

    const int32 minLod = ComputeMinLod();
    if (const int32 forced = render_lod_settings::ForcedLod(); forced >= 0) {
        return math::Clamp(forced, minLod, count - 1);
    }

    if (forcedLodModel_ > 0) {
        return math::Clamp(forcedLodModel_ - 1, minLod, count - 1);
    }

    return SelectsLodByScreenSize() ? math::Clamp(desiredLodFromRender_, minLod, count - 1)
                                    : minLod;
}

bool StaticMeshComponent::SelectsLodByScreenSize() const noexcept {
    return forcedLodModel_ <= 0 && !loadedMesh_.hasPolyte &&
           loadedMesh_.lodScreenSizes.Size() > 1 && render_lod_settings::ForcedLod() < 0;
}

uint32 StaticMeshComponent::InstanceLodCount() const noexcept {
    if (RuntimeMesh() || forcedLodModel_ > 0 || loadedMesh_.hasPolyte) {
        return 0;
    }

    const uint32 first = static_cast<uint32>(ComputeMinLod());
    const uint32 count = static_cast<uint32>(loadedMesh_.renderLodCount);
    return first + 1 < count ? math::Min(count - first, static_cast<uint32>(StaticMeshMaxLods))
                             : 0u;
}

Result<void> StaticMeshComponent::SetMinLod(int32 lod) noexcept {
    if (lod < 0) {
        return component_checks::Invalid();
    }

    return AssignMinLod(lod);
}

Result<void> StaticMeshComponent::SetWorldPositionOffsetDisableDistance(int32 distance) noexcept {
    if (distance < 0) {
        return component_checks::Invalid();
    }

    return AssignWorldPositionOffsetDisableDistance(distance);
}

Result<void> StaticMeshComponent::SetNanitePixelProgrammableDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return AssignNanitePixelProgrammableDistance(distance);
}

Result<void> StaticMeshComponent::SetOverriddenLightMapRes(int32 resolution) noexcept {
    if (resolution < MinOverriddenLightMapRes || resolution > MaxOverriddenLightMapRes ||
        resolution % OverriddenLightMapResAlignment != 0) {
        return component_checks::Invalid();
    }

    return AssignOverriddenLightMapRes(resolution);
}

Result<void>
StaticMeshComponent::SetDistanceFieldIndirectShadowMinVisibility(float visibility) noexcept {
    if (!component_checks::InRange(visibility, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    return AssignDistanceFieldIndirectShadowMinVisibility(visibility);
}

Result<void> StaticMeshComponent::SetDistanceFieldSelfShadowBias(float bias) noexcept {
    if (!component_checks::NonNegative(bias)) {
        return component_checks::Invalid();
    }

    return AssignDistanceFieldSelfShadowBias(bias);
}

float StaticMeshComponent::EffectiveDistanceFieldSelfShadowBias() const noexcept {
    if (overrideDistanceFieldSelfShadowBias_) {
        return distanceFieldSelfShadowBias_;
    }

    return loadedMeshInfo_ ? loadedMesh_.distanceFieldSelfShadowBias : 0.0f;
}

Result<void> StaticMeshComponent::SetSubDivisionStepSize(int32 step) noexcept {
    if (step < MinSubDivisionStepSize || step > MaxSubDivisionStepSize) {
        return component_checks::Invalid();
    }

    return AssignSubDivisionStepSize(step);
}

Result<void> StaticMeshComponent::SetStreamingDistanceMultiplier(float multiplier) noexcept {
    if (!component_checks::NonNegative(multiplier)) {
        return component_checks::Invalid();
    }

    return AssignStreamingDistanceMultiplier(multiplier);
}

ComponentBounds StaticMeshComponent::CalcBounds(const Transform& world) const noexcept {
    return loadedMeshInfo_ ? CalcMeshBounds(world, loadedMesh_.bounds)
                           : MeshComponent::CalcBounds(world);
}

bool StaticMeshComponent::TryBoundsFromAssets(const Transform& world,
                                              ComponentAssetBoundsSource& source,
                                              ComponentBounds& bounds) const noexcept {
    ComponentBounds mesh;
    if (!FindWaitedMeshBounds(source, mesh)) {
        return false;
    }

    bounds = CalcMeshBounds(world, mesh);
    return true;
}

bool StaticMeshComponent::FindWaitedMeshBounds(ComponentAssetBoundsSource& source,
                                               ComponentBounds& mesh) const noexcept {
    return !loadedMeshInfo_ && !staticMesh_.asset.IsNull() && source.Find(staticMesh_.asset, mesh);
}

ComponentBounds StaticMeshComponent::CalcMeshBounds(const Transform& world,
                                                    const ComponentBounds& mesh) const noexcept {
    ComponentBounds local;
    if (!TryLocalMeshBounds(mesh, local)) {
        local = ScaledMeshBounds(mesh);
    }

    return TransformComponentBounds(local, world.ToMatrix());
}

bool StaticMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    return loadedMeshInfo_ && TryLocalMeshBounds(loadedMesh_.bounds, local);
}

bool StaticMeshComponent::TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                                   ComponentBounds& local) const noexcept {
    ComponentBounds mesh;
    return FindWaitedMeshBounds(source, mesh) && TryLocalMeshBounds(mesh, local);
}

bool StaticMeshComponent::TryLocalMeshBounds(const ComponentBounds& mesh,
                                             ComponentBounds& local) const noexcept {
    local = ScaledMeshBounds(mesh);
    return true;
}

ComponentBounds StaticMeshComponent::ScaledMeshBounds(const ComponentBounds& mesh) const noexcept {
    // UE는 TransformBy 뒤 extent·반지름에 BoundsScale을 곱한다. 두 변환이 extent에 선형이므로 지역
    // 값에 먼저 곱해도 같다(30.3절).
    const double scale = static_cast<double>(boundsScale_);
    ComponentBounds scaled = mesh;
    scaled.boxExtent = scaled.boxExtent * scale;
    scaled.sphereRadius = scaled.sphereRadius * scale;
    return scaled;
}

} // namespace rocks
