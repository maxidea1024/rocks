#include "RecordingDevice.h"

#include <Core/Memory/SystemAllocator.h>
#include <Platform/Thread.h>
#include <RenderBase/ComputeDispatch.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/PipelineCompiler.h>
#include <RenderBase/PipelineCreationLog.h>
#include <RenderBase/ShaderSet.h>
#include <ShaderCore/ShaderBindingLayout.h>
#include <ShaderCore/ShaderLibrary.h>
#include <ShaderCore/ShaderTypeRegistry.h>
#include <TestSupport/Test.h>

// compute 파이프라인 캐시와 dispatch 도우미 시험이다(Docs/Design/RenderBase 4.4절 "GX3·GX4 compute
// 연결 설계" (1)·(2)). 라이브러리는 ShaderCore BuildShaderLibrary로 메모리에 만들고(VS 하나·CS
// 하나) 장치는 기록 장치다.
using namespace rocks;
using namespace rocks::render;
using namespace rocks::shader;
using rocks::render::testing::RecordingDevice;

namespace compute_pipeline_cache_tests_file {

namespace {

SystemAllocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

ROCKS_SHADER_TYPE_NAME(ComputeTestVertexName, "ComputeTestVertex");
ROCKS_SHADER_TYPE_NAME(ComputeTestComputeName, "ComputeTestCompute");

struct ComputeTestVertex {
    static constexpr ShaderTypeDesc Type =
        MakeShaderTypeDesc(ComputeTestVertexName, "/Engine/Private/ComputeTest.rsf", "MainVS",
                           ShaderStageVertex, ShaderTypeOwner::Engine);
};

struct ComputeTestCompute {
    static constexpr ShaderTypeDesc Type =
        MakeShaderTypeDesc(ComputeTestComputeName, "/Engine/Private/ComputeTest.rsf", "MainCS",
                           ShaderStageCompute, ShaderTypeOwner::Engine);
};

constexpr uint8 VertexBytes[] = {1, 2, 3, 4};
constexpr uint8 ComputeBytes[] = {9, 8, 7, 6};
// CS의 그리기별 상수 byte 수다. 캐시가 이 크기로 파이프라인을 만든다.
constexpr uint32 ComputeRootBytes = 16;

struct ComputeRegistry {
    ComputeRegistry() noexcept : registry(TestAllocator()) {
        const ShaderTypeDesc* const types[] = {&ComputeTestVertex::Type, &ComputeTestCompute::Type};
        registered = registry.Register(types) && registry.Freeze();
    }

    ShaderTypeRegistry registry;
    bool registered = false;
};

// CS의 layout에는 쓰기 버퍼 Output을 적는다.
bool EncodeStage(uint32 stage, uint32 rootBytes, Array<uint8>& out) noexcept {
    ShaderBindingLayout layout(TestAllocator());
    layout.stage = stage;
    layout.rootConstantBytes = rootBytes;
    if (stage == ShaderStageCompute) {
        ShaderBindingResource output;
        output.kind = ShaderResourceKind::StorageBufferReadWrite;
        output.shape = ShaderResourceShape::RawBuffer;
        output.name = "Output";
        if (!layout.resources.TryPushBack(output)) {
            return false;
        }
    }

    return static_cast<bool>(EncodeShaderBindingLayout(layout, out));
}

bool BuildComputeLibrary(const ComputeRegistry& types, Array<uint8>& out,
                         Span<const uint8> computeCode) noexcept {
    Array<uint8> vertexLayout(TestAllocator());
    Array<uint8> computeLayout(TestAllocator());
    if (!EncodeStage(ShaderStageVertex, 0, vertexLayout) ||
        !EncodeStage(ShaderStageCompute, ComputeRootBytes, computeLayout)) {
        return false;
    }

    const ShaderLibraryValue vertexValues[] = {
        {ShaderLibraryValueCode, Span<const uint8>(VertexBytes, sizeof(VertexBytes))},
        {ShaderLibraryValueBindingLayout, vertexLayout.View()}};
    const ShaderLibraryValue computeValues[] = {
        {ShaderLibraryValueCode, computeCode},
        {ShaderLibraryValueBindingLayout, computeLayout.View()}};
    ShaderLibraryBuildEntry entries[2];
    entries[0].key = ShaderLibraryKey{0, ComputeTestVertexName.hash, NoVertexInputType, 0};
    entries[0].typeName = ComputeTestVertexName.name;
    entries[0].stage = ShaderStageVertex;
    entries[0].layoutSignature =
        ShaderParameterLayoutSignature(Span<const ShaderParameterLayout>());
    entries[0].values = vertexValues;
    entries[1].key = ShaderLibraryKey{0, ComputeTestComputeName.hash, NoVertexInputType, 0};
    entries[1].typeName = ComputeTestComputeName.name;
    entries[1].stage = ShaderStageCompute;
    entries[1].layoutSignature =
        ShaderParameterLayoutSignature(Span<const ShaderParameterLayout>());
    entries[1].values = computeValues;
    ShaderLibraryBuildDesc desc;
    desc.kind = ShaderLibraryKind::Engine;
    if (!SetShaderFormatFactsId(desc.facts, "D3D12_SM6")) {
        return false;
    }

    desc.facts.backend = ShaderBackend::D3D12;
    desc.typeSetHash = types.registry.TypeSetDigest();
    desc.entries = entries;
    return static_cast<bool>(BuildShaderLibrary(desc, TestAllocator(), out));
}

ShaderSetDesc ComputeSetDesc(RecordingDevice& device, const ComputeRegistry& types) noexcept {
    ShaderSetDesc desc;
    desc.allocator = &TestAllocator();
    desc.device = &device;
    desc.registry = &types.registry;
    desc.formatId = "D3D12_SM6";
    return desc;
}

Result<void> OpenComputeSet(ShaderSet& set, const ComputeRegistry& types,
                            Span<const uint8> computeCode = ComputeBytes) noexcept {
    Array<uint8> bytes(TestAllocator());
    if (!BuildComputeLibrary(types, bytes, computeCode)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return set.OpenCooked(Move(bytes));
}

usize CountOps(const RecordingDevice& device, RecordingDevice::Op op) noexcept {
    usize count = 0;
    for (const RecordingDevice::Call& call : device.Calls()) {
        count += call.op == op ? 1u : 0u;
    }

    return count;
}

// 값까지 같은 호출의 수다.
usize CountOps(const RecordingDevice& device, RecordingDevice::Op op, uint64 value) noexcept {
    usize count = 0;
    for (const RecordingDevice::Call& call : device.Calls()) {
        count += call.op == op && call.value == value ? 1u : 0u;
    }

    return count;
}

} // namespace

// compute 파이프라인도 작업 스레드가 미리 만든다. 셰이더의 항목만으로 정해지므로, 만들어진 것은
// dispatch할 때 그대로 적중한다.
TEST(PipelineCompiler_MakesCompute) {
    ComputeRegistry types;
    REQUIRE(types.registered);
    RecordingDevice device(TestAllocator());
    ShaderSet set(ComputeSetDesc(device, types));
    REQUIRE(OpenComputeSet(set, types));
    auto compute = TypedShader<ComputeTestCompute>::Find(set);
    auto vertex = TypedShader<ComputeTestVertex>::Find(set);
    REQUIRE(compute && vertex);
    PipelineCompiler compiler(TestAllocator(), device);
    PipelineCache cache(TestAllocator(), device, &compiler);
    ComputePipelineRequest request;
    request.set = &set;
    request.computeEntry = compute.Value().Entry();
    const auto ticket = cache.Request(request, PipelinePriority::Normal);
    REQUIRE(ticket);
    while (cache.Readiness(ticket.Value()) == PipelineReadiness::Pending) {
        platform::YieldThread();
    }

    CHECK(cache.Readiness(ticket.Value()) == PipelineReadiness::Ready);
    CHECK(CountOps(device, RecordingDevice::Op::CreateComputePipeline) == 1);
    CHECK(device.LastPipelineComputeShader() == compute.Value().DeviceShader().Value());
    CHECK(cache.FindOrCreate(request).IsOk() && cache.Hits() == 1 && cache.Misses() == 0);
    // CS가 아닌 항목은 만들기 전에 거절한다.
    request.computeEntry = vertex.Value().Entry();
    CHECK(cache.Request(request, PipelinePriority::Normal).Error() == ErrorCode::InvalidArgument);
    CHECK(set.LeaseCount() == 0);
}

// compute 요청은 같은 캐시의 다른 키 종류다: 적중·미적중, 단계가 맞지 않으면 거부하며, RetireSet이
// compute 항목도 Retire한다.
TEST(PipelineCache_ComputeHitsMissesAndRetire) {
    ComputeRegistry types;
    REQUIRE(types.registered);
    RecordingDevice device(TestAllocator());
    ShaderSet set(ComputeSetDesc(device, types));
    REQUIRE(OpenComputeSet(set, types));
    auto compute = TypedShader<ComputeTestCompute>::Find(set);
    auto vertex = TypedShader<ComputeTestVertex>::Find(set);
    REQUIRE(compute && vertex);
    {
        PipelineCache cache(TestAllocator(), device);
        ComputePipelineRequest request;
        request.set = &set;
        request.computeEntry = compute.Value().Entry();
        auto first = cache.FindOrCreate(request);
        auto second = cache.FindOrCreate(request);
        REQUIRE(first && second);
        CHECK(first.Value() == second.Value());
        CHECK(cache.Hits() == 1 && cache.Misses() == 1 && cache.Size() == 1);
        CHECK(device.LastPipelineComputeShader() == compute.Value().DeviceShader().Value());
        CHECK(CountOps(device, RecordingDevice::Op::CreateComputePipeline) == 1);

        // 이름과 상수 크기는 셰이더의 layout에서 온다.
        CHECK(CountOps(device, RecordingDevice::Op::CreateComputePipeline, ComputeRootBytes) == 1);
        CHECK(set.LeaseCount() == 0);

        // 단계가 CS가 아니거나 번호가 밖이거나 집합이 없으면 거부한다(담지 않는다).
        ComputePipelineRequest wrongStage = request;
        wrongStage.computeEntry = vertex.Value().Entry();
        CHECK(cache.FindOrCreate(wrongStage).Error() == ErrorCode::InvalidArgument);
        ComputePipelineRequest outside = request;
        outside.computeEntry = set.EntryCount();
        CHECK(cache.FindOrCreate(outside).Error() == ErrorCode::InvalidArgument);
        ComputePipelineRequest noSet = request;
        noSet.set = nullptr;
        CHECK(cache.FindOrCreate(noSet).Error() == ErrorCode::InvalidArgument);
        // 그래픽 요청의 PS 자리에 CS를 넣어도 거부한다(같은 항목 번호여도 키 종류가 다르다).
        GraphicsPipelineRequest graphics;
        graphics.set = &set;
        graphics.vertexEntry = vertex.Value().Entry();
        graphics.pixelEntry = compute.Value().Entry();
        CHECK(cache.FindOrCreate(graphics).Error() == ErrorCode::InvalidArgument);
        CHECK(cache.Size() == 1 && set.LeaseCount() == 0);

        // 장치가 거부한 것은 파이프라인으로 세지 않고 lease도 놓는다.
        constexpr uint8 RefusedBytes[] = {5, 5, 5, 5};
        ShaderSet refused(ComputeSetDesc(device, types));
        REQUIRE(OpenComputeSet(refused, types, RefusedBytes));
        ComputePipelineRequest invalid;
        invalid.set = &refused;
        invalid.computeEntry = refused.FindEntry(ComputeTestComputeName.hash).Value();
        device.SetPipelineFailure(true);
        CHECK(cache.FindOrCreate(invalid).Error() == ErrorCode::DependencyFailed);
        device.SetPipelineFailure(false);
        CHECK(cache.Size() == 1 && cache.FailedCount() == 1 && refused.LeaseCount() == 0);

        cache.RetireSet(refused);
        cache.RetireSet(set);
        CHECK(cache.Size() == 0 && cache.FailedCount() == 0);
        CHECK(CountOps(device, RecordingDevice::Op::RetirePipeline) == 1);
    }

    {
        // 열지 않은 집합은 NotReady, Retire한 집합은 Destroyed다.
        PipelineCache cache(TestAllocator(), device);
        ShaderSet closed(ComputeSetDesc(device, types));
        ComputePipelineRequest request;
        request.set = &closed;
        request.computeEntry = 0;
        CHECK(cache.FindOrCreate(request).Error() == ErrorCode::NotReady);
        set.Retire();
        request.set = &set;
        request.computeEntry = compute.Value().Entry();
        CHECK(cache.FindOrCreate(request).Error() == ErrorCode::Destroyed);
        CHECK(cache.Size() == 0);
    }
}

// 코드가 같으면 집합이 달라도 같은 파이프라인이고, 코드만 달라도 다른 파이프라인이다.
TEST(PipelineCache_ComputeKeyIsTheCode) {
    ComputeRegistry types;
    REQUIRE(types.registered);
    RecordingDevice device(TestAllocator());
    constexpr uint8 EditedBytes[] = {9, 8, 7, 5};
    ShaderSet first(ComputeSetDesc(device, types));
    ShaderSet same(ComputeSetDesc(device, types));
    ShaderSet edited(ComputeSetDesc(device, types));
    REQUIRE(OpenComputeSet(first, types) && OpenComputeSet(same, types) &&
            OpenComputeSet(edited, types, EditedBytes));
    PipelineCache cache(TestAllocator(), device);
    ShaderSet* const sets[] = {&first, &same, &edited};
    graphics::PipelineHandle made[3];
    for (usize index = 0; index < 3; ++index) {
        const auto entry = sets[index]->FindEntry(ComputeTestComputeName.hash);
        REQUIRE(entry);
        ComputePipelineRequest request;
        request.set = sets[index];
        request.computeEntry = entry.Value();
        const auto pipeline = cache.FindOrCreate(request);
        REQUIRE(pipeline);
        made[index] = pipeline.Value();
    }

    CHECK(made[0] == made[1] && !(made[0] == made[2]));
    CHECK(cache.Size() == 2 && cache.Misses() == 2);
}

// 집합에 건 기록에는 만든 것과 장치가 거절한 것만 남는다. 적중과 장치까지 가지 않은 요청은 남지
// 않는다.
TEST(PipelineCache_ComputeWritesTheCreationLog) {
    ComputeRegistry types;
    REQUIRE(types.registered);
    RecordingDevice device(TestAllocator());
    PipelineCreationLog log;
    ShaderSetDesc desc = ComputeSetDesc(device, types);
    desc.pipelineLog = &log;
    ShaderSet set(desc);
    CHECK(set.PipelineLog() == &log);
    REQUIRE(OpenComputeSet(set, types));
    auto compute = TypedShader<ComputeTestCompute>::Find(set);
    auto vertex = TypedShader<ComputeTestVertex>::Find(set);
    REQUIRE(compute && vertex);
    PipelineCache cache(TestAllocator(), device);
    ComputePipelineRequest request;
    request.set = &set;
    request.computeEntry = vertex.Value().Entry();
    CHECK(!cache.FindOrCreate(request));
    CHECK(log.Stats() == PipelineCreationStats{});
    request.computeEntry = compute.Value().Entry();
    REQUIRE(cache.FindOrCreate(request));
    REQUIRE(cache.FindOrCreate(request));
    CHECK(log.Stats().created[static_cast<usize>(PipelineCreationCause::Missed)] == 1);
    CHECK(log.Stats().Created() == 1 && log.Stats().failed == 0);
    PipelineCreationRecord records[2];
    REQUIRE(log.Slowest(records) == 1);
    CHECK(StringView(records[0].shaders[0]) == "ComputeTestCompute");
    CHECK(records[0].shaders[1][0] == '\0' && records[0].created && records[0].frame == 0);
    CHECK(records[0].blockedNanoseconds == records[0].driverNanoseconds);

    // 장치가 거절한 것도 적는다.
    constexpr uint8 RefusedBytes[] = {5, 5, 5, 5};
    ShaderSet refused(desc);
    REQUIRE(OpenComputeSet(refused, types, RefusedBytes));
    request.set = &refused;
    request.computeEntry = refused.FindEntry(ComputeTestComputeName.hash).Value();
    device.SetPipelineFailure(true);
    CHECK(!cache.FindOrCreate(request));
    CHECK(log.Stats().Created() == 1 && log.Stats().failed == 1);
    cache.Clear();
}

// 그룹 수 셈(올림·넘침 없음·0), 장치 한도 검사, 간접 인자 규칙이다.
TEST(ComputeDispatch_GroupCountsAndRules) {
    CHECK(GroupsFor(0, 64) == 0 && GroupsFor(1, 64) == 1 && GroupsFor(64, 64) == 1 &&
          GroupsFor(65, 64) == 2);
    CHECK(GroupsFor(0xFFFF'FFFFu, 2) == 0x8000'0000u && GroupsFor(0xFFFF'FFFFu, 1) == 0xFFFF'FFFFu);
    CHECK(GroupsFor(10, 0) == 0);
    static_assert(GroupCountFor(100, 64) == ComputeGroupCount{2, 1, 1});
    static_assert(GroupCountFor(17, 9, ComputeGroupSize2D, ComputeGroupSize2D) ==
                  ComputeGroupCount{3, 2, 1});
    static_assert(GroupCountFor(4, 4, 5, 4, 4, 4) == ComputeGroupCount{1, 1, 2});
    CHECK(GroupCountFor(0, 8, ComputeGroupSize2D, ComputeGroupSize2D).IsEmpty());
    CHECK(!ComputeGroupCount{}.IsEmpty());

    graphics::DeviceLimits limits;
    limits.computeGroupCount[0] = 65535;
    limits.computeGroupCount[1] = 65535;
    limits.computeGroupCount[2] = 64;
    CHECK(ValidateGroupCount(limits, {65535, 65535, 64}).IsOk());
    CHECK(ValidateGroupCount(limits, {65536, 1, 1}).Error() == ErrorCode::InvalidArgument);
    CHECK(ValidateGroupCount(limits, {1, 1, 65}).Error() == ErrorCode::InvalidArgument);
    // 빈 그룹 수는 dispatch하지 않으므로 한도와 무관하게 통과한다.
    CHECK(ValidateGroupCount(limits, {0, 70000, 70000}).IsOk());

    graphics::BufferDesc arguments;
    arguments.size = 32;
    arguments.usage = graphics::BufferUsage::Indirect | graphics::BufferUsage::ShaderWrite |
                      graphics::BufferUsage::Raw;
    CHECK(ValidateDispatchArguments(arguments, 0).IsOk());
    CHECK(ValidateDispatchArguments(arguments, 20).IsOk());
    CHECK(ValidateDispatchArguments(arguments, 24).Error() == ErrorCode::InvalidArgument);
    CHECK(ValidateDispatchArguments(arguments, 2).Error() == ErrorCode::InvalidArgument);
    CHECK(ValidateDispatchArguments(arguments, 64).Error() == ErrorCode::InvalidArgument);
    arguments.usage = graphics::BufferUsage::ShaderWrite | graphics::BufferUsage::Raw;
    CHECK(ValidateDispatchArguments(arguments, 0).Error() == ErrorCode::InvalidArgument);
}

// 그래프 밖 기록 도우미: 파이프라인 → 묶기 → dispatch 순서, 빈 그룹 수는 아무것도 기록하지 않는다.
TEST(ComputeDispatch_RecordsPipelineBindAndDispatch) {
    RecordingDevice device(TestAllocator());
    graphics::ComputePipelineDesc desc;
    auto pipeline = device.CreateComputePipeline(desc);
    graphics::TextureDesc targetDesc;
    targetDesc.width = 4;
    targetDesc.height = 4;
    targetDesc.usage = graphics::TextureUsage::RenderTarget;
    auto target = device.CreateTexture(targetDesc, {});
    REQUIRE(pipeline && target);
    auto commands = device.BeginOffscreen(target.Value(), {});
    REQUIRE(commands);
    uint32 binds = 0;
    DispatchCompute(*commands.Value(), pipeline.Value(), {2, 3, 4},
                    [&binds](graphics::CommandContext&) noexcept { ++binds; });
    DispatchCompute(*commands.Value(), pipeline.Value(), {0, 3, 4},
                    [&binds](graphics::CommandContext&) noexcept { ++binds; });
    REQUIRE(device.EndFrame());
    CHECK(binds == 1);
    CHECK(CountOps(device, RecordingDevice::Op::Dispatch) == 1);
    CHECK(CountOps(device, RecordingDevice::Op::SetPipeline) == 1);
    bool found = false;
    for (const RecordingDevice::Call& call : device.Calls()) {
        found = found || (call.op == RecordingDevice::Op::Dispatch &&
                          call.value == RecordingDevice::DispatchValue(2, 3, 4));
    }

    CHECK(found);
    device.Retire(pipeline.Value());
    device.Retire(target.Value());
}

} // namespace compute_pipeline_cache_tests_file
