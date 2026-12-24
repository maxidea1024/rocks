#include "ToonProfileAtlasSelfTest.h"

#include "SandboxShaders.h"
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/FrameArena.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderToonProfileTable.h>
#include <Renderer/ToonProfileAtlas.h>
#include <Renderer/ToonProfileAtlasGpu.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

uint32 failures = 0;
const char* backendName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s toon profile atlas: %s\n", backendName, what);
    }
}

constexpr uint32 Resolution = 64;
// 테두리를 뺀 타일 폭이다. 이 크기의 texture는 타일 texel 가운데가 원본 texel 가운데와 같다.
constexpr uint32 PatternSize = Resolution - 2;
constexpr uint32 SliceCount = 3;
// 원본과 타일의 허용 차다(8 bit 원본, 필터 자리의 반올림).
constexpr float PatternTolerance = 0.01f;
constexpr uint64 FirstFrame = 1;

// 이웃 texel끼리 이어지지 않는 [0, 255] 값이다.
uint8 PatternByte(uint32 seed, uint32 x, uint32 y, uint32 channel) noexcept {
    const uint32 mixed = (x * 73u + y * 151u + channel * 29u + seed * 97u) * 2654435761u;
    return static_cast<uint8>(mixed >> 24);
}

struct Rig {
    Rig(graphics::Device& device, Allocator& allocator) noexcept
        : device(device), allocator(allocator), handles(allocator), pool(allocator, device),
          arena(allocator), cache(allocator, device) {
    }

    render::RenderGraphDesc Desc() noexcept {
        render::RenderGraphDesc desc;
        desc.device = &device;
        desc.handles = &handles;
        desc.pool = &pool;
        desc.arena = &arena;
        desc.frame = frame++;
        return desc;
    }

    void Retire(render::RenderHandle handle) noexcept {
        if (handle.IsNull()) {
            return;
        }

        auto begun = handles.BeginRetire(handle);
        if (begun) {
            render::ReleaseRetiredResource(device, handle, begun.Value());
            Check(device.WaitIdle().IsOk(), "the device finishes the cleanup");
            Check(handles.Remove(handle).IsOk(), "the exported texture is removed");
        }
    }

    graphics::Device& device;
    Allocator& allocator;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    FrameArena arena;
    render::PipelineCache cache;
    uint64 frame = FirstFrame;
};

bool Execute(render::RenderGraph& graph, bool built, const char* what) noexcept {
    auto executed = built ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
    Check(executed.IsOk(), what);
    if (!executed) {
        printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
               graph.LastError().Data());
    }

    return executed.IsOk();
}

// 마지막 밉이 PatternSize인 패턴 texture를 만들어 내보낸다. 그 앞 밉은 0이라 다른 밉을 읽으면
// 드러난다.
render::RenderHandle MakePattern(Rig& rig, uint32 seed, uint32 mips) noexcept {
    render::RenderHandle exported;
    {
        render::RenderGraph graph(rig.Desc());
        graphics::TextureDesc desc;
        desc.width = PatternSize << (mips - 1);
        desc.height = desc.width;
        desc.mipLevels = mips;
        desc.format = graphics::PixelFormat::RGBA8Unorm;
        desc.usage = graphics::TextureUsage::Sampled;
        auto texture = graph.CreateTexture(desc, "ToonTestPattern");
        bool built = texture.IsOk();
        for (uint32 mip = 0; built && mip < mips; ++mip) {
            const uint32 size = desc.width >> mip;
            Array<uint8> bytes(rig.allocator);
            built = bytes.TryResize(usize{size} * size * 4).IsOk();
            for (usize index = 0; built && index < bytes.Size(); ++index) {
                const uint32 texel = static_cast<uint32>(index / 4);
                bytes[index] = mip + 1 == mips ? PatternByte(seed, texel % size, texel / size,
                                                             static_cast<uint32>(index % 4))
                                               : uint8{0};
            }

            built = built && graph.UploadTexture(texture.Value(), mip, bytes.View()).IsOk();
        }

        auto handle = built ? graph.ExportTexture(texture.Value())
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        exported = handle ? handle.Value() : render::RenderHandle{};
        Execute(graph, handle.IsOk(), "the pattern texture is uploaded");
    }

    Check(rig.device.WaitIdle().IsOk(), "the device finishes the pattern upload");
    return exported;
}

// atlas를 만들어 모든 slice를 이어 읽는다.
bool BuildAtlas(Rig& rig, render::ShaderSet& set, const render::ToonProfileAtlasShaders& opened,
                const render::RenderToonProfileTable& table,
                Span<const render::ToonProfileAtlasSource> sources, Array<uint16>& out) noexcept {
    render::RenderHandle exported;
    bool ok = false;
    {
        render::RenderGraph graph(rig.Desc());
        // 수가 맞지 않는 입력은 pass를 넣지 않고 거부한다.
        auto rejected =
            render::AddToonProfileAtlas(graph, rig.cache, set, &opened, table, {}, Resolution);
        Check(!rejected && rejected.Error() == ErrorCode::InvalidArgument,
              "a source list of another size is rejected with InvalidArgument");
        auto atlas =
            render::AddToonProfileAtlas(graph, rig.cache, set, &opened, table, sources, Resolution);
        Check(atlas.IsOk(), "the atlas passes are added");
        auto handle = atlas ? graph.ExportTexture(atlas.Value())
                            : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        exported = handle ? handle.Value() : render::RenderHandle{};
        ok = Execute(graph, handle.IsOk(), "the atlas graph executes");
    }

    Check(rig.device.WaitIdle().IsOk(), "the device finishes the atlas graph");
    auto texture = ok ? rig.handles.Texture(exported)
                      : Result<graphics::TextureHandle>::Failure(ErrorCode::InvalidArgument);
    ok = texture && out.TryResize(render::ToonProfileSliceValues(Resolution) * SliceCount) &&
         rig.device
             .ReadTexture(
                 texture.Value(), 0, 0,
                 Span<uint8>(reinterpret_cast<uint8*>(out.Data()), out.Size() * sizeof(uint16)))
             .IsOk();

    Check(ok, "the atlas slices read back");
    rig.Retire(exported);
    return ok;
}

Span<const uint16> SliceOf(const Array<uint16>& atlas, uint32 slice) noexcept {
    const usize values = render::ToonProfileSliceValues(Resolution);
    return Span<const uint16>(atlas.Data() + values * slice, values);
}

bool RowsMatch(Span<const uint16> slice, const render::RenderToonProfileRow& profile,
               const render::ToonPatternAvailability& patterns, Allocator& allocator) noexcept {
    Array<uint16> expected(allocator);
    if (!expected.TryResize(render::ToonProfileRowValues(Resolution)) ||
        !render::BuildToonProfileRows(profile, patterns, Resolution,
                                      Span<uint16>(expected.Data(), expected.Size()))) {
        return false;
    }

    for (usize index = 0; index < expected.Size(); ++index) {
        if (slice[index] != expected[index]) {
            printf("    row %u column %u channel %u: GPU 0x%04x CPU 0x%04x\n",
                   static_cast<uint32>(index / (Resolution * 4)),
                   static_cast<uint32>(index / 4 % Resolution), static_cast<uint32>(index % 4),
                   slice[index], expected[index]);
            return false;
        }
    }

    return true;
}

float TileValue(Span<const uint16> slice, uint32 tile, uint32 x, uint32 y,
                uint32 channel) noexcept {
    const usize row = usize{render::ToonProfileRowCount} + usize{tile} * Resolution + y;
    return platform::PlatformMath::HalfToFloat(slice[(row * Resolution + x) * 4 + channel]);
}

// 타일 texel (x, y)의 채널이 seed 패턴인가다. seed가 음수면 0이어야 한다.
bool TileMatches(Span<const uint16> slice, uint32 tile, uint32 channel, int32 seed) noexcept {
    for (uint32 y = 0; y < Resolution; ++y) {
        for (uint32 x = 0; x < Resolution; ++x) {
            // 테두리 texel(0과 마지막)은 반대쪽 끝 texel이다.
            const uint32 sourceX = (x + PatternSize - 1) % PatternSize;
            const uint32 sourceY = (y + PatternSize - 1) % PatternSize;
            const float expected =
                seed < 0
                    ? 0.0f
                    : PatternByte(static_cast<uint32>(seed), sourceX, sourceY, channel) / 255.0f;
            const float actual = TileValue(slice, tile, x, y, channel);
            // NaN도 어긋난 것이다.
            if (!(math::Abs(actual - expected) <= PatternTolerance)) {
                printf("    tile %u (%u, %u) channel %u: GPU %.6g expected %.6g\n", tile, x, y,
                       channel, static_cast<double>(actual), static_cast<double>(expected));
                return false;
            }
        }
    }

    return true;
}

bool FillTable(render::RenderToonProfileTable& table, Allocator& allocator) noexcept {
    Array<render::RenderToonRampSample> ramp(allocator);
    if (!ramp.TryResize(render::RenderToonRampSamples)) {
        return false;
    }

    for (uint32 profile = 1; profile < SliceCount; ++profile) {
        for (uint32 index = 0; index < render::RenderToonRampSamples; ++index) {
            const float value =
                static_cast<float>(index * profile) / (2.0f * render::RenderToonRampSamples);
            ramp[index] = render::RenderToonRampSample{{value, value * 0.5f, 1.0f - value},
                                                       value * 0.25f,
                                                       {1.0f - value, value, value * value},
                                                       0.5f + value * 0.25f};
        }

        render::RenderToonProfileDesc desc;
        desc.ramp = ramp.View();
        desc.settings.diffuseOffsetStrength = 0.25f * static_cast<float>(profile);
        desc.settings.specularOffsetStrength = 0.5f;
        desc.settings.hatchingSize = 4.0f;
        desc.settings.diffuseRampIncludesShadow = profile == 1;
        // 첫 profile은 밉 하나의 offset 패턴과 밉 둘의 빗금, 둘째는 빗금만 읽는다.
        desc.diffuseOffset = {render::RenderTextureRef{}, PatternSize, PatternSize, 1};
        desc.specularOffset = desc.diffuseOffset;
        desc.hatching = {render::RenderTextureRef{}, PatternSize * 2, PatternSize * 2, 2};
        if (!table.Add(render::RenderToonProfileId{SlotHandle{profile, 1}}, desc)) {
            return false;
        }
    }

    return table.RowCount() == SliceCount;
}

} // namespace

uint32 RunToonProfileAtlasChecks(const char* name, graphics::Device& device,
                                 Allocator& allocator) noexcept {
    failures = 0;
    backendName = name;
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    render::ToonProfileAtlasShaders opened;
    Check(render::OpenToonProfileAtlas(allocator, *set, opened).IsOk(), "the atlas shader opens");
    render::RenderToonProfileTable table(allocator);
    const bool filled = FillTable(table, allocator);
    Check(filled, "the profile table is filled");
    if (opened.fillMap == nullptr || !filled) {
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    constexpr int32 DiffuseSeed = 1;
    constexpr int32 SpecularSeed = 2;
    constexpr int32 HatchingSeed = 3;
    {
        Rig rig(device, allocator);
        const render::RenderHandle diffuse = MakePattern(rig, DiffuseSeed, 1);
        const render::RenderHandle specular = MakePattern(rig, SpecularSeed, 1);
        const render::RenderHandle hatching = MakePattern(rig, HatchingSeed, 2);
        render::ToonProfileAtlasSource sources[SliceCount];
        sources[1].diffuseOffset = render::RenderTextureRef{diffuse.slot};
        sources[1].specularOffset = render::RenderTextureRef{specular.slot};
        sources[1].hatching = render::RenderTextureRef{hatching.slot};
        sources[2].hatching = render::RenderTextureRef{hatching.slot};
        const render::ToonPatternAvailability patterns[SliceCount] = {
            {}, {true, true, true}, {false, false, true}};
        Array<uint16> atlas(allocator);
        const bool ready = !diffuse.IsNull() && !specular.IsNull() && !hatching.IsNull();
        if (ready &&
            BuildAtlas(rig, *set, opened, table,
                       Span<const render::ToonProfileAtlasSource>(sources, SliceCount), atlas)) {
            for (uint32 slice = 0; slice < SliceCount; ++slice) {
                const Span<const uint16> values = SliceOf(atlas, slice);
                Check(RowsMatch(values, table.Row(slice), patterns[slice], allocator),
                      "the ramp and number rows equal the CPU rows");
                const bool offsets = slice == 1;
                Check(TileMatches(values, 0, 0, offsets ? DiffuseSeed : -1),
                      "the diffuse offset tile repeats its texture");
                Check(TileMatches(values, 0, 1, offsets ? SpecularSeed : -1),
                      "the specular offset tile repeats its texture");
                for (uint32 channel = 0; channel < 4; ++channel) {
                    // 텍스처가 없는 자리의 검정 1 × 1도 알파가 0이다.
                    Check(TileMatches(values, 1, channel, slice == 0 ? -1 : HatchingSeed),
                          "the hatching tile repeats the mip that fits the tile");
                }
            }
        }

        // 패턴이 하나도 없으면 셰이더 없이 올린 atlas다.
        const render::ToonProfileAtlasSource none[SliceCount];
        if (BuildAtlas(rig, *set, opened, table,
                       Span<const render::ToonProfileAtlasSource>(none, SliceCount), atlas)) {
            for (uint32 slice = 0; slice < SliceCount; ++slice) {
                const Span<const uint16> values = SliceOf(atlas, slice);
                Check(RowsMatch(values, table.Row(slice), {}, allocator),
                      "the uploaded rows equal the CPU rows");
                Check(TileMatches(values, 0, 0, -1) && TileMatches(values, 1, 3, -1),
                      "the uploaded atlas has empty pattern tiles");
            }
        }

        rig.Retire(diffuse);
        rig.Retire(specular);
        rig.Retire(hatching);
        Check(rig.handles.Count() == 0, "the handle table is empty after the atlas graphs");
    }

    Check(device.WaitIdle().IsOk(), "the device idles after the atlas test");
    Check(device.ValidationErrorCount() == validationBefore,
          "the atlas test leaves no validation errors");
    printf("  [%s] %s toon profile atlas\n", failures == 0 ? "PASS" : "FAIL", name);
    return failures;
}

} // namespace sandbox
