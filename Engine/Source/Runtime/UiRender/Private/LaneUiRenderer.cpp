#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <UiRender/LaneUiRenderer.h>
#include <UiRender/UiLaneRenderer.h>
#include <string.h>

namespace rocks::ui::detail {

// 창 표면·텍스처·화면 읽기 lane 작업 값이다. renderer는 렌더 lane 쪽 객체다(게임 주소가 아니다).
struct UiSurfaceCreateTask {
    UiLaneRenderer* renderer = nullptr;
    UiWindowSurfaceId id{};
    graphics::SwapChainDesc desc{};
};

struct UiSurfaceResizeTask {
    UiLaneRenderer* renderer = nullptr;
    UiWindowSurfaceId id{};
    uint32 width = 0;
    uint32 height = 0;
};

struct UiSurfaceDestroyTask {
    UiLaneRenderer* renderer = nullptr;
    UiWindowSurfaceId id{};
};

// 추적 텍스처의 초기 업로드 표지다(RenderBase 5.6절 개정 74).
// - device·error(생성 실패)는 생성 작업이 쓴 뒤 handle을 Ready·Failed로 게시한다. UI 쪽은 같은
//   handle table의 보호된 상태 조회가 끝난 뒤에만 읽는다.
// - point·submitError는 묶음 제출 작업이 쓴 뒤 submitted를 release로 세운다. UI 쪽은 submitted를
//   acquire로 읽은 뒤에만 읽는다.
struct UiUploadFence {
    graphics::Device* device = nullptr;
    graphics::GpuFencePoint point{};
    ErrorCode error = ErrorCode::None;
    ErrorCode submitError = ErrorCode::None;
    platform::Atomic<bool> submitted{false};
};

// 묶음 제출을 기다리는 추적 업로드다(렌더 lane 작업만 만진다).
struct UiUploadQueue {
    explicit UiUploadQueue(Allocator& allocator) noexcept : pending(allocator) {
    }

    Array<SharedPtr<UiUploadFence>> pending;
};

struct UiTextureCreateTask {
    render::RenderHandle handle{};
    graphics::TextureDesc desc{};
    render::RenderBlob pixels;
    SharedPtr<UiUploadFence> upload;
    // 추적 업로드를 넣을 대기 목록이다(null이면 이 텍스처만 바로 제출한다).
    SharedPtr<UiUploadQueue> queue;
};

struct UiUploadSubmitTask {
    SharedPtr<UiUploadQueue> queue;
};

struct UiCaptureTask {
    UiLaneRenderer* renderer = nullptr;
    uint64 capture = 0;
    render::RenderHandle texture{};
    uint32 width = 0;
    uint32 height = 0;
};

struct UiColorVisionTask {
    UiLaneRenderer* renderer = nullptr;
    ColorVisionSettings settings{};
};

struct UiHdrOutputTask {
    UiLaneRenderer* renderer = nullptr;
    UiHdrOutputSettings settings{};
};

} // namespace rocks::ui::detail

ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiSurfaceCreateTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiSurfaceResizeTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiSurfaceDestroyTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiTextureCreateTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiUploadSubmitTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiCaptureTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiColorVisionTask);
ROCKS_LANE_TRANSFERABLE(rocks::ui::detail::UiHdrOutputTask);

namespace rocks::ui {

namespace {

constexpr LogCategory LogLaneUi{"UiRender"};

// 시계 값(ns)을 ms로 바꾼다.
constexpr double LaneMillisecondsPerNanosecond = 1.0e-6;

using detail::UiCaptureTask;
using detail::UiSurfaceCreateTask;
using detail::UiSurfaceDestroyTask;
using detail::UiSurfaceResizeTask;
using detail::UiTextureCreateTask;
using detail::UiUploadFence;
using detail::UiUploadQueue;
using detail::UiUploadSubmitTask;

void SetColorVisionOnLane(render::RenderLaneContext&, detail::UiColorVisionTask& task) noexcept {
    task.renderer->SetColorVision(task.settings);
}

void SetHdrOutputOnLane(render::RenderLaneContext&, detail::UiHdrOutputTask& task) noexcept {
    task.renderer->SetHdrOutput(task.settings);
}

graphics::PixelFormat ToPixelFormat(UiTextureFormat format) noexcept {
    switch (format) {
    case UiTextureFormat::Bgra8Srgb:
        return graphics::PixelFormat::BGRA8UnormSrgb;
    case UiTextureFormat::Rgba8:
        return graphics::PixelFormat::RGBA8Unorm;
    case UiTextureFormat::R8:
        return graphics::PixelFormat::R8Unorm;
    case UiTextureFormat::R16Float:
        return graphics::PixelFormat::R16Float;
    case UiTextureFormat::External:
        // 바깥 텍스처는 장치 텍스처를 만들지 않는다 — CreateTexture·ResizeRenderTarget 앞 검사로
        // 여기 오지 않는다(41.16절 5항). 오면 형식 없음으로 장치 생성이 실패한다.
        return graphics::PixelFormat::Unknown;
    case UiTextureFormat::Rgba8Srgb:
        return graphics::PixelFormat::RGBA8UnormSrgb;
    }

    return graphics::PixelFormat::Unknown;
}

// 렌더 타깃의 혼합 공간이다(형식이 정한다).
UiTargetBlendSpace SpaceOf(const UiTextureDesc& desc) noexcept {
    return desc.format == UiRenderTargetFormat(UiTargetBlendSpace::Gamma)
               ? UiTargetBlendSpace::Gamma
               : UiTargetBlendSpace::Linear;
}

usize PixelBytes(const UiTextureDesc& desc) noexcept {
    return static_cast<usize>(desc.width) * desc.height * UiTextureBytesPerPixel(desc.format);
}

void CreateSurfaceOnLane(render::RenderLaneContext& context, UiSurfaceCreateTask& task) noexcept {
    auto created = task.renderer->CreateWindowSurface(task.id, task.desc, context.Device());
    task.renderer->StoreSurfaceResult(task.id, created ? ErrorCode::None : created.Error());
}

void ResizeSurfaceOnLane(render::RenderLaneContext& context, UiSurfaceResizeTask& task) noexcept {
    // 실패는 다음 그리기가 그 창을 건너뛰게 한다(창 표면 크기가 창과 맞지 않음).
    (void)task.renderer->ResizeWindowSurface(task.id, task.width, task.height, context.Device());
}

void DestroySurfaceOnLane(render::RenderLaneContext& context, UiSurfaceDestroyTask& task) noexcept {
    task.renderer->DestroyWindowSurface(task.id, context.Device());
}

// 쌓인 업로드를 한 번 제출하고 그 완료 지점을 fences에 게시한다. 쌓인 것이 없으면(그사이 다른
// 제출이 이미 실었으면) 마지막 제출 지점이다 — fences의 업로드는 모두 그 앞에 기록됐다.
void SubmitTrackedUploads(graphics::Device& device,
                          Span<const SharedPtr<UiUploadFence>> fences) noexcept {
    auto submitted = device.SubmitUploads();
    graphics::GpuFencePoint point{};
    if (submitted) {
        point = submitted.Value().IsNull() ? device.LastSubmittedFence() : submitted.Value();
    }

    for (const SharedPtr<UiUploadFence>& fence : fences) {
        fence->point = point;
        fence->submitError = submitted ? ErrorCode::None : submitted.Error();
        fence->submitted.Store<platform::MemoryOrder::Release>(true);
    }
}

// 자원 작업은 lane에서 프레임 기록 사이에 돈다(lane FIFO — 기록 중이 아니다). 그래서
// SubmitUploads의 Busy(기록 중)는 계약 위반이고, 실패는 묶음 표지마다 submitError로 남아 완료
// 질의가 그 오류를 돌려준다.
void SubmitUploadsOnLane(render::RenderLaneContext& context, UiUploadSubmitTask& task) noexcept {
    if (task.queue->pending.IsEmpty()) {
        return;
    }

    SubmitTrackedUploads(context.Device(), task.queue->pending.View());
    task.queue->pending.Clear();
}

void CreateTextureOnLane(render::RenderLaneContext& context, UiTextureCreateTask& task) noexcept {
    auto created = context.Device().CreateTexture(task.desc, task.pixels.View());
    render::RenderNotice notice;
    notice.handle = task.handle;
    if (created && task.upload) {
        // 업로드는 장치 계약대로 다음 제출 앞에 실행되므로 handle은 바로 Ready다. 완료 지점은 묶음
        // 제출 작업이 정한다(대기 목록 칸이 없으면 이 텍스처만 바로 제출한다).
        task.upload->device = &context.Device();
        if (!task.queue || !task.queue->pending.TryPushBack(task.upload)) {
            SubmitTrackedUploads(context.Device(),
                                 Span<const SharedPtr<UiUploadFence>>(&task.upload, 1));
        }
    }

    if (!created) {
        if (task.upload) {
            task.upload->error = created.Error();
        }

        (void)context.Handles().MarkFailed(task.handle, created.Error());
        notice.kind = render::RenderNoticeKind::ResourceFailed;
        notice.error = created.Error();
    } else if (!context.Handles().BindTexture(task.handle, created.Value())) {
        // 그사이 Retire된 handle이다(만든 장치 자원을 바로 돌려준다).
        context.Device().Retire(created.Value());
        return;
    } else {
        notice.kind = render::RenderNoticeKind::ResourceReady;
    }

    context.Notify(notice);
}

void CaptureOnLane(render::RenderLaneContext& context, UiCaptureTask& task) noexcept {
    task.renderer->Capture(task.capture, task.texture, task.width, task.height, context);
}

void RenderUiFrame(render::RenderFrameContext& context, UiFramePacket& packet) noexcept {
    if (packet.Renderer()) {
        packet.Renderer()->Render(context, packet);
    }

    // 장면 packet은 packet 소멸자가 부순다 — RenderLane이 프레임 값을 slot 반환 전에 부수므로
    // 그때까지 프레임 arena가 유효하다(Docs/Design/RenderBase 5.3절 "프레임 packet 수명").
}

template <class T>
Result<Span<const T>> CopySpan(FrameArena& arena, Span<const T> source) noexcept {
    auto copied = arena.TryNewArray<T>(source.Size());
    if (!copied) {
        return Result<Span<const T>>::Failure(copied.Error());
    }

    for (usize index = 0; index < source.Size(); ++index) {
        copied.Value()[index] = source[index];
    }

    return Result<Span<const T>>::Success(Span<const T>(copied.Value().Data(), source.Size()));
}

} // namespace

LaneUiRenderer::LaneUiRenderer(Allocator& allocator, render::RenderLane& lane,
                               UiLaneRenderer& laneRenderer) noexcept
    : UiRenderer(allocator), allocator_(allocator), lane_(lane), laneRenderer_(laneRenderer),
      textures_(allocator), windows_(allocator), materials_(allocator), captures_(allocator),
      valueRequests_(allocator) {
    if (auto queue = SharedPtr<UiUploadQueue>::TryMake(allocator, allocator); queue) {
        uploadQueue_ = Move(queue.Value());
    }
}

LaneUiRenderer::~LaneUiRenderer() noexcept {
    // 렌더러보다 오래 사는 MaterialBrush가 더는 해제를 부르지 않게 표지를 먼저 놓는다.
    lifetime_.Reset();
    CancelAllValues();
    ClearMaterials();
    // 대기 중인 추적 업로드를 handle Retire보다 먼저 제출한다(lane FIFO — 장치 Retire의 마지막
    // 사용은 그때까지 제출한 fence다, Device.h Retire 계약).
    PostUploadSubmit();
    for (usize index = 0; index < textures_.SlotCount(); ++index) {
        // 바깥 텍스처 handle은 주인이 Retire한다(41.16절 5항).
        if (const TextureEntry* entry = textures_.FindAt(index);
            entry && entry->desc.format != UiTextureFormat::External) {
            (void)lane_.Retire(entry->handle);
        }
    }
}

Result<UiWindowSurfaceId>
LaneUiRenderer::CreateWindowSurface(const UiWindowSurfaceDesc& desc) noexcept {
    if (desc.width == 0 || desc.height == 0 || !desc.nativeWindow) {
        return Result<UiWindowSurfaceId>::Failure(ErrorCode::InvalidArgument);
    }

    auto added = windows_.TryAdd({desc.width, desc.height});
    if (!added) {
        return Result<UiWindowSurfaceId>::Failure(added.Error());
    }

    const UiWindowSurfaceId id{added.Value()};
    UiSurfaceCreateTask task;
    task.renderer = &laneRenderer_;
    task.id = id;
    task.desc.surface = {desc.nativeWindow, desc.nativeInstance};
    task.desc.width = desc.width;
    task.desc.height = desc.height;
    task.desc.vsync = desc.vsync;
    task.desc.bufferCount =
        desc.tripleBuffer ? graphics::MaxSwapChainBuffers : graphics::MinSwapChainBuffers;
    if (auto reserved = laneRenderer_.ReserveSurfaceResult(id); !reserved) {
        (void)windows_.TryRemove(id.handle);
        return Result<UiWindowSurfaceId>::Failure(reserved.Error());
    }

    auto posted = lane_.PostSurfaceAndWait(Move(task), &CreateSurfaceOnLane);
    const ErrorCode result = laneRenderer_.TakeSurfaceResult(id);
    const ErrorCode error = !posted ? posted.Error() : result;
    if (error != ErrorCode::None) {
        // 기다림이 실패했어도(대기 상한) 작업이 나중에 돌아 스왑 체인을 만들 수 있다. 파괴 작업을
        // 뒤에 게시해 lane 쪽에 남지 않게 한다(모르는 id의 파괴는 아무것도 하지 않는다).
        if (!posted) {
            (void)lane_.PostSurface(UiSurfaceDestroyTask{&laneRenderer_, id},
                                    &DestroySurfaceOnLane);
        }

        (void)windows_.TryRemove(id.handle);
        return Result<UiWindowSurfaceId>::Failure(error);
    }

    return Result<UiWindowSurfaceId>::Success(id);
}

Result<void> LaneUiRenderer::ResizeWindowSurface(UiWindowSurfaceId surface, uint32 width,
                                                 uint32 height) noexcept {
    WindowEntry* entry = windows_.Find(surface.handle);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entry->width == width && entry->height == height) {
        return Result<void>::Success();
    }

    auto posted = lane_.PostSurface(UiSurfaceResizeTask{&laneRenderer_, surface, width, height},
                                    &ResizeSurfaceOnLane);
    if (!posted) {
        return posted;
    }

    entry->width = width;
    entry->height = height;
    return Result<void>::Success();
}

Result<void> LaneUiRenderer::DestroyWindowSurface(UiWindowSurfaceId surface) noexcept {
    if (!windows_.IsValid(surface.handle)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    // 끝날 때까지 기다린다: 그 창의 프레임이 모두 처리된 뒤 스왑 체인을 놓으므로, 돌아온 뒤 native
    // 창을 부숴도 된다(UE OnWindowDestroyed와 같은 순서).
    auto posted = lane_.PostSurfaceAndWait(UiSurfaceDestroyTask{&laneRenderer_, surface},
                                           &DestroySurfaceOnLane);
    (void)windows_.TryRemove(surface.handle);
    return posted;
}

Result<render::RenderHandle>
LaneUiRenderer::CreateDeviceTexture(const UiTextureDesc& desc, Span<const uint8> pixels,
                                    SharedPtr<detail::UiUploadFence> upload) noexcept {
    auto reserved = lane_.ReserveHandle(render::RenderResourceKind::Texture);
    if (!reserved) {
        return reserved;
    }

    UiTextureCreateTask task;
    task.handle = reserved.Value();
    const bool tracked = static_cast<bool>(upload);
    task.upload = Move(upload);
    if (tracked) {
        task.queue = uploadQueue_;
    }

    task.desc.width = desc.width;
    task.desc.height = desc.height;
    task.desc.format = ToPixelFormat(desc.format);
    task.desc.usage = desc.usage == UiTextureUsage::RenderTarget
                          ? graphics::TextureUsage::RenderTarget
                          : graphics::TextureUsage::Sampled;
    if (desc.usage != UiTextureUsage::RenderTarget) {
        // 샘플 전용 텍스처는 초기 픽셀이 필요하다(비었으면 0으로 채운다).
        auto blob = pixels.IsEmpty() ? render::RenderBlob::TryAllocate(allocator_, PixelBytes(desc))
                                     : render::RenderBlob::TryCopy(allocator_, pixels);
        if (!blob) {
            (void)lane_.Retire(reserved.Value());
            return Result<render::RenderHandle>::Failure(blob.Error());
        }

        task.pixels = Move(blob.Value());
    }

    if (auto posted = lane_.PostResource(Move(task), &CreateTextureOnLane); !posted) {
        (void)lane_.Retire(reserved.Value());
        return Result<render::RenderHandle>::Failure(posted.Error());
    }

    trackedCreates_ += tracked ? 1u : 0u;
    return reserved;
}

void LaneUiRenderer::PostUploadSubmit() const noexcept {
    if (!uploadQueue_ || submittedCreates_ == trackedCreates_) {
        return;
    }

    // 게시에 실패하면(lane 종료 중) 다음 질의·프레임이 다시 게시한다.
    if (lane_.PostResource(UiUploadSubmitTask{uploadQueue_}, &SubmitUploadsOnLane)) {
        submittedCreates_ = trackedCreates_;
    }
}

Result<UiTextureId> LaneUiRenderer::CreateTexture(const UiTextureDesc& desc,
                                                  Span<const uint8> pixels) noexcept {
    if (desc.width == 0 || desc.height == 0 || desc.format == UiTextureFormat::External ||
        (desc.trackInitialUpload && desc.usage != UiTextureUsage::Static) ||
        (!pixels.IsEmpty() && pixels.Size() != PixelBytes(desc)) ||
        (desc.usage == UiTextureUsage::RenderTarget &&
         (!pixels.IsEmpty() || !IsUiRenderTargetFormat(desc.format)))) {
        return Result<UiTextureId>::Failure(ErrorCode::InvalidArgument);
    }

    SharedPtr<detail::UiUploadFence> upload;
    if (desc.trackInitialUpload) {
        auto made = SharedPtr<detail::UiUploadFence>::TryMake(allocator_);
        if (!made) {
            return Result<UiTextureId>::Failure(made.Error());
        }

        upload = Move(made.Value());
    }

    auto handle = CreateDeviceTexture(desc, pixels, upload);
    if (!handle) {
        return Result<UiTextureId>::Failure(handle.Error());
    }

    auto added = textures_.TryAdd({handle.Value(), desc, Move(upload)});
    if (!added) {
        (void)lane_.Retire(handle.Value());
    }

    return added;
}

Result<void> LaneUiRenderer::UpdateTexture(UiTextureId texture, Span<const uint8> pixels) noexcept {
    const TextureEntry* entry = textures_.Find(texture);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->desc.usage != UiTextureUsage::Dynamic || pixels.Size() != PixelBytes(entry->desc)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto blob = render::RenderBlob::TryCopy(allocator_, pixels);
    if (!blob) {
        return Result<void>::Failure(blob.Error());
    }

    if (auto updated = lane_.UpdateTexture(entry->handle, 0, Move(blob.Value())); !updated) {
        return updated;
    }

    // 목록이 같아도 이 텍스처를 그리는 창이 다시 제출한다(41.18절).
    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

Result<void> LaneUiRenderer::UpdateTextureRegion(UiTextureId texture, const UiTextureRegion& region,
                                                 usize rowPitch,
                                                 Span<const uint8> pixels) noexcept {
    const TextureEntry* entry = textures_.Find(texture);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto checked = CheckUiTextureRegion(entry->desc, region, rowPitch, pixels.Size());
        !checked) {
        return checked;
    }

    // 원본의 다른 부분은 넘기지 않는다: 사각형의 행만 붙여 담는다.
    const usize rowBytes =
        static_cast<usize>(region.width) * UiTextureBytesPerPixel(entry->desc.format);
    auto blob = render::RenderBlob::TryAllocate(allocator_, rowBytes * region.height);
    if (!blob) {
        return Result<void>::Failure(blob.Error());
    }

    uint8* target = blob.Value().MutableView().Data();
    for (uint32 row = 0; row < region.height; ++row) {
        memcpy(target + row * rowBytes, pixels.Data() + row * rowPitch, rowBytes);
    }

    const graphics::TextureRegion2D rect{region.x, region.y, region.width, region.height};
    if (auto updated =
            lane_.UpdateTextureRegion(entry->handle, 0, rect, rowBytes, Move(blob.Value()));
        !updated) {
        return updated;
    }

    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

Result<void> LaneUiRenderer::ResizeRenderTarget(UiTextureId texture, uint32 width,
                                                uint32 height) noexcept {
    TextureEntry* entry = textures_.Find(texture);
    if (!entry) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->desc.usage != UiTextureUsage::RenderTarget || width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (entry->desc.width == width && entry->desc.height == height) {
        return Result<void>::Success();
    }

    UiTextureDesc desc = entry->desc;
    desc.width = width;
    desc.height = height;
    auto handle = CreateDeviceTexture(desc, {});
    if (!handle) {
        return Result<void>::Failure(handle.Error());
    }

    // 이미 넘긴 프레임은 옛 handle로 기록되고, Retire는 그 프레임 뒤에 처리된다. 대기 중인 추적
    // 업로드를 Retire보다 먼저 제출한다(lane FIFO — 장치 Retire의 마지막 사용은 그때까지 제출한
    // fence다, Device.h Retire 계약).
    const render::RenderHandle old = entry->handle;
    entry->handle = handle.Value();
    entry->desc = desc;
    // 머티리얼 칸 갱신(새 handle·크기)을 옛 handle Retire보다 먼저 낸다(41.11절 4항).
    (void)PostMaterialTextureUpdates(texture);
    PostUploadSubmit();
    (void)lane_.Retire(old);
    // 새 타깃은 내용이 정해지지 않았다 — 그리는 창이 새 handle로 다시 제출한다(41.18절).
    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

void LaneUiRenderer::NoteTextureContentChanged(UiTextureId texture) noexcept {
    TextureEntry* entry = textures_.Find(texture);
    if (entry == nullptr) {
        return;
    }

    ++textureContentRevision_;
    entry->contentRevision = textureContentRevision_;
}

Result<void> LaneUiRenderer::ApplyColorVision(const ColorVisionSettings& settings) noexcept {
    return lane_.PostResource(detail::UiColorVisionTask{&laneRenderer_, settings},
                              &SetColorVisionOnLane);
}

Result<void> LaneUiRenderer::ApplyHdrOutput(const UiHdrOutputSettings& settings) noexcept {
    return lane_.PostResource(detail::UiHdrOutputTask{&laneRenderer_, settings},
                              &SetHdrOutputOnLane);
}

uint64 LaneUiRenderer::TextureContentRevision() const noexcept {
    return textureContentRevision_;
}

uint64 LaneUiRenderer::TextureContentRevision(UiTextureId texture) const noexcept {
    const TextureEntry* entry = textures_.Find(texture);
    return entry != nullptr ? entry->contentRevision : 0;
}

void LaneUiRenderer::ReleaseTexture(UiTextureId texture) noexcept {
    if (const TextureEntry* entry = textures_.Find(texture)) {
        const render::RenderHandle handle = entry->handle;
        // 제거 뒤에는 entry를 읽지 않는다 — 형식을 먼저 받아 둔다.
        const bool external = entry->desc.format == UiTextureFormat::External;
        (void)textures_.TryRemove(texture);
        // 이 텍스처를 쓰던 머티리얼의 보류 갱신을 먼저 보낸다 — 해제 직전에 칸을 비운 갱신
        // (OffscreenLayer 표면 해제 — SurfaceRecorder가 칸을 비운 뒤 ReleaseTexture를 부른다)이
        // 해제보다 늦게 가면 그 사이 머티리얼이 해제된 텍스처로 실패 판정된다(Docs/Design/UiToolkit
        // 41.15절 b7b1 7항).
        FlushMaterialUpdatesUsing(texture);
        // 그래도 그 텍스처를 쓰는 머티리얼은 칸이 해제(Missing)가 된다 — Retire보다 먼저 낸다.
        (void)PostMaterialTextureUpdates(texture);
        // 바깥 텍스처는 id만 치운다 — handle은 주인이 Retire한다(41.16절 5항).
        if (external) {
            return;
        }

        // 대기 중인 추적 업로드를 Retire보다 먼저 제출한다(ResizeRenderTarget과 같은 이유).
        PostUploadSubmit();
        (void)lane_.Retire(handle);
    }
}

Result<UiTextureDesc> LaneUiRenderer::DescribeTexture(UiTextureId texture) const noexcept {
    const TextureEntry* entry = textures_.Find(texture);
    if (!entry) {
        return Result<UiTextureDesc>::Failure(ErrorCode::NotFound);
    }

    return Result<UiTextureDesc>::Success(entry->desc);
}

bool LaneUiRenderer::IsDeviceLost() const noexcept {
    return lane_.IsDeviceLost();
}

Result<bool> LaneUiRenderer::IsInitialUploadComplete(UiTextureId texture) const noexcept {
    const auto* entry = textures_.Find(texture);
    if (!entry) {
        return Result<bool>::Failure(ErrorCode::NotFound);
    }

    if (!entry->initialUpload) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    if (const auto failure = lane_.Failure(); failure != ErrorCode::None) {
        return Result<bool>::Failure(failure);
    }

    auto state = lane_.Handles().State(entry->handle);
    if (!state) {
        return Result<bool>::Failure(state.Error());
    }

    switch (state.Value()) {
    case render::RenderResourceState::Pending:
        return Result<bool>::Success(false);
    case render::RenderResourceState::Ready: {
        const UiUploadFence& upload = *entry->initialUpload;
        if (upload.device->IsLost()) {
            return Result<bool>::Failure(ErrorCode::Destroyed);
        }

        // 묶음 제출 전이면 제출 작업을 게시하고 아직 끝나지 않았다고 답한다.
        if (!upload.submitted.Load<platform::MemoryOrder::Acquire>()) {
            PostUploadSubmit();
            return Result<bool>::Success(false);
        }

        if (upload.submitError != ErrorCode::None) {
            return Result<bool>::Failure(upload.submitError);
        }

        return upload.device->IsFenceComplete(upload.point);
    }
    case render::RenderResourceState::Failed:
        return Result<bool>::Failure(entry->initialUpload->error);
    default:
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }
}

render::RenderHandle LaneUiRenderer::HandleOf(UiTextureId texture) const noexcept {
    const TextureEntry* entry = textures_.Find(texture);
    return entry ? entry->handle : render::RenderHandle{};
}

Result<void> LaneUiRenderer::CheckExternalTexture(render::RenderHandle handle,
                                                  UiTextureSampling sampling, uint32 width,
                                                  uint32 height) const noexcept {
    if (handle.IsNull() || width == 0 || height == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 나머지 방식은 UI가 그린 표면에만 있다.
    if (sampling != UiTextureSampling::Image && sampling != UiTextureSampling::Mask &&
        sampling != UiTextureSampling::Grayscale) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 장치 자원이 이어진(Ready) 텍스처만 받는다. 아직 잇지 않은 handle은 나중에 실패해도 그리기가
    // 조용히 빠지므로 받지 않는다(주인 TextureRenderCache는 Ready 뒤에 등록한다).
    auto state = lane_.Handles().State(handle);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    switch (state.Value()) {
    case render::RenderResourceState::Ready:
        break;
    case render::RenderResourceState::Pending:
        return Result<void>::Failure(ErrorCode::NotReady);
    case render::RenderResourceState::Failed:
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    default:
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 텍스처가 아닌 handle(버퍼·파이프라인)은 받지 않는다.
    if (auto texture = lane_.Handles().Texture(handle); !texture) {
        return Result<void>::Failure(texture.Error() == ErrorCode::TypeMismatch
                                         ? ErrorCode::InvalidArgument
                                         : texture.Error());
    }

    return Result<void>::Success();
}

Result<UiTextureId> LaneUiRenderer::RegisterExternalTexture(render::RenderHandle handle,
                                                            uint32 width, uint32 height,
                                                            UiTextureSampling sampling) noexcept {
    if (auto checked = CheckExternalTexture(handle, sampling, width, height); !checked) {
        return Result<UiTextureId>::Failure(checked.Error());
    }

    UiTextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.format = UiTextureFormat::External;
    desc.usage = UiTextureUsage::Static;
    desc.sampling = sampling;
    return textures_.TryAdd({handle, desc, {}});
}

Result<void> LaneUiRenderer::UpdateExternalTexture(UiTextureId texture, render::RenderHandle handle,
                                                   uint32 width, uint32 height,
                                                   UiTextureSampling sampling) noexcept {
    TextureEntry* entry = textures_.Find(texture);
    if (entry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry->desc.format != UiTextureFormat::External) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckExternalTexture(handle, sampling, width, height); !checked) {
        return checked;
    }

    entry->handle = handle;
    entry->desc.width = width;
    entry->desc.height = height;
    entry->desc.sampling = sampling;
    // 머티리얼 칸 갱신을 주인이 옛 handle을 Retire하기 전에 낸다(ResizeRenderTarget과 같은 순서).
    // 창은 머티리얼이 읽는 텍스처를 모르므로 보류 갱신처럼 다시 그리기를 요청한다.
    materialTexturesReplaced_ = PostMaterialTextureUpdates(texture) || materialTexturesReplaced_;
    NoteTextureContentChanged(texture);
    return Result<void>::Success();
}

Result<UiFrameBatch> LaneUiRenderer::CopyBatch(FrameArena& arena, const DrawBatch& batch) noexcept {
    UiFrameBatch copy;
    auto vertices = CopySpan(arena, batch.Vertices());
    auto indices = CopySpan(arena, batch.Indices());
    auto commands = CopySpan(arena, batch.Commands());
    auto textures = arena.TryNewArray<UiFrameTexture>(batch.Commands().Size());
    auto glass = CopySpan(arena, batch.Glass());
    auto zones = CopySpan(arena, batch.ClipZones());
    if (!vertices || !indices || !commands || !textures || !glass || !zones) {
        return Result<UiFrameBatch>::Failure(!vertices   ? vertices.Error()
                                             : !indices  ? indices.Error()
                                             : !commands ? commands.Error()
                                             : !textures ? textures.Error()
                                             : !glass    ? glass.Error()
                                                         : zones.Error());
    }

    for (usize index = 0; index < batch.Commands().Size(); ++index) {
        const UiTextureId resource = batch.Commands()[index].resource;
        if (const TextureEntry* entry = textures_.Find(resource)) {
            const bool gammaSource = entry->desc.usage == UiTextureUsage::RenderTarget &&
                                     SpaceOf(entry->desc) == UiTargetBlendSpace::Gamma;
            const bool external = entry->desc.format == UiTextureFormat::External;
            textures.Value()[index] = {entry->handle, entry->desc.sampling, gammaSource, external};
        }
    }

    copy.vertices = vertices.Value();
    copy.indices = indices.Value();
    copy.commands = commands.Value();
    copy.glass = glass.Value();
    copy.clipZones = zones.Value();
    copy.textures = Span<const UiFrameTexture>(textures.Value().Data(), textures.Value().Size());
    return Result<UiFrameBatch>::Success(copy);
}

namespace {

// RecordTargetPasses가 arena에 두는 요청이다. 소멸자는 불리지 않는다.
class TargetBatchPasses final : public render::RenderTargetPasses {
public:
    TargetBatchPasses(UiLaneRenderer& renderer, const UiFrameBatch& batch) noexcept
        : renderer_(renderer), batch_(batch) {
    }

    Result<void> AddPasses(const render::RenderTargetPassContext& context) const noexcept override {
        return renderer_.AddTargetBatch(context, batch_);
    }

private:
    UiLaneRenderer& renderer_;
    UiFrameBatch batch_;
};

} // namespace

Result<const render::RenderTargetPasses*>
LaneUiRenderer::RecordTargetPasses(FrameArena& arena, const DrawBatch& batch) noexcept {
    using Recorded = Result<const render::RenderTargetPasses*>;
    for (const DrawCommand& command : batch.Commands()) {
        if (command.operation != PaintOperation::Draw) {
            return Recorded::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 그리는 머티리얼과 텍스처의 보류한 작업이 이 프레임보다 먼저 렌더 lane에 가야 한다.
    FlushMaterialUpdates();
    PostUploadSubmit();
    auto copied = CopyBatch(arena, batch);
    if (!copied) {
        return Recorded::Failure(copied.Error());
    }

    auto passes = arena.TryNew<TargetBatchPasses>(laneRenderer_, copied.Value());
    return passes ? Recorded::Success(passes.Value()) : Recorded::Failure(passes.Error());
}

Result<UiFramePacket> LaneUiRenderer::RecordWindows(FrameArena& arena,
                                                    UiDrawBuffer& buffer) noexcept {
    using ResultType = Result<UiFramePacket>;
    // 보류한 머티리얼 갱신을 프레임보다 먼저 보낸다(lane FIFO — 41.12절 4항).
    FlushMaterialUpdates();
    // 거둔 값 읽기의 결과가 lane에 남지 않게 끝난 것을 버린다.
    DropCancelledValues();
    // 프레임마다 대기 중인 추적 업로드의 완료 지점을 정한다(완료를 묻지 않는 호스트도 한 프레임
    // 안에 정해진다).
    PostUploadSubmit();
    materialTime_ = buffer.MaterialTime();
    const Span<const UiDrawTarget> sources = buffer.Targets();
    auto targets = arena.TryNewArray<UiFrameTarget>(sources.Size());
    if (!targets) {
        return ResultType::Failure(targets.Error());
    }

    // packet을 먼저 만들어 두면 중간에 실패해도 이미 옮긴 장면 packet을 소멸자가 부순다.
    UiFramePacket packet(&laneRenderer_, targets.Value());
    for (usize index = 0; index < sources.Size(); ++index) {
        const UiDrawTarget& source = sources[index];
        UiFrameTarget& target = targets.Value()[index];
        if (!source.window.IsNull() && !windows_.IsValid(source.window.handle)) {
            return ResultType::Failure(ErrorCode::NotFound);
        }

        target.window = source.window;
        target.surfacesOnly = source.IsSurfacesOnly();
        if (source.window.IsNull() && !source.IsSurfacesOnly()) {
            const TextureEntry* entry = textures_.Find(source.renderTarget);
            if (!entry) {
                return ResultType::Failure(ErrorCode::NotFound);
            }

            // viewport·CopyPassTarget·화면 읽기가 모두 타깃 크기를 쓰므로 대상 크기가 같아야 한다.
            if (entry->desc.usage != UiTextureUsage::RenderTarget ||
                entry->desc.width != source.width || entry->desc.height != source.height) {
                return ResultType::Failure(ErrorCode::InvalidArgument);
            }

            target.renderTarget = entry->handle;
            target.blendSpace = SpaceOf(entry->desc);
        }

        target.width = source.width;
        target.height = source.height;
        target.clear = source.clear;
        target.materialTime = buffer.MaterialTime();
        auto batch = source.IsSurfacesOnly() ? Result<UiFrameBatch>::Success(UiFrameBatch{})
                                             : CopyBatch(arena, *source.batch);
        auto passes = arena.TryNewArray<UiFramePass>(source.passCount);
        if (!batch || !passes) {
            return ResultType::Failure(!batch ? batch.Error() : passes.Error());
        }

        target.batch = batch.Value();
        target.passes = passes.Value();
        for (usize offset = 0; offset < source.passCount; ++offset) {
            const UiSurfacePass& from = buffer.Passes()[source.firstPass + offset];
            UiFramePass& to = passes.Value()[offset];
            to.kind = from.kind;
            // 모르는 타깃은 빈 handle로 남긴다(lane이 그 표면을 건너뛴다).
            to.target = HandleOf(from.target);
            if (const TextureEntry* entry = textures_.Find(from.target)) {
                to.blendSpace = SpaceOf(entry->desc);
                // 장면은 선형 값을 내므로 장치가 부호화하는 타깃에만 그린다(53.8절 1항).
                if (from.kind == UiSurfacePassKind::Scene &&
                    to.blendSpace != UiTargetBlendSpace::Linear) {
                    Log::Error(LogLaneUi,
                               "A UI scene pass targets a gamma render target ({Width}x{Height}); "
                               "create it with UiTargetBlendSpace::Linear",
                               from.width, from.height);
                    return ResultType::Failure(ErrorCode::InvalidArgument);
                }
            }

            to.width = from.width;
            to.height = from.height;
            to.clear = from.clear;
            switch (from.kind) {
            case UiSurfacePassKind::Retained: {
                auto content = CopyBatch(arena, *from.content);
                if (!content) {
                    return ResultType::Failure(content.Error());
                }

                to.content = content.Value();
                continue;
            }
            case UiSurfacePassKind::Blur:
                // 모르는 원본은 빈 handle로 남긴다(lane이 그 pass를 건너뛴다).
                to.source = HandleOf(from.source);
                to.sigma = from.sigma;
                continue;
            case UiSurfacePassKind::Scene:
                break;
            }

            auto scenes = arena.TryNewArray<UiSceneRecord>(from.packetCount);
            if (!scenes) {
                return ResultType::Failure(scenes.Error());
            }

            to.scenes = scenes.Value();
            for (usize scene = 0; scene < from.packetCount; ++scene) {
                UiScenePacket& source = buffer.Packets()[from.firstPacket + scene];
                auto storage = arena.TryAllocate(source.Size(), source.Alignment());
                if (!storage) {
                    return ResultType::Failure(storage.Error());
                }

                scenes.Value()[scene] = source.MoveTo(storage.Value());
            }
        }
    }

    return ResultType::Success(Move(packet));
}

double LaneUiRenderer::LastDrawWaitMilliseconds() const noexcept {
    return lastDrawWaitMilliseconds_;
}

uint64 LaneUiRenderer::DroppedTargetCount() const noexcept {
    return laneRenderer_.DroppedTargets();
}

void LaneUiRenderer::NoteDroppedTargets(usize count) noexcept {
    laneRenderer_.NoteDroppedTargets(count);
}

Result<void> LaneUiRenderer::DrawWindows(UiDrawBuffer& buffer) noexcept {
    lastDrawWaitMilliseconds_ = 0;
    if (buffer.Targets().IsEmpty()) {
        return Result<void>::Success();
    }

    // slot 확보 대기는 렌더 lane·GPU가 늦을 때의 시간이다 — 예산 측정이 UI CPU에서 뺀다(50.2절).
    const uint64 waitStart = platform::MonotonicNanoseconds();
    auto ticket = lane_.BeginFrame();
    lastDrawWaitMilliseconds_ = static_cast<double>(platform::MonotonicNanoseconds() - waitStart) *
                                LaneMillisecondsPerNanosecond;
    if (!ticket) {
        return Result<void>::Failure(ticket.Error());
    }

    const uint64 frameNumber = ticket.Value().FrameNumber();
    auto packet = RecordWindows(lane_.Arena(ticket.Value()), buffer);
    if (!packet) {
        lane_.AbandonFrame(Move(ticket.Value()));
        return Result<void>::Failure(packet.Error());
    }

    auto submitted = lane_.SubmitFrame(Move(ticket.Value()), Move(packet.Value()), &RenderUiFrame);
    if (!submitted) {
        if (ticket.Value().IsValid()) {
            lane_.AbandonFrame(Move(ticket.Value()));
        }

        return submitted;
    }

    ++framesSubmitted_;
    lastFrameNumber_ = frameNumber;
    return Result<void>::Success();
}

Result<uint64> LaneUiRenderer::RequestCapture(UiTextureId target) noexcept {
    const TextureEntry* entry = textures_.Find(target);
    if (!entry) {
        return Result<uint64>::Failure(ErrorCode::NotFound);
    }

    if (entry->desc.usage != UiTextureUsage::RenderTarget) {
        return Result<uint64>::Failure(ErrorCode::InvalidArgument);
    }

    const uint64 capture = ++nextCapture_;
    if (auto tracked = captures_.TryPushBack(capture); !tracked) {
        return Result<uint64>::Failure(tracked.Error());
    }

    auto posted = lane_.PostResource(UiCaptureTask{&laneRenderer_, capture, entry->handle,
                                                   entry->desc.width, entry->desc.height},
                                     &CaptureOnLane);
    if (!posted) {
        (void)captures_.TryRemoveAt(captures_.Size() - 1);
        return Result<uint64>::Failure(posted.Error());
    }

    return Result<uint64>::Success(capture);
}

Result<void> LaneUiRenderer::WaitCapture(uint64) noexcept {
    // 읽기 작업은 lane 작업 순서대로 처리되므로 지금 게시한 표지에 닿으면 결과가 보관되어 있다.
    return Flush();
}

Result<void> LaneUiRenderer::Flush() noexcept {
    auto marker = lane_.PostMarker();
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    return lane_.WaitMarker(marker.Value());
}

Result<void> LaneUiRenderer::TakeCapture(uint64 capture, Array<uint8>& rgba) noexcept {
    for (usize index = 0; index < captures_.Size(); ++index) {
        if (captures_[index] != capture) {
            continue;
        }

        auto taken = laneRenderer_.TakeCapture(capture, rgba);
        if (taken || taken.Error() != ErrorCode::NotReady) {
            (void)captures_.TryRemoveAtSwap(index);
        }

        return taken;
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

usize LaneUiRenderer::LiveTextures() const noexcept {
    return textures_.Size();
}

usize LaneUiRenderer::LiveWindowSurfaces() const noexcept {
    return windows_.Size();
}

uint64 LaneUiRenderer::FramesSubmitted() const noexcept {
    return framesSubmitted_;
}

} // namespace rocks::ui
