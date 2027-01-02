#include "../Private/PipelineStateTable.h"
#include "PipelineCacheBench.h"

#include <GraphicsTypes/PixelFormat.h>
#include <Platform/Atomics.h>
#include <Platform/Sync.h>
#include <Platform/Thread.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineCompiler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 등록한 파이프라인 상태의 시험이다(Docs/Design/Renderer 59.3절): 내용이 같은 것만 같은 번호,
// 부른 쪽 메모리를 가리키지 않기, 번호와 상태로 찾은 것이 같은 항목이기, 다른 캐시의 번호 거절,
// 여러 스레드의 등록.
using namespace rocks;
using namespace rocks::render;
using namespace rocks::render::testing::pipeline_cache;
using rocks::render::testing::RecordingDevice;

namespace pipeline_state_tests_file {

PipelineShaders ShadersOf(const GraphicsPipelineRequest& request) noexcept {
    return PipelineShaders{request.set, request.vertexEntry, request.pixelEntry, request.pixelSet};
}

// 내용이 같으면 같은 번호이고, 한 칸만 달라도 다른 번호다. 셰이더 칸과 compile은 내용이 아니다.
TEST(PipelineState_SameContentIsSameId) {
    CacheBench bench;
    PipelineCache cache(Heap(), bench.device);
    graphics::PipelineDesc state;
    state.bindings.bufferViews[0] = "Lights";
    const auto first = cache.AddState(state);
    REQUIRE(first);
    CHECK(first.Value().IsValid() && !PipelineStateId().IsValid());
    graphics::PipelineCompileContext context;
    graphics::PipelineDesc same = state;
    same.compile = &context;
    const auto again = cache.AddState(same);
    REQUIRE(again);
    CHECK(again.Value() == first.Value() && cache.StateCount() == 1);

    graphics::PipelineDesc changed[6] = {state, state, state, state, state, state};
    changed[0].colorFormats[0] = graphics::PixelFormat::RGBA16Float;
    changed[1].blend[0].enable = !state.blend[0].enable;
    changed[2].bindings.bufferViews[0] = "Lightz";
    // 글자가 같아도 자리가 다르면 다른 상태다.
    changed[3].bindings.bufferViews[0] = StringView();
    changed[3].bindings.bufferViews[1] = "Lights";
    changed[4].raster.depthBias = state.raster.depthBias + 1;
    changed[5].drawConstantBytes = state.drawConstantBytes + 16;
    PipelineStateId ids[6];
    for (usize index = 0; index < 6; ++index) {
        const auto added = cache.AddState(changed[index]);
        REQUIRE(added);
        ids[index] = added.Value();
        CHECK(!(ids[index] == first.Value()));
        for (usize other = 0; other < index; ++other) {
            CHECK(!(ids[index] == ids[other]));
        }
    }

    CHECK(cache.StateCount() == 7);
}

// 해시가 같아도 내용이 다르면 다른 상태다.
TEST(PipelineState_HashCollisionKeepsBoth) {
    constexpr uint64 SameHash = 7;
    PipelineStateTable table(Heap());
    graphics::PipelineDesc states[2];
    states[1].sampleCount = 4;
    const PipelineStateRecord* records[2] = {};
    for (usize index = 0; index < 2; ++index) {
        PipelineStateKey key(Heap());
        REQUIRE(BuildPipelineStateKey(states[index], key));
        key.hash = SameHash;
        const auto added = table.FindOrAdd(states[index], Move(key));
        REQUIRE(added);
        records[index] = added.Value();
    }

    CHECK(records[0] != records[1] && table.Size() == 2);
    CHECK(records[0]->State().sampleCount == 1 && records[1]->State().sampleCount == 4);
    for (usize index = 0; index < 2; ++index) {
        PipelineStateKey key(Heap());
        REQUIRE(BuildPipelineStateKey(states[index], key));
        key.hash = SameHash;
        const auto found = table.FindOrAdd(states[index], Move(key));
        REQUIRE(found);
        CHECK(found.Value() == records[index]);
    }

    CHECK(table.Size() == 2);
}

// 정점 배치와 이름은 베낀다. 부른 쪽이 덮어쓰거나 상태가 많이 늘어도 등록한 것은 그대로다.
TEST(PipelineState_OwnsItsContent) {
    PipelineStateTable table(Heap());
    graphics::VertexAttribute attributes[1] = {};
    graphics::VertexStream streams[1] = {};
    streams[0].stride = 16;
    char name[] = "First";
    graphics::PipelineCompileContext context;
    graphics::PipelineDesc state;
    state.layout = {Span<const graphics::VertexAttribute>(attributes),
                    Span<const graphics::VertexStream>(streams)};
    state.bindings.bufferViews[0] = StringView(name);
    state.compile = &context;
    const auto add = [&table](const graphics::PipelineDesc& desc) noexcept {
        PipelineStateKey key(Heap());
        (void)BuildPipelineStateKey(desc, key);
        return table.FindOrAdd(desc, Move(key));
    };
    const auto added = add(state);
    REQUIRE(added);
    const PipelineStateRecord* const record = added.Value();
    streams[0].stride = 32;
    name[0] = 'X';
    constexpr uint32 Others = 200;
    for (uint32 index = 1; index <= Others; ++index) {
        graphics::PipelineDesc other;
        other.raster.depthBias = static_cast<decltype(other.raster.depthBias)>(index);
        REQUIRE(add(other));
    }

    CHECK(table.Size() == Others + 1);
    const graphics::PipelineDesc& kept = record->State();
    REQUIRE(kept.layout.streams.Size() == 1 && kept.layout.attributes.Size() == 1);
    CHECK(kept.layout.streams[0].stride == 16);
    CHECK(kept.bindings.bufferViews[0] == "First" && kept.bindings.bufferViews[1].IsEmpty());
    CHECK(kept.compile == nullptr);
}

// 번호로 찾은 것과 상태로 찾은 것과 미리 준비한 것은 같은 항목이다. 적중은 할당하지 않는다.
TEST(PipelineState_IdAndStateFindTheSameEntry) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    test::NFailAllocator memory(Heap());
    PipelineCache cache(memory, bench.device, &compiler);
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    const auto state = cache.AddState(request.state);
    REQUIRE(state);
    const auto ticket = cache.Request(request, PipelinePriority::Required);
    REQUIRE(ticket);
    const auto byId = cache.FindOrCreate(ShadersOf(request), state.Value());
    const auto byState = cache.FindOrCreate(request);
    REQUIRE(byId && byState);
    CHECK(byId.Value() == byState.Value() && cache.StateCount() == 1);
    CHECK(cache.Size() == 1 && bench.device.PipelineCreateCalls() == 1);
    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Ready);

    const uint64 before = memory.Attempts();
    constexpr uint64 Repeats = 64;
    for (uint64 index = 0; index < Repeats; ++index) {
        const auto again = cache.FindOrCreate(ShadersOf(request), state.Value());
        CHECK((again.IsOk() && again.Value() == byId.Value()));
    }

    CHECK(memory.Attempts() == before);

    // 번호는 항목보다 오래 산다. 지운 뒤에 찾으면 옛 파이프라인이 아니라 새로 만든다.
    cache.Clear();
    CHECK(bench.device.LivePipelines() == 0);
    const auto rebuilt = cache.FindOrCreate(ShadersOf(request), state.Value());
    REQUIRE(rebuilt);
    CHECK(bench.device.PipelineCreateCalls() == 2 && bench.device.LivePipelines() == 1);

    // 집합을 없앤 뒤에는 번호로도 찾을 수 없다.
    set.Retire();
    cache.RetireSet(set);
    CHECK(cache.FindOrCreate(ShadersOf(request), state.Value()).Error() == ErrorCode::Destroyed);
}

// 다른 캐시의 번호와 빈 번호는 거절한다. 준 캐시가 사라진 번호도 읽지 않고 거절한다.
TEST(PipelineState_RefusesForeignIds) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    const GraphicsPipelineRequest request = CacheBench::Request(set);
    PipelineCache cache(Heap(), bench.device);
    REQUIRE(cache.AddState(request.state));
    PipelineStateId foreign;
    CHECK(cache.FindOrCreate(ShadersOf(request), foreign).Error() == ErrorCode::InvalidArgument);
    {
        PipelineCache other(Heap(), bench.device);
        const auto added = other.AddState(request.state);
        REQUIRE(added);
        foreign = added.Value();
        CHECK(cache.FindOrCreate(ShadersOf(request), foreign).Error() ==
              ErrorCode::InvalidArgument);
    }

    CHECK(cache.FindOrCreate(ShadersOf(request), foreign).Error() == ErrorCode::InvalidArgument);
    CHECK(!cache.LastFailure().View().IsEmpty() && cache.Size() == 0);
    CHECK(bench.device.PipelineCreateCalls() == 0);
}

// 메모리가 어디서 모자라도 표는 그대로고, 다시 등록하면 된다.
TEST(PipelineState_AllocationFailures) {
    CacheBench bench;
    graphics::VertexAttribute attributes[1] = {};
    graphics::VertexStream streams[1] = {};
    graphics::PipelineDesc state;
    state.layout = {Span<const graphics::VertexAttribute>(attributes),
                    Span<const graphics::VertexStream>(streams)};
    state.bindings.bufferViews[0] = "First";
    uint32 failures = 0;
    bool finished = false;
    constexpr usize MostAllocations = 64;
    for (usize attempt = 1; attempt <= MostAllocations && !finished; ++attempt) {
        test::NFailAllocator memory(Heap());
        PipelineCache cache(memory, bench.device);
        memory.FailOnAttempt(attempt);
        const auto added = cache.AddState(state);
        finished = added.IsOk();
        if (!finished) {
            ++failures;
            CHECK(added.Error() == ErrorCode::OutOfMemory && cache.StateCount() == 0);
        }

        memory.DisableFailure();
        const auto again = cache.AddState(state);
        REQUIRE(again);
        CHECK(cache.StateCount() == 1);
        CHECK((!finished || again.Value() == added.Value()));
    }

    // 키, 표, 상태(객체·배치 둘·이름), 목록, 찾기 표가 저마다 할당한다.
    CHECK(finished && failures >= 8);
}

// 드라이버가 만드는 도중이거나 차례를 기다리는 동안 상태가 많이 늘고 부른 쪽이 제 메모리를
// 덮어써도, 만드는 쪽은 청할 때의 상태를 읽는다.
TEST(PipelineState_StaysWhileTheWorkerReadsIt) {
    constexpr uint32 Requests = 2;
    constexpr graphics::PixelFormat Formats[Requests] = {graphics::PixelFormat::RGBA16Float,
                                                         graphics::PixelFormat::RG11B10Ufloat};
    constexpr uint32 Strides[Requests] = {20, 28};
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCompiler compiler(Heap(), bench.device);
    PipelinePrewarmSettings settings;
    settings.threads = 1;
    compiler.ApplySettings(settings);
    PipelineCache cache(Heap(), bench.device, &compiler);
    platform::ManualResetEvent entered;
    platform::ManualResetEvent open;
    bench.device.HoldNextPipeline(entered, open);
    GraphicsPipelineRequest requests[Requests];
    bool queued = true;
    for (uint32 index = 0; index < Requests; ++index) {
        graphics::VertexStream streams[1] = {};
        streams[0].stride = Strides[index];
        requests[index] = CacheBench::Request(set, CopyTexturePixelType.hash, Formats[index]);
        requests[index].state.layout.streams = Span<const graphics::VertexStream>(streams);
        queued = cache.Request(requests[index], PipelinePriority::Required).IsOk() && queued;
        // 첫째는 장치가 상태를 읽기 전에 멈춰 있고 둘째는 차례를 기다린다.
        if (index == 0 && queued) {
            (void)entered.Wait();
        }

        streams[0].stride = 4;
        requests[index].state.layout.streams = {};
    }

    constexpr uint32 Others = 500;
    for (uint32 index = 1; index <= Others; ++index) {
        graphics::PipelineDesc other;
        other.raster.depthBias = static_cast<decltype(other.raster.depthBias)>(index);
        queued = cache.AddState(other).IsOk() && queued;
    }

    open.Signal();
    for (uint32 index = 0; index < Requests; ++index) {
        graphics::VertexStream streams[1] = {};
        streams[0].stride = Strides[index];
        requests[index].state.layout.streams = Span<const graphics::VertexStream>(streams);
        const auto made = cache.FindOrCreate(requests[index]);
        queued = made.IsOk() && queued;
        CHECK((made && bench.device.PipelineColorFormat(made.Value()) == Formats[index]));
    }

    compiler.Close();
    REQUIRE(queued);
    CHECK(bench.device.PipelineCreateCalls() == Requests);
    uint32 created = 0;
    for (const RecordingDevice::Call& call : bench.device.Calls()) {
        if (call.op != RecordingDevice::Op::CreatePipeline) {
            continue;
        }

        REQUIRE(created < Requests);
        CHECK(call.value == Strides[created]);
        ++created;
    }

    CHECK(created == Requests);
}

// 여러 스레드가 같은 상태들을 함께 등록하며 그 번호로 파이프라인을 만든다. 같은 상태는 번호도
// 파이프라인도 하나다. 읽는 동안 움직이지 않는 것은 StaysWhileTheWorkerReadsIt이 본다.
struct Registrar {
    static constexpr uint32 StateCount = 64;

    static void Run(void* context) noexcept {
        Registrar& self = *static_cast<Registrar*>(context);
        for (uint32 step = 0; step < StateCount; ++step) {
            const uint32 index = (step + self.first) % StateCount;
            GraphicsPipelineRequest request = self.request;
            request.state.raster.depthBias =
                static_cast<decltype(request.state.raster.depthBias)>(index);
            const auto state = self.cache->AddState(request.state);
            self.ids[index] = state ? state.Value() : PipelineStateId();
            const auto made = self.cache->FindOrCreate(ShadersOf(request), self.ids[index]);
            self.pipelines[index] = made ? made.Value() : graphics::PipelineHandle{};
            self.failures += made ? 0 : 1;
        }
    }

    PipelineCache* cache = nullptr;
    GraphicsPipelineRequest request;
    uint32 first = 0;
    uint32 failures = 0;
    PipelineStateId ids[StateCount];
    graphics::PipelineHandle pipelines[StateCount];
};

TEST(PipelineState_ConcurrentRegistration) {
    CacheBench bench;
    REQUIRE(bench.ready);
    ShaderSet set(bench.Desc());
    REQUIRE(bench.Open(set));
    PipelineCache cache(Heap(), bench.device);
    constexpr uint32 ThreadCount = 4;
    Registrar registrars[ThreadCount];
    platform::Thread threads[ThreadCount];
    for (uint32 index = 0; index < ThreadCount; ++index) {
        registrars[index].cache = &cache;
        registrars[index].request = CacheBench::Request(set);
        registrars[index].first = index * (Registrar::StateCount / ThreadCount);
        REQUIRE(threads[index].Start(&Registrar::Run, &registrars[index]) ==
                platform::ThreadStatus::Success);
    }

    for (platform::Thread& thread : threads) {
        CHECK(thread.Join() == platform::ThreadStatus::Success);
    }

    CHECK(cache.StateCount() == Registrar::StateCount && cache.Size() == Registrar::StateCount);
    CHECK(bench.device.PipelineCreateCalls() == Registrar::StateCount);
    for (const Registrar& registrar : registrars) {
        CHECK(registrar.failures == 0);
        for (uint32 index = 0; index < Registrar::StateCount; ++index) {
            CHECK(registrar.ids[index] == registrars[0].ids[index]);
            CHECK(registrar.pipelines[index] == registrars[0].pipelines[index]);
        }
    }
}

} // namespace pipeline_state_tests_file
