#include "AssetThumbnailTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Move.h>
#include <EditorFramework/Thumbnails/AssetThumbnailStage.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <World/WorldTypes.h>

// 썸네일 무대 등록과 빌려주기의 시험이다(Docs/Design/RocksStrata 52.6절): 무대가 없으면 만들지
// 못함, 처음 쓸 때 만들어 돌려 씀, 쓰지 않은 지 30초가 지나면 놓음, 쓰는 동안은 놓지 않음, 등록이
// 빠지면 바로 놓음.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_thumbnail_stage_tests_file {

using namespace rocks;
using namespace asset_thumbnail_test;
using editor::AssetEditorPreviewArgs;
using editor::AssetThumbnailPose;
using editor::AssetThumbnailStage;
using editor::AssetThumbnailStageExtension;
using editor::AssetThumbnailStageIdleSeconds;
using editor::AssetThumbnailStageMaker;

constexpr ContextId StageWorldContext{0x5448554d42535447ull, 1};
// 유휴 시간 경계의 앞뒤로 옮기는 초다.
constexpr double StageMoment = 1.0;

// 만든 수와 산 수를 남긴다.
struct StageControl {
    uint32 made = 0;
    uint32 live = 0;
};

class FakeStage final : public AssetThumbnailStage {
public:
    FakeStage(StageControl& control, World& world) noexcept : control_(control), world_(world) {
        ++control_.made;
        ++control_.live;
    }

    ~FakeStage() noexcept override {
        --control_.live;
    }

    World& GetWorld() noexcept override {
        return world_;
    }

    Result<void> Frame(const AssetThumbnailPose&) noexcept override {
        return Result<void>::Success();
    }

    Result<void> Draw(ui::UiTextureId) noexcept override {
        return Result<void>::Success();
    }

    bool IsDrawn() const noexcept override {
        return true;
    }

    void Stop() noexcept override {
    }

private:
    StageControl& control_;
    World& world_;
};

// 무대를 빌려 쓰는 일감을 등록한 시험대다. 무대 등록은 시험이 한다.
struct StageRig {
    StageRig() noexcept : modules(types, rig.env.allocator) {
    }

    ~StageRig() {
        // 무대는 World보다 먼저 빠진다.
        rig.service.Reset();
        stageToken.Reset();
        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    bool Prepare() noexcept {
        if (!rig.Prepare() || !RegisterWorldTypes(modules)) {
            return false;
        }

        WorldDesc desc;
        desc.name = "ThumbnailStage";
        desc.kind = WorldKind::Preview;
        desc.context = StageWorldContext;
        auto made = UniquePtr<World>::TryMake(rig.env.allocator, rig.env.allocator, types, desc);
        if (!made) {
            return false;
        }

        world = Move(made.Value());

        // 일감이 무대를 빌리게 다시 등록한다.
        rig.token.Reset();
        const TypeId staged[] = {GeneratedType<EditableAsset>::Id()};
        auto registered = rig.extensions.RegisterAssetThumbnail(
            staged,
            {.make =
                 AssetThumbnailMaker::CreateLambda([this](const AssetThumbnailArgs& args) noexcept {
                     using Made = Result<UniquePtr<AssetThumbnailJob>>;
                     auto stage = args.stage.Execute();
                     lendError = stage ? ErrorCode::None : stage.Error();
                     if (!stage) {
                         return Made::Failure(stage.Error());
                     }

                     CHECK(&stage.Value()->GetWorld() == world.Get());
                     CHECK(rig.jobs.made.TryPushBack(args.asset));
                     auto job = UniquePtr<FakeJob>::TryMake(args.allocator, rig.jobs);
                     return job ? Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())))
                                : Made::Failure(job.Error());
                 })});
        if (!registered) {
            return false;
        }

        rig.token = Move(registered.Value());
        return true;
    }

    AssetThumbnailStageExtension StageExtension() noexcept {
        return {.make = AssetThumbnailStageMaker::CreateLambda(
                    [this](Allocator& allocator, const AssetEditorPreviewArgs&) noexcept {
                        using Made = Result<UniquePtr<AssetThumbnailStage>>;
                        auto stage = UniquePtr<FakeStage>::TryMake(allocator, control, *world);
                        return stage ? Made::Success(
                                           UniquePtr<AssetThumbnailStage>(Move(stage.Value())))
                                     : Made::Failure(stage.Error());
                    })};
    }

    bool AddStage() noexcept {
        auto added = rig.extensions.RegisterAssetThumbnailStage(StageExtension());
        if (!added) {
            return false;
        }

        stageToken = Move(added.Value());
        return true;
    }

    ThumbnailRig rig;
    TypeRegistry types{rig.env.allocator};
    ModuleRegistration modules;
    UniquePtr<World> world;
    StageControl control;
    ErrorCode lendError = ErrorCode::None;
    ShellExtensionToken stageToken;
};

TEST(AssetThumbnailStage_RegistersOne) {
    StageRig staged;
    REQUIRE(staged.Prepare());
    ShellExtensions& extensions = staged.rig.extensions;
    CHECK(extensions.FindAssetThumbnailStage() == nullptr);
    CHECK(extensions.RegisterAssetThumbnailStage({}).Error() == ErrorCode::InvalidArgument);
    const uint64 before = extensions.AssetThumbnailRevision();
    REQUIRE(staged.AddStage());
    CHECK(extensions.FindAssetThumbnailStage() != nullptr);
    CHECK(extensions.AssetThumbnailRevision() != before);
    CHECK(extensions.RegisterAssetThumbnailStage(staged.StageExtension()).Error() ==
          ErrorCode::AlreadyExists);
    staged.stageToken.Reset();
    CHECK(extensions.FindAssetThumbnailStage() == nullptr);
    CHECK(staged.AddStage());
}

TEST(AssetThumbnailStage_MissingStageFailsUntilRegistered) {
    StageRig staged;
    REQUIRE(staged.Prepare());
    AssetThumbnailToken axle = staged.rig.Request(AxleId);
    staged.rig.Settle();
    CHECK(staged.lendError == ErrorCode::NotReady);
    CHECK(staged.rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);

    // 무대가 등록되면 다시 만든다.
    REQUIRE(staged.AddStage());
    staged.rig.Settle();
    CHECK(staged.lendError == ErrorCode::None);
    CHECK(staged.rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(staged.control.made == 1);
}

// 무대는 처음 쓸 때 하나 만들고 돌려 쓴다. 쓰지 않은 지 오래되면 놓고 다음에 다시 만든다.
TEST(AssetThumbnailStage_SharedAndReleasedWhenIdle) {
    StageRig staged;
    REQUIRE(staged.Prepare());
    REQUIRE(staged.AddStage());
    ThumbnailRig& rig = staged.rig;
    CHECK(!rig.service->HasStage());
    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Ready);
    CHECK(staged.control.made == 1);
    CHECK(rig.service->HasStage());

    rig.now = AssetThumbnailStageIdleSeconds - StageMoment;
    rig.service->Tick(rig.now);
    CHECK(staged.control.live == 1);
    rig.now = AssetThumbnailStageIdleSeconds + StageMoment;
    rig.service->Tick(rig.now);
    CHECK(staged.control.live == 0);
    CHECK(!rig.service->HasStage());

    // 쓰는 일감이 도는 동안에는 오래 걸려도 놓지 않는다.
    rig.jobs.isReady = false;
    REQUIRE(rig.Save(AxleId, 7));
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.live == 1);
    CHECK(staged.control.made == 2);
    rig.now += AssetThumbnailStageIdleSeconds * 2.0;
    rig.service->Tick(rig.now);
    CHECK(staged.control.live == 1);
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
}

// 일감이 거둔 Actor는 Tick 없이도 World에서 바로 사라진다.
TEST(AssetThumbnailStage_TakeOffClearsWorld) {
    StageRig staged;
    REQUIRE(staged.Prepare());
    REQUIRE(staged.world->Initialize());
    FakeStage stage(staged.control, *staged.world);
    auto first = staged.world->SpawnActor<Actor>();
    auto second = staged.world->SpawnActor<Actor>();
    REQUIRE(first);
    REQUIRE(second);
    const ObjectHandle actors[] = {first.Value(), second.Value()};
    // 하나는 이미 사라졌다.
    REQUIRE(staged.world->DestroyActor(first.Value()));
    stage.TakeOff(actors);
    CHECK(staged.world->IsSettled());
    CHECK(!staged.world->With<Actor>(second.Value(), [](Actor&) noexcept {}));
    // 다시 거두어도 된다.
    stage.TakeOff(actors);
    stage.TakeOff({});
    CHECK(staged.world->IsSettled());
}

// 무대를 등록한 모듈이 빠지면 일감을 먼저 부수고 무대를 바로 놓는다.
TEST(AssetThumbnailStage_DropsWithRegistration) {
    StageRig staged;
    REQUIRE(staged.Prepare());
    REQUIRE(staged.AddStage());
    ThumbnailRig& rig = staged.rig;
    rig.jobs.isReady = false;
    AssetThumbnailToken axle = rig.Request(AxleId);
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick(rig.now);
    }

    REQUIRE(rig.jobs.live == 1);
    CHECK(staged.control.live == 1);
    staged.stageToken.Reset();
    rig.service->Tick(rig.now);
    CHECK(rig.jobs.live == 0);
    CHECK(staged.control.live == 0);
    CHECK(!rig.service->HasStage());
}

} // namespace asset_thumbnail_stage_tests_file

#endif
