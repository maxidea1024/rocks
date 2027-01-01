#include "UploadSelfTest.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Platform/Memory.h>
#include <Platform/Thread.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

// offscreen 대상 크기다.
constexpr uint32 TargetSize = 32;
// ring 시험의 텍스처 한 변과 갱신 한 번의 byte 수다(256×256×4 = 256 KiB).
constexpr uint32 WrapTextureSize = 256;
constexpr uint64 WrapUpdateBytes = uint64{WrapTextureSize} * WrapTextureSize * 4;
// 갱신 몇 번마다 프레임을 하나 그려 앞 묶음을 제출하는지다.
constexpr uint32 WrapUpdatesPerFrame = 4;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s upload: %s\n", backendName, what);
    }
}

// 로컬 Y(오른쪽)·Z(위)를 clip X(오른쪽)·Y(위)로 보내는 변환이다(+X를 바라보는 정면, UE 좌표).
// 단위 메시가 화면을 가득 채운다.
Mat4 FillClip() noexcept {
    Mat4 matrix = Mat4::Zero();
    matrix.m[4] = 2.0f;
    matrix.m[9] = 2.0f;
    matrix.m[14] = 0.5f;
    matrix.m[15] = 1.0f;
    return matrix;
}

struct Color {
    uint8 r = 0;
    uint8 g = 0;
    uint8 b = 0;
};

constexpr Color Red{255, 0, 0};
constexpr Color Green{0, 255, 0};
constexpr Color Blue{0, 0, 255};

bool Near(uint8 actual, uint8 expected) noexcept {
    const int difference = static_cast<int>(actual) - static_cast<int>(expected);
    return difference <= 2 && difference >= -2;
}

bool CenterIs(const Array<uint8>& pixels, Color expected) noexcept {
    const usize offset = (static_cast<usize>(TargetSize / 2) * TargetSize + TargetSize / 2) * 4;
    const bool same = Near(pixels[offset], expected.r) && Near(pixels[offset + 1], expected.g) &&
                      Near(pixels[offset + 2], expected.b);
    if (!same) {
        printf("    center (%u, %u, %u), expected (%u, %u, %u)\n", pixels[offset],
               pixels[offset + 1], pixels[offset + 2], expected.r, expected.g, expected.b);
    }

    return same;
}

// 한 색으로 채운 width×height RGBA 픽셀이다.
bool Fill(Array<uint8>& out, uint32 width, uint32 height, Color color) noexcept {
    if (!out.TryResize(static_cast<usize>(width) * height * 4)) {
        return false;
    }

    for (usize index = 0; index < out.Size(); index += 4) {
        out[index] = color.r;
        out[index + 1] = color.g;
        out[index + 2] = color.b;
        out[index + 3] = 255;
    }

    return true;
}

struct Bench {
    Device* device = nullptr;
    sample::Renderer* renderer = nullptr;
    TextureHandle target;
    Array<uint8> pixels;

    explicit Bench(Allocator& allocator) noexcept : pixels(allocator) {
    }

    Result<TextureHandle> Texture(uint32 width, uint32 height, Color color) noexcept {
        Array<uint8> data(pixels.GetAllocator());
        if (!Fill(data, width, height, color)) {
            return Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
        }

        TextureDesc desc;
        desc.width = width;
        desc.height = height;
        desc.sampler.filter = Filter::Point;
        return device->CreateTexture(desc, data.View());
    }

    // texture를 화면 가득 그리고 대상을 읽는다.
    bool Draw(TextureHandle texture) noexcept {
        auto frame = device->BeginOffscreen(target, {});
        if (!frame) {
            return false;
        }

        sample::RenderView view;
        view.viewProjection = FillClip();
        sample::RenderItem item;
        item.texture = texture;
        renderer->Draw(*frame.Value(), view, Span<const sample::RenderItem>(&item, 1));
        return device->EndFrame().IsOk() &&
               pixels.TryResize(static_cast<usize>(TargetSize) * TargetSize * 4).IsOk() &&
               device->ReadPixels(target, pixels.View()).IsOk();
    }
};

void RunTextureUpdate(Bench& bench) noexcept {
    auto texture = bench.Texture(2, 2, Red);
    Array<uint8> green(bench.pixels.GetAllocator());
    bool ok = texture && Fill(green, 2, 2, Green) &&
              bench.device->UpdateTexture(texture.Value(), 0, green.View()).IsOk();
    Check(ok && bench.Draw(texture.Value()) && CenterIs(bench.pixels, Green),
          "texture content update is visible to the next frame");
    if (texture) {
        Check(bench.device->UpdateTexture(texture.Value(), 1, green.View()).Error() ==
                      ErrorCode::InvalidArgument &&
                  bench.device->UpdateTexture(texture.Value(), 0, Span<const uint8>()).Error() ==
                      ErrorCode::InvalidArgument,
              "texture update rejects a missing mip and a wrong size");
        bench.device->Retire(texture.Value());
    }
}

// 사각형 갱신 시험 텍스처(RGBA8, mip 둘)의 한 변이다.
constexpr uint32 RegionTextureSize = 8;
constexpr uint32 RegionTexelBytes = 4;
// 원본 행 간격에 더하는 padding byte다(행 byte보다 큰 원본 간격).
constexpr uint32 RegionPitchPadding = 8;

// mip 하나를 읽어 사각형 안은 inside, 밖은 outside 색인지 본다.
bool RegionIs(Device& device, TextureHandle texture, uint32 mip, const TextureRegion2D& region,
              Color inside, Color outside, Allocator& allocator) noexcept {
    const uint32 size = MipExtent(RegionTextureSize, mip);
    Array<uint8> read(allocator);
    if (!read.TryResize(static_cast<usize>(size) * size * RegionTexelBytes) ||
        !device.ReadTexture(texture, mip, 0, read.View())) {
        return false;
    }

    for (uint32 y = 0; y < size; ++y) {
        for (uint32 x = 0; x < size; ++x) {
            const bool in = x >= region.x && x < region.x + region.width && y >= region.y &&
                            y < region.y + region.height;
            const Color expected = in ? inside : outside;
            const usize offset = (static_cast<usize>(y) * size + x) * RegionTexelBytes;
            if (read[offset] != expected.r || read[offset + 1] != expected.g ||
                read[offset + 2] != expected.b) {
                printf("    mip %u texel (%u, %u) is (%u, %u, %u)\n", mip, x, y, read[offset],
                       read[offset + 1], read[offset + 2]);
                return false;
            }
        }
    }

    return true;
}

// 이미지 layers장(배열의 층이나 깊이 면)을 한꺼번에 읽어, region.layer의 사각형 안만 inside이고
// 나머지는 모두 outside 색인지 본다(mip 0).
bool LayerRegionIs(Device& device, TextureHandle texture, const TextureRegion2D& region,
                   uint32 layers, Color inside, Color outside, Allocator& allocator) noexcept {
    Array<uint8> read(allocator);
    const usize image = static_cast<usize>(RegionTextureSize) * RegionTextureSize;
    if (!read.TryResize(image * layers * RegionTexelBytes) ||
        !device.ReadTexture(texture, 0, 0, read.View())) {
        return false;
    }

    for (usize texel = 0; texel < image * layers; ++texel) {
        const usize x = texel % RegionTextureSize;
        const usize y = texel / RegionTextureSize % RegionTextureSize;
        const bool in = texel / image == region.layer && x >= region.x &&
                        x < region.x + region.width && y >= region.y &&
                        y < region.y + region.height;
        const Color expected = in ? inside : outside;
        const uint8* value = read.Data() + texel * RegionTexelBytes;
        if (value[0] != expected.r || value[1] != expected.g || value[2] != expected.b) {
            printf("    layer %llu texel (%llu, %llu) is (%u, %u, %u)\n",
                   static_cast<unsigned long long>(texel / image),
                   static_cast<unsigned long long>(x), static_cast<unsigned long long>(y), value[0],
                   value[1], value[2]);
            return false;
        }
    }

    return true;
}

// 사각형 갱신(RenderBase 6.2절 개정 85 — 지형 TNR2): 같은 프레임의 전체 갱신 뒤 사각형 갱신 순서,
// 행 간격이 행 byte보다 큰 원본, mip 1 사각형, 거부 묶음(거부 뒤 내용 그대로).
void RunTextureRegion(Bench& bench) noexcept {
    Allocator& allocator = bench.pixels.GetAllocator();
    Device& device = *bench.device;
    Array<uint8> initial(allocator);
    const usize mip0 = static_cast<usize>(RegionTextureSize) * RegionTextureSize * RegionTexelBytes;
    if (!Fill(initial, RegionTextureSize, RegionTextureSize, Red) ||
        !initial.TryResize(mip0 + mip0 / 4)) {
        Check(false, "region texture data");
        return;
    }

    for (usize index = mip0; index < initial.Size(); index += RegionTexelBytes) {
        initial[index] = Red.r;
        initial[index + 1] = Red.g;
        initial[index + 2] = Red.b;
        initial[index + 3] = 255;
    }

    TextureDesc desc;
    desc.width = RegionTextureSize;
    desc.height = RegionTextureSize;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.mipLevels = 2;
    auto texture = device.CreateTexture(desc, initial.View());
    Check(texture.IsOk(), "region texture creation");
    if (!texture) {
        return;
    }

    Array<uint8> blue(allocator);
    Array<uint8> padded(allocator);
    Array<uint8> small(allocator);
    const TextureRegion2D wide{2, 3, 4, 2};
    const uint64 widePitch = uint64{wide.width} * RegionTexelBytes + RegionPitchPadding;
    const TextureRegion2D corner{1, 1, 2, 2};
    bool ok = Fill(blue, RegionTextureSize, RegionTextureSize, Blue) &&
              Fill(small, corner.width, corner.height, Blue) &&
              padded.TryResize(static_cast<usize>(widePitch * wide.height)).IsOk();
    for (usize row = 0; ok && row < wide.height; ++row) {
        for (usize column = 0; column < wide.width; ++column) {
            uint8* texel = padded.Data() + row * widePitch + column * RegionTexelBytes;
            texel[0] = Green.r;
            texel[1] = Green.g;
            texel[2] = Green.b;
            texel[3] = 255;
        }
    }

    ok = ok && device.UpdateTexture(texture.Value(), 0, blue.View()).IsOk() &&
         device.UpdateTextureRegion(texture.Value(), 0, wide, widePitch, padded.View()).IsOk() &&
         device
             .UpdateTextureRegion(texture.Value(), 1, corner,
                                  uint64{corner.width} * RegionTexelBytes, small.View())
             .IsOk();
    Check(ok && RegionIs(device, texture.Value(), 0, wide, Green, Blue, allocator) &&
              RegionIs(device, texture.Value(), 1, corner, Blue, Red, allocator),
          "texture region update changes only the rectangle (after a whole-mip update)");

    const uint64 tight = uint64{wide.width} * RegionTexelBytes;
    const auto rejects = [&](uint32 mip, const TextureRegion2D& region, uint64 pitch,
                             Span<const uint8> pixels) noexcept {
        auto result = device.UpdateTextureRegion(texture.Value(), mip, region, pitch, pixels);
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    Check(rejects(0, TextureRegion2D{0, 0, 0, 2}, tight, padded.View()) &&
              rejects(0, TextureRegion2D{6, 0, 4, 2}, tight, padded.View()) &&
              rejects(2, wide, tight, padded.View()) &&
              rejects(0, wide, tight - 1, padded.View()) &&
              rejects(0, wide, widePitch, Span<const uint8>(padded.Data(), 8)),
          "texture region update rejects empty, out-of-range, short-pitch and short data");
    Check(RegionIs(device, texture.Value(), 0, wide, Green, Blue, allocator),
          "rejected region updates leave the texture unchanged");

    TextureDesc arrayDesc = desc;
    arrayDesc.dimension = TextureDimension::Texture2DArray;
    arrayDesc.arraySize = 2;
    arrayDesc.mipLevels = 1;
    Array<uint8> layers(allocator);
    auto array = Fill(layers, RegionTextureSize, RegionTextureSize * 2, Red)
                     ? device.CreateTexture(arrayDesc, layers.View())
                     : Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
    if (array) {
        TextureRegion2D second = corner;
        second.layer = 1;
        Check(device.UpdateTextureRegion(array.Value(), 0, second,
                                         uint64{corner.width} * RegionTexelBytes, small.View())
                      .IsOk() &&
                  LayerRegionIs(device, array.Value(), second, 2, Blue, Red, allocator),
              "texture region update changes one layer of an array texture");
        device.Retire(array.Value());
    }

    TextureDesc volumeDesc = desc;
    volumeDesc.dimension = TextureDimension::Texture3D;
    volumeDesc.depth = 2;
    volumeDesc.mipLevels = 1;
    Array<uint8> slices(allocator);
    auto volume = Fill(slices, RegionTextureSize, RegionTextureSize * 2, Red)
                      ? device.CreateTexture(volumeDesc, slices.View())
                      : Result<TextureHandle>::Failure(ErrorCode::OutOfMemory);
    if (volume) {
        TextureRegion2D second = corner;
        second.layer = 1;
        Check(device.UpdateTextureRegion(volume.Value(), 0, second,
                                         uint64{corner.width} * RegionTexelBytes, small.View())
                      .IsOk() &&
                  LayerRegionIs(device, volume.Value(), second, 2, Blue, Red, allocator),
              "texture region update changes one depth slice of a 3D texture");
        device.Retire(volume.Value());
    }

    device.Retire(texture.Value());
}

// 블록 압축 사각형 갱신 시험 텍스처(BC1, 8×8, mip 넷 — 마지막 둘은 2×2·1×1 부분 블록)다.
constexpr uint32 BlockTextureSize = 8;
constexpr uint32 BlockTextureMips = 4;
constexpr uint32 BlockEdge = 4;
constexpr uint32 BlockBytes = 8;
// 초기 블록과 갱신한 블록을 가르는 byte 값이다.
constexpr uint8 BlockInitialByte = 0x11;
constexpr uint8 BlockUpdatedByte = 0x5A;

// mip 하나를 블록 byte로 읽어 updatedBlock(블록 행 우선 번호, 없으면 모두 초기값) 블록만
// BlockUpdatedByte인지 본다.
bool BlocksAre(Device& device, TextureHandle texture, const TextureDesc& desc, uint32 mip,
               uint32 updatedBlock, Allocator& allocator) noexcept {
    Array<uint8> read(allocator);
    if (!read.TryResize(static_cast<usize>(TextureMipBytes(desc, mip))) ||
        !device.ReadTexture(texture, mip, 0, read.View())) {
        return false;
    }

    for (usize index = 0; index < read.Size(); ++index) {
        const uint8 expected =
            index / BlockBytes == updatedBlock ? BlockUpdatedByte : BlockInitialByte;
        if (read[index] != expected) {
            printf("    mip %u byte %llu is 0x%02x\n", mip, static_cast<unsigned long long>(index),
                   read[index]);
            return false;
        }
    }

    return true;
}

// 블록 압축 사각형 갱신(RenderBase 6.2절 — 지형 TNR2): 블록 하나 사각형, mip 끝에 닿는 부분 블록
// 사각형(2×2 mip), 블록 정렬 위반 거부. OpenGL ES는 압축 텍스처를 읽지 못해 갱신 성공만 본다.
void RunTextureRegionCompressed(Bench& bench) noexcept {
    Device& device = *bench.device;
    const PixelFormat format = PixelFormat::BC1Unorm;
    if (!HasPixelFormatCaps(device.GetPixelFormatCaps(format),
                            PixelFormatCaps::Sampled | PixelFormatCaps::Mipmaps)) {
        return;
    }

    Allocator& allocator = bench.pixels.GetAllocator();
    TextureDesc desc;
    desc.width = BlockTextureSize;
    desc.height = BlockTextureSize;
    desc.format = format;
    desc.mipLevels = BlockTextureMips;
    Array<uint8> initial(allocator);
    Array<uint8> block(allocator);
    if (!initial.TryResize(static_cast<usize>(TextureDataBytes(desc))) ||
        !block.TryResize(BlockBytes)) {
        Check(false, "compressed region texture data");
        return;
    }

    platform::MemorySet(initial.Data(), BlockInitialByte, initial.Size());
    platform::MemorySet(block.Data(), BlockUpdatedByte, block.Size());
    auto texture = device.CreateTexture(desc, initial.View());
    Check(texture.IsOk(), "compressed region texture creation");
    if (!texture) {
        return;
    }

    // mip 0의 오른쪽 위 블록(블록 번호 1)과 mip 2(2×2, 블록 하나 — 사각형이 mip 끝에 닿는다)다.
    constexpr uint32 TopRightBlock = 1;
    constexpr uint32 EdgeMip = 2;
    const TextureRegion2D topRight{BlockEdge, 0, BlockEdge, BlockEdge};
    const TextureRegion2D edge{0, 0, MipExtent(BlockTextureSize, EdgeMip),
                               MipExtent(BlockTextureSize, EdgeMip)};
    const bool updated =
        device.UpdateTextureRegion(texture.Value(), 0, topRight, BlockBytes, block.View()).IsOk() &&
        device.UpdateTextureRegion(texture.Value(), EdgeMip, edge, BlockBytes, block.View()).IsOk();
    Check(updated, "compressed region updates (whole block, partial edge block) succeed");
    if (updated && device.Info().backend != Backend::OpenGL) {
        // 갱신한 블록이 없는 mip이다.
        constexpr uint32 none = NumericLimits<uint32>::Max();
        Check(BlocksAre(device, texture.Value(), desc, 0, TopRightBlock, allocator) &&
                  BlocksAre(device, texture.Value(), desc, 1, none, allocator) &&
                  BlocksAre(device, texture.Value(), desc, EdgeMip, 0, allocator),
              "compressed region update changes only the target blocks");
    }

    const auto rejected = [&](const TextureRegion2D& region) noexcept {
        auto result =
            device.UpdateTextureRegion(texture.Value(), 0, region, BlockBytes, block.View());
        return !result && result.Error() == ErrorCode::InvalidArgument;
    };
    Check(rejected(TextureRegion2D{1, 0, BlockEdge, BlockEdge}) &&
              rejected(TextureRegion2D{0, 0, 2, BlockEdge}),
          "compressed region update rejects an unaligned start and a partial inner block");
    device.Retire(texture.Value());
}

// 지금 ring을 한 번 넘게 쓰는 갱신 횟수다. ring은 앞 시험에서 자랐을 수 있다.
uint32 RingFillUpdates(const UploadStats& stats) noexcept {
    return static_cast<uint32>(stats.ringCapacity / WrapUpdateBytes) + WrapUpdatesPerFrame;
}

// 프레임마다 내용을 읽어 GPU를 기다리므로 ring은 자라지 않고 돈다.
void RunRingWrap(Bench& bench, bool ring) noexcept {
    const UploadStats before = bench.device->UploadStatistics();
    const uint32 updates = RingFillUpdates(before);
    auto texture = bench.Texture(WrapTextureSize, WrapTextureSize, Red);
    Array<uint8> pixels(bench.pixels.GetAllocator());
    bool ok = texture.IsOk();
    for (uint32 index = 0; ok && index < updates; ++index) {
        const bool last = index + 1 == updates;
        ok =
            Fill(pixels, WrapTextureSize, WrapTextureSize, last || index % 2 == 1 ? Blue : Green) &&
            bench.device->UpdateTexture(texture.Value(), 0, pixels.View()).IsOk();
        if (ok && index % WrapUpdatesPerFrame == WrapUpdatesPerFrame - 1) {
            ok = bench.Draw(texture.Value());
        }
    }

    Check(ok && bench.Draw(texture.Value()) && CenterIs(bench.pixels, Blue),
          "many updates through the upload ring keep the last content");
    if (ring) {
        const UploadStats after = bench.device->UploadStatistics();
        Check(after.ringWraps > before.ringWraps && after.ringCapacity == before.ringCapacity,
              "upload ring wraps after its fences complete");
        printf("  %s upload ring: %llu wraps, %llu dedicated uploads\n", backendName,
               static_cast<unsigned long long>(after.ringWraps),
               static_cast<unsigned long long>(after.dedicatedUploads));
    }

    if (texture) {
        bench.device->Retire(texture.Value());
    }
}

// 제출 없이 ring보다 많이 올린다. 기다리거나 전용 staging을 쓰지 않고 ring이 자라야 하고, 옛 버퍼에
// 쓴 앞 갱신까지 모두 실행되어야 한다.
void RunRingGrowth(Bench& bench, bool ring) noexcept {
    auto first = bench.Texture(WrapTextureSize, WrapTextureSize, Red);
    auto last = bench.Texture(WrapTextureSize, WrapTextureSize, Red);
    Array<uint8> pixels(bench.pixels.GetAllocator());
    bool ok = first.IsOk() && last.IsOk() && bench.device->WaitIdle().IsOk();
    const UploadStats before = bench.device->UploadStatistics();
    const uint32 updates = RingFillUpdates(before);
    for (uint32 index = 0; ok && index < updates; ++index) {
        ok =
            Fill(pixels, WrapTextureSize, WrapTextureSize, index == 0 ? Green : Blue) &&
            bench.device->UpdateTexture(index == 0 ? first.Value() : last.Value(), 0, pixels.View())
                .IsOk();
    }

    const UploadStats after = bench.device->UploadStatistics();
    Check(ok && bench.Draw(first.Value()) && CenterIs(bench.pixels, Green),
          "an update written before the ring grew keeps its content");
    Check(ok && bench.Draw(last.Value()) && CenterIs(bench.pixels, Blue),
          "updates written after the ring grew keep the last content");
    if (ring && before.ringCapacity < MaxUploadRingBytes) {
        Check(after.ringCapacity == before.ringCapacity * 2 && after.pending &&
                  after.dedicatedUploads == before.dedicatedUploads,
              "a full upload ring grows instead of waiting");
    }

    if (first) {
        bench.device->Retire(first.Value());
    }

    if (last) {
        bench.device->Retire(last.Value());
    }
}

// 이미 제출해 GPU가 읽고 있을 수 있는 묶음을 둔 채, 지금 ring보다 큰 갱신 하나로 ring을 키운다. 옛
// 버퍼는 그 묶음의 fence 뒤에 놓여야 한다. 제출 바로 뒤에 키우므로 GPU가 대개 아직 읽는 중이지만,
// 벌써 끝냈을 수도 있다. 어느 쪽이든 결과는 같아야 하고, 어느 쪽이었는지는 단언하지 않는다.
void RunRingGrowthAfterSubmit(Bench& bench, bool ring) noexcept {
    // 큰 갱신은 ring보다 한 행 크다. ring이 그 두 배로 자랄 수 있을 때만 본다.
    constexpr uint32 LargeWidth = 2048;
    const uint64 capacity = bench.device->UploadStatistics().ringCapacity;
    if (!ring || capacity > MaxUploadRingBytes / 2) {
        return;
    }

    // 텍스처와 픽셀을 모두 제출 전에 준비한다. 큰 텍스처는 초기 픽셀이 없는 렌더 타깃이라 만들 때
    // ring을 쓰지 않는다.
    TextureDesc desc;
    desc.width = LargeWidth;
    desc.height = static_cast<uint32>(capacity / (uint64{LargeWidth} * 4)) + 1;
    desc.usage = TextureUsage::RenderTarget;
    desc.sampler.filter = Filter::Point;
    auto first = bench.Texture(WrapTextureSize, WrapTextureSize, Red);
    auto large = bench.device->CreateTexture(desc, {});
    Array<uint8> green(bench.pixels.GetAllocator());
    Array<uint8> blue(bench.pixels.GetAllocator());
    bool ok = first.IsOk() && large.IsOk() &&
              Fill(green, WrapTextureSize, WrapTextureSize, Green) &&
              Fill(blue, desc.width, desc.height, Blue) && bench.device->WaitIdle().IsOk() &&
              bench.device->UpdateTexture(first.Value(), 0, green.View()).IsOk();
    const UploadStats before = bench.device->UploadStatistics();
    ok = ok && bench.device->SubmitUploads().IsOk() &&
         bench.device
             ->UpdateTextureRegion(large.Value(), 0, TextureRegion2D{0, 0, desc.width, desc.height},
                                   uint64{desc.width} * 4, blue.View())
             .IsOk();
    const UploadStats after = bench.device->UploadStatistics();
    Check(ok && before.ringCapacity == capacity && after.ringCapacity == capacity * 2 &&
              after.dedicatedUploads == before.dedicatedUploads,
          "one upload larger than the ring grows it after a submit");
    Check(ok && bench.Draw(first.Value()) && CenterIs(bench.pixels, Green),
          "an update submitted before the ring grew keeps its content");
    Check(ok && bench.Draw(large.Value()) && CenterIs(bench.pixels, Blue),
          "the upload that grew the ring keeps its content");
    if (first) {
        bench.device->Retire(first.Value());
    }

    if (large) {
        bench.device->Retire(large.Value());
    }
}

// 상한까지 자란 ring에 제출 없이 더 올린다. 더 자라지 않고, 쌓인 업로드를 제출하고 기다려 자리를
// 만든다. 앞에 쓴 것과 뒤에 쓴 것의 순서가 바뀌지 않아야 한다.
void RunRingLimit(Bench& bench, bool ring) noexcept {
    if (!ring) {
        return;
    }

    auto first = bench.Texture(WrapTextureSize, WrapTextureSize, Red);
    auto last = bench.Texture(WrapTextureSize, WrapTextureSize, Red);
    Array<uint8> green(bench.pixels.GetAllocator());
    Array<uint8> blue(bench.pixels.GetAllocator());
    bool ok = first.IsOk() && last.IsOk() && Fill(green, WrapTextureSize, WrapTextureSize, Green) &&
              Fill(blue, WrapTextureSize, WrapTextureSize, Blue);
    // 자라는 동안 옛 버퍼에 쓴 몫까지 더해도 이 횟수 안에 상한에 닿고, 그 뒤로 한 바퀴를 더 돈다.
    const uint32 updates = static_cast<uint32>(MaxUploadRingBytes / WrapUpdateBytes) * 3;
    const UploadStats before = bench.device->UploadStatistics();
    ok = ok && bench.device->UpdateTexture(first.Value(), 0, green.View()).IsOk();
    for (uint32 index = 0; ok && index < updates; ++index) {
        const bool isBlue = index + 1 == updates || index % 2 == 1;
        ok = bench.device->UpdateTexture(last.Value(), 0, (isBlue ? blue : green).View()).IsOk();
    }

    const UploadStats after = bench.device->UploadStatistics();
    Check(ok && after.ringCapacity == MaxUploadRingBytes,
          "the upload ring grows to its limit and stops");
    // 기다려 자리를 만든 것이지 전용 staging으로 빠진 것이 아니다.
    Check(ok && after.dedicatedUploads == before.dedicatedUploads,
          "a full upload ring at its limit waits instead of using dedicated staging");
    Check(ok && bench.Draw(first.Value()) && CenterIs(bench.pixels, Green),
          "the first update survives a full upload ring at its limit");
    Check(ok && bench.Draw(last.Value()) && CenterIs(bench.pixels, Blue),
          "the last update wins with a full upload ring at its limit");
    if (first) {
        bench.device->Retire(first.Value());
    }

    if (last) {
        bench.device->Retire(last.Value());
    }
}

void RunStaging(Bench& bench, bool deferredReclaim) noexcept {
    // 행 간격이 장치 정렬과 같은 64×64는 staging에서 바로 복사한다.
    constexpr uint32 DirectSize = 64;
    const uint64 bytes = uint64{DirectSize} * DirectSize * 4;
    auto texture = bench.Texture(DirectSize, DirectSize, Red);
    auto staging = bench.device->AcquireStaging(bytes);
    bool ok = texture && staging && staging.Value().size >= bytes;
    if (ok) {
        for (uint64 index = 0; index < bytes; index += 4) {
            staging.Value().data[index] = 0;
            staging.Value().data[index + 1] = 255;
            staging.Value().data[index + 2] = 0;
            staging.Value().data[index + 3] = 255;
        }

        ok = bench.device->UploadTextureFromStaging(texture.Value(), 0, staging.Value().handle, 0)
                 .IsOk();
        bench.device->ReleaseStaging(staging.Value().handle);
        // 업로드가 제출·완료되기 전에는 재사용 목록에 가지 않는다(D3D12·D3D11·Vulkan). OpenGL은
        // client 메모리 업로드라 바로 돌아간다.
        const StagingStats waiting = bench.device->StagingStatistics();
        Check(deferredReclaim ? waiting.waiting == 1 : waiting.waiting == 0,
              "released staging waits for its upload fence");
        Check(bench.device->UploadTextureFromStaging(texture.Value(), 0, staging.Value().handle, 0)
                      .Error() == ErrorCode::StaleHandle,
              "released staging handle is stale");
    }

    Check(ok && bench.Draw(texture.Value()) && CenterIs(bench.pixels, Green),
          "texture uploaded straight from staging");
    Check(bench.device->WaitIdle().IsOk() && bench.device->StagingStatistics().waiting == 0 &&
              bench.device->StagingStatistics().free >= 1,
          "staging is reclaimed after the upload fence");
    const uint64 reusedBefore = bench.device->StagingStatistics().reused;
    auto again = bench.device->AcquireStaging(bytes);
    Check(again && bench.device->StagingStatistics().reused == reusedBefore + 1,
          "reclaimed staging is reused");

    // 정렬되지 않은 offset·좁은 행은 ring으로 다시 옮겨 올린다.
    auto small = bench.Texture(2, 2, Green);
    if (again && small) {
        uint8* data = again.Value().data;
        for (uint32 index = 0; index < 4; ++index) {
            platform::MemoryCopy(data + 4 + index * 4, "\xff\x00\x00\xff", 4);
        }

        Check(bench.device->UploadTextureFromStaging(small.Value(), 0, again.Value().handle, 4)
                      .IsOk() &&
                  bench.Draw(small.Value()) && CenterIs(bench.pixels, Red),
              "texture uploaded from an unaligned staging offset");
    }

    if (again) {
        bench.device->ReleaseStaging(again.Value().handle);
    }

    if (small) {
        bench.device->Retire(small.Value());
    }

    if (texture) {
        bench.device->Retire(texture.Value());
    }
}

void RunReadback(Bench& bench) noexcept {
    auto texture = bench.Texture(2, 2, Blue);
    bool ok = texture && bench.Draw(texture.Value());
    Array<uint8> expected(bench.pixels.GetAllocator());
    ok = ok && expected.TryAppend(bench.pixels.View()).IsOk();
    auto request = ok ? bench.device->RequestReadback(bench.target)
                      : Result<ReadbackRequest>::Failure(ErrorCode::InvalidArgument);
    Array<uint8> read(bench.pixels.GetAllocator());
    bool same = false;
    if (request) {
        // 완료를 다른 스레드 안전 대기로 기다린 뒤 비차단으로 읽는다.
        auto waited = bench.device->WaitFence(request.Value().completion);
        auto copied = read.TryResize(static_cast<usize>(request.Value().bytes)) && waited
                          ? bench.device->TryReadback(request.Value().handle, read.View())
                          : Result<bool>::Failure(ErrorCode::InvalidArgument);
        same = copied && copied.Value() && read.Size() == expected.Size() &&
               platform::MemoryCompare(read.Data(), expected.Data(), read.Size()) == 0;
        Check(bench.device->TryReadback(request.Value().handle, Span<uint8>()).Error() ==
                  ErrorCode::InvalidArgument,
              "readback rejects a wrong output size");
        bench.device->ReleaseReadback(request.Value().handle);
        Check(bench.device->TryReadback(request.Value().handle, read.View()).Error() ==
                  ErrorCode::StaleHandle,
              "released readback is stale");
    }

    Check(same, "asynchronous readback matches ReadPixels");
    auto frame = bench.device->BeginOffscreen(bench.target, {});
    if (frame) {
        Check(bench.device->RequestReadback(bench.target).Error() == ErrorCode::Busy,
              "readback is refused while recording");
        auto ended = bench.device->EndFrame();
        (void)ended;
    }

    if (texture) {
        bench.device->Retire(texture.Value());
    }
}

// before 뒤로 읽기 reads번에 새로 만든 버퍼가 created개를 넘지 않았는가다. 버퍼를 다시 쓰는 장치는
// D3D12뿐이다.
bool ReusedReadbacks(const Bench& bench, const UploadStats& before, uint64 reads,
                     uint64 created) noexcept {
    const UploadStats now = bench.device->UploadStatistics();
    const uint64 made = now.readbackBuffersCreated - before.readbackBuffersCreated;
    const uint64 reused = now.readbackBuffersReused - before.readbackBuffersReused;
    if (bench.device->Info().backend != Backend::D3D12) {
        return made == 0 && reused == 0;
    }

    if (made > created || made + reused != reads) {
        printf("    %llu readback buffers created and %llu reused in %llu reads\n",
               static_cast<unsigned long long>(made), static_cast<unsigned long long>(reused),
               static_cast<unsigned long long>(reads));
        return false;
    }

    return true;
}

// 놓은 readback의 버퍼를 장치가 다시 쓸 수 있다. 이어서 읽어도 앞의 내용이 섞이지 않고, 아직 읽지
// 않은 요청의 내용을 뒤의 요청이 덮지 않는지 본다.
void RunReadbackReuse(Bench& bench) noexcept {
    const Color colors[] = {Red, Green, Blue, Red, Blue, Green};
    bool same = true;
    ReadbackRequest held;
    Array<uint8> heldPixels(bench.pixels.GetAllocator());
    Array<uint8> read(bench.pixels.GetAllocator());
    const auto matches = [&](const ReadbackRequest& request, Span<const uint8> expected) noexcept {
        auto waited = bench.device->WaitFence(request.completion);
        if (!waited || !read.TryResize(static_cast<usize>(request.bytes))) {
            return false;
        }

        auto copied = bench.device->TryReadback(request.handle, read.View());
        return copied && copied.Value() && read.Size() == expected.Size() &&
               platform::MemoryCompare(read.Data(), expected.Data(), read.Size()) == 0;
    };
    const UploadStats before = bench.device->UploadStatistics();
    for (const Color& color : colors) {
        auto texture = bench.Texture(2, 2, color);
        const bool drawn = texture && bench.Draw(texture.Value());
        auto request = drawn ? bench.device->RequestReadback(bench.target)
                             : Result<ReadbackRequest>::Failure(ErrorCode::InvalidArgument);
        same = same && request;
        if (texture) {
            bench.device->Retire(texture.Value());
        }

        if (!request) {
            break;
        }

        // 첫 요청은 끝까지 들고 있는다.
        if (held.handle.IsNull()) {
            held = request.Value();
            same = same && heldPixels.TryAppend(bench.pixels.View()).IsOk();
            continue;
        }

        same = same && matches(request.Value(), bench.pixels.View());
        bench.device->ReleaseReadback(request.Value().handle);
    }

    same = same && !held.handle.IsNull() && matches(held, heldPixels.View());
    if (!held.handle.IsNull()) {
        bench.device->ReleaseReadback(held.handle);
    }

    Check(same, "readbacks in a row keep their own pixels");
    // 색마다 두 번 읽는다(Draw의 ReadPixels와 요청). 함께 살아 있는 것은 첫 요청과 하나뿐이다.
    Check(ReusedReadbacks(bench, before, 12, 2), "readbacks in a row reuse their buffers");

    // 끝나기를 기다리지 않고 놓은 요청은 바로 뒤의 읽기를 흐리지 않는다. 마지막으로 그린 것은
    // colors의 끝 색이다.
    bool kept = true;
    for (uint32 round = 0; round < 8; ++round) {
        auto dropped = bench.device->RequestReadback(bench.target);
        if (dropped) {
            bench.device->ReleaseReadback(dropped.Value().handle);
        }

        auto next = bench.device->RequestReadback(bench.target);
        kept = kept && dropped && next && matches(next.Value(), bench.pixels.View());
        if (next) {
            bench.device->ReleaseReadback(next.Value().handle);
        }
    }

    Check(kept, "a readback released before it completes does not disturb the next one");

    // 버퍼 읽기도 같은 버퍼를 다시 쓴다.
    uint8 data[64] = {};
    BufferDesc desc;
    desc.size = sizeof(data);
    desc.usage = BufferUsage::ShaderRead;
    auto buffer = bench.device->CreateBuffer(desc, Span<const uint8>(data, sizeof(data)));
    const UploadStats beforeBuffers = bench.device->UploadStatistics();
    constexpr uint32 BufferReads = 20;
    bool equal = buffer.IsOk();
    for (uint32 round = 0; equal && round < BufferReads; ++round) {
        for (uint8& value : data) {
            value = static_cast<uint8>(round + 1);
        }

        uint8 out[sizeof(data)] = {};
        equal = bench.device->UpdateBuffer(buffer.Value(), 0, Span<const uint8>(data, sizeof(data)))
                    .IsOk() &&
                bench.device->ReadBuffer(buffer.Value(), 0, Span<uint8>(out, sizeof(out))).IsOk() &&
                platform::MemoryCompare(out, data, sizeof(data)) == 0;
    }

    Check(equal, "buffer reads in a row return the latest content");
    Check(!equal || ReusedReadbacks(bench, beforeBuffers, BufferReads, 1),
          "buffer reads in a row reuse their buffer");
    if (buffer) {
        bench.device->Retire(buffer.Value());
    }
}

// 다른 스레드의 자원 생성 결과다.
struct CreatorThread {
    Device* device = nullptr;
    Result<TextureHandle> texture = Result<TextureHandle>::Failure(ErrorCode::Cancelled);

    static void Run(void* raw) noexcept {
        auto* self = static_cast<CreatorThread*>(raw);
        const uint8 green[16] = {0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255};
        TextureDesc desc;
        desc.width = 2;
        desc.height = 2;
        self->texture = self->device->CreateTexture(desc, Span<const uint8>(green, sizeof(green)));
    }
};

void RunOtherThreadCreation(Bench& bench) noexcept {
    const bool concurrent = bench.device->Info().concurrentResourceCreation;
    CreatorThread creator;
    creator.device = bench.device;
    platform::Thread thread;
    const bool joined =
        thread.Start(&CreatorThread::Run, &creator) == platform::ThreadStatus::Success &&
        thread.Join() == platform::ThreadStatus::Success;
    if (concurrent) {
        Check(joined && creator.texture && bench.Draw(creator.texture.Value()) &&
                  CenterIs(bench.pixels, Green),
              "texture created on another thread is drawn by the owner");
    } else {
        Check(joined && creator.texture.Error() == ErrorCode::WrongThread,
              "creation on another thread is refused when not thread-safe");
    }

    if (creator.texture) {
        bench.device->Retire(creator.texture.Value());
    }
}

} // namespace

uint32 RunUploadChecks(const char* name, Device& device, sample::Renderer& renderer,
                       Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    // D3D12·D3D11·Vulkan은 업로드를 다음 제출이 실행하므로 ring·staging을 fence 뒤에 회수한다.
    // OpenGL은 갱신을 즉시 올린다.
    const bool deferredUploads = device.Info().backend != Backend::OpenGL;
    Bench bench(allocator);
    bench.device = &device;
    bench.renderer = &renderer;
    TextureDesc targetDesc;
    targetDesc.width = TargetSize;
    targetDesc.height = TargetSize;
    targetDesc.usage = TextureUsage::RenderTarget;
    auto target = device.CreateTexture(targetDesc, {});
    Check(target.IsOk(), "render target creation");
    if (!target) {
        return failures;
    }

    bench.target = target.Value();
    RunTextureUpdate(bench);
    RunTextureRegion(bench);
    RunTextureRegionCompressed(bench);
    RunRingWrap(bench, deferredUploads);
    RunRingGrowth(bench, deferredUploads);
    RunRingGrowthAfterSubmit(bench, deferredUploads);
    RunRingLimit(bench, deferredUploads);
    RunStaging(bench, deferredUploads);
    RunReadback(bench);
    RunReadbackReuse(bench);
    RunOtherThreadCreation(bench);
    device.Retire(bench.target);
    Check(device.WaitIdle().IsOk(), "upload checks finish idle");
    return failures;
}

} // namespace sandbox
