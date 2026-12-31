#include "PixelStorageSelfTest.h"
#include "SandboxShaders.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/FrameArena.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/Memory.h>
#include <RenderBase/FullscreenPass.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphResourcePool.h>
#include <RenderGraph/RenderGraph.h>
#include <stdio.h>

// PS storage image self-test다(Docs/Design/Renderer 52.11절 TLV5b1). 본문은 rocks 안 이름 공간에
// 둔다(유니티 묶음 모호성 — MsaaResolveSelfTest.cpp와 같다).
namespace rocks::pixel_storage_self_test {

namespace {

uint32 storageFailures = 0;
const char* storageBackendName = "";

void StorageCheck(bool condition, const char* what) noexcept {
    if (!condition) {
        ++storageFailures;
        printf("  [FAIL] %s pixel storage: %s\n", storageBackendName, what);
    }
}

// 대상 한 변과 표지 텍스처 깊이(PixelStorage.rsf MarkPS가 slice 둘에 쓴다)다.
constexpr uint32 Extent = 4;
constexpr uint32 MarkSlices = 2;
// slice 1 값의 기준(100 + x)이다.
constexpr uint32 ColumnBase = 100;
// 쓰기 텍스처를 묶은 그리기 수(같은 값 두 번)와 묶지 않은 그리기 수다.
constexpr uint32 BoundDraws = 2;
constexpr uint64 UnboundDraws = 1;

TraceScopeName MarkPassName("SelfTest.PixelStorageMark");

// PixelStorage.rsf MarkPS의 CPU 거울이다.
uint32 ExpectedMark(uint32 x, uint32 y, uint32 slice) noexcept {
    return slice == 0 ? x + Extent * y + 1u : ColumnBase + x;
}

// 그리는 pass의 종류다: 쓰기 마스크 0인 색 대상이 있는 pass와 렌더 타깃 없는 pass.
enum class MarkTarget : uint8 {
    Color,
    None
};

const char* MarkTargetName(MarkTarget target) noexcept {
    return target == MarkTarget::Color ? "with a color target" : "without render targets";
}

graphics::PipelineDesc MarkPipelineDesc(MarkTarget target) noexcept {
    graphics::PipelineDesc desc;
    if (target == MarkTarget::Color) {
        desc.colorFormats[0] = graphics::PixelFormat::R8Unorm;
        desc.blend[0].writeMask = graphics::ColorWriteMask::None;
    } else {
        desc.colorTargetCount = 0;
    }

    desc.bindings.writableTextures[0] = "Marks";
    return desc;
}

void PrintDeviceError(graphics::Device& device) noexcept {
    printf("    device error: %.*s\n", static_cast<int>(device.LastError().ByteCount()),
           device.LastError().Data());
}

Result<graphics::PipelineHandle> CreateMarkPipeline(graphics::Device& device,
                                                    MarkTarget target) noexcept {
    return ::sandbox::shaders::CreateGraphicsPipeline(
        device, ::sandbox::shaders::FullScreenVS,
        target == MarkTarget::Color ? ::sandbox::shaders::PixelStorageMarkPS
                                    : ::sandbox::shaders::PixelStorageMarkOnlyPS,
        MarkPipelineDesc(target));
}

void RunMarks(graphics::Device& device, Allocator& allocator, MarkTarget targetKind) noexcept {
    printf("    %s pixel storage: drawing %s\n", storageBackendName, MarkTargetName(targetKind));
    auto pipeline = CreateMarkPipeline(device, targetKind);
    StorageCheck(pipeline.IsOk(), "the pixel storage pipeline is created");
    if (!pipeline) {
        PrintDeviceError(device);
        return;
    }

    render::RenderHandleTable handles(allocator);
    render::GraphResourcePool pool(allocator, device);
    FrameArena arena(allocator);
    render::RenderHandle exported;
    const uint64 ignoredBefore = device.IgnoredDraws();
    {
        render::RenderGraphDesc graphDesc;
        graphDesc.device = &device;
        graphDesc.handles = &handles;
        graphDesc.pool = &pool;
        graphDesc.arena = &arena;
        graphDesc.frame = 1;
        render::RenderGraph graph(graphDesc);
        graphics::TextureDesc targetDesc;
        targetDesc.width = Extent;
        targetDesc.height = Extent;
        targetDesc.format = graphics::PixelFormat::R8Unorm;
        targetDesc.usage = graphics::TextureUsage::RenderTarget;
        graphics::TextureDesc markDesc;
        markDesc.dimension = graphics::TextureDimension::Texture3D;
        markDesc.width = Extent;
        markDesc.height = Extent;
        markDesc.depth = MarkSlices;
        markDesc.format = graphics::PixelFormat::R32Uint;
        markDesc.usage = graphics::TextureUsage::Storage;
        const bool colored = targetKind == MarkTarget::Color;
        auto target = colored ? graph.CreateTexture(targetDesc, "PixelStorageTarget")
                              : Result<render::GraphTexture>::Success({});
        auto marks = graph.CreateTexture(markDesc, "PixelStorageMarks");
        graphics::TextureViewDesc writeDesc;
        writeDesc.mipCount = 1;
        writeDesc.access = graphics::ViewAccess::ReadWrite;
        auto write = marks ? graph.CreateTextureView(marks.Value(), writeDesc)
                           : Result<render::GraphTextureView>::Failure(marks.Error());
        bool ok = target && marks && write;
        if (ok) {
            render::GraphPassAccesses accesses(graph);
            accesses.TextureView(write.Value(), graphics::ResourceAccess::UavGraphics);
            if (colored) {
                accesses.RenderTarget(target.Value());
            } else {
                accesses.EmptyTarget({Extent, Extent});
            }

            const graphics::PipelineHandle handle = pipeline.Value();
            const render::GraphTextureView view = write.Value();
            ok = graph
                     .AddPass(MarkPassName, render::GraphPassKind::Raster,
                              render::GraphPassFlags::None, accesses,
                              [handle, view](render::GraphPassContext& pass) noexcept {
                                  graphics::CommandContext& commands = pass.Commands();
                                  commands.SetPipeline(handle);
                                  // 쓰기 텍스처 없이 그리면 무시된다(IgnoredDraws).
                                  render::DrawFullscreenTriangle(commands);
                                  commands.SetWritableTexture(0, pass.View(view));
                                  for (uint32 draw = 0; draw < BoundDraws; ++draw) {
                                      render::DrawFullscreenTriangle(commands);
                                  }
                              })
                     .IsOk();
        }

        auto handle = ok ? graph.ExportTexture(marks.Value())
                         : Result<render::RenderHandle>::Failure(ErrorCode::InvalidArgument);
        ok = handle.IsOk();
        exported = handle ? handle.Value() : render::RenderHandle{};
        auto executed = ok ? graph.Execute() : Result<void>::Failure(ErrorCode::InvalidArgument);
        StorageCheck(executed.IsOk(), "the pixel storage graph executes");
        if (!executed) {
            printf("    graph error: %.*s\n", static_cast<int>(graph.LastError().ByteCount()),
                   graph.LastError().Data());
        }
    }

    StorageCheck(device.WaitIdle().IsOk(), "the device finishes the pixel storage graph");
    const uint64 ignored = device.IgnoredDraws() - ignoredBefore;
    StorageCheck(ignored == UnboundDraws,
                 "only the draw without a bound storage texture is ignored");
    const usize texels = static_cast<usize>(Extent) * Extent * MarkSlices;
    Array<uint8> bytes(allocator);
    Array<uint32> values(allocator);
    bool read = false;
    if (!exported.IsNull()) {
        auto texture = handles.Texture(exported);
        read = texture && bytes.TryResize(texels * sizeof(uint32)) && values.TryResize(texels) &&
               device.ReadTexture(texture.Value(), 0, 0, bytes.View()).IsOk();
        auto begun = handles.BeginRetire(exported);
        if (begun) {
            render::ReleaseRetiredResource(device, exported, begun.Value());
        }
    }

    StorageCheck(read, "the storage texture reads back");
    uint32 mismatches = 0;
    if (read) {
        platform::MemoryCopy(values.Data(), bytes.Data(), texels * sizeof(uint32));
        for (uint32 slice = 0; slice < MarkSlices; ++slice) {
            for (uint32 y = 0; y < Extent; ++y) {
                for (uint32 x = 0; x < Extent; ++x) {
                    const uint32 value = values[(slice * Extent + y) * Extent + x];
                    const uint32 expected = ExpectedMark(x, y, slice);
                    if (value != expected) {
                        if (mismatches == 0) {
                            printf("    first mismatch (%u, %u, %u) = %u, expected %u\n", x, y,
                                   slice, value, expected);
                        }

                        ++mismatches;
                    }
                }
            }
        }
    }

    StorageCheck(read && mismatches == 0,
                 "every texel holds the pixel shader value (x + 4y + 1, 100 + x)");
    printf("    %s pixel storage: %u texels, %u mismatches, %llu ignored draws\n",
           storageBackendName, static_cast<unsigned>(texels), mismatches,
           static_cast<unsigned long long>(ignored));
    StorageCheck(device.WaitIdle().IsOk(), "wait idle");
    if (!exported.IsNull()) {
        StorageCheck(handles.Remove(exported).IsOk(), "the exported handle is removed");
    }

    device.Retire(pipeline.Value());
}

// 렌더 타깃 없는 패스를 지원하지 않는 장치는 파이프라인과 패스를 Unsupported로 거부한다.
void CheckEmptyPassRejected(graphics::Device& device) noexcept {
    auto pipeline = CreateMarkPipeline(device, MarkTarget::None);
    StorageCheck(pipeline.Error() == ErrorCode::Unsupported,
                 "a device without empty passes rejects the pipeline");
    if (pipeline) {
        device.Retire(pipeline.Value());
    }

    graphics::PassDesc pass;
    pass.emptyExtent = {Extent, Extent};
    auto begun = device.BeginPass(pass);
    StorageCheck(begun.Error() == ErrorCode::Unsupported,
                 "a device without empty passes rejects the pass");
    if (begun) {
        StorageCheck(device.EndFrame().IsOk(), "the unexpected pass ends");
    }

    printf("    %s pixel storage: passes without render targets are not supported\n",
           storageBackendName);
}

} // namespace

uint32 RunChecks(const char* name, graphics::Device& device, Allocator& allocator) noexcept {
    storageFailures = 0;
    storageBackendName = name;
    const uint64 validationBefore = device.ValidationErrorCount();
    const graphics::DeviceCaps& caps = device.Caps();
    if (!caps.features.pixelStores || caps.limits.pixel.storageImages == 0) {
        // 장치가 PS 저장 쓰기를 받지 않으면 파이프라인이 Unsupported여야 한다(조용한 대체 없음).
        auto pipeline = CreateMarkPipeline(device, MarkTarget::Color);
        // 형식에 pixelStorage 기능이 없으면(Metal) 셰이더가 라이브러리에 없어 파이프라인까지 가지
        // 못한다.
        const bool compiled =
            ::sandbox::shaders::Get(::sandbox::shaders::PixelStorageMarkPS).IsOk();
        StorageCheck(pipeline.Error() == (compiled ? ErrorCode::Unsupported : ErrorCode::NotFound),
                     "a device without pixel shader storage writes rejects the pipeline");
        if (pipeline) {
            device.Retire(pipeline.Value());
        }

        printf("    %s pixel storage: not supported by the device, checks skipped\n", name);
        return storageFailures;
    }

    RunMarks(device, allocator, MarkTarget::Color);
    if (caps.limits.emptyPassExtent >= Extent) {
        RunMarks(device, allocator, MarkTarget::None);
    } else {
        CheckEmptyPassRejected(device);
    }

    StorageCheck(device.ValidationErrorCount() == validationBefore, "no validation errors");
    return storageFailures;
}

} // namespace rocks::pixel_storage_self_test

namespace sandbox {

rocks::uint32 RunPixelStorageChecks(const char* name, rocks::graphics::Device& device,
                                    rocks::Allocator& allocator) noexcept {
    return rocks::pixel_storage_self_test::RunChecks(name, device, allocator);
}

} // namespace sandbox
