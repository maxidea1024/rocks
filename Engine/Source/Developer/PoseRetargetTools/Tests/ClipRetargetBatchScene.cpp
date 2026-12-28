#include "ClipRetargetBatchScene.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/ClipSource.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Skeleton.generated.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <Mesh/MeshBuildSettings.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <PoseRetarget/ChainRetargetStepDefinition.generated.h>
#include <PoseRetarget/PelvisRetargetStepDefinition.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>

namespace rocks::clip_retarget_test {

using retarget_test::RetargetAssetScene;

namespace {

// 리타깃 장면의 번호와 겹치지 않는 첫 에셋 번호다.
constexpr uint64 FirstAssetNumber = 0x505300;
constexpr uint64 KeySeed = 0x42415443;
constexpr double KeyAngle = 0.6;
constexpr double KeyDistance = 12.0;
constexpr StringView SourceMeshName = "Human";
constexpr StringView TargetMeshName = "Dwarf";
constexpr StringView SourceSkeletonName = "HumanSkeleton";
constexpr StringView TargetSkeletonName = "DwarfSkeleton";
constexpr StringView RetargetName = "HumanToDwarf";

} // namespace

const ClipRetargetItem* FindItem(const ClipRetargetPlan& plan, AssetId source) noexcept {
    for (const ClipRetargetItem& item : plan.items) {
        if (item.source == source) {
            return &item;
        }
    }

    return nullptr;
}

ClipRetargetBatchScene::ClipRetargetBatchScene(const char* tag, bool hasEveryStep) noexcept
    : bulk(assets.env.allocator), entries(assets.env.allocator), root(tag),
      engineRoot(assets.env.allocator), layout(assets.env.allocator),
      hooks(assets.env.allocator, assets.env.types), clock(0), random(KeySeed) {
    ready = assets.ready && root.made && engineRoot.TryAssign(root.Root()).IsOk() &&
            engineRoot.TryAppend("/Engine").IsOk() &&
            layout.Initialize(root.Root(), engineRoot.View()).IsOk() &&
            lock.Acquire(layout, 0).IsOk() && RegisterAnimationTypes(assets.env.modules).IsOk() &&
            RegisterMeshTypes(assets.env.modules).IsOk();
    if (!ready) {
        return;
    }

    if (hasEveryStep) {
        steps.Emplace(assets);
        ready = steps->ready;
    } else {
        AddSteps();
    }

    AddRetarget();
    AddBody(RetargetSide::Source);
    AddBody(RetargetSide::Target);
}

void ClipRetargetBatchScene::AddSteps() noexcept {
    (void)assets.AddStep<PelvisRetargetStepDefinition>();
    auto* const chains = assets.AddStep<ChainRetargetStepDefinition>();
    ready = ready && assets.ready && chains != nullptr;
    for (const StringView name : {"spine", "arm_l", "arm_r", "leg_l", "leg_r"}) {
        if (!ready) {
            return;
        }

        RetargetChainSettings chain;
        chain.chain = assets.Intern(name);
        ready = chains->settings.chains.TryPushBack(chain).IsOk();
    }
}

void ClipRetargetBatchScene::AddRetarget() noexcept {
    const StringView names[RetargetAssetScene::PackageCount] = {"HumanRig", "DwarfRig",
                                                                RetargetName};
    for (usize index = 0; index < RetargetAssetScene::PackageCount; ++index) {
        AddEntry("Rigs", names[index], asset_test::FixedId(RetargetAssetScene::AssetNumber + index),
                 assets.packages[index].Handle(), assets.assets[index], RootRef<Object>());
    }
}

void ClipRetargetBatchScene::AddBody(RetargetSide side) noexcept {
    const bool isSource = side == RetargetSide::Source;
    const ObjectHandle skeleton =
        AddAsset("Bodies", isSource ? SourceSkeletonName : TargetSkeletonName,
                 GeneratedType<Skeleton>::Id());
    const ObjectHandle mesh = AddAsset("Bodies", isSource ? SourceMeshName : TargetMeshName,
                                       GeneratedType<SkeletalMesh>::Id());
    if (!ready) {
        return;
    }

    ready =
        FillMesh(isSource ? assets.body.source : assets.body.target, 0, Mesh(side),
                 SkeletonOf(side)) &&
        asset_test::WithBorrow<SkeletalMesh>(
            assets.registry, mesh, [&](SkeletalMesh& value) noexcept {
                return assets.registry.SetReference(assets.access, mesh, value.skeleton, skeleton)
                    .IsOk();
            });
}

ObjectHandle ClipRetargetBatchScene::AddAsset(StringView folder, StringView name,
                                              TypeId type) noexcept {
    const AssetId id = asset_test::FixedId(FirstAssetNumber + entries.Size());
    ConstructionContext transaction(assets.registry, assets.access);
    auto package = NewPackage(transaction, id, PackageKind::Editor);
    if (!ready || !package) {
        ready = false;
        return ObjectHandle{};
    }

    auto asset = NewRepresentativeAsset(transaction, package.Value(), type);
    auto committed = transaction.Commit();
    ready = asset.IsOk() && committed.IsOk();
    if (!ready) {
        return ObjectHandle{};
    }

    AddEntry(folder, name, id, package.Value(), asset.Value(), Move(committed.Value()));
    return asset.Value();
}

void ClipRetargetBatchScene::AddEntry(StringView folder, StringView name, AssetId id,
                                      ObjectHandle package, ObjectHandle asset,
                                      RootRef<Object> rootRef) noexcept {
    Entry entry(Memory());
    entry.id = id;
    entry.root = Move(rootRef);
    entry.package = package;
    entry.asset = asset;
    for (const StringView part : {StringView("/Game/"), folder, StringView("/"), name}) {
        ready = ready && entry.path.TryAppend(part).IsOk();
    }

    for (const StringView part :
         {StringView("Content/"), folder, StringView("/"), name, StringView(".rasset")}) {
        ready = ready && entry.file.TryAppend(part).IsOk();
    }

    ready = ready && entries.TryPushBack(Move(entry)).IsOk();
}

ClipRetargetBatchScene::Entry& ClipRetargetBatchScene::Find(StringView name) noexcept {
    for (Entry& entry : entries) {
        const StringView path = entry.path.View();
        if (path.EndsWith(name) && path.Data()[path.ByteCount() - name.ByteCount() - 1] == '/') {
            return entry;
        }
    }

    // 없는 이름은 시험의 잘못이다.
    ready = false;
    return entries[0];
}

SkeletalMesh& ClipRetargetBatchScene::Mesh(RetargetSide side) noexcept {
    const StringView name = side == RetargetSide::Source ? SourceMeshName : TargetMeshName;
    return *asset_test::Pointer<SkeletalMesh>(assets.registry, Find(name).asset);
}

Skeleton& ClipRetargetBatchScene::SkeletonOf(RetargetSide side) noexcept {
    const StringView name = side == RetargetSide::Source ? SourceSkeletonName : TargetSkeletonName;
    return *asset_test::Pointer<Skeleton>(assets.registry, Find(name).asset);
}

AnimationClip* ClipRetargetBatchScene::AddClip(StringView name, uint32 keys) noexcept {
    const ObjectHandle asset = AddAsset("Anims", name, GeneratedType<AnimationClip>::Id());
    if (!ready) {
        return nullptr;
    }

    SetSkeleton(name, Find(SourceSkeletonName).asset);
    auto* const clip = asset_test::Pointer<AnimationClip>(assets.registry, asset);
    StoreKeys(*clip, keys);
    return clip;
}

void ClipRetargetBatchScene::StoreKeys(AnimationClip& clip, uint32 keys) noexcept {
    retarget_test::TestSkeleton& body = assets.body.source;
    ClipSource source(Memory());
    source.frameRate = FrameRate::TryCreate(30, 1).Value();
    source.frameCount = keys - 1;
    for (uint32 bone = 0; bone < body.Count(); ++bone) {
        ClipTrack track(Memory());
        track.bone = body.boneNames[bone];
        ready = ready && source.tracks.TryPushBack(Move(track)).IsOk();
    }

    for (uint32 key = 0; ready && key < keys; ++key) {
        body.ResetPose();
        PoseBody(body, random, KeyAngle, KeyDistance);
        for (uint32 bone = 0; bone < body.Count(); ++bone) {
            ClipTrack& track = source.tracks[bone];
            const Transform3f& local = body.pose[bone];
            ready = ready && track.translation.TryPushBack(local.translation).IsOk() &&
                    track.rotation.TryPushBack(local.rotation).IsOk() &&
                    track.scale.TryPushBack(local.scale).IsOk();
        }
    }

    body.ResetPose();
    ready = ready && StoreClipSource(source, bulk, assets.body.names, clip.source).IsOk();
}

AnimationComposition*
ClipRetargetBatchScene::AddComposition(StringView name, Span<const StringView> clips) noexcept {
    const ObjectHandle asset = AddAsset("Anims", name, GeneratedType<AnimationComposition>::Id());
    if (!ready) {
        return nullptr;
    }

    SetSkeleton(name, Find(SourceSkeletonName).asset);
    auto* const composition = asset_test::Pointer<AnimationComposition>(assets.registry, asset);
    ready = ready && InitializeAnimationComposition(*composition, assets.body.names).IsOk();
    for (const StringView clip : clips) {
        const ObjectHandle used = Find(clip).asset;
        auto index = AddAnimationCompositionClip(assets.registry, assets.access, asset, used);
        ready = ready && index.IsOk();
        if (!ready) {
            return nullptr;
        }

        const ClipSourceData& source =
            asset_test::Pointer<AnimationClip>(assets.registry, used)->source;
        AnimationCompositionSegment segment;
        segment.clip = index.Value();
        segment.clipEndTime = static_cast<float>(source.frameCount * source.frameRate.AsInterval());
        ready = composition->slotTracks[0].segments.TryPushBack(segment).IsOk();
    }

    return composition;
}

void ClipRetargetBatchScene::SetSkeleton(StringView name, ObjectHandle skeleton) noexcept {
    const ObjectHandle owner = Find(name).asset;
    ready = ready && asset_test::WithBorrow<AnimationAsset>(
                         assets.registry, owner, [&](AnimationAsset& value) noexcept {
                             return assets.registry
                                 .SetReference(assets.access, owner, value.skeleton, skeleton)
                                 .IsOk();
                         });
}

void ClipRetargetBatchScene::SetBase(StringView clip, StringView base) noexcept {
    const ObjectHandle owner = Find(clip).asset;
    const ObjectHandle target = base.IsEmpty() ? ObjectHandle{} : Find(base).asset;
    ready = ready &&
            asset_test::WithBorrow<AnimationClip>(
                assets.registry, owner, [&](AnimationClip& value) noexcept {
                    value.additive.type = AdditiveType::LocalSpace;
                    value.additive.basePose = AdditiveBasePose::Frame;
                    return assets.registry
                        .SetReference(assets.access, owner, value.additive.basePoseClip, target)
                        .IsOk();
                });
}

void ClipRetargetBatchScene::AddOther(StringView name) noexcept {
    (void)AddAsset("Anims", name, asset_test::TestAssetType());
}

void ClipRetargetBatchScene::Write(EngineVersion version) noexcept {
    PackageWriteOptions options = asset_test::EditorOptions();
    options.engineVersion = version;
    options.bulkSource = &bulk;
    ready = ready && assets.ready;
    for (Entry& entry : entries) {
        entry.bytes = asset_test::Write(Memory(), assets.registry, entry.package, options);
        ready = ready && !entry.bytes.IsEmpty();
    }
}

ClipRetargetRequest ClipRetargetBatchScene::Request(Span<const AssetId> clips) noexcept {
    ClipRetargetRequest request;
    request.retarget = Id(RetargetName);
    request.sourceMesh = Id(SourceMeshName);
    request.targetMesh = Id(TargetMeshName);
    request.assets = clips;
    request.suffix = "_Dwarf";
    return request;
}

void ClipRetargetBatchScene::FillKeys(StringView name, ClipRetargetScene& scene) noexcept {
    const auto* const clip = asset_test::Pointer<AnimationClip>(assets.registry, Find(name).asset);
    ClipSource source(Memory());
    scene.Build(assets.Build());
    retarget_test::TestSkeleton& body = assets.body.source;
    ready = ready && scene.ready && clip != nullptr &&
            LoadClipSource(clip->source, bulk, assets.body.names, source).IsOk();
    for (uint32 key = 0; ready && key < source.KeyCount(); ++key) {
        for (uint32 bone = 0; bone < body.Count(); ++bone) {
            for (uint32 track = 0; track < source.tracks.Size(); ++track) {
                if (source.tracks[track].bone == body.boneNames[bone]) {
                    body.pose[bone] =
                        SampleClipSource(source, track, key * source.frameRate.AsInterval(),
                                         ClipInterpolation::Linear);
                }
            }
        }

        scene.AddKey();
    }

    body.ResetPose();
}

} // namespace rocks::clip_retarget_test
