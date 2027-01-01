#pragma once

#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Thumbnails/AssetThumbnailKey.h"
#include "../Private/Thumbnails/AssetThumbnailStore.h"

#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Base/Compiler.h>
#include <EditorFramework/Shell/AssetKindRegistry.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <EditorFramework/Thumbnails/AssetThumbnailService.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>

// 에셋 썸네일 시험이 함께 쓰는 세션·가짜 저장소·가짜 일감이다(Docs/Design/RocksStrata 52.6절).
// 저장소와 일감은 시험이 한 걸음씩 진행한다.
#if ROCKS_WITH_EDITOR_DATA

namespace asset_thumbnail_test {

using namespace rocks;
using namespace rocks::editor_session_test;
using asset_fixture::EditableLinkAsset;
using editor::AssetKindRegistry;
using editor::AssetThumbnailArgs;
using editor::AssetThumbnailJob;
using editor::AssetThumbnailMaker;
using editor::AssetThumbnailPixelJob;
using editor::AssetThumbnailRead;
using editor::AssetThumbnailService;
using editor::AssetThumbnailState;
using editor::AssetThumbnailStore;
using editor::AssetThumbnailToken;
using editor::MakeAssetThumbnailKey;
using editor::ShellExtensions;
using editor::ShellExtensionToken;

inline constexpr uint64 AxleId = 3300;
inline constexpr uint64 WheelId = 3301;
inline constexpr uint64 CartId = 3302;
inline constexpr uint64 InnerId = 3303;
inline constexpr uint64 OuterId = 3304;
inline constexpr uint64 FirstExtraId = 3400;
inline constexpr int32 JobWidth = 8;
inline constexpr int32 JobHeight = 4;

// 키와 그림을 메모리에 두는 저장소다. 읽기는 finishReads를 켜야 끝난다.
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
    // 참이면 픽셀을 직접 채우는 일감을 만든다.
    bool paintsPixels = false;
    uint32 painted = 0;
    ErrorCode paintError = ErrorCode::None;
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

// 렌더 타깃 없이 픽셀을 채우는 일감이다.
class FakePixelJob final : public AssetThumbnailPixelJob {
public:
    explicit FakePixelJob(JobControl& control) noexcept : control_(control) {
    }

    Result<bool> Prepare(IntVec2& size) noexcept override {
        size = IntVec2(JobWidth, JobHeight);
        return Result<bool>::Success(control_.isReady);
    }

    Result<void> Paint(raster::RasterImage& image) noexcept override {
        CHECK(image.format == raster::PixelFormat::RGBA8);
        CHECK(image.pixels.Size() == static_cast<usize>(JobWidth * JobHeight) * 4);
        ++control_.painted;
        return control_.paintError == ErrorCode::None ? Result<void>::Success()
                                                      : Result<void>::Failure(control_.paintError);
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
        return StartService();
    }

    // 서비스를 새로 만든다. 저장소는 그대로다(에디터를 다시 띄운 것과 같다).
    bool StartService() noexcept {
        service.Reset();
        auto made = UniquePtr<AssetThumbnailService>::TryMake(
            env.allocator, env.allocator,
            AssetThumbnailService::Sources{
                .index = Index(),
                .kinds = kinds,
                .extensions = extensions,
                .renderer = renderer,
                .store = store,
                .makeTarget = MakeTarget(),
                .releaseTarget = ReleaseTarget(),
                .packages = &scene.session.Packages(),
                .canPaint = AssetThumbnailService::PaintGate::CreateLambda(
                    [this]() noexcept { return isGateOpen; }),
                .editVersion = AssetThumbnailService::EditVersion::CreateLambda(
                    [this](AssetId asset) noexcept {
                        return asset == edited ? editVersion : uint64{0};
                    }),
                .editRevision = AssetThumbnailService::EditRevision::CreateLambda(
                    [this]() noexcept { return editRevision; })});
        if (!made) {
            return false;
        }

        service = Move(made.Value());
        return true;
    }

    AssetThumbnailService::TargetMaker MakeTarget() noexcept {
        return AssetThumbnailService::TargetMaker::CreateLambda(
            [this](uint32 width, uint32 height) noexcept {
                return renderer.CreateRenderTarget(width, height, ui::UiTextureSampling::Image);
            });
    }

    AssetThumbnailService::TargetRelease ReleaseTarget() noexcept {
        return AssetThumbnailService::TargetRelease::CreateLambda(
            [this](ui::UiTextureId target) noexcept { renderer.ReleaseTexture(target); });
    }

    editor::AssetThumbnailExtension Extension(uint32 version = 1) noexcept {
        return {.make = AssetThumbnailMaker::CreateLambda(
                    [this](const AssetThumbnailArgs& args) noexcept {
                        using Made = Result<UniquePtr<AssetThumbnailJob>>;
                        CHECK(jobs.made.TryPushBack(args.asset));
                        if (jobs.paintsPixels) {
                            auto pixels = UniquePtr<FakePixelJob>::TryMake(args.allocator, jobs);
                            return pixels ? Made::Success(
                                                UniquePtr<AssetThumbnailJob>(Move(pixels.Value())))
                                          : Made::Failure(pixels.Error());
                        }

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

    // target을 Soft로 가리키는 에셋을 text에 만들어 저장한다.
    bool CreateSoftLink(StringView text, uint64 id, uint64 target) noexcept {
        auto path = ParseLogicalPath(env.allocator, text);
        auto scope = scene.session.BeginWrite();
        EditorPackageSet& set = scene.session.Packages();
        if (!path || !scope || !set.Create(path.Value(), TestAssetType(), FixedId(id))) {
            return false;
        }

        auto* asset = Pointer<TestAsset>(set.Registry(), RepresentativeOf(set, id));
        return asset != nullptr && asset->soft.TryAssign(FixedId(target), {}) &&
               set.MarkDirty(FixedId(id)) &&
               set.Save(FixedId(id), scope.Value().Lock(), EditorSaveOptions{});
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

    // Cart가 target을 가리키게 고치고 저장하지 않는다.
    bool Relink(uint64 target) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        const ObjectHandle cart = RepresentativeOf(set, CartId);
        auto* link = Pointer<EditableLinkAsset>(set.Registry(), cart);
        return link != nullptr &&
               set.Registry().SetReference(set.Access(), cart, link->target,
                                           RepresentativeOf(set, target)) &&
               set.MarkDirty(FixedId(CartId));
    }

    // id의 새 편집본이 화면에 나왔다.
    void Edit(uint64 id) noexcept {
        edited = FixedId(id);
        ++editVersion;
        ++editRevision;
    }

    // 저장된 모습으로 돌아갔다.
    void Unedit() noexcept {
        edited = AssetId{};
        ++editRevision;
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
            service->Tick(now);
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
    // 편집본이 있는 에셋과 그 번호다(Edit·Unedit로 바꾼다).
    AssetId edited;
    uint64 editVersion = 0;
    uint64 editRevision = 0;
    bool isGateOpen = true;
    // 서비스에 주는 시각(초)이다. 시험이 올린다.
    double now = 0.0;
    ShellExtensionToken token;
    UniquePtr<AssetThumbnailService> service;
};

} // namespace asset_thumbnail_test

#endif
