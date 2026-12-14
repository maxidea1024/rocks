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

// 메시 정점·index 버퍼에 더하는 용도와 크기 규칙이다(Docs/Design/Renderer 36.2절 VC2 —
// VoxelConeTracing voxel화와 GPU skinning이 compute에서 raw view로 읽는다). raw view는 크기가 4
// byte 배수여야 하므로 끝을 0으로 채워 MeshBufferSize로 올린다(그리기는 index 범위만 읽어 채운
// byte를 보지 않는다).
inline constexpr graphics::BufferUsage MeshBufferReadUsage =
    graphics::BufferUsage::ShaderRead | graphics::BufferUsage::Raw;
inline constexpr uint64 MeshBufferAlignment = 4;

constexpr uint64 MeshBufferSize(uint64 bytes) noexcept {
    return (bytes + MeshBufferAlignment - 1) & ~(MeshBufferAlignment - 1);
}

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
