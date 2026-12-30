#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/BitArray.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <TextureStreaming/ResidencyTypes.h>
#include <TextureStreaming/StreamingTextureDesc.h>

namespace rocks {
class WorkerScheduler;
} // namespace rocks

namespace rocks::streaming {

namespace detail {

// "한 번도 보인 적이 없음"을 뜻하는 지난 프레임 수다.
inline constexpr uint32 NeverSeenFrames = NumericLimits<uint32>::Max();

// 계산이 보는 텍스처 하나의 사본과 결과다. ResidencyPlanner의 내부 표현이며 공개 API가 아니다.
struct PlannedTexture {
    StreamingTextureDesc desc;
    uint32 residentMips = 0;
    uint32 requestedMips = 0;
    uint32 failedMips = 0;
    uint32 failedOutMips = 0;
    TextureMemoryLimit memoryLimit;
    uint32 generation = 0;
    bool alive = false;

    // 사용 기록을 마지막으로 더한 계산의 번호다.
    uint64 usesAddedCycle = 0;

    // 여기부터는 계산이 쓰는 값이다. 앞의 두 크기는 거리로 잰 기록의 최댓값이고, 셋째는 크기를 정한
    // 기록(FixedSize)의 최댓값이다.
    double hiddenSize = 0.0;
    double visibleSize = 0.0;
    double fixedSize = 0.0;
    // 기록 가운데 가장 최근에 보인 것이 화면을 벗어난 뒤로 지난 프레임 수다.
    uint32 unseenFrames = NeverSeenFrames;
    // Unsized 기록만의 같은 값이다.
    uint32 unsizedUnseenFrames = NeverSeenFrames;
    uint32 useCount = 0;
    // Unsized가 아닌 기록이 있다.
    bool hasSizedUse = false;
    // 필요한 크기를 아직 모르는 기록이 있다. 둘째는 Unsized 기록이다.
    bool hasUnmeasuredUse = false;
    bool hasUnmeasuredUnsizedUse = false;
    // FullMips 기록이 있고, 그 가운데 보이는 것이 있다.
    bool needsAllMips = false;
    bool showsAllMips = false;
    // loadFully 기록이 있다.
    bool loadsFully = false;
    uint32 missingMips = 0;
    // 선택 mip까지, 전송의 실패는 빼지 않고 센 최대 mip 수다.
    uint32 reachableMips = 0;
    // 승인한 pin 가운데 가장 큰 요구다. 0이면 없다.
    uint32 pinnedMips = 0;
    bool forcedFull = false;
    // 보이는 쓰임이 있거나 새 기록의 크기를 아직 모른다. 거짓이면 아무도 보지 않는 텍스처다.
    bool isSeen = false;
    // 숨었든 보이든 이 텍스처를 바라는 크기가 있거나 아직 모른다. 거짓이면 아무도 쓰지 않는
    // 텍스처다.
    bool isWanted = false;
    // 이미 모은 기록을 지워서 기록을 다시 모아야 한다.
    bool usesStale = false;
    bool listed = false;
    uint32 resultGeneration = 0;
    TextureResidency result;
};

// 계산이 보는 사용 기록 하나의 사본이다.
struct PlannedUse {
    TextureUseDesc desc;
    StreamingTextureHandle texture;
    uint32 generation = 0;
    bool alive = false;
};

// 기록 하나가 요구하는 크기다. 모을 때 이것만 읽도록 PlannedUse와 나눈다. 관찰 지점이 없는 World의
// 기록은 앞 계산의 값을 그대로 쓰므로 계산 사이에 남는다.
struct UseDemand {
    static constexpr uint32 NoTexture = NumericLimits<uint32>::Max();

    // 숨은 것과 보이는 것으로 칠 때의 크기다. measured가 참일 때만 뜻이 있다.
    double hiddenSize = 0.0;
    double visibleSize = 0.0;
    // 화면을 벗어난 뒤로 지난 프레임 수다. 0이면 지금 보인다.
    uint32 unseenFrames = NeverSeenFrames;
    // 이 요구를 받을 텍스처의 자리다. 기록이나 텍스처가 없으면 NoTexture다.
    uint32 texture = NoTexture;
    // 값을 적은 기록의 generation과 종류다. 다르면 자리나 뜻이 바뀐 것이다.
    uint32 generation = 0;
    StreamingUseKind kind = StreamingUseKind::Distance;
    // 관찰 지점과 견준 적이 있다.
    bool measured = false;
    // 지금은 보이지 않는데 아직 보이는 것으로 친다.
    bool expiring = false;
    bool loadsFully = false;
};

// 화면 크기로 바꾼 관찰 지점이다.
struct PlannedViewpoint {
    Vector3<double> position;
    double screenSize = 0.0;
    double visibleBoost = 1.0;
    // 0보다 크면 거리 대신 쓴다.
    double fixedDistance = 0.0;
    uint32 world = 0;
    // 절두체의 평면이다. 비어 있으면 모든 것이 보인다.
    Span<const Plane<double>> planes;
};

} // namespace detail

// 텍스처마다 mip을 몇 개 상주시킬지 정한다(Docs/Design/TextureStreaming 4장). 필요한 크기를 구하고,
// 풀 예산에 맞춰 깎고, 바꿔야 할 텍스처의 전송 요청 목록을 만든다. 장치, World, 에셋 객체를 모른다.
//
// 계산은 여러 프레임에 나눠 한다:
//
//   planner.Begin(input);
//   ...프레임마다...
//   auto done = planner.Advance(&scheduler);
//   if (done && done.Value()) {
//       for (const auto& handle : planner.Cancellations()) { ...진행 중인 전송을 취소한다... }
//       for (const auto& request : planner.StreamOuts()) { ...먼저 내린다... }
//       for (const auto& request : planner.StreamIns()) { ...그다음 올린다... }
//   }
//
// 전송을 시작하거나 끝내면 SetResidency로 알린다. 전송이 실패하면 ReportFailure를 부른다. 요청의
// revision이 지금 텍스처의 판과 다르면 그 요청은 버린다.
//
// 계약:
// - 모든 함수는 한 스레드에서 부른다. Advance만 안에서 worker를 쓰며, 돌아오면 worker의 일도 끝나
// 있다.
// - Begin 뒤의 변경은 다음 Begin부터 듣는다. 삭제는 바로 듣는다: 지운 기록은 진행 중인 계산에서도
//   빠지고, 지운 텍스처는 요청 목록에서도 빠진다. 계산 도중에 기록을 더한 텍스처는 그 계산에서 더
//   내리지 않고(예산이 모자랄 때는 내린다), 상주 mip 수나 판을 바꾼 텍스처는 그 계산의 요청에
//   들지 않는다.
// - Begin의 입력이 같으면 framesPerUpdate와 worker 수가 달라도 결과가 같다.
// - 실패한 호출은 상태를 바꾸지 않는다.
class ROCKS_TEXTURESTREAMING_API ResidencyPlanner {
public:
    // Advance에 scheduler를 주려면 allocator가 여러 스레드의 해제를 지원해야 한다(ParallelFor의
    // scratch로도 쓴다). SystemAllocator는 지원한다.
    explicit ResidencyPlanner(Allocator& allocator) noexcept;
    ~ResidencyPlanner() noexcept;

    ResidencyPlanner(const ResidencyPlanner&) = delete;
    ResidencyPlanner& operator=(const ResidencyPlanner&) = delete;

    // ---- 설정 ----

    // 다음 Begin부터 쓸 설정이다. 풀, 여유분, 임시 상한, limitToDevice가 바뀌면 유효 예산도 다음
    // 계산에서 바로 새로 정한다. 값의 범위가 틀리면 InvalidArgument다.
    Result<void> SetSettings(const ResidencySettings& settings) noexcept;
    const ResidencySettings& Settings() const noexcept {
        return settings_;
    }

    // ---- 텍스처 ----

    // 텍스처를 등록한다. residentMips는 지금 상주하는 mip 수이며 상주 꼬리 이상, 전체 이하다.
    // desc나 residentMips가 틀리면 InvalidArgument, 메모리가 모자라면 OutOfMemory다.
    Result<StreamingTextureHandle> AddTexture(const StreamingTextureDesc& desc,
                                              uint32 residentMips) noexcept;

    // 텍스처의 값을 바꾼다. 오류는 AddTexture와 같고, 죽은 핸들은 StaleHandle이다. revision이
    // 바뀌면 전송 실패 기록을 지운다. 지금의 상주 mip 수나 진행 중인 전송의 목표가 새 범위 밖이면
    // InvalidArgument다. 그때는 ReplaceTexture를 쓴다.
    Result<void> UpdateTexture(StreamingTextureHandle texture,
                               const StreamingTextureDesc& desc) noexcept;

    // 텍스처의 내용을 새 판으로 바꾼다. 다시 가져와 mip 수가 달라졌을 때 쓴다. 핸들과 사용 기록은
    // 그대로이고, 상주 mip 수는 residentMips가 되며, 진행 중이던 전송과 전송 실패 기록은 잊는다. 옛
    // 전송의 취소는 부른 쪽이 한다. 오류는 AddTexture와 같고, 죽은 핸들은 StaleHandle, revision이
    // 전과 같으면 InvalidArgument다.
    Result<void> ReplaceTexture(StreamingTextureHandle texture, const StreamingTextureDesc& desc,
                                uint32 residentMips) noexcept;

    // 텍스처를 뺀다. 이 텍스처를 가리키던 사용 기록은 효과가 없어지며, 기록은 부른 쪽이 따로
    // 지운다.
    Result<void> RemoveTexture(StreamingTextureHandle texture) noexcept;

    // 지금 상주하는 mip 수와, 진행 중인 전송의 목표 mip 수를 적는다. 진행 중인 전송이 없으면 두
    // 값이 같다. 둘 다 상주 꼬리 이상, 전체 이하여야 한다.
    Result<void> SetResidency(StreamingTextureHandle texture, uint32 residentMips,
                              uint32 requestedMips) noexcept;

    // mips로 바꾸는 전송이 실패했다고 적는다. 더 작은 값이 이미 있으면 그대로 둔다.
    // - mips가 지금 상주 mip 수보다 크면 올림의 실패다. 그 뒤로 mips 이상을 요구하지 않는다.
    // - 작으면 내림의 실패다. 그 뒤로 mips 이상으로 내리는 요청을 내지 않는다. 더 작게 내리는
    //   요청은 낸다. 상주 mip 수가 바뀌면 잊는다.
    // mips가 상주 mip 수와 같거나, 상주 꼬리보다 작거나, 전체보다 크면 InvalidArgument다.
    Result<void> ReportFailure(StreamingTextureHandle texture, uint32 mips) noexcept;

    // 장치 메모리가 모자라 지금 할 수 없는 것을 적는다. 앞의 값을 대신한다. 실패 기록과 달리 부른
    // 쪽이 언제 풀지 정하고, ClearFailures가 지우지 않는다. maxMips가 0이 아니면 상주 꼬리 이상,
    // 전체 이하여야 한다. 틀리면 InvalidArgument다.
    Result<void> SetMemoryLimit(StreamingTextureHandle texture,
                                const TextureMemoryLimit& limit) noexcept;

    // 전송 실패 기록을 지워 다시 시도하게 한다. 장치를 다시 만든 뒤나 사용자가 다시 시도할 때
    // 부른다.
    Result<void> ClearFailures(StreamingTextureHandle texture) noexcept;
    void ClearAllFailures() noexcept;

    // ---- 사용 기록 ----

    // texture가 쓰이는 곳을 더한다. 값의 범위가 틀리면 InvalidArgument, 텍스처가 죽었으면
    // StaleHandle, 메모리가 모자라면 OutOfMemory다.
    Result<TextureUseHandle> AddUse(StreamingTextureHandle texture,
                                    const TextureUseDesc& desc) noexcept;
    // 기록의 값을 바꾼다. 텍스처가 먼저 지워진 기록에도 성공하지만 효과는 없다.
    Result<void> UpdateUse(TextureUseHandle use, const TextureUseDesc& desc) noexcept;
    Result<void> RemoveUse(TextureUseHandle use) noexcept;

    // ---- 계산 ----

    // 입력을 고정하고 새 계산을 시작한다. 진행 중이던 계산과 앞 계산의 요청 목록은 버린다. 버린
    // 계산이 아직 재지 않은 기록은 그 계산의 elapsedFrames를 세지 않으므로, 화면에서 벗어난 뒤의
    // 유예가 그만큼 길어진다. 계산이 끝난 뒤에 부르면 잃는 것이 없다. 관찰 지점의 값이 틀리거나
    // pin의 mips가 0이면 InvalidArgument, 메모리가 모자라면 OutOfMemory다. 지운 텍스처의 pin은
    // 오류가 아니다.
    Result<void> Begin(const ResidencyInput& input) noexcept;

    // 계산을 한 조각 나아간다. 마지막 조각이 끝나면 참을 돌려준다. framesPerUpdate번 부르면 끝난다.
    // scheduler가 있으면 사용 기록을 worker와 나눠 계산한다. 시작한 계산이 없으면 WrongContext다.
    Result<bool> Advance(WorkerScheduler* scheduler = nullptr) noexcept;

    // Begin 뒤로 아직 끝나지 않은 계산이 있는지다.
    bool IsRunning() const noexcept {
        return running_;
    }

    // ---- 결과 ----

    // 마지막으로 끝난 계산의 요청이다. 내림을 먼저 처리한다. 각각 우선순위의 내림차순이다. 다음
    // Begin, RemoveTexture를 부르면 무효가 된다.
    Span<const MipTransferRequest> StreamOuts() const noexcept {
        return streamOuts_.View();
    }
    Span<const MipTransferRequest> StreamIns() const noexcept {
        return streamIns_.View();
    }
    // 진행 중인 전송이 이제 맞지 않아 취소해야 하는 텍스처다. 취소가 끝나 SetResidency로 알리면
    // 다음 계산이 새 요청을 낸다.
    Span<const StreamingTextureHandle> Cancellations() const noexcept {
        return cancellations_.View();
    }

    // 마지막 Begin의 pins에 준 답이다. 순서가 같다. 계산이 끝난 뒤 다음 Begin까지 유효하다.
    Span<const ResidencyPinResult> PinResults() const noexcept {
        return pinResults_.View();
    }

    // 마지막으로 끝난 계산이 텍스처에 내린 결정이다. 아직 계산에 든 적이 없으면 NotFound, 죽은
    // 핸들은 StaleHandle이다.
    Result<TextureResidency> FindResidency(StreamingTextureHandle texture) const noexcept;
    const ResidencyStats& Stats() const noexcept {
        return stats_;
    }

private:
    static constexpr uint32 NoUse = NumericLimits<uint32>::Max();

    struct TextureRow {
        StreamingTextureDesc desc;
        uint32 residentMips = 0;
        uint32 requestedMips = 0;
        // 실패한 전송의 가장 작은 mip 수다. 0이면 없다.
        uint32 failedMips = 0;
        // 실패한 내림의 가장 작은 mip 수다. 0이면 없다.
        uint32 failedOutMips = 0;
        TextureMemoryLimit memoryLimit;
        uint32 useCount = 0;
        // 이 텍스처를 쓰는 기록 목록의 첫 자리다.
        uint32 firstUse = NoUse;
    };

    struct UseRow {
        TextureUseDesc desc;
        StreamingTextureHandle texture;
        // 같은 텍스처를 쓰는 기록을 잇는다.
        uint32 previousUse = NoUse;
        uint32 nextUse = NoUse;
    };

    TextureRow* FindTexture(StreamingTextureHandle texture) noexcept;
    Result<void> CheckTexture(const StreamingTextureDesc& desc, uint32 residentMips) const noexcept;
    void CopyChangedRows() noexcept;

    void MeasureUses(usize begin, usize end) noexcept;
    void AddDemand(detail::PlannedTexture& texture, const detail::UseDemand& demand) const noexcept;
    void GatherUses(usize begin, usize end) noexcept;
    void GatherAgain(usize textureIndex) noexcept;
    void PlanTextures() noexcept;
    void PlanTexture(detail::PlannedTexture& texture) const noexcept;
    void UpdateEffectiveBudget() noexcept;
    // 조금 는 몫 available이 충분히 이어졌으면 예산에 돌려준다.
    void GrowBudgetSlowly(uint64 available) noexcept;
    // pin이 쓸 자리를 정해 승인하고, 승인한 텍스처의 최소 mip을 올린다.
    void ApprovePins() noexcept;
    void ApplyPin(detail::PlannedTexture& texture) noexcept;
    void DistributeBudget() noexcept;
    // 바이트를 더 쓰지 않고 가질 수 있는 mip을 돌려준다.
    void RestoreFreeMips() noexcept;
    void BuildRequests() noexcept;
    bool IsUnchanged(usize textureIndex) const noexcept;

    SlotArray<TextureRow> textures_;
    SlotArray<UseRow> uses_;
    // 마지막 Begin 뒤로 바뀐 자리다.
    BitArray changedTextures_;
    BitArray changedUses_;

    // 자리 번호가 textures_·uses_와 같다.
    Array<detail::PlannedTexture> plannedTextures_;
    Array<detail::PlannedUse> plannedUses_;
    Array<detail::UseDemand> demands_;
    Array<detail::PlannedViewpoint> viewpoints_;
    // 관찰 지점들의 절두체 평면이다. viewpoints_가 가리킨다.
    Array<Plane<double>> frustumPlanes_;
    Array<uint32> order_;
    // 이번 계산의 pin과 그 답이다. pinOrder_는 pins_의 자리를 보는 차례로 늘어놓은 것이다.
    Array<ResidencyPin> pins_;
    Array<ResidencyPinResult> pinResults_;
    Array<uint32> pinOrder_;

    Array<MipTransferRequest> streamOuts_;
    Array<MipTransferRequest> streamIns_;
    Array<StreamingTextureHandle> cancellations_;

    ResidencySettings settings_;
    ResidencyStats stats_;

    // 진행 중인 계산의 고정 값이다.
    ResidencySettings cycleSettings_;
    usize cycleTextures_ = 0;
    usize cycleUses_ = 0;
    // 기록 가운데 텍스처에 이미 모은 수다.
    usize gatheredUses_ = 0;
    // Begin을 부른 횟수다.
    uint64 cycle_ = 0;
    uint64 nonStreamingBytes_ = 0;
    uint64 fixedBytes_ = 0;
    uint64 deviceBytes_ = UnknownDeviceBytes;
    uint64 shareLimitBytes_ = NumericLimits<uint64>::Max();
    uint32 elapsedFrames_ = 0;
    usize expiringUses_ = 0;
    uint32 nextStep_ = 0;
    bool running_ = false;

    // 스트리밍 텍스처 전체(계획과 고정)의 몫이다. 늘 때는 천천히 는다.
    uint64 streamingBudget_ = 0;
    // 돌려줄지 지켜보는 몫(지켜보는 동안의 최솟값)과 지켜본 프레임 수다. 없으면 0이고, 있으면
    // streamingBudget_보다 크다.
    uint64 growingBudget_ = 0;
    uint32 growingFrames_ = 0;
    // 계획이 나눌 예산이다. 위에서 고정분을 뺀 것이다.
    uint64 effectiveBudget_ = 0;
    // 몫을 마지막으로 정한 계산의 설정이다. 이 값이 바뀌면 몫을 바로 새로 정한다.
    uint64 budgetPoolBytes_ = 0;
    uint64 budgetMarginBytes_ = 0;
    uint64 budgetTemporaryBytes_ = 0;
    bool budgetLimitsToDevice_ = false;
    bool budgetKnown_ = false;
};

} // namespace rocks::streaming
