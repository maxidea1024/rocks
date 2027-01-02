#include "CommandSelfTest.h"
#include "D3D12QueueGate.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <RenderBase/PipelineStatePresets.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 대상 크기다(8 × 8, 가운데 행·열 4).
constexpr uint32 TargetSize = 8;
constexpr uint32 PixelBytes = 4;
constexpr int ColorTolerance = 2;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s commands: %s\n", backendName, what);
    }
}

void PrintLastError(Device& device) noexcept {
    printf("    %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

template <usize Count>
StringView Text(const char (&text)[Count]) noexcept {
    return StringView(text, Count - 1);
}

// --- 셰이더 ---
//
// 그리기별 상수는 float4 다섯 개(80 byte, FillConstants)로 읽는다. constants[0].x는 깊이 z,
// constants[0].y는 정점 모양(0 화면 덮는 삼각형, 1 화면 덮는 띠 사각형, 2 가운데 행 가로선, 3
// 가운데 점), constants[4]는 색이다.

// 셰이더는 Command.rsf·Tint.rsf다(자원 slot은 파이프라인 이름 표로 잇는다).

struct Rgba {
    uint8 r = 0;
    uint8 g = 0;
    uint8 b = 0;
    uint8 a = 0;
};

bool Near(uint8 actual, uint8 expected) noexcept {
    const int difference = static_cast<int>(actual) - static_cast<int>(expected);
    return difference <= ColorTolerance && difference >= -ColorTolerance;
}

// Command.rsf Fill(FillVS·FillPS·WriterCS)의 그리기별 상수다(float4 constants[5]).
struct FillConstants {
    float shape[16] = {};
    float color[4] = {};
};

// Tint.rsf의 그리기별 상수다(float4 tint).
struct TintConstants {
    float color[4] = {};
};

FillConstants Constants(float z, float mode, float r, float g, float b, float a) noexcept {
    FillConstants constants;
    constants.shape[0] = z;
    constants.shape[1] = mode;
    constants.color[0] = r;
    constants.color[1] = g;
    constants.color[2] = b;
    constants.color[3] = a;
    return constants;
}

// Fill·Writer 셰이더의 그리기별 상수를 올린다. 거부되면 실패로 센다.
void SetFill(CommandContext& commands, const FillConstants& constants) noexcept {
    Check(commands.SetDrawConstants(DrawConstantBytes(constants)).IsOk(),
          "fill draw constants are accepted");
}

// 화면 덮는 삼각형·띠·선·점 모드다(Command.rsf FillVS).
constexpr float FullScreen = 0.0f;
constexpr float StripQuad = 1.0f;
constexpr float MiddleLine = 2.0f;
constexpr float MiddlePoint = 3.0f;

struct Bench {
    Device& device;
    Allocator& allocator;
    TextureHandle target;
    Array<uint8> pixels;

    Bench(Device& owner, Allocator& memory) noexcept
        : device(owner), allocator(memory), pixels(memory) {
    }

    Result<TextureHandle> Texture(PixelFormat format, TextureUsage usage,
                                  Span<const uint8> data = {}) noexcept {
        TextureDesc desc;
        desc.width = TargetSize;
        desc.height = TargetSize;
        desc.format = format;
        desc.usage = usage;
        return device.CreateTexture(desc, data);
    }

    Result<BufferHandle> Buffer(uint64 size, BufferUsage usage, uint32 stride,
                                uint8 fill) noexcept {
        Array<uint8> data(allocator);
        if (!data.TryResize(static_cast<usize>(size))) {
            return Result<BufferHandle>::Failure(ErrorCode::OutOfMemory);
        }

        platform::MemorySet(data.Data(), fill, data.Size());
        BufferDesc desc;
        desc.size = size;
        desc.usage = usage;
        desc.stride = stride;
        return device.CreateBuffer(desc, data.View());
    }

    Result<BufferViewHandle> View(BufferHandle buffer, BufferViewKind kind, ViewAccess access,
                                  PixelFormat format = PixelFormat::Unknown,
                                  uint64 count = 0) noexcept {
        BufferViewDesc desc;
        desc.kind = kind;
        desc.access = access;
        desc.format = format;
        desc.elementCount = count;
        return device.CreateBufferView(buffer, desc);
    }

    Result<PipelineHandle> Pipeline(PipelineDesc desc, const shaders::ShaderTypeDesc& vertex,
                                    const shaders::ShaderTypeDesc& pixel) noexcept {
        // 대상은 선형 RGBA8이다(기본 RGBA8UnormSrgb 대신).
        if (desc.colorTargetCount == 1 && desc.colorFormats[0] == PixelFormat::RGBA8UnormSrgb) {
            desc.colorFormats[0] = PixelFormat::RGBA8Unorm;
        }

        return shaders::CreateGraphicsPipeline(device, vertex, pixel, desc);
    }

    Result<PipelineHandle> Fill(PipelineDesc desc = {}) noexcept {
        desc.drawConstantBytes = sizeof(FillConstants);
        return Pipeline(desc, shaders::CommandFillVS, shaders::CommandFillPS);
    }

    // 쓰기 slot 0·1의 버퍼 이름과 함께 compute 파이프라인을 만든다.
    Result<PipelineHandle> Compute(const shaders::ShaderTypeDesc& compute,
                                   uint32 drawConstantBytes = 0, const char* write0 = nullptr,
                                   const char* write1 = nullptr) noexcept {
        ComputePipelineDesc desc;
        desc.drawConstantBytes = drawConstantBytes;
        desc.bindings.writableBuffers[0] = write0 != nullptr ? StringView(write0) : StringView();
        desc.bindings.writableBuffers[1] = write1 != nullptr ? StringView(write1) : StringView();
        return shaders::CreateComputePipeline(device, compute, desc);
    }

    // compute가 쓴 두 버퍼를 slot 0·1로 읽는 그리기 파이프라인이다.
    Result<PipelineHandle> Reader() noexcept {
        PipelineDesc desc;
        desc.bindings.bufferViews[0] = "ReadItems";
        desc.bindings.bufferViews[1] = "ReadCodes";
        return Pipeline(desc, shaders::CommandReaderVS, shaders::CommandReaderPS);
    }

    bool Read(TextureHandle texture) noexcept {
        return pixels.TryResize(static_cast<usize>(TargetSize) * TargetSize * PixelBytes).IsOk() &&
               device.ReadPixels(texture, pixels.View()).IsOk();
    }

    bool PixelIs(uint32 x, uint32 y, Rgba expected) const noexcept {
        const usize offset = (static_cast<usize>(y) * TargetSize + x) * PixelBytes;
        const bool same = Near(pixels[offset], expected.r) &&
                          Near(pixels[offset + 1], expected.g) &&
                          Near(pixels[offset + 2], expected.b);
        if (!same) {
            printf("    pixel (%u, %u) = (%u, %u, %u), expected (%u, %u, %u)\n", x, y,
                   pixels[offset], pixels[offset + 1], pixels[offset + 2], expected.r, expected.g,
                   expected.b);
        }

        return same;
    }
};

bool ReadWords(Device& device, Allocator& allocator, BufferHandle buffer, uint32* words,
               usize count) noexcept {
    Array<uint8> bytes(allocator);
    if (!bytes.TryResize(count * sizeof(uint32)) || !device.ReadBuffer(buffer, 0, bytes.View())) {
        return false;
    }

    platform::MemoryCopy(words, bytes.Data(), bytes.Size());
    return true;
}

// compute가 구조화·typed UAV에 쓰고 같은 패스의 VS·PS가 SRV로 읽어 그린다(GX5 UAV → SRV 전이).
void RunComputeWrites(Bench& bench) noexcept {
    Device& device = bench.device;
    if (!shaders::Has(shaders::CommandReaderPS)) {
        // GLES31_PC는 PS storage block을 받지 않는다(형식 상한 0 — ShaderSystem 7.2절 4항).
        printf("  [NOT RUN] %s commands: compute writes read by a pixel shader (no pixel storage "
               "blocks)\n",
               backendName);
        return;
    }

    auto writer = bench.Compute(shaders::CommandWriterCS, sizeof(FillConstants), "Items", "Codes");
    auto reader = bench.Reader();
    auto items = bench.Buffer(
        64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Structured, 16, 0);
    auto codes = bench.Buffer(16, BufferUsage::ShaderRead | BufferUsage::ShaderWrite, 0, 0);
    Check(writer && reader && items && codes, "compute and reader pipelines and buffers");
    if (!writer || !reader || !items || !codes) {
        PrintLastError(device);
        return;
    }

    auto itemsWrite = bench.View(items.Value(), BufferViewKind::Structured, ViewAccess::ReadWrite);
    auto itemsRead = bench.View(items.Value(), BufferViewKind::Structured, ViewAccess::Read);
    auto codesWrite = bench.View(codes.Value(), BufferViewKind::Typed, ViewAccess::ReadWrite,
                                 PixelFormat::R32Uint);
    auto codesRead =
        bench.View(codes.Value(), BufferViewKind::Typed, ViewAccess::Read, PixelFormat::R32Uint);
    Check(itemsWrite && itemsRead && codesWrite && codesRead, "compute buffer views");
    if (itemsWrite && itemsRead && codesWrite && codesRead) {
        auto frame = device.BeginOffscreen(bench.target, {});
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(writer.Value());
            SetFill(commands, Constants(0.0f, FullScreen, 0.25f, 0.75f, 0.0f, 1.0f));
            commands.SetWritableBufferView(0, itemsWrite.Value());
            commands.SetWritableBufferView(1, codesWrite.Value());
            commands.Dispatch(1);
            commands.SetPipeline(reader.Value());
            commands.SetBufferView(0, itemsRead.Value());
            commands.SetBufferView(1, codesRead.Value());
            commands.Draw(3);
        }

        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(4, 4, {64, 191, 96, 255}),
              "compute writes to structured and typed UAVs are read by VS and PS");
        float itemValues[16] = {};
        uint32 codeValues[4] = {};
        Array<uint8> bytes(bench.allocator);
        const bool itemsRead64 =
            bytes.TryResize(64).IsOk() && device.ReadBuffer(items.Value(), 0, bytes.View()).IsOk();
        if (itemsRead64) {
            platform::MemoryCopy(itemValues, bytes.Data(), 64);
        }

        bool itemsMatch = itemsRead64;
        for (uint32 index = 0; index < 4 && itemsMatch; ++index) {
            itemsMatch = itemValues[index * 4] == 0.25f && itemValues[index * 4 + 1] == 0.75f &&
                         itemValues[index * 4 + 2] == 0.0f && itemValues[index * 4 + 3] == 1.0f;
        }

        Check(itemsMatch && ReadWords(device, bench.allocator, codes.Value(), codeValues, 4) &&
                  codeValues[0] == 0x40 && codeValues[1] == 0x50 && codeValues[2] == 0x60 &&
                  codeValues[3] == 0x70,
              "compute UAV bytes read back");
    }

    Result<BufferViewHandle>* views[] = {&itemsWrite, &itemsRead, &codesWrite, &codesRead};
    for (Result<BufferViewHandle>* view : views) {
        if (*view) {
            device.Retire(view->Value());
        }
    }

    device.Retire(items.Value());
    device.Retire(codes.Value());
    device.Retire(writer.Value());
    device.Retire(reader.Value());
}

// D3D12 장치가 queue마다 두는 descriptor ring의 칸 수다(D3D12DeviceImpl.h
// OnlineDescriptorsPerQueue). 그보다 많이 쓰는 기록은 다른 heap으로 갈아타야 한다.
constexpr uint32 DescriptorRingSize = 131'072;
// ring이 찬 기록 바로 뒤에 기다리지 않고 내는 작은 기록의 수다.
constexpr uint32 RecordingsAfterRollOver = 24;

// 앞 기록이 ring을 아직 쥐고 있어도 뒤의 작은 기록이 모두 제 버퍼에 쓴다. 기록마다 다른 버퍼를
// 묶으므로, 아직 실행하지 않은 기록의 descriptor를 뒤의 기록이 덮어쓰면 앞의 버퍼가 0으로 남는다.
void RunRecordingsAfterRollOver(Bench& bench, PipelineHandle writer, BufferViewHandle scratch,
                                BufferViewHandle codes) noexcept {
    Device& device = bench.device;
    BufferHandle buffers[RecordingsAfterRollOver] = {};
    BufferViewHandle views[RecordingsAfterRollOver] = {};
    bool recorded = device.WaitIdle().IsOk();
    for (uint32 index = 0; index < RecordingsAfterRollOver && recorded; ++index) {
        auto buffer = bench.Buffer(
            64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Structured, 16,
            0);
        recorded = buffer.IsOk();
        if (buffer) {
            buffers[index] = buffer.Value();
            auto view =
                bench.View(buffer.Value(), BufferViewKind::Structured, ViewAccess::ReadWrite);
            recorded = view.IsOk();
            views[index] = view ? view.Value() : BufferViewHandle{};
        }
    }

    Check(recorded, "buffers for the recordings after a full descriptor ring");
    D3D12QueueGate gate;
    recorded = recorded && gate.Close(device);
    if (recorded) {
        auto full = device.BeginOffscreen(bench.target, {});
        recorded = full.IsOk();
        for (uint32 index = 0; index < DescriptorRingSize && recorded; ++index) {
            recorded = full.Value()->ClearWritableBufferView(scratch, 1).IsOk();
        }

        recorded = full && device.EndFrame().IsOk() && recorded;
    }

    for (uint32 index = 0; index < RecordingsAfterRollOver && recorded; ++index) {
        auto frame = device.BeginOffscreen(bench.target, {});
        recorded = frame.IsOk();
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(writer);
            SetFill(commands,
                    Constants(0.0f, FullScreen, static_cast<float>(index + 1), 0.0f, 0.0f, 1.0f));
            commands.SetWritableBufferView(0, views[index]);
            commands.SetWritableBufferView(1, codes);
            commands.Dispatch(1);
            recorded = device.EndFrame().IsOk();
        }
    }

    gate.Open();
    Check(recorded, "recordings right after a full descriptor ring submit");
    Array<uint8> bytes(bench.allocator);
    bool matches = recorded && bytes.TryResize(64).IsOk();
    for (uint32 index = 0; index < RecordingsAfterRollOver && matches; ++index) {
        float first = 0.0f;
        matches = device.ReadBuffer(buffers[index], 0, bytes.View()).IsOk();
        platform::MemoryCopy(&first, bytes.Data(), sizeof(first));
        matches = matches && first == static_cast<float>(index + 1);
    }

    Check(matches, "each recording after a full descriptor ring writes its own buffer");
    for (uint32 index = 0; index < RecordingsAfterRollOver; ++index) {
        if (!views[index].IsNull()) {
            device.Retire(views[index]);
        }

        if (!buffers[index].IsNull()) {
            device.Retire(buffers[index]);
        }
    }
}

// 그리기 하나의 table을 거는 동안 heap을 두 번 갈아탄다(ring → 거의 찬 heap → 빈 heap). 첫 기록이
// ring에 2칸, 채우던 heap에 4칸을 남기고, queue를 세워 둔 채로 다음 기록이 그린다.
// - 1번째: VS 읽기와 PS 읽기 table(1칸씩)은 ring에, PS 쓰기 table(3칸)은 heap에 놓인다.
// - 2번째: VS 읽기 table이 heap의 마지막 칸에 놓이고 PS 읽기 table부터 빈 heap으로 간다.
// 여기서 그치면 VS table이 앞 heap을 가리킨다. 한 번 더 걸어야 셋이 한 heap에 모인다.
void RunDoubleRollOver(Bench& bench, BufferViewHandle itemsRead, BufferViewHandle codesRead,
                       BufferViewHandle scratch, Rgba expected) noexcept {
    constexpr uint32 Recordings = 2;
    constexpr uint32 Marks = 3;
    // 첫 기록의 그리기 앞에 ring에 남기는 칸과, 그 그리기가 새 heap에서 쓰는 칸이다.
    constexpr uint32 RingLeft = 4;
    constexpr uint32 DrawTableSlots = 5;
    constexpr uint32 HeapLeft = 4;
    Device& device = bench.device;
    PipelineDesc desc;
    desc.bindings.bufferViews[0] = "ReadItems";
    desc.bindings.bufferViews[1] = "ReadCodes";
    desc.bindings.writableTextures[0] = "TableMarks0";
    desc.bindings.writableTextures[1] = "TableMarks1";
    desc.bindings.writableTextures[2] = "TableMarks2";
    auto pipeline = bench.Pipeline(desc, shaders::CommandReaderVS, shaders::CommandThreeTablePS);
    TextureHandle marks[Recordings][Marks] = {};
    TextureHandle views[Recordings][Marks] = {};
    bool ready = pipeline.IsOk();
    for (uint32 index = 0; index < Recordings * Marks && ready; ++index) {
        auto texture = bench.Texture(PixelFormat::R32Uint, TextureUsage::Storage);
        ready = texture.IsOk();
        if (texture) {
            marks[index / Marks][index % Marks] = texture.Value();
            TextureViewDesc writeDesc;
            writeDesc.access = ViewAccess::ReadWrite;
            auto view = device.CreateTextureView(texture.Value(), writeDesc);
            ready = view.IsOk();
            views[index / Marks][index % Marks] = view ? view.Value() : TextureHandle{};
        }
    }

    Check(ready, "double descriptor roll-over resources");
    if (!ready) {
        PrintLastError(device);
    }

    bool recorded = ready && device.WaitIdle().IsOk();
    {
        D3D12QueueGate gate;
        recorded = recorded && gate.Close(device);
        for (uint32 recording = 0; recording < Recordings && recorded; ++recording) {
            auto frame = device.BeginOffscreen(bench.target, {});
            recorded = frame.IsOk();
            if (!frame) {
                break;
            }

            CommandContext& commands = *frame.Value();
            const bool first = recording == 0;
            for (uint32 index = RingLeft; first && index < DescriptorRingSize && recorded;
                 ++index) {
                recorded = commands.ClearWritableBufferView(scratch, 1).IsOk();
            }

            commands.SetPipeline(pipeline.Value());
            commands.SetBufferView(0, itemsRead);
            commands.SetBufferView(1, codesRead);
            for (uint32 mark = 0; mark < Marks; ++mark) {
                commands.SetWritableTexture(mark, views[recording][mark]);
            }

            commands.Draw(3);
            for (uint32 index = DrawTableSlots + HeapLeft;
                 first && index < DescriptorRingSize && recorded; ++index) {
                recorded = commands.ClearWritableBufferView(scratch, 2).IsOk();
            }

            recorded = device.EndFrame().IsOk() && recorded;
        }
    }

    Check(recorded, "the recordings of a double descriptor roll-over submit");
    Check(recorded && bench.Read(bench.target) && bench.PixelIs(4, 4, expected),
          "a draw that changes descriptor heaps twice reads its own buffers");
    Array<uint8> bytes(bench.allocator);
    bool marked = recorded && bytes.TryResize(sizeof(uint32) * TargetSize * TargetSize).IsOk();
    for (uint32 index = 0; index < Recordings * Marks && marked; ++index) {
        uint32 value = 0;
        marked = device.ReadTexture(marks[index / Marks][index % Marks], 0, 0, bytes.View()).IsOk();
        platform::MemoryCopy(&value, bytes.Data(), sizeof(value));
        marked = marked && value == 0x7AB1E000u + index % Marks;
    }

    Check(marked, "a draw that changes descriptor heaps twice writes its own textures");
    for (uint32 index = 0; index < Recordings * Marks; ++index) {
        const TextureHandle view = views[index / Marks][index % Marks];
        const TextureHandle texture = marks[index / Marks][index % Marks];
        if (!view.IsNull()) {
            device.Retire(view);
        }

        if (!texture.IsNull()) {
            device.Retire(texture);
        }
    }

    if (pipeline) {
        device.Retire(pipeline.Value());
    }
}

// 기록 하나가 descriptor ring을 다 써도 뒤의 clear·dispatch·그리기가 그대로 실행된다. 빈 ring에서
// ring 끝의 left칸 앞까지 채운 뒤 table 셋(쓰기 2칸, VS 1칸, PS 1칸)을 거므로, left마다 다른
// 자리에서 갈아탄다. 앞 table을 새 heap에서 다시 걸지 않으면 셰이더가 엉뚱한 버퍼를 읽는다.
void RunDescriptorRollOver(Bench& bench) noexcept {
    Device& device = bench.device;
    if (device.Info().backend != Backend::D3D12 || !shaders::Has(shaders::CommandReaderPS)) {
        return;
    }

    auto writer = bench.Compute(shaders::CommandWriterCS, sizeof(FillConstants), "Items", "Codes");
    auto reader = bench.Reader();
    auto items = bench.Buffer(
        64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Structured, 16, 0);
    auto codes = bench.Buffer(16, BufferUsage::ShaderRead | BufferUsage::ShaderWrite, 0, 0);
    auto scratch = bench.Buffer(
        32, BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Raw, 0, 0);
    Check(writer && reader && items && codes && scratch, "descriptor roll-over resources");
    if (!writer || !reader || !items || !codes || !scratch) {
        PrintLastError(device);
        return;
    }

    auto itemsWrite = bench.View(items.Value(), BufferViewKind::Structured, ViewAccess::ReadWrite);
    auto itemsRead = bench.View(items.Value(), BufferViewKind::Structured, ViewAccess::Read);
    auto codesWrite = bench.View(codes.Value(), BufferViewKind::Typed, ViewAccess::ReadWrite,
                                 PixelFormat::R32Uint);
    auto codesRead =
        bench.View(codes.Value(), BufferViewKind::Typed, ViewAccess::Read, PixelFormat::R32Uint);
    auto scratchWrite = bench.View(scratch.Value(), BufferViewKind::Raw, ViewAccess::ReadWrite);
    Result<BufferViewHandle>* views[] = {&itemsWrite, &itemsRead, &codesWrite, &codesRead,
                                         &scratchWrite};
    bool ready = true;
    for (const Result<BufferViewHandle>* view : views) {
        ready = ready && view->IsOk();
    }

    Check(ready, "descriptor roll-over views");
    const uint64 ignoredBefore = device.IgnoredDraws();
    constexpr uint32 MostLeft = 7;
    for (uint32 left = 0; ready && left <= MostLeft; ++left) {
        // 앞 제출이 모두 끝나야 ring 전체가 빈다.
        Check(device.WaitIdle().IsOk(), "wait for an empty descriptor ring");
        auto frame = device.BeginOffscreen(bench.target, {});
        bool cleared = frame.IsOk();
        if (frame) {
            CommandContext& commands = *frame.Value();
            for (uint32 index = left; index < DescriptorRingSize && cleared; ++index) {
                cleared = commands.ClearWritableBufferView(scratchWrite.Value(), left).IsOk();
            }

            commands.SetPipeline(writer.Value());
            SetFill(commands, Constants(0.0f, FullScreen, 0.1f * static_cast<float>(left + 1),
                                        0.75f, 0.0f, 1.0f));
            commands.SetWritableBufferView(0, itemsWrite.Value());
            commands.SetWritableBufferView(1, codesWrite.Value());
            commands.Dispatch(1);
            commands.SetPipeline(reader.Value());
            commands.SetBufferView(0, itemsRead.Value());
            commands.SetBufferView(1, codesRead.Value());
            commands.Draw(3);
            // 갈아탄 heap에서도 clear를 받는다.
            cleared = cleared &&
                      commands.ClearWritableBufferView(scratchWrite.Value(), left + 100).IsOk();
        }

        Check(cleared, "clears past the descriptor ring record");
        const Rgba expected = {static_cast<uint8>(0.1f * static_cast<float>(left + 1) * 255.0f),
                               191, 96, 255};
        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(4, 4, expected),
              "a dispatch and a draw past the descriptor ring read their own buffers");
        uint32 words[8] = {};
        Check(ReadWords(device, bench.allocator, scratch.Value(), words, 8) &&
                  words[0] == left + 100 && words[7] == left + 100,
              "a clear past the descriptor ring writes the buffer");
    }

    if (ready) {
        // 위 마지막 dispatch가 쓴 값을 그대로 읽는다.
        RunDoubleRollOver(
            bench, itemsRead.Value(), codesRead.Value(), scratchWrite.Value(),
            {static_cast<uint8>(0.1f * static_cast<float>(MostLeft + 1) * 255.0f), 191, 96, 255});

        RunRecordingsAfterRollOver(bench, writer.Value(), scratchWrite.Value(), codesWrite.Value());
    }

    Check(device.IgnoredDraws() == ignoredBefore, "no draw past the descriptor ring is ignored");
    for (Result<BufferViewHandle>* view : views) {
        if (*view) {
            device.Retire(view->Value());
        }
    }

    device.Retire(items.Value());
    device.Retire(codes.Value());
    device.Retire(scratch.Value());
    device.Retire(writer.Value());
    device.Retire(reader.Value());
}

// compute가 쓴 간접 인자로 간접 그리기·index 간접 그리기·간접 dispatch를 한다(GX5 UAV → 간접 인자).
void RunIndirect(Bench& bench) noexcept {
    Device& device = bench.device;
    auto writer = bench.Compute(shaders::CommandArgumentsCS, 0, "Arguments");
    auto marker = bench.Compute(shaders::CommandMarkerCS, 0, "Marks");
    auto fill = bench.Fill();
    auto args =
        bench.Buffer(48, BufferUsage::Indirect | BufferUsage::ShaderWrite | BufferUsage::Raw, 0, 0);
    auto marks = bench.Buffer(16, BufferUsage::ShaderWrite | BufferUsage::Raw, 0, 0);
    auto plain = bench.Buffer(48, BufferUsage::Vertex, 0, 0);
    const uint16 indices[4] = {0, 1, 2, 0};
    BufferDesc indexDesc;
    indexDesc.size = sizeof(indices);
    indexDesc.usage = BufferUsage::Index;
    auto index = device.CreateBuffer(
        indexDesc, Span<const uint8>(reinterpret_cast<const uint8*>(indices), sizeof(indices)));
    Check(writer && marker && fill && args && marks && plain && index,
          "indirect pipelines and buffers");
    if (!writer || !marker || !fill || !args || !marks || !plain || !index) {
        PrintLastError(device);
        return;
    }

    auto argsWrite = bench.View(args.Value(), BufferViewKind::Raw, ViewAccess::ReadWrite);
    auto marksWrite = bench.View(marks.Value(), BufferViewKind::Raw, ViewAccess::ReadWrite);
    Check(argsWrite && marksWrite, "indirect argument views");
    if (argsWrite && marksWrite) {
        // 간접 그리기: 같은 패스에서 compute가 인자를 쓰고 바로 쓴다. Indirect 용도가 없는 버퍼의
        // 간접 그리기는 무시된다.
        const uint64 ignoredBefore = device.IgnoredDraws();
        auto frame = device.BeginOffscreen(bench.target, {});
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(writer.Value());
            commands.SetWritableBufferView(0, argsWrite.Value());
            commands.Dispatch(1);
            commands.SetPipeline(fill.Value());
            SetFill(commands, Constants(0.5f, FullScreen, 1.0f, 0.0f, 0.0f, 1.0f));
            commands.DrawIndirect(args.Value(), 0);
            commands.DrawIndirect(plain.Value(), 0);
            commands.DrawIndirect(args.Value(), 40);
        }

        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(4, 4, {255, 0, 0, 255}),
              "indirect draw uses compute-written arguments");
        Check(device.IgnoredDraws() - ignoredBefore == 2,
              "indirect draws without the Indirect usage or past the buffer end are ignored");
        frame = device.BeginOffscreen(bench.target, {});
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(fill.Value());
            commands.SetIndexBuffer(index.Value(), IndexFormat::UInt16);
            SetFill(commands, Constants(0.5f, FullScreen, 0.0f, 1.0f, 0.0f, 1.0f));
            commands.DrawIndexedIndirect(args.Value(), 16);
        }

        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(4, 4, {0, 255, 0, 255}),
              "indexed indirect draw uses compute-written arguments");
        // 간접 dispatch는 attachment 없는 패스(compute 전용)에서 한다.
        frame = device.BeginPass(PassDesc{});
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(marker.Value());
            commands.SetWritableBufferView(0, marksWrite.Value());
            commands.DispatchIndirect(args.Value(), 36);
        }

        uint32 words[4] = {};
        Check(frame && device.EndFrame() &&
                  ReadWords(device, bench.allocator, marks.Value(), words, 4) &&
                  words[0] == 0xC0DE0000u && words[1] == 0xC0DE0001u && words[2] == 0 &&
                  words[3] == 0,
              "indirect dispatch runs the compute-written group count");
    }

    if (argsWrite) {
        device.Retire(argsWrite.Value());
    }

    if (marksWrite) {
        device.Retire(marksWrite.Value());
    }

    device.Retire(args.Value());
    device.Retire(marks.Value());
    device.Retire(plain.Value());
    device.Retire(index.Value());
    device.Retire(writer.Value());
    device.Retire(marker.Value());
    device.Retire(fill.Value());
}

// MRT 8: 타깃별 clear 값, 블렌드, 쓰기 mask, 정수·half 형식 타깃을 읽어 대조한다.
void RunMultipleTargets(Bench& bench) noexcept {
    Device& device = bench.device;
    PassDesc tooMany;
    tooMany.colorCount = MaxColorTargets + 1;
    Check(device.BeginPass(tooMany).Error() == ErrorCode::InvalidArgument,
          "a pass with more than MaxColorTargets attachments is rejected");
    if (device.Caps().limits.colorAttachments < MaxColorTargets ||
        !shaders::Has(shaders::CommandMrtPS)) {
        // GLES31_PC 형식은 render target 4개라 8 target PS를 쿠킹하지 않는다(형식 상한).
        printf("  [NOT RUN] %s commands: MRT 8 (device has %u color attachments, shader %s)\n",
               backendName, device.Caps().limits.colorAttachments,
               shaders::Has(shaders::CommandMrtPS) ? "available" : "not cooked for this format");
        return;
    }

    constexpr PixelFormat Formats[MaxColorTargets] = {
        PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Unorm,
        PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Unorm, PixelFormat::RGBA8Unorm,
        PixelFormat::R32Uint,    PixelFormat::RGBA16Float};
    TextureHandle targets[MaxColorTargets];
    bool created = true;
    for (uint32 index = 0; index < MaxColorTargets; ++index) {
        auto texture = bench.Texture(Formats[index], TextureUsage::RenderTarget);
        created = created && texture.IsOk();
        targets[index] = texture ? texture.Value() : TextureHandle{};
    }

    PipelineDesc desc;
    desc.colorTargetCount = MaxColorTargets;
    for (uint32 index = 0; index < MaxColorTargets; ++index) {
        desc.colorFormats[index] = Formats[index];
    }

    // 타깃 1은 쓰지 않고(clear 값 유지), 2는 더하기 블렌드, 3은 R·A만 쓴다.
    desc.blend[1].writeMask = ColorWriteMask::None;
    desc.blend[2].enable = true;
    desc.blend[2].sourceColor = BlendFactor::One;
    desc.blend[2].destinationColor = BlendFactor::One;
    desc.blend[2].sourceAlpha = BlendFactor::One;
    desc.blend[2].destinationAlpha = BlendFactor::One;
    desc.blend[3].writeMask = ColorWriteMask::Red | ColorWriteMask::Alpha;
    auto pipeline = bench.Pipeline(desc, shaders::FullScreenVS, shaders::CommandMrtPS);
    Check(created && pipeline.IsOk(), "MRT 8 targets and pipeline");
    if (!created || !pipeline) {
        PrintLastError(device);
    }

    if (created && pipeline) {
        PassDesc pass;
        pass.colorCount = MaxColorTargets;
        for (uint32 index = 0; index < MaxColorTargets; ++index) {
            pass.colors[index].texture = targets[index];
            pass.colors[index].clear = {0.1f * static_cast<float>(index), 0.2f, 0.3f, 1.0f};
        }

        pass.colors[6].clear = {7.0f, 0.0f, 0.0f, 0.0f};
        auto frame = device.BeginPass(pass);
        if (frame) {
            frame.Value()->SetPipeline(pipeline.Value());
            frame.Value()->Draw(3);
        }

        Check(frame && device.EndFrame(), "MRT 8 pass records and submits");
        const Rgba expected[6] = {{0, 128, 64, 255}, {26, 51, 77, 255},   {115, 179, 140, 255},
                                  {96, 51, 77, 255}, {128, 128, 64, 255}, {160, 128, 64, 255}};
        Array<uint8> read(bench.allocator);
        const usize center = static_cast<usize>(4) * TargetSize + 4;
        for (uint32 index = 0; index < MaxColorTargets; ++index) {
            const uint32 bytes = index == 7 ? 8u : 4u;
            const bool readable =
                read.TryResize(static_cast<usize>(TargetSize) * TargetSize * bytes).IsOk() &&
                device.ReadTexture(targets[index], 0, 0, read.View()).IsOk();
            bool same = false;
            if (readable && index < 6) {
                const uint8* pixel = read.Data() + center * 4;
                same = Near(pixel[0], expected[index].r) && Near(pixel[1], expected[index].g) &&
                       Near(pixel[2], expected[index].b) && Near(pixel[3], expected[index].a);
                if (!same) {
                    printf("    target %u = (%u, %u, %u, %u)\n", index, pixel[0], pixel[1],
                           pixel[2], pixel[3]);
                }
            } else if (readable && index == 6) {
                uint32 value = 0;
                platform::MemoryCopy(&value, read.Data() + center * 4, 4);
                same = value == 1234u;
            } else if (readable) {
                // half 0.875 = 0x3B00, 0.5 = 0x3800, 0.25 = 0x3400, 1.0 = 0x3C00
                uint16 halves[4] = {};
                platform::MemoryCopy(halves, read.Data() + center * 8, 8);
                same = halves[0] == 0x3B00 && halves[1] == 0x3800 && halves[2] == 0x3400 &&
                       halves[3] == 0x3C00;
            }

            char what[96] = {};
            snprintf(what, sizeof(what), "MRT target %u holds its clear, blend and mask result",
                     index);
            Check(same, what);
        }
    }

    if (pipeline) {
        device.Retire(pipeline.Value());
    }

    for (TextureHandle texture : targets) {
        if (!texture.IsNull()) {
            device.Retire(texture);
        }
    }
}

// dual-source 블렌드(Renderer 32.12절 RS9d1)다: clear (0.4, 0.8, 0.2, 1) 위에 원본 0 = (0.25,
// 0.125, 0, 0)·원본 1 = (0.5, 0.25, 1, 0.5)를 색 (One, Source1Color)·알파 (One, Source1Alpha)로
// 그리면 (0.45, 0.325, 0.2, 0.5)다. 형식이 dual-source가 아니면(GLES31_ANDROID) 셰이더를 쿠킹하지
// 않고, 장치 기능이 없으면 파이프라인이 Unsupported다.
void RunDualSourceBlend(Bench& bench) noexcept {
    Device& device = bench.device;
    if (!shaders::Has(shaders::CommandDualSourcePS)) {
        printf("  [NOT RUN] %s commands: dual-source blend (shader not cooked for this format)\n",
               backendName);
        return;
    }

    Check(device.Caps().features.dualSourceBlend,
          "a dual-source format runs on a device with DeviceFeatures::dualSourceBlend");
    auto target = bench.Texture(PixelFormat::RGBA8Unorm, TextureUsage::RenderTarget);
    PipelineDesc desc;
    desc.blend[0].enable = true;
    desc.blend[0].sourceColor = BlendFactor::One;
    desc.blend[0].destinationColor = BlendFactor::Source1Color;
    desc.blend[0].sourceAlpha = BlendFactor::One;
    desc.blend[0].destinationAlpha = BlendFactor::Source1Alpha;
    auto pipeline = bench.Pipeline(desc, shaders::FullScreenVS, shaders::CommandDualSourcePS);
    Check(target.IsOk() && pipeline.IsOk(), "dual-source blend target and pipeline");
    if (!pipeline) {
        PrintLastError(device);
    }

    if (target && pipeline) {
        PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = target.Value();
        pass.colors[0].clear = {0.4f, 0.8f, 0.2f, 1.0f};
        auto frame = device.BeginPass(pass);
        if (frame) {
            frame.Value()->SetPipeline(pipeline.Value());
            frame.Value()->Draw(3);
        }

        Check(frame && device.EndFrame(), "dual-source blend pass records and submits");
        const bool read = bench.Read(target.Value());
        const usize center = (static_cast<usize>(4) * TargetSize + 4) * PixelBytes;
        const bool alpha = read && Near(bench.pixels[center + 3], 128);
        Check(read && bench.PixelIs(4, 4, {115, 83, 51, 128}) && alpha,
              "dual-source blend adds source 0 to source 1 times the target");
    }

    if (pipeline) {
        device.Retire(pipeline.Value());
    }

    if (target) {
        device.Retire(target.Value());
    }
}

// 깊이 비교·쓰기, 스텐실 연산·기준 값, 알파 블렌드, scissor 조합과 읽기 전용 깊이 attachment다.
void RunDepthStencil(Bench& bench) noexcept {
    Device& device = bench.device;
    PixelFormat depthFormat = PixelFormat::D32FloatS8Uint;
    if (!HasPixelFormatCaps(device.GetPixelFormatCaps(depthFormat),
                            PixelFormatCaps::DepthStencil)) {
        depthFormat = PixelFormat::D24UnormS8Uint;
    }

    auto depth = bench.Texture(depthFormat, TextureUsage::DepthStencil);
    PipelineDesc base;
    base.depthFormat = depthFormat;
    // a: 깊이 GreaterEqual·쓰기, 스텐실 Always → Replace(기준 1)
    PipelineDesc first = base;
    first.depthStencil.depthTest = true;
    first.depthStencil.depthWrite = true;
    first.depthStencil.stencilTest = true;
    first.depthStencil.front.pass = StencilOperation::Replace;
    first.depthStencil.back.pass = StencilOperation::Replace;
    // b: 깊이 GreaterEqual·쓰기, 스텐실 Equal(기준 0)·쓰지 않음
    PipelineDesc second = base;
    second.depthStencil.depthTest = true;
    second.depthStencil.depthWrite = true;
    second.depthStencil.stencilTest = true;
    second.depthStencil.front.compare = CompareFunction::Equal;
    second.depthStencil.back.compare = CompareFunction::Equal;
    // c: 알파 블렌드, 깊이 Equal·쓰지 않음
    PipelineDesc third = base;
    third.blend[0] = render::AlphaBlend();
    third.depthStencil.depthTest = true;
    third.depthStencil.depthCompare = CompareFunction::Equal;
    // 읽기 전용 패스용: 시험만(ro), 쓰기(rw, 무시돼야 한다)
    PipelineDesc readOnly = base;
    readOnly.depthStencil.depthTest = true;
    PipelineDesc writing = readOnly;
    writing.depthStencil.depthWrite = true;
    auto pipelineA = bench.Fill(first);
    auto pipelineB = bench.Fill(second);
    auto pipelineC = bench.Fill(third);
    auto pipelineRo = bench.Fill(readOnly);
    auto pipelineRw = bench.Fill(writing);
    Check(depth && pipelineA && pipelineB && pipelineC && pipelineRo && pipelineRw,
          "depth target and depth stencil pipelines");
    if (!depth || !pipelineA || !pipelineB || !pipelineC || !pipelineRo || !pipelineRw) {
        PrintLastError(device);
    }

    if (depth && pipelineA && pipelineB && pipelineC && pipelineRo && pipelineRw) {
        PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = bench.target;
        pass.depth.texture = depth.Value();
        auto frame = device.BeginPass(pass);
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(pipelineA.Value());
            commands.SetStencilReference(1);
            commands.SetScissor({0, 0, TargetSize / 2, TargetSize});
            SetFill(commands, Constants(0.5f, FullScreen, 1.0f, 0.0f, 0.0f, 1.0f));
            commands.Draw(3);
            commands.SetScissor({0, 0, TargetSize, TargetSize});
            commands.SetPipeline(pipelineB.Value());
            commands.SetStencilReference(0);
            SetFill(commands, Constants(0.25f, FullScreen, 0.0f, 1.0f, 0.0f, 1.0f));
            commands.Draw(3);
            commands.SetPipeline(pipelineC.Value());
            SetFill(commands, Constants(0.25f, FullScreen, 0.0f, 0.0f, 1.0f, 0.5f));
            commands.Draw(3);
        }

        // 왼쪽: a만 통과(빨강). 오른쪽: b가 스텐실 0·깊이 0.25 ≥ 0으로 통과(초록), c가 깊이 Equal로
        // 통과해 파랑 반을 섞는다.
        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(1, 4, {255, 0, 0, 255}) && bench.PixelIs(6, 4, {0, 128, 128, 255}),
              "depth compare, depth write, stencil replace and equal, scissor and alpha blend");
        pass.colors[0].load = LoadAction::Load;
        pass.depth.depthLoad = LoadAction::Load;
        pass.depth.stencilLoad = LoadAction::Load;
        pass.depth.readOnly = true;
        const uint64 ignoredBefore = device.IgnoredDraws();
        frame = device.BeginPass(pass);
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(pipelineRw.Value());
            SetFill(commands, Constants(0.25f, FullScreen, 0.0f, 0.0f, 1.0f, 1.0f));
            commands.Draw(3);
            commands.SetPipeline(pipelineRo.Value());
            SetFill(commands, Constants(0.25f, FullScreen, 1.0f, 1.0f, 0.0f, 1.0f));
            commands.Draw(3);
        }

        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(1, 4, {255, 0, 0, 255}) && bench.PixelIs(6, 4, {255, 255, 0, 255}),
              "read-only depth attachment keeps depth and tests against it");
        Check(device.IgnoredDraws() - ignoredBefore == 1,
              "draws that write depth into a read-only depth attachment are ignored");
    }

    Result<PipelineHandle>* pipelines[] = {&pipelineA, &pipelineB, &pipelineC, &pipelineRo,
                                           &pipelineRw};
    for (Result<PipelineHandle>* pipeline : pipelines) {
        if (*pipeline) {
            device.Retire(pipeline->Value());
        }
    }

    if (depth) {
        device.Retire(depth.Value());
    }
}

// 기본도형 종류(띠·선·점)와 viewport다.
void RunTopologyAndViewport(Bench& bench) noexcept {
    Device& device = bench.device;
    PipelineDesc strip;
    strip.topology = PrimitiveTopology::TriangleStrip;
    PipelineDesc lines;
    lines.topology = PrimitiveTopology::LineList;
    PipelineDesc points;
    points.topology = PrimitiveTopology::PointList;
    auto stripPipeline = bench.Fill(strip);
    auto linePipeline = bench.Fill(lines);
    auto pointPipeline = bench.Fill(points);
    auto fill = bench.Fill();
    Check(stripPipeline && linePipeline && pointPipeline && fill, "topology pipelines");
    if (!stripPipeline || !linePipeline || !pointPipeline || !fill) {
        PrintLastError(device);
    }

    if (stripPipeline && linePipeline && pointPipeline && fill) {
        const auto draw = [&](PipelineHandle pipeline, float mode, uint32 count) noexcept {
            auto frame = device.BeginOffscreen(bench.target, {});
            if (frame) {
                frame.Value()->SetPipeline(pipeline);
                SetFill(*frame.Value(), Constants(0.5f, mode, 1.0f, 1.0f, 1.0f, 1.0f));
                frame.Value()->Draw(count);
            }

            return frame && device.EndFrame() && bench.Read(bench.target);
        };
        constexpr Rgba White = {255, 255, 255, 255};
        constexpr Rgba Black = {0, 0, 0, 255};
        // 띠는 정점 5개로 그린다. 다섯째 정점은 퇴화가 아니라 오른쪽 아래 반을 한 번 더 덮는
        // 삼각형이며, llvmpipe(mesa 26.2.7) linear 경로를 피하려고 둔다. 화면 정렬 사각형만 있는
        // bin에서 llvmpipe가 셰이더를 AoS u8로 컴파일하면 load_ubo의 정수 offset이 상수
        // 변환(float_to_ubyte)으로 0이 되어 PS가 push constant 첫 vec4를 읽는다
        // (LP_PERF=no_rast_linear로 사라짐, 2026-11-18 확인, mesa 버그).
        Check(draw(stripPipeline.Value(), StripQuad, 5) && bench.PixelIs(0, 0, White) &&
                  bench.PixelIs(7, 7, White),
              "triangle strip covers the target");
        Check(draw(linePipeline.Value(), MiddleLine, 2) && bench.PixelIs(4, 4, White) &&
                  bench.PixelIs(4, 1, Black),
              "line list draws the middle row");
        Check(draw(pointPipeline.Value(), MiddlePoint, 1) && bench.PixelIs(4, 4, White) &&
                  bench.PixelIs(3, 3, Black),
              "point list draws the middle pixel");
        auto frame = device.BeginOffscreen(bench.target, {});
        if (frame) {
            frame.Value()->SetPipeline(fill.Value());
            frame.Value()->SetViewport({0.0f, 0.0f, TargetSize / 2.0f, TargetSize});
            SetFill(*frame.Value(), Constants(0.5f, FullScreen, 1.0f, 1.0f, 1.0f, 1.0f));
            frame.Value()->Draw(3);
        }

        Check(frame && device.EndFrame() && bench.Read(bench.target) &&
                  bench.PixelIs(1, 4, White) && bench.PixelIs(6, 4, Black),
              "viewport limits the draw to the left half");
    }

    Result<PipelineHandle>* pipelines[] = {&stripPipeline, &linePipeline, &pointPipeline, &fill};
    for (Result<PipelineHandle>* pipeline : pipelines) {
        if (*pipeline) {
            device.Retire(pipeline->Value());
        }
    }
}

// 버퍼·텍스처 복사와 UAV clear를 attachment 없는 패스에서 하고 바이트를 대조한다.
void RunCopies(Bench& bench) noexcept {
    Device& device = bench.device;
    Allocator& allocator = bench.allocator;
    Array<uint8> pattern(allocator);
    Check(pattern.TryResize(256).IsOk(), "copy pattern memory");
    for (usize index = 0; index < pattern.Size(); ++index) {
        pattern[index] = static_cast<uint8>(index * 7 + 3);
    }

    BufferDesc sourceDesc;
    sourceDesc.size = 256;
    sourceDesc.usage = BufferUsage::Vertex;
    auto source = device.CreateBuffer(sourceDesc, pattern.View());
    auto destination = bench.Buffer(256, BufferUsage::Vertex, 0, 0);
    auto raw = bench.Buffer(
        64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Raw, 0, 0x11);
    auto typed = bench.Buffer(64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite, 0, 0x22);
    auto structured = bench.Buffer(
        64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite | BufferUsage::Structured, 16, 0x33);
    auto floats = bench.Buffer(64, BufferUsage::ShaderRead | BufferUsage::ShaderWrite, 0, 0);
    Array<uint8> image(allocator);
    Check(image.TryResize(static_cast<usize>(TargetSize) * TargetSize * 4).IsOk(),
          "copy image memory");
    for (usize index = 0; index < image.Size(); ++index) {
        image[index] = static_cast<uint8>(index * 13 + 5);
    }

    auto textureSource =
        bench.Texture(PixelFormat::RGBA8Unorm, TextureUsage::Sampled, image.View());
    platform::MemorySet(image.Data(), 0, image.Size());
    auto textureDestination =
        bench.Texture(PixelFormat::RGBA8Unorm, TextureUsage::Sampled, image.View());
    TextureDesc smallDesc;
    smallDesc.width = TargetSize / 2;
    smallDesc.height = TargetSize / 2;
    smallDesc.format = PixelFormat::RGBA8Unorm;
    smallDesc.usage = TextureUsage::RenderTarget;
    auto small = device.CreateTexture(smallDesc, {});
    auto history = bench.Texture(PixelFormat::RGBA8Unorm, TextureUsage::RenderTarget);
    // 4x MSAA 대상이다(표본 수가 다른 복사 거부 — 장치가 4x RGBA8을 받을 때만).
    constexpr uint32 MsaaCopySamples = 4;
    Result<TextureHandle> msaa = Result<TextureHandle>::Failure(ErrorCode::Unsupported);
    if ((device.GetPixelFormatSampleCounts(PixelFormat::RGBA8Unorm) &
         SampleCountBit(MsaaCopySamples)) != 0) {
        TextureDesc msaaDesc;
        msaaDesc.width = TargetSize;
        msaaDesc.height = TargetSize;
        msaaDesc.format = PixelFormat::RGBA8Unorm;
        msaaDesc.usage = TextureUsage::RenderTarget;
        msaaDesc.sampleCount = MsaaCopySamples;
        msaa = device.CreateTexture(msaaDesc, {});
        Check(msaa.IsOk(), "a 4x MSAA RGBA8 texture for the copy checks");
    }

    Check(source && destination && raw && typed && structured && floats && textureSource &&
              textureDestination && small && history,
          "copy buffers and textures");
    if (!source || !destination || !raw || !typed || !structured || !floats || !textureSource ||
        !textureDestination || !small || !history) {
        return;
    }

    auto rawView = bench.View(raw.Value(), BufferViewKind::Raw, ViewAccess::ReadWrite,
                              PixelFormat::Unknown, 8);
    auto typedView = bench.View(typed.Value(), BufferViewKind::Typed, ViewAccess::ReadWrite,
                                PixelFormat::R32Uint, 4);
    auto structuredView = bench.View(structured.Value(), BufferViewKind::Structured,
                                     ViewAccess::ReadWrite, PixelFormat::Unknown, 2);
    auto readView =
        bench.View(typed.Value(), BufferViewKind::Typed, ViewAccess::Read, PixelFormat::R32Uint, 4);
    auto floatView = bench.View(floats.Value(), BufferViewKind::Typed, ViewAccess::ReadWrite,
                                PixelFormat::RGBA32Float);
    const bool floatWritable = HasPixelFormatCaps(
        device.GetPixelFormatCaps(PixelFormat::RGBA32Float), PixelFormatCaps::TexelBufferWrite);
    Check(rawView && typedView && structuredView && readView && (floatView || !floatWritable),
          "clear views");

    // history 대상: 화면을 그린 RenderTarget을 다른 RenderTarget에 복사한다.
    auto fill = bench.Fill();
    auto frame = device.BeginOffscreen(bench.target, {});
    if (frame && fill) {
        frame.Value()->SetPipeline(fill.Value());
        SetFill(*frame.Value(), Constants(0.5f, FullScreen, 0.0f, 0.0f, 1.0f, 1.0f));
        frame.Value()->Draw(3);
    }

    Check(frame && device.EndFrame(), "history source frame");
    const uint64 ignoredBefore = device.IgnoredDraws();
    frame = device.BeginPass(PassDesc{});
    Check(frame.IsOk(), "a pass without attachments begins");
    if (frame) {
        CommandContext& commands = *frame.Value();
        Check(commands.CopyBuffer(destination.Value(), 64, source.Value(), 32, 128).IsOk(),
              "buffer copy records");
        Check(commands.CopyBuffer(source.Value(), 0, source.Value(), 128, 64).Error() ==
                      ErrorCode::InvalidArgument &&
                  commands.CopyBuffer(destination.Value(), 200, source.Value(), 0, 64).Error() ==
                      ErrorCode::InvalidArgument &&
                  commands.CopyBuffer(destination.Value(), 2, source.Value(), 0, 64).Error() ==
                      ErrorCode::InvalidArgument,
              "buffer copies within one buffer, out of range or unaligned are rejected");
        if (rawView && typedView && structuredView && readView) {
            Check(commands.ClearWritableBufferView(rawView.Value(), 0xDEADBEEFu).IsOk() &&
                      commands.ClearWritableBufferView(typedView.Value(), 7).IsOk(),
                  "UAV clears of raw and R32Uint typed views record");
            Check(commands.ClearWritableBufferView(readView.Value(), 1).Error() ==
                      ErrorCode::InvalidArgument,
                  "clearing a read view is rejected");
            Check(commands.ClearWritableBufferView(structuredView.Value(), 1).Error() ==
                      ErrorCode::Unsupported,
                  "clearing a structured view is unsupported (D3D12 does not clear them)");
        }

        if (floatView) {
            Check(commands.ClearWritableBufferView(floatView.Value(), 1).Error() ==
                      ErrorCode::Unsupported,
                  "clearing a non 32-bit integer typed view is unsupported");
        }

        Check(commands.CopyTexture(textureDestination.Value(), textureSource.Value()).IsOk() &&
                  commands.CopyTexture(history.Value(), bench.target).IsOk(),
              "texture copies record");
        Check(commands.CopyTexture(textureSource.Value(), textureSource.Value()).Error() ==
                      ErrorCode::InvalidArgument &&
                  commands.CopyTexture(small.Value(), history.Value()).Error() ==
                      ErrorCode::InvalidArgument,
              "texture copies onto itself or of another size are rejected");
        if (msaa) {
            Check(commands.CopyTexture(msaa.Value(), history.Value()).Error() ==
                          ErrorCode::InvalidArgument &&
                      commands.CopyTexture(history.Value(), msaa.Value()).Error() ==
                          ErrorCode::InvalidArgument,
                  "texture copies between different sample counts are rejected");
        }

        // attachment 없는 패스의 그리기는 무시된다.
        if (fill) {
            commands.SetPipeline(fill.Value());
            commands.Draw(3);
        }
    }

    Check(frame && device.EndFrame(), "copy pass submits");
    Check(device.IgnoredDraws() - ignoredBefore == 1,
          "a draw in a pass without attachments is ignored");
    // 표본 수가 다른 파이프라인의 그리기는 무시한다(RenderBase 개정 76): 4x 패스에서 1표본 fill은
    // 무시하고 4x fill은 그린다(대조군).
    if (msaa && fill) {
        PipelineDesc msaaDesc;
        msaaDesc.sampleCount = MsaaCopySamples;
        auto msaaFill = bench.Fill(msaaDesc);
        PassDesc msaaPass;
        msaaPass.colorCount = 1;
        msaaPass.colors[0].texture = msaa.Value();
        const uint64 ignoredMsaa = device.IgnoredDraws();
        auto msaaFrame = msaaFill ? device.BeginPass(msaaPass)
                                  : Result<CommandContext*>::Failure(msaaFill.Error());
        if (msaaFrame) {
            CommandContext& commands = *msaaFrame.Value();
            commands.SetPipeline(fill.Value());
            SetFill(commands, Constants(0.5f, FullScreen, 1.0f, 0.0f, 0.0f, 1.0f));
            commands.Draw(3);
            commands.SetPipeline(msaaFill.Value());
            SetFill(commands, Constants(0.5f, FullScreen, 0.0f, 1.0f, 0.0f, 1.0f));
            commands.Draw(3);
        }

        Check(msaaFrame && device.EndFrame(), "a 4x MSAA pass with a 4x pipeline submits");
        Check(device.IgnoredDraws() - ignoredMsaa == 1,
              "a draw whose pipeline sample count differs from the pass is ignored, a matching "
              "one is drawn");
        if (msaaFill) {
            device.Retire(msaaFill.Value());
        }
    }

    Array<uint8> read(allocator);
    bool copied =
        read.TryResize(256).IsOk() && device.ReadBuffer(destination.Value(), 0, read.View()).IsOk();
    for (usize index = 0; copied && index < 256; ++index) {
        const uint8 expected = index >= 64 && index < 192 ? pattern[index - 32] : 0;
        copied = read[index] == expected;
    }

    Check(copied, "buffer copy bytes match");
    const auto words = [&](BufferHandle buffer, uint32 value, usize cleared, uint8 rest) noexcept {
        Array<uint8> bytes(allocator);
        if (!bytes.TryResize(64) || !device.ReadBuffer(buffer, 0, bytes.View())) {
            return false;
        }

        for (usize index = 0; index < 64; ++index) {
            const uint8 expected =
                index < cleared ? static_cast<uint8>(value >> ((index % 4) * 8)) : rest;
            if (bytes[index] != expected) {
                printf("    byte %zu = 0x%02X, expected 0x%02X\n", index, bytes[index], expected);
                return false;
            }
        }

        return true;
    };
    Check(words(raw.Value(), 0xDEADBEEFu, 32, 0x11), "raw UAV clear fills only the view range");
    Check(words(typed.Value(), 7, 16, 0x22), "typed UAV clear fills only the view range");
    Check(words(structured.Value(), 0x33333333u, 0, 0x33),
          "a rejected structured UAV clear leaves the buffer unchanged");
    Array<uint8> pixels(allocator);
    bool textureCopied = pixels.TryResize(image.Size()).IsOk() &&
                         device.ReadTexture(textureDestination.Value(), 0, 0, pixels.View()).IsOk();
    for (usize index = 0; textureCopied && index < pixels.Size(); ++index) {
        textureCopied = pixels[index] == static_cast<uint8>(index * 13 + 5);
    }

    Check(textureCopied, "texture copy bytes match");
    Check(bench.Read(history.Value()) && bench.PixelIs(4, 4, {0, 0, 255, 255}),
          "render target copy keeps the drawn frame (history)");
    Result<BufferViewHandle>* views[] = {&rawView, &typedView, &structuredView, &readView,
                                         &floatView};
    for (Result<BufferViewHandle>* view : views) {
        if (*view) {
            device.Retire(view->Value());
        }
    }

    const BufferHandle buffers[] = {source.Value(), destination.Value(), raw.Value(),
                                    typed.Value(),  structured.Value(),  floats.Value()};
    for (BufferHandle buffer : buffers) {
        device.Retire(buffer);
    }

    const TextureHandle textures[] = {textureSource.Value(), textureDestination.Value(),
                                      small.Value(), history.Value()};
    for (TextureHandle texture : textures) {
        device.Retire(texture);
    }

    if (msaa) {
        device.Retire(msaa.Value());
    }

    if (fill) {
        device.Retire(fill.Value());
    }
}

// 한 버퍼를 작은 view로 지운 뒤, 같은 자리에서 시작하는 더 큰 view로 같은 값을 지운다. 그래프 풀의
// 버퍼를 크기가 다른 자원이 이어 쓸 때의 순서다. NVIDIA의 D3D11 드라이버는 둘째 지우기를 이미 지운
// 것으로 보고 건너뛴다(Docs/Guides/Troubleshooting 7.113). WARP는 건너뛰지 않는다.
void RunNestedClears(Bench& bench) noexcept {
    constexpr uint32 Words = 1728;
    constexpr uint32 BufferWords = 16384;
    Device& device = bench.device;
    SystemAllocator allocator;
    const BufferViewKind kinds[] = {BufferViewKind::Raw, BufferViewKind::Typed};
    for (const BufferViewKind kind : kinds) {
        const bool isRaw = kind == BufferViewKind::Raw;
        const BufferUsage writable = BufferUsage::ShaderRead | BufferUsage::ShaderWrite;
        const PixelFormat format = isRaw ? PixelFormat::Unknown : PixelFormat::R32Uint;
        auto buffer = bench.Buffer(BufferWords * sizeof(uint32),
                                   isRaw ? writable | BufferUsage::Raw : writable, 0, 0x11);
        if (!buffer) {
            Check(false, "a buffer for the nested clears");
            continue;
        }

        auto small = bench.View(buffer.Value(), kind, ViewAccess::ReadWrite, format, 1);
        auto large = bench.View(buffer.Value(), kind, ViewAccess::ReadWrite, format, Words);
        auto pass = small && large ? device.BeginPass(PassDesc{})
                                   : Result<CommandContext*>::Failure(ErrorCode::InvalidArgument);
        const bool recorded =
            pass && pass.Value()->ClearWritableBufferView(large.Value(), 0x01010101u).IsOk() &&
            pass.Value()->ClearWritableBufferView(small.Value(), 0).IsOk() &&
            pass.Value()->ClearWritableBufferView(large.Value(), 0).IsOk();
        Check(pass && device.EndFrame() && recorded, "the nested clears submit");
        Array<uint8> bytes(allocator);
        uint32 left = 0;
        uint32 outside = 0;
        const bool read = bytes.TryResize(BufferWords * sizeof(uint32)).IsOk() &&
                          device.ReadBuffer(buffer.Value(), 0, bytes.View()).IsOk();
        for (usize index = 0; read && index < bytes.Size(); ++index) {
            const bool inside = index < Words * sizeof(uint32);
            left += inside && bytes[index] != 0 ? 1u : 0u;
            outside += !inside && bytes[index] != 0x11 ? 1u : 0u;
        }

        if (left != 0 || outside != 0) {
            printf("    %s view: %u bytes keep the old value, %u bytes outside the view changed\n",
                   isRaw ? "raw" : "typed", left, outside);
        }

        Check(read && left == 0 && outside == 0,
              "a clear through a larger view after a smaller one fills the whole larger view");
        if (small) {
            device.Retire(small.Value());
        }

        if (large) {
            device.Retire(large.Value());
        }

        device.Retire(buffer.Value());
    }
}

// 그리기별 상수(RenderBase 결정 R7, SX2): 크기 규칙·셰이더 대조는 생성 때, 크기 불일치는
// SetDrawConstants에서 거부한다. 값은 기록마다 0으로 시작하고 SetPipeline으로 바뀌지 않으며, 크기가
// 다른 파이프라인은 같은 값의 앞부분을 읽는다.
void RunDrawConstants(Bench& bench) noexcept {
    Device& device = bench.device;
    const auto tintPipeline = [&](uint32 bytes) noexcept {
        PipelineDesc desc;
        desc.drawConstantBytes = bytes;
        return bench.Pipeline(desc, shaders::FullScreenVS, shaders::TintPS);
    };
    auto tooLarge = tintPipeline(MaxDrawConstantBytes + DrawConstantAlignment);
    auto unaligned = tintPipeline(DrawConstantAlignment + 8);
    auto computeTooLarge = bench.Compute(
        shaders::CommandWriterCS, MaxDrawConstantBytes + DrawConstantAlignment, "Items", "Codes");
    Check(tooLarge.Error() == ErrorCode::InvalidArgument &&
              unaligned.Error() == ErrorCode::InvalidArgument &&
              computeTooLarge.Error() == ErrorCode::InvalidArgument,
          "drawConstantBytes above 128 or not a multiple of 16 is rejected");
    // 셰이더가 읽는 블록이 선언보다 크면 거부한다(80 byte를 읽는 Fill에 64·0, 16 byte Tint에 0).
    PipelineDesc fillSmall;
    fillSmall.drawConstantBytes = 64;
    auto fillShort = bench.Pipeline(fillSmall, shaders::CommandFillVS, shaders::CommandFillPS);
    auto fillNone = bench.Pipeline({}, shaders::CommandFillVS, shaders::CommandFillPS);
    auto tintNone = tintPipeline(0);
    auto writerShort =
        bench.Compute(shaders::CommandWriterCS, DrawConstantAlignment, "Items", "Codes");
    Check(fillShort.Error() == ErrorCode::InvalidArgument &&
              fillNone.Error() == ErrorCode::InvalidArgument &&
              tintNone.Error() == ErrorCode::InvalidArgument &&
              writerShort.Error() == ErrorCode::InvalidArgument &&
              device.LastError().ByteCount() != 0,
          "pipelines declaring fewer draw constant bytes than the shader reads are rejected");
    // 셰이더보다 큰 선언은 받는다.
    auto tintWide = tintPipeline(MaxDrawConstantBytes);
    auto tint = tintPipeline(sizeof(TintConstants));
    auto fill = bench.Fill();
    // 상수를 읽지 않는 0 byte 파이프라인이다.
    auto none = bench.Pipeline({}, shaders::FullScreenVS, shaders::FormatFloatColorPS);
    Check(tintWide && tint && fill && none,
          "draw constant pipelines of 0, 16, 80 and 128 bytes are created");
    if (!tintWide || !tint || !fill || !none) {
        PrintLastError(device);
        return;
    }

    const TintConstants red = {{1.0f, 0.0f, 0.0f, 1.0f}};
    const TintConstants blue = {{0.0f, 0.0f, 1.0f, 1.0f}};
    // 기록 시작 값은 0이다: 상수를 올리지 않은 Tint가 (0, 0, 0, 0)을 그린다(흰색 clear 위).
    auto frame = device.BeginOffscreen(bench.target, ClearColor{1.0f, 1.0f, 1.0f, 1.0f});
    if (frame) {
        CommandContext& commands = *frame.Value();
        Check(commands.SetDrawConstants(DrawConstantBytes(red)).Error() ==
                  ErrorCode::InvalidArgument,
              "SetDrawConstants without a bound pipeline is rejected");
        commands.SetPipeline(tint.Value());
        commands.Draw(3);
    }

    Check(frame && device.EndFrame() && bench.Read(bench.target) &&
              bench.PixelIs(4, 4, {0, 0, 0, 0}),
          "draw constants start as zero in each recording");
    // 크기가 다른 파이프라인을 한 패스에서 번갈아 그린다(세로 띠: x 0–1 Tint 빨강, 2–4 Fill
    // 초록, 5–7 Tint를 다시 묶고 올리지 않음 → Fill이 바꾼 앞 16 byte (0.5, 0, 0, 0)을 읽는다).
    frame = device.BeginOffscreen(bench.target, {});
    if (frame) {
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(none.Value());
        Check(commands.SetDrawConstants({}).IsOk() &&
                  commands.SetDrawConstants(DrawConstantBytes(red)).Error() ==
                      ErrorCode::InvalidArgument,
              "a 0 byte pipeline takes only empty draw constants");
        commands.SetPipeline(tint.Value());
        Check(commands.SetDrawConstants(DrawConstantBytes(red)).IsOk() &&
                  commands.SetDrawConstants({}).Error() == ErrorCode::InvalidArgument &&
                  commands.SetDrawConstants(
                              DrawConstantBytes(Constants(0.5f, FullScreen, 0, 0, 1, 1)))
                          .Error() == ErrorCode::InvalidArgument,
              "draw constants of another size than the bound pipeline are rejected");
        commands.SetScissor({0, 0, 2, TargetSize});
        commands.Draw(3);
        commands.SetPipeline(fill.Value());
        Check(commands.SetDrawConstants(DrawConstantBytes(blue)).Error() ==
                  ErrorCode::InvalidArgument,
              "16 byte draw constants are rejected by an 80 byte pipeline");
        SetFill(commands, Constants(0.5f, FullScreen, 0.0f, 1.0f, 0.0f, 1.0f));
        commands.SetScissor({2, 0, 3, TargetSize});
        commands.Draw(3);
        commands.SetPipeline(tint.Value());
        commands.SetScissor({5, 0, 3, TargetSize});
        commands.Draw(3);
    }

    Check(frame && device.EndFrame() && bench.Read(bench.target) &&
              bench.PixelIs(1, 4, {255, 0, 0, 255}) && bench.PixelIs(3, 4, {0, 255, 0, 255}) &&
              bench.PixelIs(6, 4, {128, 0, 0, 0}),
          "16 and 80 byte pipelines in one pass read the shared draw constants");
    // 128 byte 선언 파이프라인은 128 byte를 받고, 셰이더는 그 앞 16 byte를 읽는다.
    frame = device.BeginOffscreen(bench.target, {});
    if (frame) {
        CommandContext& commands = *frame.Value();
        commands.SetPipeline(tintWide.Value());
        struct WideConstants {
            float values[MaxDrawConstantBytes / sizeof(float)] = {};
        } wide;
        wide.values[2] = 1.0f;
        wide.values[3] = 1.0f;
        Check(commands.SetDrawConstants(DrawConstantBytes(wide)).IsOk(),
              "128 byte draw constants are accepted");
        commands.Draw(3);
    }

    Check(frame && device.EndFrame() && bench.Read(bench.target) &&
              bench.PixelIs(4, 4, {0, 0, 255, 255}),
          "a 128 byte pipeline reads the front of its draw constants");
    device.Retire(tintWide.Value());
    device.Retire(tint.Value());
    device.Retire(fill.Value());
    device.Retire(none.Value());
}

// 능력·규칙 위반은 다른 것으로 바꾸지 않고 명시 실패한다.
void RunRejections(Bench& bench) noexcept {
    Device& device = bench.device;
    const DeviceFeatures& features = device.Caps().features;
    auto outside = bench.Compute(shaders::CommandOutsideCS, 0, "Marks");
    Check(outside.Error() == ErrorCode::InvalidArgument,
          "compute resources outside the pipeline binding names are rejected");
    PipelineDesc tooMany;
    tooMany.colorTargetCount = MaxColorTargets + 1;
    PipelineDesc depthWithoutTarget;
    depthWithoutTarget.depthStencil.depthTest = true;
    PipelineDesc stencilWithoutPlane;
    stencilWithoutPlane.depthFormat = PixelFormat::D32Float;
    stencilWithoutPlane.depthStencil.stencilTest = true;
    Check(bench.Fill(tooMany).Error() == ErrorCode::InvalidArgument &&
              bench.Fill(depthWithoutTarget).Error() == ErrorCode::InvalidArgument &&
              bench.Fill(stencilWithoutPlane).Error() == ErrorCode::InvalidArgument,
          "pipeline state rule violations are InvalidArgument");
    // 깊이 bias 상한·깊이 clamp는 능력이 없으면 Unsupported, 있으면 만든다.
    PipelineDesc biasClamp;
    biasClamp.raster.depthBias = 4;
    biasClamp.raster.depthBiasClamp = 0.5f;
    PipelineDesc depthClamp;
    depthClamp.raster.depthClamp = true;
    auto clamped = bench.Fill(biasClamp);
    auto unclipped = bench.Fill(depthClamp);
    Check(features.depthBiasClamp ? clamped.IsOk() : clamped.Error() == ErrorCode::Unsupported,
          "depth bias clamp follows DeviceFeatures::depthBiasClamp");
    Check(features.depthClamp ? unclipped.IsOk() : unclipped.Error() == ErrorCode::Unsupported,
          "depth clamp follows DeviceFeatures::depthClamp");
    PipelineDesc alphaToCoverage;
    alphaToCoverage.alphaToCoverage = true;
    auto coverage = bench.Fill(alphaToCoverage);
    Check(features.alphaToCoverage ? coverage.IsOk() : coverage.Error() == ErrorCode::Unsupported,
          "alpha to coverage follows DeviceFeatures::alphaToCoverage");
    Result<PipelineHandle>* pipelines[] = {&clamped, &unclipped, &coverage};
    for (Result<PipelineHandle>* pipeline : pipelines) {
        if (*pipeline) {
            device.Retire(pipeline->Value());
        }
    }

    // 패스 attachment: 크기가 다른 attachment, 색 자리의 깊이 텍스처는 InvalidArgument다.
    TextureDesc smallDesc;
    smallDesc.width = TargetSize / 2;
    smallDesc.height = TargetSize / 2;
    smallDesc.format = PixelFormat::RGBA8Unorm;
    smallDesc.usage = TextureUsage::RenderTarget;
    auto small = device.CreateTexture(smallDesc, {});
    auto depth = bench.Texture(PixelFormat::D32Float, TextureUsage::DepthStencil);
    if (small && depth) {
        PassDesc mismatched;
        mismatched.colorCount = 2;
        mismatched.colors[0].texture = bench.target;
        mismatched.colors[1].texture = small.Value();
        PassDesc depthAsColor;
        depthAsColor.colorCount = 1;
        depthAsColor.colors[0].texture = depth.Value();
        PassDesc twice;
        twice.colorCount = 2;
        twice.colors[0].texture = bench.target;
        twice.colors[1].texture = bench.target;
        Check(device.BeginPass(mismatched).Error() == ErrorCode::InvalidArgument &&
                  device.BeginPass(depthAsColor).Error() == ErrorCode::InvalidArgument &&
                  device.BeginPass(twice).Error() == ErrorCode::InvalidArgument,
              "pass attachments of different sizes, wrong usage or listed twice are rejected");
    }

    if (small) {
        device.Retire(small.Value());
    }

    if (depth) {
        device.Retire(depth.Value());
    }

    // 파이프라인 종류가 맞지 않는 그리기·dispatch와 그룹 수 한도 밖 dispatch는 무시된다.
    auto fill = bench.Fill();
    auto marker = bench.Compute(shaders::CommandMarkerCS, 0, "Marks");
    if (fill && marker) {
        const uint64 ignoredBefore = device.IgnoredDraws();
        auto frame = device.BeginOffscreen(bench.target, {});
        if (frame) {
            CommandContext& commands = *frame.Value();
            commands.SetPipeline(fill.Value());
            commands.Dispatch(1);
            commands.SetPipeline(marker.Value());
            commands.Draw(3);
            const uint32 groups = device.Caps().limits.computeGroupCount[0];
            if (groups != NumericLimits<uint32>::Max()) {
                commands.Dispatch(groups + 1);
            } else {
                commands.Dispatch(1);
            }
        }

        Check(frame && device.EndFrame() && device.IgnoredDraws() - ignoredBefore == 3,
              "dispatches of graphics pipelines, draws of compute pipelines and oversized or "
              "unbound dispatches are ignored");
    }

    if (fill) {
        device.Retire(fill.Value());
    }

    if (marker) {
        device.Retire(marker.Value());
    }
}

} // namespace

uint32 RunCommandChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    const uint64 validationBefore = device.ValidationErrorCount();
    Bench bench(device, allocator);
    auto target = bench.Texture(PixelFormat::RGBA8Unorm, TextureUsage::RenderTarget);
    Check(target.IsOk(), "render target");
    if (!target) {
        return failures;
    }

    bench.target = target.Value();
    RunComputeWrites(bench);
    RunDescriptorRollOver(bench);
    RunIndirect(bench);
    RunMultipleTargets(bench);
    RunDualSourceBlend(bench);
    RunDepthStencil(bench);
    RunTopologyAndViewport(bench);
    RunCopies(bench);
    RunNestedClears(bench);
    RunDrawConstants(bench);
    RunRejections(bench);
    device.Retire(bench.target);
    auto idle = device.WaitIdle();
    Check(idle.IsOk(), "wait idle");
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    printf("  %s commands: %u failures\n", name, failures);
    return failures;
}

} // namespace sandbox
