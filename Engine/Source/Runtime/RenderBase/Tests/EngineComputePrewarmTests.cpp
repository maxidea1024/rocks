#include "CapturedLogs.h"
#include "PipelineCacheBench.h"

#include <Platform/Sync.h>
#include <RenderBase/EngineComputePrewarm.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/PipelineCreationLog.h>
#include <TestSupport/Test.h>

// 셰이더 집합의 엔진 compute를 모두 미리 청하는 것의 시험이다(Docs/Design/PipelinePrewarm 5b장).
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::testing::pipeline_cache;
using rocks::render::testing::RecordingDevice;
using rocks::render::testing::RegistryShaderSet;

namespace engine_compute_prewarm_tests_file {

ROCKS_SHADER_TYPE_NAME(PrewarmVertexName, "PrewarmTestVertex");
ROCKS_SHADER_TYPE_NAME(PrewarmFirstName, "PrewarmTestFirst");
ROCKS_SHADER_TYPE_NAME(PrewarmSecondName, "PrewarmTestSecond");
ROCKS_SHADER_TYPE_NAME(PrewarmWideName, "PrewarmTestWide");
ROCKS_SHADER_TYPE_NAME(PrewarmDebugName, "PrewarmTestDebug");

constexpr shader::ShaderTypeDesc MakeType(const shader::ShaderTypeName& name,
                                          uint32 stage) noexcept {
    return shader::MakeShaderTypeDesc(name, "/Engine/Private/PrewarmTest.rsf", "Main", stage,
                                      shader::ShaderTypeOwner::Engine);
}

constexpr shader::ShaderTypeDesc VertexDesc =
    MakeType(PrewarmVertexName, shader::ShaderStageVertex);
constexpr shader::ShaderTypeDesc FirstDesc = MakeType(PrewarmFirstName, shader::ShaderStageCompute);
constexpr shader::ShaderTypeDesc SecondDesc =
    MakeType(PrewarmSecondName, shader::ShaderStageCompute);
// 64비트 텍스처를 쓴다.
constexpr shader::ShaderTypeDesc WideDesc = MakeType(PrewarmWideName, shader::ShaderStageCompute);
constexpr shader::ShaderTypeDesc DebugDesc =
    shader::CreatedOnUse(MakeType(PrewarmDebugName, shader::ShaderStageCompute));

bool FillLayout(const shader::ShaderTypeDesc& type, shader::ShaderBindingLayout& layout) noexcept {
    if (type.nameHash != PrewarmWideName.hash) {
        return true;
    }

    shader::ShaderBindingResource output;
    output.kind = shader::ShaderResourceKind::StorageImage;
    output.shape = shader::ShaderResourceShape::Texture2D;
    output.component = shader::ShaderComponentType::Uint64;
    output.name = "Output";
    return layout.resources.TryPushBack(output).IsOk();
}

struct PrewarmBench {
    PrewarmBench() noexcept : device(Heap()), registry(Heap()), compiler(Heap(), device) {
        const shader::ShaderTypeDesc* const types[] = {&VertexDesc, &FirstDesc, &SecondDesc,
                                                       &WideDesc, &DebugDesc};
        ready = registry.Register(types) && registry.Freeze();
        settings.threads = 1;
        compiler.ApplySettings(settings);
    }

    ShaderSetDesc Desc(PipelineCreationLog* log = nullptr) noexcept {
        return RegistryShaderSet::Desc(Heap(), device, registry, log);
    }

    bool Open(ShaderSet& set, uint64 changedType = 0, uint64 materialBundle = 0) noexcept {
        Array<uint8> bytes(Heap());
        return RegistryShaderSet::BuildLibrary(Heap(), registry, bytes,
                                               materialBundle != 0
                                                   ? shader::ShaderLibraryKind::Project
                                                   : shader::ShaderLibraryKind::Engine,
                                               materialBundle, false, &FillLayout, 0,
                                               shader::ShaderRenderPathForwardPlus, changedType) &&
               set.OpenCooked(Move(bytes));
    }

    // 청한 것이 모두 끝날 때까지 기다린다.
    void Finish() const noexcept {
        while (compiler.UnfinishedCount() != 0) {
            platform::YieldThread();
        }
    }

    static bool Use(PipelineCache& cache, ShaderSet& set, uint64 type) noexcept {
        const auto entry = set.FindEntry(type);
        ComputePipelineRequest request;
        request.set = &set;
        request.computeEntry = entry ? entry.Value() : 0;
        return entry.IsOk() && cache.FindOrCreate(request).IsOk();
    }

    RecordingDevice device;
    shader::ShaderTypeRegistry registry;
    PipelinePrewarmSettings settings;
    PipelineCompiler compiler;
    bool ready = false;
};

// compute만, 집합마다 한 번 청한다. 장치가 지원하지 않는 것과 처음 쓸 때 만들겠다고 적은 것은
// 빠진다. 미리 만든 것을 쓰면 장치를 부르지 않는다.
TEST(EngineComputePrewarm_RequestsEachSetOnce) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    bench.device.MutableCaps().features.atomic64 = false;
    PipelineCreationLog log;
    ShaderSet set(bench.Desc(&log));
    REQUIRE(bench.Open(set));
    {
        PipelineCache cache(Heap(), bench.device, &bench.compiler);
        EngineComputePrewarm prewarm;
        prewarm.Follow(cache, &set);
        CHECK(prewarm.RequestedCount() == 2);
        bench.Finish();
        CHECK(bench.device.PipelineCreateCalls() == 2 && cache.Size() == 2);
        prewarm.Follow(cache, &set);
        bench.Finish();
        CHECK(bench.device.PipelineCreateCalls() == 2);

        CHECK(PrewarmBench::Use(cache, set, PrewarmFirstName.hash) &&
              PrewarmBench::Use(cache, set, PrewarmSecondName.hash));
        CHECK(cache.Hits() == 2 && cache.Misses() == 0);
        CHECK(bench.device.PipelineCreateCalls() == 2);
        CHECK(PrewarmBench::Use(cache, set, PrewarmDebugName.hash) && cache.Misses() == 1);
        CHECK(set.LeaseCount() == 0);
    }

    bench.compiler.Close();
    const PipelineCreationStats stats = log.Stats();
    CHECK(stats.created[static_cast<usize>(PipelineCreationCause::Prewarm)] == 2);
    CHECK(stats.Created() == 3 && stats.failed == 0);
}

// 64비트 텍스처를 쓰는 것은 그 기능이 있는 장치에서만 청한다.
TEST(EngineComputePrewarm_RequestsWhatTheDeviceSupports) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    const auto wide = set.FindEntry(PrewarmWideName.hash);
    REQUIRE(wide);
    bench.device.MutableCaps().features.atomic64 = false;
    CHECK(!set.EntryFeaturesSupported(wide.Value()));
    CHECK(set.DeviceShader(wide.Value()).Error() == ErrorCode::Unsupported);
    bench.device.MutableCaps().features.atomic64 = true;
    CHECK(set.EntryFeaturesSupported(wide.Value()));
    PipelineCache cache(Heap(), bench.device, &bench.compiler);
    EngineComputePrewarm prewarm;
    prewarm.Follow(cache, &set);
    CHECK(prewarm.RequestedCount() == 3);
    bench.Finish();
    CHECK(cache.Size() == 3);
}

// 타입 하나를 적으면 그것만 청한다.
TEST(EngineComputePrewarm_RequestsOneType) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCache cache(Heap(), bench.device, &bench.compiler);
    EngineComputePrewarm prewarm(PrewarmSecondName.hash);
    prewarm.Follow(cache, &set);
    CHECK(prewarm.RequestedCount() == 1);
    bench.Finish();
    CHECK(PrewarmBench::Use(cache, set, PrewarmSecondName.hash) && cache.Misses() == 0);
    CHECK(PrewarmBench::Use(cache, set, PrewarmFirstName.hash) && cache.Misses() == 1);
}

// 미리 만들기를 껐으면 청하지 않고 작업 스레드도 생기지 않는다. 나중에 켜면 그때 청한다. 컴파일러가
// 없는 캐시와 준비되지 않은 집합도 그대로 둔다.
TEST(EngineComputePrewarm_WaitsForTheSetting) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    bench.settings.enabled = false;
    bench.compiler.ApplySettings(bench.settings);
    ShaderSet set(bench.Desc());
    PipelineCache cache(Heap(), bench.device, &bench.compiler);
    EngineComputePrewarm prewarm;
    prewarm.Follow(cache, nullptr);
    prewarm.Follow(cache, &set);
    REQUIRE(bench.Open(set));
    prewarm.Follow(cache, &set);
    CHECK(prewarm.RequestedCount() == 0 && bench.compiler.ThreadCount() == 0);
    CHECK(bench.compiler.UnfinishedCount() == 0 && bench.device.PipelineCreateCalls() == 0);
    CHECK(PrewarmBench::Use(cache, set, PrewarmFirstName.hash) && cache.Misses() == 1);

    PipelineCache alone(Heap(), bench.device);
    EngineComputePrewarm other;
    other.Follow(alone, &set);
    CHECK(other.RequestedCount() == 0 && alone.Size() == 0);

    bench.settings.enabled = true;
    bench.compiler.ApplySettings(bench.settings);
    prewarm.Follow(cache, &set);
    CHECK(prewarm.RequestedCount() >= 2);
    bench.Finish();
    CHECK(PrewarmBench::Use(cache, set, PrewarmSecondName.hash) && cache.Misses() == 1);
}

// 머티리얼의 셰이더는 청하지 않는다.
TEST(EngineComputePrewarm_SkipsMaterials) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    ShaderSetDesc desc = bench.Desc();
    desc.library = shader::ShaderLibraryKind::Project;
    ShaderSet set(desc);
    REQUIRE(bench.Open(set, 0, 0x1234));
    REQUIRE(set.EntryCount() != 0 && set.ContainsBundle(0x1234));
    PipelineCache cache(Heap(), bench.device, &bench.compiler);
    EngineComputePrewarm prewarm;
    prewarm.Follow(cache, &set);
    CHECK(prewarm.RequestedCount() == 0 && bench.compiler.ThreadCount() == 0);
}

// 집합을 바꾸면 새 집합으로 다시 청하고, 코드가 같은 것은 다시 만들지 않는다.
TEST(EngineComputePrewarm_FollowsANewSet) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    bench.device.MutableCaps().features.atomic64 = false;
    ShaderSet first(bench.Desc());
    ShaderSet second(bench.Desc());
    REQUIRE(bench.Open(first) && bench.Open(second, PrewarmFirstName.hash));
    PipelineCache cache(Heap(), bench.device, &bench.compiler);
    EngineComputePrewarm prewarm;
    prewarm.Follow(cache, &first);
    bench.Finish();
    CHECK(bench.device.PipelineCreateCalls() == 2);
    cache.ReplaceSet(first, second);
    first.Retire();
    prewarm.Follow(cache, &second);
    CHECK(prewarm.RequestedCount() == 2);
    bench.Finish();
    CHECK(bench.device.PipelineCreateCalls() == 3 && cache.Size() == 2);
    CHECK(PrewarmBench::Use(cache, second, PrewarmFirstName.hash) &&
          PrewarmBench::Use(cache, second, PrewarmSecondName.hash) && cache.Misses() == 0);
}

// 청한 것이 끝나기 전에 집합을 바꿔도 새 집합의 것이 모두 만들어지고 옛 집합을 잡아 두지 않는다.
TEST(EngineComputePrewarm_ReplacesWhileMaking) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    bench.device.MutableCaps().features.atomic64 = false;
    const uint64 changes[] = {PrewarmFirstName.hash, PrewarmSecondName.hash};
    for (const uint64 changed : changes) {
        ShaderSet first(bench.Desc());
        ShaderSet second(bench.Desc());
        REQUIRE(bench.Open(first) && bench.Open(second, changed));
        PipelineCache cache(Heap(), bench.device, &bench.compiler);
        EngineComputePrewarm prewarm;
        platform::ManualResetEvent entered;
        platform::ManualResetEvent open;
        bench.device.HoldNextPipeline(entered, open);
        prewarm.Follow(cache, &first);
        (void)entered.Wait();
        CHECK(bench.compiler.QueuedCount() == 1 && bench.compiler.UnfinishedCount() == 2);
        cache.ReplaceSet(first, second);
        prewarm.Follow(cache, &second);
        open.Signal();
        bench.Finish();
        (void)cache.Collect();
        CHECK(PrewarmBench::Use(cache, second, PrewarmFirstName.hash) &&
              PrewarmBench::Use(cache, second, PrewarmSecondName.hash));
        CHECK(cache.Misses() == 0 && cache.Size() == 2);
        CHECK(first.LeaseCount() == 0 && second.LeaseCount() == 0);
    }
}

// 정한 스레드의 정한 순번 할당 하나를 실패시킨다. 작업 스레드의 할당은 세지 않는다.
class FailingAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (platform::CurrentThreadId() == thread_ && remaining_ != 0 && --remaining_ == 0) {
            failed_ = true;
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return inner_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    // 지금부터 이 스레드의 number번째(1부터) 할당이 실패한다. 0이면 실패하지 않는다.
    void FailAt(uint32 number) noexcept {
        remaining_ = number;
    }

    bool Failed() const noexcept {
        return failed_;
    }

private:
    SystemAllocator inner_;
    const uint64 thread_ = platform::CurrentThreadId();
    uint32 remaining_ = 0;
    bool failed_ = false;
};

// 청하는 동안 어느 할당이 실패해도 나머지는 청하고, 못 청한 것은 처음 쓸 때 만든다. 못 청한 것이
// 있으면 경고 한 줄을 남긴다. 집합을 붙잡고 남는 것은 없다.
TEST(EngineComputePrewarm_SurvivesFailedAllocations) {
    PrewarmBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    bool failed = true;
    uint32 skipped = 0;
    for (uint32 number = 1; failed; ++number) {
        REQUIRE(number < 200);
        render::testing::CapturedLogs captured;
        FailingAllocator allocator;
        {
            LogInstallScope installed(captured.logs);
            PipelineCache cache(allocator, bench.device, &bench.compiler);
            EngineComputePrewarm prewarm;
            allocator.FailAt(number);
            prewarm.Follow(cache, &set);
            allocator.FailAt(0);
            bench.Finish();
            CHECK(prewarm.RequestedCount() + 1 >= 2);
            CHECK(captured.CountAll(LogLevel::Warning) == (prewarm.RequestedCount() < 2 ? 1u : 0u));
            skipped += prewarm.RequestedCount() < 2 ? 1u : 0u;
            CHECK(PrewarmBench::Use(cache, set, PrewarmFirstName.hash));
            CHECK(PrewarmBench::Use(cache, set, PrewarmSecondName.hash));
        }

        CHECK(set.LeaseCount() == 0);
        failed = allocator.Failed();
    }

    CHECK(skipped != 0);
}

} // namespace engine_compute_prewarm_tests_file
