#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Thumbnails/AssetThumbnailKey.h"
#include "../Private/Thumbnails/AssetThumbnailStore.h"

#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Thumbnails/AssetThumbnailService.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>

// 에셋 썸네일 열쇠와 서비스의 시험이다(Docs/Design/RocksStrata 52.6절): 열쇠는 의존이 바뀌어도
// 바뀜, 파일에 있으면 만들지 않음, 먼저 요청한 것부터 하나씩, 놓은 요청은 만들지 않음, 막는 동안
// 시작하지 않음, 저장하지 않은 변경, 실패는 내용이 바뀔 때까지, 새 그림이 올 때까지 앞 그림,
// 메모리 상한. 저장소와 일감은 시험이 한 걸음씩 진행하는 가짜다.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_thumbnail_service_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using asset_fixture::EditableLinkAsset;
using editor::AssetKindRegistry;
using editor::AssetThumbnailArgs;
using editor::AssetThumbnailJob;
using editor::AssetThumbnailMaker;
using editor::AssetThumbnailRead;
using editor::AssetThumbnailService;
using editor::AssetThumbnailState;
using editor::AssetThumbnailStore;
using editor::AssetThumbnailToken;
using editor::MakeAssetThumbnailKey;
using editor::ShellExtensions;
using editor::ShellExtensionToken;

constexpr uint64 AxleId = 3300;
constexpr uint64 WheelId = 3301;
constexpr uint64 CartId = 3302;
constexpr uint64 FirstExtraId = 3400;
constexpr int32 JobWidth = 8;
constexpr int32 JobHeight = 4;

// 열쇠와 그림을 메모리에 두는 저장소다. 읽기는 finishReads를 켜야 끝난다.
class FakeStore final : public AssetThumbnailStore {
public:
    explicit FakeStore(Allocator& allocator) noexcept : saved(allocator), reading(allocator) {
    }

    Result<void> BeginRead(const ContentHash& key) noexcept override {
        ++reads;
        return reading.TryPushBack(key);
    }

    AssetThumbnailRead PollRead(const ContentHash& key,
                                raster::RasterImage& out) noexcept override {
        if (!finishReads) {
            return AssetThumbnailRead::Pending;
        }

        for (usize at = 0; at < reading.Size(); ++at) {
            if (reading[at] == key) {
                (void)reading.TryRemoveAt(at);
                break;
            }
        }

        if (!Has(key)) {
            return AssetThumbnailRead::Missing;
        }

        out.format = raster::PixelFormat::RGBA8;
        out.width = JobWidth;
        out.height = JobHeight;
        CHECK(out.pixels.TryResize(static_cast<usize>(JobWidth * JobHeight) * 4));
        return AssetThumbnailRead::Found;
    }

    Result<void> Write(const ContentHash& key, raster::RasterImage&& image) noexcept override {
        CHECK(image.width == static_cast<uint32>(JobWidth));
        CHECK(image.height == static_cast<uint32>(JobHeight));
        return saved.TryPushBack(key);
    }

    void Tick() noexcept override {
    }

    bool HasPendingWork() const noexcept override {
        return !reading.IsEmpty();
    }

    bool Has(const ContentHash& key) const noexcept {
        for (const ContentHash& one : saved) {
            if (one == key) {
                return true;
            }
        }

        return false;
    }

    Array<ContentHash> saved;
    Array<ContentHash> reading;
    uint32 reads = 0;
    bool finishReads = true;
};

// 일감이 따르는 값과 남기는 기록이다.
struct JobControl {
    explicit JobControl(Allocator& allocator) noexcept : made(allocator) {
    }

    Array<AssetId> made;
    uint32 live = 0;
    uint32 drawn = 0;
    bool isReady = true;
    ErrorCode prepareError = ErrorCode::None;
};

class FakeJob final : public AssetThumbnailJob {
public:
    explicit FakeJob(JobControl& control) noexcept : control_(control) {
        ++control_.live;
    }

    ~FakeJob() noexcept override {
        --control_.live;
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        if (control_.prepareError != ErrorCode::None) {
            return Result<bool>::Failure(control_.prepareError);
        }

        size = IntVec2(JobWidth, JobHeight);
        return Result<bool>::Success(control_.isReady);
    }

    Result<void> Draw(ui::UiTextureId target) noexcept override {
        CHECK(target != ui::NoUiTexture);
        ++control_.drawn;
        return Result<void>::Success();
    }

    Result<bool> IsDrawn() noexcept override {
        return Result<bool>::Success(true);
    }

private:
    JobControl& control_;
};

// EditableAsset 둘(Axle·Wheel)과 Axle을 쓰는 EditableLinkAsset(Cart)이 있는 세션, 가짜 저장소·
// 일감·렌더러를 쓰는 서비스다. EditableAsset과 EditableLinkAsset에 같은 그리는 법을 등록한다.
struct ThumbnailRig {
    ThumbnailRig() noexcept
        : scene(env, "asset-thumbnail-project", "asset-thumbnail-engine"),
          kinds(env.allocator, &env.types), extensions(env.allocator), renderer(env.allocator),
          store(env.allocator), jobs(env.allocator) {
    }

    bool Prepare() noexcept {
        if (!env.Ready() || !scene.Prepare(env, nullptr) || !scene.Open(env) ||
            !scene.CreateSaved("/Game/Kit/Axle", AxleId) ||
            !scene.CreateSaved("/Game/Kit/Wheel", WheelId) || !CreateCart()) {
            return false;
        }

        const TypeId types[] = {GeneratedType<EditableAsset>::Id(),
                                GeneratedType<EditableLinkAsset>::Id()};
        auto registered = extensions.RegisterAssetThumbnail(types, Extension());
        if (!registered) {
            return false;
        }

        token = Move(registered.Value());
        auto made = UniquePtr<AssetThumbnailService>::TryMake(
            env.allocator, env.allocator,
            AssetThumbnailService::Sources{
                .index = Index(),
                .kinds = kinds,
                .extensions = extensions,
                .renderer = renderer,
                .store = store,
                .canPaint = AssetThumbnailService::PaintGate::CreateLambda(
                    [this]() noexcept { return isGateOpen; }),
                .hasUnsavedEdit = AssetThumbnailService::EditQuery::CreateLambda(
                    [this](AssetId asset) noexcept { return asset == edited; })});
        if (!made) {
            return false;
        }

        service = Move(made.Value());
        return true;
    }

    editor::AssetThumbnailExtension Extension(uint32 version = 1) noexcept {
        return {.make = AssetThumbnailMaker::CreateLambda(
                    [this](const AssetThumbnailArgs& args) noexcept {
                        using Made = Result<UniquePtr<AssetThumbnailJob>>;
                        CHECK(jobs.made.TryPushBack(args.asset));
                        auto job = UniquePtr<FakeJob>::TryMake(args.allocator, jobs);
                        return job ? Made::Success(UniquePtr<AssetThumbnailJob>(Move(job.Value())))
                                   : Made::Failure(job.Error());
                    }),
                .version = version};
    }

    bool CreateCart() noexcept {
        auto path = ParseLogicalPath(env.allocator, "/Game/Kit/Cart");
        auto scope = scene.session.BeginWrite();
        EditorPackageSet& set = scene.session.Packages();
        if (!path || !scope ||
            !set.Create(path.Value(), GeneratedType<EditableLinkAsset>::Id(), FixedId(CartId))) {
            return false;
        }

        ObjectRegistry& registry = set.Registry();
        const ObjectHandle cart = RepresentativeOf(set, CartId);
        auto* link = Pointer<EditableLinkAsset>(registry, cart);
        return link != nullptr &&
               registry.SetReference(set.Access(), cart, link->target,
                                     RepresentativeOf(set, AxleId)) &&
               set.MarkDirty(FixedId(CartId)) &&
               set.Save(FixedId(CartId), scope.Value().Lock(), EditorSaveOptions{});
    }

    // EditableAsset 하나의 값을 바꾸어 저장한다.
    bool Save(uint64 id, int32 level) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        auto* asset = Pointer<EditableAsset>(set.Registry(), RepresentativeOf(set, id));
        auto scope = scene.session.BeginWrite();
        if (asset == nullptr || !scope) {
            return false;
        }

        asset->level = level;
        return set.MarkDirty(FixedId(id)) &&
               set.Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
    }

    const AssetIndex& Index() noexcept {
        return scene.session.Service().Index();
    }

    ContentHash KeyOf(uint64 id, uint32 version = 1) noexcept {
        Array<AssetId> closure(env.allocator);
        auto key = MakeAssetThumbnailKey(Index(), FixedId(id), version, closure);
        CHECK(key);
        return key ? key.Value() : ContentHash{};
    }

    AssetThumbnailToken Request(uint64 id) noexcept {
        auto requested = service->Request(FixedId(id));
        CHECK(requested);
        return requested ? Move(requested.Value()) : AssetThumbnailToken{};
    }

    AssetThumbnailState StateOf(uint64 id) const noexcept {
        return service->Find(FixedId(id)).state;
    }

    // 할 일이 없을 때까지 Tick한다(가짜는 몇 걸음이면 끝난다).
    void Settle() noexcept {
        constexpr uint32 MaxSteps = 4096;
        uint32 steps = 0;
        do {
            service->Tick();
            ++steps;
        } while (service->HasPendingWork() && steps < MaxSteps);

        CHECK(steps < MaxSteps);
    }

    AssetEnv env;
    SessionScene scene;
    AssetKindRegistry kinds;
    ShellExtensions extensions;
    ui::NullUiRenderer renderer;
    FakeStore store;
    JobControl jobs;
    AssetId edited;
    bool isGateOpen = true;
    ShellExtensionToken token;
    UniquePtr<AssetThumbnailService> service;
};

TEST(AssetThumbnailKey_FollowsContentAndDependencies) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    const ContentHash axle = rig.KeyOf(AxleId);
    const ContentHash wheel = rig.KeyOf(WheelId);
    const ContentHash cart = rig.KeyOf(CartId);
    CHECK(!(axle == wheel));
    CHECK(!(axle == rig.KeyOf(AxleId, 2)));
    CHECK(axle == rig.KeyOf(AxleId));

    // 쓰는 에셋이 바뀌면 쓰는 쪽의 열쇠도 바뀐다.
    REQUIRE(rig.Save(AxleId, 5));
    CHECK(!(axle == rig.KeyOf(AxleId)));
    CHECK(wheel == rig.KeyOf(WheelId));
    CHECK(!(cart == rig.KeyOf(CartId)));

    Array<AssetId> closure(rig.env.allocator);
    REQUIRE(MakeAssetThumbnailKey(rig.Index(), FixedId(CartId), 1, closure));
    REQUIRE(closure.Size() == 2);
    CHECK(closure[0] == FixedId(AxleId));
    CHECK(closure[1] == FixedId(CartId));
    CHECK(MakeAssetThumbnailKey(rig.Index(), FixedId(FirstExtraId), 1, closure).Error() ==
          ErrorCode::NotFound);
}

TEST(AssetThumbnailService_PaintsOnceThenReadsFile) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.service->Request(AssetId{}).Error() == ErrorCode::InvalidArgument);

    AssetThumbnailToken axle = rig.Request(AxleId);
    CHECK(axle.IsValid());
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);
    rig.Settle();
    const auto view = rig.service->Find(FixedId(AxleId));
    CHECK(view.state == AssetThumbnailState::Ready);
    CHECK(view.texture != ui::NoUiTexture);
    CHECK(view.width == static_cast<uint32>(JobWidth));
    CHECK(view.height == static_cast<uint32>(JobHeight));
    CHECK(rig.service->PaintedCount() == 1);
    CHECK(rig.jobs.live == 0);
    CHECK(rig.store.Has(rig.KeyOf(AxleId)));
    // 렌더 타깃은 놓고 그림 하나만 남는다.
    CHECK(rig.renderer.LiveTextures() == 1);

    // 새 서비스(다시 띄운 에디터)는 파일에서 읽는다.
    axle.Reset();
    rig.service.Reset();
    CHECK(rig.renderer.LiveTextures() == 0);
    auto again = UniquePtr<AssetThumbnailService>::TryMake(
        rig.env.allocator, rig.env.allocator,
        AssetThumbnailService::Sources{.index = rig.Index(),
                                       .kinds = rig.kinds,
                                       .extensions = rig.extensions,
                                       .renderer = rig.renderer,
                                       .store = rig.store});
    REQUIRE(again);
    rig.service = Move(again.Value());
    axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.service->PaintedCount() == 0);
    CHECK(rig.jobs.made.Size() == 1);
}

// 한 번에 하나씩, 먼저 요청한 것부터 만든다. 놓은 요청은 줄에서 빠진다.
TEST(AssetThumbnailService_PaintsInRequestOrder) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.isReady = false;
    AssetThumbnailToken wheel = rig.Request(WheelId);
    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken cart = rig.Request(CartId);
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick();
    }

    CHECK(rig.jobs.live == 1);
    REQUIRE(rig.jobs.made.Size() == 1);
    CHECK(rig.jobs.made[0] == FixedId(WheelId));

    axle.Reset();
    // 만들던 것은 놓아도 끝낸다.
    wheel.Reset();
    rig.jobs.isReady = true;
    rig.Settle();
    REQUIRE(rig.jobs.made.Size() == 2);
    CHECK(rig.jobs.made[1] == FixedId(CartId));
    CHECK(rig.store.Has(rig.KeyOf(WheelId)));
    CHECK(!rig.store.Has(rig.KeyOf(AxleId)));
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
}

TEST(AssetThumbnailService_WaitsForGateAndSavedContent) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.isGateOpen = false;
    AssetThumbnailToken cart = rig.Request(CartId);
    rig.Settle();
    // 막힌 만들기는 할 일로 세지 않는다(셸이 쉰다).
    CHECK(rig.jobs.made.IsEmpty());
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Pending);

    // 쓰는 에셋에 저장하지 않은 변경이 있으면 그것을 쓰는 쪽도 미룬다.
    rig.isGateOpen = true;
    rig.edited = FixedId(AxleId);
    rig.Settle();
    CHECK(rig.jobs.made.IsEmpty());

    // 만드는 도중에 고치면 결과를 쓰지 않는다.
    rig.edited = AssetId{};
    rig.jobs.isReady = false;
    rig.service->Tick();
    REQUIRE(rig.jobs.live == 1);
    rig.edited = FixedId(AxleId);
    rig.Settle();
    CHECK(rig.jobs.live == 0);
    CHECK(rig.store.saved.IsEmpty());

    rig.edited = AssetId{};
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
}

TEST(AssetThumbnailService_FailureWaitsForChange) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    rig.jobs.prepareError = ErrorCode::Unsupported;
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.jobs.made.Size() == 1);

    // 다시 요청해도 같은 내용은 다시 만들지 않는다.
    axle.Reset();
    rig.Settle();
    axle = rig.Request(AxleId);
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 1);

    rig.jobs.prepareError = ErrorCode::None;
    REQUIRE(rig.Save(AxleId, 3));
    rig.Settle();
    CHECK(rig.jobs.made.Size() == 2);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
}

// 내용이 바뀌면 새 그림이 올 때까지 앞 그림을 보인다. 만들던 것은 버리고 새 내용으로 만든다.
TEST(AssetThumbnailService_KeepsOldImageUntilReplaced) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailToken cart = rig.Request(CartId);
    rig.Settle();
    const ui::UiTextureId first = rig.service->Find(FixedId(CartId)).texture;
    const uint64 revision = rig.service->Revision();

    rig.jobs.isReady = false;
    REQUIRE(rig.Save(AxleId, 7));
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick();
    }

    REQUIRE(rig.jobs.live == 1);
    CHECK(rig.StateOf(CartId) == AssetThumbnailState::Ready);
    CHECK(rig.service->Find(FixedId(CartId)).texture == first);
    CHECK(rig.service->Revision() == revision);

    const ContentHash middle = rig.KeyOf(CartId);
    REQUIRE(rig.Save(AxleId, 8));
    rig.jobs.isReady = true;
    rig.Settle();
    CHECK(rig.service->Find(FixedId(CartId)).texture != first);
    CHECK(rig.service->Revision() > revision);
    CHECK(!rig.store.Has(middle));
    CHECK(rig.store.Has(rig.KeyOf(CartId)));
    CHECK(rig.renderer.LiveTextures() == 1);
}

// 읽는 중에 내용이 바뀌면 옛 결과를 버리고 새 열쇠로 다시 읽는다.
TEST(AssetThumbnailService_DropsStaleRead) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    REQUIRE(rig.store.saved.TryPushBack(rig.KeyOf(AxleId)));
    rig.store.finishReads = false;
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.service->Tick();
    CHECK(rig.store.reads == 1);
    REQUIRE(rig.Save(AxleId, 4));
    rig.service->Tick();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Pending);

    rig.store.finishReads = true;
    rig.Settle();
    CHECK(rig.store.reads == 2);
    CHECK(rig.service->PaintedCount() == 1);
    CHECK(rig.store.Has(rig.KeyOf(AxleId)));
}

// 등록이 없는 타입은 그 종류의 등록을 쓴다. 등록이 빠지면 일감을 놓고 그림을 내린다.
TEST(AssetThumbnailService_FollowsRegistrations) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    CHECK(rig.extensions.RegisterAssetThumbnail(Span<const TypeId>{}, rig.Extension()).Error() ==
          ErrorCode::InvalidArgument);
    const TypeId axleType[] = {GeneratedType<EditableAsset>::Id()};
    CHECK(rig.extensions.RegisterAssetThumbnail(axleType, rig.Extension()).Error() ==
          ErrorCode::AlreadyExists);

    AssetThumbnailToken axle = rig.Request(AxleId);
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    rig.jobs.isReady = false;
    REQUIRE(rig.Save(WheelId, 2));
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick();
    }

    REQUIRE(rig.jobs.live == 1);
    rig.token.Reset();
    rig.service->Tick();
    CHECK(rig.jobs.live == 0);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.renderer.LiveTextures() == 0);

    // 판을 올려 다시 등록하면 새로 만든다.
    rig.jobs.isReady = true;
    const usize made = rig.jobs.made.Size();
    auto again = rig.extensions.RegisterAssetThumbnail(axleType, rig.Extension(2));
    REQUIRE(again);
    rig.token = Move(again.Value());
    rig.Settle();
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.jobs.made.Size() == made + 2);
}

// 메모리 상한을 넘으면 오래전에 놓은 그림부터 버린다. 쥔 그림은 남는다.
TEST(AssetThumbnailService_TrimsUnusedImages) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.Settle();
    AssetThumbnailToken wheel = rig.Request(WheelId);
    rig.Settle();
    wheel.Reset();

    String path(rig.env.allocator);
    for (usize at = 0; at < editor::AssetThumbnailCacheCount; ++at) {
        char name[48];
        const int written =
            snprintf(name, sizeof(name), "/Game/Extra/Extra%u", static_cast<unsigned>(at));
        REQUIRE(written > 0);
        REQUIRE(rig.scene.CreateSaved(StringView(name, static_cast<usize>(written)),
                                      FirstExtraId + at));
        AssetThumbnailToken extra = rig.Request(FirstExtraId + at);
        rig.Settle();
    }

    rig.service->Tick();
    CHECK(rig.renderer.LiveTextures() == editor::AssetThumbnailCacheCount);
    CHECK(rig.StateOf(AxleId) == AssetThumbnailState::Ready);
    CHECK(rig.StateOf(WheelId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(FirstExtraId) == AssetThumbnailState::Unavailable);
    CHECK(rig.StateOf(FirstExtraId + 1) == AssetThumbnailState::Ready);
}

// 토큰은 서비스보다 오래 살아도 된다.
TEST(AssetThumbnailService_TokenOutlivesService) {
    ThumbnailRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailToken axle = rig.Request(AxleId);
    rig.jobs.isReady = false;
    for (uint32 step = 0; step < 8; ++step) {
        rig.service->Tick();
    }

    REQUIRE(rig.jobs.live == 1);
    rig.service.Reset();
    CHECK(rig.jobs.live == 0);
    CHECK(rig.renderer.LiveTextures() == 0);
    axle.Reset();
    CHECK(!axle.IsValid());
}

} // namespace asset_thumbnail_service_tests_file

#endif
