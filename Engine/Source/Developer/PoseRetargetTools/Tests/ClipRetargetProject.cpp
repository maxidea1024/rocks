#include "ClipRetargetProject.h"

#include <Animation/AnimationClip.generated.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/FilePackageBulkStore.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <IkRig/IkRig.generated.h>
#include <PoseRetarget/PoseRetarget.generated.h>

namespace rocks::clip_retarget_test {

namespace {

constexpr uint64 RegistryNumber = 0x434c5250;

} // namespace

ClipRetargetProject::ClipRetargetProject(ClipRetargetBatchScene& scene, Allocator* memory) noexcept
    : scene(scene), memory(memory != nullptr ? *memory : scene.Memory()),
      files(scene.Memory(), scene.layout.Root()), scheduler(scene.Memory()) {
    ready = scene.ready && files.Ready();
    for (const StringView folder : {"Content", "Config", "Content/Rigs", "Content/Bodies",
                                    "Content/Anims", "Engine", "Engine/Content", "Engine/Config"}) {
        ready = ready && files.AddDirectory(folder);
    }

    for (const ClipRetargetBatchScene::Entry& entry : scene.entries) {
        ready = ready && files.AddFile(entry.file.View(), entry.bytes.View());
    }

    Reopen();
}

void ClipRetargetProject::Reopen() noexcept {
    service.Reset();
    AssetServiceConfig config;
    config.packages.types = &scene.assets.env.types;
    config.packages.files = &files;
    config.packages.hooks = &scene.hooks;
    config.packages.protectEngineContent = protectsEngine;
    config.packages.read.engineVersion = asset_test::TestEngineVersion;
    config.packages.writeEngineVersion = asset_test::TestEngineVersion;
    config.packages.registryContext = ContextId{RegistryNumber, ++openCount_};
    config.packages.registryOptions.names = &scene.assets.body.names;
    config.clock = &scene.clock;
    auto made = UniquePtr<AssetService>::TryMake(scene.Memory(), memory, scene.layout, config);
    ready = ready && made.IsOk();
    if (ready) {
        service = Move(made.Value());
        ready = service->Initialize().IsOk();
    }
}

bool ClipRetargetProject::StartWorkers(uint32 count) noexcept {
    WorkerSchedulerConfig config;
    config.workerCount = count;
    return count == 0 || scheduler.Start(config).IsOk();
}

ClipRetargetContext ClipRetargetProject::Context() noexcept {
    ClipRetargetContext context;
    context.service = service.Get();
    context.lock = &scene.lock;
    context.scheduler = &scheduler;
    return context;
}

AssetId ClipRetargetProject::IdOf(StringView path) noexcept {
    auto parsed = scene.layout.ParsePath(path);
    if (!parsed) {
        return AssetId{};
    }

    auto entry = service->Index().FindByPath(parsed.Value());
    return entry ? entry.Value()->id : AssetId{};
}

usize ClipRetargetProject::AssetCount() const noexcept {
    usize count = 0;
    for (usize index = 0; index < files.NodeCount(); ++index) {
        count += files.NodeName(index).EndsWith(".rasset") ? 1 : 0;
    }

    return count;
}

ObjectHandle ClipRetargetProject::Open(StringView path) noexcept {
    EditorPackageSet& set = service->Packages();
    auto package = set.Open(IdOf(path));
    if (!package) {
        return ObjectHandle{};
    }

    auto asset = set.Registry().FindChild(set.Access(), package.Value(), "");
    return asset ? asset.Value() : ObjectHandle{};
}

ClipSource ClipRetargetProject::Tracks(StringView path) noexcept {
    ClipSource source(scene.Memory());
    const auto* const clip = Asset<AnimationClip>(path);
    ready = ready && clip != nullptr &&
            LoadClipSource(clip->source, *service->Packages().Find(IdOf(path))->store,
                           scene.assets.body.names, source)
                .IsOk();
    return source;
}

} // namespace rocks::clip_retarget_test
