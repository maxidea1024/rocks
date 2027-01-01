#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetIndexCache.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageTags.h>
#include <AssetRuntime/PackageWriter.h>
#include <AssetTestFixtures/AssetTestFixtures.module.generated.h>
#include <AssetTestFixtures/TestAssets.generated.h>
#include <AssetTestFixtures/TestAssets.h>
#include <Core/Algorithms.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Launch/EntryPoint.h>
#include <Object/ModuleRegistration.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Thread.h>
#include <Task/WorkerScheduler.h>

#include <stdio.h>

// 색인 검색 측정 도구다(Docs/Design/AssetSystem 7.1절 16 A2d2 — 제품 밖). 합성
// 프로젝트(fixture TestAsset 패키지 count개, 태그 둘, 중첩 디렉터리 25개)를 처음 한 번 만들고
// Rebuild를 직렬· 병렬(worker 수별)·캐시 재사용으로 rounds번 재 중앙값을 보고한다. 첫 round는 OS
// 파일 캐시를 데우므로 중앙값은 따뜻한 캐시 기준이다(차가운 디스크는 재부팅 뒤 첫 실행으로 따로
// 잰다). 끝에 저장과 삭제가 색인에 내는 비용을 잰다: 파일 하나 고치기, 파일 BatchFiles개를 한 번에
// 고치기, 한 에셋을 가리키는 에셋 찾기(가리키는 것이 없는 에셋 — 삭제가 늘 하는 일이다). 이어서
// 에셋 서비스로 새 에셋 ServiceAssets개를 하나씩 저장하고 하나씩 지워 한 번의 시간을 잰다(끝나면
// 프로젝트는 처음과 같다).
//
// 합성 패키지는 첫 에셋을 Build 의존으로 가리킨다(의존의 합이 에셋 수와 같다). flat이면 모든
// 에셋을 한 폴더에 둔다(HLOD 굽기의 모양 — 7.1절 34). 배치와 count는 만들 때 정해지므로 바꾸려면
// 다른 디렉터리를 쓴다.
//
// 사용: AssetIndexBench <프로젝트 디렉터리> [count(기본 50000)] [rounds(기본 5)] [flat]
// Release로 빌드해 같은 기기에서 비교한다:
//   dotnet msbuild Rocks.proj -t:Build -p:RocksTarget=AssetIndexBench -p:Configuration=Release
namespace {

using namespace rocks;
using asset_fixture::TestAsset;

constexpr uint64 DefaultCount = 50000;
constexpr uint64 MaxCount = 1000000;
constexpr uint32 DefaultRounds = 5;
constexpr uint32 MaxRounds = 50;
constexpr usize DirectoryFanout = 5;
// 한 번에 고치는 파일 수다.
constexpr uint64 BatchFiles = 1000;
// 서비스로 저장하고 지우는 에셋 수다.
constexpr uint32 ServiceAssets = 50;
constexpr EngineVersion BenchEngineVersion{1, 0, 0};
constexpr uint64 BenchIdHigh = 0xbe9c0000a55e7000ull;

PackageReadOptions ReadOptions() noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    options.engineVersion = BenchEngineVersion;
    return options;
}

bool ParseCount(StringView text, uint64 maximum, uint64& out) noexcept {
    uint64 value = 0;
    if (text.IsEmpty()) {
        return false;
    }

    for (char digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }

        value = value * 10 + static_cast<uint64>(digit - '0');
        if (value > maximum) {
            return false;
        }
    }

    out = value;
    return value != 0;
}

bool WriteFile(StringView path, Span<const uint8> bytes) noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    usize slash = path.ByteCount();
    while (slash > 0 && path.Data()[slash - 1] != '/') {
        --slash;
    }

    if (!platform::MakeDirectoryTree(files, path.Data(), slash - 1)) {
        return false;
    }

    platform::File file;
    if (!file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::CreateAlways)) {
        return false;
    }

    const bool written = static_cast<bool>(file.WriteAll(bytes.Data(), bytes.Size()).status);
    return static_cast<bool>(file.Close()) && written;
}

// at번째 패키지의 Content 상대 이름을 out에 쓴다.
bool AssetFileName(uint64 at, bool flat, String& out) noexcept {
    char relative[96] = {};
    if (flat) {
        (void)snprintf(relative, sizeof(relative), "Bench/Asset%llu.rasset",
                       static_cast<unsigned long long>(at));
        return static_cast<bool>(out.TryAssign(StringView(relative)));
    }

    (void)snprintf(relative, sizeof(relative), "Bench%llu/Group%llu/Asset%llu.rasset",
                   static_cast<unsigned long long>(at % DirectoryFanout),
                   static_cast<unsigned long long>((at / DirectoryFanout) % DirectoryFanout),
                   static_cast<unsigned long long>(at));
    return static_cast<bool>(out.TryAssign(StringView(relative)));
}

// Content 아래 패키지 count개를 쓴다(타입 등록·Registry는 여기서만 쓴다).
bool Generate(Allocator& allocator, StringView content, uint64 count, bool flat) noexcept {
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    NamePool names(allocator);
    if (!RegisterAssetRuntimeTypes(modules) ||
        !generated::AssetTestFixtures::RegisterModuleTypes(modules) || !names.Initialize()) {
        fprintf(stderr, "cannot register the fixture types\n");
        return false;
    }

    RegistryOptions options;
    options.names = &names;
    options.policy.packageNativeType = NativeTypeKey<Package>();
    options.policy.rejectWorldOnly = true;
    auto registry = UniquePtr<ObjectRegistry>::TryMake(allocator, allocator, types,
                                                       ContextId{0x42454e4348ull, 1}, options);
    if (!registry) {
        return false;
    }

    const PackageTagInput tagInput[] = {{"Kind", "Bench"}, {"Tier", "Common"}};
    auto tags = WritePackageTags(allocator, tagInput);
    if (!tags) {
        return false;
    }

    PackageDependencyEntry shared;
    shared.asset = AssetId{Guid{BenchIdHigh, 1}};
    shared.kind = PackageDependencyKind::Build;
    ObjectRegistry& objects = *registry.Value();
    const ObjectAccessContext access = objects.OwnerAccess();
    bool ok = true;
    for (uint64 at = 0; at < count && ok; ++at) {
        auto package =
            NewPackage(objects, access, AssetId{Guid{BenchIdHigh, at + 1}}, PackageKind::Editor);
        ok = static_cast<bool>(package) &&
             objects
                 .NewObject<TestAsset>(access, GeneratedType<TestAsset>::Id(),
                                       package.Value().Handle(), "")
                 .IsOk();
        if (!ok) {
            break;
        }

        PackageWriteOptions write;
        write.kind = PackageKind::Editor;
        write.engineVersion = BenchEngineVersion;
        write.tags = tags.Value().View();
        if (at != 0) {
            write.extraDependencies = Span<const PackageDependencyEntry>(&shared, 1);
        }

        MemoryPackageSink sink(allocator);
        ok = static_cast<bool>(
            WritePackage(allocator, objects, access, package.Value().Handle(), write, sink));
        if (!ok) {
            break;
        }

        const Array<uint8> bytes = sink.Take();
        String relative(allocator);
        String path(allocator);
        ok = AssetFileName(at, flat, relative) && path.TryAppend(content) && path.TryAppend("/") &&
             path.TryAppend(relative.View()) && WriteFile(path.View(), bytes.View());
    }

    registry.Value().Reset();
    (void)names.Shutdown();
    (void)modules.Unregister();
    return ok;
}

double Seconds(uint64 ticks) noexcept {
    return static_cast<double>(ticks) / static_cast<double>(platform::MonotonicTickFrequency());
}

// rounds번 잰 시간(초)의 중앙값이다. 첫 round(OS 파일 캐시 데우기)도 포함한 최솟값·최댓값을 함께
// 보고한다.
template <typename Run>
bool Measure(const char* label, uint32 rounds, Run&& run) noexcept {
    double samples[MaxRounds] = {};
    usize count = 0;
    for (uint32 round = 0; round < rounds; ++round) {
        const uint64 start = platform::MonotonicTicks();
        if (!run()) {
            fprintf(stderr, "%s: failed\n", label);
            return false;
        }

        samples[count++] = Seconds(platform::MonotonicTicks() - start);
    }

    algo::Sort(Span<double>(samples, count));
    printf("%-22s median %9.4f s  min %9.4f s  max %9.4f s\n", label, samples[count / 2],
           samples[0], samples[count - 1]);
    return true;
}

// 저장과 삭제가 색인에 내는 비용이다. index는 packages개를 담은 색인이다.
bool MeasureUpdates(Allocator& allocator, platform::FileSystem& files, AssetIndex& index,
                    uint32 rounds, bool flat) noexcept {
    const uint64 packages = index.Count();
    const uint64 batch = packages < BatchFiles ? packages : BatchFiles;
    Array<String> names(allocator);
    Array<StringView> views(allocator);
    if (!names.TryReserve(static_cast<usize>(batch)) ||
        !views.TryReserve(static_cast<usize>(batch))) {
        return false;
    }

    for (uint64 at = 0; at < batch; ++at) {
        // 색인 전체에 고르게 퍼진 파일이다.
        String name(allocator);
        if (!AssetFileName(at * (packages / batch), flat, name) || !names.TryPushBack(Move(name))) {
            return false;
        }
    }

    for (const String& name : names) {
        (void)views.TryPushBack(name.View());
    }

    char label[48] = {};
    (void)snprintf(label, sizeof(label), "refresh %zu at once", views.Size());
    return Measure("refresh 1 file", rounds,
                   [&]() noexcept {
                       return static_cast<bool>(
                           index.Refresh(files, AssetMount::Game, views[0], ReadOptions()));
                   }) &&
           Measure(label, rounds,
                   [&]() noexcept {
                       AssetIndexRefreshPaths paths;
                       paths.files = views.View();
                       return static_cast<bool>(index.RefreshPaths(files, paths, ReadOptions()));
                   }) &&
           Measure("find referencers", rounds, [&]() noexcept {
               Array<const AssetIndexEntry*> found(allocator);
               return static_cast<bool>(
                   index.Referencers(AssetId{Guid{BenchIdHigh, 2}}, AllDependencyKinds, found));
           });
}

// 이름이 모두 다른 새 에셋의 논리 경로를 out에 쓴다.
bool NewAssetPath(uint32 at, bool flat, String& out) noexcept {
    char path[96] = {};
    (void)snprintf(path, sizeof(path), flat ? "/Game/Bench/New%u" : "/Game/Bench0/Group0/New%u",
                   at);
    return static_cast<bool>(out.TryAssign(StringView(path)));
}

// 서비스의 저장 한 번과 삭제 한 번의 시간이다. 만든 에셋은 모두 지운다.
bool MeasureService(Allocator& allocator, platform::FileSystem& files, const ProjectLayout& layout,
                    bool flat) noexcept {
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    NamePool names(allocator);
    if (!RegisterAssetRuntimeTypes(modules) ||
        !generated::AssetTestFixtures::RegisterModuleTypes(modules) || !names.Initialize()) {
        fprintf(stderr, "cannot register the fixture types\n");
        return false;
    }

    bool ok = false;
    {
        AssetTypeHookTable hooks(allocator, types);
        AssetDatabaseLock lock;
        AssetServiceConfig config;
        config.packages.types = &types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.writeEngineVersion = BenchEngineVersion;
        config.packages.read = ReadOptions();
        config.packages.registryContext = ContextId{0x42454e4348ull, 2};
        config.packages.registryOptions.names = &names;
        AssetService service(allocator, layout, config);
        ok = lock.Acquire(layout, 0) && service.Initialize();
        if (!ok) {
            fprintf(stderr, "cannot open the project\n");
        }

        uint32 next = 0;
        ok = ok && Measure("save 1 new asset", ServiceAssets, [&]() noexcept {
                 String text(allocator);
                 if (!NewAssetPath(next++, flat, text)) {
                     return false;
                 }

                 auto path = ParseLogicalPath(allocator, text.View());
                 const AssetId id{Guid{BenchIdHigh + 1, next}};
                 return path &&
                        service.Packages().Create(path.Value(), GeneratedType<TestAsset>::Id(),
                                                  id) &&
                        service.Packages().Save(id, lock, EditorSaveOptions{}) &&
                        service.Packages().Close(id);
             });
        next = 0;
        ok = ok && Measure("delete 1 asset", ServiceAssets, [&]() noexcept {
                 String text(allocator);
                 AssetDeleteResult result(allocator);
                 return NewAssetPath(next++, flat, text) &&
                        service.Delete(lock, text.View(), false, result);
             });
        ok = ok && Measure("write the cache", 1,
                           [&]() noexcept { return static_cast<bool>(service.FlushCache(lock)); });
    }

    (void)names.Shutdown();
    (void)modules.Unregister();
    return ok;
}

int RunMain(launch::ApplicationContext& context) noexcept {
    const Span<const StringView> arguments = context.Arguments();
    uint64 count = DefaultCount;
    uint64 rounds = DefaultRounds;
    if (arguments.IsEmpty() || arguments.Size() > 4 ||
        (arguments.Size() >= 2 && !ParseCount(arguments[1], MaxCount, count)) ||
        (arguments.Size() >= 3 && !ParseCount(arguments[2], MaxRounds, rounds)) ||
        (arguments.Size() == 4 && arguments[3] != StringView("flat"))) {
        fprintf(stderr,
                "usage: AssetIndexBench <project directory> [count (1-%llu)] [rounds "
                "(1-%u)] [flat]\n",
                static_cast<unsigned long long>(MaxCount), MaxRounds);
        return 2;
    }

    const bool flat = arguments.Size() == 4;
    SystemAllocator allocator;
    ProjectLayout layout(allocator);
    if (!platform::MakeDirectoryTree(platform::PhysicalFileSystem(), arguments[0].Data(),
                                     arguments[0].ByteCount()) ||
        !layout.Initialize(arguments[0], StringView())) {
        fprintf(stderr, "cannot use the project directory\n");
        return 1;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    const StringView content = layout.ContentDirectory(AssetMount::Game);
    bool exists = false;
    if (!files.FileExists(content.Data(), content.ByteCount(), exists) || !exists) {
        printf("generating %llu packages...\n", static_cast<unsigned long long>(count));
        const uint64 start = platform::MonotonicTicks();
        if (!Generate(allocator, content, count, flat)) {
            fprintf(stderr, "cannot generate the project\n");
            return 1;
        }

        printf("generated in %.1f s\n", Seconds(platform::MonotonicTicks() - start));
    }

    AssetIndex probe(allocator, layout);
    if (!probe.Rebuild(files, ReadOptions())) {
        fprintf(stderr, "cannot index the project\n");
        return 1;
    }

    printf("%zu packages, %zu diagnostics, %u logical processors\n", probe.Count(),
           probe.Diagnostics().Size(), platform::LogicalProcessorCount());
    Array<uint8> cacheBytes(allocator);
    const AssetIndexCacheKey key = MakeAssetIndexCacheKey(ReadOptions());
    AssetIndexCache cache(allocator);
    if (!EncodeAssetIndexCache(probe, key, cacheBytes) || !cache.Parse(cacheBytes.View(), key)) {
        fprintf(stderr, "cannot build the cache\n");
        return 1;
    }

    const uint32 rounds32 = static_cast<uint32>(rounds);
    bool ok = Measure("serial", rounds32, [&]() noexcept {
        AssetIndex index(allocator, layout);
        return static_cast<bool>(index.Rebuild(files, ReadOptions()));
    });
    ok = ok && Measure("serial + cache", rounds32, [&]() noexcept {
             AssetIndex index(allocator, layout);
             return static_cast<bool>(index.Rebuild(files, ReadOptions(), &cache));
         });
    const uint32 processors = platform::LogicalProcessorCount();
    const uint32 helpers[] = {1, 3, 7, processors > 1 ? processors - 1 : 1};
    for (uint32 workers : helpers) {
        WorkerScheduler scheduler(allocator);
        WorkerSchedulerConfig config;
        config.workerCount = workers;
        if (!scheduler.Start(config)) {
            fprintf(stderr, "cannot start %u workers\n", workers);
            return 1;
        }

        char label[48] = {};
        (void)snprintf(label, sizeof(label), "parallel %u+1", workers);
        ok = ok && Measure(label, rounds32, [&]() noexcept {
                 AssetIndex index(allocator, layout, &scheduler);
                 return static_cast<bool>(index.Rebuild(files, ReadOptions()));
             });
        (void)snprintf(label, sizeof(label), "parallel %u+1 + cache", workers);
        ok = ok && Measure(label, rounds32, [&]() noexcept {
                 AssetIndex index(allocator, layout, &scheduler);
                 return static_cast<bool>(index.Rebuild(files, ReadOptions(), &cache));
             });
        (void)scheduler.Shutdown();
    }

    ok = ok && MeasureUpdates(allocator, files, probe, rounds32, flat);
    ok = ok && MeasureService(allocator, files, layout, flat);
    return ok ? 0 : 1;
}

const launch::ApplicationDescription& Describe() noexcept {
    static constexpr launch::ApplicationDescription Description{
        .name = "AssetIndexBench", .kind = launch::ApplicationKind::Tool, .run = &RunMain};
    return Description;
}

} // namespace

ROCKS_IMPLEMENT_APPLICATION(Describe)
