#include "TextureStreamingSelfTest.h"
#include "SandboxShaders.h"
#include "TextureBench.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Platform/Memory.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RenderStreamSource.h>
#include <TextureStreaming/MipTransferQueue.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// 셰이더로 읽은 값과 기대값의 허용 차이(8-bit 단위)다.
constexpr int StreamColorTolerance = 2;
// BC7 블록의 크기다.
constexpr uint32 BlockExtent = 4;
constexpr uint32 BlockBytes = 16;
// 시험하는 텍스처의 가장 작은 mip이 갖는 byte의 상한이다. BC7 블록 하나씩 다섯 면이 가장 크다.
constexpr usize MaxLastMipBytes = 80;

// 시험하는 텍스처 하나다. 전체 사슬은 1×1×1까지다. tailMips는 처음에 상주하는 mip 수다.
struct StreamCase {
    const char* label;
    TextureDimension dimension;
    PixelFormat format;
    uint32 width;
    uint32 height;
    uint32 depth;
    uint32 arraySize;
    uint32 mipLevels;
    uint32 tailMips;
};

// 200×120은 큰 mip이 블록의 배수가 아니라 BC7로는 스트리밍하지 않는다(MipTransferQueue::CanReside).
constexpr StreamCase Cases[] = {
    {"2D RGBA8", TextureDimension::Texture2D, PixelFormat::RGBA8Unorm, 256, 256, 1, 1, 9, 4},
    {"2D RGBA8 sRGB", TextureDimension::Texture2D, PixelFormat::RGBA8UnormSrgb, 256, 256, 1, 1, 9,
     4},
    {"2D RGBA16F", TextureDimension::Texture2D, PixelFormat::RGBA16Float, 256, 256, 1, 1, 9, 4},
    {"2D BC7", TextureDimension::Texture2D, PixelFormat::BC7Unorm, 256, 256, 1, 1, 9, 4},
    {"2D 200x120", TextureDimension::Texture2D, PixelFormat::RGBA8Unorm, 200, 120, 1, 1, 8, 3},
    {"2D array RGBA8", TextureDimension::Texture2DArray, PixelFormat::RGBA8Unorm, 64, 64, 1, 5, 7,
     3},
    {"2D array BC7", TextureDimension::Texture2DArray, PixelFormat::BC7Unorm, 64, 64, 1, 5, 7, 3},
    {"3D RGBA8", TextureDimension::Texture3D, PixelFormat::RGBA8Unorm, 32, 16, 8, 1, 6, 3},
    {"3D RGBA16F", TextureDimension::Texture3D, PixelFormat::RGBA16Float, 32, 16, 8, 1, 6, 3}};

uint32 streamFailures = 0;
const char* streamBackend = "";
const char* streamMode = "";

void StreamCheck(bool condition, const char* label, const char* what) noexcept {
    if (!condition) {
        ++streamFailures;
        printf("  [FAIL] %s texture streaming (%s) %s: %s\n", streamBackend, streamMode, label,
               what);
    }
}

// texel(블록 압축이면 블록) 하나의 한 채널 값이다. mip, 면, 자리, 채널을 모두 섞으므로 하나라도
// 밀리면 달라진다. 알파도 섞는다.
uint8 ChannelValue(uint32 mip, uint32 slice, uint32 x, uint32 y, uint32 channel) noexcept {
    uint32 state = mip * 0x9e3779b1u ^ slice * 0x85ebca77u ^ x * 0xc2b2ae3du ^ y * 0x27d4eb2fu ^
                   channel * 0x165667b1u;
    state ^= state >> 15;
    state *= 0x2c1b3c6du;
    state ^= state >> 12;
    state *= 0x297a2d39u;
    state ^= state >> 15;
    return static_cast<uint8>(state >> 24);
}

TextureDesc FullDescOf(const StreamCase& value) noexcept {
    TextureDesc desc;
    desc.dimension = value.dimension;
    desc.width = value.width;
    desc.height = value.height;
    desc.depth = value.depth;
    desc.arraySize = value.arraySize;
    desc.format = value.format;
    desc.mipLevels = value.mipLevels;
    desc.sampler.filter = Filter::Point;
    desc.sampler.addressU = AddressMode::Clamp;
    desc.sampler.addressV = AddressMode::Clamp;
    desc.sampler.addressW = AddressMode::Clamp;
    return desc;
}

uint32 SlicesOf(const TextureDesc& desc, uint32 mip) noexcept {
    return desc.dimension == TextureDimension::Texture3D ? MipExtent(desc.depth, mip)
                                                         : desc.arraySize;
}

// 한 색으로만 된 BC7 블록(mode 6)을 쓴다. 채널마다 7 bit와 p bit 하나라 8 bit 색이 거의 그대로
// 남는다. p bit는 네 채널이 함께 쓰므로 0으로 둔다.
void WriteBlock(uint8* block, const uint8* color) noexcept {
    platform::MemorySet(block, 0, BlockBytes);
    uint32 at = 0;
    const auto write = [&](uint32 value, uint32 bits) noexcept {
        for (uint32 bit = 0; bit < bits; ++bit, ++at) {
            block[at / 8] = static_cast<uint8>(block[at / 8] | ((value >> bit) & 1u) << (at % 8));
        }
    };
    write(1u << 6, 7);
    for (uint32 channel = 0; channel < 4; ++channel) {
        write(color[channel] >> 1u, 7);
        write(color[channel] >> 1u, 7);
    }
}

// 전체 사슬의 내용이다. 배치는 장치의 초기 픽셀과 같다: 큰 mip부터, mip마다 모든 면.
struct StreamData {
    explicit StreamData(Allocator& allocator) noexcept : bytes(allocator) {
    }

    bool Fill(const TextureDesc& full) noexcept {
        desc = full;
        if (!bytes.TryResize(static_cast<usize>(TextureDataBytes(full)))) {
            return false;
        }

        const bool isBlocks = full.format == PixelFormat::BC7Unorm;
        uint8* out = bytes.Data();
        for (uint32 mip = 0; mip < full.mipLevels; ++mip) {
            uint32 columns = MipExtent(full.width, mip);
            uint32 rows = MipExtent(full.height, mip);
            if (isBlocks) {
                columns = (columns + BlockExtent - 1) / BlockExtent;
                rows = (rows + BlockExtent - 1) / BlockExtent;
            }

            for (uint32 slice = 0; slice < SlicesOf(full, mip); ++slice) {
                for (uint32 texel = 0; texel < columns * rows; ++texel) {
                    uint8 color[4];
                    for (uint32 channel = 0; channel < 4; ++channel) {
                        color[channel] =
                            ChannelValue(mip, slice, texel % columns, texel / columns, channel);
                    }

                    out += Write(out, color);
                }
            }
        }

        return out == bytes.Data() + bytes.Size();
    }

    usize OffsetOf(uint32 mip) const noexcept {
        usize offset = 0;
        for (uint32 index = 0; index < mip; ++index) {
            offset += static_cast<usize>(TextureMipBytes(desc, index));
        }

        return offset;
    }

    Span<const uint8> Mip(uint32 mip) const noexcept {
        return bytes.View().Slice(OffsetOf(mip), static_cast<usize>(TextureMipBytes(desc, mip)));
    }

    // 셰이더가 읽은 값(8-bit로 되돌린 것)이 이 자리의 texel과 같은가다.
    bool Matches(const uint8* actual, uint32 mip, uint32 slice, uint32 x, uint32 y) const noexcept {
        const bool isBlocks = desc.format == PixelFormat::BC7Unorm;
        const uint32 column = isBlocks ? x / BlockExtent : x;
        const uint32 row = isBlocks ? y / BlockExtent : y;
        for (uint32 channel = 0; channel < 4; ++channel) {
            const uint8 value = ChannelValue(mip, slice, column, row, channel);
            const int delta = static_cast<int>(actual[channel]) - Shown(value, channel);
            if (delta > StreamColorTolerance || delta < -StreamColorTolerance) {
                return false;
            }
        }

        return true;
    }

    TextureDesc desc;
    Array<uint8> bytes;

private:
    usize Write(uint8* out, const uint8* color) const noexcept {
        if (desc.format == PixelFormat::BC7Unorm) {
            WriteBlock(out, color);
            return BlockBytes;
        }

        if (desc.format == PixelFormat::RGBA16Float) {
            for (uint32 channel = 0; channel < 4; ++channel) {
                // [0.5, 1)의 half다: 지수는 고정이고 가수의 위 8 bit가 값이다.
                const uint16 half = static_cast<uint16>(0x3800u | color[channel] << 2u);
                platform::MemoryCopy(out + channel * sizeof(half), &half, sizeof(half));
            }

            return 4 * sizeof(uint16);
        }

        platform::MemoryCopy(out, color, 4);
        return 4;
    }

    // 셰이더가 RGBA8Unorm 대상에 그대로 썼을 때의 값이다.
    int Shown(uint8 value, uint32 channel) const noexcept {
        if (desc.format == PixelFormat::RGBA16Float) {
            return static_cast<int>(127.5f + static_cast<float>(value) * 255.0f / 512.0f + 0.5f);
        }

        if (desc.format == PixelFormat::RGBA8UnormSrgb && channel < 3) {
            const LinearColor linear = LinearColor::FromSRGB(Color(value, value, value, 255));
            return static_cast<int>(linear.r * 255.0f + 0.5f);
        }

        return value;
    }
};

// 메모리에서 바로 읽는 소스다. isHeld면 읽기를 쥐고 있다가 취소를 받을 때 끝낸다. 게임 lane만
// 부른다.
class MemorySource final : public render::RenderStreamSource {
public:
    MemorySource(const StreamData& data, Allocator& allocator) noexcept
        : data_(data), held_(allocator) {
    }

    Result<void> Read(render::RenderStreamRead& read,
                      render::RenderStreamPriority) noexcept override {
        if (isHeld) {
            return held_.TryPushBack(&read);
        }

        const Span<const uint8> mip = data_.Mip(read.part);
        if (read.offset > mip.Size() || read.destination.Size() > mip.Size() - read.offset) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        platform::MemoryCopy(read.destination.Data(), mip.Data() + read.offset,
                             read.destination.Size());
        read.complete(read, ErrorCode::None);
        return Result<void>::Success();
    }

    void Cancel(render::RenderStreamRead& read) noexcept override {
        for (usize index = 0; index < held_.Size(); ++index) {
            if (held_[index] == &read) {
                (void)held_.TryRemoveAt(index);
                read.complete(read, ErrorCode::Cancelled);
                return;
            }
        }
    }

    void OnRendererReleased() noexcept override {
        ++releases;
    }

    usize HeldCount() const noexcept {
        return held_.Size();
    }

    bool isHeld = false;
    uint32 releases = 0;

private:
    const StreamData& data_;
    Array<render::RenderStreamRead*> held_;
};

// 렌더 lane이 한 텍스처에 쓰는 것이다. 작업이 쓰고, 게임 lane은 Drain 뒤에만 읽는다.
struct StreamProbe {
    const StreamData* data = nullptr;
    Allocator* allocator = nullptr;
    render::RenderHandle texture;
    TextureBench bench;
    bool isCreated = false;
    bool isSubmitted = false;
    bool sameBytes = false;
    bool samePixels = false;
    bool sameMipCount = false;
};

// 렌더 lane 작업 하나다. mips는 그때 상주해야 하는 mip 수다.
struct ProbeJob {
    StreamProbe* probe = nullptr;
    uint32 mips = 0;
};

} // namespace

} // namespace sandbox

ROCKS_LANE_TRANSFERABLE(sandbox::ProbeJob);

namespace sandbox {

namespace {

TextureHandle TextureOf(render::RenderLaneContext& context, const StreamProbe& probe) noexcept {
    auto texture = context.Handles().Texture(probe.texture);
    return texture ? texture.Value() : TextureHandle{};
}

void CreateOnLane(render::RenderLaneContext& context, ProbeJob& job) noexcept {
    StreamProbe& probe = *job.probe;
    const TextureDesc& full = probe.data->desc;
    const uint32 skipped = full.mipLevels - job.mips;
    TextureDesc desc = full;
    desc.width = MipExtent(full.width, skipped);
    desc.height = MipExtent(full.height, skipped);
    desc.depth = MipExtent(full.depth, skipped);
    desc.mipLevels = job.mips;
    const usize offset = probe.data->OffsetOf(skipped);
    auto created = context.Device().CreateTexture(
        desc, probe.data->bytes.View().Slice(offset, probe.data->bytes.Size() - offset));
    if (!created) {
        PrintLastError(context.Device());
        return;
    }

    // 상주한 mip과 면(배열의 layer, 3D의 깊이)마다 texel 하나를 읽는다.
    const bool isVolume = full.dimension == TextureDimension::Texture3D;
    const bool isArray = full.dimension == TextureDimension::Texture2DArray;
    const shaders::ShaderTypeDesc& shader = isVolume  ? shaders::TextureVolumeMipPS
                                            : isArray ? shaders::TextureArrayMipPS
                                                      : shaders::TextureLoadMipPS;
    const char* binding = isVolume ? "VolumeMips" : isArray ? "LayerMips" : "Source";
    const uint32 columns = full.mipLevels * SlicesOf(full, 0);
    const bool isBound = context.Handles().BindTexture(probe.texture, created.Value()).IsOk();
    probe.isCreated = isBound && probe.bench.Initialize(context.Device(), columns, shader, binding);
}

// 지금 텍스처를 그려 제출하고 기다리지 않는다. 바로 뒤의 전송은 GPU가 아직 읽는 텍스처를 바꾼다.
void SubmitOnLane(render::RenderLaneContext& context, ProbeJob& job) noexcept {
    StreamProbe& probe = *job.probe;
    probe.isSubmitted = probe.bench.Submit(TextureOf(context, probe));
}

bool SameBytes(Device& device, const StreamProbe& probe, TextureHandle texture,
               uint32 mips) noexcept {
    const uint32 skipped = probe.data->desc.mipLevels - mips;
    for (uint32 mip = 0; mip < mips; ++mip) {
        const Span<const uint8> expected = probe.data->Mip(skipped + mip);
        Array<uint8> read(*probe.allocator);
        if (!read.TryResize(expected.Size())) {
            return false;
        }

        if (!device.ReadTexture(texture, mip, 0, read.View())) {
            PrintLastError(device);
            return false;
        }

        if (platform::MemoryCompare(read.Data(), expected.Data(), expected.Size()) != 0) {
            printf("    mip %u of %u differs\n", mip, mips);
            return false;
        }
    }

    return true;
}

bool SamePixels(StreamProbe& probe, TextureHandle texture, uint32 mips) noexcept {
    if (!probe.bench.Render(texture)) {
        return false;
    }

    const TextureDesc& full = probe.data->desc;
    const uint32 top = full.mipLevels - mips;
    // 셰이더는 지금 상주한 가장 큰 mip의 면 수로 열을 나눈다.
    const uint32 stride = SlicesOf(full, top);
    for (uint32 mip = 0; mip < mips; ++mip) {
        for (uint32 slice = 0; slice < SlicesOf(full, top + mip); ++slice) {
            if (!probe.data->Matches(probe.bench.Pixel(mip * stride + slice), top + mip, slice, 0,
                                     0)) {
                return false;
            }
        }
    }

    return true;
}

void CompareOnLane(render::RenderLaneContext& context, ProbeJob& job) noexcept {
    StreamProbe& probe = *job.probe;
    Device& device = context.Device();
    const TextureHandle texture = TextureOf(context, probe);
    // OpenGL ES는 블록 압축 텍스처를 읽지 못한다(ReadTexture Unsupported). 그리기로만 본다.
    const bool canRead =
        device.Info().backend != Backend::OpenGL ||
        GetPixelFormatInfo(probe.data->desc.format).kind != PixelFormatKind::Compressed;
    probe.sameBytes = !canRead || SameBytes(device, probe, texture, job.mips);
    // 사슬은 1×1×1에서 끝나므로, mip이 더 있다면 그 크기는 마지막 mip과 같다.
    const uint32 last = probe.data->desc.mipLevels - 1;
    uint8 extra[MaxLastMipBytes];
    const usize extraBytes = probe.data->Mip(last).Size();
    probe.sameMipCount = extraBytes <= MaxLastMipBytes &&
                         !device.ReadTexture(texture, job.mips, 0, Span<uint8>(extra, extraBytes));
    probe.samePixels = SamePixels(probe, texture, job.mips);
}

void ReleaseOnLane(render::RenderLaneContext&, ProbeJob& job) noexcept {
    job.probe->bench.Release();
}

// 텍스처 하나를 올리고 내린다.
class StreamRun {
public:
    StreamRun(const StreamCase& value, render::RenderLane& lane, streaming::MipTransferQueue& queue,
              Allocator& allocator) noexcept
        : value_(value), lane_(lane), queue_(queue), data_(allocator), source_(data_, allocator),
          results_(allocator) {
        probe_.data = &data_;
        probe_.allocator = &allocator;
    }

    void Run() noexcept {
        auto handle = lane_.ReserveHandle(render::RenderResourceKind::Texture);
        if (!handle || !data_.Fill(FullDescOf(value_))) {
            Check(false, "test data is made");
            return;
        }

        probe_.texture = handle.Value();
        resident_ = value_.tailMips;
        Post(&CreateOnLane);
        Post(&CompareOnLane);
        Drain();
        Check(probe_.isCreated, "tail texture and probe are created");
        if (probe_.isCreated) {
            CheckContents("tail");
            Transfer(value_.mipLevels, "all mips after growing from the tail");
            Transfer(value_.tailMips + 1, "one mip above the tail after shrinking");
            Transfer(value_.mipLevels, "all mips after growing again");
            Transfer(value_.tailMips, "tail after shrinking");
            CancelGrowth();
        }

        Post(&ReleaseOnLane);
        Check(lane_.Retire(probe_.texture).IsOk(), "texture is retired");
        Drain();
    }

private:
    void Check(bool condition, const char* what) noexcept {
        StreamCheck(condition, value_.label, what);
    }

    void Post(render::RenderLaneFunction<ProbeJob> run) noexcept {
        Check(lane_.PostResource(ProbeJob{&probe_, resident_}, run).IsOk(), "lane task is posted");
    }

    void Drain() noexcept {
        Check(lane_.Drain(render::RenderDrainReason::Test).IsOk(), "lane drains");
    }

    void CheckContents(const char* step) noexcept {
        char what[160];
        snprintf(what, sizeof(what), "%s: every mip holds the source bytes", step);
        Check(probe_.sameBytes, what);
        snprintf(what, sizeof(what), "%s: the texture has exactly %u mips", step, resident_);
        Check(probe_.sameMipCount, what);
        snprintf(what, sizeof(what), "%s: the same handle draws the new texture", step);
        Check(probe_.samePixels, what);
    }

    streaming::MipTransferDesc DescOf(uint32 target) noexcept {
        streaming::MipTransferDesc desc;
        desc.texture = probe_.texture;
        desc.fullDesc = data_.desc;
        desc.residentMips = resident_;
        desc.targetMips = target;
        desc.source = target > resident_ ? &source_ : nullptr;
        return desc;
    }

    void Transfer(uint32 target, const char* step) noexcept {
        Post(&SubmitOnLane);
        const uint32 releases = source_.releases + (target > resident_ ? 1u : 0u);
        const bool isBegun = queue_.Begin(DescOf(target)).IsOk() && queue_.Update(results_).IsOk();
        // 전송 작업 바로 뒤에 선다. 사이에 lane을 비우지 않는다.
        resident_ = target;
        Post(&CompareOnLane);
        Drain();
        Check(isBegun && queue_.Update(results_).IsOk() && results_.Size() == 1 &&
                  results_[0].error == ErrorCode::None && results_[0].residentMips == target,
              "transfer succeeds");
        results_.Clear();
        Check(probe_.isSubmitted, "old texture is drawn before the transfer");
        Check(source_.releases == releases, "source is released once per growth");
        CheckContents(step);
    }

    // 읽는 중에 취소하면 옛 텍스처가 그대로다.
    void CancelGrowth() noexcept {
        source_.isHeld = true;
        auto begun = queue_.Begin(DescOf(value_.mipLevels));
        Check(begun.IsOk() && source_.HeldCount() == value_.mipLevels - resident_,
              "growth waits for its reads");
        if (begun) {
            queue_.Cancel(begun.Value());
        }

        Check(queue_.Update(results_).IsOk() && results_.Size() == 1 &&
                  results_[0].error == ErrorCode::Cancelled &&
                  results_[0].residentMips == resident_,
              "cancelled growth reports the old mip count");
        results_.Clear();
        Post(&CompareOnLane);
        Drain();
        CheckContents("after a cancelled growth");
    }

    const StreamCase& value_;
    render::RenderLane& lane_;
    streaming::MipTransferQueue& queue_;
    StreamData data_;
    MemorySource source_;
    Array<streaming::MipTransferResult> results_;
    StreamProbe probe_;
    uint32 resident_ = 0;
};

void RunStreamMode(render::RenderLaneMode mode, Device& device, Allocator& allocator) noexcept {
    streamMode = mode == render::RenderLaneMode::Thread ? "thread" : "inline";
    const uint64 validationBefore = device.ValidationErrorCount();
    const uint64 stagingBefore = device.StagingStatistics().acquired;
    uint32 cases = 0;
    uint64 completed = 0;
    {
        render::RenderLane lane(allocator, device);
        render::RenderLaneConfig config;
        config.mode = mode;
        if (auto started = lane.Start(config); !started) {
            StreamCheck(false, "lane", "lane starts");
            return;
        }

        {
            streaming::MipTransferQueue queue(allocator, lane, device);
            for (const StreamCase& value : Cases) {
                const TextureDesc desc = FullDescOf(value);
                if (!HasPixelFormatCaps(device.GetPixelFormatCaps(value.format),
                                        RequiredPixelFormatCaps(desc))) {
                    printf("  [NOT RUN] %s texture streaming (%s) %s: format is not supported\n",
                           streamBackend, streamMode, value.label);
                    continue;
                }

                StreamRun(value, lane, queue, allocator).Run();
                ++cases;
            }

            const streaming::MipTransferStats stats = queue.Stats();
            completed = stats.completed;
            StreamCheck(stats.active == 0 && stats.stagingBytes == 0 && stats.failed == 0 &&
                            stats.cancelled == cases,
                        "queue", "no transfer or staging is left");
        }

        StreamCheck(lane.Handles().Count() == 0, "lane", "no render handle is left");
        StreamCheck(lane.Failure() == ErrorCode::None && lane.Shutdown().IsOk(), "lane",
                    "lane closes without a failure");
    }

    StreamCheck(device.IsOwnerThread() && device.PendingRetireCount() == 0, "device",
                "no device resource waits to be freed");
    StreamCheck(device.StagingStatistics().acquired == stagingBefore, "device",
                "every staging buffer is returned");
    StreamCheck(device.ValidationErrorCount() == validationBefore, "device", "no validation error");
    printf("  %s texture streaming (%s): %u textures, %llu transfers\n", streamBackend, streamMode,
           cases, static_cast<unsigned long long>(completed));
}

} // namespace

uint32 RunTextureStreamingChecks(const char* name, Device& device, Allocator& allocator) noexcept {
    streamFailures = 0;
    streamBackend = name;
    RunStreamMode(render::RenderLaneMode::Thread, device, allocator);
    RunStreamMode(render::RenderLaneMode::Inline, device, allocator);
    return streamFailures;
}

} // namespace sandbox
