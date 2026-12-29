#pragma once

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Base/InitializerList.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/PlumeEffectOwner.h>
#include <EnginePlume/PlumeSkeletalMeshSkinningMode.h>
#include <EnginePlume/PlumeSkeletalMeshSourceMode.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Mesh/Common/MeshAliasTableData.h>
#include <Mesh/Common/MeshRenderSection.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRegionSampling.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingRegion.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <Mesh/Tests/SkinnedLodTestSupport.h>
#include <Meta/GeneratedType.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRefs.h>
#include <Object/SoftObjectRef.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeInstanceSimSettings.h>
#include <Plume/PlumePortInstanceContext.h>
#include <Plume/PlumeSystemInstance.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/WorldTypes.h>
#include <WorldIntegration/Components/BoneSpace.h>
#include <WorldIntegration/Components/PoseableMeshComponent.generated.h>
#include <WorldIntegration/Components/PoseableMeshComponent.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

#include "../Private/PlumeSkinningData.h"
#include "../Private/PlumeSkinningDataCache.h"
#include "../Private/SkeletalMeshPortInstanceData.h"
#include "../Private/SkeletalMeshPortRuntime.h"
#include "../Private/SkeletalMeshPortSettings.h"
#include "EnginePlumeLateTickPoseable.h"
#include "EnginePlumeSkeletalMeshPackages.h"
#include "EnginePlumeSkeletalMeshScene.h"
#include "EnginePlumeStaticMeshPackages.h"
#include "EnginePlumeTestSupport.h"

#include <string.h>

// SkeletalMesh 포트 World 시험 틀이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절 "World"·"공유 skinning"). 쿠킹한 스켈레톤
// 패키지 하나와 스킨 메시 패키지 다섯을 손으로 돌리는 로더(매니페스트·IO·worker)에 넣고
// AssetManager와 World(ComponentAssetLoader·PlumeWorldSubsystem)를 만든다. 뼈·가상 뼈·소켓은 함수
// 시험 장면(EnginePlumeSkeletalMeshScene.h)과 같다. 컴포넌트 뼈 값은 애니메이션 없이
// PoseableMeshComponent로 직접 쓴다. 포트 실행 객체는 효과 인스턴스에 직접
// 붙인다(SkinnedPortInstance — StaticMesh 틀의 MeshPortInstance와 같은 길).
namespace rocks::engine_plume_skeletal_mesh_world_test {

using namespace rocks::asset_test;
using namespace rocks::engine_plume_test;
using namespace rocks::engine_plume_skeletal_mesh_test;
using namespace rocks::skeletal_mesh_package_test;
using rocks::static_mesh_package_test::MakeMeshSourceRegistry;

inline constexpr double SkinnedFrameSeconds = 1.0 / 60.0;
inline constexpr float SkinnedFrameSecondsFloat = 1.0f / 60.0f;
inline constexpr StringView SkinnedCookedRoot = "cooked";
inline constexpr StringView SkinnedProfile = "Windows";
inline constexpr uint64 SkinnedManagerContextHigh = 0x504c534b4d475200ull;
inline constexpr uint64 SkinnedSourceContextHigh = 0x504c534b53524300ull;

// 패키지 id(참조되는 쪽 먼저, 오름차순)다. Body: 렌더 LOD 둘(LOD 0 사각형 둘 — 정점 8·삼각형 4,
// LOD 1 사각형 하나 — 정점 4·삼각형 2)과 영역 다섯. Small: 사각형 하나 LOD 하나(영역 없음).
// NoLods: 렌더 LOD 없음. Server: 정점 byte가 빠진 LOD 하나(전용 서버 쿠킹). NoSkeleton: 스켈레톤
// 참조가 없는 Small(기본 메시 길에서만 쓴다 — 컴포넌트는 읽지 못한다). BadRegion: 영역 Arms의 쿠킹
// lodTriangleCount를 3으로 고친 Body(로드 검증 위반 — 기본 메시 길에서만 쓴다). UvQuad: leg에
// 붙은 사각형 하나 LOD 하나(UV 한 채널 = 꼭짓점 / 크기 — (0, 0)·(1, 0)·(1, 1)·(0, 1), PU8g4d UV
// 찾기). Missing은 매니페스트에 없다.
inline constexpr uint64 SkeletonBody = 61;
inline constexpr uint64 MeshBody = 62;
inline constexpr uint64 MeshSmall = 63;
inline constexpr uint64 MeshNoLods = 64;
inline constexpr uint64 MeshServer = 65;
inline constexpr uint64 MeshNoSkeleton = 66;
inline constexpr uint64 MeshBadRegion = 67;
inline constexpr uint64 MeshUvQuad = 68;
inline constexpr uint64 MeshMissing = 69;
inline constexpr uint64 FirstPackage = SkeletonBody;
inline constexpr usize PackageCount = MeshUvQuad - SkeletonBody + 1;

// Body 영역(메시 samplingRegions 차례)이다. Arms: LOD 0 사각형 0(면적 가중 — 넓이 100). Hands:
// LOD 0 사각형 1(면적 가중 — 넓이 400). Legs: LOD 1 사각형(가중 없음). Empty: LOD 0, 삼각형 없음.
// Gone: 쿠킹이 LOD를 찾지 못한 영역(lod −1).
inline constexpr StringView RegionArms = "Arms";
inline constexpr StringView RegionHands = "Hands";
inline constexpr StringView RegionLegs = "Legs";
inline constexpr StringView RegionEmpty = "Empty";
inline constexpr StringView RegionGone = "Gone";
inline constexpr int32 BodyLodCount = 2;
inline constexpr uint32 BodyLod0Vertices = 8;
inline constexpr uint32 BodyLod1Vertices = 4;
// Body LOD 0 사각형 한 변(cm)이다(넓이 100·400).
inline constexpr float BodyQuadSizes[] = {10.0f, 20.0f};

inline AssetId SkinnedId(uint64 low) noexcept {
    return FixedId(low);
}

// 원소 count개의 균등 alias 표(칸마다 자기 원소, 합 total)다.
inline bool FillUniformTable(MeshAliasTableData& table, usize count, float total) noexcept {
    for (usize index = 0; index < count; ++index) {
        if (!table.probabilities.TryPushBack(1.0f) ||
            !table.aliases.TryPushBack(static_cast<int32>(index))) {
            return false;
        }
    }

    table.totalWeight = total;
    return true;
}

// 쿠킹 스켈레톤·스킨 메시 패키지·로더·AssetManager·World다. 시험 클래스 LateTickPoseableMesh도
// 등록한다. 파괴 순서: World → AssetManager Shutdown → AssetManager → 원본 Registry → 시험 클래스 →
// 형식 등록.
struct SkeletalMeshWorldRig {
    explicit SkeletalMeshWorldRig(WorldKind kind = WorldKind::Game) noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = names.Initialize().IsOk() && RegisterWorldIntegrationTypes(modules).IsOk() &&
                RegisterEnginePlumeTypes(modules).IsOk() && RegisterTestClasses() && MakeSource() &&
                WriteAssets() && StartManager() && StartWorld(kind);
        if (ready) {
            plume = world->GetSubsystem<PlumeWorldSubsystem>();
            data = source.Make();
            ready = plume != nullptr && plume->SkinningData() != nullptr && data;
        }
    }

    ~SkeletalMeshWorldRig() noexcept {
        data = SharedPtr<const PlumeSystemRuntimeData>();
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
            manager.Reset();
        }

        for (RootRef<Package>& package : packages) {
            package.Reset();
        }

        meshSource.Reset();
        if (lateTickRegistered) {
            CHECK(types.Unregister(lateTickToken).IsOk());
        }

        CHECK(modules.Unregister());
    }

    SkeletalMeshWorldRig(const SkeletalMeshWorldRig&) = delete;
    SkeletalMeshWorldRig& operator=(const SkeletalMeshWorldRig&) = delete;

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool RegisterTestClasses() noexcept {
        auto registered = RegisterNativeClass<LateTickPoseableMesh>(types);
        if (!registered) {
            return false;
        }

        lateTickToken = registered.Value();
        lateTickRegistered = true;
        return true;
    }

    bool MakeSource() noexcept {
        meshSource =
            MakeMeshSourceRegistry(allocator, types, names, ContextId{SkinnedSourceContextHigh, 1});
        return static_cast<bool>(meshSource);
    }

    // --- 패키지 ---

    template <class T>
    ObjectHandle NewAsset(uint64 id) noexcept {
        auto package =
            NewPackage(*meshSource, meshSource->OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return {};
        }

        RootRef<Package>& slot = packages[id - FirstPackage];
        slot = Move(package.Value());
        return Make<T>(*meshSource, GeneratedType<T>::Id(), slot.Handle(), "");
    }

    bool WritePackage(uint64 id, MemoryBulkSource* bulk = nullptr) noexcept {
        PackageWriteOptions options = CookedOptions();
        options.bulkSource = bulk;
        Array<uint8> file =
            Write(allocator, *meshSource, packages[id - FirstPackage].Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto entry = manifest.entries.TryEmplaceBack(allocator);
        StringBuilder<128> path(allocator);
        String copy(allocator);
        return entry && FillLoaderEntry(allocator, *entry.Value(), file, id) &&
               LoaderPackagePath(path, SkinnedCookedRoot, id, entry.Value()->packageHash) &&
               copy.TryAssign(path.View()) && paths.TryPushBack(Move(copy)) &&
               files.TryPushBack(Move(file));
    }

    // 장면 뼈 다섯(SceneBones)을 hierarchy에 둔다.
    bool FillBones(BoneHierarchy& hierarchy) noexcept {
        for (const SceneBoneDesc& desc : SceneBones) {
            BoneInfo bone(allocator);
            bone.name = Intern(desc.name);
            bone.parentIndex = desc.parent;
            const Transform local(
                desc.turn ? SceneTurn() : Quatd::Identity(),
                Vec3d(desc.translation[0], desc.translation[1], desc.translation[2]),
                Vec3d(desc.scale[0], desc.scale[1], desc.scale[2]));
            if (!hierarchy.bones.TryPushBack(Move(bone)) ||
                !hierarchy.referencePose.TryPushBack(local)) {
                return false;
            }
        }

        return true;
    }

    // 장면과 같은 스켈레톤(뼈 다섯·가상 뼈·소켓 grip·hat)이다.
    bool AddSkeleton() noexcept {
        skeletonSource = NewAsset<Skeleton>(SkeletonBody);
        auto* skeleton = Pointer<Skeleton>(*meshSource, skeletonSource);
        if (skeleton == nullptr || !FillBones(skeleton->bones)) {
            return false;
        }

        for (usize bone = 0; bone < skeleton->bones.bones.Size(); ++bone) {
            if (!skeleton->retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
                return false;
            }
        }

        VirtualBone virtualBone;
        virtualBone.sourceBone = Intern("spine");
        virtualBone.targetBone = Intern("leg");
        virtualBone.name = Intern(VirtualBoneName);
        BoneSocket grip;
        grip.name = Intern("grip");
        grip.boneName = Intern("arm_l");
        grip.relativeLocation = Vec3d(1.0, 0.0, 0.0);
        grip.relativeRotation = Rotator<double>(0.0, 90.0, 0.0);
        grip.relativeScale = Vec3d(2.0, 1.0, 1.0);
        BoneSocket hat;
        hat.name = Intern("hat");
        hat.boneName = Intern("root");
        hat.relativeLocation = Vec3d(0.0, 0.0, 20.0);
        return skeleton->virtualBones.TryPushBack(virtualBone) &&
               skeleton->sockets.TryPushBack(grip) && skeleton->sockets.TryPushBack(hat) &&
               WritePackage(SkeletonBody);
    }

    // vertices·indices로 렌더 LOD 하나를 더한다(boneMap = 뼈 다섯 전부). weighted면 LOD 면적 가중
    // 표(삼각형마다 균등 칸 — 합 total)를 둔다.
    bool AddRenderLod(SkeletalMesh& mesh, MemoryBulkSource& bulk,
                      Span<const SkinnedLodVertex> vertices, Span<const uint32> indices,
                      bool weighted, float total) noexcept {
        if (!AddSkinnedRenderLod(mesh, bulk, allocator, vertices, indices,
                                 static_cast<usize>(SceneBoneCount - 1))) {
            return false;
        }

        return !weighted ||
               FillUniformTable(
                   mesh.renderData.lods[mesh.renderData.lods.Size() - 1].areaWeightedSampling,
                   indices.Size() / 3, total);
    }

    // 영역 하나(원본·쿠킹 값)다. lod −1이면 쿠킹이 LOD를 찾지 못한 영역이다. weight가 0보다 크면
    // 면적 가중 표(삼각형마다 균등 칸)를 둔다.
    bool AddRegion(SkeletalMesh& mesh, StringView name, int32 lod, uint32 lodTriangles,
                   int32 firstTriangle, int32 triangles, int32 firstVertex, int32 vertices,
                   float weight) noexcept {
        SkeletalMeshSamplingRegion region(allocator);
        region.name = Intern(name);
        region.lodIndex = lod;
        region.supportUniformlyDistributedSampling = weight > 0.0f;
        SkeletalMeshRegionSampling cooked(allocator);
        cooked.lod = lod;
        if (lod >= 0) {
            cooked.lodTriangleCount = lodTriangles;
            for (int32 index = 0; index < triangles; ++index) {
                if (!cooked.triangles.TryPushBack(firstTriangle + index)) {
                    return false;
                }
            }

            for (int32 index = 0; index < vertices; ++index) {
                if (!cooked.vertices.TryPushBack(firstVertex + index)) {
                    return false;
                }
            }

            if (weight > 0.0f &&
                !FillUniformTable(cooked.areaWeighted, static_cast<usize>(triangles), weight)) {
                return false;
            }
        }

        return mesh.samplingRegions.TryPushBack(Move(region)) &&
               mesh.renderData.samplingRegions.TryPushBack(Move(cooked));
    }

    // armsTriangles는 영역 Arms의 쿠킹 lodTriangleCount다(Body는 4 — LOD 0 삼각형 수).
    bool FillBody(SkeletalMesh& mesh, MemoryBulkSource& bulk, uint32 armsTriangles = 4) noexcept {
        Array<SkinnedLodVertex> vertices(allocator);
        Array<uint32> indices(allocator);
        // LOD 0: 사각형 0(arm_l)·사각형 1(leg). LOD 1: 사각형 하나(root).
        if (!AppendSkinnedQuad(vertices, indices, 0.0f, BodyQuadSizes[0],
                               static_cast<uint16>(BoneArmL)) ||
            !AppendSkinnedQuad(vertices, indices, 40.0f, BodyQuadSizes[1],
                               static_cast<uint16>(BoneLeg)) ||
            !AddRenderLod(mesh, bulk, vertices.View(), indices.View(), true, 500.0f)) {
            return false;
        }

        vertices.Clear();
        indices.Clear();
        return AppendSkinnedQuad(vertices, indices, 0.0f, BodyQuadSizes[0],
                                 static_cast<uint16>(BoneRoot)) &&
               AddRenderLod(mesh, bulk, vertices.View(), indices.View(), false, 0.0f) &&
               AddRegion(mesh, RegionArms, 0, armsTriangles, 0, 2, 0, 4, 100.0f) &&
               AddRegion(mesh, RegionHands, 0, 4, 2, 2, 4, 4, 400.0f) &&
               AddRegion(mesh, RegionLegs, 1, 2, 0, 2, 0, 4, 0.0f) &&
               AddRegion(mesh, RegionEmpty, 0, 4, 0, 0, 0, 0, 0.0f) &&
               AddRegion(mesh, RegionGone, -1, 0, 0, 0, 0, 0, 0.0f);
    }

    bool FillSmall(SkeletalMesh& mesh, MemoryBulkSource& bulk) noexcept {
        Array<SkinnedLodVertex> vertices(allocator);
        Array<uint32> indices(allocator);
        return AppendSkinnedQuad(vertices, indices, 0.0f, BodyQuadSizes[0],
                                 static_cast<uint16>(BoneRoot)) &&
               AddRenderLod(mesh, bulk, vertices.View(), indices.View(), false, 0.0f);
    }

    // UV가 꼭짓점 / 크기인 사각형 하나(leg)의 LOD 하나다.
    bool FillUvQuad(SkeletalMesh& mesh, MemoryBulkSource& bulk) noexcept {
        Array<SkinnedLodVertex> vertices(allocator);
        Array<uint32> indices(allocator);
        if (!AppendSkinnedQuad(vertices, indices, 0.0f, BodyQuadSizes[0],
                               static_cast<uint16>(BoneLeg))) {
            return false;
        }

        for (SkinnedLodVertex& vertex : vertices) {
            vertex.base.uvs[0] = Vec2(vertex.base.position.x / BodyQuadSizes[0],
                                      vertex.base.position.y / BodyQuadSizes[0]);
        }

        return AddRenderLod(mesh, bulk, vertices.View(), indices.View(), false, 0.0f);
    }

    // 정점 byte가 빠진 LOD다(섹션·정점 수·boneMap은 남는다 — 전용 서버 쿠킹).
    bool FillServer(SkeletalMesh& mesh) noexcept {
        auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
        if (!lod) {
            return false;
        }

        lod.Value()->vertexCount = SkinnedQuadCorners;
        MeshRenderSection section;
        section.triangleCount = 2;
        section.maxVertex = SkinnedQuadCorners - 1;
        return lod.Value()->sections.TryPushBack(section) &&
               lod.Value()->boneMap.TryPushBack(static_cast<uint16>(BoneRoot)) &&
               lod.Value()->requiredBones.TryPushBack(static_cast<uint16>(BoneRoot));
    }

    // 렌더 데이터를 id에 맞게 채운다(inverse bind·LOD·영역).
    bool FillMesh(uint64 id, SkeletalMesh& mesh, MemoryBulkSource& bulk) noexcept {
        mesh.renderData.box =
            Box<double>(Vec3d(-100.0, -100.0, -100.0), Vec3d(100.0, 100.0, 100.0));
        mesh.renderData.sphereRadius = 200.0;
        if (!FillBones(mesh.bones) || !AddIdentityInverseBinds(mesh, bulk, allocator)) {
            return false;
        }

        switch (id) {
        case MeshBody:
            return FillBody(mesh, bulk);
        case MeshBadRegion:
            return FillBody(mesh, bulk, 3);
        case MeshSmall:
        case MeshNoSkeleton:
            return FillSmall(mesh, bulk);
        case MeshServer:
            return FillServer(mesh);
        case MeshNoLods:
            return true;
        case MeshUvQuad:
            return FillUvQuad(mesh, bulk);
        default:
            return false;
        }
    }

    // 스켈레톤 참조(NoSkeleton 밖)를 둔 뒤 메시 Borrow를 쥔 채 머티리얼 슬롯 하나를 더하고 채운다
    // (Registry 컨테이너 live 변경은 owner Borrow 안에서 — WithBorrow).
    bool AddMesh(uint64 id) noexcept {
        const ObjectHandle handle = NewAsset<SkeletalMesh>(id);
        auto* mesh = Pointer<SkeletalMesh>(*meshSource, handle);
        if (mesh == nullptr) {
            return false;
        }

        if (id != MeshNoSkeleton && !meshSource->SetReference(meshSource->OwnerAccess(), handle,
                                                              mesh->skeleton, skeletonSource)) {
            return false;
        }

        MemoryBulkSource bulk(allocator);
        const bool filled =
            WithBorrow<SkeletalMesh>(*meshSource, handle, [&](SkeletalMesh& value) noexcept {
                return meshSource->AddElement(meshSource->OwnerAccess(), handle,
                                              value.materialSlots) &&
                       FillMesh(id, value, bulk);
            });
        return filled && WritePackage(id, &bulk);
    }

    bool WriteAssets() noexcept {
        return AddSkeleton() && AddMesh(MeshBody) && AddMesh(MeshSmall) && AddMesh(MeshNoLods) &&
               AddMesh(MeshServer) && AddMesh(MeshNoSkeleton) && AddMesh(MeshBadRegion) &&
               AddMesh(MeshUvQuad);
    }

    // --- 실행 ---

    bool StartManager() noexcept {
        FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = SkinnedCookedRoot;
        config.loader.runtimeProfile = SkinnedProfile;
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{SkinnedManagerContextHigh, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    bool StartWorld(WorldKind kind) noexcept {
        subsystemTypes[0] = ComponentAssetLoader::Type();
        subsystemTypes[1] = PlumeWorldSubsystem::Type();
        WorldDesc desc;
        desc.name = "PlumeSkeletalMeshWorld";
        desc.context = {0x504c534b57ull, 1};
        desc.timeStep = {SkinnedFrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, 2);
        desc.objects.names = &names;
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());
        if (!world->Initialize() ||
            !world->GetSubsystem<ComponentAssetLoader>()->BindManager(*manager).IsOk()) {
            return false;
        }

        return kind != WorldKind::Game || world->BeginPlay().IsOk();
    }

    // 읽기와 준비를 내보내며 남은 단위·통지가 없을 때까지 돌린다.
    bool Settle() noexcept {
        constexpr uint32 RoundLimit = 1000;
        for (uint32 round = 0; round < RoundLimit; ++round) {
            io.Complete();
            worker.RunAll();
            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Pump() || !manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0 &&
                world->GetSubsystem<ComponentAssetLoader>()->Stats().pending == 0) {
                return true;
            }
        }

        return false;
    }

    bool Tick() noexcept {
        return world->Tick(SkinnedFrameSeconds).IsOk();
    }

    // 로드를 마치고 World를 한 번 돌린다(컴포넌트 메시 준비 통지가 들어간다).
    bool SettleAndTick() noexcept {
        return Settle() && Tick() && Settle();
    }

    ObjectHandle SpawnActor() noexcept {
        auto actor = world->SpawnActor<Actor>();
        return actor ? actor.Value() : ObjectHandle{};
    }

    // actor에 T(SkinnedMeshComponent 파생)를 더한다(mesh 0이면 메시 없음). parent가 있으면 그
    // 아래에 붙이고, 없고 actor에 root가 없으면 root로 둔다(RootIfNone).
    template <class T>
    ObjectHandle AddSkinned(ObjectHandle actor, uint64 mesh, ObjectHandle parent = {}) noexcept {
        auto added = world->AddComponent<T>(actor);
        if (!added || !SetMesh(added.Value(), mesh) || !Attach(added.Value(), parent) ||
            !RootIfNone(actor, added.Value(), parent)) {
            return {};
        }

        return added.Value();
    }

    // parent 없이 더한 scene 컴포넌트를, actor에 root가 없으면 root로 둔다. World::AddComponent는
    // root를 정하지 않는다(Actor::SetRootComponent만 정한다) — 시험 Actor의 첫 scene 컴포넌트가
    // UE AActor::AddComponent처럼 root가 되게 한다.
    bool RootIfNone(ObjectHandle actor, ObjectHandle component, ObjectHandle parent) noexcept {
        if (!parent.IsNull()) {
            return true;
        }

        auto set = world->With<Actor>(actor, [&](Actor& value) noexcept {
            return !value.RootComponent().IsNull() || value.SetRootComponent(component).IsOk();
        });
        return set && set.Value();
    }

    ObjectHandle AddSkeletal(ObjectHandle actor, uint64 mesh, ObjectHandle parent = {}) noexcept {
        return AddSkinned<SkeletalMeshComponent>(actor, mesh, parent);
    }

    ObjectHandle AddPoseable(ObjectHandle actor, uint64 mesh, ObjectHandle parent = {}) noexcept {
        return AddSkinned<PoseableMeshComponent>(actor, mesh, parent);
    }

    bool SetMesh(ObjectHandle component, uint64 mesh) noexcept {
        SoftObjectRef<SkinnedAsset> value(allocator);
        if (mesh != 0 && !value.TryAssign(FixedId(mesh), {})) {
            return false;
        }

        auto set = world->With<SkinnedMeshComponent>(
            component, [&](SkinnedMeshComponent& target) noexcept {
                return target.SetSkinnedAsset(value).IsOk();
            });
        return set && set.Value();
    }

    // 컴포넌트에 로드 사본이 있는가다.
    bool Loaded(ObjectHandle component) noexcept {
        auto loaded =
            world->With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& mesh) noexcept {
                return static_cast<bool>(mesh.LoadedSkinnedMeshShared());
            });
        return loaded && loaded.Value();
    }

    // 컴포넌트의 지금 로드 사본이다(없으면 null — 비교에만 쓴다).
    SharedPtr<const SkinnedMeshShared> LoadedCopy(ObjectHandle component) noexcept {
        SharedPtr<const SkinnedMeshShared> copy;
        (void)world->With<SkinnedMeshComponent>(component,
                                                [&copy](SkinnedMeshComponent& mesh) noexcept {
                                                    copy = mesh.LoadedSkinnedMeshShared();
                                                });
        return copy;
    }

    // Poseable 컴포넌트의 bone을 component 공간 위치 location으로 둔다(다음 Tick에 보인다).
    bool PoseBone(ObjectHandle component, StringView bone, const Vec3d& location) noexcept {
        const Name name = Intern(bone);
        auto set = world->With<PoseableMeshComponent>(
            component, [&](PoseableMeshComponent& mesh) noexcept {
                return mesh.SetBoneLocationByName(name, location, BoneSpace::Component).IsOk();
            });
        return set && set.Value();
    }

    // 컴포넌트 component 공간 뼈 값 bone이다(없으면 항등).
    Transform3f ComponentBone(ObjectHandle component, int32 bone) noexcept {
        auto read = world->With<SkinnedMeshComponent>(
            component, [bone](SkinnedMeshComponent& mesh) noexcept {
                const Span<const Transform3f> pose = mesh.ComponentSpaceTransforms();
                return static_cast<usize>(bone) < pose.Size() ? pose[static_cast<usize>(bone)]
                                                              : Transform3f::Identity();
            });
        return read ? read.Value() : Transform3f::Identity();
    }

    ObjectHandle AddSceneComponent(ObjectHandle actor, ObjectHandle parent = {}) noexcept {
        auto added = world->AddComponent<SceneComponent>(actor);
        if (!added || !Attach(added.Value(), parent) || !RootIfNone(actor, added.Value(), parent)) {
            return {};
        }

        return added.Value();
    }

    bool Attach(ObjectHandle child, ObjectHandle parent) noexcept {
        if (parent.IsNull()) {
            return true;
        }

        auto attached = world->With<SceneComponent>(
            child, [&](SceneComponent& scene) noexcept { return scene.AttachTo(parent).IsOk(); });
        return attached && attached.Value();
    }

    bool Place(ObjectHandle component, const Transform& transform) noexcept {
        auto placed = world->With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(transform).IsOk();
        });
        return placed && placed.Value();
    }

    bool SetTags(ObjectHandle component, std::initializer_list<StringView> tags) noexcept {
        Array<Name> values(allocator);
        for (const StringView tag : tags) {
            if (!values.TryPushBack(Intern(tag))) {
                return false;
            }
        }

        auto set = world->With<Component>(component, [&](Component& value) noexcept {
            return value.SetTags(values.View()).IsOk();
        });
        return set && set.Value();
    }

    // owner(장면 컴포넌트 — 없으면 빈 handle)가 가진 효과를 at에 더하고 인스턴스를 돌려준다.
    PlumeSystemInstance* AddEffect(ObjectHandle owner,
                                   const Transform& at = Transform::Identity()) noexcept {
        PlumeEffectOwner effectOwner;
        effectOwner.component = owner;
        PlumeInstanceSimSettings settings;
        settings.transform = at;
        auto added = plume->AddEffect(data, PlumeLateUpdatePhase, effectOwner, settings);
        return added ? plume->FindInstance(added.Value()) : nullptr;
    }

    PlumeSkinningDataCache& Cache() noexcept {
        return *plume->SkinningData();
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken lateTickToken{};
    bool lateTickRegistered = false;
    NamePool names;
    UniquePtr<ObjectRegistry> meshSource;
    RootRef<Package> packages[PackageCount];
    ObjectHandle skeletonSource;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    TestPackageIo io;
    TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystemTypes[2];
    UniquePtr<World> world;
    PlumeWorldSubsystem* plume = nullptr;
    RuntimeSource source;
    SharedPtr<const PlumeSystemRuntimeData> data;
    bool ready = false;
};

// 효과 인스턴스에 붙인 SkeletalMesh 포트 실행 객체 하나다(묶음처럼 0으로 채운 16 byte 정렬 블록).
// Rebuild는 묶음의 다시 만들기(지우고 다시 초기화)와 같다. compiled가 있으면 초기화가 그 컴파일
// 결과의 근원 0 호출을 본다(UV 찾기 함수가 있으면 UV 매핑을 연다 — PU8g4d).
struct SkinnedPortInstance {
    SkinnedPortInstance(Allocator& allocator, SkeletalMeshPortSettings settings,
                        const PlumeSystemInstance* instance,
                        const PlumeCompiledSystemData* compiled = nullptr) noexcept
        : runtime(allocator, Move(settings)) {
        plume_hand_test::Need(instance != nullptr, "skeletal mesh port test needs an instance");
        context.instance = instance;
        context.compiled = compiled;
        Init();
    }

    ~SkinnedPortInstance() noexcept {
        Destroy();
    }

    SkinnedPortInstance(const SkinnedPortInstance&) = delete;
    SkinnedPortInstance& operator=(const SkinnedPortInstance&) = delete;

    void Init() noexcept {
        memset(storage, 0, sizeof(storage));
        auto initialized = runtime.InitInstance(storage, context);
        initError = initialized ? ErrorCode::None : initialized.Error();
        live = initialized.IsOk();
    }

    void Destroy() noexcept {
        if (live) {
            runtime.DestroyInstance(storage, context);
            live = false;
        }
    }

    void Rebuild() noexcept {
        Destroy();
        Init();
    }

    SkeletalMeshPortInstanceData& State() noexcept {
        return *reinterpret_cast<SkeletalMeshPortInstanceData*>(storage);
    }

    // 앞 tick이다(참이면 다시 만들기 요청).
    bool Tick() noexcept {
        return runtime.TickInstance(storage, context, SkinnedFrameSecondsFloat);
    }

    bool MeshValid() noexcept {
        return live && State().meshValid;
    }

    int32 VertexCount() noexcept {
        return live && State().lod.HasValue() ? static_cast<int32>(State().lod->VertexCount()) : 0;
    }

    // 찾은 결과가 (component, mesh)인가다(mesh 0은 메시 없음).
    bool Found(ObjectHandle component, uint64 mesh) noexcept {
        return live && State().sourceComponent == component &&
               State().meshAsset == (mesh == 0 ? AssetId{} : SkinnedId(mesh));
    }

    SkeletalMeshPortRuntime runtime;
    PlumePortInstanceContext context;
    alignas(16) uint8 storage[sizeof(SkeletalMeshPortInstanceData)];
    ErrorCode initError = ErrorCode::None;
    bool live = false;
};

// 시험 설정이다(allocator는 rig 것).
inline SkeletalMeshPortSettings SkinnedSettings(
    SkeletalMeshWorldRig& rig, PlumeSkeletalMeshSourceMode mode, uint64 defaultMesh = 0,
    PlumeSkeletalMeshSkinningMode skinning = PlumeSkeletalMeshSkinningMode::SkinOnTheFly) noexcept {
    SkeletalMeshPortSettings settings(rig.allocator);
    settings.sourceMode = mode;
    settings.skinningMode = skinning;
    if (defaultMesh != 0) {
        plume_hand_test::Need(settings.defaultMesh.TryAssign(FixedId(defaultMesh), {}).IsOk(),
                              "default mesh was not set");
    }

    return settings;
}

// 문자열 목록을 칸(Array<String>)에 둔다.
inline void SetTexts(Array<String>& out, std::initializer_list<StringView> texts) noexcept {
    for (const StringView text : texts) {
        String value(out.GetAllocator());
        plume_hand_test::Need(value.TryAssign(text).IsOk() && out.TryPushBack(Move(value)).IsOk(),
                              "settings text was not set");
    }
}

} // namespace rocks::engine_plume_skeletal_mesh_world_test
