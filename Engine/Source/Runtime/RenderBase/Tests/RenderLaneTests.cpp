#include "RecordingDevice.h"

#include <Core/Memory/SystemAllocator.h>
#include <Engine/Engine.h>
#include <Platform/Fatal.h>
#include <Platform/Thread.h>
#include <RenderBase/RenderLane.h>
#include <Meta/LaneTransfer.h>
#include <ReflectionTestFixtures/ArrayFixture.generated.h>
#include <ReflectionTestFixtures/WeakObjectRefFixture.generated.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;
using namespace rocks::render;
using rocks::render::testing::RecordingDevice;

namespace {

// 프레임 packet이 그릴 항목 하나다(프레임 arena에 둔다).
struct DrawItem {
    float red = 0.0f;
    uint32 vertices = 0;
};

// 시험 그리기의 그리기별 상수다(셰이더 float4 하나, 16 byte).
struct TintConstants {
    float color[4];
};

// 시험 장면 프레임 packet이다.
struct ScenePacket {
    Span<const DrawItem> items;
    RenderHandle texture;
};

// 텍스처 생성 작업 값이다.
struct TextureUpload {
    RenderHandle handle;
    uint32 size = 0;
    RenderBlob pixels;
};

// 스왑체인 크기 변경 표면 작업 값이다.
struct SurfaceResize {
    uint32 width = 0;
    uint32 height = 0;
};

// lane 작업 순서 기록용 값이다.
struct OrderMark {
    uint32 id = 0;
};

// 시험이 열 때까지 lane을 세우는 작업 값이다(lane을 비운 뒤에 gate를 없앤다).
struct GateMark {
    platform::ManualResetEvent* gate = nullptr;
};

// timestamp 프레임 packet이다. 그리기를 marker 구간과 timestamp 한 쌍으로 감싼다.
struct TimedPacket {
    uint32 draws = 1;
};

// 등록하지 않은 값이다(전달 거부 시험).
struct Unregistered {
    uint32 value = 0;
};

} // namespace

ROCKS_LANE_TRANSFERABLE(ScenePacket);
ROCKS_LANE_TRANSFERABLE(TextureUpload);
ROCKS_LANE_TRANSFERABLE(SurfaceResize);
ROCKS_LANE_TRANSFERABLE(OrderMark);
ROCKS_LANE_TRANSFERABLE(GateMark);
ROCKS_LANE_TRANSFERABLE(TimedPacket);
// 리플렉션 struct: ArrayTag는 참조가 없고, WeakLink는 WeakObjectRef 필드를, ArraySlot은 ObjectRef
// 필드를 가진다.
ROCKS_LANE_TRANSFERABLE(rocks::reflection_fixture::ArrayTag);
ROCKS_LANE_TRANSFERABLE(rocks::reflection_fixture::WeakLink);
ROCKS_LANE_TRANSFERABLE(rocks::reflection_fixture::ArraySlot);

namespace {

// T 값을 받는 자원 작업을 게시할 수 있는지다(등록하지 않은 타입은 overload가 없다).
template <class T>
concept CanPostResource = requires(RenderLane& lane, T value, RenderLaneFunction<T> run) {
    lane.PostResource(Move(value), run);
};

} // namespace

namespace {

// lane 작업 순서 기록이다. lane 실행 흐름 하나만 쓰고, 읽기는 Drain·Shutdown 뒤에만 한다.
struct OrderLog {
    uint32 values[64] = {};
    uint32 count = 0;

    void Add(uint32 value) noexcept {
        if (count == 64) {
            platform::Fatal("RenderLane test order log overflow");
        }

        values[count++] = value;
    }
};

OrderLog orderLog;

// lane 쪽 시험 처리기다. 시작 때 파이프라인·버퍼·offscreen 대상·스왑체인을 만들고 종료 때
// Retire한다.
class TestProcessor final : public RenderLaneProcessor {
public:
    Result<void> OnLaneStart(RenderLaneContext& context) noexcept override {
        graphics::Device& device = context.Device();
        const graphics::VertexAttribute attributes[] = {{0, graphics::VertexFormat::Float3, 0, 0},
                                                        {1, graphics::VertexFormat::Float4, 0, 12}};
        const graphics::VertexStream streams[] = {{36, graphics::VertexStepRate::Vertex}};
        graphics::PipelineDesc pipelineDesc;
        pipelineDesc.layout = {attributes, streams};
        pipelineDesc.drawConstantBytes = sizeof(TintConstants);
        auto createdPipeline = device.CreatePipeline(pipelineDesc);
        const uint8 bytes[36] = {};
        graphics::BufferDesc bufferDesc;
        bufferDesc.size = sizeof(bytes);
        auto createdBuffer =
            device.CreateBuffer(bufferDesc, Span<const uint8>(bytes, sizeof(bytes)));
        graphics::TextureDesc targetDesc;
        targetDesc.width = 4;
        targetDesc.height = 4;
        targetDesc.usage = graphics::TextureUsage::RenderTarget;
        auto createdTarget = device.CreateTexture(targetDesc, {});
        graphics::SwapChainDesc swapDesc;
        swapDesc.width = 32;
        swapDesc.height = 16;
        auto createdSwapChain = device.CreateSwapChain(swapDesc);
        if (!createdPipeline || !createdBuffer || !createdTarget || !createdSwapChain) {
            return Result<void>::Failure(ErrorCode::DependencyFailed);
        }

        pipeline = createdPipeline.Value();
        buffer = createdBuffer.Value();
        target = createdTarget.Value();
        swapChain = createdSwapChain.Value();
        return Result<void>::Success();
    }

    void OnLaneStop(RenderLaneContext& context) noexcept override {
        graphics::Device& device = context.Device();
        device.Retire(pipeline);
        device.Retire(buffer);
        device.Retire(target);
        device.Retire(swapChain);
    }

    graphics::PipelineHandle pipeline;
    graphics::BufferHandle buffer;
    graphics::TextureHandle target;
    graphics::SwapChainHandle swapChain;
    // DrawTimed의 timestamp 쓰기 결과다(lane에서 쓰고 Drain 뒤 시험이 읽는다).
    ErrorCode timestampError = ErrorCode::None;
};

void DrawScene(RenderFrameContext& context, ScenePacket& packet) noexcept {
    auto* processor = static_cast<TestProcessor*>(context.Processor());
    graphics::Device& device = context.Device();
    auto frame = device.BeginOffscreen(processor->target, {});
    if (!frame) {
        context.ReportFailure(frame.Error());
        return;
    }

    graphics::CommandContext& commands = *frame.Value();
    commands.SetPipeline(processor->pipeline);
    const graphics::VertexBufferBinding binding{processor->buffer, 0};
    commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&binding, 1));
    auto texture = context.Handles().Texture(packet.texture);
    commands.SetTexture(graphics::ShaderStage::Pixel, 0,
                        texture ? texture.Value() : graphics::TextureHandle{});
    for (const DrawItem& item : packet.items) {
        const TintConstants constants = {{item.red, 0.0f, 0.0f, 1.0f}};
        auto set = commands.SetDrawConstants(graphics::DrawConstantBytes(constants));
        if (!set) {
            context.ReportFailure(set.Error());
        }

        commands.Draw(item.vertices);
    }

    auto submitted = device.EndFrame();
    (void)submitted;
}

// timestamp 쓰기 오류는 processor에 남긴다(프레임은 그대로 제출한다).
void DrawTimed(RenderFrameContext& context, TimedPacket& packet) noexcept {
    auto* processor = static_cast<TestProcessor*>(context.Processor());
    graphics::Device& device = context.Device();
    auto frame = device.BeginOffscreen(processor->target, {});
    if (!frame) {
        context.ReportFailure(frame.Error());
        return;
    }

    graphics::CommandContext& commands = *frame.Value();
    commands.PushMarker(StringView("scene"));
    auto begin = commands.WriteTimestamp();
    commands.SetPipeline(processor->pipeline);
    const graphics::VertexBufferBinding binding{processor->buffer, 0};
    commands.SetVertexBuffers(0, Span<const graphics::VertexBufferBinding>(&binding, 1));
    for (uint32 index = 0; index < packet.draws; ++index) {
        commands.Draw(3);
    }

    auto end = commands.WriteTimestamp();
    commands.PopMarker();
    auto submitted = device.EndFrame();
    (void)submitted;
    processor->timestampError = begin ? (end ? ErrorCode::None : end.Error()) : begin.Error();
}

void CreateTextureOnLane(RenderLaneContext& context, TextureUpload& upload) noexcept {
    graphics::TextureDesc desc;
    desc.width = upload.size;
    desc.height = upload.size;
    auto created = context.Device().CreateTexture(desc, upload.pixels.View());
    RenderNotice notice;
    notice.handle = upload.handle;
    if (!created) {
        auto failed = context.Handles().MarkFailed(upload.handle, created.Error());
        (void)failed;
        notice.kind = RenderNoticeKind::ResourceFailed;
        notice.error = created.Error();
    } else if (!context.Handles().BindTexture(upload.handle, created.Value())) {
        context.Device().Retire(created.Value());
        return;
    } else {
        notice.kind = RenderNoticeKind::ResourceReady;
    }

    context.Notify(notice);
}

void ResizeOnLane(RenderLaneContext& context, SurfaceResize& resize) noexcept {
    auto* processor = static_cast<TestProcessor*>(context.Processor());
    auto resized =
        context.Device().ResizeSwapChain(processor->swapChain, resize.width, resize.height);
    if (!resized) {
        context.ReportFailure(resized.Error());
    }
}

void MarkOrder(RenderLaneContext& context, OrderMark& mark) noexcept {
    (void)context;
    orderLog.Add(mark.id);
}

// lane 작업 안에서 다시 게시한다. 그 작업은 큐 맨 뒤(이미 게시된 작업 뒤)에 붙어야 한다.
void MarkAndRepost(RenderLaneContext& context, OrderMark& mark) noexcept {
    orderLog.Add(mark.id);
    auto posted = context.Lane().PostResource(OrderMark{mark.id + 100}, &MarkOrder);
    (void)posted;
    orderLog.Add(mark.id + 1);
}

// 바깥 lane 작업이 재진입 게시를 하는 작업(A)과 보통 작업(B)을 차례로 게시한다. 두 모드 모두 바깥 →
// A(앞·뒤) → B → A가 넣은 후속 순서여야 한다(CP1 재진입 순서와 같은 시나리오).
void PostReentry(RenderLaneContext& context, OrderMark& mark) noexcept {
    orderLog.Add(mark.id);
    auto first = context.Lane().PostResource(OrderMark{2}, &MarkAndRepost);
    auto second = context.Lane().PostResource(OrderMark{10}, &MarkOrder);
    (void)first;
    (void)second;
}

void NoOp(RenderLaneContext& context, rocks::reflection_fixture::ArrayTag& tag) noexcept {
    (void)context;
    (void)tag;
}

void NoOpLink(RenderLaneContext& context, rocks::reflection_fixture::WeakLink& link) noexcept {
    (void)context;
    (void)link;
}

RenderLaneConfig MakeConfig(RenderLaneMode mode, TestProcessor& processor) noexcept {
    RenderLaneConfig config;
    config.mode = mode;
    config.processor = &processor;
    // 시험은 대기 시간 상한에 기대지 않는다.
    config.hangTimeoutMs = 0;
    return config;
}

// 같은 작업 열을 한 모드로 실행한다. 장치 호출 열과 작업 순서를 비교하려고 쓴다.
bool RunScenario(RenderLaneMode mode, RecordingDevice& device, Allocator& allocator) noexcept {
    TestProcessor processor;
    RenderLane lane(allocator, device);
    if (!lane.Start(MakeConfig(mode, processor))) {
        return false;
    }

    bool ok = true;
    auto texture = lane.ReserveHandle(RenderResourceKind::Texture);
    const uint8 pixels[16] = {};
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    ok = texture && blob &&
         lane.PostResource(TextureUpload{texture.Value(), 2, Move(blob.Value())},
                           &CreateTextureOnLane);
    ok = ok && lane.PostResource(OrderMark{1}, &PostReentry);
    for (uint32 frame = 0; ok && frame < 4; ++frame) {
        auto ticket = lane.BeginFrame();
        if (!ticket) {
            return false;
        }

        auto items = lane.Arena(ticket.Value()).TryNewArray<DrawItem>(frame + 1);
        if (!items) {
            return false;
        }

        for (uint32 index = 0; index < items.Value().Size(); ++index) {
            items.Value()[index].red = static_cast<float>(index + 1) / 8.0f;
            items.Value()[index].vertices = 3 * (index + 1);
        }

        ok = lane.SubmitFrame(Move(ticket.Value()), ScenePacket{items.Value(), texture.Value()},
                              &DrawScene)
                 .IsOk();
    }

    ok = ok && lane.PostSurface(SurfaceResize{64, 32}, &ResizeOnLane);
    ok = ok && lane.Retire(texture.Value());
    ok = lane.Shutdown().IsOk() && ok;
    const RenderLaneStats stats = lane.Stats();
    return ok && stats.framesCompleted == 4 && stats.retiresCompleted == 1 &&
           stats.tasksPosted == stats.tasksCompleted && lane.Handles().Count() == 0 &&
           device.PendingRetireCount() == 0;
}

// slot 대기 중 펌프를 세고, 무장된 뒤 첫 프레임 제출이 보이면 그 GPU 완료를 연다.
struct GatePump {
    RecordingDevice* device = nullptr;
    uint32 armedCalls = 0;
    bool armed = false;
    bool opened = false;

    static void Pump(void* raw) noexcept {
        auto* self = static_cast<GatePump*>(raw);
        if (!self->armed) {
            return;
        }

        ++self->armedCalls;
        if (!self->opened && self->device->Submitted() >= 1) {
            self->device->Complete(1);
            self->opened = true;
        }
    }
};

// 대기 중 펌프마다 지금까지의 제출을 모두 끝낸다(종료 순서 시험의 GPU).
struct CompletingPump {
    RecordingDevice* device = nullptr;
    uint32 calls = 0;

    static void Pump(void* raw) noexcept {
        auto* self = static_cast<CompletingPump*>(raw);
        ++self->calls;
        self->device->CompleteAll();
    }
};

void SlotWaitScenario(RenderLaneMode mode) noexcept {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    TestProcessor processor;
    GatePump pump;
    pump.device = &device;
    RenderLaneConfig config = MakeConfig(mode, processor);
    config.frameSlots = 2;
    config.pump = {&GatePump::Pump, &pump};
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(config));
    for (uint32 frame = 0; frame < 2; ++frame) {
        auto ticket = lane.BeginFrame();
        REQUIRE(ticket);
        REQUIRE(lane.SubmitFrame(Move(ticket.Value()), ScenePacket{}, &DrawScene));
    }

    CHECK(lane.Stats().slotWaits == 0);
    // 두 slot 모두 GPU 완료 전이다. 세 번째 확보는 가장 오래된 slot을 기다리며 펌프한다.
    pump.armed = true;
    auto third = lane.BeginFrame();
    REQUIRE(third);
    CHECK(pump.opened);
    CHECK(pump.armedCalls >= 1);
    const RenderLaneStats stats = lane.Stats();
    CHECK(stats.slotWaits == 1);
    CHECK(stats.pumpCalls >= pump.armedCalls);
    CHECK(third.Value().SlotIndex() == 0);
    lane.AbandonFrame(Move(third.Value()));
    // lane이 두 번째 프레임까지 제출한 뒤(표지) 남은 GPU 작업을 모두 끝낸다.
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    device.CompleteAll();
    CHECK(lane.Shutdown());
    CHECK(device.PendingRetireCount() == 0);
}

// slot이 셋이어도 상한이 2이면 두 프레임 앞의 GPU 완료를 기다리고, 상한을 3으로 올리면 기다리지
// 않는다.
void FramesInFlightScenario(RenderLaneMode mode) noexcept {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    TestProcessor processor;
    GatePump pump;
    pump.device = &device;
    RenderLaneConfig config = MakeConfig(mode, processor);
    config.frameSlots = 3;
    config.pump = {&GatePump::Pump, &pump};
    RenderLane lane(allocator, device);
    CHECK(lane.SetFramesInFlight(2).Error() == ErrorCode::ShuttingDown);
    REQUIRE(lane.Start(config));
    CHECK(lane.FramesInFlight() == 3);
    CHECK(lane.SetFramesInFlight(1).Error() == ErrorCode::InvalidArgument);
    CHECK(lane.SetFramesInFlight(4).Error() == ErrorCode::InvalidArgument);
    CHECK(lane.FramesInFlight() == 3);
    REQUIRE(lane.SetFramesInFlight(2));
    CHECK(lane.FramesInFlight() == 2);
    for (uint32 frame = 0; frame < 2; ++frame) {
        auto ticket = lane.BeginFrame();
        REQUIRE(ticket);
        REQUIRE(lane.SubmitFrame(Move(ticket.Value()), ScenePacket{}, &DrawScene));
    }

    CHECK(lane.Stats().slotWaits == 0);
    // 세 번째 slot은 비어 있지만 첫 프레임이 GPU에 남아 있다.
    pump.armed = true;
    auto third = lane.BeginFrame();
    REQUIRE(third);
    CHECK(pump.opened);
    CHECK(lane.Stats().slotWaits == 1);
    CHECK(third.Value().SlotIndex() == 2);
    REQUIRE(lane.SubmitFrame(Move(third.Value()), ScenePacket{}, &DrawScene));

    // 둘째와 셋째가 GPU에 남아 있다. 상한이 3이면 넷째는 첫 프레임의 slot을 바로 받는다.
    REQUIRE(lane.SetFramesInFlight(3));
    auto fourth = lane.BeginFrame();
    REQUIRE(fourth);
    CHECK(lane.Stats().slotWaits == 1);
    CHECK(fourth.Value().SlotIndex() == 0);
    lane.AbandonFrame(Move(fourth.Value()));
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    device.CompleteAll();
    CHECK(lane.Shutdown());
    CHECK(device.PendingRetireCount() == 0);
}

// 엔진 종료 hook으로 렌더 lane 종료 순서(5.5절)를 잇는다(CP6).
class LaneHooks final : public EngineLoopHooks {
public:
    explicit LaneHooks(RenderLane& lane) noexcept : lane_(lane) {
    }

    void EndFrame(Engine& engine) noexcept override {
        (void)engine;
        auto ticket = lane_.BeginFrame();
        if (!ticket) {
            frameErrors_++;
            return;
        }

        auto items = lane_.Arena(ticket.Value()).TryNewArray<DrawItem>(2);
        if (!items || !lane_.SubmitFrame(Move(ticket.Value()),
                                         ScenePacket{items.Value(), RenderHandle{}}, &DrawScene)) {
            frameErrors_++;
        }
    }

    void BeginShutdown(Engine& engine) noexcept override {
        (void)engine;
        steps[stepCount++] = 1;
        lane_.BlockFrames();
    }

    Result<void> CompleteInFlightWork(Engine& engine) noexcept override {
        (void)engine;
        steps[stepCount++] = 2;
        return lane_.WaitFramesIdle();
    }

    Result<uint64> DrainShutdownCleanup(Engine& engine) noexcept override {
        (void)engine;
        steps[stepCount++] = 3;
        if (drains_++ != 0) {
            return lane_.DrainRetires();
        }

        // 첫 drain은 "최종 GC가 파괴한 에셋"이 낸 Retire를 흉내 낸다. lane thread가
        // DrainRetires보다 먼저 끝낸 것은 DrainRetires의 결과에 없으므로, 내기 전부터 센 수를
        // 돌려준다.
        const uint64 completedBefore = lane_.Stats().retiresCompleted;
        for (RenderHandle handle : gcHandles) {
            auto retired = lane_.Retire(handle);
            (void)retired;
        }

        auto drained = lane_.DrainRetires();
        if (!drained) {
            return drained;
        }

        return Result<uint64>::Success(lane_.Stats().retiresCompleted - completedBefore);
    }

    Result<void> VerifyShutdownClosure(Engine& engine) noexcept override {
        (void)engine;
        steps[stepCount++] = 4;
        return lane_.CloseResources();
    }

    Result<void> StopExecutors(Engine& engine) noexcept override {
        (void)engine;
        steps[stepCount++] = 5;
        return lane_.Stop();
    }

    RenderHandle gcHandles[2];
    uint32 steps[16] = {};
    uint32 stepCount = 0;
    uint32 frameErrors_ = 0;

private:
    RenderLane& lane_;
    uint32 drains_ = 0;
};

void EngineShutdownScenario(RenderLaneMode mode) noexcept {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    TestProcessor processor;
    CompletingPump pump;
    pump.device = &device;
    RenderLaneConfig config = MakeConfig(mode, processor);
    config.pump = {&CompletingPump::Pump, &pump};
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(config));
    LaneHooks hooks(lane);
    // GC가 회수할 에셋의 GPU 자원 둘이다.
    for (RenderHandle& handle : hooks.gcHandles) {
        auto reserved = lane.ReserveHandle(RenderResourceKind::Texture);
        REQUIRE(reserved);
        handle = reserved.Value();
        const uint8 pixels[16] = {};
        auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
        REQUIRE(blob);
        REQUIRE(
            lane.PostResource(TextureUpload{handle, 2, Move(blob.Value())}, &CreateTextureOnLane));
    }

    {
        EngineConfig engineConfig;
        engineConfig.modules = &test::ProcessModules();
        engineConfig.hooks = &hooks;
        engineConfig.fixedFrameDeltaSeconds = 1.0 / 60.0;
        engineConfig.maxFrames = 3;
        Engine engine(allocator);
        REQUIRE(engine.Initialize(engineConfig));
        REQUIRE(engine.Run());
        // 마지막 프레임은 GPU에서 아직 끝나지 않았다(펌프만 완료를 연다).
        CHECK(lane.Stats().framesCompleted < 3);
        CHECK(engine.Shutdown());
        CHECK(engine.State() == EngineState::Stopped);
    }

    CHECK(hooks.frameErrors_ == 0);
    // BeginShutdown → CompleteInFlightWork → drain(Retire 2건) → drain(0건, 닫힘) → closure →
    // 실행기 종료.
    const uint32 expected[] = {1, 2, 3, 3, 4, 5};
    REQUIRE(hooks.stepCount == 6);
    for (uint32 index = 0; index < 6; ++index) {
        CHECK(hooks.steps[index] == expected[index]);
    }

    const RenderLaneStats stats = lane.Stats();
    CHECK(!stats.running);
    CHECK(stats.framesCompleted == 3);
    CHECK(stats.retiresCompleted == 2);
    CHECK(stats.retiresPending == 0);
    CHECK(stats.tasksPosted == stats.tasksCompleted);
    CHECK(stats.drains[static_cast<uint32>(RenderDrainReason::Shutdown)] == 1);
    CHECK(lane.Handles().Count() == 0);
    CHECK(device.PendingRetireCount() == 0);
    CHECK(device.IsOwnerThread());
    if (mode == RenderLaneMode::Thread) {
        CHECK(stats.ownershipReturned);
    }

    // 스왑체인은 lane 종료(창 파괴 전)에 Retire되었다.
    bool swapChainRetired = false;
    for (const RecordingDevice::Call& call : device.Calls()) {
        swapChainRetired = swapChainRetired || call.op == RecordingDevice::Op::RetireSwapChain;
    }

    CHECK(swapChainRetired);
}

} // namespace

TEST(RenderLane_InlineAndThreadModesProduceTheSameDeviceCalls) {
    SystemAllocator allocator;
    RecordingDevice inlineDevice(allocator);
    orderLog = {};
    REQUIRE(RunScenario(RenderLaneMode::Inline, inlineDevice, allocator));
    const OrderLog inlineOrder = orderLog;
    RecordingDevice threadDevice(allocator);
    orderLog = {};
    REQUIRE(RunScenario(RenderLaneMode::Thread, threadDevice, allocator));
    const OrderLog threadOrder = orderLog;

    // 재진입 게시(102)는 이미 게시된 작업(10) 뒤에 실행된다.
    const uint32 expectedOrder[] = {1, 2, 3, 10, 102};
    REQUIRE(inlineOrder.count == 5 && threadOrder.count == 5);
    for (uint32 index = 0; index < 5; ++index) {
        CHECK(inlineOrder.values[index] == expectedOrder[index]);
        CHECK(threadOrder.values[index] == expectedOrder[index]);
    }

    const Span<const RecordingDevice::Call> inlineCalls = inlineDevice.Calls();
    const Span<const RecordingDevice::Call> threadCalls = threadDevice.Calls();
    REQUIRE(inlineCalls.Size() == threadCalls.Size());
    bool same = true;
    for (usize index = 0; index < inlineCalls.Size(); ++index) {
        same = same && inlineCalls[index] == threadCalls[index];
    }

    CHECK(same);
    CHECK(inlineCalls.Size() > 30);
    CHECK(inlineDevice.OwnershipTransfers() == 0);
    // Thread 모드는 시작 때 lane이, 종료 때 게임 lane이 소유권을 잡는다.
    CHECK(threadDevice.OwnershipTransfers() == 2);
    CHECK(inlineDevice.RejectedCalls() == 0 && threadDevice.RejectedCalls() == 0);
}

TEST(RenderLane_ThirdSlotWaitsForGpuCompletionWhilePumping) {
    SlotWaitScenario(RenderLaneMode::Inline);
    SlotWaitScenario(RenderLaneMode::Thread);
}

TEST(RenderLane_FramesInFlightLimitsTheSlots) {
    FramesInFlightScenario(RenderLaneMode::Inline);
    FramesInFlightScenario(RenderLaneMode::Thread);
}

TEST(RenderLane_OnlyRegisteredTypesCrossTheLane) {
    static_assert(!LaneTransferable<Unregistered>);
    static_assert(!LaneTransferable<ScenePacket&>);
    static_assert(LaneTransferable<ScenePacket>);
    static_assert(LaneTransferable<RenderHandle>);
    static_assert(LaneTransferable<RenderBlob>);
    // 등록하지 않은 값을 받는 lane 작업은 만들 수 없다(컴파일 오류).
    static_assert(!CanPostResource<Unregistered>);
    static_assert(CanPostResource<OrderMark>);
    // ObjectRef는 이동할 수 없으므로 그 필드를 가진 struct는 등록해도 C++ 타입 검사가 거부한다.
    static_assert(!LaneTransferable<rocks::reflection_fixture::ArraySlot>);

    SystemAllocator allocator;
    RecordingDevice device(allocator);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Inline, processor)));
    rocks::reflection_fixture::ArrayTag tag(allocator);
    CHECK(lane.PostResource(Move(tag), &NoOp));
    // 이동할 수 있는 Object 참조(WeakObjectRef) 필드가 있는 등록 타입은 Development 검사가 거부한다
    // (Release는 검사 생략).
    rocks::reflection_fixture::WeakLink link;
    auto posted = lane.PostResource(Move(link), &NoOpLink);
    if constexpr (IsReleaseBuild) {
        CHECK(posted);
    } else {
        CHECK(posted.Error() == ErrorCode::InvalidArgument);
    }

    CHECK(lane.Shutdown());
}

TEST(RenderLane_EngineShutdownOrderClosesInFlightFramesAndRetires) {
    EngineShutdownScenario(RenderLaneMode::Inline);
    EngineShutdownScenario(RenderLaneMode::Thread);
}

namespace {

// lane에 지금까지 게시한 작업이 target개가 될 때까지 기다린다(종료하는 게임 lane이 마커를 더
// 게시한다 — 시간이 아니라 게시 수로 정해진다).
void WaitPostedTasks(const RenderLane& lane, uint64 target) noexcept {
    while (lane.Stats().tasksPosted < target) {
        platform::YieldThread();
    }
}

// 뒤에 선 Retire 작업을 붙든다: 이 작업과 그 Retire 말고 하나가 더 게시될 때까지 lane을 세운다.
void HoldLane(RenderLaneContext& context, OrderMark& mark) noexcept {
    (void)mark;
    constexpr uint64 HeldTasks = 3;
    WaitPostedTasks(context.Lane(), context.Lane().Stats().tasksCompleted + HeldTasks);
}

// 게임 lane이 종료 작업 뒤에 마커를 게시한 다음에야 handle을 Retire하는 처리기다.
class LateRetireProcessor final : public RenderLaneProcessor {
public:
    Result<void> OnLaneStart(RenderLaneContext& context) noexcept override {
        (void)context;
        return Result<void>::Success();
    }

    void OnLaneStop(RenderLaneContext& context) noexcept override {
        // 실행 중인 이 작업 말고 하나가 더 게시되었다 — 게임 lane의 마커다.
        constexpr uint64 StopAndMarker = 2;
        RenderLane& lane = context.Lane();
        WaitPostedTasks(lane, lane.Stats().tasksCompleted + StopAndMarker);
        held = lane.PostResource(OrderMark{}, &HoldLane).IsOk();
        retired = lane.Retire(handle).IsOk();
    }

    RenderHandle handle;
    bool held = false;
    bool retired = false;
};

} // namespace

namespace {

// 시작 작업을 gate가 열릴 때까지 붙잡는 처리기다.
class SlowStartProcessor final : public RenderLaneProcessor {
public:
    Result<void> OnLaneStart(RenderLaneContext& context) noexcept override {
        (void)context;
        (void)gate.Wait();
        return Result<void>::Success();
    }

    // 상한을 두 번 넘긴 뒤에 시작 작업을 놓는다.
    static void Pump(void* context) noexcept {
        auto& self = *static_cast<SlowStartProcessor*>(context);
        if (self.lane->Stats().startupWaitReports >= 2) {
            self.gate.Signal();
        }
    }

    RenderLane* lane = nullptr;
    platform::ManualResetEvent gate;
};

} // namespace

// 시작 작업이 대기 진단 상한보다 오래 걸려도 첫 BeginFrame은 실패하지 않고 끝까지 기다린다.
TEST(RenderLane_SlowStartIsNotAHang) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    SlowStartProcessor processor;
    RenderLane lane(allocator, device);
    processor.lane = &lane;
    RenderLaneConfig config;
    config.mode = RenderLaneMode::Thread;
    config.processor = &processor;
    config.pump = {&SlowStartProcessor::Pump, &processor};
    config.hangTimeoutMs = 1;
    REQUIRE(lane.Start(config));
    auto ticket = lane.BeginFrame();
    CHECK(ticket);
    if (ticket) {
        lane.AbandonFrame(Move(ticket.Value()));
    }

    const RenderLaneStats stats = lane.Stats();
    CHECK(stats.startupWaitReports >= 2);
    CHECK(stats.hangReports == 0);
    // 종료 대기는 상한(1 ms)을 넘겨도 실패하지 않는다.
    CHECK(lane.Shutdown());
    CHECK(!lane.Stats().running);
}

// WaitReady도 느린 시작을 끝까지 기다리고, 끝난 뒤에는 바로 돌아온다. 시작 전·종료 뒤에는 기다릴
// 것이 없다.
TEST(RenderLane_WaitReadyOutlastsSlowStart) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    SlowStartProcessor processor;
    RenderLane lane(allocator, device);
    processor.lane = &lane;
    CHECK(lane.WaitReady().Error() == ErrorCode::ShuttingDown);
    CHECK(lane.BeginFrame().Error() == ErrorCode::ShuttingDown);
    RenderLaneConfig config;
    config.mode = RenderLaneMode::Thread;
    config.processor = &processor;
    config.pump = {&SlowStartProcessor::Pump, &processor};
    config.hangTimeoutMs = 1;
    REQUIRE(lane.Start(config));
    CHECK(lane.WaitReady());
    CHECK(lane.IsReady());
    const RenderLaneStats started = lane.Stats();
    CHECK(started.startupWaitReports >= 2);
    CHECK(started.hangReports == 0);
    CHECK(lane.WaitReady());
    CHECK(lane.Stats().pumpCalls == started.pumpCalls);
    // 종료 대기는 상한(1 ms)을 넘겨도 실패하지 않는다.
    CHECK(lane.Shutdown());
    CHECK(lane.WaitReady().Error() == ErrorCode::ShuttingDown);
}

namespace {

// lane을 붙잡는 작업의 처리기다. 막힌 위치를 두 번 남긴 뒤에 놓는다.
class StalledProcessor final : public RenderLaneProcessor {
public:
    static void Hold(RenderLaneContext& context, OrderMark& mark) noexcept {
        (void)mark;
        (void)static_cast<StalledProcessor*>(context.Processor())->gate.Wait();
    }

    static void Pump(void* context) noexcept {
        auto& self = *static_cast<StalledProcessor*>(context);
        if (self.lane->Stats().stallReports >= 2) {
            self.gate.Signal();
        }
    }

    RenderLane* lane = nullptr;
    platform::ManualResetEvent gate;
};

} // namespace

// 게임 lane이 막힌 렌더 lane을 기다리면 그 위치를 되풀이해 남긴다. 대기는 실패하지 않는다.
TEST(RenderLane_ReportsWhereAStalledLaneStands) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    StalledProcessor processor;
    RenderLane lane(allocator, device);
    processor.lane = &lane;
    RenderLaneConfig config;
    config.mode = RenderLaneMode::Thread;
    config.processor = &processor;
    config.pump = {&StalledProcessor::Pump, &processor};
    config.hangTimeoutMs = 0;
    config.stallReportMs = 1;
    REQUIRE(lane.Start(config));
    REQUIRE(lane.WaitReady());
    REQUIRE(lane.PostResource(OrderMark{}, &StalledProcessor::Hold));
    auto marker = lane.PostMarker();
    REQUIRE(marker);
    CHECK(lane.WaitMarker(marker.Value()));
    CHECK(lane.Stats().stallReports >= 2);
    CHECK(lane.Stats().hangReports == 0);
    CHECK(lane.Shutdown());
}

namespace {

// lane을 붙잡는 작업의 처리기다. 대기 진단 상한을 정한 횟수만큼 넘긴 뒤에 놓는다.
class HeldProcessor final : public RenderLaneProcessor {
public:
    static void Hold(RenderLaneContext& context, OrderMark& mark) noexcept {
        (void)mark;
        (void)static_cast<HeldProcessor*>(context.Processor())->gate.Wait();
    }

    // 그리지 않는 프레임이다.
    static void EmptyFrame(RenderFrameContext& context, OrderMark& mark) noexcept {
        (void)context;
        (void)mark;
    }

    static void Pump(void* context) noexcept {
        auto& self = *static_cast<HeldProcessor*>(context);
        if (self.lane->Stats().hangReports >= self.releaseAfter) {
            self.gate.Signal();
        }
    }

    RenderLane* lane = nullptr;
    uint64 releaseAfter = 0;
    platform::ManualResetEvent gate;
};

RenderLaneConfig HeldConfig(HeldProcessor& processor, RenderLane& lane, uint64 releaseAfter) {
    processor.lane = &lane;
    processor.releaseAfter = releaseAfter;
    RenderLaneConfig config;
    config.mode = RenderLaneMode::Thread;
    config.processor = &processor;
    config.pump = {&HeldProcessor::Pump, &processor};
    config.hangTimeoutMs = 1;
    config.stallReportMs = 0;
    return config;
}

} // namespace

// 프레임 slot을 기다리던 BeginFrame은 상한에서 실패한다. 이어서 낸 프레임을 기다리는 대기는 상한을
// 넘겨도 실패하지 않는다. 호출자가 그 뒤에 프레임이 읽던 메모리를 놓기 때문이다.
TEST(RenderLane_WaitFramesIdleOutlastsTheHangLimit) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    HeldProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(HeldConfig(processor, lane, 3)));
    REQUIRE(lane.WaitReady());
    REQUIRE(lane.PostResource(OrderMark{}, &HeldProcessor::Hold));
    for (uint32 frame = 0; frame < DefaultFrameSlots; ++frame) {
        auto ticket = lane.BeginFrame();
        REQUIRE(ticket);
        REQUIRE(lane.SubmitFrame(Move(ticket.Value()), OrderMark{}, &HeldProcessor::EmptyFrame));
    }

    CHECK(lane.BeginFrame().Error() == ErrorCode::DependencyFailed);
    CHECK(lane.Stats().hangReports == 1);
    CHECK(lane.Stats().framesProcessed == 0);
    lane.BlockFrames();
    CHECK(lane.WaitFramesIdle());
    const RenderLaneStats stats = lane.Stats();
    CHECK(stats.hangReports >= 3);
    CHECK(stats.framesProcessed == DefaultFrameSlots);
    CHECK(stats.framesCompleted == DefaultFrameSlots);
    CHECK(lane.Shutdown());
}

// 표지 대기도 상한을 넘겨 끝까지 기다린다.
TEST(RenderLane_WaitMarkerOutlastsTheHangLimit) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    HeldProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(HeldConfig(processor, lane, 2)));
    REQUIRE(lane.WaitReady());
    REQUIRE(lane.PostResource(OrderMark{}, &HeldProcessor::Hold));
    auto marker = lane.PostMarker();
    REQUIRE(marker);
    CHECK(lane.WaitMarker(marker.Value()));
    CHECK(lane.IsReached(marker.Value()));
    CHECK(lane.Stats().hangReports >= 2);
    CHECK(lane.Shutdown());
}

// 전체 종료도 붙잡힌 작업이 끝날 때까지 기다려 성공으로 닫는다.
TEST(RenderLane_ShutdownOutlastsTheHangLimit) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    HeldProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(HeldConfig(processor, lane, 2)));
    REQUIRE(lane.WaitReady());
    REQUIRE(lane.PostResource(OrderMark{}, &HeldProcessor::Hold));
    CHECK(lane.Shutdown());
    const RenderLaneStats stats = lane.Stats();
    CHECK(stats.hangReports >= 2);
    CHECK(stats.tasksPosted == stats.tasksCompleted);
    CHECK(!stats.running);
}

// 소프트웨어 장치는 상한이 길다. 끈 것(0)과 더 긴 설정은 그대로다.
TEST(RenderLane_SoftwareDevicesWaitLongerBeforeReportingAHang) {
    CHECK(HangTimeoutFor(DefaultHangTimeoutMs, false) == DefaultHangTimeoutMs);
    CHECK(HangTimeoutFor(DefaultHangTimeoutMs, true) == SoftwareHangTimeoutMs);
    CHECK(HangTimeoutFor(0, true) == 0);
    CHECK(HangTimeoutFor(SoftwareHangTimeoutMs + 1, true) == SoftwareHangTimeoutMs + 1);
}

// 종료 작업(OnLaneStop)이 lane 안에서 게시한 Retire는 게임 lane이 앞서 게시한 마커보다 뒤에 선다.
// Shutdown은 그 Retire까지 끝내고 남은 handle이 없다고 답해야 한다.
TEST(RenderLane_ShutdownWaitsForRetiresPostedByLaneStop) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    LateRetireProcessor processor;
    RenderLane lane(allocator, device);
    RenderLaneConfig config;
    config.mode = RenderLaneMode::Thread;
    config.processor = &processor;
    config.hangTimeoutMs = 0;
    REQUIRE(lane.Start(config));
    auto reserved = lane.ReserveHandle(RenderResourceKind::Texture);
    REQUIRE(reserved);
    processor.handle = reserved.Value();
    const uint8 pixels[16] = {};
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(blob);
    REQUIRE(lane.PostResource(TextureUpload{processor.handle, 2, Move(blob.Value())},
                              &CreateTextureOnLane));

    CHECK(lane.Shutdown());
    CHECK(processor.held && processor.retired);
    const RenderLaneStats stats = lane.Stats();
    CHECK(stats.liveHandles == 0);
    CHECK(stats.retiresCompleted == 1);
    CHECK(stats.retiresPending == 0);
    CHECK(lane.Handles().Count() == 0);
}

TEST(RenderLane_ResizeDuringOwnershipTransferRunsAsSurfaceTask) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    // lane이 소유권을 잡는 순간을 막는다. 그 사이 게시한 resize는 소유권을 얻은 뒤 실행되어야 한다.
    device.GateAcquire();
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    CHECK(!device.IsOwnerThread());
    REQUIRE(lane.PostSurface(SurfaceResize{128, 64}, &ResizeOnLane));
    device.OpenAcquire();
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    CHECK(lane.IsReady());
    CHECK(device.FailedResizes() == 0);
    CHECK(device.RejectedCalls() == 0);
    bool resized = false;
    for (const RecordingDevice::Call& call : device.Calls()) {
        resized = resized || (call.op == RecordingDevice::Op::ResizeSwapChain &&
                              call.value == ((uint64{128} << 32) | 64u));
    }

    CHECK(resized);
    CHECK(lane.Stats().drains[static_cast<uint32>(RenderDrainReason::Test)] == 1);
    CHECK(lane.Shutdown());
    CHECK(device.IsOwnerThread());
}

namespace {

struct LostWaiter {
    RecordingDevice* device = nullptr;
    graphics::GpuFencePoint point;
    platform::ManualResetEvent started;
    ErrorCode error = ErrorCode::None;

    static void Run(void* raw) noexcept {
        auto* self = static_cast<LostWaiter*>(raw);
        self->started.Signal();
        auto waited = self->device->WaitFence(self->point, platform::InfiniteTimeout);
        self->error = waited ? ErrorCode::None : waited.Error();
    }
};

} // namespace

TEST(RenderLane_DeviceLossFailsTheNextSlotAndWakesFenceWaiters) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    auto ticket = lane.BeginFrame();
    REQUIRE(ticket);
    REQUIRE(lane.SubmitFrame(Move(ticket.Value()), ScenePacket{}, &DrawScene));
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    const graphics::GpuFencePoint point = device.LastSubmittedFence();
    REQUIRE(!point.IsNull());

    LostWaiter waiter;
    waiter.device = &device;
    waiter.point = point;
    platform::Thread thread;
    REQUIRE(thread.Start(&LostWaiter::Run, &waiter) == platform::ThreadStatus::Success);
    REQUIRE(waiter.started.Wait() == platform::WaitResult::Signaled);
    device.InjectLost();
    REQUIRE(thread.Join() == platform::ThreadStatus::Success);
    CHECK(waiter.error == ErrorCode::Destroyed);

    auto next = lane.BeginFrame();
    CHECK(next.Error() == ErrorCode::Destroyed);
    CHECK(lane.Failure() == ErrorCode::Destroyed);
    Array<RenderNotice> notices(allocator);
    REQUIRE(lane.Notices().TakeAll(notices));
    bool lostNotice = false;
    for (const RenderNotice& notice : notices) {
        lostNotice = lostNotice || notice.kind == RenderNoticeKind::DeviceLost;
    }

    CHECK(lostNotice);
    // 손실 뒤에도 종료는 끝까지 진행하고 오류를 보고한다.
    CHECK(lane.Shutdown().Error() == ErrorCode::Destroyed);
    CHECK(!lane.Stats().running);
}

TEST(RenderHandleTable_ReserveBindRetireRemove) {
    SystemAllocator allocator;
    RenderHandleTable table(allocator);
    auto handle = table.Reserve(RenderResourceKind::Texture);
    REQUIRE(handle);
    CHECK(table.State(handle.Value()).Value() == RenderResourceState::Pending);
    CHECK(table.Texture(handle.Value()).Error() == ErrorCode::NotFound);
    CHECK(table.Buffer(handle.Value()).Error() == ErrorCode::TypeMismatch);
    graphics::TextureHandle device{SlotHandle{3, 1}};
    REQUIRE(table.BindTexture(handle.Value(), device));
    CHECK(table.Texture(handle.Value()).Value() == device);
    CHECK(table.BindTexture(handle.Value(), device).Error() == ErrorCode::InvalidArgument);
    auto retired = table.BeginRetire(handle.Value());
    REQUIRE(retired);
    CHECK(retired.Value().device == device.slot);
    CHECK(table.BeginRetire(handle.Value()).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Texture(handle.Value()).Error() == ErrorCode::NotFound);
    REQUIRE(table.Remove(handle.Value()));
    CHECK(table.State(handle.Value()).Error() == ErrorCode::StaleHandle);
    CHECK(table.Count() == 0);

    auto failed = table.Reserve(RenderResourceKind::Buffer);
    REQUIRE(failed);
    REQUIRE(table.MarkFailed(failed.Value(), ErrorCode::OutOfMemory));
    CHECK(table.State(failed.Value()).Value() == RenderResourceState::Failed);
    CHECK(table.Remove(failed.Value()).Error() == ErrorCode::InvalidArgument);
}

// mip 전송의 게시(TextureStreaming 5.6절): handle은 그대로이고 가리키는 장치 텍스처만 바뀐다.
TEST(RenderHandleTable_ExchangeTextureKeepsTheHandle) {
    SystemAllocator allocator;
    RenderHandleTable table(allocator);
    const graphics::TextureHandle first{SlotHandle{3, 1}};
    const graphics::TextureHandle second{SlotHandle{4, 1}};
    auto handle = table.Reserve(RenderResourceKind::Texture);
    REQUIRE(handle);
    // 아직 이어지지 않은 handle은 바꿀 것이 없다.
    CHECK(table.ExchangeTexture(handle.Value(), second).Error() == ErrorCode::NotFound);
    REQUIRE(table.BindTexture(handle.Value(), first));

    auto exchanged = table.ExchangeTexture(handle.Value(), second);
    REQUIRE(exchanged);
    CHECK(exchanged.Value() == first);
    CHECK(table.Texture(handle.Value()).Value() == second);
    CHECK(table.State(handle.Value()).Value() == RenderResourceState::Ready);

    // null 텍스처는 받지 않고 지금 것을 지킨다.
    CHECK(table.ExchangeTexture(handle.Value(), graphics::TextureHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(table.Texture(handle.Value()).Value() == second);

    // Retire는 바꾼 뒤의 텍스처를 넘긴다.
    auto retired = table.BeginRetire(handle.Value());
    REQUIRE(retired);
    CHECK(retired.Value().device == second.slot);
    CHECK(table.ExchangeTexture(handle.Value(), first).Error() == ErrorCode::ShuttingDown);
    REQUIRE(table.Remove(handle.Value()));
    CHECK(table.ExchangeTexture(handle.Value(), first).Error() == ErrorCode::StaleHandle);
}

// 기록이 옛 텍스처를 쓰는 동안(lease)에는 바꾸지 않고, 놓은 뒤에는 바꾼다.
TEST(RenderHandleTable_ExchangeTextureWaitsForLeases) {
    SystemAllocator allocator;
    RenderHandleTable table(allocator);
    const graphics::TextureHandle first{SlotHandle{3, 1}};
    const graphics::TextureHandle second{SlotHandle{4, 1}};
    auto handle = table.Reserve(RenderResourceKind::Texture);
    REQUIRE(handle);
    REQUIRE(table.BindTexture(handle.Value(), first));
    auto lease = table.AcquireLease(handle.Value(), RenderResourceKind::Texture);
    REQUIRE(lease);
    CHECK(table.ExchangeTexture(handle.Value(), second).Error() == ErrorCode::Busy);
    CHECK(table.Texture(handle.Value()).Value() == first);
    table.ReleaseLease(lease.Value());
    CHECK(table.ExchangeTexture(handle.Value(), second));
    // 새 lease는 새 텍스처를 준다.
    auto next = table.AcquireLease(handle.Value(), RenderResourceKind::Texture);
    REQUIRE(next);
    CHECK(next.Value().device == second.slot);
    table.ReleaseLease(next.Value());
}

// 다른 종류의 handle과 장치 텍스처의 소유자가 따로 있는 handle은 바꾸지 않는다.
TEST(RenderHandleTable_ExchangeTextureRejectsForeignOwners) {
    struct Sink final : RenderRetireSink {
        void OnRenderRetire(RenderHandle, RenderResourceKind, SlotHandle,
                            graphics::GpuFencePoint) noexcept override {
        }
    };

    SystemAllocator allocator;
    RenderHandleTable table(allocator);
    const graphics::TextureHandle first{SlotHandle{3, 1}};
    const graphics::TextureHandle second{SlotHandle{4, 1}};
    auto buffer = table.Reserve(RenderResourceKind::Buffer);
    REQUIRE(buffer);
    REQUIRE(table.BindBuffer(buffer.Value(), graphics::BufferHandle{SlotHandle{5, 1}}));
    CHECK(table.ExchangeTexture(buffer.Value(), second).Error() == ErrorCode::TypeMismatch);

    Sink sink;
    auto pooled = table.Reserve(RenderResourceKind::Texture);
    REQUIRE(pooled);
    REQUIRE(table.BindTexture(pooled.Value(), first, &sink));
    CHECK(table.ExchangeTexture(pooled.Value(), second).Error() == ErrorCode::InvalidArgument);
    CHECK(table.Texture(pooled.Value()).Value() == first);
    table.DetachRetireSink(pooled.Value(), &sink);
    CHECK(table.ExchangeTexture(pooled.Value(), second));
}

// 시험 장치의 mip 복사도 장치 규칙을 따른다(전송 시험의 기반).
TEST(RecordingDevice_CopyTextureMipsFollowsDeviceRules) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    graphics::TextureDesc desc;
    desc.width = 8;
    desc.height = 8;
    desc.format = graphics::PixelFormat::RGBA8Unorm;
    desc.mipLevels = 4;
    desc.deferredContents = true;
    const uint8 pixels[4] = {};
    CHECK(device.CreateTexture(desc, Span<const uint8>(pixels, sizeof(pixels))).Error() ==
          ErrorCode::InvalidArgument);
    auto large = device.CreateTexture(desc, {});
    desc.width = 4;
    desc.height = 4;
    desc.mipLevels = 3;
    auto small = device.CreateTexture(desc, {});
    REQUIRE(large && small);
    REQUIRE(device.CopyTextureMips(large.Value(), 1, small.Value(), 0, 3));
    REQUIRE(device.MipCopies().Size() == 1);
    CHECK(device.MipCopies()[0].destination == large.Value());
    CHECK(device.MipCopies()[0].source == small.Value());
    CHECK(device.MipCopies()[0].destinationMip == 1 && device.MipCopies()[0].mipCount == 3);
    CHECK(device.CopyTextureMips(large.Value(), 0, small.Value(), 0, 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(device.CopyTextureMips(large.Value(), 0, large.Value(), 0, 1).Error() ==
          ErrorCode::InvalidArgument);
    device.Retire(small.Value());
    CHECK(device.CopyTextureMips(large.Value(), 1, small.Value(), 0, 3).Error() ==
          ErrorCode::StaleHandle);
    CHECK(device.MipCopies().Size() == 1);
}

TEST(RenderLane_ReadbackNoticeArrivesOnlyAfterGpuCompletion) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    device.SetReadbackFill(0x5a);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    auto texture = lane.ReserveHandle(RenderResourceKind::Texture);
    REQUIRE(texture);
    const uint8 pixels[16] = {};
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(blob);
    REQUIRE(lane.PostResource(TextureUpload{texture.Value(), 2, Move(blob.Value())},
                              &CreateTextureOnLane));
    // 갱신 작업은 lane FIFO 순서로 장치 갱신이 된다.
    auto update = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(update);
    REQUIRE(lane.UpdateTexture(texture.Value(), 0, Move(update.Value())));
    auto readback = lane.RequestReadback(texture.Value());
    REQUIRE(readback);
    REQUIRE(lane.Drain(RenderDrainReason::Test));

    // GPU 완료(fence gate) 전에는 결과도 통지도 없다.
    CHECK(lane.TakeReadback(readback.Value()).Error() == ErrorCode::NotFound);
    CHECK(lane.HasReadback(readback.Value()));
    Array<RenderNotice> notices(allocator);
    REQUIRE(lane.Notices().TakeAll(notices));
    bool early = false;
    for (const RenderNotice& notice : notices) {
        early = early || notice.kind == RenderNoticeKind::ReadbackReady;
    }

    CHECK(!early);
    device.CompleteAll();
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    notices.Clear();
    REQUIRE(lane.Notices().TakeAll(notices));
    bool ready = false;
    for (const RenderNotice& notice : notices) {
        ready = ready || (notice.kind == RenderNoticeKind::ReadbackReady &&
                          notice.frame == readback.Value() && notice.error == ErrorCode::None &&
                          notice.handle == texture.Value());
    }

    CHECK(ready);
    CHECK(lane.HasReadback(readback.Value()));
    auto result = lane.TakeReadback(readback.Value());
    REQUIRE(result);
    REQUIRE(result.Value().Size() == 16);
    CHECK(result.Value().View()[0] == 0x5a && result.Value().View()[15] == 0x5a);
    CHECK(lane.TakeReadback(readback.Value()).Error() == ErrorCode::NotFound);
    CHECK(!lane.HasReadback(readback.Value()));
    bool updated = false;
    for (const RecordingDevice::Call& call : device.Calls()) {
        updated = updated || call.op == RecordingDevice::Op::UpdateTexture;
    }

    CHECK(updated);
    REQUIRE(lane.Retire(texture.Value()));
    CHECK(lane.Shutdown());
}

// readback tag(Docs/Design/Renderer 49.4절 SP-RN2a): ReadbackReady 통지의 value가 요청의 tag다(기본
// 0). 요청 바로 뒤 Retire해도 lane FIFO라 복사가 먼저 실행되어 결과가 온다(렌더러가 picking 결과를
// 게시하고 곧바로 회수하는 순서).
TEST(RenderLane_ReadbackNoticeCarriesTag) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.SetReadbackFill(0x3c);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    RenderHandle textures[2];
    for (RenderHandle& texture : textures) {
        auto reserved = lane.ReserveHandle(RenderResourceKind::Texture);
        REQUIRE(reserved);
        texture = reserved.Value();
        const uint8 pixels[16] = {};
        auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
        REQUIRE(blob);
        REQUIRE(
            lane.PostResource(TextureUpload{texture, 2, Move(blob.Value())}, &CreateTextureOnLane));
    }

    constexpr uint64 Tag = 0x4B434950u;
    auto plain = lane.RequestReadback(textures[0]);
    auto tagged = lane.RequestReadback(textures[1], Tag);
    REQUIRE(plain && tagged);
    CHECK(plain.Value() != tagged.Value());
    REQUIRE(lane.Retire(textures[1]));
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    Array<RenderNotice> notices(allocator);
    REQUIRE(lane.Notices().TakeAll(notices));
    bool plainSeen = false;
    bool taggedSeen = false;
    for (const RenderNotice& notice : notices) {
        if (notice.kind != RenderNoticeKind::ReadbackReady || notice.error != ErrorCode::None) {
            continue;
        }

        plainSeen = plainSeen || (notice.frame == plain.Value() && notice.value == 0);
        taggedSeen = taggedSeen || (notice.frame == tagged.Value() && notice.value == Tag);
    }

    CHECK(plainSeen && taggedSeen);
    auto result = lane.TakeReadback(tagged.Value());
    REQUIRE(result);
    REQUIRE(result.Value().Size() == 16);
    CHECK(result.Value().View()[0] == 0x3c);
    REQUIRE(lane.Retire(textures[0]));
    CHECK(lane.Shutdown());
}

// mip과 layer는 장치 요청으로 그대로 간다. 놓은 요청은 통지도 결과도 없고 장치 버퍼가 남지 않는다:
// 복사를 제출하기 전, GPU를 기다리는 동안, 결과가 온 뒤의 세 때를 본다.
TEST(RenderLane_ReadbackImageAndCancel) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Inline, processor)));
    auto texture = lane.ReserveHandle(RenderResourceKind::Texture);
    const uint8 pixels[16] = {};
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    CHECK(texture && blob);
    const auto count = [&lane, &allocator]() noexcept {
        Array<RenderNotice> notices(allocator);
        CHECK(lane.Notices().TakeAll(notices));
        usize ready = 0;
        for (const RenderNotice& notice : notices) {
            ready += notice.kind == RenderNoticeKind::ReadbackReady ? 1u : 0u;
        }

        return ready;
    };
    if (texture && blob) {
        CHECK(lane.PostResource(TextureUpload{texture.Value(), 2, Move(blob.Value())},
                                &CreateTextureOnLane));
        // GPU를 기다리는 동안 놓는다. 장치 버퍼는 fence 뒤에 놓인다.
        auto waiting = lane.RequestReadback(texture.Value(), 5, 2, 3);
        CHECK(waiting && lane.Drain(RenderDrainReason::Test));
        CHECK(device.LastReadbackMip() == 2);
        CHECK(device.LastReadbackLayer() == 3);
        CHECK(device.LiveReadbacks() == 1);
        lane.CancelReadback(waiting ? waiting.Value() : 0);
        CHECK(!waiting || !lane.HasReadback(waiting.Value()));
        device.CompleteAll();
        CHECK(lane.Drain(RenderDrainReason::Test));
        CHECK(count() == 0);
        CHECK(device.LiveReadbacks() == 0);
        CHECK(!waiting || lane.TakeReadback(waiting.Value()).Error() == ErrorCode::NotFound);

        // 결과가 온 뒤에 놓는다. 이미 나간 통지는 그대로다.
        auto ready = lane.RequestReadback(texture.Value());
        CHECK(ready && lane.Drain(RenderDrainReason::Test));
        CHECK(device.LastReadbackMip() == 0 && device.LastReadbackLayer() == 0);
        device.CompleteAll();
        CHECK(lane.Drain(RenderDrainReason::Test));
        CHECK(count() == 1);
        lane.CancelReadback(ready ? ready.Value() : 0);
        CHECK(!ready || lane.TakeReadback(ready.Value()).Error() == ErrorCode::NotFound);

        // GPU에서 읽지 못한 번호에는 결과가 오지 않는다.
        auto failed = lane.RequestReadback(texture.Value());
        CHECK(failed && lane.Drain(RenderDrainReason::Test));
        device.SetReadbackWaitError(ErrorCode::OutOfMemory);
        device.CompleteAll();
        CHECK(lane.Drain(RenderDrainReason::Test));
        device.SetReadbackWaitError(ErrorCode::None);
        CHECK(count() == 1);
        CHECK(!failed || !lane.HasReadback(failed.Value()));
        CHECK(device.LiveReadbacks() == 0);

        // 모르는 번호는 무시하고, 뒤의 요청은 그대로 온다.
        lane.CancelReadback(NumericLimits<uint64>::Max());
        auto after = lane.RequestReadback(texture.Value());
        CHECK(after && lane.Drain(RenderDrainReason::Test));
        device.CompleteAll();
        CHECK(lane.Drain(RenderDrainReason::Test));
        CHECK(count() == 1);
        CHECK(after && lane.TakeReadback(after.Value()));
        CHECK(lane.Retire(texture.Value()));
    }

    CHECK(lane.Shutdown());
}

namespace {

void WaitGate(RenderLaneContext& context, GateMark& mark) noexcept {
    (void)context;
    (void)mark.gate->Wait();
}

} // namespace

// 복사를 제출하기 전에 놓으면 장치에 요청하지 않는다. lane이 앞 작업에서 막힌 동안 놓는다.
TEST(RenderLane_CancelReadbackBeforeCopy) {
    platform::ManualResetEvent gate;
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    auto texture = lane.ReserveHandle(RenderResourceKind::Texture);
    const uint8 pixels[16] = {};
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    CHECK(texture && blob);
    if (texture && blob) {
        CHECK(lane.PostResource(TextureUpload{texture.Value(), 2, Move(blob.Value())},
                                &CreateTextureOnLane));
        const bool held = lane.PostResource(GateMark{&gate}, &WaitGate).IsOk();
        CHECK(held);
        auto readback = lane.RequestReadback(texture.Value());
        CHECK(readback);
        lane.CancelReadback(readback ? readback.Value() : 0);
        gate.Signal();
        CHECK(lane.Drain(RenderDrainReason::Test));
        for (const RecordingDevice::Call& call : device.Calls()) {
            CHECK(call.op != RecordingDevice::Op::RequestReadback);
        }

        Array<RenderNotice> notices(allocator);
        CHECK(lane.Notices().TakeAll(notices));
        for (const RenderNotice& notice : notices) {
            CHECK(notice.kind != RenderNoticeKind::ReadbackReady);
        }

        CHECK(lane.Retire(texture.Value()));
    }

    CHECK(lane.Shutdown());
}

// 실패한 결과: 통지에 tag와 오류가 있고, lane에는 가져갈 결과가 남지 않는다. 결과를 보관할 자리를
// 할당하지 못해도 통지는 간다.
TEST(RenderLane_FailedReadbackNotifiesAndLeavesNothing) {
    constexpr uint64 Tag = 0x4B434950u;
    const auto findNotice = [](RenderLane& lane, Allocator& allocator, RenderNotice& out) noexcept {
        Array<RenderNotice> notices(allocator);
        CHECK(lane.Notices().TakeAll(notices));
        usize found = 0;
        for (const RenderNotice& notice : notices) {
            if (notice.kind == RenderNoticeKind::ReadbackReady) {
                out = notice;
                ++found;
            }
        }

        return found == 1;
    };
    SystemAllocator system;
    {
        // 만들어지지 않은 텍스처의 readback이다.
        RecordingDevice device(system);
        TestProcessor processor;
        RenderLane lane(system, device);
        REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
        auto texture = lane.ReserveHandle(RenderResourceKind::Texture);
        CHECK(texture);
        auto readback = lane.RequestReadback(texture ? texture.Value() : RenderHandle{}, Tag);
        CHECK(readback && lane.Drain(RenderDrainReason::Test));
        RenderNotice notice;
        CHECK(findNotice(lane, system, notice));
        CHECK(notice.error != ErrorCode::None && notice.value == Tag);
        CHECK(readback && notice.frame == readback.Value());
        CHECK(lane.TakeReadback(notice.frame).Error() == ErrorCode::NotFound);
        CHECK(!texture || lane.Retire(texture.Value()));
        CHECK(lane.Shutdown());
    }

    // 첫 할당은 결과 자리, 둘째는 통지 자리다.
    for (uint64 failure = 1; failure <= 3; ++failure) {
        test::NFailAllocator allocator(system);
        RecordingDevice device(system);
        TestProcessor processor;
        RenderLane lane(allocator, device);
        REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Inline, processor)));
        Array<RenderNotice> before(system);
        CHECK(lane.Notices().TakeAll(before));
        allocator.FailOnAttempt(failure);
        auto posted = lane.PostReadbackResult(RenderBlob{}, Tag);
        allocator.DisableFailure();
        CHECK(posted.IsOk() == (failure != 1));
        // 통지를 할당하지 못하면 Dropped가 오른다.
        CHECK(lane.Notices().Dropped() == (failure == 2 ? 1u : 0u));
        if (failure != 2) {
            RenderNotice notice;
            CHECK(findNotice(lane, system, notice));
            CHECK(notice.value == Tag);
            CHECK(notice.error == (failure == 1 ? ErrorCode::OutOfMemory : ErrorCode::None));
            CHECK(lane.TakeReadback(notice.frame).IsOk() == posted.IsOk());
        }

        CHECK(lane.Shutdown());
    }
}

// CPU 결과 게시(개정 92): 복사 없이 바로 ReadbackReady(value = tag)가 오고 TakeReadback이 그 byte를
// 한 번 준다. 번호는 GPU readback과 같은 순서 공간이다.
TEST(RenderLane_PostReadbackResultNotifiesWithTag) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    // 시작한 lane은 어느 길로 끝나든 Shutdown한다(돌고 있는 lane을 없애면 Fatal) — 단언은 CHECK로
    // 잇는다.
    constexpr uint64 Tag = 0x4B434950u;
    const uint8 bytes[3] = {7, 8, 9};
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(bytes, sizeof(bytes)));
    CHECK(blob);
    if (blob) {
        auto posted = lane.PostReadbackResult(Move(blob.Value()), Tag);
        CHECK(posted);
        Array<RenderNotice> notices(allocator);
        CHECK(lane.Notices().TakeAll(notices));
        bool seen = false;
        for (const RenderNotice& notice : notices) {
            seen = seen || (notice.kind == RenderNoticeKind::ReadbackReady &&
                            notice.error == ErrorCode::None && posted &&
                            notice.frame == posted.Value() && notice.value == Tag);
        }

        CHECK(seen);
        if (posted) {
            auto result = lane.TakeReadback(posted.Value());
            CHECK(result && result.Value().Size() == 3 && result.Value().View()[2] == 9);
            CHECK(lane.TakeReadback(posted.Value()).Error() == ErrorCode::NotFound);
        }
    }

    CHECK(lane.Shutdown());
}

// 사각형 갱신(6.2절 개정 85)은 lane FIFO에서 전체 갱신 뒤에 장치 UpdateTextureRegion이 되고 사각형·
// 행 간격·mip·byte 수를 그대로 넘긴다. Ready 전 handle(생성 작업 전)의 갱신은 버린다.
TEST(RenderLane_TextureRegionUpdateReachesDeviceInOrder) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    auto texture = lane.ReserveHandle(RenderResourceKind::Texture);
    REQUIRE(texture);
    constexpr uint32 RegionPitch = 12;
    constexpr uint32 RegionRows = 2;
    const uint8 pixels[RegionPitch * RegionRows] = {};
    auto early = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(early);
    const graphics::TextureRegion2D region{1, 2, 3, RegionRows};
    REQUIRE(lane.UpdateTextureRegion(texture.Value(), 0, region, RegionPitch, Move(early.Value())));
    auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(blob);
    REQUIRE(lane.PostResource(TextureUpload{texture.Value(), 2, Move(blob.Value())},
                              &CreateTextureOnLane));
    auto whole = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(whole);
    REQUIRE(lane.UpdateTexture(texture.Value(), 0, Move(whole.Value())));
    auto rect = RenderBlob::TryCopy(allocator, Span<const uint8>(pixels, sizeof(pixels)));
    REQUIRE(rect);
    REQUIRE(lane.UpdateTextureRegion(texture.Value(), 1, region, RegionPitch, Move(rect.Value())));
    REQUIRE(lane.Drain(RenderDrainReason::Test));

    int64 wholeAt = -1;
    int64 regionAt = -1;
    uint32 regionCalls = 0;
    const Span<const RecordingDevice::Call> calls = device.Calls();
    for (usize index = 0; index < calls.Size(); ++index) {
        if (calls[index].op == RecordingDevice::Op::UpdateTexture) {
            wholeAt = static_cast<int64>(index);
        }

        if (calls[index].op == RecordingDevice::Op::UpdateTextureRegion) {
            regionAt = static_cast<int64>(index);
            ++regionCalls;
            CHECK(calls[index].value == ((uint64{1} << 32) | sizeof(pixels)));
        }
    }

    CHECK(regionCalls == 1);
    CHECK(wholeAt >= 0 && regionAt > wholeAt);
    CHECK(device.LastTextureRegion() == region);
    CHECK(device.LastTextureRegionPitch() == RegionPitch);
    REQUIRE(lane.Retire(texture.Value()));
    CHECK(lane.Shutdown());
}

namespace {

// notices에서 kind 통지를 모은다.
void Gather(const Array<RenderNotice>& notices, RenderNoticeKind kind,
            Array<RenderNotice>& out) noexcept {
    for (const RenderNotice& notice : notices) {
        if (notice.kind == kind) {
            REQUIRE(out.TryPushBack(notice));
        }
    }
}

} // namespace

TEST(RenderLane_TimestampsArriveOnlyAfterGpuCompletion) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.HoldCompletions(true);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    auto ticket = lane.BeginFrame();
    REQUIRE(ticket);
    REQUIRE(lane.SubmitFrame(Move(ticket.Value()), TimedPacket{2}, &DrawTimed));
    REQUIRE(lane.Drain(RenderDrainReason::Test));

    // GPU 완료(fence gate) 전에는 timestamp 통지가 없다(미완료).
    Array<RenderNotice> notices(allocator);
    Array<RenderNotice> stamps(allocator);
    REQUIRE(lane.Notices().TakeAll(notices));
    Gather(notices, RenderNoticeKind::GpuTimestamp, stamps);
    CHECK(stamps.IsEmpty());

    device.CompleteAll();
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    notices.Clear();
    REQUIRE(lane.Notices().TakeAll(notices));
    Gather(notices, RenderNoticeKind::GpuTimestamp, stamps);
    REQUIRE(stamps.Size() == 2);
    CHECK(stamps[0].frame == 1 && stamps[0].value == RecordingDevice::TimestampTickStep);
    CHECK(stamps[1].frame == 2 && stamps[1].value == 2 * RecordingDevice::TimestampTickStep);
    CHECK(stamps[0].error == ErrorCode::None && stamps[1].error == ErrorCode::None);
    CHECK(processor.timestampError == ErrorCode::None);
    Array<RenderNotice> frames(allocator);
    Gather(notices, RenderNoticeKind::FrameCompleted, frames);
    REQUIRE(frames.Size() == 1);
    CHECK(frames[0].error == ErrorCode::None);
    // timestamp 통지는 같은 프레임의 FrameCompleted보다 먼저다.
    usize stampAt = 0;
    usize frameAt = 0;
    for (usize index = 0; index < notices.Size(); ++index) {
        stampAt = notices[index].kind == RenderNoticeKind::GpuTimestamp ? index : stampAt;
        frameAt = notices[index].kind == RenderNoticeKind::FrameCompleted ? index : frameAt;
    }

    CHECK(stampAt < frameAt);
    // marker는 timestamp 쌍을 감싸고, 열고 닫은 수가 같다.
    uint32 pushes = 0;
    uint32 pops = 0;
    for (const RecordingDevice::Call& call : device.Calls()) {
        pushes += call.op == RecordingDevice::Op::PushMarker ? 1u : 0u;
        pops += call.op == RecordingDevice::Op::PopMarker ? 1u : 0u;
    }

    CHECK(pushes == 1 && pops == 1);
    CHECK(lane.Shutdown());
}

TEST(RenderLane_UnsupportedTimestampsArePublishedAsNone) {
    SystemAllocator allocator;
    RecordingDevice device(allocator);
    device.SetTimestampsSupported(false);
    CHECK(!device.Info().timestamps && device.Info().timestampFrequency == 0);
    CHECK(!device.Info().clockCalibration);
    CHECK(device.CalibrateClocks().Error() == ErrorCode::Unsupported);
    TestProcessor processor;
    RenderLane lane(allocator, device);
    REQUIRE(lane.Start(MakeConfig(RenderLaneMode::Thread, processor)));
    auto ticket = lane.BeginFrame();
    REQUIRE(ticket);
    REQUIRE(lane.SubmitFrame(Move(ticket.Value()), TimedPacket{1}, &DrawTimed));
    REQUIRE(lane.Drain(RenderDrainReason::Test));
    Array<RenderNotice> notices(allocator);
    REQUIRE(lane.Notices().TakeAll(notices));
    Array<RenderNotice> stamps(allocator);
    Gather(notices, RenderNoticeKind::GpuTimestamp, stamps);
    Array<RenderNotice> frames(allocator);
    Gather(notices, RenderNoticeKind::FrameCompleted, frames);
    // 추정값을 만들지 않는다: 통지가 없고 쓰기는 Unsupported로 실패하며 프레임은 그대로 끝난다.
    CHECK(stamps.IsEmpty());
    CHECK(processor.timestampError == ErrorCode::Unsupported);
    REQUIRE(frames.Size() == 1);
    CHECK(frames[0].error == ErrorCode::None);
    CHECK(lane.Shutdown());
}

namespace {

// packet 수명 시험 기록이다(Docs/Design/RenderBase 5.3절 "프레임 packet 수명"). lane 작업 안의
// 소멸자가 쓰고 Drain·Shutdown 뒤 시험이 읽는다.
struct PacketLifetimeLog {
    RenderLane* lane = nullptr;
    // 살아 있는 packet(옮겨 간 원본 제외)의 소멸 수다.
    uint32 destroyed = 0;
    // 마지막 소멸 때 lane 처리 완료 프레임 수(slot 반환 전이면 그 프레임은 아직 세지 않았다)다.
    uint64 processedAtDestroy = 0;
    // render 함수가 본 lane 처리 완료 프레임 수다.
    uint64 processedAtRender = 0;
};

PacketLifetimeLog packetLog;

// 소멸자가 표지를 남기는 프레임 packet이다. 옮기면 원본은 표지를 남기지 않는다.
struct LifetimePacket {
    LifetimePacket() noexcept = default;

    LifetimePacket(LifetimePacket&& other) noexcept : live(other.live) {
        other.live = false;
    }

    LifetimePacket& operator=(LifetimePacket&&) = delete;
    LifetimePacket(const LifetimePacket&) = delete;
    LifetimePacket& operator=(const LifetimePacket&) = delete;

    ~LifetimePacket() noexcept {
        if (!live) {
            return;
        }

        ++packetLog.destroyed;
        packetLog.processedAtDestroy =
            packetLog.lane != nullptr ? packetLog.lane->Stats().framesProcessed : 0;
    }

    bool live = true;
};

} // namespace

ROCKS_LANE_TRANSFERABLE(LifetimePacket);

namespace {

void RenderLifetime(RenderFrameContext& context, LifetimePacket& packet) noexcept {
    (void)context;
    (void)packet;
    packetLog.processedAtRender = packetLog.lane->Stats().framesProcessed;
}

} // namespace

// 프레임 packet은 slot을 돌려주기 전(lane 처리 완료 표지 전)에 부서지고, 이른 실패 경로에서도
// SubmitFrame이 돌아오기 전에 소비된다(5.3절 "프레임 packet 수명"). 순서는 Drain gate 뒤의 기록으로
// 본다(시간에 기대지 않는다).
TEST(RenderLane_FramePacketDiesBeforeTheSlotIsReturned) {
    SystemAllocator allocator;
    const RenderLaneMode modes[] = {RenderLaneMode::Inline, RenderLaneMode::Thread};
    for (const RenderLaneMode mode : modes) {
        RecordingDevice device(allocator);
        TestProcessor processor;
        RenderLane lane(allocator, device);
        REQUIRE(lane.Start(MakeConfig(mode, processor)));
        packetLog = {};
        packetLog.lane = &lane;
        for (uint32 frame = 0; frame < 3; ++frame) {
            auto ticket = lane.BeginFrame();
            REQUIRE(ticket);
            const uint64 before = lane.Stats().framesProcessed;
            LifetimePacket packet;
            REQUIRE(lane.SubmitFrame(Move(ticket.Value()), Move(packet), &RenderLifetime));
            REQUIRE(lane.Drain(RenderDrainReason::Test));
            CHECK(packetLog.destroyed == frame + 1);
            // render와 소멸 모두 이 프레임의 처리 완료 표지 앞이다.
            CHECK(packetLog.processedAtRender == before && packetLog.processedAtDestroy == before);
            CHECK(lane.Stats().framesProcessed == before + 1);
        }

        // 이른 실패: 빈 함수·잘못된 ticket·차단된 프레임 모두 packet을 소비한다.
        const uint32 consumed = packetLog.destroyed;
        {
            auto ticket = lane.BeginFrame();
            REQUIRE(ticket);
            LifetimePacket packet;
            CHECK(lane.SubmitFrame(Move(ticket.Value()), Move(packet),
                                   RenderFrameFunction<LifetimePacket>{})
                      .Error() == ErrorCode::InvalidArgument);
            CHECK(packetLog.destroyed == consumed + 1 && !packet.live);
            lane.AbandonFrame(Move(ticket.Value()));
        }

        {
            FrameTicket empty;
            LifetimePacket packet;
            CHECK(lane.SubmitFrame(Move(empty), Move(packet), &RenderLifetime).Error() ==
                  ErrorCode::InvalidArgument);
            CHECK(packetLog.destroyed == consumed + 2);
        }

        lane.BlockFrames();
        {
            FrameTicket empty;
            LifetimePacket packet;
            CHECK(lane.SubmitFrame(Move(empty), Move(packet), &RenderLifetime).Error() ==
                  ErrorCode::ShuttingDown);
            CHECK(packetLog.destroyed == consumed + 3);
        }

        REQUIRE(lane.Shutdown());
        packetLog.lane = nullptr;
    }
}
