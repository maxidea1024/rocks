#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/SoundThumbnail.h"

#include <AssetRuntime/FilePackageBulkStore.h>
#include <AudioAssets/AudioAssetsTypes.h>
#include <AudioAssets/SoundClip.generated.h>
#include <AudioAssets/SoundClip.h>
#include <Base/Compiler.h>
#include <Core/Function.h>
#include <EditorFramework/Thumbnails/AssetThumbnailPixelJob.h>
#include <Object/NativeClass.h>
#include <RasterCodec/RasterDecode.h>
#include <Task/WorkerScheduler.h>
#include <TestSupport/Test.h>

// 소리 썸네일 일감의 시험이다(Docs/Design/RocksStrata 52.6절): 저장한 원본과 저장하지 않은 원본,
// 패키지를 다시 닫음, 원본이 없는 소리, 바뀐 파일, 끝나기 전에 버린 일감.
#if ROCKS_WITH_EDITOR_DATA

namespace sound_thumbnail_tests_file {

using namespace rocks;
using namespace rocks::editor_session_test;
using editor::AssetThumbnailArgs;
using editor::AssetThumbnailJob;
using editor::AssetThumbnailWork;
using editor::MakeSoundThumbnail;

namespace {

constexpr uint64 SoundId = 3600;
constexpr uint32 SoundFrames = 64;
constexpr uint32 SoundRate = 48000;
constexpr int32 SoundImageSize = 32;

// 소리 에셋 하나를 저장한 세션과, 맡긴 일을 시험이 고른 때에 돌리는 워커다.
struct SoundRig {
    SoundRig() noexcept
        : scene(env, "sound-thumbnail-project", "sound-thumbnail-engine"), workers(env.allocator) {
    }

    ~SoundRig() noexcept {
        CHECK(workers.Shutdown());
    }

    bool Prepare() noexcept {
        return env.Ready() && RegisterAudioAssetsTypes(env.modules) &&
               scene.Prepare(env, nullptr) && scene.Open(env) && CreateSound() &&
               workers.Start(WorkerSchedulerConfig{.workerCount = 1});
    }

    // 최대 크기의 소리를 만들어 저장하고 닫는다.
    bool CreateSound() noexcept {
        auto path = ParseLogicalPath(env.allocator, "/Game/Tone");
        auto scope = scene.session.BeginWrite();
        EditorPackageSet& set = scene.session.Packages();
        return path && scope &&
               set.Create(path.Value(), ObjectTypeIdOf<SoundClip>(), FixedId(SoundId)) &&
               SetSource(-32768) &&
               set.Save(FixedId(SoundId), scope.Value().Lock(), EditorSaveOptions{}) &&
               set.Close(FixedId(SoundId));
    }

    // 열린 소리의 원본을 같은 값의 표본으로 바꾼다.
    bool SetSource(int16 sample) noexcept {
        EditorPackageSet& set = scene.session.Packages();
        const EditorPackageInfo* info = set.Find(FixedId(SoundId));
        auto* clip = Pointer<SoundClip>(set.Registry(), RepresentativeOf(set, SoundId));
        Array<uint8> bytes(env.allocator);
        for (uint32 frame = 0; frame < SoundFrames; ++frame) {
            const uint16 raw = static_cast<uint16>(sample);
            if (!bytes.TryPushBack(static_cast<uint8>(raw & 0xFF)) ||
                !bytes.TryPushBack(static_cast<uint8>(raw >> 8))) {
                return false;
            }
        }

        if (info == nullptr || clip == nullptr) {
            return false;
        }

        auto stored = info->store->AddUnsaved(Move(bytes));
        if (!stored) {
            return false;
        }

        clip->source.format = SoundSourceStorage::Int16;
        clip->source.bulk = stored.Value();
        clip->channelCount = 1;
        clip->sampleRate = SoundRate;
        clip->frameCount = SoundFrames;
        return set.MarkDirty(FixedId(SoundId)).IsOk();
    }

    AssetThumbnailArgs Args() noexcept {
        return {.allocator = env.allocator,
                .asset = FixedId(SoundId),
                .type = ObjectTypeIdOf<SoundClip>(),
                .packages = &scene.session.Packages(),
                .work = AssetThumbnailWork::CreateLambda(
                    [this](Function<void(WorkerTaskContext&)>&& body) noexcept {
                        return workers.Submit(Move(body));
                    }),
                .maxSize = SoundImageSize};
    }

    // 맡긴 일이 모두 끝날 때까지 기다린다.
    bool Finish() noexcept {
        return workers.Shutdown() && workers.Start(WorkerSchedulerConfig{.workerCount = 1});
    }

    // 소리를 그려 맨 위 가운데 픽셀의 밝기를 준다. 그리지 못하면 -1이다.
    int32 PaintTop() noexcept {
        auto job = MakeSoundThumbnail(Args());
        if (!job || !Finish()) {
            return -1;
        }

        IntVec2 size;
        auto ready = job.Value()->Prepare(size);
        if (!ready || !ready.Value() || size != IntVec2(SoundImageSize, SoundImageSize)) {
            return -1;
        }

        raster::RasterImage image(env.allocator);
        image.format = raster::PixelFormat::RGBA8;
        image.width = static_cast<uint32>(SoundImageSize);
        image.height = static_cast<uint32>(SoundImageSize);
        const usize bytes = static_cast<usize>(SoundImageSize) * SoundImageSize * 4;
        if (!image.pixels.TryResize(bytes) || !job.Value()->AsPixelJob()->Paint(image)) {
            return -1;
        }

        return image.pixels[static_cast<usize>(SoundImageSize / 2) * 4];
    }

    AssetEnv env;
    SessionScene scene;
    WorkerScheduler workers;
};

} // namespace

TEST(SoundThumbnail_PaintsSavedAndUnsavedSource) {
    SoundRig rig;
    REQUIRE(rig.Prepare());
    EditorPackageSet& set = rig.scene.session.Packages();
    CHECK(rig.PaintTop() == 255);
    // 그리려고 연 패키지는 남지 않는다.
    CHECK(set.Find(FixedId(SoundId)) == nullptr);

    // 열어 고친 것은 저장하지 않아도 그대로 보이고 닫지 않는다.
    REQUIRE(set.Open(FixedId(SoundId)));
    REQUIRE(rig.SetSource(0));
    CHECK(rig.PaintTop() == 0);
    CHECK(set.Find(FixedId(SoundId)) != nullptr);
}

TEST(SoundThumbnail_ReportsMissingAndChangedSource) {
    SoundRig rig;
    REQUIRE(rig.Prepare());
    EditorPackageSet& set = rig.scene.session.Packages();
    AssetThumbnailArgs unbound = rig.Args();
    unbound.packages = nullptr;
    CHECK(MakeSoundThumbnail(unbound).Error() == ErrorCode::NotReady);
    CHECK(MakeSoundThumbnail({.allocator = rig.env.allocator,
                              .asset = FixedId(SoundId),
                              .type = ObjectTypeIdOf<SoundClip>(),
                              .packages = &set,
                              .maxSize = SoundImageSize})
              .Error() == ErrorCode::NotReady);

    // 자리를 안 뒤 워커가 읽기 전에 파일이 사라졌다.
    const String path = rig.scene.ContentPath("Tone.rasset");
    AssetThumbnailArgs late = rig.Args();
    late.work =
        AssetThumbnailWork::CreateLambda([&](Function<void(WorkerTaskContext&)>&& body) noexcept {
            CHECK(
                platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()));
            return rig.workers.Submit(Move(body));
        });
    auto job = MakeSoundThumbnail(late);
    REQUIRE(job);
    REQUIRE(rig.Finish());
    IntVec2 size;
    CHECK(job.Value()->Prepare(size).Error() == ErrorCode::NotFound);
}

TEST(SoundThumbnail_SkipsSoundWithoutSource) {
    SoundRig rig;
    REQUIRE(rig.Prepare());
    EditorPackageSet& set = rig.scene.session.Packages();
    REQUIRE(set.Open(FixedId(SoundId)));
    auto* clip = Pointer<SoundClip>(set.Registry(), RepresentativeOf(set, SoundId));
    REQUIRE(clip != nullptr);
    clip->source = SoundClipSource{};
    CHECK(MakeSoundThumbnail(rig.Args()).Error() == ErrorCode::Unsupported);
}

// 끝나기 전에 버린 일감은 워커를 기다리지 않는다. 일의 재료는 워커가 놓을 때까지 남는다.
TEST(SoundThumbnail_DropsUnfinishedJob) {
    SoundRig rig;
    REQUIRE(rig.Prepare());
    AssetThumbnailArgs args = rig.Args();
    WorkerScheduler idle(rig.env.allocator);
    REQUIRE(idle.Start(WorkerSchedulerConfig{.workerCount = 1}));
    auto gate = idle.TryCreateEvent();
    REQUIRE(gate);
    args.work =
        AssetThumbnailWork::CreateLambda([&](Function<void(WorkerTaskContext&)>&& body) noexcept {
            return idle.Submit(Move(body), Span<const WorkerTaskHandle>(&gate.Value().Handle(), 1));
        });
    {
        auto job = MakeSoundThumbnail(args);
        REQUIRE(job);
        IntVec2 size;
        auto waiting = job.Value()->Prepare(size);
        REQUIRE(waiting);
        CHECK(!waiting.Value());
    }

    CHECK(gate.Value().TryTrigger());
    CHECK(idle.Shutdown());
}

} // namespace sound_thumbnail_tests_file

#endif
