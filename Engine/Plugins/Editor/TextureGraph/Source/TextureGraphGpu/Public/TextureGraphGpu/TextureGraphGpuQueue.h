#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <TextureGraphTools/TextureGraphProgram.h>
#include <TextureGraphTools/TextureImage.h>

// 게임 lane(편집기의 UI 스레드)이 렌더 lane에 텍스처 그래프의 계산을 맡긴다
// (Docs/Design/TextureGraph.ko.md 6.4절).
//
// 사용 예:
//   TextureGraphGpuQueue queue(allocator, lane);
//   auto id = queue.Submit(Move(program));
//   ... 프레임마다 ...
//   auto done = queue.Poll(id.Value(), image);
//   if (!done) { CPU로 계산한다 }          // 실패했다
//   else if (done.Value()) { image를 쓴다 } // 끝났다. 아니면 다음 프레임에 다시 묻는다
//
// 스레드: 만들기, 모든 함수, 소멸은 렌더 lane을 시작한 스레드에서 한다.
// 수명: allocator와 lane은 이 값보다 오래 산다. allocator는 여러 스레드의 할당을 지원해야 한다.
namespace rocks::render {

class RenderLane;

} // namespace rocks::render

namespace rocks::texturegraph {

struct TextureGraphGpuState;

class ROCKS_TEXTUREGRAPHGPU_API TextureGraphGpuQueue {
public:
    TextureGraphGpuQueue(Allocator& allocator, render::RenderLane& lane) noexcept;
    // 맡긴 것을 버리고 장치의 텍스처를 돌려준다. 기다리지 않는다.
    ~TextureGraphGpuQueue() noexcept;

    TextureGraphGpuQueue(const TextureGraphGpuQueue&) = delete;
    TextureGraphGpuQueue& operator=(const TextureGraphGpuQueue&) = delete;

    // 거짓이면 이 장치에는 셰이더가 없어 늘 실패하므로 CPU로 계산한다. 처음 한 번은 맡겨 봐야
    // 안다.
    bool IsSupported() const noexcept;

    // program을 맡기고 번호(0이 아니다)를 돌려준다. 오류: 실행할 것이 없으면 InvalidArgument,
    // IsSupported가 거짓이면 Unsupported, 게시와 할당의 오류.
    Result<uint64> Submit(TextureGraphProgram&& program) noexcept;

    // 끝났으면 결과를 out에 옮기고 참이다. 아직이면 거짓이다. 참이거나 실패하면 id는 끝난다. 오류:
    // 모르는 번호 NotFound, 셰이더를 아직 준비하지 못했으면 NotReady,
    // TextureGraphGpuRunner::Submit의 오류.
    Result<bool> Poll(uint64 id, TextureImage& out) noexcept;

    // 결과를 받지 않는다. 모르는 번호는 무시한다.
    void Cancel(uint64 id) noexcept;

    // 맡기고 끝날 때까지 기다린다(내보내기와 시험). 오류는 Submit, Poll과 같다.
    Result<void> RunAndWait(TextureGraphProgram&& program, TextureImage& out) noexcept;

private:
    Allocator& allocator_;
    render::RenderLane& lane_;
    // 렌더 lane과 함께 쥔다. 처음 맡길 때 만든다.
    SharedPtr<TextureGraphGpuState> state_;
    uint64 lastId_ = 0;
};

} // namespace rocks::texturegraph
