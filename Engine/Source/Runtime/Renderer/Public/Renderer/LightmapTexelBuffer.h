#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <RenderBase/RenderHandle.h>
#include <RenderGraph/GraphTypes.h>

namespace rocks::render {

class RenderGraph;
class RenderHandleTable;
class RenderLightmapTexelTable;

// 장면 하나의 라이트맵 texel 상태 버퍼다(Docs/Design/Renderer 42.5g절). 보기 모드 LightmapTexels의
// view가 있는 프레임에만 쓰고, 테이블의 판이 바뀌었을 때만 새로 올린다.
//
// 스레드: 렌더 lane 전용이다.
//
// 사용 예(프레임마다 — RendererGpu가 부른다):
//   auto marks = buffer.Record(graph, handles, table, isTexelViewUsed, retired);
//   parameters->lightmapTexelMarks.view = marks.Value();
class ROCKS_RENDERER_API LightmapTexelBuffer {
public:
    LightmapTexelBuffer() noexcept = default;
    LightmapTexelBuffer(const LightmapTexelBuffer&) = delete;
    LightmapTexelBuffer& operator=(const LightmapTexelBuffer&) = delete;

    // 이번 그래프에서 읽을 view를 준다. isUsed가 거짓이거나 목록이 비면 칸이 없는 테이블(낱말
    // 0)이다. 올리기를 기록한 그래프가 실패하면 다음 Record가 다시 올린다. 놓을 handle을 retired에
    // 붙인다. 오류: 그래프 오류, 할당 실패.
    Result<GraphBufferView> Record(RenderGraph& graph, const RenderHandleTable& handles,
                                   const RenderLightmapTexelTable& table, bool isUsed,
                                   Array<RenderHandle>& retired) noexcept;

    // 버퍼를 놓는다(장면을 없앨 때).
    void Release(Array<RenderHandle>& retired) noexcept;

    // 올린 판이다(시험). 0이면 버퍼가 없다.
    uint64 UploadedRevision() const noexcept {
        return revision_;
    }

private:
    RenderHandle buffer_;
    uint64 revision_ = 0;
};

} // namespace rocks::render
