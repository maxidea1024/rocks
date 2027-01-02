#include <Renderer/PolyteGpu.h>

#include "EngineComputeDispatch.h"
#include "OwnedBuffer.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Graphics/Device.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/PolytePageStreaming.h>
#include <Renderer/PolytePatchTable.h>
#include <Renderer/RendererLog.h>
#include <Renderer/RendererPolyte.h>
#include <Shared/PolyteLayout.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace {

constexpr const char* PolytePagesLabel = "PolytePages";
constexpr const char* PolytePatchTableLabel = "PolytePatchTable";
// page 버퍼의 처음 칸 수다(8 MiB).
constexpr uint32 PolyteMinPageSlots = 64;
constexpr uint64 PolyteGpuUnitBytes = uint64{polyte_layout::PolyteRootPageWords} * sizeof(uint32);
constexpr uint64 PolyteGpuSlotBytes =
    uint64{polyte_layout::PolyteStreamingPageWords} * sizeof(uint32);

TraceScopeName PolytePagesCopyPassName("Renderer.PolytePagesCopy");

bool IsPolyteBufferReady(const SceneGpuFrame& frame, const RenderHandle& handle) noexcept {
    auto state = frame.handles.State(handle);
    return !handle.IsNull() && state && state.Value() == RenderResourceState::Ready;
}

} // namespace

PolyteCaps PolyteCapsOf(const graphics::Device& device) noexcept {
    // 소프트웨어 래스터의 격자가 하드웨어와 같아야 두 방식의 경계에 틈이 없다.
    constexpr uint32 SubpixelBits = polyte_layout::PolyteSubpixelBits;
    PolyteCaps caps;
    const graphics::Backend backend = device.Info().backend;
    caps.supported =
        (backend == graphics::Backend::D3D12 || backend == graphics::Backend::Vulkan) &&
        device.Caps().features.atomic64 && device.Caps().features.pixelStores &&
        device.Caps().limits.subpixelBits >= SubpixelBits &&
        graphics::HasPixelFormatCaps(
            device.GetPixelFormatCaps(graphics::PixelFormat::R64Uint),
            graphics::PixelFormatCaps::Sampled | graphics::PixelFormatCaps::StorageRead |
                graphics::PixelFormatCaps::StorageWrite | graphics::PixelFormatCaps::StorageAtomic);
    caps.maxBufferBytes = device.Caps().limits.storageBufferBytes;
    return caps;
}

PolyteGpu::PolyteGpu(Allocator& allocator) noexcept : allocator_(&allocator), requests_(allocator) {
}

void PolyteGpu::CollectRequests(graphics::Device& device, RendererPolyte& polyte) noexcept {
    requests_.Collect(device, polyte.Streaming());
}

Result<void> PolyteGpu::Prepare(const SceneGpuFrame& frame, RendererPolyte& polyte) noexcept {
    if (!polyte.IsActive()) {
        Release(frame.device, frame.retired);
        return Result<void>::Success();
    }

    if (frame.number == preparedFrame_) {
        return Result<void>::Success();
    }

    preparedFrame_ = frame.number;
    binding_ = PolyteBinding{};
    requests_.RequestReadback(frame);
    auto uploaded = Upload(frame, polyte);
    if (!uploaded) {
        binding_ = PolyteBinding{};
    }

    return uploaded;
}

Result<void> PolyteGpu::Upload(const SceneGpuFrame& frame, RendererPolyte& polyte) noexcept {
    PolytePageStreaming& streaming = polyte.Streaming();
    if (!IsPolyteBufferReady(frame, pages_)) {
        if (streaming.HasUploadedPages()) {
            // 장치 자원을 놓았거나 page 버퍼를 만든 그래프가 실패했다. 처음부터 다시 올린다.
            Log::Warning(LogRenderer,
                         "The Polyte page buffer is not ready; every Polyte page is uploaded "
                         "again");
            streaming.Reset();
            if (auto updated = streaming.Update(); !updated) {
                return updated;
            }
        }

        HandBackResource(pages_, frame.retired, PolytePagesLabel);
        slotCapacity_ = 0;
        tablesStale_ = true;
    }

    // 아직 자리를 준 page가 없다.
    if (streaming.SlotCount() == 0) {
        return Result<void>::Success();
    }

    auto pages = UploadPages(frame, streaming, polyte.PageSlotLimit());
    if (!pages) {
        return Result<void>::Failure(pages.Error());
    }

    SceneTableContents tables[4];
    tables[0].bytes = engine_compute::BytesOf(streaming.Hierarchy());
    tables[0].dirty = streaming.DirtyHierarchy();
    tables[0].strideBytes = polyte_layout::PolyteNodeWords * sizeof(uint32);
    tables[0].format = graphics::PixelFormat::RGBA32Uint;
    tables[0].name = "PolyteHierarchy";
    tables[1].bytes = engine_compute::BytesOf(streaming.MeshRows());
    tables[1].dirty = streaming.DirtyMeshRows();
    tables[1].strideBytes = sizeof(shader::ShaderUint4);
    tables[1].format = graphics::PixelFormat::RGBA32Uint;
    tables[1].name = "PolyteMeshes";
    tables[2].bytes = engine_compute::BytesOf(streaming.Leaves());
    tables[2].dirty = streaming.DirtyLeaves();
    tables[2].strideBytes = sizeof(uint32);
    tables[2].format = graphics::PixelFormat::R32Uint;
    tables[2].name = "PolyteLeaves";
    tables[3].bytes = engine_compute::BytesOf(streaming.Attachments());
    tables[3].dirty = streaming.DirtyAttachments();
    tables[3].strideBytes = sizeof(shader::ShaderFloat4);
    tables[3].format = graphics::PixelFormat::RGBA32Float;
    tables[3].name = "PolyteAttachments";
    SceneTableBuffer* const buffers[] = {&hierarchy_, &meshes_, &leaves_, &attachments_};
    GraphBufferView views[4];
    for (uint32 index = 0; index < 4; ++index) {
        tables[index].all = tablesStale_;
        if (auto updated = buffers[index]->Update(frame, *allocator_, tables[index]); !updated) {
            return updated;
        }

        auto view = buffers[index]->Import(frame, tables[index]);
        if (!view) {
            return Result<void>::Failure(view.Error());
        }

        views[index] = view.Value();
    }

    const auto patchTable = UploadPatchTable(frame);
    if (!patchTable) {
        return Result<void>::Failure(patchTable.Error());
    }

    const bool changed = !streaming.Uploads().IsEmpty();
    tablesStale_ = false;
    streaming.MarkUploaded();
    graphics::BufferViewDesc raw;
    raw.kind = graphics::BufferViewKind::Raw;
    auto pageView = frame.graph.CreateBufferView(pages.Value(), raw);
    if (!pageView) {
        return Result<void>::Failure(pageView.Error());
    }

    if (changed) {
        ReportSettled(streaming);
    }

    const uint32 depth = streaming.MaxHierarchyDepth();
    if (depth != 0) {
        auto board = requests_.AddBoard(
            frame, polyte.Settings().loadAllPages ? 0u : streaming.RequestCount());
        if (!board) {
            return Result<void>::Failure(board.Error());
        }

        binding_.requests = board.Value();
        binding_.pages = pageView.Value();
        binding_.hierarchy = views[0];
        binding_.meshes = views[1];
        binding_.leaves = views[2];
        binding_.attachments = views[3];
        binding_.patchTable = patchTable.Value();
        binding_.maxHierarchyDepth = depth;
        binding_.hasVoxels = streaming.HasVoxels();
        binding_.revision = static_cast<uint32>(streaming.Revision());
    }

    return Result<void>::Success();
}

Result<GraphBufferView> PolyteGpu::UploadPatchTable(const SceneGpuFrame& frame) noexcept {
    SceneTableContents table;
    table.strideBytes = sizeof(uint32);
    table.format = graphics::PixelFormat::R32Uint;
    table.name = PolytePatchTableLabel;
    if (tablesStale_) {
        Array<uint32> words(*allocator_);
        if (auto built = BuildPolytePatchTable(words); !built) {
            return Result<GraphBufferView>::Failure(built.Error());
        }

        table.bytes = engine_compute::BytesOf(Span<const uint32>(words.View()));
        table.all = true;
        if (auto updated = patchTable_.Update(frame, *allocator_, table); !updated) {
            return Result<GraphBufferView>::Failure(updated.Error());
        }
    }

    return patchTable_.Import(frame, table);
}

Result<GraphBuffer> PolyteGpu::UploadPages(const SceneGpuFrame& frame,
                                           const PolytePageStreaming& streaming,
                                           uint32 slotLimit) noexcept {
    using Out = Result<GraphBuffer>;
    const uint32 slots = streaming.SlotCount();
    // 옛 버퍼 안의 page는 장치 올리기로 넣는다(그래프보다 먼저 실행되므로 아래 복사에 담긴다).
    const uint64 oldBytes = slotCapacity_ * PolyteGpuSlotBytes;
    if (slotCapacity_ != 0) {
        auto buffer = frame.handles.Buffer(pages_);
        if (!buffer) {
            return Out::Failure(buffer.Error());
        }

        for (const PolytePageUpload& upload : streaming.Uploads()) {
            const uint64 offset = upload.unit * PolyteGpuUnitBytes;
            if (offset >= oldBytes) {
                continue;
            }

            const Span<const uint8> bytes = streaming.UploadData().Slice(
                static_cast<usize>(upload.firstByte), upload.byteCount);
            if (auto updated = frame.device.UpdateBuffer(buffer.Value(), offset, bytes); !updated) {
                return Out::Failure(updated.Error());
            }
        }
    }

    GraphBuffer source;
    if (slotCapacity_ != 0) {
        auto imported = frame.graph.ImportBuffer(pages_, PolytePagesLabel);
        if (!imported || slots <= slotCapacity_) {
            return imported;
        }

        source = imported.Value();
    }

    uint32 capacity = math::Max(slotCapacity_, PolyteMinPageSlots);
    while (capacity < slots) {
        capacity *= 2;
    }

    capacity = math::Max(math::Min(capacity, slotLimit), slots);
    graphics::BufferDesc desc;
    desc.size = capacity * PolyteGpuSlotBytes;
    desc.usage = graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
    auto created = frame.graph.CreateBuffer(desc, PolytePagesLabel);
    if (!created) {
        return created;
    }

    const GraphBuffer target = created.Value();
    for (const PolytePageUpload& upload : streaming.Uploads()) {
        const uint64 offset = upload.unit * PolyteGpuUnitBytes;
        if (offset < oldBytes) {
            continue;
        }

        const Span<const uint8> bytes =
            streaming.UploadData().Slice(static_cast<usize>(upload.firstByte), upload.byteCount);
        if (auto uploaded = frame.graph.UploadBuffer(target, bytes, offset); !uploaded) {
            return Out::Failure(uploaded.Error());
        }
    }

    if (!source.IsNull()) {
        GraphPassAccesses accesses(frame.graph);
        accesses.Buffer(source, graphics::ResourceAccess::CopySource)
            .Buffer(target, graphics::ResourceAccess::CopyDestination);
        auto copied = frame.graph.AddPass(
            PolytePagesCopyPassName, GraphPassKind::Copy, GraphPassFlags::None, accesses,
            [source, target, oldBytes](GraphPassContext& pass) noexcept {
                auto result = pass.Commands().CopyBuffer(pass.Buffer(target), 0,
                                                         pass.Buffer(source), 0, oldBytes);
                if (!result) {
                    Log::Error(LogRenderer,
                               "The Polyte page buffer could not grow ({Error}); Polyte meshes "
                               "may be drawn wrong until they are loaded again",
                               ErrorCodeName(result.Error()));
                }
            });
        if (!copied) {
            return Out::Failure(copied.Error());
        }
    }

    auto exported = frame.graph.ExportBuffer(target, graphics::ResourceAccess::SrvCompute);
    if (!exported) {
        return Out::Failure(exported.Error());
    }

    HandBackResource(pages_, frame.retired, PolytePagesLabel);
    pages_ = exported.Value();
    slotCapacity_ = capacity;
    return Out::Success(target);
}

void PolyteGpu::ReportSettled(const PolytePageStreaming& streaming) noexcept {
    const PolyteStreamingStats stats = streaming.Stats();
    if (stats.pendingReads != 0 || stats.readyMeshes != stats.meshes ||
        stats.meshes == reportedMeshes_) {
        return;
    }

    reportedMeshes_ = stats.meshes;
    Log::Info(LogRenderer,
              "Polyte: {Meshes} meshes, {Roots} root pages, {Pages} streamed pages, page buffer "
              "{Capacity} MiB",
              stats.meshes, stats.rootPages, stats.streamingPages,
              slotCapacity_ * PolyteGpuSlotBytes / (1024ull * 1024ull));
}

void PolyteGpu::Release(graphics::Device& device, Array<RenderHandle>& retired) noexcept {
    requests_.Release(device, retired);
    HandBackResource(pages_, retired, PolytePagesLabel);
    hierarchy_.Release(retired, "PolyteHierarchy");
    meshes_.Release(retired, "PolyteMeshes");
    leaves_.Release(retired, "PolyteLeaves");
    attachments_.Release(retired, "PolyteAttachments");
    patchTable_.Release(retired, PolytePatchTableLabel);
    slotCapacity_ = 0;
    binding_ = PolyteBinding{};
    preparedFrame_ = NumericLimits<uint64>::Max();
    tablesStale_ = true;
    reportedMeshes_ = 0;
}

} // namespace rocks::render
