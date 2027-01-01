#pragma once

#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

// StaticMesh 포트 시험의 쿠킹 메시 패키지다(Docs/Design/Plume/09-DataPorts/
// 09.20.10-Pu8g3EditorTestsDecisions.ko.md 9.20.13절). EnginePlume World 시험 틀
// (EnginePlumeStaticMeshWorldRig.h)과 PlumeCook 끝에서 끝 시험(PlumeStaticMeshCookTests.cpp)이 같은
// 사각형 메시를 쓴다. 다른 모듈의 Private 헤더를 읽지 않는다.
namespace rocks::static_mesh_package_test {

using namespace rocks::asset_test;
using namespace static_mesh_lod_test_support;

// 사각형 하나의 꼭짓점·index 수, LOD 하나의 사각형 상한과 사각형 한 변(cm)이다. 사각형은 z = 0
// 평면에 있다.
inline constexpr uint32 QuadCorners = 4;
inline constexpr uint32 QuadIndices = 6;
inline constexpr uint32 MaxQuads = 3;
inline constexpr float QuadSize = 10.0f;

// 사각형 quads개(i번은 x = 2·크기·i에서 시작, 슬롯 0)인 LOD를 쓴다. unitUvs면 사각형마다 UV 0이
// 단위 사각형((0, 0)·(1, 0)·(1, 1)·(0, 1) — 꼭짓점 차례)이고, 아니면 UV가 모두 0이다.
inline bool AddQuadLod(StaticMesh& mesh, MemoryBulkSource& bulk, Allocator& allocator, uint32 quads,
                       bool unitUvs = false) noexcept {
    constexpr float CornerUvs[QuadCorners][2] = {
        {0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};
    constexpr uint32 Triangles[QuadIndices] = {0, 2, 1, 0, 3, 2};
    LodVertex vertices[MaxQuads * QuadCorners];
    uint32 indices[MaxQuads * QuadIndices];
    for (uint32 quad = 0; quad < quads; ++quad) {
        const float left = static_cast<float>(quad) * 2.0f * QuadSize;
        const Vec3 corners[QuadCorners] = {
            Vec3(left, 0.0f, 0.0f), Vec3(left + QuadSize, 0.0f, 0.0f),
            Vec3(left + QuadSize, QuadSize, 0.0f), Vec3(left, QuadSize, 0.0f)};
        for (uint32 corner = 0; corner < QuadCorners; ++corner) {
            LodVertex& vertex = vertices[quad * QuadCorners + corner];
            vertex.position = corners[corner];
            vertex.normal = Vec3(0.0f, 0.0f, 1.0f);
            vertex.tangent = Vec3(1.0f, 0.0f, 0.0f);
            vertex.binormalSign = 1.0f;
            if (unitUvs) {
                vertex.uvs[0] = Vec2(CornerUvs[corner][0], CornerUvs[corner][1]);
            }
        }

        for (uint32 index = 0; index < QuadIndices; ++index) {
            indices[quad * QuadIndices + index] = quad * QuadCorners + Triangles[index];
        }
    }

    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(allocator);
    if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices, quads * QuadCorners),
                          Span<const uint32>(indices, quads * QuadIndices), LodLayout{})) {
        return false;
    }

    MeshRenderSection section;
    section.firstIndex = 0;
    section.triangleCount = quads * 2;
    section.minVertex = 0;
    section.maxVertex = quads * QuadCorners - 1;
    auto stored = bulk.Add(Move(bytes));
    if (!stored || !lod.Value()->sections.TryPushBack(section)) {
        return false;
    }

    lod.Value()->data = stored.Value();
    return true;
}

// 쿠킹 메시 패키지를 만드는 원본 Registry다(쿠킹 패키지 정책 — Package native 타입, World 전용
// 타입 거절). 실패하면 빈 포인터다.
inline UniquePtr<ObjectRegistry> MakeMeshSourceRegistry(Allocator& allocator, TypeRegistry& types,
                                                        NamePool& names,
                                                        ContextId context) noexcept {
    RegistryOptions options;
    options.names = &names;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types, context, options);
    return made ? Move(made.Value()) : UniquePtr<ObjectRegistry>();
}

// asset의 쿠킹 메시 패키지 byte다(대표 StaticMesh 하나 — 머티리얼 슬롯 하나를 먼저 두고
// fill(mesh, bulk)이 렌더 데이터를 채운다). 실패하면 빈 배열이다.
template <class Fill>
Array<uint8> WriteStaticMeshPackage(Allocator& allocator, ObjectRegistry& registry, AssetId asset,
                                    Fill&& fill) noexcept {
    MemoryBulkSource bulk(allocator);
    auto package = NewPackage(registry, registry.OwnerAccess(), asset, PackageKind::Cooked);
    if (!package) {
        return Array<uint8>(allocator);
    }

    const ObjectHandle mesh =
        Make<StaticMesh>(registry, GeneratedType<StaticMesh>::Id(), package.Value().Handle(), "");
    const bool filled =
        !mesh.IsNull() && WithBorrow<StaticMesh>(registry, mesh, [&](StaticMesh& value) {
            return registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots) &&
                   fill(value, bulk);
        });
    if (!filled) {
        return Array<uint8>(allocator);
    }

    PackageWriteOptions options = CookedOptions();
    options.bulkSource = &bulk;
    return Write(allocator, registry, package.Value().Handle(), options);
}

} // namespace rocks::static_mesh_package_test
