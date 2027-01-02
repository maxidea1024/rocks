#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelStore.h>
#include <Plume/PlumeChannelVisibility.h>

namespace rocks {

// 쓰기 요청의 쓴 자리 표지 가짓수다(12.14.5절 PUD584). 표지는 0부터 이 값보다 작은 수이고 뜻은
// 부르는 쪽(EnginePlume — tick 단계·프레임 밖)이 정한다.
inline constexpr uint32 PlumeChannelSourceCount = 8;

// 소비 한 번의 결과다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md
// 12.14.5절).
// - gameFirst·gameCount: 이번에 game 저장소에 붙은 원소 범위(구독 알림 — UE NotifySubscribers).
// - requests: 붙인 요청 수.
// - outOfMemory: 할당에 실패해 그 요청부터 남겼다(다음 소비에 다시 한다).
// - sourceElements: 붙인 원소 수를 쓴 자리 표지마다 센 것(늦은 쓰기 판정 — PUD584).
// - pendingElements: 남은 요청의 원소 수(실패 뒤 쌓임 알림).
struct PlumeChannelConsumed {
    usize gameFirst = 0;
    usize gameCount = 0;
    usize requests = 0;
    bool outOfMemory = false;
    usize sourceElements[PlumeChannelSourceCount] = {};
    usize pendingElements = 0;
};

// 효과 채널 자료 한 덩어리다(12.14.5절 — UE FNiagaraDataChannelData). 처리기가 쥔다. 저장소는
// 셋이다: game(게임 코드가 읽음), cpu(CPU 효과 포트가 읽음 — 게임 저장 그대로, PUD572), gpu(GPU로
// 보낼 것 — PU11c2까지는 모으기만). game·cpu는 지금·이전 프레임 두 벌이다.
//
// 쓰기는 요청 목록에 쌓이고(쓴 차례, 같은 가시성이 잇달면 한 요청 — PUD573) 소비(Consume)에서
// 저장소로 간다. generation은 소비·프레임 시작마다 오른다(쓰는 사람이 낡은 요청에 쓰지 않게 —
// PUD581).
//
// 사용 예:
//   PlumeChannelData data(allocator, layout);
//   auto write = data.TryBeginWrite(2, PlumeChannelVisibility::All);
//   double* x = reinterpret_cast<double*>(data.PendingElement(write.Value(), slot, 0));
//   PlumeChannelConsumed consumed = data.Consume();
//
// 스레드: World 게임 스레드 전용이다.
class ROCKS_PLUME_API PlumeChannelData {
public:
    // 쓰기 하나가 얻은 자리다.
    struct WriteSpan {
        usize request = 0;
        usize first = 0;
        usize count = 0;
        uint64 generation = 0;
    };

    PlumeChannelData(Allocator& allocator, SharedPtr<const PlumeChannelLayout> layout) noexcept;

    PlumeChannelData(const PlumeChannelData&) = delete;
    PlumeChannelData& operator=(const PlumeChannelData&) = delete;

    const PlumeChannelLayout& Layout() const noexcept;
    const SharedPtr<const PlumeChannelLayout>& LayoutRef() const noexcept;

    // 프레임을 연다: game·cpu의 지금을 이전으로 돌리고(keepPrevious 거짓이면 이전도 비운다) gpu를
    // 비우고 generation을 올린다. 소비하지 않은 요청은 남는다(그 프레임 첫 소비에 들어간다).
    void BeginFrame(bool keepPrevious) noexcept;

    // 가시성 visibility·쓴 자리 표지 source로 0으로 채운 원소 count개를 요청 목록 끝에 잡는다.
    // 마지막 요청과 가시성·표지가 모두 같으면 그 요청에 붙인다. 오류(바꾸지 않는다): count 0·가시성
    // None이나 범위 밖·source ≥ PlumeChannelSourceCount는 InvalidArgument, OutOfMemory·Overflow.
    Result<WriteSpan> TryBeginWrite(usize count, PlumeChannelVisibility visibility,
                                    uint32 source = 0) noexcept;

    // from의 앞 count 원소를 가시성 visibility·표지 source 요청으로 붙인다(TryBeginWrite 뒤 원소를
    // 모두 옮긴 것과 같다 — 효과 쓰기 포트의 publish, Docs/Design/Plume/12-GameplayIntegration/
    // 12.15-Pu11c1ChannelPorts.ko.md 12.15.4절). count 0은 아무것도 하지 않고 성공이다. 오류(바꾸지
    // 않는다): from layout이 이 자료 layout과 다름·count > from 원소 수·가시성·표지는
    // TryBeginWrite와 같이 InvalidArgument, OutOfMemory·Overflow.
    Result<void> TryAppendStore(const PlumeChannelStore& from, usize count,
                                PlumeChannelVisibility visibility, uint32 source = 0) noexcept;

    // 쓰기 자리가 아직 쓸 수 있는가(그 뒤 소비·프레임 시작이 없었다).
    bool IsCurrent(const WriteSpan& span) const noexcept;

    // 쓰기 자리 원소 index(0 ≤ index < span.count)의 변수 slot 첫 byte다. 전제: IsCurrent(span).
    uint8* PendingElement(const WriteSpan& span, PlumeChannelSlot slot, usize index) noexcept;

    // 요청을 쓴 차례로 game·cpu·gpu에 붙이고 붙인 요청을 지운다. 할당에 실패하면 그 요청부터 남기고
    // outOfMemory를 세운다(요청을 반쯤 붙이지 않는다). 요청이 없어도, 실패해도 generation은 오른다
    // (남은 요청의 번호가 당겨지므로 그 자리는 낡는다).
    PlumeChannelConsumed Consume() noexcept;

    // 소비하지 않은 요청이 있는가.
    bool HasPending() const noexcept;
    // 소비하지 않은 원소 수다(자산 새 판으로 자료를 버릴 때 알린다 — 12.14.8절).
    usize PendingElementCount() const noexcept;

    const PlumeChannelStore& Game(bool previousFrame) const noexcept;
    const PlumeChannelStore& Cpu(bool previousFrame) const noexcept;
    const PlumeChannelStore& Gpu() const noexcept;
    uint64 Generation() const noexcept;

private:
    struct Request {
        Request(Allocator& allocator, SharedPtr<const PlumeChannelLayout> layout) noexcept
            : elements(allocator, Move(layout)) {
        }

        PlumeChannelVisibility visibility = PlumeChannelVisibility::None;
        uint32 source = 0;
        PlumeChannelStore elements;
    };

    Allocator* allocator_;
    SharedPtr<const PlumeChannelLayout> layout_;
    PlumeChannelStore game_;
    PlumeChannelStore gamePrevious_;
    PlumeChannelStore cpu_;
    PlumeChannelStore cpuPrevious_;
    PlumeChannelStore gpu_;
    Array<Request> pending_;
    uint64 generation_ = 1;
};

} // namespace rocks
