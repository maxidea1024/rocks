#pragma once

#include "AnimationCompositionComponentTestSupport.h"
#include "SkinnedMeshTestSupport.h"

#include <Animation/AnimationGraphBase.generated.h>
#include <Animation/Blend/AnimationBlend.generated.h>
#include <Animation/Blend/AnimationBlend.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationCompositionSegment.generated.h>
#include <AnimationGraph/AnimationGraph.generated.h>
#include <AnimationGraph/AnimationGraph.h>
#include <AnimationGraph/AnimationProgramFormat.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationClipNodeProperties.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationInputPoseProperties.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayerProperties.h>
#include <AnimationGraph/Tests/AnimationGraphTestScene.h>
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

// 로드를 기다리는 재생 시험이 함께 쓰는 World와 에셋이다(Docs/Design/AnimationComposition 6.2, 6.9,
// 6.10절). 쿠킹 패키지를 손으로 돌리는 IO와 worker 위의 AssetManager로 읽는다. 순서는 모두 시험이
// 정한다.
namespace rocks::test::composition_load_fixture {

// 단일 컴포넌트 장면(AnimationCompositionComponentRig.h)과 이름이 겹치는 상수가 있어 쓰는 것만
// 가져온다.
using asset_test::FixedId;
using composition_component_fixture::AllEnded;
using composition_component_fixture::Change;
using composition_component_fixture::Entered;
using composition_component_fixture::Fired;
using composition_component_fixture::Handle;
using composition_component_fixture::Kind;
using composition_component_fixture::NotStarted;
using composition_component_fixture::Reason;
using composition_component_fixture::Recorder;
using composition_component_fixture::Seen;
using skinned_mesh_component_tests_file::EmptyActor;
using skinned_mesh_component_tests_file::ErrorOf;
using skinned_mesh_component_tests_file::SettingsFixture;

// 패키지 id다. 참조되는 쪽을 먼저, id 오름차순으로 쓴다.
inline constexpr uint64 HeroSkeleton = 71;
inline constexpr uint64 OtherSkeleton = 72;
inline constexpr uint64 HeroClip = 73;
inline constexpr uint64 OtherClip = 74;
inline constexpr uint64 BlendCurve = 75;
inline constexpr uint64 HeroMesh = 76;
inline constexpr uint64 TwinMesh = 77;
inline constexpr uint64 BrokenMesh = 78;
inline constexpr uint64 MovingClip = 79;
// Attack과 Combo는 DefaultGroup, Wave는 Face 그룹이다. Foreign은 스켈레톤이 다르다. Broken은 읽기가
// 실패한다. Dash(DefaultGroup)와 Slide(Face)는 root motion이 있다.
inline constexpr uint64 Attack = 80;
inline constexpr uint64 Combo = 81;
inline constexpr uint64 Wave = 82;
inline constexpr uint64 Foreign = 83;
inline constexpr uint64 Broken = 84;
inline constexpr uint64 Dash = 85;
inline constexpr uint64 Slide = 86;
// 애니메이션 블렌드와 그것이 쓰는 클립이다. 두 클립은 동기 마커의 순서가 다르다. Locomotion은
// HeroClip(입력 0)과 MovingClip(입력 1), Unmatched는 MarkedClip과 ReversedClip을 쓰고, EmptyBlend는
// 표본이 없어 읽을 수 없다.
inline constexpr uint64 MarkedClip = 87;
inline constexpr uint64 ReversedClip = 88;
inline constexpr uint64 Locomotion = 89;
inline constexpr uint64 Unmatched = 90;
inline constexpr uint64 EmptyBlend = 91;
// 애니메이션 그래프다. HeroGraph는 HeroClip, ForeignGraph는 스켈레톤이 다른 OtherClip을 재생한다.
// EmptyGraph는 컴파일하지 않아 읽을 수 없다.
inline constexpr uint64 HeroGraph = 92;
inline constexpr uint64 ForeignGraph = 93;
inline constexpr uint64 EmptyGraph = 94;
// PoseGraph도 HeroClip을 재생한다. LayeredGraph에는 기본 그래프가 HeroGraph인 레이어 Upper와
// Lower가 있다.
inline constexpr uint64 PoseGraph = 95;
inline constexpr uint64 LayeredGraph = 96;
// PostGraph는 받은 pose를 그대로 내는 후처리 그래프고, PostMesh는 그것을 쓰는 HeroMesh다.
inline constexpr uint64 PostGraph = 97;
inline constexpr uint64 PostMesh = 98;
// 받은 pose와 레이어 Upper(기본 그래프는 HeroGraph)를 반씩 섞는 후처리 그래프다.
inline constexpr uint64 LayeredPost = 99;
// 항목을 채우는 컴포지션이다.
inline constexpr uint64 FirstFiller = 100;
inline constexpr uint64 FillerCount = 33;
// 매니페스트에 없는 id다.
inline constexpr uint64 Unknown = 200;
inline constexpr uint64 PackageSpan = FirstFiller + FillerCount - HeroSkeleton;

inline constexpr float CompositionLength = 2.0f;
inline constexpr float BlendTime = 0.25f;
inline constexpr float ComboRateScale = 2.0f;
inline constexpr double FrameSeconds = 1.0 / 64.0;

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

    // 길이 2초, 30 fps이고 트랙이 없는 클립이다. markers의 동기 마커를 0.5초마다 둔다.
    bool AddClip(uint64 id, ObjectHandle skeleton, ObjectHandle& out,
                 Span<const StringView> markers = {}) noexcept {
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
        for (const StringView name : markers) {
            constexpr float MarkerSeconds = 0.5f;
            ClipSyncMarker marker;
            marker.name = N(name);
            marker.time = MarkerSeconds * static_cast<float>(clip->syncMarkers.Size());
            if (!clip->syncMarkers.TryPushBack(marker)) {
                return false;
            }
        }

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

    // 축 하나(0에서 1)에 clips를 차례로 놓는다. 비어 있으면 표본이 없다.
    bool AddBlend(uint64 id, ObjectHandle skeleton, Span<const ObjectHandle> clips) noexcept {
        const ObjectHandle handle = NewAsset<AnimationBlend>(id);
        auto* blend = asset_test::Pointer<AnimationBlend>(*source, handle);
        const ObjectAccessContext access = source->OwnerAccess();
        if (blend == nullptr || !InitializeAnimationBlend(*blend, 1) ||
            !source->SetReference(access, handle, blend->skeleton, skeleton)) {
            return false;
        }

        blend->axes[0].max = 1.0f;
        for (const ObjectHandle clip : clips) {
            auto index = AddAnimationBlendClip(*source, access, handle, clip);
            if (!index) {
                return false;
            }

            AnimationBlendSample sample;
            sample.clip = index.Value();
            sample.position = Vec2(static_cast<float>(blend->samples.Size()), 0.0f);
            if (!blend->samples.TryPushBack(sample)) {
                return false;
            }
        }

        return WritePackage(id);
    }

    bool WriteBlends(ObjectHandle skeleton, ObjectHandle heroClip,
                     ObjectHandle movingClip) noexcept {
        constexpr StringView Markers[] = {"A", "B", "C"};
        constexpr StringView OtherMarkers[] = {"A", "C", "B"};
        ObjectHandle marked;
        ObjectHandle reversed;
        if (!AddClip(MarkedClip, skeleton, marked, Markers) ||
            !AddClip(ReversedClip, skeleton, reversed, OtherMarkers)) {
            return false;
        }

        const ObjectHandle plain[] = {heroClip, movingClip};
        const ObjectHandle unmatched[] = {marked, reversed};
        return AddBlend(Locomotion, skeleton, plain) && AddBlend(Unmatched, skeleton, unmatched) &&
               AddBlend(EmptyBlend, skeleton, {});
    }

    // 출력 <- 클립 하나인 그래프다. clip이 비어 있으면 프로그램도 없다.
    bool AddGraph(uint64 id, ObjectHandle skeleton, ObjectHandle clip, uint64 clipId) noexcept {
        const ObjectHandle handle = NewAsset<AnimationGraph>(id);
        if (id == HeroGraph) {
            heroGraphSource = handle;
        }

        auto* graph = asset_test::Pointer<AnimationGraph>(*source, handle);
        const ObjectAccessContext access = source->OwnerAccess();
        if (graph == nullptr || !source->SetReference(access, handle, graph->skeleton, skeleton)) {
            return false;
        }

        if (clip.IsNull()) {
            return WritePackage(id);
        }

        animation_graph_test::TableBuilder t(allocator);
        const AnimationReference reference{AnimationReferenceKind::Clip, FixedId(clipId).value};
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationClipNodeKey, {}, {t.Constant(1.0f), t.Constant(0.0f)});
        t.Properties<AnimationClipNodeProperties>(
            [&](nodegraph::NodePropertyWriter& writer) noexcept {
                return writer.WriteGuid("clip", reference.asset).IsOk();
            });
        return t.tables.references.TryPushBack(reference) &&
               WriteAnimationProgram(t.tables, names, graph->program) &&
               asset_test::WithBorrow<AnimationGraph>(
                   *source, handle,
                   [&](AnimationGraph& target) noexcept {
                       return source->AddReference(access, handle, target.clips, clip).IsOk();
                   }) &&
               WritePackage(id);
    }

    // 출력 <- 섞기 <- 레이어 둘인 그래프다.
    bool AddLayeredGraph(ObjectHandle skeleton) noexcept {
        const ObjectHandle handle = NewAsset<AnimationGraph>(LayeredGraph);
        auto* graph = asset_test::Pointer<AnimationGraph>(*source, handle);
        const ObjectAccessContext access = source->OwnerAccess();
        if (graph == nullptr || !source->SetReference(access, handle, graph->skeleton, skeleton)) {
            return false;
        }

        animation_graph_test::TableBuilder t(allocator);
        const AnimationReference reference{AnimationReferenceKind::Graph, FixedId(HeroGraph).value};
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Constant(0.5f)});
        for (const StringView name : {StringView("Upper"), StringView("Lower")}) {
            (void)t.Pose(AnimationLayerNodeKey, {});
            t.Properties<AnimationLayerProperties>(
                [&](nodegraph::NodePropertyWriter& writer) noexcept {
                    return writer.WriteText("name", name) &&
                           writer.WriteGuid("graph", reference.asset);
                });
        }

        return t.tables.references.TryPushBack(reference) &&
               WriteAnimationProgram(t.tables, names, graph->program) &&
               asset_test::WithBorrow<AnimationGraph>(
                   *source, handle,
                   [&](AnimationGraph& target) noexcept {
                       return source->AddReference(access, handle, target.graphs, heroGraphSource)
                           .IsOk();
                   }) &&
               WritePackage(LayeredGraph);
    }

    // 출력 <- 입력 pose인 그래프와 그것을 쓰는 메시다. 파라미터 Strength(기본값 1)는 읽지 않는다.
    bool AddPostProcess(ObjectHandle skeleton) noexcept {
        const ObjectHandle graphHandle = NewAsset<AnimationGraph>(PostGraph);
        auto* graph = asset_test::Pointer<AnimationGraph>(*source, graphHandle);
        const ObjectAccessContext access = source->OwnerAccess();
        if (graph == nullptr ||
            !source->SetReference(access, graphHandle, graph->skeleton, skeleton)) {
            return false;
        }

        animation_graph_test::TableBuilder t(allocator);
        AnimationProgramParameter strength;
        strength.name = N("Strength");
        strength.type = AnimationValueType::Float;
        strength.defaultValue.x = 1.0f;
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationInputPoseNodeKey, {});
        t.Properties<AnimationInputPoseProperties>(
            [](nodegraph::NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", "Pose").IsOk();
            });
        if (!t.tables.parameters.TryPushBack(strength) ||
            !WriteAnimationProgram(t.tables, names, graph->program) || !WritePackage(PostGraph)) {
            return false;
        }

        const ObjectHandle meshHandle = NewAsset<SkeletalMesh>(PostMesh);
        auto* mesh = asset_test::Pointer<SkeletalMesh>(*source, meshHandle);
        return mesh != nullptr && FillBones(mesh->bones) &&
               source->SetReference(access, meshHandle, mesh->skeleton, skeleton) &&
               source->SetReference(access, meshHandle, mesh->postProcessGraph, graphHandle) &&
               WritePackage(PostMesh);
    }

    // 출력 <- 섞기 <- 입력 pose와 레이어인 그래프다.
    bool AddLayeredPost(ObjectHandle skeleton) noexcept {
        const ObjectHandle handle = NewAsset<AnimationGraph>(LayeredPost);
        auto* graph = asset_test::Pointer<AnimationGraph>(*source, handle);
        const ObjectAccessContext access = source->OwnerAccess();
        if (graph == nullptr || !source->SetReference(access, handle, graph->skeleton, skeleton)) {
            return false;
        }

        animation_graph_test::TableBuilder t(allocator);
        const AnimationReference reference{AnimationReferenceKind::Graph, FixedId(HeroGraph).value};
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationTwoWayBlendNodeKey, {2, 3}, {t.Constant(0.5f)});
        (void)t.Pose(AnimationInputPoseNodeKey, {});
        t.Properties<AnimationInputPoseProperties>(
            [](nodegraph::NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", "Pose").IsOk();
            });
        (void)t.Pose(AnimationLayerNodeKey, {});
        t.Properties<AnimationLayerProperties>([&](nodegraph::NodePropertyWriter& writer) noexcept {
            return writer.WriteText("name", "Upper") && writer.WriteGuid("graph", reference.asset);
        });
        return t.tables.references.TryPushBack(reference) &&
               WriteAnimationProgram(t.tables, names, graph->program) &&
               asset_test::WithBorrow<AnimationGraph>(
                   *source, handle,
                   [&](AnimationGraph& target) noexcept {
                       return source->AddReference(access, handle, target.graphs, heroGraphSource)
                           .IsOk();
                   }) &&
               WritePackage(LayeredPost);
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
            !AddComposition(Slide, heroSkeleton, movingClip) ||
            !WriteBlends(heroSkeleton, heroClip, movingClip) ||
            !AddGraph(HeroGraph, heroSkeleton, heroClip, HeroClip) ||
            !AddGraph(ForeignGraph, otherSkeleton, otherClip, OtherClip) ||
            !AddGraph(EmptyGraph, heroSkeleton, {}, 0) ||
            !AddGraph(PoseGraph, heroSkeleton, heroClip, HeroClip) ||
            !AddLayeredGraph(heroSkeleton) || !AddPostProcess(heroSkeleton) ||
            !AddLayeredPost(heroSkeleton)) {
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
        // 엔진의 World처럼 에셋과 같은 이름을 쓴다.
        desc.objects.names = &names;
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

    // 로더 단위와 통지를 기다리는 요청이 없어질 때까지 IO와 worker를 내보내며 Pump를 되풀이한다.
    // 통지를 받은 컴포넌트가 또 요청한 것도 기다린다(메시 뒤의 후처리 그래프).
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
                io.active == 0 && Loader()->Stats().pending == 0) {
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

    // 클립을 슬롯에 재생한다. 실패하면 null이고 lastError가 이유다.
    Handle PlayClipOn(ObjectHandle component, uint64 id, StringView slot,
                      const ClipInSlotOptions& options = {}) noexcept {
        const auto reference = Soft<AnimationClip>(id);
        Handle handle;
        lastError = ErrorCode::OutOfMemory;
        (void)With(component, [&](SkeletalMeshComponent& c) noexcept {
            auto played = c.PlayClipInSlot(reference, N(slot), options);
            lastError = ErrorOf(played);
            handle = played ? played.Value() : Handle{};
            return true;
        });
        return handle;
    }

    Handle PlayClip(uint64 id, StringView slot, const ClipInSlotOptions& options = {}) noexcept {
        return PlayClipOn(hero, id, slot, options);
    }

    bool PreloadClip(uint64 id) noexcept {
        const auto reference = Soft<AnimationClip>(id);
        return With(hero, [&](SkeletalMeshComponent& c) noexcept {
            return c.PreloadSlotClip(reference).IsOk();
        });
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
    ObjectHandle heroGraphSource{};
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

} // namespace rocks::test::composition_load_fixture
