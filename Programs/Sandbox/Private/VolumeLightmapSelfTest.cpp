#include "VolumeLightmapSelfTest.h"

#include "SandboxShaders.h"
#include "VolumeLightmapTestVolume.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Float3Packed.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>
#include <RenderBase/PipelineCache.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/RenderVolumeLightmapTable.h>
#include <Renderer/Renderer.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/VolumeLightmapGpu.h>
#include <Task/WorkerScheduler.h>
#include <stdio.h>
#include <string.h>

namespace sandbox {

namespace volume_lightmap_self_test_cpp {

using namespace rocks;
using render::RenderVolumeLightmapId;
using render::RenderVolumeLightmapState;
using render::SceneChangeList;
using render::VolumeLightmapAmbientFormat;
using render::VolumeLightmapGpu;
using render::VolumeLightmapLayout;

uint32 failures = 0;
const char* backendName = "";
const char* stageName = "";

void Check(bool condition, const char* what) noexcept {
    if (!condition) {
        ++failures;
        printf("  [FAIL] %s volume lightmap %s: %s\n", backendName, stageName, what);
    }
}

constexpr IntVec3 GridCells(16, 16, 8);
// 벽돌 크기 1은 벽돌 하나가 256 byte라 KiB마다 넷이다.
constexpr uint32 SmallBrickSize = 1;
constexpr uint32 BricksPerKib = 4;
// 조각은 처음 자리 1024개(32 × 32 × 1)를 넘겨 텍스처를 늘린다.
constexpr uint32 PartFirstCell = 300;
constexpr uint32 PartBricks = 1500;
// 색인의 반보다 작아 바뀐 칸만 올리는 조각이다. 큰 조각과 바탕에 걸친다.
constexpr uint32 SmallPartFirstCell = 250;
constexpr uint32 SmallPartBricks = 150;
// 바탕과 칸의 모양도 수도 다른 미리보기의 격자다. 올리면 텍스처가 한 번 더 늘어난다.
constexpr IntVec3 PreviewCells(32, 16, 8);
constexpr uint32 UnlimitedKib = render::DefaultVolumeLightmapMaxUploadKib;
constexpr usize StackTexelBytes = 4;
constexpr usize HalfTexelBytes = 8;

RenderVolumeLightmapId Id(uint32 index, uint32 generation = 1) noexcept {
    return RenderVolumeLightmapId{SlotHandle{index, generation}};
}

usize TexelCount(const IntVec3& size) noexcept {
    return static_cast<usize>(size.x) * static_cast<usize>(size.y) * static_cast<usize>(size.z);
}

usize TexelIndex(const IntVec3& texel, const IntVec3& size) noexcept {
    return (static_cast<usize>(texel.z) * static_cast<usize>(size.y) +
            static_cast<usize>(texel.y)) *
               static_cast<usize>(size.x) +
           static_cast<usize>(texel.x);
}

// 그래프 여러 프레임을 돌리는 자원이다.
struct Frames {
    Frames(Allocator& allocatorValue, graphics::Device& deviceValue) noexcept
        : allocator(allocatorValue), device(deviceValue), handles(allocatorValue),
          pool(allocatorValue, deviceValue), arena(allocatorValue),
          cache(allocatorValue, deviceValue), retired(allocatorValue), removals(allocatorValue) {
    }

    render::RenderGraphDesc NextGraph() noexcept {
        render::RenderGraphDesc desc;
        desc.device = &device;
        desc.handles = &handles;
        desc.pool = &pool;
        desc.arena = &arena;
        desc.frame = ++frame;
        return desc;
    }

    // 실행한 그래프가 놓은 handle을 장치에서 놓는다.
    void RetireAll() noexcept {
        for (const render::RenderHandle handle : retired) {
            if (auto begun = handles.BeginRetire(handle)) {
                render::ReleaseRetiredResource(device, handle, begun.Value());
                Check(removals.TryPushBack(handle).IsOk(), "retired handles are listed");
            } else {
                Check(false, "a handle is retired once");
            }
        }

        retired.Clear();
    }

    void Finish() noexcept {
        RetireAll();
        Check(device.WaitIdle().IsOk(), "the device finishes the cleanup");
        for (const render::RenderHandle handle : removals) {
            Check(handles.Remove(handle).IsOk(), "retired handles are removed");
        }

        Check(handles.Count() == 0, "the handle table is empty at the end");
    }

    Allocator& allocator;
    graphics::Device& device;
    render::RenderHandleTable handles;
    render::GraphResourcePool pool;
    FrameArena arena;
    render::PipelineCache cache;
    Array<render::RenderHandle> retired;
    Array<render::RenderHandle> removals;
    uint64 frame = 0;
};

// 두 텍스처의 readback이다.
struct Readback {
    explicit Readback(Allocator& allocator) noexcept : stack(allocator), ambient(allocator) {
    }

    Array<uint8> stack;
    Array<uint8> ambient;
};

bool ReadTexture(Frames& frames, render::RenderHandle handle, usize bytes,
                 Array<uint8>& out) noexcept {
    auto native = frames.handles.Texture(handle);
    return native && out.TryResize(bytes) &&
           frames.device.ReadTexture(native.Value(), 0, 0, Span<uint8>(out.Data(), out.Size()))
               .IsOk();
}

Vec3 AmbientTexel(const Readback& read, VolumeLightmapAmbientFormat format, usize texel) noexcept {
    if (format == VolumeLightmapAmbientFormat::R11g11b10f) {
        uint32 bits = 0;
        memcpy(&bits, read.ambient.Data() + texel * StackTexelBytes, sizeof(bits));
        return Float3Packed::FromBits(bits).ToVector();
    }

    uint16 halves[4] = {};
    memcpy(halves, read.ambient.Data() + texel * HalfTexelBytes, sizeof(halves));
    return Vec3(platform::PlatformMath::HalfToFloat(halves[0]),
                platform::PlatformMath::HalfToFloat(halves[1]),
                platform::PlatformMath::HalfToFloat(halves[2]));
}

uint32 StackTexel(const Readback& read, const IntVec3& size, const IntVec3& texel) noexcept {
    uint32 bits = 0;
    memcpy(&bits, read.stack.Data() + TexelIndex(texel, size) * StackTexelBytes, sizeof(bits));
    return bits;
}

// 칸마다 GPU 색인이 가리키는 벽돌이, order에서 그 칸을 덮는 마지막 볼륨의 벽돌과 같은지 본다.
void CompareTextures(Frames& frames, const VolumeLightmapGpu& gpu,
                     Span<const VolumeLightmapTestVolume* const> order) noexcept {
    const VolumeLightmapLayout& layout = gpu.Layout();
    const IntVec3 stackSize = layout.StackSize();
    const IntVec3 layerSize = layout.LayerSize();
    const bool isPacked = gpu.AmbientFormat() == VolumeLightmapAmbientFormat::R11g11b10f;
    Readback read(frames.allocator);
    if (layout.IsEmpty() ||
        !ReadTexture(frames, gpu.Stack(), TexelCount(stackSize) * StackTexelBytes, read.stack) ||
        !ReadTexture(frames, gpu.Ambient(),
                     TexelCount(layerSize) * (isPacked ? StackTexelBytes : HalfTexelBytes),
                     read.ambient)) {
        Check(false, "the volume lightmap textures read back");
        return;
    }

    uint32 wrongEntries = 0;
    uint32 wrongAmbient = 0;
    uint32 wrongColors = 0;
    const int32 padded = static_cast<int32>(layout.PaddedBrickSize());
    const int32 firstZ = static_cast<int32>(layout.IndirectionFirstZ());
    const IntVec3 cells = order[0]->Cells();
    for (int32 index = 0; index < cells.x * cells.y * cells.z; ++index) {
        const IntVec3 cell(index % cells.x, index / cells.x % cells.y, index / (cells.x * cells.y));
        const VolumeLightmapTestVolume* owner = nullptr;
        for (const VolumeLightmapTestVolume* volume : order) {
            owner = volume->BrickAt(cell) >= 0 ? volume : owner;
        }

        const int32 row = index / stackSize.x;
        const uint32 entry =
            StackTexel(read, stackSize,
                       IntVec3(index % stackSize.x, row % stackSize.y, firstZ + row / stackSize.y));
        const IntVec3 brick(static_cast<int32>(entry & 0xFFu),
                            static_cast<int32>((entry >> 8u) & 0xFFu),
                            static_cast<int32>((entry >> 16u) & 0xFFu));
        if (owner == nullptr || entry >> 24u != owner->BrickCells() || brick.x >= layout.bricks.x ||
            brick.y >= layout.bricks.y || brick.z >= layout.bricks.z) {
            ++wrongEntries;
            continue;
        }

        const uint32 expected = static_cast<uint32>(owner->BrickAt(cell));
        for (int32 local = 0; local < padded * padded * padded; ++local) {
            const IntVec3 texel = brick * padded + IntVec3(local % padded, local / padded % padded,
                                                           local / (padded * padded));
            const uint32 brickTexel = static_cast<uint32>(local);
            wrongAmbient += AmbientTexel(read, gpu.AmbientFormat(), TexelIndex(texel, layerSize)) ==
                                    owner->AmbientOf(expected, brickTexel)
                                ? 0u
                                : 1u;
            for (uint32 layer = 0; layer < VolumeLightmapTestVolume::ColorLayerCount; ++layer) {
                const IntVec3 stacked(texel.x, texel.y,
                                      texel.z + static_cast<int32>(layer) * layerSize.z);
                wrongColors += StackTexel(read, stackSize, stacked) ==
                                       owner->ColorOf(expected, brickTexel, layer)
                                   ? 0u
                                   : 1u;
            }
        }
    }

    if (wrongEntries + wrongAmbient + wrongColors != 0) {
        printf("    wrong indirection cells %u, ambient texels %u, color texels %u\n", wrongEntries,
               wrongAmbient, wrongColors);
    }

    Check(wrongEntries == 0, "every indirection cell points to a brick of the last volume");
    Check(wrongAmbient == 0, "the ambient texels equal the CPU bricks");
    Check(wrongColors == 0, "the stacked layers equal the CPU bricks");
}

// 테이블과 텍스처만 쓰는 시험 하나다(ambient 형식을 고를 수 있다).
struct FormatRun {
    FormatRun(Allocator& allocator, graphics::Device& device, render::ShaderSet& setValue,
              const render::VolumeLightmapShaders& shadersValue) noexcept
        : frames(allocator, device), set(setValue), shaders(shadersValue), table(allocator),
          gpu(allocator) {
    }

    void Apply(const SceneChangeList& changes) noexcept {
        Check(table.Reserve(changes).IsOk(), "the table reserves the rows");
        table.Apply(changes);
    }

    // isCell이면 스트리밍 셀의 조각으로 더한다.
    void Add(RenderVolumeLightmapId id, VolumeLightmapTestVolume& volume,
             bool isCell = false) noexcept {
        render::RenderVolumeLightmapAdd add{id, volume.Desc()};
        add.desc.isCell = isCell;
        Add(add);
    }

    // 굽는 중의 미리보기 바탕으로 더한다.
    void AddPreview(RenderVolumeLightmapId id, VolumeLightmapTestVolume& volume) noexcept {
        render::RenderVolumeLightmapAdd add{id, volume.Desc()};
        add.desc.isPreview = true;
        Add(add);
    }

    void Add(const render::RenderVolumeLightmapAdd& add) noexcept {
        SceneChangeList changes;
        changes.volumeLightmapAdds = Span<const render::RenderVolumeLightmapAdd>(&add, 1);
        Apply(changes);
    }

    void Use(RenderVolumeLightmapId id, bool isUsed = true) noexcept {
        const render::RenderVolumeLightmapUse use{id, isUsed};
        SceneChangeList changes;
        changes.volumeLightmapUses = Span<const render::RenderVolumeLightmapUse>(&use, 1);
        Apply(changes);
    }

    // 한 프레임이다. isBroken이면 기록한 그래프가 실패한다.
    void Frame(uint32 maxUploadKib = UnlimitedKib, bool isBroken = false) noexcept {
        render::RenderGraph graph(frames.NextGraph());
        Check(gpu.Prepare(frames.device, frames.handles, shaders, table, maxUploadKib).IsOk(),
              "the frame is planned");
        Check(gpu.Record(graph, frames.cache, set, shaders, frames.retired).IsOk(),
              "the frame is recorded");
        if (isBroken) {
            // 없는 텍스처의 export는 그래프 전체를 실패시킨다.
            Check(!graph.ExportTexture(render::GraphTexture{}), "the graph is broken");
        }

        auto executed = graph.Execute();
        if (!executed && !isBroken) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }

        Check(executed.IsOk() != isBroken, "the graph executes unless it is broken");
        gpu.Finish(executed.IsOk(), table, frames.retired);
        frames.RetireAll();
    }

    Frames frames;
    render::ShaderSet& set;
    const render::VolumeLightmapShaders& shaders;
    render::RenderVolumeLightmapTable table;
    VolumeLightmapGpu gpu;
};

void RunFormat(FormatRun& run, VolumeLightmapAmbientFormat expected) noexcept {
    Allocator& allocator = run.frames.allocator;
    VolumeLightmapTestVolume base(allocator);
    VolumeLightmapTestVolume part(allocator);
    VolumeLightmapTestVolume small(allocator);
    VolumeLightmapTestVolume coarse(allocator);
    VolumeLightmapTestVolume preview(allocator);
    if (!base.BuildBase(1, GridCells, SmallBrickSize) ||
        !part.BuildPart(2, GridCells, SmallBrickSize, PartFirstCell, PartBricks) ||
        !small.BuildPart(5, GridCells, SmallBrickSize, SmallPartFirstCell, SmallPartBricks) ||
        !coarse.BuildBase(3, IntVec3(6, 4, 4), 4) ||
        !preview.BuildBase(6, PreviewCells, SmallBrickSize)) {
        Check(false, "the test volumes fit in memory");
        return;
    }

    // 프레임 넷에 나누어 올린다.
    const uint32 quarterKib = base.BrickCount() / BricksPerKib / 4;
    run.Add(Id(0), base);
    for (uint32 frame = 0; frame < 4; ++frame) {
        Check(base.Status().State() == RenderVolumeLightmapState::Uploading,
              "a partly uploaded volume is not ready");
        run.Frame(quarterKib);
    }

    Check(base.Status().State() == RenderVolumeLightmapState::Ready, "the base volume is ready");
    Check(run.gpu.AmbientFormat() == expected, "the ambient format is the requested one");
    if (base.Status().State() != RenderVolumeLightmapState::Ready) {
        return;
    }

    run.Use(Id(0));
    run.Frame();
    const VolumeLightmapTestVolume* const order[] = {&base, &part};
    CompareTextures(run.frames, run.gpu, Span<const VolumeLightmapTestVolume* const>(order, 1));

    // 늘리는 프레임의 그래프가 실패하면 옛 텍스처가 남고 다음 프레임에 다시 늘린다.
    const VolumeLightmapLayout before = run.gpu.Layout();
    run.Add(Id(1), part);
    run.Frame(UnlimitedKib, true);
    Check(run.gpu.Layout() == before &&
              part.Status().State() == RenderVolumeLightmapState::Uploading,
          "a failed graph changes nothing");
    CompareTextures(run.frames, run.gpu, Span<const VolumeLightmapTestVolume* const>(order, 1));
    run.Frame(PartBricks / BricksPerKib / 2);
    Check(run.gpu.Layout().bricks.z > before.bricks.z, "the textures grow");
    Check(part.Status().State() == RenderVolumeLightmapState::Uploading,
          "the part is uploaded over two frames");
    CompareTextures(run.frames, run.gpu, Span<const VolumeLightmapTestVolume* const>(order, 1));
    run.Frame();
    Check(part.Status().State() == RenderVolumeLightmapState::Ready, "the part is ready");
    run.Use(Id(1));
    run.Frame();
    CompareTextures(run.frames, run.gpu, Span<const VolumeLightmapTestVolume* const>(order, 2));

    // 작은 조각을 켜고 끄면 바뀐 칸만 올린다. 실패한 프레임의 칸은 다음 프레임에 다시 올린다.
    // 스트리밍 셀의 조각이라 나중에 켜도 먼저 켠 조각의 아래에 놓인다(둘은 겹친다).
    const VolumeLightmapTestVolume* const cellOrder[] = {&base, &small, &part};
    run.Add(Id(3), small, true);
    run.Frame();
    run.Use(Id(3));
    run.Frame(UnlimitedKib, true);
    CompareTextures(run.frames, run.gpu, Span<const VolumeLightmapTestVolume* const>(order, 2));
    run.Frame();
    CompareTextures(run.frames, run.gpu, cellOrder);
    run.Use(Id(3), false);
    run.Frame();
    CompareTextures(run.frames, run.gpu, Span<const VolumeLightmapTestVolume* const>(order, 2));
    run.Use(Id(3));
    run.Frame();
    CompareTextures(run.frames, run.gpu, cellOrder);
    const render::VolumeLightmapStats stats = run.gpu.Stats(run.table);
    Check(stats.bricks == base.BrickCount() + PartBricks + SmallPartBricks &&
              stats.pendingBricks == 0 && stats.usedParts == 2 && stats.usedCellParts == 1,
          "the statistics count the bricks and the used parts");

    // 미리보기는 게시된 볼륨과 함께 올라가고, 켠 동안 그것만 보인다. 끄는 프레임을 잃으면 다음
    // 프레임에 돌아온다.
    const VolumeLightmapTestVolume* const previewOrder[] = {&preview};
    const VolumeLightmapLayout published = run.gpu.Layout();
    run.AddPreview(Id(4), preview);
    run.Frame();
    Check(preview.Status().State() == RenderVolumeLightmapState::Ready &&
              run.gpu.Layout() != published,
          "the preview volume is ready in grown textures");
    CompareTextures(run.frames, run.gpu, cellOrder);
    run.Use(Id(4));
    run.Frame();
    CompareTextures(run.frames, run.gpu, previewOrder);
    run.Use(Id(4), false);
    run.Frame(UnlimitedKib, true);
    CompareTextures(run.frames, run.gpu, previewOrder);
    run.Frame();
    CompareTextures(run.frames, run.gpu, cellOrder);

    // 모두 빼면 텍스처를 놓고, 벽돌 크기가 다른 바탕을 새로 받는다.
    const RenderVolumeLightmapId removes[] = {Id(0), Id(1), Id(3), Id(4)};
    SceneChangeList removal;
    removal.volumeLightmapRemoves = removes;
    run.Apply(removal);
    run.Frame();
    Check(run.gpu.Stack().IsNull() && run.gpu.Ambient().IsNull() &&
              run.gpu.Stats(run.table).textureBytes == 0,
          "the textures are released with the last volume");
    run.Add(Id(2), coarse);
    run.Frame();
    run.Use(Id(2));
    run.Frame();
    const VolumeLightmapTestVolume* const coarseOrder[] = {&coarse};
    CompareTextures(run.frames, run.gpu, coarseOrder);
}

// RendererGpu의 프레임 순서로 올린다.
void RunRenderer(graphics::Device& device, Allocator& allocator, render::ShaderSet& set) noexcept {
    VolumeLightmapTestVolume base(allocator);
    if (!base.BuildBase(4, GridCells, SmallBrickSize)) {
        Check(false, "the test volume fits in memory");
        return;
    }

    Frames frames(allocator, device);
    WorkerScheduler scheduler(allocator);
    render::RendererDesc desc;
    desc.scheduler = &scheduler;
    desc.frameSlots = render::DefaultFrameSlots;
    desc.gpuSceneCapacity = 16;
    render::Renderer renderer(allocator, desc);
    render::RendererGpu gpu(allocator, renderer);
    const auto open = [&]() noexcept {
        Check(gpu.Open(set, nullptr, shaders::Host().SharedConstantSlots()).IsOk(),
              "the renderer opens with the engine shader set");
    };
    open();
    render::ViewDesc view;
    view.id = render::ViewId{SlotHandle{0, 1}};
    view.renderSize = IntVec2(64, 64);
    view.bufferSize = IntVec2(64, 64);
    view.outputSize = IntVec2(64, 64);
    view.post.antiAliasing = render::AntiAliasingMethod::None;
    const render::RenderSceneId scene{2, 1, 0};
    const auto draw = [&](const SceneChangeList& changes) noexcept {
        render::RendererFramePacket packet;
        packet.scene = scene;
        packet.views = Span<const render::ViewDesc>(&view, 1);
        packet.changes = changes;
        render::RenderGraph graph(frames.NextGraph());
        Array<render::RendererSceneOutput> outputs(allocator);
        const bool isRecorded = renderer.ApplyFrame(packet, frames.frame).IsOk() &&
                                gpu.UploadScene(device, frames.handles, scene).IsOk() &&
                                gpu.AddScenePasses(device, frames.handles, graph, frames.cache,
                                                   scene, outputs, frames.retired)
                                    .IsOk();
        Check(isRecorded, "the scene passes are recorded");
        auto executed = graph.Execute();
        Check(executed.IsOk(), "the graph executes");
        gpu.FinishVolumeLightmaps(executed.IsOk(), frames.retired);
        frames.RetireAll();
    };

    const render::RenderVolumeLightmapAdd add{Id(0), base.Desc()};
    SceneChangeList adds;
    adds.volumeLightmapAdds = Span<const render::RenderVolumeLightmapAdd>(&add, 1);
    draw(adds);
    Check(base.Status().State() == RenderVolumeLightmapState::Ready, "the volume is ready");
    if (base.Status().State() == RenderVolumeLightmapState::Ready) {
        const render::RenderVolumeLightmapUse use{Id(0), true};
        SceneChangeList uses;
        uses.volumeLightmapUses = Span<const render::RenderVolumeLightmapUse>(&use, 1);
        draw(uses);
        const VolumeLightmapTestVolume* const order[] = {&base};
        if (const VolumeLightmapGpu* textures = gpu.VolumeLightmapOf(scene)) {
            CompareTextures(frames, *textures, order);
        } else {
            Check(false, "the scene has volume lightmap textures");
        }

        Check(gpu.VolumeLightmapStatsOf(scene).bricks == base.BrickCount(),
              "the renderer reports the statistics");
        gpu.Close(device, frames.retired);
        frames.RetireAll();
        open();
        draw(SceneChangeList{});
        Check(base.Status().State() == RenderVolumeLightmapState::Rejected &&
                  base.Status().Reason() == ErrorCode::DependencyFailed,
              "a volume whose textures are gone is rejected");
        Check(gpu.VolumeLightmapStatsOf(scene).textureBytes == 0, "no empty texture is made");
    }

    gpu.Close(device, frames.retired);
    frames.Finish();
}

} // namespace volume_lightmap_self_test_cpp

rocks::uint32 RunVolumeLightmapChecks(const char* name, rocks::graphics::Device& device,
                                      rocks::Allocator& allocator) noexcept {
    using namespace volume_lightmap_self_test_cpp;
    failures = 0;
    backendName = name;
    stageName = "setup";
    render::ShaderSet* set = shaders::ActiveSet();
    if (set == nullptr) {
        Check(false, "the active engine shader set is ready");
        return failures;
    }

    const uint64 validationBefore = device.ValidationErrorCount();
    constexpr const char* FormatNames[render::VolumeLightmapAmbientFormatCount] = {"RG11B10Ufloat",
                                                                                   "RGBA16Float"};
    for (uint32 index = 0; index < render::VolumeLightmapAmbientFormatCount; ++index) {
        const auto wanted = static_cast<VolumeLightmapAmbientFormat>(index);
        stageName = FormatNames[index];
        render::VolumeLightmapShaders shaders;
        Check(render::OpenVolumeLightmap(allocator, *set, shaders).IsOk(), "the shaders open");
        // 다른 형식의 셰이더를 빼서 이 형식을 고르게 한다.
        shaders.upload[1 - index] = render::PostShaderPass{};
        VolumeLightmapAmbientFormat selected{};
        const char* reason = "";
        if (!render::SelectVolumeLightmapAmbientFormat(device, shaders, selected, reason)) {
            // 두 형식 가운데 RGBA16Float은 어느 backend에서나 쓸 수 있어야 한다.
            Check(wanted == VolumeLightmapAmbientFormat::R11g11b10f, reason);
            printf("  [NOT RUN] %s volume lightmap %s: %s\n", backendName, stageName, reason);
            continue;
        }

        FormatRun run(allocator, device, *set, shaders);
        RunFormat(run, wanted);
        run.gpu.Release(run.frames.retired);
        run.frames.Finish();
    }

    stageName = "renderer";
    RunRenderer(device, allocator, *set);
    stageName = "validation";
    Check(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return failures;
}

} // namespace sandbox
