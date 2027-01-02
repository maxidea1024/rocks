#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Core/Function.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <RenderBase/RenderNotices.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>
#include <WorldIntegration/Rendering/RenderTargetPassSource.h>

namespace rocks {

// render target에 그리기를 끝내면 한 번 부르는 함수다(RenderTargetScene::DrawMaterial).
using RenderTargetDrawDone = Function<void(Result<void>)>;

// World 하나가 render target에 그리는 순서를 갖는다(Docs/Design/RenderTargetTexture 7.4절). 언제
// 보낼 수 있고, 다시 보내고, 끝났는지만 정한다. 대상과 머티리얼은 RenderTargetDrawing이 본다.
//
// 그리기는 두 번 하면 결과가 달라지므로 다음을 지킨다:
// - 번호가 커지는 순서로만 보낸다. 앞 요청이 기다리면 뒤 요청도 보내지 않는다.
// - NotReady(렌더러가 그리지 않았다)를 하나라도 받으면, 보낸 요청의 결과가 모두 올 때까지 아무것도
//   보내지 않는다. 다 오면 가장 작은 번호부터 다시 보낸다.
// - 통지를 잃은 요청은 다시 보내지 않는다. 그렸을 수 있다.
// - 올리기와 읽기(IsTransfer)는 packet에 싣지 않는다. 맨 앞에 왔을 때 NextTransfer로 꺼내 lane에
//   올리고, 그 뒤의 요청은 그다음에 보낸다(7.7절).
//
// 사용 예(RenderTargetDrawing):
//   (void)queue.Add(Move(entry));                       // 부른 때
//   if (queue.CanSend()) {                              // BuildFrame
//       for (RenderTargetDrawQueue::Entry& entry : queue.Entries()) {
//           if (entry.state == RenderTargetDrawQueue::State::Waiting) { queue.Load(entry); }
//       }
//   }
//   queue.Commit(accepted);
//   queue.Deliver(tag.number, tag.error, tag.isWritten); // 렌더러의 결과 통지
//   while (queue.TakeFinished(entry)) { entry.done(...); }
//
// 스레드: 게임 lane 전용이다.
class ROCKS_WORLDINTEGRATION_API RenderTargetDrawQueue {
public:
    // 끝나지 않은 요청 수의 상한이다.
    static constexpr uint32 Capacity = 1024;
    // packet 하나에 싣는 요청 수의 상한이다.
    static constexpr uint32 PacketCapacity = 256;

    enum class Kind : uint8 {
        // material을 그린다.
        Material,
        // color로 지운다.
        Clear,
        // copySource를 대상에 옮긴다.
        Copy,
        // passes가 그린다.
        Passes,
        // pixels를 대상에 올린다.
        Upload,
        // 대상을 읽는다. read가 요청의 번호다.
        Read
    };

    enum class State : uint8 {
        // 다음 packet을 기다린다.
        Waiting,
        // 만드는 중인 packet에 실었다(Commit 전).
        Loaded,
        // 렌더러가 받았다. 결과 통지를 기다린다.
        Sent,
        // 끝났다. TakeFinished를 기다린다.
        Finished
    };

    struct Entry {
        // NextNumber의 값이다.
        uint64 number = 0;
        State state = State::Waiting;
        Kind kind = Kind::Material;
        // 취소했다. done을 부르지 않는다.
        bool isCancelled = false;
        // 끝난 요청이 대상에 그렸거나, 그렸는지 알 수 없다(통지를 잃었다).
        bool mayBeWritten = false;
        // 끝난 요청의 결과다.
        ErrorCode error = ErrorCode::None;
        RenderTargetRef target;
        // 부른 때의 GPU 텍스처 번호다(RenderTargetWriteTarget::version). 대상을 아직 읽는
        // 중이었으면 0이고, 처음 준비된 때 정한다.
        uint64 targetVersion = 0;
        // 속한 묶음의 번호다(묶음 밖이면 0).
        uint64 group = 0;
        // 그릴 머티리얼이다. 런타임 머티리얼이면 부른 때의 값을 담은 사본이다.
        SceneMaterialRef material;
        // 부른 쪽이 준 머티리얼이다(로그용).
        SceneMaterialRef source;
        LinearColor color;
        // Passes가 그릴 것이다.
        UniquePtr<RenderTargetPassSource> passes;
        // Copy가 읽는 대상과 부른 때의 GPU 텍스처 번호다(targetVersion과 같은 뜻).
        RenderTargetRef copySource;
        uint64 copySourceVersion = 0;
        // Upload의 값이다.
        uint32 mipLevel = 0;
        graphics::TextureRegion2D region;
        uint64 rowPitch = 0;
        render::RenderBlob pixels;
        // Read의 번호다(TextureRenderCache::HoldRenderTargetRead).
        uint64 read = 0;
        // 부른 때의 장면 시간이다(초).
        float time = 0.0f;
        float realTime = 0.0f;
        float deltaTime = 0.0f;
        float realDeltaTime = 0.0f;
        RenderTargetDrawDone done;
    };

    explicit RenderTargetDrawQueue(Allocator& allocator) noexcept;

    RenderTargetDrawQueue(const RenderTargetDrawQueue&) = delete;
    RenderTargetDrawQueue& operator=(const RenderTargetDrawQueue&) = delete;

    // 프로세스에서 겹치지 않는 다음 번호다(1부터). lane 하나가 여러 World의 결과를 번호로 가른다.
    static uint64 NextNumber() noexcept;

    // 기다리는 요청을 끝에 더한다. number는 앞서 더한 것보다 커야 한다. 오류: 끝나지 않은 요청이
    // Capacity개면 CapacityExceeded, 할당 실패. 실패하면 entry는 그대로다.
    Result<void> Add(Entry&& entry) noexcept;
    // done을 부르지 않게 한다. 보내지 않은 요청이면 끝낸다(그리지 않는다). 보낸 요청은 결과가 올
    // 때까지 남는다. 모르는 번호면 거짓이다.
    bool Cancel(uint64 number) noexcept;

    // packet에 싣지 않는 종류인가다.
    static constexpr bool IsTransfer(Kind kind) noexcept {
        return kind == Kind::Upload || kind == Kind::Read;
    }

    // 지금 packet에 실어도 되는 요청이 있는가다. 앞에 IsTransfer인 요청이 있으면 거기까지만 싣는다.
    bool CanSend() const noexcept;
    // 앞선 요청이 모두 끝나 지금 lane에 올릴 올리기나 읽기다. 없으면 null이다.
    Entry* NextTransfer() noexcept;
    // group의 아직 보내지 않은 요청을 Cancelled로 끝낸다. dropsDone이면 보낸 요청의 done도 부르지
    // 않는다.
    void DropGroup(uint64 group, bool dropsDone) noexcept;
    // group의 남은 요청 수다(꺼내지 않은 끝난 요청도 센다).
    uint32 CountGroup(uint64 group) const noexcept;

    Span<Entry> Entries() noexcept {
        return entries_.View();
    }

    // 이번 packet에 실었다.
    static void Load(Entry& entry) noexcept;
    // lane에 올린 올리기나 읽기를 끝낸다.
    static void Complete(Entry& entry) noexcept;
    // 그리지 않고 끝낸다. error는 None이 아니다.
    static void Fail(Entry& entry, ErrorCode error) noexcept;
    // 실은 packet이 받아들여졌는지다. 아니면 다음 packet에 다시 싣는다.
    void Commit(bool accepted) noexcept;
    // 렌더러의 결과 하나를 받는다(RenderTargetDrawTag의 값). isWritten은 오류여도 대상이 바뀌었을
    // 수 있는가다. 이 World의 보낸 요청이 아니면 거짓이다.
    bool Deliver(uint64 number, ErrorCode error, bool isWritten) noexcept;
    // 보낸 요청의 통지를 잃었다. 그렸을 수 있는 채 Destroyed로 끝낸다.
    void LoseSent() noexcept;
    // 끝나지 않은 요청을 모두 끝낸다(연결을 떼거나 장치를 잃었다). 보낸 요청은 그렸을 수 있다.
    void FailAll(ErrorCode error) noexcept;
    // 끝난 요청 하나를 번호 순서로 꺼낸다. 없으면 거짓이다.
    bool TakeFinished(Entry& out) noexcept;

    // 끝나지 않은 요청 가운데 가장 작은 번호다(없으면 0).
    uint64 OldestLive() const noexcept;
    // OldestLive의 요청이다. 끝나지 않은 요청이 없으면 null이다.
    const Entry* OldestLiveEntry() const noexcept;
    // 끝나지 않은 요청 수다.
    uint32 LiveCount() const noexcept;

private:
    uint32 CountIn(State state) const noexcept;
    // 보낸 요청의 결과가 모두 왔으면 다시 보내기 시작한다.
    void ResumeIfSettled() noexcept;

    Array<Entry> entries_;
    // NotReady를 받아, 보낸 요청의 결과가 모두 오기를 기다린다.
    bool isHolding_ = false;
};

} // namespace rocks
