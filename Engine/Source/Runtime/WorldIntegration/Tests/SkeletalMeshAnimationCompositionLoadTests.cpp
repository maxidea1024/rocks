#include "AnimationCompositionComponentTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationCompositionSegment.generated.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Tests/LoaderTestSupport.h>
#include <Base/NumericLimits.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <CurveAssets/FloatCurveAsset.generated.h>
#include <CurveAssets/FloatCurveAsset.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <TestSupport/NFailAllocator.h>

#include <Base/InitializerList.h>

// 로드를 기다리는 컴포지션 재생의 시험이다(Docs/Design/AnimationComposition 6.2, 6.9절). 쿠킹
// 패키지를 손으로 돌리는 IO와 worker 위의 AssetManager로 읽는다. 순서는 모두 시험이 정한다.
namespace rocks::test {
namespace skeletal_mesh_animation_composition_load_tests_file {

using namespace composition_component_fixture;
using asset_test::FixedId;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::ErrorOf;
using skinned_mesh_component_tests_file::SettingsFixture;

// 패키지 id다. 참조되는 쪽을 먼저, id 오름차순으로 쓴다.
constexpr uint64 HeroSkeleton = 71;
constexpr uint64 OtherSkeleton = 72;
constexpr uint64 HeroClip = 73;
constexpr uint64 OtherClip = 74;
constexpr uint64 BlendCurve = 75;
constexpr uint64 HeroMesh = 76;
constexpr uint64 TwinMesh = 77;
constexpr uint64 BrokenMesh = 78;
constexpr uint64 MovingClip = 79;
// Attack과 Combo는 DefaultGroup, Wave는 Face 그룹이다. Foreign은 스켈레톤이 다르다. Broken은 읽기가
// 실패한다. Dash(DefaultGroup)와 Slide(Face)는 root motion이 있다.
constexpr uint64 Attack = 80;
constexpr uint64 Combo = 81;
constexpr uint64 Wave = 82;
constexpr uint64 Foreign = 83;
constexpr uint64 Broken = 84;
constexpr uint64 Dash = 85;
constexpr uint64 Slide = 86;
// 항목을 채우는 컴포지션이다.
constexpr uint64 FirstFiller = 100;
constexpr uint64 FillerCount = 33;
// 매니페스트에 없는 id다.
constexpr uint64 Unknown = 200;
constexpr uint64 PackageSpan = FirstFiller + FillerCount - HeroSkeleton;

constexpr float CompositionLength = 2.0f;
constexpr float BlendTime = 0.25f;
constexpr float ComboRateScale = 2.0f;
constexpr double FrameSeconds = 1.0 / 64.0;

struct LoadRig {
    LoadRig() noexcept
        : failing(allocator), types(allocator), modules(types, allocator), names(allocator),
          manifest(allocator), files(allocator), paths(allocator), io(allocator), worker(allocator),
          recorder(allocator) {
        ready = RegisterWorldIntegrationTypes(modules).IsOk() && names.Initialize().IsOk();
        if (ready) {
            auto token = RegisterNativeClass<EmptyActor>(types);
            ready = token.IsOk();
            if (token) {
                emptyToken = token.Value();
                emptyRegistered = true;
            }
        }

        constexpr uint64 SourceContextHigh = 0x41434c4f41445352ull;
        RegistryOptions options;
        options.names = &names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{SourceContextHigh, 1}, options);
        if (made) {
            source = Move(made.Value());
        }

        ready = ready && source;
        if (ready) {
            auto settingsMade = UniquePtr<SettingsFixture>::TryMake(allocator, allocator, types);
            ready = settingsMade.IsOk() && settingsMade.Value()->ready;
            if (settingsMade) {
                settings = Move(settingsMade.Value());
            }
        }

        ready = ready && WriteAssets() && StartManager() && StartWorld();
    }

    ~LoadRig() noexcept {
        if (world) {
            CHECK(world->Shutdown());
            world.Reset();
        }

        if (manager) {
            CHECK(manager->Shutdown());
        }

        manager.Reset();
        settings.Reset();
        for (RootRef<Package>& package : packages) {
            package.Reset();
        }

        source.Reset();
        if (emptyRegistered) {
            CHECK(types.Unregister(emptyToken).IsOk());
        }

        CHECK(modules.Unregister());
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    // --- 패키지 ---

    template <class T>
    ObjectHandle NewAsset(uint64 id) noexcept {
        auto package = NewPackage(*source, source->OwnerAccess(), FixedId(id), PackageKind::Cooked);
        if (!package) {
            return {};
        }

        RootRef<Package>& slot = packages[id - HeroSkeleton];
        slot = Move(package.Value());
        return asset_test::Make<T>(*source, GeneratedType<T>::Id(), slot.Handle(), "");
    }

    bool WritePackage(uint64 id, MemoryBulkSource* bulk = nullptr) noexcept {
        PackageWriteOptions options = asset_test::CookedOptions();
        options.bulkSource = bulk;
        Array<uint8> file =
            asset_test::Write(allocator, *source, packages[id - HeroSkeleton].Handle(), options);
        if (file.IsEmpty()) {
            return false;
        }

        auto added = manifest.entries.TryEmplaceBack(allocator);
        if (!added || !asset_test::FillLoaderEntry(allocator, *added.Value(), file, id)) {
            return false;
        }

        StringBuilder<128> path(allocator);
        String copy(allocator);
        if (!asset_test::LoaderPackagePath(path, root, id, added.Value()->packageHash) ||
            !copy.TryAssign(path.View()) || !paths.TryPushBack(Move(copy)) ||
            !files.TryPushBack(Move(file))) {
            return false;
        }

        if (id == Broken) {
            brokenFile = files.Size() - 1;
        } else if (id == BrokenMesh) {
            brokenMeshFile = files.Size() - 1;
        }

        return true;
    }

    // 본은 root 하나다.
    bool FillBones(BoneHierarchy& hierarchy) noexcept {
        BoneInfo bone(allocator);
        bone.name = N("root");
        bone.parentIndex = -1;
        return hierarchy.bones.TryPushBack(Move(bone)) &&
               hierarchy.referencePose.TryPushBack(Transform::Identity());
    }

    bool AddSkeleton(uint64 id, ObjectHandle& out) noexcept {
        out = NewAsset<Skeleton>(id);
        auto* skeleton = asset_test::Pointer<Skeleton>(*source, out);
        if (skeleton == nullptr || !FillBones(skeleton->bones) ||
            !skeleton->retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
            return false;
        }

        AnimationSlotGroup face(allocator);
        face.name = N("Face");
        return face.slots.TryPushBack(N("Mouth")) && skeleton->slotGroups.TryPushBack(Move(face)) &&
               WritePackage(id);
    }

    // 길이 2초, 30 fps이고 트랙이 없는 클립이다.
    bool AddClip(uint64 id, ObjectHandle skeleton, ObjectHandle& out) noexcept {
        constexpr int32 FramesPerSecond = 30;
        constexpr uint32 FrameCount = 60;
        out = NewAsset<AnimationClip>(id);
        auto* clip = asset_test::Pointer<AnimationClip>(*source, out);
        auto rate = FrameRate::TryCreate(FramesPerSecond, 1);
        if (clip == nullptr || !rate ||
            !source->SetReference(source->OwnerAccess(), out, clip->skeleton, skeleton)) {
            return false;
        }

        clip->source.frameRate = rate.Value();
        clip->source.frameCount = FrameCount;
        clip->rootMotion.enable = id == MovingClip;
        ClipPlayback playback(allocator);
        playback.sampleRate = rate.Value();
        playback.sampleCount = FrameCount + 1;
        MemoryBulkSource bulk(allocator);
        return StoreClipPlayback(playback, bulk, clip->playback) && WritePackage(id, &bulk);
    }

    bool AddCurve() noexcept {
        const ObjectHandle handle = NewAsset<FloatCurveAsset>(BlendCurve);
        auto* curve = asset_test::Pointer<FloatCurveAsset>(*source, handle);
        return curve != nullptr && curve->curve.TryAddKey(0.0f, 0.0f) &&
               curve->curve.TryAddKey(1.0f, 1.0f) && WritePackage(BlendCurve);
    }

    bool AddMesh(uint64 id, ObjectHandle skeleton) noexcept {
        const ObjectHandle handle = NewAsset<SkeletalMesh>(id);
        auto* mesh = asset_test::Pointer<SkeletalMesh>(*source, handle);
        if (id == HeroMesh) {
            heroMeshSource = handle;
            heroSkeletonSource = skeleton;
        }

        return mesh != nullptr && FillBones(mesh->bones) &&
               source->SetReference(source->OwnerAccess(), handle, mesh->skeleton, skeleton) &&
               WritePackage(id);
    }

    // 로더를 거치지 않고 만든 HeroMesh의 새 사본이다. 실패하면 null이다.
    SharedPtr<const SkinnedMeshShared> NewHeroMeshCopy() noexcept {
        const auto* mesh = asset_test::Pointer<SkeletalMesh>(*source, heroMeshSource);
        const auto* skeleton = asset_test::Pointer<Skeleton>(*source, heroSkeletonSource);
        auto made = SharedPtr<SkinnedMeshShared>::TryMake(allocator, allocator);
        if (mesh == nullptr || skeleton == nullptr || !made ||
            !ReadSkinnedMeshShared(*mesh, *skeleton, nullptr, source.Get(), *made.Value())) {
            return {};
        }

        // source의 스켈레톤 객체 id는 쿠킹한 에셋의 id가 아니다.
        made.Value()->skeleton = FixedId(HeroSkeleton);
        return SharedPtr<const SkinnedMeshShared>(Move(made.Value()));
    }

    // 섹션 Default [0, 1) → End [1, 2], 블렌드는 앞뒤 모두 0.25초 Linear다.
    bool AddComposition(uint64 id, ObjectHandle skeleton, ObjectHandle clip) noexcept {
        const ObjectHandle handle = NewAsset<AnimationComposition>(id);
        auto* composition = asset_test::Pointer<AnimationComposition>(*source, handle);
        const ObjectAccessContext access = source->OwnerAccess();
        if (composition == nullptr || !InitializeAnimationComposition(*composition, names) ||
            !source->SetReference(access, handle, composition->skeleton, skeleton) ||
            !AddAnimationCompositionClip(*source, access, handle, clip)) {
            return false;
        }

        AnimationCompositionSegment segment;
        segment.clipEndTime = CompositionLength;
        AnimationCompositionSection end;
        end.name = N("End");
        end.startTime = 1.0f;
        composition->sections[0].nextSection = end.name;
        composition->blendIn.time = BlendTime;
        composition->blendIn.easing = BlendEasing::Linear;
        composition->blendOut.time = BlendTime;
        composition->blendOut.easing = BlendEasing::Linear;
        if (id == Combo) {
            composition->rateScale = ComboRateScale;
        }

        if (id == Wave || id == Slide) {
            composition->slotTracks[0].slot = N("Mouth");
        }

        return composition->slotTracks[0].segments.TryPushBack(segment) &&
               composition->sections.TryPushBack(end) && WritePackage(id);
    }

    bool WriteAssets() noexcept {
        ObjectHandle heroSkeleton;
        ObjectHandle otherSkeleton;
        ObjectHandle heroClip;
        ObjectHandle otherClip;
        ObjectHandle movingClip;
        if (!AddSkeleton(HeroSkeleton, heroSkeleton) ||
            !AddSkeleton(OtherSkeleton, otherSkeleton) ||
            !AddClip(HeroClip, heroSkeleton, heroClip) ||
            !AddClip(OtherClip, otherSkeleton, otherClip) || !AddCurve() ||
            !AddMesh(HeroMesh, heroSkeleton) || !AddMesh(TwinMesh, heroSkeleton) ||
            !AddMesh(BrokenMesh, heroSkeleton) || !AddClip(MovingClip, heroSkeleton, movingClip) ||
            !AddComposition(Attack, heroSkeleton, heroClip) ||
            !AddComposition(Combo, heroSkeleton, heroClip) ||
            !AddComposition(Wave, heroSkeleton, heroClip) ||
            !AddComposition(Foreign, otherSkeleton, otherClip) ||
            !AddComposition(Broken, heroSkeleton, heroClip) ||
            !AddComposition(Dash, heroSkeleton, movingClip) ||
            !AddComposition(Slide, heroSkeleton, movingClip)) {
            return false;
        }

        for (uint64 index = 0; index < FillerCount; ++index) {
            if (!AddComposition(FirstFiller + index, heroSkeleton, heroClip)) {
                return false;
            }
        }

        asset_test::FillManifestHeader(manifest);
        if (!ValidateCookedManifest(manifest, allocator)) {
            return false;
        }

        for (usize index = 0; index < files.Size(); ++index) {
            if (!io.Add(paths[index].View(), files[index].View())) {
                return false;
            }
        }

        io.FindFile(paths[brokenFile].View())->completeError = ErrorCode::CorruptData;
        io.FindFile(paths[brokenMeshFile].View())->completeError = ErrorCode::CorruptData;
        return true;
    }

    // --- 실행 ---

    bool StartManager() noexcept {
        constexpr uint64 ManagerContextHigh = 0x41434c4d47520000ull;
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

    bool StartWorld() noexcept {
        subsystemTypes[0] = ComponentAssetLoader::Type();
        WorldDesc desc;
        desc.name = "CompositionLoads";
        desc.context = {0x41434c4f4144ull, 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Game;
        desc.subsystems = Span<const WorldSubsystemType>(subsystemTypes, 1);
        auto created = UniquePtr<World>::TryMake(allocator, failing, types, desc);
        if (!created) {
            return false;
        }

        world = Move(created.Value());
        return world->Initialize().IsOk() && Loader()->BindManager(*manager).IsOk() &&
               world->BeginPlay().IsOk();
    }

    ComponentAssetLoader* Loader() const noexcept {
        return world->GetSubsystem<ComponentAssetLoader>();
    }

    // 로더 단위가 없어질 때까지 IO와 worker를 내보내며 Pump를 되풀이한다.
    bool Settle() noexcept {
        constexpr uint32 SettleRounds = 1000;
        for (uint32 round = 0; round < SettleRounds; ++round) {
            io.Complete();
            worker.RunAll();
            AssetManagerSnapshot snapshot(allocator);
            if (!manager->Pump() || !manager->Describe(snapshot)) {
                return false;
            }

            if (snapshot.loader.units.IsEmpty() && io.held.IsEmpty() && worker.pending.IsEmpty() &&
                io.active == 0) {
                return true;
            }
        }

        return false;
    }

    // mesh(0이면 없음)를 쓰는 컴포넌트를 만들고 target에 적는다.
    bool Spawn(uint64 mesh, ObjectHandle& component, Recorder& target) noexcept {
        auto actor = world->SpawnActor<EmptyActor>(SpawnParams{});
        if (!actor) {
            return false;
        }

        auto added = world->AddComponent<SkeletalMeshComponent>(actor.Value());
        if (!added) {
            return false;
        }

        component = added.Value();
        return With(component,
                    [&](SkeletalMeshComponent& c) noexcept { return target.Attach(c); }) &&
               (mesh == 0 || SetMesh(component, mesh));
    }

    // 메시까지 로드한 컴포넌트를 hero에 만든다.
    bool SpawnHero() noexcept {
        return Spawn(HeroMesh, hero, recorder) && Settle() &&
               With(hero, [](SkeletalMeshComponent& c) noexcept {
                   return c.LoadedSkinnedMesh() != nullptr;
               });
    }

    template <typename Body>
    bool With(ObjectHandle component, Body&& body) noexcept {
        bool passed = false;
        const auto entered = world->With<SkeletalMeshComponent>(
            component, [&](SkeletalMeshComponent& c) noexcept { passed = body(c); });
        return entered.IsOk() && passed;
    }

    template <class T>
    SoftObjectRef<T> Soft(uint64 id) noexcept {
        SoftObjectRef<T> value(allocator);
        if (id != 0) {
            CHECK(value.TryAssign(FixedId(id), {}));
        }

        return value;
    }

    bool SetMesh(ObjectHandle component, uint64 mesh) noexcept {
        const auto reference = Soft<SkinnedAsset>(mesh);
        return With(component, [&](SkeletalMeshComponent& c) noexcept {
            return c.SetSkinnedAsset(reference).IsOk();
        });
    }

    // 실패하면 null이고 lastError가 이유다.
    Handle PlayOn(ObjectHandle component, uint64 id,
                  const AnimationCompositionPlayOptions& options = {}) noexcept {
        const auto reference = Soft<AnimationComposition>(id);
        Handle handle;
        lastError = ErrorCode::OutOfMemory;
        (void)With(component, [&](SkeletalMeshComponent& c) noexcept {
            auto played = c.PlayAnimationComposition(reference, options);
            lastError = ErrorOf(played);
            handle = played ? played.Value() : Handle{};
            return true;
        });
        return handle;
    }

    Handle Play(uint64 id, const AnimationCompositionPlayOptions& options = {}) noexcept {
        return PlayOn(hero, id, options);
    }

    bool Preload(uint64 id) noexcept {
        const auto reference = Soft<AnimationComposition>(id);
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.PreloadAnimationComposition(reference).IsOk();
        });
    }

    Optional<AnimationCompositionStatus> Status(Handle handle) noexcept {
        Optional<AnimationCompositionStatus> status;
        (void)With(hero, [&](SkeletalMeshComponent& c) noexcept {
            status = c.FindAnimationComposition(handle);
            return true;
        });
        return status;
    }

    bool IsLoading(Handle handle) noexcept {
        const auto status = Status(handle);
        return status && status->loading;
    }

    SystemAllocator allocator;
    // World가 쓴다. 실패를 켜지 않으면 그대로 통과한다.
    test::NFailAllocator failing;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken emptyToken{};
    bool emptyRegistered = false;
    NamePool names;
    UniquePtr<ObjectRegistry> source;
    UniquePtr<SettingsFixture> settings;
    RootRef<Package> packages[PackageSpan];
    CookedManifest manifest;
    Array<Array<uint8>> files;
    Array<String> paths;
    usize brokenFile = 0;
    usize brokenMeshFile = 0;
    // source registry 안의 HeroMesh와 그 스켈레톤이다.
    ObjectHandle heroMeshSource{};
    ObjectHandle heroSkeletonSource{};
    asset_test::TestPackageIo io;
    asset_test::TestLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    WorldSubsystemType subsystemTypes[1];
    // world보다 먼저 선언해 더 오래 산다.
    Recorder recorder;
    UniquePtr<World> world;
    ObjectHandle hero{};
    ErrorCode lastError = ErrorCode::None;
    bool ready = false;
    static constexpr StringView root = "cooked";
};

// 로드를 기다렸다가 시작한다. 로드한 뒤에는 이 컴포넌트도 다른 컴포넌트도 부른 자리에서 시작한다.
TEST(SkeletalMeshCompositionLoad_WaitsThenStarts) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    AnimationCompositionPlayOptions options;
    options.playRate = 2.0f;
    const Handle first = rig.Play(Attack, options);
    REQUIRE(!first.IsNull());
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsLoading(first));
    CHECK(rig.Status(first)->asset == FixedId(Attack) && rig.Status(first)->playRate == 2.0f);
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationCompositionLink> links(rig.allocator);
        return ErrorOf(c.JumpToAnimationCompositionSection(first, rig.N("End"))) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.SetNextAnimationCompositionSection(first, rig.N("End"), {})) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.SetAnimationCompositionPosition(first, 1.0f, false)) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.CopyAnimationCompositionLinkOverrides(first, links)) ==
                   ErrorCode::NotReady &&
               ErrorOf(c.SetAnimationCompositionPlayRate(first, NAN)) ==
                   ErrorCode::InvalidArgument &&
               c.ActiveAnimationComposition(rig.N("DefaultGroup")).IsNull() &&
               c.SetAnimationCompositionPlayRate(first, 0.5f) &&
               c.SetAnimationCompositionPaused(first, true);
    }));
    CHECK(rig.IsLoading(first) && rig.Status(first)->paused);

    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(first, Kind::Started)}));
    REQUIRE(rig.Status(first));
    CHECK(!rig.IsLoading(first) && rig.Status(first)->paused &&
          rig.Status(first)->playRate == 0.5f && rig.Status(first)->section == rig.N("Default"));

    const Handle second = rig.Play(Attack);
    CHECK(!second.IsNull() && !rig.IsLoading(second));
    Recorder other(rig.allocator);
    ObjectHandle twin;
    REQUIRE(rig.Spawn(HeroMesh, twin, other) && rig.Settle());
    const Handle resident = rig.PlayOn(twin, Attack);
    CHECK(!resident.IsNull() && other.Are({Change(resident, Kind::Started)}));
    REQUIRE(rig.With(twin, [&](SkeletalMeshComponent& c) noexcept {
        // 다른 컴포넌트의 핸들은 모르는 핸들이다.
        return ErrorOf(c.StopAnimationComposition(second)) == ErrorCode::StaleHandle &&
               !c.FindAnimationComposition(second) && c.StopAllAnimationCompositions();
    }));
    // other가 먼저 사라지므로 컴포넌트를 지금 없앤다.
    REQUIRE(rig.world->DestroyComponent(twin) && rig.world->Tick(FrameSeconds));
}

// Preload한 컴포지션은 부른 자리에서 시작한다.
TEST(SkeletalMeshCompositionLoad_Preload) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Settle());
    CHECK(rig.recorder.seen.IsEmpty());
    const Handle handle = rig.Play(Attack);
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
}

// 기다리는 동안 정지하면 시작하지 않는다. 그룹 정지는 그룹을 알게 됐을 때 판단한다.
TEST(SkeletalMeshCompositionLoad_StopWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle stopped = rig.Play(Attack);
    REQUIRE(!stopped.IsNull() && rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(stopped).IsOk();
    }));
    CHECK(rig.recorder.Are({NotStarted(stopped, Reason::Stopped)}) && !rig.Status(stopped));
    rig.recorder.Clear();

    const Handle body = rig.Play(Attack);
    const Handle face = rig.Play(Wave);
    REQUIRE(!body.IsNull() && !face.IsNull());
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationCompositionsInGroup(rig.N("DefaultGroup")).IsOk();
    }));
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsLoading(body));
    // 정지한 뒤에 부른 재생은 걸리지 않는다.
    const Handle later = rig.Play(Combo);
    REQUIRE(!later.IsNull() && rig.Settle());
    CHECK(rig.recorder.seen.Size() == 3 && rig.recorder.Has(Change(face, Kind::Started)) &&
          rig.recorder.Has(Change(later, Kind::Started)));
    CHECK(rig.recorder.Has(NotStarted(body, Reason::Stopped)) && !rig.Status(body));

    rig.recorder.Clear();
    REQUIRE(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions().IsOk();
    }));
    CHECK(rig.recorder.Count(Kind::BlendingOut) == 2);
}

// 같은 그룹의 나중 재생이 기다리던 재생을 대신한다.
TEST(SkeletalMeshCompositionLoad_ReplaceWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle first = rig.Play(Attack);
    const Handle second = rig.Play(Attack);
    REQUIRE(!first.IsNull() && !second.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(first, Reason::Replaced), Change(second, Kind::Started)}));

    // 나중 재생이 먼저 시작했으면 이미 끝났어도 센다.
    rig.recorder.Clear();
    const Handle waiting = rig.Play(Combo);
    const Handle started = rig.Play(Attack);
    REQUIRE(rig.IsLoading(waiting) && !rig.IsLoading(started));
    AnimationCompositionBlendOverride instant;
    instant.time = 0.0f;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        TickContext context;
        const bool stopped = c.StopAllAnimationCompositions().IsOk();
        context.deltaSeconds = 1.0;
        context.frameIndex = 1;
        c.OnTick(context);
        return stopped;
    }));
    // StopAll은 기다리는 재생도 취소한다.
    CHECK(rig.recorder.Has(NotStarted(waiting, Reason::Stopped)));

    rig.recorder.Clear();
    const Handle again = rig.Play(Combo);
    const Handle quick = rig.Play(Attack);
    REQUIRE(rig.IsLoading(again) && !quick.IsNull());
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        TickContext context;
        const bool stopped = c.StopAnimationComposition(quick, instant).IsOk();
        context.deltaSeconds = 1.0;
        context.frameIndex = 2;
        c.OnTick(context);
        return stopped;
    }));
    CHECK(!rig.Status(quick) && rig.IsLoading(again));
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Has(NotStarted(again, Reason::Replaced)));

    // stopOthersInGroup을 끈 재생은 대신하지 않는다.
    rig.recorder.Clear();
    AnimationCompositionPlayOptions together;
    together.stopOthersInGroup = false;
    const Handle left = rig.Play(FirstFiller, together);
    const Handle right = rig.Play(FirstFiller, together);
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(left, Kind::Started), Change(right, Kind::Started)}));

    // 늦게 시작한 재생은 먼저 요청한 재생만 끊는다.
    rig.recorder.Clear();
    const Handle late = rig.Play(FirstFiller + 1);
    const Handle newer = rig.Play(FirstFiller, together);
    REQUIRE(rig.IsLoading(late) && !newer.IsNull() && rig.Settle());
    CHECK(rig.recorder.Has(Change(late, Kind::Started)));
    CHECK(rig.recorder.Has(Change(left, Kind::BlendingOut, true)));
    CHECK(rig.recorder.Has(Change(right, Kind::BlendingOut, true)));
    CHECK(!rig.recorder.Has(Change(newer, Kind::BlendingOut, true)));
}

// root motion이 있는 재생은 그룹이 달라도 하나만 활성이고 나중에 요청한 것이 이긴다.
TEST(SkeletalMeshCompositionLoad_RootMotionReplacement) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle first = rig.Play(Dash);
    const Handle second = rig.Play(Slide);
    REQUIRE(!first.IsNull() && !second.IsNull() && rig.Settle());
    // 어느 쪽을 먼저 로드하든 나중에 요청한 쪽만 남는다.
    CHECK(rig.Status(second) && rig.Status(second)->phase == AnimationCompositionBlendPhase::In);
    const auto left = rig.Status(first);
    CHECK(!left || left->phase == AnimationCompositionBlendPhase::Stopped);
}

// root motion이 있는 나중 재생이 먼저 시작했으면 기다리던 쪽은 시작하지 않는다.
TEST(SkeletalMeshCompositionLoad_RootMotionLateStart) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Slide) && rig.Settle());
    const Handle waiting = rig.Play(Dash);
    const Handle started = rig.Play(Slide);
    REQUIRE(rig.IsLoading(waiting) && !rig.IsLoading(started) && rig.Settle());
    CHECK(
        rig.recorder.Are({Change(started, Kind::Started), NotStarted(waiting, Reason::Replaced)}));
}

// 로드하고 보니 시작할 수 없으면 이유와 함께 알린다.
TEST(SkeletalMeshCompositionLoad_Failures) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle broken = rig.Play(Broken);
    REQUIRE(!broken.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(broken, Reason::LoadFailed)}) && !rig.Status(broken));

    rig.recorder.Clear();
    const Handle foreign = rig.Play(Foreign);
    REQUIRE(!foreign.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(foreign, Reason::SkeletonMismatch)}));
    // 이제는 바로 알 수 있다.
    CHECK(rig.Play(Foreign).IsNull() && rig.lastError == ErrorCode::TypeMismatch);

    rig.recorder.Clear();
    AnimationCompositionPlayOptions options;
    options.startSection = rig.N("Missing");
    const Handle unknown = rig.Play(Attack, options);
    REQUIRE(!unknown.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(unknown, Reason::InvalidOptions)}));

    // 컴포지션이 아닌 에셋이다.
    rig.recorder.Clear();
    const Handle wrong = rig.Play(BlendCurve);
    REQUIRE(!wrong.IsNull() && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(wrong, Reason::LoadFailed)}));
}

// LoadFailed 처리기가 다시 재생하면 새로 로드한다.
TEST(SkeletalMeshCompositionLoad_RetryInsideHandler) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const auto reference = rig.Soft<AnimationComposition>(Attack);
    SkeletalMeshComponent* target = nullptr;
    Handle retried;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.reason == Reason::LoadFailed) {
                    auto played = target->PlayAnimationComposition(reference);
                    retried = played ? played.Value() : Handle{};
                }
            })
            .IsOk();
    }));
    const Handle broken = rig.Play(Broken);
    REQUIRE(!broken.IsNull() && rig.Settle() && rig.Settle());
    CHECK(
        rig.recorder.Are({NotStarted(broken, Reason::LoadFailed), Change(retried, Kind::Started)}));
}

// 메시를 기다리는 재생은 메시가 오면 요청한 순서로 시작한다.
TEST(SkeletalMeshCompositionLoad_WaitsForMesh) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Preload(Wave) &&
            rig.Settle());
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh));
    const Handle face = rig.Play(Wave);
    const Handle body = rig.Play(Attack);
    REQUIRE(rig.IsLoading(face) && rig.IsLoading(body) && rig.Settle());
    CHECK(rig.recorder.Are({Change(face, Kind::Started), Change(body, Kind::Started)}));

    // 진행 중인 재생은 끝나고 기다리던 재생은 취소된다.
    rig.recorder.Clear();
    const Handle waiting = rig.Play(Combo);
    REQUIRE(rig.IsLoading(waiting) && rig.SetMesh(rig.hero, BrokenMesh));
    CHECK(rig.recorder.Count(Kind::Ended) == 2 &&
          rig.recorder.Has(NotStarted(waiting, Reason::ComponentReset)));
    CHECK(rig.recorder.IsBefore(AllEnded(), NotStarted(waiting, Reason::ComponentReset)));

    // 메시를 로드하지 못하면 끝없이 기다리지 않는다.
    rig.recorder.Clear();
    const Handle lost = rig.Play(Attack);
    REQUIRE(rig.IsLoading(lost) && rig.Settle());
    CHECK(rig.recorder.Are({NotStarted(lost, Reason::LoadFailed)}));
    CHECK(rig.Play(Attack).IsNull() && rig.lastError == ErrorCode::NotReady);
}

// 메시를 바꿀 때 Ended 처리기가 다시 재생하면 새 메시를 기다렸다가 시작한다.
TEST(SkeletalMeshCompositionLoad_ReplayDuringMeshChange) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Settle());
    const auto reference = rig.Soft<AnimationComposition>(Attack);
    SkeletalMeshComponent* target = nullptr;
    Handle again;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.kind == Kind::Ended && again.IsNull()) {
                    auto played = target->PlayAnimationComposition(reference);
                    again = played ? played.Value() : Handle{};
                }
            })
            .IsOk();
    }));
    const Handle first = rig.Play(Attack);
    REQUIRE(!first.IsNull());
    rig.recorder.Clear();
    REQUIRE(rig.SetMesh(rig.hero, TwinMesh));
    CHECK(rig.recorder.Are({Change(first, Kind::Ended, true), AllEnded()}));
    REQUIRE(!again.IsNull() && rig.IsLoading(again));
    rig.recorder.Clear();
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Are({Change(again, Kind::Started)}));
}

// 같은 메시의 새 사본이 오면 진행 중인 재생만 끝나고 기다리던 재생은 이어서 기다린다.
TEST(SkeletalMeshCompositionLoad_MeshReload) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Wave) && rig.Settle());
    const Handle playing = rig.Play(Wave);
    const Handle waiting = rig.Play(Attack);
    REQUIRE(!playing.IsNull() && rig.IsLoading(waiting));
    rig.recorder.Clear();
    const SharedPtr<const SkinnedMeshShared> mesh = rig.NewHeroMeshCopy();
    REQUIRE(mesh);
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(FixedId(HeroMesh), mesh).IsOk();
    }));
    CHECK(rig.recorder.Are({Change(playing, Kind::Ended, true), AllEnded()}));
    REQUIRE(rig.IsLoading(waiting) && rig.Settle());
    CHECK(rig.recorder.Has(Change(waiting, Kind::Started)));
}

// 기다리는 재생의 배율도 에셋의 배율을 알면 곱까지 검사한다.
TEST(SkeletalMeshCompositionLoad_WaitingPlayRate) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Combo) && rig.Settle() &&
            rig.SetMesh(rig.hero, TwinMesh));
    const Handle waiting = rig.Play(Combo);
    REQUIRE(rig.IsLoading(waiting));
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        return ErrorOf(c.SetAnimationCompositionPlayRate(waiting, NumericLimits<float>::Max())) ==
               ErrorCode::InvalidArgument;
    }));
    CHECK(rig.Status(waiting)->playRate == 1.0f);
}

// 기다리는 동안 애니메이션을 끄면 시작하고 멈춰 있다가 다시 켜면 이어진다.
TEST(SkeletalMeshCompositionLoad_DisabledWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Handle handle = rig.Play(Attack);
    auto step = [&](bool enable, uint64 frame) noexcept {
        return rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            c.SetEnableAnimation(enable);
            TickContext context;
            context.deltaSeconds = 0.5;
            context.frameIndex = frame;
            c.OnTick(context);
            return true;
        });
    };
    REQUIRE(rig.IsLoading(handle) && step(false, 1) && rig.Settle());
    CHECK(rig.recorder.Are({Change(handle, Kind::Started)}));
    REQUIRE(step(false, 2) && rig.Status(handle));
    CHECK(rig.Status(handle)->position == 0.0f);
    REQUIRE(step(true, 3) && rig.Status(handle));
    CHECK(rig.Status(handle)->position == 0.5f);
}

// 이어 받을 상태의 섹션 연결은 부른 자리에서 복사한다.
TEST(SkeletalMeshCompositionLoad_ResumeWhileWaiting) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    const Name section = rig.N("Default");
    Handle handle;
    {
        AnimationCompositionLink links[] = {{section, section}};
        AnimationCompositionPlayOptions options;
        options.startPosition = 0.5f;
        options.resume = AnimationCompositionResume{};
        options.resume->paused = true;
        options.resume->phase = AnimationCompositionBlendPhase::In;
        options.resume->blend.time = BlendTime;
        options.resume->blend.easing = BlendEasing::Linear;
        options.resume->blendElapsed = BlendTime;
        options.resume->linkOverrides = links;
        handle = rig.Play(Attack, options);
        links[0] = {};
    }

    REQUIRE(rig.IsLoading(handle) && rig.Status(handle)->paused && rig.Settle());
    REQUIRE(rig.Status(handle) && !rig.IsLoading(handle));
    CHECK(rig.Status(handle)->paused && rig.Status(handle)->position == 0.5f &&
          rig.Status(handle)->weight == 1.0f);
    CHECK(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationCompositionLink> copied(rig.allocator);
        return c.CopyAnimationCompositionLinkOverrides(handle, copied) && copied.Size() == 1 &&
               copied[0].section == section && copied[0].nextSection == section;
    }));
}

// 정지한 재생은 그 통지를 내는 동안 로드가 끝나도 시작하지 않는다.
TEST(SkeletalMeshCompositionLoad_StoppedNeverStarts) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    auto made = SharedPtr<AnimationCompositionShared>::TryMake(rig.allocator, rig.allocator);
    REQUIRE(made);
    made.Value()->skeleton = FixedId(HeroSkeleton);
    made.Value()->slotGroup = rig.N("DefaultGroup");
    made.Value()->length = CompositionLength;
    AnimationCompositionSection only;
    only.name = rig.N("Default");
    REQUIRE(made.Value()->sections.TryPushBack(only));
    const SharedPtr<const AnimationCompositionShared> shared = made.Value();
    SkeletalMeshComponent* target = nullptr;
    bool applied = false;
    REQUIRE(rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.animationCompositionChanged
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const AnimationCompositionChange& change) noexcept {
                if (change.composition == FixedId(Attack)) {
                    applied =
                        target->ApplyLoadedAnimationComposition(FixedId(Combo), shared).IsOk();
                }
            })
            .IsOk();
    }));
    const Handle first = rig.Play(Attack);
    const Handle second = rig.Play(Combo);
    REQUIRE(rig.IsLoading(first) && rig.IsLoading(second));
    REQUIRE(rig.With(rig.hero, [](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions().IsOk();
    }));
    CHECK(applied);
    CHECK(rig.recorder.Are(
        {NotStarted(first, Reason::Stopped), NotStarted(second, Reason::Stopped)}));
}

// 재생의 할당 실패: 진행 중인 재생과 항목은 그대로이고 통지도 없다. 로드해 둔 에셋과 로드해야 하는
// 에셋을 모두 본다.
TEST(SkeletalMeshCompositionLoad_PlayAllocationFailures) {
    for (const bool resident : {true, false}) {
        LoadRig rig;
        REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) &&
                (!resident || rig.Preload(Combo)) && rig.Settle());
        const Handle first = rig.Play(Attack);
        REQUIRE(!first.IsNull());
        rig.recorder.Clear();
        uint32 failures = 0;
        Handle second;
        for (uint64 attempt = 1; second.IsNull(); ++attempt) {
            rig.failing.FailOnAttempt(attempt);
            second = rig.Play(Combo);
            rig.failing.DisableFailure();
            if (!second.IsNull()) {
                break;
            }

            REQUIRE(rig.lastError == ErrorCode::OutOfMemory);
            CHECK(rig.recorder.seen.IsEmpty() && rig.Status(first) &&
                  rig.Status(first)->phase == AnimationCompositionBlendPhase::In);
            ++failures;
        }

        CHECK(failures >= 1);
        REQUIRE(rig.Settle());
        CHECK(rig.recorder.Has(Change(second, Kind::Started)) &&
              rig.recorder.Has(Change(first, Kind::BlendingOut, true)));
    }
}

// 컴포넌트가 사라지면 기다리던 재생을 취소하고 쥔 에셋을 모두 놓는다.
TEST(SkeletalMeshCompositionLoad_Unregister) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Wave) && rig.Settle());
    const Handle waiting = rig.Play(Attack);
    REQUIRE(rig.IsLoading(waiting) && rig.world->DestroyComponent(rig.hero));
    REQUIRE(rig.world->Tick(FrameSeconds));
    CHECK(rig.recorder.Are({NotStarted(waiting, Reason::ComponentReset)}));
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.seen.Size() == 1);
    CHECK(rig.Loader()->Stats().held == 0 && rig.Loader()->Stats().pending == 0);
}

// 커브 덮어쓰기는 로드돼 있어야 하고, 부른 순간에 사본을 만든다.
TEST(SkeletalMeshCompositionLoad_CustomBlendCurve) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero() && rig.Preload(Attack) && rig.Settle());
    AnimationCompositionPlayOptions options;
    options.blendIn = AnimationCompositionBlendOverride{};
    options.blendIn->easing = BlendEasing::Custom;
    options.blendIn->customCurve = FixedId(BlendCurve);
    CHECK(rig.Play(Attack, options).IsNull() && rig.lastError == ErrorCode::NotReady);

    AssetRequest request;
    request.id = FixedId(BlendCurve);
    request.expectedType = GeneratedType<FloatCurveAsset>::Id();
    auto ticket = rig.manager->RequestAsset(request);
    REQUIRE(ticket && rig.Settle());
    const Handle handle = rig.Play(Attack, options);
    REQUIRE(!handle.IsNull());
    CHECK(rig.Status(handle)->blendEasing == BlendEasing::Custom);

    // 커브가 아닌 에셋이다.
    options.blendIn->customCurve = FixedId(HeroMesh);
    CHECK(rig.Play(Attack, options).IsNull() && rig.lastError == ErrorCode::TypeMismatch);
}

// 항목이 모두 로드를 기다리면 더 받지 않는다. 하나라도 시작하면 다시 받는다.
TEST(SkeletalMeshCompositionLoad_Capacity) {
    LoadRig rig;
    REQUIRE(rig.ready && rig.SpawnHero());
    AnimationCompositionPlayOptions together;
    together.stopOthersInGroup = false;
    for (uint64 index = 0; index + 1 < FillerCount; ++index) {
        REQUIRE(!rig.Play(FirstFiller + index, together).IsNull());
    }

    const uint64 last = FirstFiller + FillerCount - 1;
    CHECK(rig.Play(last, together).IsNull() && rig.lastError == ErrorCode::CapacityExceeded);
    CHECK(rig.recorder.seen.IsEmpty());
    REQUIRE(rig.Settle());
    CHECK(rig.recorder.Count(Kind::Started) == FillerCount - 1);
    // 없는 에셋을 재생해도 가장 오래된 항목을 놓지 않는다.
    CHECK(rig.Play(Unknown, together).IsNull() && rig.lastError == ErrorCode::NotFound);
    const Handle oldest = rig.Play(FirstFiller, together);
    CHECK(!oldest.IsNull() && !rig.IsLoading(oldest));

    const Handle handle = rig.Play(last, together);
    REQUIRE(!handle.IsNull() && rig.Settle());
    CHECK(rig.recorder.Has(Change(handle, Kind::Started)));
    // 이제 두 번째 항목이 밀려났다.
    const Handle evicted = rig.Play(FirstFiller + 1, together);
    CHECK(!evicted.IsNull() && rig.IsLoading(evicted));
}

} // namespace skeletal_mesh_animation_composition_load_tests_file
} // namespace rocks::test
