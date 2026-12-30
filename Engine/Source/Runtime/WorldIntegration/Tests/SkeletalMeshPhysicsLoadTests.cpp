#include "SkinnedMeshTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Physics/PhysicsSettings.h>
#include <Physics/PhysicsShapeCook.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/SimpleCollision.h>
#include <WorldIntegration/Physics/BodyMaterialResolverSubsystem.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Tests/ComponentEditTestSupport.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// skinned 메시 로더 경로의 physics asset 시험이다(Docs/Design/PhysicsModule 9.5절 구현(PH9e1)).
// 쿠킹 Skeleton·PhysicsAsset·SkeletalMesh 패키지를 손으로 돌리는 로더 IO·worker 위의 AssetManager로
// 읽고, World의 ComponentAssetLoader가 메시 사본(그 physics asset)과 override 사본을 넣는다. 순서는
// 모두 시험이 정한다(Settle·Tick — 시간에 기대지 않는다).
namespace rocks::test::skeletal_mesh_physics_load_tests_file {

using asset_test::FixedId;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::SettingsFixture;

namespace {

constexpr double LoadFrameSeconds = 1.0 / 60.0;
// 시험 패키지 id다(FixedId 하위 값 — 매니페스트는 id 오름차순, 참조되는 쪽을 먼저 쓴다).
// Skeleton: 뼈 root → arm(x 10) → hand(x 10). PhysicsRagdoll: body root(Kinematic)·arm(Simulated)과
// constraint arm → root. PhysicsHand: body hand(Simulated) 하나. MeshWithPhysics: PhysicsRagdoll을
// 참조하는 메시. MeshBare: physics asset 없는 메시. PhysicsCookedHull·PhysicsStaleHull·
// PhysicsCookedCount·PhysicsCookedEmpty: hand body 하나에 정육면체 convex와 쿠킹 hull(9.9.3절 PH9e4
// — Stale은 형식 libraryPatch가 다르고, Count는 같은 ref 둘, Empty는 빈 ref 하나다). MeshTwin:
// PhysicsRagdoll을 참조하는 다른 메시. MeshCookedA·MeshCookedB: PhysicsCookedHull을 참조하는 메시
// 둘(9.9.3절 PH9e4c — 객체마다 사본 하나). PhysicalSlot: 물리 재질. MaterialSlot: PhysicalSlot을
// 물리 재질로 둔 머티리얼. MeshSlotMaterial: PhysicsRagdoll과 슬롯 0 머티리얼 MaterialSlot을
// 참조하는 메시(9.9.12절 PH9e13a). PhysicsBodyOverride: PhysicsRagdoll과 같되 arm body override가
// PhysicalSlot. MeshBodyOverride: PhysicsBodyOverride를 참조하는 메시(PH9e13b).
constexpr uint64 SkeletonPackage = 51;
constexpr uint64 PhysicsRagdoll = 52;
constexpr uint64 PhysicsHand = 53;
constexpr uint64 MeshWithPhysics = 54;
constexpr uint64 MeshBare = 55;
constexpr uint64 PhysicsCookedHull = 56;
constexpr uint64 PhysicsStaleHull = 57;
constexpr uint64 PhysicsCookedCount = 58;
constexpr uint64 PhysicsCookedEmpty = 59;
constexpr uint64 MeshTwin = 60;
constexpr uint64 MeshCookedA = 61;
constexpr uint64 MeshCookedB = 62;
constexpr uint64 PhysicalSlot = 63;
constexpr uint64 MaterialSlot = 64;
constexpr uint64 MeshSlotMaterial = 65;
constexpr uint64 PhysicsBodyOverride = 66;
constexpr uint64 MeshBodyOverride = 67;
constexpr uint64 MeshEmpty = 68;
constexpr usize PackageCount = 18;
// 쿠킹 hull 정육면체 반폭(cm)과 점 수다.
constexpr double CookedHullHalf = 3.0;
constexpr usize CookedHullCorners = 8;
constexpr double LoadBoneSpacing = 10.0; // cm
constexpr float LoadBodyRadius = 2.0f;   // cm
constexpr usize RagdollBodies = 2;
constexpr usize HandBodies = 1;
constexpr usize RagdollConstraints = 1;
constexpr int32 LoadBoneCount = 3;
// 패키지 path 순서(AddFile 순 — 위 id 순)에서 PhysicsHand의 자리다.
constexpr usize PhysicsHandFile = 2;
// MaterialSlot의 자리다.
constexpr usize MaterialSlotFile = 13;
// PhysicalSlot의 자리다.
constexpr usize PhysicalSlotFile = 12;
// 물리 재질 PhysicalSlot의 표면 번호와 뼈 위에서 아래로 쏘는 trace 높이(cm)다.
constexpr uint8 SlotSurface = 7;
constexpr double LoadTraceReach = 50.0;
// World 시험 문맥과 고정 스텝(초당 60, 최대 0.25초, 프레임당 최대 8스텝)이다.
constexpr uint64 LoadWorldContext = 0x534b4c4f4144ull;
constexpr double LoadMaxFrameSeconds = 0.25;
constexpr uint32 LoadMaxSteps = 8;
// [0] loader, [1] 물리 장면, [2] 재질 해석 접점이다.
constexpr usize LoadSubsystemCount = 3;

// physics asset 로드 경고(WorldIntegration.PhysicsAssetLoad) 수와 그 가운데 로드 실패 통지 수·쿠킹
// hull 검증 위반 수, 쿠킹 형식 불일치(Physics — libraryPatch) 수, 쿠킹 hull 없는 convex 건너뜀
// (WorldIntegration.SkeletalPhysics) 수다.
class PhysicsLoadWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        if (event.category == StringView("WorldIntegration.PhysicsAssetLoad")) {
            ++count;
            typeMismatch += message.Contains("failed to load: TypeMismatch", Exact) ? 1 : 0;
            cookedCollision += message.Contains("(CookedCollision,", Exact) ? 1 : 0;
        } else if (event.category == StringView("Physics")) {
            staleFormat +=
                message.Contains("format differs from this build in libraryPatch", Exact) ? 1 : 0;
        } else if (event.category == StringView("WorldIntegration.SkeletalPhysics")) {
            skippedConvexes += message.Contains("have no cooked hull", Exact) ? 1 : 0;
        } else if (event.category == StringView("WorldIntegration.SkinnedMeshLoad")) {
            ++meshLoad;
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
    uint32 typeMismatch = 0;
    uint32 cookedCollision = 0;
    uint32 staleFormat = 0;
    uint32 skippedConvexes = 0;
    // 스킨 메시 로드 경고(WorldIntegration.SkinnedMeshLoad)다.
    uint32 meshLoad = 0;
};

// 시험 동안 Manual LogSystem을 설치하고 PhysicsLoadWarnings를 붙인다(앞 시험이 남긴 기록 알림은
// 먼저 버린다). Pump로 기록을 sink에 보낸다.
// 같은 객체의 다른 값 타입 키를 보는 시험 공유 값이다.
struct OtherObjectShared final : ComponentAssetShared {};

struct PhysicsLoadLogCapture {
    PhysicsLoadLogCapture() noexcept
        : drained(Drain(allocator)), logs(allocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(warnings).IsOk();
    }

    static bool Drain(Allocator& allocator) noexcept {
        LogSystem reset(allocator, LogSystemConfig::ForTool());
        (void)reset.Start();
        LogInstallScope scope(reset);
        return true;
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    PhysicsLoadWarnings warnings;
    SystemAllocator allocator;
    bool drained = false;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 컴포넌트 물리 상태 생성 통지 수다.
struct PhysicsLoadReceived {
    static inline int created = 0;
};

// 컴포넌트에서 읽은 물리 값이다.
struct PhysicsView {
    const PhysicsAssetShared* physics = nullptr;
    const PhysicsAssetShared* meshPhysics = nullptr;
    const SkinnedMeshShared* mesh = nullptr;
    usize bodies = 0;
    usize liveBodies = 0;
    usize constraints = 0;
    bool physicsPending = false;
    bool meshPending = false;
};

struct SkinnedLoadRig {
    SkinnedLoadRig() noexcept
        : types(allocator), modules(types, allocator), names(allocator), manifest(allocator),
          files(allocator), paths(allocator), io(allocator), worker(allocator) {
        ready = RegisterWorldIntegrationTypes(modules).IsOk() && names.Initialize().IsOk();
        if (ready) {
            auto token = RegisterNativeClass<EmptyActor>(types);
            ready = token.IsOk();
            if (token) {
                emptyToken = token.Value();
                emptyRegistered = true;
            }
        }

        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        constexpr uint64 SourceContextHigh = 0x534b4c4f41445352ull;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        ready = ready && source.Get() != nullptr;
        // 설정 문맥은 형식 등록 뒤에 만든다(물리 상태 생성이 읽는 CVar).
        if (ready) {
            auto settingsMade = UniquePtr<SettingsFixture>::TryMake(allocator, allocator, types);
            ready = settingsMade.IsOk() && settingsMade.Value()->ready;
            if (settingsMade) {
                settings = Move(settingsMade.Value());
            }
        }

        subsystemTypes[0] = ComponentAssetLoader::Type();
        subsystemTypes[1] = PhysicsWorldSubsystem::Type();
        subsystemTypes[2] = BodyMaterialResolverSubsystem::Type();
    }

    ~SkinnedLoadRig() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
        for (RootRef<Package>& package : packages) {
            package.Reset();
        }

        source.Reset();
        if (emptyRegistered) {
            CHECK(types.Unregister(emptyToken).IsOk());
        }

        CHECK(modules.Unregister());
    }

    Name Intern(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    // 쿠킹 패키지 file을 매니페스트·IO 목록에 더한다.
    bool AddFile(uint64 id, Array<uint8> file) noexcept {
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !asset_test::FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        return asset_test::LoaderPackagePath(path, root, id, added.Value()->packageHash) &&
               copy.TryAssign(path.View()).IsOk() && paths.TryPushBack(Move(copy)).IsOk() &&
               files.TryPushBack(Move(file)).IsOk();
    }

    // id 패키지를 만들고 T 객체 하나를 넣는다. 패키지는 다른 패키지가 참조하도록 쥔다.
    template <class T>
    ObjectHandle NewAsset(uint64 id, usize slot) noexcept {
        ObjectRegistry& registry = *source;
        auto package =
            NewPackage(registry, registry.OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return {};
        }

        packages[slot] = Move(package.Value());
        return asset_test::Make<T>(registry, GeneratedType<T>::Id(), packages[slot].Handle(), "");
    }

    bool WritePackage(uint64 id, usize slot) noexcept {
        return AddFile(id, asset_test::Write(allocator, *source, packages[slot].Handle(),
                                             asset_test::CookedOptions()));
    }

    // 시험 뼈 root → arm → hand를 hierarchy에 넣는다.
    bool FillBones(BoneHierarchy& hierarchy) noexcept {
        const StringView bones[] = {"root", "arm", "hand"};
        for (int32 index = 0; index < LoadBoneCount; ++index) {
            BoneInfo bone(allocator);
            bone.name = Intern(bones[index]);
            bone.parentIndex = index - 1;
            const Vec3d offset = index == 0 ? Vec3d::Zero() : Vec3d(LoadBoneSpacing, 0.0, 0.0);
            if (!hierarchy.bones.TryPushBack(Move(bone)) ||
                !hierarchy.referencePose.TryPushBack(
                    Transform(Quatd::Identity(), offset, Vec3d::One()))) {
                return false;
            }
        }

        return true;
    }

    bool AddSkeleton() noexcept {
        skeleton = NewAsset<Skeleton>(SkeletonPackage, 0);
        return !skeleton.IsNull() &&
               asset_test::WithBorrow<Skeleton>(
                   *source, skeleton,
                   [&](Skeleton& value) noexcept {
                       for (int32 index = 0; index < LoadBoneCount; ++index) {
                           if (!value.retargetModes.TryPushBack(
                                   BoneTranslationRetarget::Animation)) {
                               return false;
                           }
                       }

                       return FillBones(value.bones);
                   }) &&
               WritePackage(SkeletonPackage, 0);
    }

    // physics asset 패키지다(위 PhysicsRagdoll·PhysicsHand 설명).
    bool AddPhysics(uint64 id, usize slot, ObjectHandle& out) noexcept {
        out = NewAsset<PhysicsAsset>(id, slot);
        if (out.IsNull()) {
            return false;
        }

        ObjectRegistry& registry = *source;
        const ObjectHandle handle = out;
        const bool ragdoll = id == PhysicsRagdoll || id == PhysicsBodyOverride;
        const bool filled = asset_test::WithBorrow<PhysicsAsset>(
            registry, handle, [&](PhysicsAsset& asset) noexcept {
                const StringView bones[] = {"root", "arm"};
                const BodyPhysicsType kinds[] = {BodyPhysicsType::Kinematic,
                                                 BodyPhysicsType::Simulated};
                const usize count = ragdoll ? RagdollBodies : HandBodies;
                for (usize index = 0; index < count; ++index) {
                    auto added = registry.AddElement(registry.OwnerAccess(), handle, asset.bodies);
                    if (!added) {
                        return false;
                    }

                    PhysicsAssetBody& body = asset.bodies[added.Value()];
                    body.boneName = Intern(ragdoll ? bones[index] : StringView("hand"));
                    body.physicsType = ragdoll ? kinds[index] : BodyPhysicsType::Simulated;
                    CollisionSphere sphere;
                    sphere.radius = LoadBodyRadius;
                    if (!body.geometry.spheres.TryPushBack(sphere)) {
                        return false;
                    }

                    if (id == PhysicsBodyOverride && index == 1 &&
                        !body.settings.physMaterialOverride.TryAssign(FixedId(PhysicalSlot), {})) {
                        return false;
                    }
                }

                if (!ragdoll) {
                    return true;
                }

                PhysicsAssetConstraint constraint(allocator);
                constraint.jointName = Intern("arm");
                constraint.childBone = Intern("arm");
                constraint.parentBone = Intern("root");
                constraint.parentFrame.translation = Vec3d(LoadBoneSpacing, 0.0, 0.0);
                return asset.constraints.TryPushBack(Move(constraint)).IsOk();
            });
        return filled && WritePackage(id, slot);
    }

    // 쿠킹 hull physics asset 패키지다(위 PhysicsCookedHull·PhysicsStaleHull 설명). 점과 hull은
    // 패키지 안 bulk다.
    bool AddCookedPhysics(uint64 id, usize slot) noexcept {
        const ObjectHandle handle = NewAsset<PhysicsAsset>(id, slot);
        if (handle.IsNull()) {
            return false;
        }

        if (id == PhysicsCookedHull) {
            cookedPhysics = handle;
        }

        Vec3d corners[CookedHullCorners];
        for (usize corner = 0; corner < CookedHullCorners; ++corner) {
            corners[corner] = Vec3d((corner & 1) != 0 ? CookedHullHalf : -CookedHullHalf,
                                    (corner & 2) != 0 ? CookedHullHalf : -CookedHullHalf,
                                    (corner & 4) != 0 ? CookedHullHalf : -CookedHullHalf);
        }

        MemoryBulkSource bulk(allocator);
        ConvexGeometry geometry(allocator);
        CollisionConvex convex;
        const PhysicsSettings settings;
        CookedShape hull(allocator);
        if (!geometry.vertices.TryAppend(Span<const Vec3d>(corners, CookedHullCorners)) ||
            !StoreConvexGeometry(geometry, bulk, convex) ||
            !CookConvexShape(Span<const Vec3d>(corners, CookedHullCorners), settings, hull)) {
            return false;
        }

        CookedShapeFormat format = hull.format;
        if (id == PhysicsStaleHull) {
            ++format.libraryPatch;
        }

        auto hullRef = bulk.Add(Move(hull.bytes));
        if (!hullRef) {
            return false;
        }

        ObjectRegistry& registry = *source;
        const bool filled = asset_test::WithBorrow<PhysicsAsset>(
            registry, handle, [&](PhysicsAsset& asset) noexcept {
                auto added = registry.AddElement(registry.OwnerAccess(), handle, asset.bodies);
                if (!added) {
                    return false;
                }

                PhysicsAssetBody& body = asset.bodies[added.Value()];
                body.boneName = Intern("hand");
                body.physicsType = BodyPhysicsType::Simulated;
                asset.cookedFormat = format;
                if (!body.geometry.convexes.TryPushBack(convex)) {
                    return false;
                }

                if (id == PhysicsCookedEmpty) {
                    return body.cookedConvexes.TryPushBack(BulkDataRef{}).IsOk();
                }

                const usize refs = id == PhysicsCookedCount ? 2 : 1;
                for (usize index = 0; index < refs; ++index) {
                    if (!body.cookedConvexes.TryPushBack(hullRef.Value())) {
                        return false;
                    }
                }

                return true;
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = &bulk;
        return AddFile(id, asset_test::Write(allocator, *source, packages[slot].Handle(), options));
    }

    // 물리 재질 패키지(PhysicalSlot — 표면 SlotSurface)와 그것을 물리 재질로 둔 머티리얼 패키지
    // (MaterialSlot)다.
    bool AddSlotMaterials() noexcept {
        ObjectRegistry& registry = *source;
        const ObjectHandle physical = NewAsset<PhysicalMaterial>(PhysicalSlot, 12);
        if (physical.IsNull() ||
            !asset_test::WithBorrow<PhysicalMaterial>(registry, physical,
                                                      [](PhysicalMaterial& value) noexcept {
                                                          value.surfaceType = SlotSurface;
                                                          return true;
                                                      }) ||
            !WritePackage(PhysicalSlot, 12)) {
            return false;
        }

        slotMaterial = NewAsset<rocks::Material>(MaterialSlot, 13);
        return !slotMaterial.IsNull() &&
               asset_test::WithBorrow<rocks::Material>(
                   registry, slotMaterial,
                   [&](rocks::Material& value) noexcept {
                       return registry
                           .SetReference(registry.OwnerAccess(), slotMaterial,
                                         value.physicalMaterial, physical)
                           .IsOk();
                   }) &&
               WritePackage(MaterialSlot, 13);
    }

    // 메시 패키지다(스켈레톤 hard 참조, physics가 null이 아니면 그 physics asset hard 참조,
    // MeshSlotMaterial이면 슬롯 0 머티리얼 MaterialSlot hard 참조).
    bool AddMesh(uint64 id, usize slot, ObjectHandle physics) noexcept {
        const ObjectHandle mesh = NewAsset<SkeletalMesh>(id, slot);
        if (mesh.IsNull()) {
            return false;
        }

        ObjectRegistry& registry = *source;
        const bool filled =
            asset_test::WithBorrow<SkeletalMesh>(registry, mesh, [&](SkeletalMesh& value) noexcept {
                if (!FillBones(value.bones) || !registry.SetReference(registry.OwnerAccess(), mesh,
                                                                      value.skeleton, skeleton)) {
                    return false;
                }

                if (id == MeshSlotMaterial &&
                    (!registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots) ||
                     !registry
                          .SetElementReference(registry.OwnerAccess(), mesh, value.materialSlots, 0,
                                               value.materialSlots[0].material, slotMaterial)
                          .IsOk())) {
                    return false;
                }

                return physics.IsNull() ||
                       registry
                           .SetReference(registry.OwnerAccess(), mesh, value.physicsAsset, physics)
                           .IsOk();
            });
        return filled && WritePackage(id, slot);
    }

    // 막 만든 것 같은 빈 메시 패키지다(본·LOD·스켈레톤 없음 — 에디터의 새 SkeletalMesh). per-poly
    // 충돌을 켜고 physics asset도 둔다.
    bool AddEmptyMesh() noexcept {
        const ObjectHandle mesh = NewAsset<SkeletalMesh>(MeshEmpty, 17);
        ObjectRegistry& registry = *source;
        return !mesh.IsNull() &&
               asset_test::WithBorrow<SkeletalMesh>(registry, mesh,
                                                    [&](SkeletalMesh& value) noexcept {
                                                        value.enablePerPolyCollision = true;
                                                        return registry
                                                            .SetReference(registry.OwnerAccess(),
                                                                          mesh, value.physicsAsset,
                                                                          ragdollPhysics)
                                                            .IsOk();
                                                    }) &&
               WritePackage(MeshEmpty, 17);
    }

    // 패키지를 쓰고 AssetManager를 시작한다.
    bool StartAssets() noexcept {
        if (!ready || !AddSkeleton() || !AddPhysics(PhysicsRagdoll, 1, ragdollPhysics) ||
            !AddPhysics(PhysicsHand, 2, handPhysics) ||
            !AddMesh(MeshWithPhysics, 3, ragdollPhysics) || !AddMesh(MeshBare, 4, {}) ||
            !AddCookedPhysics(PhysicsCookedHull, 5) || !AddCookedPhysics(PhysicsStaleHull, 6) ||
            !AddCookedPhysics(PhysicsCookedCount, 7) || !AddCookedPhysics(PhysicsCookedEmpty, 8) ||
            !AddMesh(MeshTwin, 9, ragdollPhysics) || !AddMesh(MeshCookedA, 10, cookedPhysics) ||
            !AddMesh(MeshCookedB, 11, cookedPhysics) || !AddSlotMaterials() ||
            !AddMesh(MeshSlotMaterial, 14, ragdollPhysics) ||
            !AddPhysics(PhysicsBodyOverride, 15, overridePhysics) ||
            !AddMesh(MeshBodyOverride, 16, overridePhysics) || !AddEmptyMesh()) {
            return false;
        }

        asset_test::FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator).IsOk()) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        constexpr uint64 ManagerContextHigh = 0x534b4c4d47520000ull;
        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types;
        config.loader.manifest = &manifest;
        config.loader.cookedRoot = root;
        config.loader.runtimeProfile = "Windows";
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ContextId{ManagerContextHigh, 1};
        config.registryOptions.names = &names;
        auto made = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!made) {
            return false;
        }

        manager = Move(made.Value());
        return manager->Initialize().IsOk();
    }

    // 로더·물리 장면·재질 해석 접점이 있는 Game World를 만들고 manager에 묶어 시작한다.
    bool StartWorld() noexcept {
        WorldDesc desc;
        desc.name = "SkinnedLoads";
        desc.context = {LoadWorldContext, 1};
        desc.timeStep = {LoadFrameSeconds, LoadMaxFrameSeconds, LoadMaxSteps};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, LoadSubsystemCount);
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        PhysicsLoadReceived::created = 0;
        return world->Initialize().IsOk() && Loader()->BindManager(*manager).IsOk() &&
               world->BeginPlay().IsOk() && world->GetPhysicsScene() != nullptr;
    }

    bool Start() noexcept {
        return StartAssets() && StartWorld();
    }

    ComponentAssetLoader* Loader() const noexcept {
        return world->GetSubsystem<ComponentAssetLoader>();
    }

    // 로더 IO·worker를 내보내며 Pump를 로더 단위가 없어질 때까지 되풀이한다(횟수 상한).
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // Settle과 같되 withheld 패키지 읽기 완료만 쥐고 나머지를 돌린다(io.hold가 켜져 있어야
    // 한다). withheld 읽기만 쥔 채 남았고 로더 단위도 그 하나뿐이면 참이다(횟수 상한 — 다른
    // 읽기가 아직 시작하지 않은 첫 Pump에서 멈추지 않게 단위 수까지 본다).
    bool SettleExcept(StringView withheld) noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            bool released = true;
            while (released) {
                released = false;
                for (usize index = 0; index < io.held.Size(); ++index) {
                    const CookedPackageRead& read = *io.held[index].read;
                    const StringView heldPath(read.path, read.pathBytes);
                    if (heldPath != withheld) {
                        released = io.CompletePath(heldPath);
                        break;
                    }
                }
            }

            worker.RunAll();
            if (!manager->Pump()) {
                return false;
            }

            const bool onlyWithheld =
                io.held.Size() == 1 &&
                StringView(io.held[0].read->path, io.held[0].read->pathBytes) == withheld;
            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Describe(snapshot)) {
                return false;
            }

            if (onlyWithheld && worker.pending.IsEmpty() && snapshot.loader.units.Size() == 1) {
                return true;
            }
        }

        return false;
    }

    template <class T>
    SoftObjectRef<T> Soft(uint64 id) noexcept {
        SoftObjectRef<T> value(allocator);
        if (id != 0) {
            CHECK(value.TryAssign(FixedId(id), {}));
        }

        return value;
    }

    // 지연 Spawn한 actor에 SkeletalMeshComponent를 붙여 메시와 override(0이면 없음)·슬롯 0 override
    // 머티리얼(0이면 없음)을 정하고 FinishSpawning한다(등록이 요청한다). 물리 상태 생성 통지를
    // 센다.
    bool Spawn(uint64 mesh, uint64 physicsOverride, ObjectHandle& actor, ObjectHandle& component,
               uint64 material0 = 0) noexcept {
        auto spawned = world->SpawnActorDeferred<EmptyActor>();
        if (!spawned) {
            return false;
        }

        actor = spawned.Value();
        auto added = world->AddComponent<SkeletalMeshComponent>(actor);
        if (!added) {
            return false;
        }

        component = added.Value();
        const SoftObjectRef<SkinnedAsset> meshRef = Soft<SkinnedAsset>(mesh);
        const SoftObjectRef<PhysicsAsset> overrideRef = Soft<PhysicsAsset>(physicsOverride);
        const SoftObjectRef<MaterialBase> materialRef = Soft<MaterialBase>(material0);
        auto configured = world->With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& target) noexcept {
                (void)target.componentPhysicsStateChanged.TryAddLambda(
                    [](WeakObjectRef<PrimitiveComponent>,
                       ComponentPhysicsStateChange change) noexcept {
                        if (change == ComponentPhysicsStateChange::Created) {
                            ++PhysicsLoadReceived::created;
                        }
                    });
                return target.SetSkinnedAsset(meshRef).IsOk() &&
                       target.SetPhysicsAsset(overrideRef).IsOk() &&
                       (material0 == 0 || target.SetMaterial(0, materialRef).IsOk());
            });
        return configured && configured.Value() && world->FinishSpawning(actor).IsOk();
    }

    bool SetOverride(ObjectHandle component, uint64 physicsOverride) noexcept {
        const SoftObjectRef<PhysicsAsset> value = Soft<PhysicsAsset>(physicsOverride);
        auto set = world->With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& target) noexcept {
                return target.SetPhysicsAsset(value).IsOk();
            });
        return set && set.Value();
    }

    PhysicsView View(ObjectHandle component) noexcept {
        auto viewed = world->With<SkeletalMeshComponent>(
            component, [](SkeletalMeshComponent& target) noexcept {
                PhysicsView view;
                view.physics = target.GetPhysicsAsset();
                view.mesh = target.LoadedSkinnedMesh();
                view.meshPhysics = view.mesh != nullptr ? view.mesh->physicsAsset.Get() : nullptr;
                view.bodies = target.PhysicsBodies().Size();
                for (const PhysicsBodyHandle& body : target.PhysicsBodies()) {
                    view.liveBodies += body.IsNull() ? 0 : 1;
                }

                for (const PhysicsConstraintHandle& constraint : target.PhysicsConstraints()) {
                    view.constraints += constraint.IsNull() ? 0 : 1;
                }

                view.physicsPending = target.IsPhysicsAssetLoadPending();
                view.meshPending = target.IsMeshLoadPending();
                return view;
            });
        CHECK(viewed);
        return viewed ? viewed.Value() : PhysicsView{};
    }

    // 뼈 x 자리를 위에서 아래로 질의해 맞힌 물리 재질 표면 번호다(못 맞히면 거짓).
    bool TraceSurface(double x, uint8& surface) noexcept {
        QueryParams params;
        params.returnPhysicalMaterial = true;
        HitResult hit;
        if (!LineTraceFirst(*world, Vec3d(x, 0.0, LoadTraceReach), Vec3d(x, 0.0, -LoadTraceReach),
                            QueryFilter::ByChannel(CollisionChannel::Visibility), params, hit)) {
            return false;
        }

        surface = hit.surfaceType;
        return true;
    }

    bool Playing(ObjectHandle actor) noexcept {
        auto state = world->GetActorState(actor);
        return state && state.Value() == ActorState::Playing;
    }

    void Frames(int count) noexcept {
        for (int frame = 0; frame < count; ++frame) {
            CHECK(world->Tick(LoadFrameSeconds));
        }
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken emptyToken{};
    bool emptyRegistered = false;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    // 시험 패키지(id 순 — 참조되는 동안 쥔다)와 그 대표 에셋이다.
    RootRef<Package> packages[PackageCount];
    ObjectHandle skeleton;
    ObjectHandle ragdollPhysics;
    ObjectHandle handPhysics;
    ObjectHandle cookedPhysics;
    ObjectHandle slotMaterial;
    ObjectHandle overridePhysics;
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    StringView root = "cooked";
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystemTypes[LoadSubsystemCount];
    // 물리 상태 생성이 읽는 CVar의 설정 문맥이다(World는 소멸자 본문에서 먼저 없앤다).
    UniquePtr<SettingsFixture> settings;
    UniquePtr<World> world;
    bool ready = false;
};

} // namespace

// 메시 로드 통지가 메시 physics asset을 읽는다: 대기 동안 물리 상태가 없고, Pump 뒤
// GetPhysicsAsset은 메시 사본의 physics asset이며 body 둘·constraint 하나를 만든다.
TEST(SkeletalPhysicsLoad_MeshPhysicsAsset) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, actor, mesh));
    PhysicsView view = rig.View(mesh);
    CHECK(view.meshPending && view.mesh == nullptr && view.physics == nullptr);
    CHECK(view.bodies == 0 && PhysicsLoadReceived::created == 0);

    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    REQUIRE(view.mesh != nullptr);
    CHECK(!view.meshPending && !view.physicsPending);
    REQUIRE(view.physics != nullptr);
    CHECK(view.physics == view.meshPhysics);
    CHECK(view.physics->bodies.Size() == RagdollBodies);
    CHECK(view.bodies == RagdollBodies && view.liveBodies == RagdollBodies);
    CHECK(view.constraints == RagdollConstraints);
    CHECK(PhysicsLoadReceived::created == 1);
    rig.Frames(1);
    CHECK(rig.Playing(actor));
}

// 같은 메시를 넣은 두 컴포넌트는 메시 사본을 나누고, 그래서 메시 사본의 physics asset 사본도
// 나눈다(메시마다 하나 — 9.3절). physics asset이 없는 메시는 물리 상태가 없다.
TEST(SkeletalPhysicsLoad_SharedCopyAndBareMesh) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle firstActor;
    ObjectHandle first;
    ObjectHandle secondActor;
    ObjectHandle second;
    ObjectHandle bareActor;
    ObjectHandle bare;
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, firstActor, first));
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, secondActor, second));
    REQUIRE(rig.Spawn(MeshBare, 0, bareActor, bare));
    REQUIRE(rig.Settle());
    const PhysicsView one = rig.View(first);
    const PhysicsView two = rig.View(second);
    CHECK(one.mesh != nullptr && one.mesh == two.mesh);
    CHECK(one.physics != nullptr && one.physics == two.physics);
    CHECK(one.bodies == RagdollBodies && two.bodies == RagdollBodies);

    const PhysicsView none = rig.View(bare);
    CHECK(none.mesh != nullptr && none.meshPhysics == nullptr && none.physics == nullptr);
    CHECK(none.bodies == 0 && none.constraints == 0);
    rig.Frames(1);
    CHECK(rig.Playing(bareActor));
}

// 스켈레톤 없는 빈 메시(MeshAnimationAssets 6.7.2절)는 본 없는 사본으로 로드된다: 경고가 없고, 물리
// body가 없으며(per-poly를 켰어도), Actor는 시작한다.
TEST(SkeletalPhysicsLoad_EmptyMesh) {
    PhysicsLoadLogCapture logs;
    REQUIRE(logs.started);
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshEmpty, 0, actor, mesh));
    REQUIRE(rig.Settle());
    const PhysicsView view = rig.View(mesh);
    REQUIRE(view.mesh != nullptr);
    CHECK(!view.meshPending && view.mesh->bones.RawBoneCount() == 0);
    CHECK(!view.mesh->HasRenderData() && view.mesh->skeleton.IsNull());
    CHECK(view.mesh->bounds.sphereRadius == 0.0);
    CHECK(view.meshPhysics == nullptr && view.bodies == 0);
    CHECK(view.mesh->perPolyCollisionEnabled &&
          view.mesh->perPolyDeferral == TriangleMeshDeferral::None);
    rig.Frames(2);
    CHECK(rig.Playing(actor));
    logs.Pump();
    CHECK(logs.warnings.meshLoad == 0);
}

// override를 등록 전에 둔다: 메시와 override를 함께 기다리는 동안 Actor는 시작하지 않는다. override
// 읽기만 쥐어 메시가 먼저 오게 하면, override를 기다리는 동안 물리 상태가 없고(메시 값으로 대신하지
// 않는다) Actor도 시작하지 않는다. override가 오면 그 사본(hand body 하나)으로 한 번 만든다.
// override를 null로 되돌리면 메시 physics asset이다.
TEST(SkeletalPhysicsLoad_OverrideBeforeRegister) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    rig.io.hold = true;
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsHand, actor, mesh));
    PhysicsView view = rig.View(mesh);
    CHECK(view.meshPending && view.physicsPending && view.physics == nullptr);
    CHECK(rig.Loader()->IsPending(mesh, ComponentPhysicsAssetSlot));
    rig.Frames(1);
    CHECK(!rig.Playing(actor));

    REQUIRE(rig.SettleExcept(rig.paths[PhysicsHandFile].View()));
    view = rig.View(mesh);
    CHECK(view.mesh != nullptr && view.meshPhysics != nullptr && !view.meshPending);
    CHECK(view.physicsPending && view.physics == nullptr);
    CHECK(view.bodies == 0 && PhysicsLoadReceived::created == 0);
    rig.Frames(1);
    CHECK(!rig.Playing(actor));

    rig.io.hold = false;
    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    REQUIRE(view.physics != nullptr);
    CHECK(view.physics != view.meshPhysics && view.meshPhysics != nullptr);
    CHECK(view.physics->bodies.Size() == HandBodies);
    CHECK(view.bodies == HandBodies && view.liveBodies == HandBodies && view.constraints == 0);
    CHECK(PhysicsLoadReceived::created == 1);
    const AssetLease* lease = rig.Loader()->FindLease(mesh, ComponentPhysicsAssetSlot);
    REQUIRE(lease != nullptr);
    CHECK(lease->Asset() == FixedId(PhysicsHand));
    rig.Frames(1);
    CHECK(rig.Playing(actor));

    REQUIRE(rig.SetOverride(mesh, 0));
    view = rig.View(mesh);
    CHECK(!view.physicsPending && view.physics == view.meshPhysics);
    CHECK(view.bodies == RagdollBodies && view.constraints == RagdollConstraints);
    CHECK(rig.Loader()->FindLease(mesh, ComponentPhysicsAssetSlot) == nullptr);
}

// 메시가 먼저 오고 override가 아직이면 물리 상태가 없다(메시 값으로 대신하지 않는다). 통지가 오면
// 물리 상태를 다시 만든다. 같은 override를 넣은 두 컴포넌트는 사본을 나눈다.
TEST(SkeletalPhysicsLoad_OverrideAfterMesh) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    ObjectHandle otherActor;
    ObjectHandle other;
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, actor, mesh));
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, otherActor, other));
    REQUIRE(rig.Settle());
    REQUIRE(rig.View(mesh).bodies == RagdollBodies);
    const int createdBefore = PhysicsLoadReceived::created;

    REQUIRE(rig.SetOverride(mesh, PhysicsHand));
    REQUIRE(rig.SetOverride(other, PhysicsHand));
    PhysicsView view = rig.View(mesh);
    CHECK(view.physicsPending && view.physics == nullptr && view.meshPhysics != nullptr);
    CHECK(view.bodies == 0);

    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    const PhysicsView second = rig.View(other);
    REQUIRE(view.physics != nullptr);
    CHECK(view.physics->bodies.Size() == HandBodies && view.bodies == HandBodies);
    CHECK(second.physics == view.physics && second.bodies == HandBodies);
    CHECK(PhysicsLoadReceived::created == createdBefore + 2);
}

#if ROCKS_WITH_EDITOR_DATA
// 로드 중에 참조를 편집하면 옛 요청을 바로 놓는다. 미룬 효과 전에 끝난 옛 로드가 새 참조에 들어와
// 거부 Error를 내지 않는다(Docs/Design/EngineRuntime 38.15절).
TEST(SkeletalPhysicsLoad_EditDropsTheOldRequest) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsRagdoll, actor, mesh));
    PhysicsView view = rig.View(mesh);
    REQUIRE(view.meshPending && view.physicsPending);
    component_edit_test_support::ComponentEditTarget target;
    target.world = rig.world.Get();
    target.types = &rig.types;
    target.allocator = &rig.allocator;
    target.component = mesh;
    target.type = GeneratedType<SkeletalMeshComponent>::Id();
    REQUIRE(target.EditAsset("skinnedAsset", FixedId(MeshBare)) &&
            target.EditAsset("physicsAssetOverride", FixedId(PhysicsHand)));
    CHECK(!rig.Loader()->IsPending(mesh, ComponentMeshAssetSlot));
    CHECK(!rig.Loader()->IsPending(mesh, ComponentPhysicsAssetSlot));
    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    CHECK(view.mesh == nullptr && view.physics == nullptr);

    rig.world->FlushDeferredEditEffects();
    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    REQUIRE(view.mesh != nullptr && view.physics != nullptr);
    CHECK(view.meshPhysics == nullptr && view.bodies == HandBodies);
}
#endif

// override 로드 실패(PhysicsAsset이 아닌 메시 id): 요청은 받아 대기하고, 실패
// 통지(TypeMismatch)에서 Warning 하나 뒤 물리 상태가 없으며(메시 값으로 대신하지 않는다) Actor
// 시작은 막지 않는다.
TEST(SkeletalPhysicsLoad_OverrideFailure) {
    PhysicsLoadLogCapture logs;
    REQUIRE(logs.started);
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, MeshBare, actor, mesh));
    CHECK(rig.View(mesh).physicsPending);
    REQUIRE(rig.Settle());
    logs.Pump();
    const PhysicsView view = rig.View(mesh);
    CHECK(rig.Loader()->Stats().failed == 1);
    CHECK(logs.warnings.count == 1u && logs.warnings.typeMismatch == 1u);
    CHECK(rig.Loader()->FindLease(mesh, ComponentPhysicsAssetSlot) == nullptr);
    CHECK(!view.physicsPending && view.meshPhysics != nullptr);
    CHECK(view.physics == nullptr && view.bodies == 0);
    rig.Frames(1);
    CHECK(rig.Playing(actor));
}

// 9.9.3절 PH9e4: 쿠킹 hull이 있는 physics asset은 convex 원소에 쿠킹 형상을 붙이고(개발 구성은
// 원천 점도 함께 — 형식 불일치 대체), 래그돌 body를 그 hull로 만든다. 같은 override 사본을 나눈
// 컴포넌트 둘은 장면 공유 형상 하나를 쓴다.
TEST(SkeletalPhysicsLoad_CookedHull) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle firstActor;
    ObjectHandle first;
    ObjectHandle secondActor;
    ObjectHandle second;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsCookedHull, firstActor, first));
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsCookedHull, secondActor, second));
    REQUIRE(rig.Settle());
    const PhysicsView one = rig.View(first);
    const PhysicsView two = rig.View(second);
    REQUIRE(one.physics != nullptr && one.physics == two.physics);
    REQUIRE(one.physics->bodies.Size() == HandBodies);
    const PhysicsAssetBodyShared& body = one.physics->bodies[0];
    CHECK(body.deferredConvexes == 0);
    REQUIRE(body.elements.Size() == 1u);
    CHECK(body.elements[0].cooked);
#if ROCKS_BUILD_RELEASE
    CHECK(!body.elements[0].convex);
#else
    CHECK(body.elements[0].convex);
#endif
    CHECK(one.liveBodies == HandBodies && two.liveBodies == HandBodies);
    CHECK(rig.world->GetPhysicsScene()->Stats().sharedShapes == 1u);
}

// 9.9.3절 PH9e4: 형식이 다른 쿠킹 hull은 개발 구성에서 원천 점으로 대체해 body를 만들고(원인
// Warning — 7.1.30절 PH6e3a, 불일치 필드 libraryPatch), Release에서는 거부해(같은 원인 Warning)
// 물리 상태가 없다.
TEST(SkeletalPhysicsLoad_StaleCookedHull) {
    PhysicsLoadLogCapture logs;
    REQUIRE(logs.started);
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsStaleHull, actor, mesh));
    REQUIRE(rig.Settle());
    logs.Pump();
    const PhysicsView view = rig.View(mesh);
    REQUIRE(view.physics != nullptr && view.physics->bodies.Size() == HandBodies);
    const PhysicsAssetBodyShared& body = view.physics->bodies[0];
    REQUIRE(body.elements.Size() == 1u);
    CHECK(body.elements[0].cooked);
    CHECK(logs.warnings.staleFormat == 1u);
#if ROCKS_BUILD_RELEASE
    CHECK(!body.elements[0].convex);
    CHECK(view.liveBodies == 0);
#else
    CHECK(body.elements[0].convex);
    CHECK(view.liveBodies == HandBodies);
#endif
}

// 9.9.3절 PH9e4: 쿠킹 ref 수가 convex 수와 다른 physics asset은 검증 위반(CookedCollision —
// CorruptData)으로 쓰지 않는다: Warning 하나, 사본·물리 상태 없음(메시 값으로 대신하지 않는다).
TEST(SkeletalPhysicsLoad_CookedCountMismatch) {
    PhysicsLoadLogCapture logs;
    REQUIRE(logs.started);
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsCookedCount, actor, mesh));
    REQUIRE(rig.Settle());
    logs.Pump();
    const PhysicsView view = rig.View(mesh);
    CHECK(logs.warnings.cookedCollision == 1u);
    CHECK(!view.physicsPending && view.meshPhysics != nullptr);
    CHECK(view.physics == nullptr && view.bodies == 0);
    // 9.9.3절 PH9e4c: 실패한 읽기는 넣지 않아 다음 요청이 다시 읽는다(Warning도 다시). 남은
    // 객체 공유 값은 메시의 PhysicsRagdoll 사본 하나다.
    CHECK(rig.Loader()->Stats().objectSharedValues == 1u);
    ObjectHandle otherActor;
    ObjectHandle other;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsCookedCount, otherActor, other));
    REQUIRE(rig.Settle());
    logs.Pump();
    CHECK(logs.warnings.cookedCollision == 2u);
    CHECK(rig.View(other).physics == nullptr);
}

// 9.9.3절 PH9e4: 쿠킹하지 못한 convex(빈 ref — 처리기 hull 거부)는 쿠킹 형상이 없다. 개발 구성은
// 원천 점으로 hull을 만들고, Release는 미뤄(deferredConvexes) 생성 때 건너뜀 Warning 하나다.
TEST(SkeletalPhysicsLoad_EmptyCookedRef) {
    PhysicsLoadLogCapture logs;
    REQUIRE(logs.started);
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, PhysicsCookedEmpty, actor, mesh));
    REQUIRE(rig.Settle());
    logs.Pump();
    const PhysicsView view = rig.View(mesh);
    REQUIRE(view.physics != nullptr && view.physics->bodies.Size() == HandBodies);
    const PhysicsAssetBodyShared& body = view.physics->bodies[0];
    CHECK(logs.warnings.cookedCollision == 0u);
#if ROCKS_BUILD_RELEASE
    CHECK(body.elements.IsEmpty() && body.deferredConvexes == 1u);
    CHECK(logs.warnings.skippedConvexes == 1u);
#else
    REQUIRE(body.elements.Size() == 1u);
    CHECK(body.elements[0].convex && !body.elements[0].cooked);
    CHECK(body.deferredConvexes == 0u && logs.warnings.skippedConvexes == 0u);
    CHECK(view.liveBodies == HandBodies);
#endif
}

// 9.9.3절 PH9e4c: 같은 physics asset을 hard 참조하는 두 메시는 사본 하나를 나누고, 그 physics
// asset을 override로 쓴 컴포넌트도 같은 사본이다. 컴포넌트를 모두 없애고 Settle하면 객체 공유 값이
// 남지 않는다.
TEST(SkeletalPhysicsLoad_SharedAcrossMeshes) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actors[3];
    ObjectHandle components[3];
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, actors[0], components[0]));
    REQUIRE(rig.Spawn(MeshTwin, 0, actors[1], components[1]));
    REQUIRE(rig.Spawn(MeshBare, PhysicsRagdoll, actors[2], components[2]));
    REQUIRE(rig.Settle());
    const PhysicsView one = rig.View(components[0]);
    const PhysicsView twin = rig.View(components[1]);
    const PhysicsView overridden = rig.View(components[2]);
    REQUIRE(one.mesh != nullptr && twin.mesh != nullptr && one.mesh != twin.mesh);
    REQUIRE(one.physics != nullptr);
    CHECK(twin.physics == one.physics && twin.meshPhysics == one.physics);
    CHECK(overridden.physics == one.physics && overridden.meshPhysics == nullptr);
    CHECK(one.bodies == RagdollBodies && twin.bodies == RagdollBodies);
    CHECK(overridden.bodies == RagdollBodies);
    CHECK(rig.Loader()->Stats().objectSharedValues == 1u);

    for (const ObjectHandle actor : actors) {
        REQUIRE(rig.world->DestroyActor(actor));
    }

    rig.Frames(1);
    REQUIRE(rig.Settle());
    CHECK(rig.Loader()->Stats().objectSharedValues == 0u);
    CHECK(rig.Loader()->Stats().sharedValues == 0u);
}

// 9.9.3절 PH9e4c: override로 먼저 읽은 사본을 나중에 받은 메시도 쓴다(순서 무관).
TEST(SkeletalPhysicsLoad_OverrideFirstThenMesh) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle overrideActor;
    ObjectHandle overridden;
    REQUIRE(rig.Spawn(MeshBare, PhysicsRagdoll, overrideActor, overridden));
    REQUIRE(rig.Settle());
    const PhysicsView first = rig.View(overridden);
    REQUIRE(first.physics != nullptr && first.meshPhysics == nullptr);
    CHECK(rig.Loader()->Stats().objectSharedValues == 1u);

    ObjectHandle meshActor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, meshActor, mesh));
    REQUIRE(rig.Settle());
    const PhysicsView second = rig.View(mesh);
    CHECK(second.physics == first.physics && second.meshPhysics == first.physics);
    CHECK(second.bodies == RagdollBodies);
    CHECK(rig.Loader()->Stats().objectSharedValues == 1u);
}

// 엔진 런타임 33.5절 ERD82: 객체 공유 값은 약하게 쥔다. null 객체·빈 값은 InvalidArgument, 같은
// 키의 살아 있는 값은 AlreadyExists, 가진 쪽이 놓으면 찾기가 빈 포인터이고 같은 키에 다시 넣는다.
TEST(SkeletalPhysicsLoad_ObjectSharedRules) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle component;
    REQUIRE(rig.Spawn(MeshBare, 0, actor, component));
    ComponentAssetLoader& loader = *rig.Loader();
    auto made = SharedPtr<PhysicsAssetShared>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(made);
    SharedPtr<PhysicsAssetShared> value = Move(made.Value());
    CHECK(loader.AddObjectShared(ObjectHandle{}, value).Error() == ErrorCode::InvalidArgument);
    CHECK(loader.AddObjectShared(actor, SharedPtr<PhysicsAssetShared>{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(loader.AddObjectShared(actor, value));
    CHECK(loader.AddObjectShared(actor, value).Error() == ErrorCode::AlreadyExists);
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(actor).Get() == value.Get());
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(component).Get() == nullptr);
    CHECK(loader.FindObjectShared<OtherObjectShared>(actor).Get() == nullptr);
    auto other = SharedPtr<OtherObjectShared>::TryMake(rig.allocator);
    REQUIRE(other);
    CHECK(loader.AddObjectShared(actor, other.Value()));
    CHECK(loader.FindObjectShared<OtherObjectShared>(actor).Get() == other.Value().Get());
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(actor).Get() == value.Get());
    CHECK(loader.Stats().objectSharedValues == 2u);
    other.Value().Reset();
    CHECK(loader.Stats().objectSharedValues == 1u);

    // 바꾸면 다음에 찾는 쪽은 새 값을 받고, 앞의 값을 가진 쪽은 그대로 쥔다.
    auto replacement = SharedPtr<PhysicsAssetShared>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(replacement);
    REQUIRE(loader.ReplaceObjectShared(actor, replacement.Value()));
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(actor).Get() == replacement.Value().Get());
    CHECK(value.Get() != nullptr && loader.Stats().objectSharedValues == 1u);
    REQUIRE(loader.ReplaceObjectShared(actor, value));
    replacement.Value().Reset();
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(actor).Get() == value.Get());

    value.Reset();
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(actor).Get() == nullptr);
    CHECK(loader.Stats().objectSharedValues == 0u);
    auto again = SharedPtr<PhysicsAssetShared>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(again);
    CHECK(loader.AddObjectShared(actor, again.Value()));
    CHECK(loader.FindObjectShared<PhysicsAssetShared>(actor).Get() == again.Value().Get());
}

// 9.9.3절 PH9e4c: 쿠킹 hull physics asset을 두 메시가 쓰면 사본 하나라 장면 공유 형상도 하나다.
TEST(SkeletalPhysicsLoad_CookedSharedAcrossMeshes) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle firstActor;
    ObjectHandle first;
    ObjectHandle secondActor;
    ObjectHandle second;
    REQUIRE(rig.Spawn(MeshCookedA, 0, firstActor, first));
    REQUIRE(rig.Spawn(MeshCookedB, 0, secondActor, second));
    REQUIRE(rig.Settle());
    const PhysicsView one = rig.View(first);
    const PhysicsView two = rig.View(second);
    REQUIRE(one.mesh != nullptr && two.mesh != nullptr && one.mesh != two.mesh);
    REQUIRE(one.physics != nullptr && one.physics == two.physics);
    CHECK(one.liveBodies == HandBodies && two.liveBodies == HandBodies);
    CHECK(rig.world->GetPhysicsScene()->Stats().sharedShapes == 1u);
}

// 메시 슬롯 0 머티리얼의 물리 재질을 per-poly가 아닌 메시도 읽는다(9.9.12절 PH9e13a): body 재질이
// 없는 뼈 body(root·arm)가 그 재질(표면 SlotSurface)이다.
TEST(SkeletalPhysicsLoad_SlotMaterial) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshSlotMaterial, 0, actor, mesh));
    REQUIRE(rig.Settle());
    const PhysicsView view = rig.View(mesh);
    REQUIRE(view.mesh != nullptr && view.liveBodies == RagdollBodies);
    REQUIRE(!view.mesh->slotBodyMaterials.IsEmpty());
    CHECK(view.mesh->slotBodyMaterials[0].surfaceType == SlotSurface);
    uint8 surface = 0;
    CHECK(rig.TraceSurface(0.0, surface) && surface == SlotSurface);
    CHECK(rig.TraceSurface(LoadBoneSpacing, surface) && surface == SlotSurface);
}

// 래그돌도 override 머티리얼 물리 재질을 기다린다(9.9.12절 — 정적 메시와 같다): 머티리얼 읽기만
// 쥐어 메시가 먼저 오게 하면 body가 없고 Actor도 시작하지 않는다. 머티리얼이 오면 body를 한 번
// 만들고 뼈 body가 그 물리 재질이다.
TEST(SkeletalPhysicsLoad_OverrideMaterialSettles) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    rig.io.hold = true;
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshWithPhysics, 0, actor, mesh, MaterialSlot));
    REQUIRE(rig.SettleExcept(rig.paths[MaterialSlotFile].View()));
    PhysicsView view = rig.View(mesh);
    CHECK(view.mesh != nullptr && !view.meshPending);
    CHECK(view.bodies == 0 && PhysicsLoadReceived::created == 0);
    rig.Frames(1);
    CHECK(!rig.Playing(actor));

    rig.io.hold = false;
    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    CHECK(view.liveBodies == RagdollBodies && PhysicsLoadReceived::created == 1);
    uint8 surface = 0;
    CHECK(rig.TraceSurface(LoadBoneSpacing, surface) && surface == SlotSurface);
    rig.Frames(1);
    CHECK(rig.Playing(actor));
}

// physics asset body override를 기다린다(9.9.12절 PH9e13b): override 물리 재질 읽기만 쥐면 메시와
// physics asset이 와도 body가 없고 Actor가 시작하지 않는다. 오면 body를 한 번 만들고 arm만 그
// 재질(표면 SlotSurface)이다.
TEST(SkeletalPhysicsLoad_BodyOverrideSettles) {
    SkinnedLoadRig rig;
    REQUIRE(rig.Start());
    rig.io.hold = true;
    ObjectHandle actor;
    ObjectHandle mesh;
    REQUIRE(rig.Spawn(MeshBodyOverride, 0, actor, mesh));
    REQUIRE(rig.SettleExcept(rig.paths[PhysicalSlotFile].View()));
    PhysicsView view = rig.View(mesh);
    CHECK(view.mesh != nullptr && view.physics != nullptr);
    CHECK(view.bodies == 0 && PhysicsLoadReceived::created == 0);
    rig.Frames(1);
    CHECK(!rig.Playing(actor));

    rig.io.hold = false;
    REQUIRE(rig.Settle());
    view = rig.View(mesh);
    CHECK(view.liveBodies == RagdollBodies && PhysicsLoadReceived::created == 1);
    uint8 surface = 0;
    CHECK(rig.TraceSurface(LoadBoneSpacing, surface) && surface == SlotSurface);
    CHECK(rig.TraceSurface(0.0, surface) && surface != SlotSurface);
    rig.Frames(1);
    CHECK(rig.Playing(actor));
}

} // namespace rocks::test::skeletal_mesh_physics_load_tests_file
