#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Error.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <Platform/Sync.h>
#include <RenderBase/RenderHandle.h>
#include <RenderData/RenderStreamSource.h>

namespace rocks::graphics {
class Device;
} // namespace rocks::graphics

namespace rocks::render {
class RenderLane;
class RenderLaneContext;
} // namespace rocks::render

namespace rocks::streaming {

namespace detail {
// 전송 하나의 기록과, 그것을 렌더 lane에 넘기는 작업 값이다(MipTransferQueue.cpp).
struct MipTransferState;
struct MipTransferJob;
} // namespace detail

// 진행 중인 mip 전송 하나를 가리킨다. 결과를 받은 뒤에는 듣지 않는다.
struct MipTransferHandle {
    SlotHandle slot;

    friend constexpr bool operator==(const MipTransferHandle&,
                                     const MipTransferHandle&) noexcept = default;
};

// mip 전송 하나의 입력이다. "mip 수 M"은 StreamingTextureDesc와 같이 가장 작은 mip부터 M개다.
struct MipTransferDesc {
    // 상주 mip 수를 바꿀 텍스처다. 전송이 끝나도 handle은 그대로이고, 가리키는 장치 텍스처만
    // 바뀐다.
    render::RenderHandle texture;
    // 모든 mip이 상주할 때의 설정이다(mip 수 N은 mipLevels). 새 장치 텍스처는 여기서 위쪽 mip을 뺀
    // 것이다. 색이나 블록 압축 형식의 Sampled 텍스처여야 한다.
    graphics::TextureDesc fullDesc;
    // 지금 상주하는 mip 수와 바꿀 mip 수다. target이 크면 올림, 작으면 내림이다.
    uint32 residentMips = 0;
    uint32 targetMips = 0;
    // 올릴 mip을 읽을 소스다(조각 번호 = N개 사슬의 mip 번호, 0이 가장 큰 mip). 내림이면 null이어도
    // 된다. Begin이 성공하면 큐는 전송이 끝날 때 OnRendererReleased를 한 번 부르고, 그때까지
    // 소스가 살아 있어야 한다. Begin이 실패하면 부르지 않는다.
    render::RenderStreamSource* source = nullptr;
    // 새 mip을 읽는 순서다. 렌더 lane에 넘기는 순서도 이것을 따른다(MipTransferLimits).
    render::RenderStreamPriority priority = render::RenderStreamPriority::Low;
    // 새 장치 텍스처가 차지할 바이트다(Device::TextureAllocationBytes). 만들 때까지 PromisedBytes에
    // 든다. 0이면 세지 않는다.
    uint64 textureBytes = 0;
};

// Update 한 번에 렌더 lane으로 넘기는 올림의 상한이다(Docs/Design/TextureStreaming 5.10.3절). 0이면
// 없다. 내림은 메모리를 돌려주는 일이라 세지 않는다. 상한보다 큰 전송도 한 번에 하나는 넘어간다.
struct MipTransferLimits {
    uint32 maxUploads = 0;
    // 새 mip의 바이트를 합친 것이다.
    uint64 maxUploadBytes = 0;

    friend constexpr bool operator==(const MipTransferLimits&,
                                     const MipTransferLimits&) noexcept = default;
};

// 끝난 전송 하나의 결과다.
struct MipTransferResult {
    MipTransferHandle transfer;
    render::RenderHandle texture;
    // 이제 상주하는 mip 수다. 실패하거나 취소되면 시작할 때의 값 그대로다.
    uint32 residentMips = 0;
    // 목표였던 mip 수다(ResidencyPlanner::ReportFailure에 준다).
    uint32 targetMips = 0;
    // None이면 바뀌었다. Cancelled는 취소, CorruptData는 읽은 데이터의 손상, NotFound는 소스에 그
    // mip이 없음, StaleHandle은 텍스처가 그 사이 회수됨이다. 그 밖은 IO나 장치의 오류다.
    ErrorCode error = ErrorCode::None;
    // 읽거나 넘기거나 새 텍스처를 채우다 메모리가 모자랐다(error는 OutOfMemory). 그 mip의 실패가
    // 아니므로 조금 뒤에 같은 요청을 다시 해도 된다.
    bool canRetry = false;
    // 장치가 새 텍스처를 만들지 못했다(error는 OutOfMemory, canRetry는 거짓). 비디오 메모리가
    // 모자란 것이라 다른 텍스처를 내린 뒤에 다시 해야 한다. liveBytes는 그때 스트리밍 텍스처가 쓰던
    // 바이트다(DeviceMemoryPressure::NoteFailure에 준다).
    bool isDeviceFull = false;
    uint64 liveBytes = 0;
};

// 진단 값이다.
struct MipTransferStats {
    // 결과를 아직 넘기지 않은 전송과, 그 가운데 읽기가 남은 전송의 수다.
    usize active = 0;
    usize reading = 0;
    // 진행 중인 전송이 쥔 staging의 바이트다.
    uint64 stagingBytes = 0;
    // PromisedBytes와 같다.
    uint64 promisedBytes = 0;
    // 지금까지 mip 수를 바꾼 전송의 수와, 그 가운데 올림의 수다.
    uint64 completed = 0;
    uint64 grown = 0;
    uint64 cancelled = 0;
    uint64 failed = 0;
    // 지금까지 읽어서 올린 mip의 바이트다.
    uint64 uploadedBytes = 0;
};

// staging 안에서 mip마다의 시작이 맞추는 정렬이다. D3D12는 시작이 이 정렬이고 행 간격도 맞으면
// 업로드 ring을 거치지 않고 staging에서 바로 복사한다(스펙 5.4절).
inline constexpr uint64 StagingMipAlignment = 512;

// 텍스처의 상주 mip 수를 바꾸는 전송을 진행한다(Docs/Design/TextureStreaming 5장). 올림은 새 mip을
// staging에 읽고, 렌더 lane 작업 하나가 새 장치 텍스처를 만들어 옛 mip을 복사하고 새 mip을 올린 뒤
// handle이 가리키는 텍스처를 바꾼다. 내림은 읽기가 없을 뿐 같다. 전송은 fence를 기다리는 단계가
// 없다. 다만 staging에서 바로 복사하지 못하는 작은 mip은 장치가 업로드 ring에 옮겨 올리므로, ring이
// 가득 찬 때에는 렌더 lane이 앞 업로드를 기다릴 수 있다(Device::UploadTextureFromStaging).
//
// 사용 예(게임 lane, 프레임마다):
//
//   for (const MipTransferRequest& request : planner.StreamIns()) {
//       auto begun = transfers.Begin(MakeTransfer(request));
//       if (begun) { continue; }
//       if (begun.Error() == ErrorCode::CapacityExceeded ||
//           begun.Error() == ErrorCode::OutOfMemory) { break; }        // 다음에 다시
//       planner.ReportFailure(request.texture, request.targetMips);    // 다시 해도 안 될 요청이다
//   }
//   transfers.Update(results);      // 읽기가 끝난 것을 렌더 lane에 넘기고 끝난 것을 받는다
//   for (const MipTransferResult& result : results) {
//       planner.SetResidency(..., result.residentMips, result.residentMips);
//       if (result.canRetry) {
//           // 메모리가 잠깐 모자랐다. 몇 프레임 쉬었다가 새 전송을 시작한다.
//       } else if (result.error != ErrorCode::None && result.error != ErrorCode::Cancelled) {
//           planner.ReportFailure(..., result.targetMips);
//       }
//   }
//
// 계약:
// - 모든 함수는 한 스레드(RenderLane을 시작한 게임 lane)에서 부른다. 읽기 완료는 아무 스레드에서
//   올 수 있다. 완료 callback은 표시만 하고, 렌더 lane 작업은 Update가 낸다: Inline 모드의 lane은
//   작업을 낸 스레드에서 돌기 때문이다.
// - 한 텍스처에 전송은 한 번에 하나다. 부른 쪽이 지킨다.
// - Begin이 성공한 전송마다 Update가 결과를 정확히 한 번 준다.
// - 올림을 렌더 lane에 넘기는 순서는 급한 것(Normal) 먼저, 그 안에서는 시작한 순서다. 상한
//   (SetLimits)에 걸린 것은 staging을 쥔 채 다음 Update를 기다린다.
// - 프레임의 기록이 그 텍스처의 lease를 쥐고 있으면 게시를 미루고 다음 Update가 다시 낸다. 그런
//   올림은 급하지 않은 것들의 맨 뒤로 간다. 상한이 하나일 때 뒤의 것을 막지 않게 한다.
// - 렌더 lane에 넘긴 복사는 프레임을 기다리지 않고 Update마다 한 번 제출한다. 창을 최소화해
//   프레임이 없는 동안에도 staging과 바꾼 옛 텍스처의 메모리가 돌아온다. staging이 모자라 시작하지
//   못했으면 넘길 것이 없어도 한 번 거두게 한다.
// - 취소는 요청이다. 읽기가 끝난 뒤에 정리하고, 렌더 lane 작업이 이미 시작했으면 성공으로 끝난다.
//
// 수명: lane, device, allocator는 큐보다 오래 산다. 결과를 넘기지 않은 전송이 남은 채 파괴하면
// Fatal이다. 끝낼 때는 이렇게 한다:
//
//   transfers.CancelAll();
//   transfers.WaitForReads();
//   transfers.Update(results);                       // 넘길 것이 있으면 넘긴다
//   lane.Drain(render::RenderDrainReason::Shutdown); // 넘긴 작업을 끝낸다
//   transfers.Update(results);
class ROCKS_TEXTURESTREAMING_API MipTransferQueue {
public:
    // allocator는 전송의 기록을 담는다. 할당과 해제는 게임 lane에서만 한다.
    MipTransferQueue(Allocator& allocator, render::RenderLane& lane,
                     graphics::Device& device) noexcept;
    ~MipTransferQueue() noexcept;

    MipTransferQueue(const MipTransferQueue&) = delete;
    MipTransferQueue& operator=(const MipTransferQueue&) = delete;

    // fullDesc의 텍스처가 가장 작은 mip부터 mips개만 가질 수 있는지다. BC 텍스처는 가장 큰 mip의
    // 폭과 높이가 블록의 배수일 때만 된다.
    static bool CanReside(const graphics::TextureDesc& fullDesc, uint32 mips) noexcept;

    // 전송을 시작한다. 올림이면 staging을 받아 읽기를 낸다. 읽기의 즉시 실패는 여기서 돌려주지
    // 않고 Update의 결과로 준다.
    // 오류(아무것도 시작하지 않는다): staging 예산이 찼으면 CapacityExceeded(앞의 전송이 끝난 뒤
    // 다시 부른다), mip 수가 틀리거나(같음, 0, N 초과) 올림에 source가 없거나 fullDesc가 위 규칙에
    // 맞지 않거나, BC 텍스처의 새 가장 큰 mip이 블록 크기의 배수가 아니거나, 새 mip 둘 이상의 합이
    // staging 예산보다 크면 InvalidArgument(다시 불러도 같다. 뒤의 것은 mip 수를 줄이면 된다),
    // 할당 실패 OutOfMemory. mip 하나가 예산보다 크면 다른 staging이 모두 돌아올 때까지
    // CapacityExceeded다.
    Result<MipTransferHandle> Begin(const MipTransferDesc& desc) noexcept;

    // 취소를 요청한다. 결과는 Update로 받는다. 끝난 전송과 죽은 핸들은 무시한다.
    void Cancel(MipTransferHandle transfer) noexcept;
    void CancelAll() noexcept;

    // 읽기가 끝난 전송을 렌더 lane에 넘기고, 끝난 전송의 결과를 results 뒤에 더한다. 프레임마다 한
    // 번 부른다. 오류: results의 할당 실패 OutOfMemory(받지 못한 결과는 다음 호출이 준다).
    Result<void> Update(Array<MipTransferResult>& results) noexcept;

    // 다음 Update부터 듣는다. 처음에는 상한이 없다.
    void SetLimits(const MipTransferLimits& limits) noexcept {
        limits_ = limits;
    }

    // 시작했지만 장치가 아직 만들지 않은 새 텍스처의 바이트다(MipTransferDesc::textureBytes의 합).
    // 장치가 텍스처를 만들어 자기 메모리에 센 뒤에 뺀다. 그래서 이것을 먼저 읽고
    // Device::QueryMemoryUsage를 나중에 읽으면, 막 만든 텍스처가 두 값 모두에서 빠지는 일이 없다.
    uint64 PromisedBytes() const noexcept;

    // 넘길 것이 없어도 다음 Update가 업로드를 한 번 제출하게 한다. 그리는 프레임이 없을 때, GPU가
    // 다 쓴 옛 텍스처의 메모리를 돌려받으려는 쪽이 부른다.
    void RequestReclaim() noexcept {
        wantsSubmit_ = true;
    }

    // 진행 중인 읽기가 모두 끝날 때까지 이 스레드를 막는다. 종료와, 상주를 기다려야 하는 도구만
    // 쓴다.
    void WaitForReads() noexcept;

    MipTransferStats Stats() const noexcept;
    // 결과를 아직 넘기지 않은 전송의 수다(Stats().active와 같다). 전송을 훑지 않는다.
    usize ActiveCount() const noexcept {
        return transfers_.Size();
    }

private:
    static void OnReadComplete(render::RenderStreamRead& read, ErrorCode error) noexcept;
    static void RunOnLane(render::RenderLaneContext& context, detail::MipTransferJob& job) noexcept;

    void IssueReads(detail::MipTransferState& transfer) noexcept;
    // 끝나지 않은 읽기의 취소를 소스에 요청한다(게임 lane, 잠금 밖).
    void CancelReads(detail::MipTransferState& transfer) noexcept;
    void RequestCancel(detail::MipTransferState& transfer) noexcept;
    // 읽기가 끝난 전송을 끝내거나 렌더 lane에 넘긴다. 넘겼으면 참이다.
    bool Advance(detail::MipTransferState& transfer) noexcept;
    // 렌더 lane에 넘기기만 하면 되는 올림인지다. 실패했거나 취소한 것은 아니다.
    bool IsUploadReady(const detail::MipTransferState& transfer) const noexcept;
    // 넘길 올림을 순서대로 상한까지 넘긴다.
    void PostUploads() noexcept;
    // staging을 놓고 결과를 적는다. 전송을 쥔 쪽(게임 lane이나 lane 작업)이 부른다.
    void Finish(detail::MipTransferState& transfer, ErrorCode error, bool canRetry) noexcept;

    Allocator& allocator_;
    render::RenderLane& lane_;
    graphics::Device& device_;
    // 전송마다의 단계, 남은 읽기 수, 오류, 취소 표시와 아래 합계를 지킨다. 전송의 나머지 칸은 그
    // 단계를 맡은 쪽만 만진다. transfers_의 모양은 게임 lane만 바꾼다.
    mutable platform::Mutex mutex_;
    platform::ConditionVariable readsChanged_;
    SlotArray<UniquePtr<detail::MipTransferState>> transfers_;
    MipTransferLimits limits_;
    // PostUploads가 쓴다. 자리는 전송을 시작할 때 잡으므로 넣는 일은 실패하지 않는다.
    Array<detail::MipTransferState*> ready_;
    // 다음 Update가 업로드를 제출할지다: 넘긴 전송이 기록한 복사가 있거나, staging이 모자라
    // 시작하지 못한 전송이 있었거나(제출의 완료 통지가 끝난 staging을 거둔다), RequestReclaim을
    // 불렀다. 제출 작업을 낼 때까지 남는다.
    bool wantsSubmit_ = false;
    // 아래는 잠금이 지킨다.
    uint64 nextOrder_ = 0;
    uint64 promisedBytes_ = 0;
    MipTransferStats totals_;
};

} // namespace rocks::streaming
