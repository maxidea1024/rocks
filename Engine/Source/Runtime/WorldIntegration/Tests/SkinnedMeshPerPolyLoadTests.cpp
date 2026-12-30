#include "SkinnedMeshTestSupport.h"

#include <AssetRuntime/BulkStore.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/Tests/AssetTestSupport.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Mesh/Tests/SkinnedLodTestBytes.h>

// 스킨 메시 per-poly 충돌 원천 로드 시험이다(Docs/Design/PhysicsModule 9.9.1절 PH9e2a): 메시 칸이
// 거짓이면 원천 없음, 참이면 LOD 0 원천을 공유 사본에 싣는다(Release에서도 — guard 없음). 못 쓰는
// LOD는 이유(렌더 LOD 없음·stream 없음·렌더 몫 손상·스트리밍 bulk·bulk 읽기 실패·bulk 값 손상)를
// 남기고 원천 없이 성공한다.
namespace rocks::test::skinned_mesh_component_tests_file {

namespace skinned_mesh_per_poly_load_tests_file {

constexpr uint64 PerPolyPackageId = 0x9e2a;
constexpr uint32 PerPolyLodBulkId = 1;
constexpr uint32 PerPolyBindBulkId = 2;
// 시험 메시 뼈 수다(SkinnedAssets — root·arm).
constexpr usize PerPolyBoneCount = 2;
// 칸 0의 영향 번호를 bone map 밖으로 바꾼 값이다(bulk 값 손상).
constexpr uint8 PerPolyBadBoneSlot = 5;
// uint16 밖 섹션 머티리얼 슬롯이다(꺼내기 실패).
constexpr uint32 PerPolyTooLargeSlot = 0x10000;

// per-poly 원천 읽기의 Warning 수다.
class PerPolyWarnings final : public rocks::RuntimeLogSink {
public:
    rocks::Result<void> Write(const rocks::LogEvent& event) noexcept override {
        if (event.level == rocks::LogLevel::Warning &&
            rocks::StringView(event.message)
                .Contains("per-poly", rocks::StringComparison::CaseSensitive)) {
            ++count;
        }

        return rocks::Result<void>::Success();
    }

    uint32 count = 0;
};

struct PerPolyLogs {
    PerPolyLogs() noexcept : logs(allocator, Config()) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static rocks::LogSystemConfig Config() noexcept {
        rocks::LogSystemConfig config;
        config.mode = rocks::LogMode::Manual;
        config.globalMinimum = rocks::LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return warnings.count;
    }

    PerPolyWarnings warnings;
    rocks::SystemAllocator allocator;
    rocks::LogSystem logs;
    bool started = false;
};

// 렌더 LOD·inverse bind bulk를 주는 저장소다. 스트리밍(Unsupported)·없음(NotFound)을 흉내 낸다.
class PerPolyBulkStore final : public rocks::PackageBulkStore {
public:
    explicit PerPolyBulkStore(rocks::Allocator& allocator) noexcept
        : lod(allocator), binds(allocator) {
    }

    rocks::Result<rocks::Span<const uint8>> Read(const rocks::BulkDataRef& ref,
                                                 rocks::AssetDiagnostic*) noexcept override {
        using Bytes = rocks::Result<rocks::Span<const uint8>>;
        if (ref.bulkId == PerPolyLodBulkId) {
            if (streamedLod) {
                return Bytes::Failure(ErrorCode::Unsupported);
            }

            return lostLod ? Bytes::Failure(ErrorCode::NotFound) : Bytes::Success(lod.View());
        }

        if (ref.bulkId == PerPolyBindBulkId) {
            return Bytes::Success(binds.View());
        }

        return Bytes::Failure(ErrorCode::NotFound);
    }

    rocks::Array<uint8> lod;
    rocks::Array<uint8> binds;
    bool streamedLod = false;
    bool lostLod = false;
};

// 시험 메시·편집 패키지·저장소다. withLod면 메시에 도우미 LOD(bone map {1})와 inverse bind
// 참조를 넣는다.
struct PerPolyRig {
    PerPolyRig(Fixture& fixture, bool withLod,
               rocks::PackageKind kind = rocks::PackageKind::Editor) noexcept
        : assets(fixture) {
        ready = assets.ready;
        rocks::ObjectRegistry& registry = assets.registry;
        auto made = rocks::NewPackage(registry, registry.OwnerAccess(),
                                      rocks::asset_test::FixedId(PerPolyPackageId), kind);
        auto store =
            rocks::UniquePtr<PerPolyBulkStore>::TryMake(fixture.allocator, fixture.allocator);
        ready = ready && made.IsOk() && store.IsOk();
        if (!ready) {
            return;
        }

        packageRoot = rocks::Move(made.Value());
        package = rocks::asset_test::Pointer<rocks::Package>(registry, packageRoot.Handle());
        this->store = store.Value().Get();
        rocks::UniquePtr<rocks::PackageBulkStore> owned(rocks::Move(store.Value()));
        ready =
            package != nullptr && rocks::AttachBulkStore(*package, owned).IsOk() &&
            this->store->binds.TryResize(PerPolyBoneCount * rocks::SkinnedInverseBindMatrixBytes)
                .IsOk();
        if (!ready || !withLod) {
            return;
        }

        auto borrowed = assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        rocks::SkinnedRenderLod lod(fixture.allocator);
        rocks::mesh_test::SkinnedLodBytesShape shape;
        shape.boneMapSize = 1;
        ready = mesh != nullptr &&
                rocks::mesh_test::BuildSkinnedLodBytes(lod, this->store->lod, shape) &&
                mesh->renderData.lods.TryPushBack(rocks::Move(lod)).IsOk();
        if (ready) {
            mesh->renderData.inverseBindMatrices.bulkId = PerPolyBindBulkId;
            mesh->renderData.inverseBindMatrices.rawBytes = this->store->binds.Size();
        }
    }

    void SetPerPoly(bool enabled) noexcept {
        auto borrowed = assets.Write();
        if (rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr) {
            mesh->enablePerPolyCollision = enabled;
        }
    }

    // 공유 사본을 읽는다(package가 null이면 렌더 몫 bulk 없음).
    rocks::SharedPtr<const rocks::SkinnedMeshShared> Read(rocks::Allocator& allocator,
                                                          const rocks::Package* from) noexcept {
        auto made = rocks::SharedPtr<rocks::SkinnedMeshShared>::TryMake(allocator, allocator);
        if (!made) {
            return {};
        }

        auto borrowed = assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        if (mesh == nullptr || !rocks::ReadSkinnedMeshShared(*mesh, assets.skeleton, from,
                                                             &assets.registry, *made.Value())) {
            return {};
        }

        return rocks::SharedPtr<const rocks::SkinnedMeshShared>(rocks::Move(made.Value()));
    }

    SkinnedAssets assets;
    rocks::RootRef<rocks::Package> packageRoot;
    rocks::Package* package = nullptr;
    PerPolyBulkStore* store = nullptr;
    bool ready = false;
};

bool HasNoSource(const rocks::SkinnedMeshShared& shared,
                 rocks::TriangleMeshDeferral reason) noexcept {
    return shared.perPolyCollisionEnabled && !shared.perPolyCollision &&
           shared.perPolyDeferral == reason;
}

// 9.9.1절: 메시 칸이 거짓이면 원천을 읽지 않는다(이유 None). 참이면 LOD 0의 원천(뒤집은 index·
// 섹션 슬롯·bone map으로 푼 영향)을 싣고 렌더 몫도 남는다.
TEST(SkinnedMeshPerPoly_ReadSource) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    PerPolyRig rig(fixture, true);
    REQUIRE(rig.ready);
    auto off = rig.Read(fixture.allocator, rig.package);
    REQUIRE(off);
    CHECK(off->HasRenderData() && !off->perPolyCollisionEnabled && !off->perPolyCollision);
    CHECK(off->perPolyDeferral == rocks::TriangleMeshDeferral::None);
    rig.SetPerPoly(true);
    auto on = rig.Read(fixture.allocator, rig.package);
    REQUIRE(on);
    CHECK(on->HasRenderData() && on->perPolyCollisionEnabled);
    CHECK(on->perPolyDeferral == rocks::TriangleMeshDeferral::None);
    REQUIRE(on->perPolyCollision);
    const rocks::SkeletalMeshPerPolySource& source = *on->perPolyCollision;
    REQUIRE(source.vertices.Size() == rocks::mesh_test::SkinnedLodTestVertices);
    CHECK(source.vertices[3] == rocks::Vec3d(3.0, 6.5, -9.0));
    REQUIRE(source.indices.Size() == 6 && source.materialSlots.Size() == 2);
    CHECK(source.indices[0] == 1 && source.indices[1] == 0 && source.indices[2] == 2);
    CHECK(source.materialSlots[0] == 2 && source.materialSlots[1] == 5);
    REQUIRE(source.influenceBones.Size() == 16 && source.influencesPerVertex == 4);
    // bone map {1}: 칸 0·1(번호 0) → 뼈 1, 가중치 0 칸(번호 0) → 뼈 0.
    CHECK(source.influenceBones[0] == 1 && source.influenceBones[1] == 1 &&
          source.influenceBones[2] == 0);
    CHECK(source.influenceWeights[0] == 200.0f / 255.0f && source.influenceWeights[2] == 0.0f);
}

// 쿠킹한 빈 메시(렌더 LOD 없음)는 미룬 이유가 없다 — 삼각형이 없을 뿐이고 알리지 않는다.
TEST(SkinnedMeshPerPoly_CookedEmptyMesh) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    PerPolyRig rig(fixture, false, rocks::PackageKind::Cooked);
    REQUIRE(rig.ready);
    rig.SetPerPoly(true);
    auto shared = rig.Read(fixture.allocator, rig.package);
    REQUIRE(shared);
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::None));
    // 패키지를 모르면 쿠킹했는지 알 수 없다.
    shared = rig.Read(fixture.allocator, nullptr);
    REQUIRE(shared);
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::NoRenderLods));
}

// 9.9.1절 미룸 이유: 렌더 LOD 없음, stream 없는 LOD(렌더 몫 실패보다 먼저), 렌더 몫을 버림
// (패키지 없음), 스트리밍 bulk, bulk 읽기 실패, bulk 값 손상(영향 번호가 bone map 밖). 모두
// 원천 없이 성공한다. bulk 읽기 실패·bulk 값 손상·꺼내기 실패(슬롯 번호 범위)는 Warning을 하나씩
// 남긴다.
TEST(SkinnedMeshPerPoly_Deferrals) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    {
        PerPolyRig rig(fixture, false);
        REQUIRE(rig.ready);
        rig.SetPerPoly(true);
        auto shared = rig.Read(fixture.allocator, rig.package);
        REQUIRE(shared);
        CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::NoRenderLods));
        {
            auto borrowed = rig.assets.Write();
            rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
            REQUIRE(mesh != nullptr);
            rocks::SkinnedRenderLod lod(fixture.allocator);
            REQUIRE(lod.boneMap.TryPushBack(uint16{0}));
            REQUIRE(mesh->renderData.lods.TryPushBack(rocks::Move(lod)));
        }

        shared = rig.Read(fixture.allocator, nullptr);
        REQUIRE(shared);
        CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::NoRenderStreams));
    }

    PerPolyLogs logs;
    REQUIRE(logs.started);
    rocks::LogInstallScope installed(logs.logs);
    PerPolyRig rig(fixture, true);
    REQUIRE(rig.ready);
    rig.SetPerPoly(true);
    auto shared = rig.Read(fixture.allocator, nullptr);
    REQUIRE(shared);
    CHECK(!shared->HasRenderData());
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::CorruptRenderData));
    rig.store->streamedLod = true;
    shared = rig.Read(fixture.allocator, rig.package);
    REQUIRE(shared);
    CHECK(shared->HasRenderData());
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::StreamedLod));
    CHECK(logs.Count() == 0u);
    // 아래 셋은 per-poly 읽기가 원인 Warning을 하나씩 남긴다(no silent fallback).
    rig.store->streamedLod = false;
    rig.store->lostLod = true;
    shared = rig.Read(fixture.allocator, rig.package);
    REQUIRE(shared);
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::CorruptRenderData));
    CHECK(logs.Count() == 1u);
    rig.store->lostLod = false;
    usize boneSlot = 0;
    {
        auto borrowed = rig.assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        boneSlot = mesh->renderData.lods[0].boneIndices.offset;
        rig.store->lod[boneSlot] = PerPolyBadBoneSlot;
    }

    shared = rig.Read(fixture.allocator, rig.package);
    REQUIRE(shared);
    CHECK(shared->HasRenderData());
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::CorruptRenderData));
    CHECK(logs.Count() == 2u);
    rig.store->lod[boneSlot] = 0;
    // 슬롯 번호가 uint16 밖이면 렌더 검증은 통과하고 꺼내기가 실패한다.
    {
        auto borrowed = rig.assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        mesh->renderData.lods[0].sections[1].materialIndex = PerPolyTooLargeSlot;
    }

    shared = rig.Read(fixture.allocator, rig.package);
    REQUIRE(shared);
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::CorruptRenderData));
    CHECK(logs.Count() == 3u);
}

// 9.9.1절: 삼각형이 없는 LOD 0은 원천을 두지 않는다(UE GetPhysicsTriMeshData 거짓 — 이유
// NoTriangles, Warning 없음). 이유 이름은 로그용이다.
TEST(SkinnedMeshPerPoly_NoTrianglesAndNames) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    PerPolyLogs logs;
    REQUIRE(logs.started);
    rocks::LogInstallScope installed(logs.logs);
    PerPolyRig rig(fixture, true);
    REQUIRE(rig.ready);
    rig.SetPerPoly(true);
    {
        auto borrowed = rig.assets.Write();
        rocks::SkeletalMesh* mesh = borrowed ? Get(borrowed.Value()) : nullptr;
        REQUIRE(mesh != nullptr);
        for (rocks::MeshRenderSection& section : mesh->renderData.lods[0].sections) {
            // 빈 섹션은 정점 범위 0, 0이다(렌더 검증 규칙).
            section.triangleCount = 0;
            section.minVertex = 0;
            section.maxVertex = 0;
        }
    }

    auto shared = rig.Read(fixture.allocator, rig.package);
    REQUIRE(shared);
    CHECK(HasNoSource(*shared, rocks::TriangleMeshDeferral::NoTriangles));
    CHECK(logs.Count() == 0u);
    CHECK(rocks::StringView(
              rocks::TriangleMeshDeferralName(rocks::TriangleMeshDeferral::CorruptRenderData)) ==
          rocks::StringView("CorruptRenderData"));
    CHECK(rocks::StringView(rocks::TriangleMeshDeferralName(
              rocks::TriangleMeshDeferral::NoTriangles)) == rocks::StringView("NoTriangles"));
}

} // namespace skinned_mesh_per_poly_load_tests_file

} // namespace rocks::test::skinned_mesh_component_tests_file
