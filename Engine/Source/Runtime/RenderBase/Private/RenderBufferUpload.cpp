#include <RenderBase/RenderBufferUpload.h>

#include <Core/Diagnostics/Log.h>
#include <TraceCapture/TraceCpuScope.h>

namespace rocks::render {

namespace {

inline constexpr LogCategory LogRenderBufferUpload{"RenderBase.BufferUpload"};

} // namespace

void CreateRenderBufferOnLane(RenderLaneContext& context, RenderBufferUpload& upload) noexcept {
    ROCKS_TRACE_CPU_SCOPE("RenderLane.CreateRenderBuffer");
    auto created = context.Device().CreateBuffer(upload.desc, upload.bytes.View());
    upload.bytes = RenderBlob();
    RenderNotice notice;
    notice.handle = upload.handle;
    if (!created) {
        Log::Error(LogRenderBufferUpload,
                   "A render buffer of {Bytes} bytes could not be created: {Error}",
                   upload.desc.size, ErrorCodeName(created.Error()));
        if (!context.Handles().MarkFailed(upload.handle, created.Error())) {
            return;
        }

        notice.kind = RenderNoticeKind::ResourceFailed;
        notice.error = created.Error();
        context.Notify(notice);
        return;
    }

    if (!context.Handles().BindBuffer(upload.handle, created.Value())) {
        // Retire가 먼저 왔다(handle이 이미 회수 중) — 만든 버퍼를 놓고 통지하지 않는다.
        context.Device().Retire(created.Value());
        return;
    }

    notice.kind = RenderNoticeKind::ResourceReady;
    context.Notify(notice);
}

} // namespace rocks::render
