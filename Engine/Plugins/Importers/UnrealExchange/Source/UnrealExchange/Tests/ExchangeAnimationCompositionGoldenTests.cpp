#include "ExchangeImportTestSupport.h"

#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationTools/AnimationClipCook.h>
#include <AnimationTools/AnimationCompositionCook.h>
#include <AssetCommandlets/AssetCookCommandlet.h>
#include <AssetDatabase/AssetTypeSession.h>
#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/CookedManifest.h>
#include <AssetRuntime/CookedPackageIo.h>
#include <Core/FileRead.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Platform/AsyncFile.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>

// golden 묶음(Tests/Bundles/Golden.rxbundle)의 AnimMontage
// 시험이다(Docs/Design/UnrealExchange 21.7절 ACM9d): UE에서 만든 AnimMontage를 스켈레톤·클립·블렌드
// 커브와 함께 임포트 → 재임포트 → 쿠킹 → 로드한 뒤, 재생 자료의 시간별 클립 위치를 UE가 잰
// 값(FAnimSegment::GetAnimationData)과 비교한다.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_animation_composition_golden_tests_file {

namespace {

constexpr StringView CompositionSourcePath = "/Game/RxGolden/AM_Golden.AM_Golden";
constexpr StringView CompositionAsset = "/Game/Unreal/Game/RxGolden/AM_Golden";
// 셰이더 없는 시험 대상 프로필이다(쿠킹이 셰이더 라이브러리 단계를 부르지 않는다).
constexpr StringView CookProfile = "AnimationCompositionGolden";
constexpr StringView CookProfileArgument = "--profile=AnimationCompositionGolden";
constexpr usize ManifestMaxBytes = 1024 * 1024;
constexpr ContextId ManagerContext{0x4d4f4e5441474547ull, 1};
constexpr const char* LoadSite = "animation-composition-golden-test";
// float으로 적힌 두 엔진의 시간을 견주는 허용 오차(초)다.
constexpr double TimeTolerance = 1.0e-4;

// UE가 잰 위치 하나다(make_golden_content.py content의 로그 "RXGOLDEN position <슬롯> <시간>
// <세그먼트> <클립 시간>"). golden을 다시 만들어도 AnimMontage와 클립 길이가 같으면 그대로다.
struct UnrealPosition {
    uint32 track;
    float time;
    uint32 segment;
    double clipSeconds;
};

constexpr const char* TrackSlots[] = {"DefaultSlot", "RxUpperBody"};

constexpr UnrealPosition UnrealPositions[] = {
    {0, 0.0625f, 0, 0.0625},
    {0, 0.1875f, 0, 0.1875},
    {0, 0.3125f, 0, 0.3125},
    {0, 0.4375f, 0, 0.4375},
    {0, 0.5625f, 0, 0.5625},
    {0, 0.6875f, 0, 0.6875},
    {0, 0.8125f, 0, 0.8125},
    {0, 0.9375f, 0, 0.9375},
    {0, 1.0625f, 0, 0.0625},
    {0, 1.1875f, 0, 0.1875},
    {0, 1.3125f, 0, 0.3125},
    {0, 1.4375f, 0, 0.4375},
    {0, 1.5625f, 0, 0.5625},
    {0, 1.6875f, 0, 0.6875},
    {0, 1.8125f, 0, 0.8125},
    {0, 1.9375f, 0, 0.9375},
    {0, 2.0625f, 1, 0.4375},
    {0, 2.1875f, 1, 0.3125},
    {0, 2.3125f, 1, 0.1875},
    {0, 2.4375f, 1, 0.0625},
    {1, 0.0250000004f, 0, 0.0250000004},
    {1, 0.075000003f, 0, 0.075000003},
    {1, 0.125f, 0, 0.125},
    {1, 0.174999997f, 0, 0.174999997},
    {1, 0.224999994f, 0, 0.224999994},
    {1, 0.275000006f, 0, 0.275000006},
    {1, 0.324999988f, 0, 0.324999988},
    {1, 0.375f, 0, 0.375},
    {1, 0.425000012f, 0, 0.425000012},
    {1, 0.474999994f, 0, 0.474999994},
    {1, 0.524999976f, 0, 0.524999976},
    {1, 0.574999988f, 0, 0.574999988},
    {1, 0.625f, 0, 0.625},
    {1, 0.675000012f, 0, 0.675000012},
    {1, 0.725000024f, 0, 0.725000024},
    {1, 0.774999976f, 0, 0.774999976},
    {1, 0.824999988f, 0, 0.824999988},
    {1, 0.875f, 0, 0.875},
    {1, 0.925000012f, 0, 0.925000012},
    {1, 0.975000024f, 0, 0.975000024},
};

// 클립과 컴포지션 쿠킹 처리기다.
struct CompositionCook {
    static Result<void> Register(void* state, CookProcessorTable& table) noexcept {
        CompositionCook& cook = *static_cast<CompositionCook*>(state);
        if (auto clip = RegisterAnimationClipCookProcessors(&cook.clip, table); !clip) {
            return clip;
        }

        return RegisterAnimationCompositionCookProcessor(&cook.composition, table);
    }

    AnimationClipCookProcessor clip;
    AnimationCompositionCookProcessor composition;
};

// scene의 쿠킹 결과를 읽는 AssetManager다. asset-load-cooked 명령과 같은 구성이다.
struct CookedAssets {
    explicit CookedAssets(Allocator& allocator) noexcept
        : allocator(allocator), types(allocator, test::ProcessModules()), root(allocator),
          io(allocator, files), scheduler(allocator), worker(scheduler, allocator) {
    }

    ~CookedAssets() {
        if (manager) {
            CHECK(manager->Shutdown().IsOk());
            manager.Reset();
        }

        if (schedulerStarted) {
            CHECK(scheduler.Shutdown().IsOk());
        }

        if (filesStarted) {
            (void)files.Shutdown();
        }
    }

    bool Start(const Scene& scene) noexcept {
        StringBuilder<1024> path(allocator);
        Array<uint8> bytes(allocator);
        bool existed = false;
        if (!types.Start() ||
            !root.TryAppendFormat("{}/Saved/Cooked/{}", scene.root.Root(), CookProfile) ||
            !path.TryAppendFormat("{}/{}", root.View(), CookedManifestFileName) ||
            !ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ManifestMaxBytes, bytes,
                           existed) ||
            !existed) {
            return false;
        }

        auto read = ReadCookedManifest(allocator, bytes.View());
        if (!read) {
            return false;
        }

        manifest = Move(read.Value());
        filesStarted = static_cast<bool>(files.Start(platform::DefaultAsyncIoBackend(), 1));
        WorkerSchedulerConfig workers;
        workers.workerCount = 1;
        schedulerStarted = filesStarted && scheduler.Start(workers).IsOk();
        if (!schedulerStarted) {
            return false;
        }

        AssetManagerConfig config;
        config.loader.allocator = &allocator;
        config.loader.types = &types.Types();
        config.loader.manifest = &*manifest;
        config.loader.cookedRoot = root.View();
        config.loader.runtimeProfile = CookProfile;
        config.loader.io = &io;
        config.loader.worker = &worker;
        config.registryContext = ManagerContext;
        config.registryOptions.names = &types.Names();
        auto created = UniquePtr<AssetManager>::TryMake(allocator, config);
        if (!created) {
            return false;
        }

        manager = Move(created.Value());
        return manager->Initialize().IsOk();
    }

    Allocator& allocator;
    AssetTypeSession types;
    StringBuilder<512> root;
    Optional<CookedManifest> manifest;
    platform::AsyncIoContext files;
    AsyncCookedPackageIo io;
    WorkerScheduler scheduler;
    WorkerSchedulerLoaderWorker worker;
    UniquePtr<AssetManager> manager;
    bool filesStarted = false;
    bool schedulerStarted = false;
};

bool Close(double left, double right) noexcept {
    return math::Abs(left - right) <= TimeTolerance;
}

// 설정, 섹션, 이벤트가 URocksExportGoldenLibrary::FillMontage와 같은지다.
void CheckSettings(NamePool& names, const AnimationCompositionData& data) {
    const auto is = [&names](Name value, StringView text) noexcept {
        const auto name = names.TryIntern(text);
        return name && value == name.Value();
    };
    CHECK(data.rateScale == 1.5f && Close(data.blendOutTriggerTime, 0.2) && data.autoBlendOut);
    CHECK(Close(data.blendIn.time, 0.1) && data.blendIn.easing == BlendEasing::Custom &&
          data.blendIn.mode == CompositionBlendMode::Standard &&
          is(data.blendIn.boneProfile, "RxFast") && data.blendIn.customCurve.KeyCount() == 3);
    CHECK(Close(data.blendOut.time, 0.3) && data.blendOut.easing == BlendEasing::CubicInOut &&
          data.blendOut.mode == CompositionBlendMode::Inertial &&
          is(data.blendOut.boneProfile, "RxSoft"));

    REQUIRE(data.sections.Size() == 3);
    CHECK(is(data.sections[0].name, "Start") && is(data.sections[0].nextSection, "Loop"));
    CHECK(is(data.sections[1].name, "Loop") && is(data.sections[1].nextSection, "Loop"));
    CHECK(is(data.sections[2].name, "End") && data.sections[2].nextSection.IsNone());

    REQUIRE(data.events.Size() == 2);
    CHECK(is(data.events[0].name, "RxHit") && !data.events[0].immediate);
    CHECK(is(data.events[1].name, "RxWindow") && data.events[1].immediate);
    REQUIRE(data.curves.Size() == 1);
    CHECK(is(data.curves[0].name, "RxCurve"));
}

} // namespace

TEST(UnrealExchange_GoldenAnimationComposition) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "acm9d-golden");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", CompositionSourcePath));
        const StringView run[] = {scene.bundle.View(), only.View(), scene.project.View()};
        // 스켈레톤, 클립, 블렌드 커브, AnimMontage다.
        const int32 imported = tool.Unreal(run);
        if (imported != 0 || !tool.Out("4 created, 0 reimported, 0 failed")) {
            tool.Print("asset-import-unreal");
        }

        CHECK(imported == 0 && tool.Out("4 created, 0 reimported, 0 failed"));
        CHECK(!tool.Error("AnimationCompositionNotPlayable"));
        const StringView info[] = {CompositionAsset, scene.project.View()};
        CHECK(tool.Info(info) == 0);
        String before(allocator);
        REQUIRE(Keep(tool, before));
        CHECK(tool.Unreal(run) == 0 && tool.Out("0 created, 4 reimported, 0 failed"));
        CHECK(tool.Info(info) == 0 && StringView(tool.captured.out.View()) == before.View());

        // 임시 엔진 디렉터리: 셰이더 없는 프로필과 빈 엔진 필수 목록(저장소 Engine/Saved를 건드리지
        // 않는다).
        Scene engine(allocator, "acm9d-engine");
        REQUIRE(
            engine.ready &&
            engine.WriteText("Config/TargetProfiles/AnimationCompositionGolden.json5", "{}\n") &&
            engine.WriteText("Config/EngineContent.json5", "{\"requiredAssets\": []}\n") &&
            scene.WriteText("Config/CookSettings.json5", "{\"alwaysCook\": [\"/Game/\"]}\n"));
        CompositionCook cook;
        tool.assets.engineDirectory = engine.root.Root();
        tool.assets.cookProcessors = {&CompositionCook::Register, &cook};
        const StringView cookArgs[] = {CookProfileArgument, scene.project.View()};
        const int32 cooked =
            tool.Call(&commandlet_host::RunAssetCookCommand, &tool.assets, cookArgs);
        if (cooked != 0) {
            tool.Print("asset-cook");
        }

        REQUIRE(cooked == 0);

        CookedAssets assets(allocator);
        REQUIRE(assets.Start(scene));
        AssetManager& manager = *assets.manager;
        const auto id = manager.FindByPath(CompositionAsset);
        REQUIRE(id);
        AssetRequest request;
        request.id = id.Value();
        auto lease = manager.LoadBlocking(request, LoadSite);
        REQUIRE(lease);

        AnimationCompositionData data(allocator);
        bool read = false;
        const Result<void> opened = manager.With(lease.Value(), [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = manager.Registry();
            auto borrow = registry.Resolve<AnimationComposition>(registry.OwnerAccess(), object);
            if (!borrow) {
                return;
            }

            auto composition = borrow.Value().Get();
            read = composition &&
                   ValidateAnimationComposition(registry, registry.OwnerAccess(),
                                                *composition.Value()) &&
                   ReadAnimationCompositionData(registry, registry.OwnerAccess(),
                                                *composition.Value(), data);
        });
        REQUIRE(opened && read);
        CheckSettings(assets.types.Names(), data);

        constexpr usize TrackCount = sizeof(TrackSlots) / sizeof(TrackSlots[0]);
        REQUIRE(data.tracks.Size() == TrackCount);
        for (usize index = 0; index < TrackCount; ++index) {
            const auto slot = assets.types.Names().TryIntern(TrackSlots[index]);
            CHECK(slot && data.tracks[index].slot == slot.Value());
        }

        for (const UnrealPosition& expected : UnrealPositions) {
            const auto found =
                FindAnimationCompositionClip(data.tracks[expected.track], expected.time, false);
            const bool same = found && found->segment == expected.segment &&
                              Close(found->seconds, expected.clipSeconds);
            if (!same) {
                printf("  %s %.6f: segment %u at %.6f, expected %u at %.6f\n",
                       TrackSlots[expected.track], static_cast<double>(expected.time),
                       found ? found->segment : 0u, found ? found->seconds : -1.0, expected.segment,
                       expected.clipSeconds);
            }

            CHECK(same);
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_animation_composition_golden_tests_file
