#pragma once

#include <Graphics/Device.h>
#include <Meta/LaneTransfer.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>

// 렌더 버퍼 업로드다(Docs/Design/Renderer 23.7절 RS0b4a — 쿠킹 메시 덩어리 등 초기 byte가 있는
// 장치 버퍼). 게임 lane이 handle을 예약하고 byte를 RenderBlob으로 복사해 PostResource로 넘긴다.
//
// 사용 예(게임 lane):
//   auto handle = lane.ReserveHandle(RenderResourceKind::Buffer);
//   RenderBufferUpload upload;
//   upload.handle = handle.Value();
//   upload.desc = {bytes.Size(), graphics::BufferUsage::Vertex | graphics::BufferUsage::Index};
//   upload.bytes = Move(RenderBlob::TryCopy(allocator, bytes).Value());
//   lane.PostResource(Move(upload), &CreateRenderBufferOnLane);
//
// 스레드: CreateRenderBufferOnLane은 렌더 lane 작업이다.
namespace rocks::render {

// 버퍼 하나의 업로드다(byte는 작업이 끝나면 놓인다 — RenderBlob 할당자는 다른 스레드의 해제를
// 허용해야 한다).
struct RenderBufferUpload {
    RenderHandle handle;
    graphics::BufferDesc desc;
    RenderBlob bytes;
};

// 렌더 lane 작업이다: 장치 버퍼를 만들어 upload.handle에 잇고 ResourceReady를 통지한다. 생성이
// 실패하면 handle을 Failed로 두고 ResourceFailed(오류)를 통지한다(Error 로그). handle이 이미
// Retire됐으면 만든 버퍼를 장치에 Retire하고 통지하지 않는다(쿠킹 텍스처 작업과 같은 규칙).
ROCKS_RENDERBASE_API void CreateRenderBufferOnLane(RenderLaneContext& context,
                                                   RenderBufferUpload& upload) noexcept;

} // namespace rocks::render

ROCKS_LANE_TRANSFERABLE(rocks::render::RenderBufferUpload);
