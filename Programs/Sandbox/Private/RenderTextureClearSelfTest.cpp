#include "RenderTextureClearSelfTest.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;
using namespace rocks::graphics;

constexpr uint32 MaxTexelBytes = 16;
// 배열의 층, volume의 깊이다.
constexpr uint32 ArrayLayers = 3;
constexpr uint32 VolumeDepth = 4;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s render texture clear: %s\n", backendName, what);
    }
}

// 형식 하나의 clear 색과 그 texel이다. 정규화 형식의 0.5는 두 정수의 가운데라 장치마다 한 칸
// 다르게 반올림할 수 있다.
struct FormatRow {
    PixelFormat format;
    ClearColor color;
    uint8 texel[MaxTexelBytes];
    bool normalized;
};

constexpr ClearColor Half{0.5f, 0.25f, 1.0f, 0.0f};

constexpr float NotANumber = platform::PlatformMath::QuietNaN<float>();

constexpr FormatRow Formats[] = {
    {PixelFormat::R8Unorm, Half, {128}, true},
    {PixelFormat::RG8Unorm, Half, {128, 64}, true},
    {PixelFormat::RGBA8Unorm, Half, {128, 64, 255, 0}, true},
    // 선형 0.5와 0.25를 sRGB로 인코딩한 값이다. 알파는 선형이다.
    {PixelFormat::RGBA8UnormSrgb, Half, {188, 137, 255, 0}, true},
    {PixelFormat::R16Float, Half, {0x00, 0x38}, false},
    {PixelFormat::RG16Float, Half, {0x00, 0x38, 0x00, 0x34}, false},
    {PixelFormat::RGBA16Float, Half, {0x00, 0x38, 0x00, 0x34, 0x00, 0x3C, 0x00, 0x00}, false},
    {PixelFormat::R32Float, Half, {0x00, 0x00, 0x00, 0x3F}, false},
    {PixelFormat::RG32Float, Half, {0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x80, 0x3E}, false},
    {PixelFormat::RGBA32Float,
     Half,
     {0x00, 0x00, 0x00, 0x3F, 0x00, 0x00, 0x80, 0x3E, 0x00, 0x00, 0x80, 0x3F, 0x00, 0x00, 0x00,
      0x00},
     false},
    // 10 bit 셋은 0이나 1로 고른다(반올림이 없다): R 1023, G 0, B 1023, A 3.
    {PixelFormat::RGB10A2Unorm, {1.0f, 0.0f, 1.0f, 1.0f}, {0xFF, 0x03, 0xF0, 0xFF}, false},
    {PixelFormat::R32Sint, {-3.0f, 0.0f, 0.0f, 0.0f}, {0xFD, 0xFF, 0xFF, 0xFF}, false},
    {PixelFormat::R32Uint, {70000.0f, 0.0f, 0.0f, 0.0f}, {0x70, 0x11, 0x01, 0x00}, false},
    // 정수로 바꿀 수 없는 값은 자른다(ResolveClearColor): 위 끝, 음수, NaN, 소수.
    {PixelFormat::RGBA32Uint,
     {5.0e9f, -3.0f, NotANumber, 7.9f},
     {0x00, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00,
      0x00},
     false},
    {PixelFormat::R32Sint, {3.0e9f, 0.0f, 0.0f, 0.0f}, {0x80, 0xFF, 0xFF, 0x7F}, false},
    {PixelFormat::R32Sint, {-3.0e9f, 0.0f, 0.0f, 0.0f}, {0x00, 0x00, 0x00, 0x80}, false},
    {PixelFormat::RGBA16Sint,
     {40000.0f, -40000.0f, NotANumber, -7.9f},
     {0xFF, 0x7F, 0x00, 0x80, 0x00, 0x00, 0xF9, 0xFF},
     false},
    {PixelFormat::RGBA8Uint, {300.7f, -3.0f, NotANumber, 7.9f}, {255, 0, 0, 7}, false},
};

struct ShapeRow {
    const char* name;
    TextureDimension dimension;
    uint32 width;
    uint32 height;
    uint32 depth;
    uint32 arraySize;
    PixelFormatCaps caps;
};

constexpr ShapeRow Shapes[] = {
    {"2D", TextureDimension::Texture2D, 16, 4, 1, 1, PixelFormatCaps::None},
    {"2D array", TextureDimension::Texture2DArray, 8, 8, 1, ArrayLayers, PixelFormatCaps::None},
    {"cube", TextureDimension::TextureCube, 8, 8, 1, 1, PixelFormatCaps::TextureCube},
    {"volume", TextureDimension::Texture3D, 8, 4, VolumeDepth, 1, PixelFormatCaps::Texture3D},
};

// 모든 mip과 층의 모든 texel이 expected인지다.
bool IsFilled(Device& device, TextureHandle texture, const TextureDesc& desc, const uint8* expected,
              uint8 tolerance, Allocator& allocator) noexcept {
    const uint32 texelBytes = GetPixelFormatInfo(desc.format).blockBytes;
    Array<uint8> read(allocator);
    for (uint32 level = 0; level < desc.mipLevels; ++level) {
        if (!read.TryResize(static_cast<usize>(TextureMipBytes(desc, level)))) {
            return false;
        }

        // 읽지 못한 mip이 앞 mip의 값으로 통과하지 않게 한다.
        platform::MemorySet(read.Data(), 0xCD, read.Size());
        if (auto done = device.ReadTexture(texture, level, 0, read.View()); !done) {
            printf("    mip %u read failed (%s)\n", level, ErrorCodeName(done.Error()));
            return false;
        }

        for (usize index = 0; index < read.Size(); ++index) {
            const int difference =
                static_cast<int>(read[index]) - static_cast<int>(expected[index % texelBytes]);
            if (difference > tolerance || difference < -static_cast<int>(tolerance)) {
                printf("    mip %u byte %llu is 0x%02x, expected 0x%02x\n", level,
                       static_cast<unsigned long long>(index), read[index],
                       expected[index % texelBytes]);
                return false;
            }
        }
    }

    return true;
}

void RunFormat(Device& device, const FormatRow& row, Allocator& allocator) noexcept {
    const PixelFormatCaps caps = device.GetPixelFormatCaps(row.format);
    if (!HasPixelFormatCaps(caps, PixelFormatCaps::RenderTarget)) {
        return;
    }

    for (const ShapeRow& shape : Shapes) {
        if (!HasPixelFormatCaps(caps, shape.caps)) {
            continue;
        }

        TextureDesc desc;
        desc.dimension = shape.dimension;
        desc.width = shape.width;
        desc.height = shape.height;
        desc.depth = shape.depth;
        desc.arraySize = shape.arraySize;
        desc.format = row.format;
        desc.usage = TextureUsage::RenderTarget;
        desc.mipLevels =
            HasPixelFormatCaps(caps, PixelFormatCaps::Mipmaps) ? TextureFullMipCount(desc) : 1;
        char what[128] = {};
        (void)snprintf(what, sizeof(what), "%s %s, %u mips", GetPixelFormatInfo(row.format).name,
                       shape.name, desc.mipLevels);
        auto texture = device.CreateTexture(desc, {});
        if (!texture) {
            printf("    %s creation failed (%s)\n", what, ErrorCodeName(texture.Error()));
            Check(false, what);
            continue;
        }

        // 색을 0으로 한 번 더 지워, 앞의 값이 처음부터 있던 것이 아님을 본다.
        constexpr uint8 zero[MaxTexelBytes] = {};
        const uint8 tolerance = row.normalized ? 1 : 0;
        const bool filled =
            device.ClearRenderTexture(texture.Value(), row.color).IsOk() &&
            IsFilled(device, texture.Value(), desc, row.texel, tolerance, allocator);
        const bool cleared =
            device.ClearRenderTexture(texture.Value(), ClearColor{0.0f, 0.0f, 0.0f, 0.0f}).IsOk() &&
            IsFilled(device, texture.Value(), desc, zero, 0, allocator);
        Check(filled && cleared, what);
        device.Retire(texture.Value());
    }
}

// 패스의 load clear도 ClearRenderTexture와 같은 값을 쓴다(정수 형식의 자르기 포함).
void RunPassClears(Device& device, Allocator& allocator) noexcept {
    for (const FormatRow& row : Formats) {
        const PixelFormatCaps caps = device.GetPixelFormatCaps(row.format);
        if (!HasPixelFormatCaps(caps, PixelFormatCaps::RenderTarget)) {
            continue;
        }

        TextureDesc desc;
        desc.width = 4;
        desc.height = 4;
        desc.format = row.format;
        desc.usage = TextureUsage::RenderTarget;
        char what[128] = {};
        (void)snprintf(what, sizeof(what), "%s, cleared by a pass",
                       GetPixelFormatInfo(row.format).name);
        auto texture = device.CreateTexture(desc, {});
        if (!texture) {
            Check(false, what);
            continue;
        }

        PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = texture.Value();
        pass.colors[0].clear = row.color;
        const uint8 tolerance = row.normalized ? 1 : 0;
        Check(device.BeginPass(pass).IsOk() && device.EndFrame().IsOk() &&
                  IsFilled(device, texture.Value(), desc, row.texel, tolerance, allocator),
              what);
        device.Retire(texture.Value());
    }
}

// 패스가 mip 하나의 층 하나만 쓴 뒤라 subresource마다 상태가 달라도 모두 지운다. compute가 쓸 수
// 있는 텍스처도 같다.
void RunMixedStates(Device& device, Allocator& allocator) noexcept {
    const PixelFormatCaps caps = device.GetPixelFormatCaps(PixelFormat::RGBA8Unorm);
    for (const bool isStorage : {false, true}) {
        if (isStorage && !HasPixelFormatCaps(caps, PixelFormatCaps::StorageWrite)) {
            continue;
        }

        TextureDesc desc;
        desc.dimension = TextureDimension::Texture2DArray;
        desc.width = 8;
        desc.height = 8;
        desc.arraySize = ArrayLayers;
        desc.mipLevels = 2;
        desc.format = PixelFormat::RGBA8Unorm;
        desc.usage = isStorage ? TextureUsage::RenderTarget | TextureUsage::Storage
                               : TextureUsage::RenderTarget;
        auto texture = device.CreateTexture(desc, {});
        const char* what = isStorage ? "a storage target after a pass wrote one subresource"
                                     : "a target after a pass wrote one subresource";
        if (!texture) {
            Check(false, what);
            continue;
        }

        PassDesc pass;
        pass.colorCount = 1;
        pass.colors[0].texture = texture.Value();
        pass.colors[0].clear = ClearColor{0.0f, 1.0f, 0.0f, 1.0f};
        pass.colors[0].mipLevel = 1;
        pass.colors[0].slice = 1;
        constexpr uint8 redTexel[4] = {255, 0, 0, 255};
        Check(device.BeginPass(pass).IsOk() && device.EndFrame().IsOk() &&
                  device.ClearRenderTexture(texture.Value(), ClearColor{1.0f, 0.0f, 0.0f, 1.0f})
                      .IsOk() &&
                  IsFilled(device, texture.Value(), desc, redTexel, 0, allocator),
              what);
        device.Retire(texture.Value());
    }
}

// 거부한 뒤에도 내용은 그대로다. 지운 텍스처는 패스의 대상이 될 수 있다(접근 상태가 맞다).
void RunRules(Device& device, Allocator& allocator) noexcept {
    TextureDesc desc;
    desc.width = 4;
    desc.height = 4;
    desc.format = PixelFormat::RGBA8Unorm;
    desc.usage = TextureUsage::RenderTarget;
    auto target = device.CreateTexture(desc, {});
    TextureDesc sampledDesc = desc;
    sampledDesc.usage = TextureUsage::Sampled;
    Array<uint8> pixels(allocator);
    const bool sized = pixels.TryResize(static_cast<usize>(TextureMipBytes(desc, 0))).IsOk();
    if (sized) {
        platform::MemorySet(pixels.Data(), 0x20, pixels.Size());
    }

    auto sampled = device.CreateTexture(sampledDesc, pixels.View());
    Check(target.IsOk() && sampled.IsOk(), "rule textures are created");
    if (!target || !sampled) {
        return;
    }

    const ClearColor white{1.0f, 1.0f, 1.0f, 1.0f};
    const ClearColor black{0.0f, 0.0f, 0.0f, 0.0f};
    constexpr uint8 whiteTexel[4] = {255, 255, 255, 255};
    constexpr uint8 blackTexel[4] = {};
    constexpr uint8 sampledTexel[4] = {0x20, 0x20, 0x20, 0x20};
    Check(device.ClearRenderTexture(sampled.Value(), white).Error() == ErrorCode::InvalidArgument,
          "a texture without the RenderTarget usage is rejected");
    Check(IsFilled(device, sampled.Value(), sampledDesc, sampledTexel, 0, allocator),
          "the rejected texture keeps its content");

    TextureViewDesc viewDesc;
    viewDesc.format = desc.format;
    auto view = device.CreateTextureView(target.Value(), viewDesc);
    if (view) {
        Check(device.ClearRenderTexture(view.Value(), white).Error() == ErrorCode::InvalidArgument,
              "a texture view is rejected");
        device.Retire(view.Value());
    }

    Check(device.ClearRenderTexture(target.Value(), white).IsOk(), "clear before a pass");
    PassDesc pass;
    pass.colorCount = 1;
    pass.colors[0].texture = target.Value();
    pass.colors[0].load = LoadAction::Load;
    auto context = device.BeginPass(pass);
    Check(context.IsOk(), "a pass loads the cleared texture");
    if (context) {
        Check(device.ClearRenderTexture(target.Value(), black).Error() == ErrorCode::Busy,
              "a clear while recording is refused");
        Check(device.EndFrame().IsOk(), "the pass ends");
    }

    Check(IsFilled(device, target.Value(), desc, whiteTexel, 0, allocator),
          "the pass keeps the cleared content");
    Check(device.ClearRenderTexture(target.Value(), black).IsOk() &&
              IsFilled(device, target.Value(), desc, blackTexel, 0, allocator),
          "clear after a pass");

    device.Retire(sampled.Value());
    device.Retire(target.Value());
    Check(device.ClearRenderTexture(target.Value(), white).Error() == ErrorCode::StaleHandle,
          "a retired texture is stale");
}

} // namespace

uint32 RunRenderTextureClearChecks(const char* name, Device& device,
                                   Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    const uint64 errors = device.ValidationErrorCount();
    for (const FormatRow& row : Formats) {
        RunFormat(device, row, allocator);
    }

    RunPassClears(device, allocator);
    RunMixedStates(device, allocator);
    RunRules(device, allocator);
    Check(device.WaitIdle().IsOk(), "render texture clear checks finish idle");
    Check(device.ValidationErrorCount() == errors, "no validation errors");
    return failures;
}

} // namespace sandbox
