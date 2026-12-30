#pragma once

#include <Core/Function.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Graphics/Device.h>
#include <Meta/LaneTransfer.h>
#include <Platform/Thread.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderNotices.h>
#include <RenderBase/RenderSettings.h>
#include <Task/DedicatedLane.h>

// 렌더 lane이다(Docs/Design/RenderBase 5절 RB1, UE 렌더 스레드 대응). 전용 스레드 하나(CP1
// DedicatedLane)가 렌더 일을 직렬 FIFO로 처리하고, 게임 lane은 등록된 값 묶음(프레임 packet)과 렌더
// handle만 넘긴다. 게임 lane이 막히는 곳은 프레임 slot 확보뿐이다(결정 R3).
namespace rocks::render {

enum class RenderLaneMode : uint8 {
    // 전용 스레드가 렌더 작업을 처리한다. 장치 소유권을 그 스레드로 이관한다.
    Thread,
    // 게임 lane 스레드가 큐 순서대로 처리한다(헤드리스·시험). 장치 소유권은 옮기지 않는다. 작업
    // 순서와 장치 호출 열은 Thread 모드와 같다.
    Inline
};

// 전체 비우기(RenderLane::Drain)를 부른 이유다(5.3절). 계측에 남긴다. 일반 자원 해제는 Retire로
// 하고 비우기를 쓰지 않는다.
enum class RenderDrainReason : uint8 {
    Shutdown,
    DeviceRecreate,
    Test
};

inline constexpr uint32 RenderDrainReasonCount = 3;

// 프레임 slot 수의 범위다(계획 8.2절 in-flight 2–3).
inline constexpr uint32 MinFrameSlots = 2;
inline constexpr uint32 MaxFrameSlots = 3;
inline constexpr uint32 DefaultFrameSlots = 2;

// 메시지 펌프 hook이 있을 때 대기 중 펌프 간격이다(millisecond, UE 대기 루프와 같은 1 ms 단위).
// 완료 판정에 쓰지 않는다(완료는 이벤트로 깨운다).
inline constexpr uint32 FrameWaitPumpIntervalMs = 1;

// 대기 진단 상한의 기본값이다(UE 120초 hang 판정과 같다). 진단 전용이며 0이면 끈다.
inline constexpr uint32 DefaultHangTimeoutMs = 120000;

// 소프트웨어 장치(WARP, lavapipe)의 대기 진단 상한이다. CPU로 그리는 장면은 한 프레임이 몇 분씩
// 걸리기도 하므로 기본값으로는 느린 프레임과 멈춘 lane을 가르지 못한다.
inline constexpr uint32 SoftwareHangTimeoutMs = 1800000;

// 장치에 맞춘 대기 진단 상한이다. 소프트웨어 장치면 적어도 SoftwareHangTimeoutMs고, 0(끔)은
// 그대로 0이다. RenderLane::Start가 설정값에 적용한다.
constexpr uint32 HangTimeoutFor(uint32 requestedMs, bool software) noexcept {
    return software && requestedMs != 0 && requestedMs < SoftwareHangTimeoutMs
               ? SoftwareHangTimeoutMs
               : requestedMs;
}

// 막힌 lane의 위치를 로그에 남기기까지의 기본 대기 시간이다(RenderLaneConfig::stallReportMs).
inline constexpr uint32 DefaultStallReportMs = 2000;

class EngineRenderResources;
class RenderLane;
class RenderLaneContext;
class RenderLaneProcessor;

// 렌더 lane 작업 안에서만 쓰는 lane 쪽 문맥이다. 장치는 소유 스레드(렌더 lane) 전용 호출을 포함해
// 모두 쓸 수 있다. 문맥은 작업 호출 동안만 유효하며 저장하지 않는다.
class ROCKS_RENDERBASE_API RenderLaneContext {
public:
    graphics::Device& Device() const noexcept;

    RenderHandleTable& Handles() const noexcept;

    // RenderLaneConfig::processor다(없으면 nullptr). lane 쪽 객체이므로 작업 함수가 자기 타입으로
    // 바꿔 쓴다.
    RenderLaneProcessor* Processor() const noexcept;

    // 렌더 lane 자신이다. lane 작업 안에서 후속 작업을 게시할 때 쓴다(재진입 게시는 큐 맨 뒤에
    // 붙는다).
    RenderLane& Lane() const noexcept {
        return lane_;
    }

    // 게임 lane에 결과를 알린다.
    void Notify(const RenderNotice& notice) const noexcept;

    // 렌더 lane의 치명 오류를 기록한다. 다음 프레임 slot 확보가 이 오류로 실패하고 LaneFailed
    // 통지가 간다(5.6절).
    void ReportFailure(ErrorCode error) const noexcept;

protected:
    explicit RenderLaneContext(RenderLane& lane) noexcept : lane_(lane) {
    }

    RenderLane& lane_;
    friend class RenderLane;
};

// 프레임 packet 작업의 문맥이다.
class ROCKS_RENDERBASE_API RenderFrameContext : public RenderLaneContext {
public:
    // 게임 lane이 BeginFrame에서 받은 프레임 번호(1부터)다.
    uint64 FrameNumber() const noexcept {
        return frame_;
    }

    // 프레임 slot 번호다(0부터 slot 수 미만).
    uint32 SlotIndex() const noexcept {
        return slot_;
    }

    // 이 프레임 slot의 프레임 arena다(CP3). 게임 lane이 packet 목록을 담은 같은 arena이며, 렌더
    // lane은 그 프레임 작업 안에서 그래프 수명 객체(렌더 그래프 pass·접근 목록)를 더 할당할 수
    // 있다. 내용은 이 slot을 다시 확보할 때(그 프레임의 GPU 완료 뒤) 게임 lane이 Reset하므로,
    // 소멸자가 렌더 lane에서 돌아야 하는 객체는 프레임 작업 안에서 스스로 부순다(RenderGraph가
    // 그렇게 한다).
    FrameArena& Arena() const noexcept;

    // 게임 lane이 이 프레임에 담은 렌더 설정 snapshot이다(RenderLane::AttachSettings, 12절). 담지
    // 않았으면 빈 참조다. 렌더 lane은 설정을 이것으로만 읽는다.
    const RenderSettingsRef& Settings() const noexcept {
        return settings_;
    }

private:
    RenderFrameContext(RenderLane& lane, uint32 slot, uint64 frame,
                       const RenderSettingsRef& settings) noexcept
        : RenderLaneContext(lane), slot_(slot), frame_(frame), settings_(settings) {
    }

    uint32 slot_;
    uint64 frame_;
    const RenderSettingsRef& settings_;
    friend class RenderLane;
};

// 렌더 lane 쪽에만 사는 처리기다(예: Renderer를 감싼 객체). RenderLane이 lane 작업 안에서 부른다.
// 게임 lane은 이 객체를 만지지 않는다.
class RenderLaneProcessor {
public:
    // 장치 소유권이 lane으로 넘어온 뒤 lane에서 한 번 부른다(5.5절 시작 순서: 스왑체인 생성 →
    // 엔진 셰이더 집합 → 내장 자원 팩 생성·업로드). 반환 뒤 RenderLane이 그때까지의 제출 fence를
    // 기다린 다음 준비 완료(BuiltinReady)를 게시한다. 실패하면 프레임 slot 확보가 이 오류로
    // 실패한다.
    virtual Result<void> OnLaneStart(RenderLaneContext& context) noexcept {
        (void)context;
        return Result<void>::Success();
    }

    // 종료 때 lane에서 한 번 부른다(5.5절 종료 4·5단계: 엔진 셰이더 집합·내장 자원 Retire,
    // 파이프라인 캐시 비우기, 스왑체인 Retire). 반환 뒤 RenderLane이 회수 완료를 기다린다.
    virtual void OnLaneStop(RenderLaneContext& context) noexcept {
        (void)context;
    }

    // 이 처리기가 연 엔진 렌더 자원이다(없으면 null). 셰이더가 필요한 lane 작업(render target의 mip
    // 만들기 등)이 렌더 lane에서 부른다. EngineRenderResources를 가진 처리기는 그것을 돌려준다.
    virtual EngineRenderResources* EngineResources() noexcept {
        return nullptr;
    }

protected:
    ~RenderLaneProcessor() = default;
};

// 게임 lane이 slot 확보·handshake를 기다리는 동안 OS 메시지를 펌프하는 hook이다(5.3절). Engine과
// RenderBase는 창을 모르므로 실행 파일이 주입한다. pump는 기다리는 스레드(게임 lane)에서 불리며
// 렌더 lane API를 부르지 않는다(완료 통지 수거는 된다).
struct RenderLanePump {
    void (*pump)(void* context) noexcept = nullptr;
    void* context = nullptr;
};

struct RenderLaneConfig {
    RenderLaneMode mode = RenderLaneMode::Thread;
    // MinFrameSlots–MaxFrameSlots다.
    uint32 frameSlots = DefaultFrameSlots;
    // Thread 모드의 스레드 옵션이다. 이름이 비어 있으면 "RenderLane"이다.
    platform::ThreadOptions thread;
    RenderLanePump pump;
    // 프레임 slot마다 하나씩 만드는 프레임 arena 설정이다.
    FrameArenaConfig frameArena;
    // 대기 진단 상한이다(위 DefaultHangTimeoutMs). 넘으면 hang 계수를 올린다. 프레임 slot을
    // 기다리던 BeginFrame은 실패하고, 나머지 대기는 Error 로그를 남기고 끝까지 기다린다(뒤이어
    // lane이 읽던 것을 놓기 때문이다). 소프트웨어 장치면 HangTimeoutFor만큼 늘린다.
    // 시작 작업이 끝나기 전에는 Warning만 남기고 계속 기다린다(처음 실행은 셰이더를 컴파일한다).
    uint32 hangTimeoutMs = DefaultHangTimeoutMs;
    // 게임 lane이 이보다 오래 기다리면 lane 스레드가 서 있는 호출 위치를 로그에 남긴다(5.7절).
    // 0이면 남기지 않는다. 시작 작업을 기다리는 동안과 Inline 모드에서는 남기지 않는다.
    uint32 stallReportMs = DefaultStallReportMs;
    // lane 쪽 처리기다(선택). RenderLane보다 오래 살아야 한다.
    RenderLaneProcessor* processor = nullptr;
    // 시험용 lane 스레드 시작 경계다(DedicatedLaneConfig::launch).
    DedicatedLaneLauncher launch = nullptr;
    void* launchContext = nullptr;
};

// 렌더 lane 표지다(UE FRenderCommandFence 대응). PostMarker가 돌려주고, 표지 앞에 게시한 모든 lane
// 작업이 끝나면 도달한다.
struct LaneMarker {
    uint64 sequence = 0;
};

// 게임 lane이 확보한 프레임 slot이다. SubmitFrame으로 넘기거나 AbandonFrame으로 버린다. 이동
// 전용이다.
class ROCKS_RENDERBASE_API FrameTicket {
public:
    FrameTicket() noexcept = default;
    FrameTicket(FrameTicket&& other) noexcept;
    FrameTicket& operator=(FrameTicket&& other) noexcept;
    FrameTicket(const FrameTicket&) = delete;
    FrameTicket& operator=(const FrameTicket&) = delete;

    bool IsValid() const noexcept {
        return frame_ != 0;
    }

    uint64 FrameNumber() const noexcept {
        return frame_;
    }

    uint32 SlotIndex() const noexcept {
        return slot_;
    }

private:
    FrameTicket(uint32 slot, uint64 frame) noexcept : slot_(slot), frame_(frame) {
    }

    uint32 slot_ = 0;
    uint64 frame_ = 0;
    friend class RenderLane;
};

struct RenderLaneStats {
    uint64 framesSubmitted = 0;
    // lane 처리가 끝난 프레임 수다(lane 처리 완료 표지).
    uint64 framesProcessed = 0;
    // GPU까지 끝난 프레임 수다(GPU 완료 표지).
    uint64 framesCompleted = 0;
    // BeginFrame이 빈 slot이 없어 기다린 횟수다.
    uint64 slotWaits = 0;
    // 대기 중 메시지 펌프를 부른 횟수다.
    uint64 pumpCalls = 0;
    // 시작 작업이 끝난 뒤의 대기가 대기 진단 상한을 넘긴 횟수다. 계속 기다리는 대기는 두 배마다
    // 센다.
    uint64 hangReports = 0;
    // 시작 작업(OnLaneStart)을 기다리다 대기 진단 상한을 넘긴 횟수다. 실패가 아니며 계속 기다린다.
    uint64 startupWaitReports = 0;
    // 넘긴 뒤 GPU가 끝낼 때까지 SlowFrameNanoseconds를 넘긴 프레임 수다.
    uint64 slowFrames = 0;
    // 막힌 lane의 위치를 로그에 남긴 횟수다(stallReportMs).
    uint64 stallReports = 0;
    uint64 drains[RenderDrainReasonCount] = {};
    // Retire를 받았고 아직 GPU 완료·회수를 마치지 않은 handle 수다.
    uint64 retiresPending = 0;
    uint64 retiresCompleted = 0;
    // CloseResources가 본 남은 렌더 handle 수와 장치 회수 대기 수다(closure 진단).
    uint64 liveHandles = 0;
    uint64 devicePendingRetires = 0;
    // 게시한 lane 작업 수와 끝난 작업 수다(DedicatedLaneStats).
    uint64 tasksPosted = 0;
    uint64 tasksCompleted = 0;
    // 장치 소유권을 lane으로 넘긴 뒤 되돌려 받았다(Thread 모드 종료 확인).
    bool ownershipReturned = false;
    bool running = false;
};

// 렌더 lane 작업 함수다. 캡처가 없는 함수만 받는다(게임 주소를 캡처로 넘기지 못하게 한다).
template <class T>
using RenderLaneFunction = void (*)(RenderLaneContext& context, T& value) noexcept;

template <class T>
using RenderFrameFunction = void (*)(RenderFrameContext& context, T& packet) noexcept;

// 렌더 lane이다.
//
// 사용 예(게임 lane):
//   RenderLane lane(allocator, device);
//   RenderLaneConfig config;
//   config.processor = &sceneRenderer;            // lane 쪽 객체
//   config.pump = {&PumpWindow, &window};         // 창 스레드면 대기 중 메시지 펌프
//   lane.Start(config);                           // 장치 소유권을 lane으로 넘긴다
//   for (;;) {
//       auto ticket = lane.BeginFrame();          // 빈 slot이 없으면 가장 오래된 slot의 GPU 완료를
//       기다린다 if (!ticket) { break; }                   // 장치 손실·lane 실패 auto items =
//       lane.Arena(ticket.Value()).TryNewArray<RenderItem>(count);
//       ...                                       // World에서 추출해 arena에 담는다
//       lane.SubmitFrame(Move(ticket.Value()), ScenePacket{view, items.Value()}, &DrawScene);
//       lane.Notices().TakeAll(notices);          // 완료 통지 수거
//   }
//   lane.Shutdown();                              // 5.5절 종료 순서 전체(또는 단계별 함수)
//
// 작업 네 종류(5.2절): 프레임 packet(SubmitFrame), 장치 자원 생성·갱신(PostResource)·Retire, 표면
// 작업(PostSurface·PostSurfaceAndWait), lane 표지(PostMarker). 값은 LaneTransferable만 받는다.
//
// 스레드:
// - Start·BeginFrame·Arena·SubmitFrame·AbandonFrame·대기 함수·종료 단계 함수는 Start를 부른
//   스레드(게임 lane) 전용이다. 다른 스레드는 WrongThread다.
// - ReserveHandle·PostResource·Retire·PostSurface·PostMarker·IsReached·Stats·Notices는 어느
//   스레드에서나 부를 수 있다(렌더 lane 작업 안 포함).
// - 장치는 Start 뒤로 렌더 lane이 소유한다(Thread 모드). 게임 lane은 스레드 안전 fence API만 쓴다.
//
// 수명: allocator·device·processor는 RenderLane보다 오래 산다. 실행 중(Start 뒤 Stop 전)에 파괴하면
// Fatal이다. 장치 파괴는 Stop(소유권 반납) 뒤 게임 lane이 한다.
class ROCKS_RENDERBASE_API RenderLane {
public:
    RenderLane(Allocator& allocator, graphics::Device& device) noexcept;
    ~RenderLane() noexcept;

    RenderLane(const RenderLane&) = delete;
    RenderLane& operator=(const RenderLane&) = delete;

    // lane을 시작한다(5.5절 시작 순서). Thread 모드는 스레드를 만들고 장치 소유권을 넘긴 뒤,
    // lane에서 소유권 획득 → processor.OnLaneStart → 제출 fence 대기 → 준비 완료 게시를 실행한다.
    // 이 함수는 그 완료를 기다리지 않는다(WaitReady나 첫 BeginFrame이 기다린다). 실패: 이미 시작
    // Busy, 잘못된 설정 InvalidArgument, 호출 스레드가 장치 소유자가 아니면 WrongThread, lane 시작
    // 실패는 그 오류다. 실패하면 아무것도 바꾸지 않는다.
    Result<void> Start(const RenderLaneConfig& config) noexcept;

    // 장치의 한도와 기능이다. 장치를 만들 때 정해져 바뀌지 않는다. 어느 스레드에서나 읽는다.
    const graphics::DeviceCaps& Caps() const noexcept {
        return device_.Caps();
    }

    // 시작 작업이 끝날 때까지 기다린다(펌프하며, 게임 lane 전용). 시작 작업은 엔진 셰이더를
    // 컴파일할 수 있으므로 대기 진단 상한(hangTimeoutMs)을 넘겨도 Warning만 남긴다. 시작한 뒤
    // 처리기가 열렸는지 확인하고 첫 화면을 만드는 호스트가 부른다. 이미 끝났으면 바로 돌아온다.
    // 실패: 시작 전·종료 뒤 ShuttingDown, 시작(OnLaneStart) 실패·장치 손실(Destroyed)·lane 실패는
    // 그 오류, 다른 스레드 WrongThread.
    //
    //   lane.Start(config);
    //   if (auto ready = lane.WaitReady(); !ready) { ... } // 처리기가 원인을 로그에 남겼다
    Result<void> WaitReady() noexcept;

    // --- 프레임(게임 lane) ---

    // 다음 프레임 slot을 확보한다. 빈 slot이 없으면 가장 오래된 slot의 GPU 완료를 기다린다(펌프
    // hook이 있으면 메시지를 펌프하며). 확보한 slot의 프레임 arena는 비워져 있다. 실패: 시작
    // 전·종료 단계 ShuttingDown, 이전 ticket을 아직 넘기지 않음 Busy, 시작(OnLaneStart) 실패·장치
    // 손실 (Destroyed)·lane 실패는 그 오류, 대기 진단 상한 초과 DependencyFailed(첫 프레임이 시작
    // 작업을 기다리는 시간은 세지 않는다).
    Result<FrameTicket> BeginFrame() noexcept;

    // ticket slot의 프레임 arena다. 프레임 packet의 가변 길이 목록을 여기에 둔다. 렌더 lane이 그
    // 프레임을 처리할 때까지 유효하다. ticket이 유효하지 않으면 Fatal이다.
    FrameArena& Arena(const FrameTicket& ticket) noexcept;

    // ticket 프레임에 렌더 설정 snapshot을 담는다(12절, ConfigSystem 5.3절). 렌더 lane은 그 프레임
    // 작업 안에서 RenderFrameContext::Settings로 읽는다. snapshot은 이 slot이 다음에 다시 확보될
    // 때(또는 Stop 때) 놓이므로 그 프레임의 GPU 완료 뒤까지 산다. 다시 부르면 바꾼다. ticket이
    // 유효하지 않으면 Fatal이다(Arena와 같다).
    void AttachSettings(const FrameTicket& ticket, RenderSettingsRef settings) noexcept;

    // 프레임 packet을 렌더 lane에 넘긴다. lane이 render(context, packet)를 부르고, 그 안의 장치
    // 제출 fence가 이 slot의 GPU 완료 표지가 된다. 성공하면 ticket을 소비한다. 실패: 잘못된 ticket·
    // 빈 함수 InvalidArgument, 게임 lane 밖 WrongThread, 종료 단계 ShuttingDown, Development 전달
    // 검사 InvalidArgument, 게시 실패는 그 오류(ticket은 그대로 남아 AbandonFrame할 수 있다).
    // packet은 진입하자마자 옮겨 가므로 모든 반환 경로에서 소비되고(실패하면 이 호출 안에서
    // 파괴된다), 성공하면 lane이 render 직후 — slot을 돌려주기(lane 처리 완료 표지) 전에 —
    // 파괴한다(Docs/Design/RenderBase 5.3절 "프레임 packet 수명": packet이 가리키는 프레임 arena는
    // 그 뒤 게임 lane이 비운다).
    template <LaneTransferable T>
    Result<void> SubmitFrame(FrameTicket&& ticket, T&& packet,
                             RenderFrameFunction<T> render) noexcept;

    // 확보한 slot을 쓰지 않고 돌려준다.
    void AbandonFrame(FrameTicket&& ticket) noexcept;

    // --- 자원·표면·표지(어느 스레드에서나) ---

    // 렌더 handle을 예약한다(5.4절). 장치 자원은 PostResource 작업이 만들어 잇는다.
    Result<RenderHandle> ReserveHandle(RenderResourceKind kind) noexcept;

    // 장치 자원 생성·갱신 작업을 게시한다. 실패: 종료 뒤 ShuttingDown, 전달 검사·빈 함수
    // InvalidArgument, 게시 실패는 그 오류다. value는 실패해도 소비된다.
    template <LaneTransferable T>
    Result<void> PostResource(T&& value, RenderLaneFunction<T> run) noexcept;

    // 렌더 handle을 회수한다(6.2절 Retire). lane이 새 사용을 막고, 이어진 장치 자원을 장치 Retire로
    // 넘긴 뒤 그 시점까지의 제출 fence가 끝나면 장치에서 해제하고 ResourceRetired를 통지한다. 실패:
    // 모르는 handle StaleHandle, 게시 실패는 그 오류다(이미 Retire한 handle의 중복 요청은 lane이
    // 무시한다).
    Result<void> Retire(RenderHandle handle) noexcept;

    // 프레임 slot 수(설정 frameSlots — Start 전에는 기본값)다. 렌더러 GPU Scene 격리 길이가 이
    // 값이다 (Docs/Design/Renderer 22.7·22.9.2절).
    uint32 FrameSlots() const noexcept {
        return config_.frameSlots;
    }

    // GPU가 아직 끝내지 않은 프레임을 몇 개까지 두는가다. Start가 frameSlots로 맞춘다. 게임 lane
    // 전용이다.
    uint32 FramesInFlight() const noexcept {
        return framesInFlight_;
    }

    // 그 상한을 실행 중에 바꾼다(5.3절). 다음 BeginFrame부터 적용된다. 크면 CPU가 늦은 프레임에도
    // GPU가 일할 것이 남고, 작으면 입력이 화면에 빨리 나온다. slot 수와 GPU 자원은 바뀌지 않으므로
    // 바꿀 호스트는 큰 쪽의 slot 수로 시작한다. 실패: MinFrameSlots–FrameSlots() 밖
    // InvalidArgument, 시작 전·종료 뒤 ShuttingDown, 다른 스레드 WrongThread.
    //
    //   config.frameSlots = render::MaxFrameSlots;
    //   lane.Start(config);
    //   lane.SetFramesInFlight(2);
    Result<void> SetFramesInFlight(uint32 count) noexcept;

    // 장치 자원 내용 갱신 작업이다(6.2절 "갱신", GX8 업로드 ring). lane이 handle의 장치 자원에
    // 업로드를 기록하고, 다음 제출 앞에서 실행된다. 같은 프레임 안의 갱신 순서는 lane FIFO가
    // 지킨다. Ready가 아닌 handle이면 그 갱신은 버리고 LaneFailed 통지를 하지
    // 않는다(ResourceFailed가 이미 갔거나 Retire 중이다). 실패: 모르는 handle StaleHandle, 게시
    // 실패는 그 오류다.
    Result<void> UpdateBuffer(RenderHandle buffer, uint64 offset, RenderBlob&& data) noexcept;
    Result<void> UpdateTexture(RenderHandle texture, uint32 mipLevel, RenderBlob&& pixels) noexcept;

    // 2D 텍스처 mip 하나의 사각형만 바꾸는 갱신 작업이다(6.2절 개정 85 — 지형 편집 붓). pixels는
    // 사각형 왼쪽 위 블록 행부터 sourceRowPitch 간격의 블록 행이다(꽉 찬 행이면 행 byte).
    // lane이 Device::UpdateTextureRegion을 부른다 — 규칙 위반(InvalidArgument)은 UpdateTexture처럼
    // 그 갱신만 버린다. Ready가 아닌 handle·FIFO 순서·실패는 UpdateTexture와 같다.
    // 사용 예:
    //   lane.UpdateTextureRegion(heightmap, 0, graphics::TextureRegion2D{0, 0, 32, 32}, 32 * 4,
    //                            Move(blob));
    Result<void> UpdateTextureRegion(RenderHandle texture, uint32 mipLevel,
                                     const graphics::TextureRegion2D& region, uint64 sourceRowPitch,
                                     RenderBlob&& pixels) noexcept;

    // 앞서 게시한 자원 작업이 쌓은 업로드를 프레임을 기다리지 않고 제출하고, GPU가 그것을 끝내면
    // 장치가 staging과 회수 대기 자원을 거두게 한다. 프레임 없이 업로드를 이어 가는 쪽이 부른다:
    // 창을 최소화해 프레임이 없으면 아무도 제출하지 않아 그 메모리가 돌아오지 않는다. 쌓인 것이
    // 없으면 거두기만 한다. 제출 실패는 lane 실패로 남는다(Failure). Inline 모드에서는 GPU가 끝난
    // 뒤의 거두기를 다음 lane 작업이 한다. 실패: 게시 실패는 그 오류다.
    // 사용 예:
    //   (void)lane.PostResource(Move(upload), &UploadOnLane);
    //   (void)lane.SubmitUploads();
    Result<void> SubmitUploads() noexcept;

    // 렌더 타깃 텍스처의 비동기 readback을 요청하고 번호를 돌려준다(GX8). lane이 지금까지의 그리기
    // 뒤에 복사를 제출하고, 그 fence가 끝나면 결과를 보관하고 ReadbackReady 통지(frame = 번호)를
    // 보낸다. 게임 lane은 TakeReadback으로 결과를 가져간다. 통지에 오류가 있으면 가져갈 결과가
    // 없다. 실패: 모르는 handle StaleHandle, 게시 실패는 그 오류다.
    Result<uint64> RequestReadback(RenderHandle texture) noexcept {
        return RequestReadback(texture, 0);
    }

    // 위와 같고 ReadbackReady 통지의 value에 tag를 싣는다(Docs/Design/Renderer 49.4절 SP-RN2a —
    // 렌더 lane 쪽이 요청한 readback을 게임 lane이 종류로 가려낸다). 렌더 lane 작업 안에서 부르면
    // 복사는 지금 작업(프레임 제출 포함) 뒤에 실행된다(재진입 게시는 큐 맨 뒤).
    //
    // 사용 예(렌더 lane 처리기 — 렌더러가 export한 결과 텍스처):
    //   auto readback = context.Lane().RequestReadback(texture, EditorPickReadbackTag);
    //
    // mipLevel과 layer는 읽을 이미지 한 장이다(Device::RequestReadback과 같다 — 배열의 층, cube의
    // 면, 3D의 깊이 면). 범위 밖이면 통지의 오류가 InvalidArgument다.
    Result<uint64> RequestReadback(RenderHandle texture, uint64 tag, uint32 mipLevel = 0,
                                   uint32 layer = 0) noexcept;

    // 가져가지 않을 readback을 놓는다. 끝난 결과는 바로 버리고, 아직 끝나지 않았으면 끝나는 대로
    // 장치 쪽 버퍼를 놓고 결과를 버린다. 놓은 번호는 TakeReadback이 NotFound로 답하고
    // ReadbackReady 통지도 보내지 않는다(이미 나간 통지는 거두지 않는다). 모르는 번호는 무시한다.
    // 어느 스레드에서나 부를 수 있다.
    // 사용 예:
    //   lane.CancelReadback(pending.readback);   // 요청한 저장소가 없어진다
    void CancelReadback(uint64 readback) noexcept;

    // GPU 복사 없이 이미 만든 결과를 readback으로 게시한다(RenderBase 개정 92 — 렌더 lane이 결과를
    // CPU에서 만들 때: Docs/Design/Renderer 49.4절 SP-RN2a 거부 결과). 번호를 잡고 결과를 보관한 뒤
    // 바로 ReadbackReady 통지(frame = 번호, value = tag, 오류 없음)를 보낸다. 게임 lane은
    // RequestReadback 결과와 똑같이 TakeReadback으로 가져간다. 실패: 할당 실패(결과는 버리고,
    // 기다리는 쪽이 알도록 같은 tag에 그 오류를 실은 통지를 보낸다).
    //
    // 사용 예(렌더 lane 처리기):
    //   auto blob = RenderBlob::TryCopy(allocator, Span<const uint8>(bytes.Data(), bytes.Size()));
    //   auto posted = context.Lane().PostReadbackResult(Move(blob.Value()), EditorPickReadbackTag);
    Result<uint64> PostReadbackResult(RenderBlob&& result, uint64 tag) noexcept;

    // 끝난 readback 결과를 가져간다(한 번). 실패: 아직 없거나 모르는 번호 NotFound.
    Result<RenderBlob> TakeReadback(uint64 readback) noexcept;

    // 이 번호의 결과를 기다리고 있거나 가져갈 수 있다. false면 실패했거나, 이미 가져갔거나, 놓은
    // 번호라 앞으로도 결과가 오지 않는다. 통지를 읽지 않는 쪽이 TakeReadback의 NotFound 뒤에 불러
    // 끝나지 않을 결과를 기다리지 않는다. 어느 스레드에서나 부를 수 있다.
    // 사용 예:
    //   auto blob = lane.TakeReadback(id);
    //   if (!blob && !lane.HasReadback(id)) { ... }   // 실패했다
    bool HasReadback(uint64 readback) const noexcept;

    // 표면 작업(스왑체인 생성·resize·파괴, 표면 소실·재생성)을 게시한다. 장치 소유권 이관 중에
    // 게시해도 lane이 소유권을 얻은 뒤에 실행된다.
    template <LaneTransferable T>
    Result<void> PostSurface(T&& value, RenderLaneFunction<T> run) noexcept;

    // 표면 소실 handshake다(5.3절 예외 1: Android surface 반납). 표면 작업을 게시하고 lane이 그것을
    // 마칠 때까지 게임 lane이 기다린다(펌프하며). 게임 lane 전용이다.
    template <LaneTransferable T>
    Result<void> PostSurfaceAndWait(T&& value, RenderLaneFunction<T> run) noexcept;

    // lane 표지를 게시한다.
    Result<LaneMarker> PostMarker() noexcept;

    bool IsReached(LaneMarker marker) const noexcept;

    // 표지에 도달할 때까지 기다린다(펌프하며, 게임 lane 전용). 성공하면 표지 앞의 작업은 모두
    // 끝났으므로 그 작업이 읽던 것을 놓아도 된다. 그래서 대기 진단 상한을 넘겨도 실패하지 않고
    // Error 로그를 남기며 끝까지 기다린다. 실패: 다른 스레드 WrongThread.
    Result<void> WaitMarker(LaneMarker marker) noexcept;

    // 전체 비우기다(5.3절 예외 2: 종료·장치 재생성·시험 전용). 지금까지 게시한 lane 작업을 모두
    // 끝낼 때까지 기다리고 이유를 계측에 남긴다. 게임 lane 전용이다. 상한 규칙은 WaitMarker와 같다.
    Result<void> Drain(RenderDrainReason reason) noexcept;

    RenderNotices& Notices() noexcept {
        return notices_;
    }

    RenderHandleTable& Handles() noexcept {
        return handles_;
    }

    // 렌더 lane 작업 안이면 true다(Inline 모드 포함, DedicatedLane::IsExecutingTask).
    bool IsExecutingLaneTask() const noexcept;

    // 기록된 lane 실패다(장치 손실이면 Destroyed). 없으면 None이다.
    ErrorCode Failure() const noexcept;

    // 프레임을 제출하지 않는 호스트도 장치 손실을 확인할 수 있다. 스레드 안전.
    bool IsDeviceLost() const noexcept;

    // 시작 작업(OnLaneStart·fence)이 끝나 준비 완료(BuiltinReady)를 게시했는지다.
    bool IsReady() const noexcept;

    RenderLaneStats Stats() const noexcept;

    // --- 종료 단계(5.5절, 게임 lane 전용, CP6 hook이 차례로 부른다) ---
    //
    // 단계가 끝날 때마다 호출자가 lane이 읽던 것을 놓는다. 그래서 대기 진단 상한을 넘겨도 실패하지
    // 않고 Error 로그를 남기며 끝까지 기다린다.

    // 1단계: 새 프레임 packet을 막는다. 이후 BeginFrame은 ShuttingDown이다.
    void BlockFrames() noexcept;

    // 2단계: 모든 프레임 slot의 lane 처리와 GPU 완료를 기다린다(펌프하며). 실패는 lane 실패(장치
    // 손실 등)나 다른 스레드(WrongThread)다. lane 실패일 때도 낸 프레임은 모두 끝나 있다.
    Result<void> WaitFramesIdle() noexcept;

    // 3단계(반복): 게시된 Retire를 모두 lane에서 처리하고 그 GPU 완료·회수를 기다린다. 지난
    // 호출 뒤에 끝난 Retire 수를 돌려준다(이 호출 전에 lane이 먼저 끝낸 것도 센다). 호출자는 최종
    // GC와 이 함수를 반환값과 GC 회수가 모두 0이 될 때까지 반복한다(closure).
    Result<uint64> DrainRetires() noexcept;

    // 4·5단계와 closure 확인: processor.OnLaneStop(내장 자원·스왑체인 Retire), 장치 WaitIdle·회수를
    // lane에서 실행하고, 남은 렌더 handle 0·Retire 대기 0·장치 회수 대기 0을 확인한다. 남은 것이
    // 있으면 Busy다(뒤 단계는 호출자가 계속 부른다).
    Result<void> CloseResources() noexcept;

    // 6·7단계: lane Drain(남은 작업 0 확인) → 장치 소유권을 게임 lane으로 반납 → lane Join. 남은
    // 작업이 있었으면 Busy를 돌려주되 lane은 닫는다.
    Result<void> Stop() noexcept;

    // 위 단계를 차례로 모두 실행한다. 실패한 단계가 있어도 뒤 단계를 건너뛰지 않고 첫 오류를
    // 돌려준다. 시작 전이면 성공이다.
    Result<void> Shutdown() noexcept;

private:
    struct CompletionWait;
    struct ReadbackWait;

    // lane이 보관하는 readback 진행·결과다(readbackGate_ 보호).
    struct ReadbackEntry {
        uint64 id = 0;
        graphics::ReadbackHandle device;
        uint64 bytes = 0;
        RenderHandle texture;
        // ReadbackReady 통지의 value다(RequestReadback tag — 기본 0).
        uint64 tag = 0;
        RenderBlob result;
        bool ready = false;
        // CancelReadback이 놓았다. lane이 끝낼 때 결과를 버린다.
        bool cancelled = false;
    };
    friend class RenderLaneContext;
    friend class RenderFrameContext;

    // 대기가 진단 상한을 넘겼을 때 하는 일이다.
    enum class HangPolicy : uint8 {
        // DependencyFailed로 끝낸다. 실패해도 호출자가 아무것도 놓지 않는 대기만 쓴다.
        Fail,
        // Error 로그를 남기고 계속 기다린다.
        KeepWaiting
    };

    enum class SlotPhase : uint8 {
        // 비어 있다(GPU 완료 표지까지 끝났다).
        Free,
        // 게임 lane이 확보해 packet을 만드는 중이다.
        Recording,
        // 렌더 lane 큐에 있다.
        Queued,
        // lane 처리 완료 표지가 켜졌고 GPU 완료를 기다린다.
        Processed
    };

    enum class InboxKind : uint8 {
        FrameCompleted,
        RetireCompleted,
        ReadbackCompleted,
        // SubmitUploads의 제출이 끝났다.
        UploadsCompleted
    };

    // fence 완료 통지가 lane에 넘기는 항목이다.
    struct InboxItem {
        InboxKind kind = InboxKind::FrameCompleted;
        ErrorCode error = ErrorCode::None;
        uint32 slot = 0;
        uint64 frame = 0;
        RenderHandle handle;
    };

    struct SlotRecord {
        SlotPhase phase = SlotPhase::Free;
        uint64 frame = 0;
        ErrorCode error = ErrorCode::None;
        // 넘긴 때, lane이 그리기를 시작한 때, 그리기를 마친 때다(느린 프레임 진단).
        uint64 submittedAt = 0;
        uint64 startedAt = 0;
        uint64 finishedAt = 0;
    };

    // slot마다 하나인 fence 통지 문맥이다(통지가 끝나야 그 slot이 다시 비므로 겹치지 않는다).
    struct SlotFenceContext {
        RenderLane* lane = nullptr;
        uint32 slot = 0;
        uint64 frame = 0;
    };

    template <class Body>
    Result<void> PostLaneTask(Body&& body) noexcept;

    bool IsGameThread() const noexcept;
    void RecordFailure(ErrorCode error) noexcept;
    // 펌프하며 ready()(gate_ 안에서 부른다)가 참이 될 때까지 기다린다. Inline 모드면 기다리는 동안
    // fence 완료 통지를 lane 작업으로 처리한다. hangTimeoutMs를 넘으면 시작 작업이 끝나기
    // 전에는 Warning을 남기고 다시 재고, 끝난 뒤에는 hang 계수를 올리고 policy를 따른다.
    // 게임 lane 전용이다.
    template <class Ready>
    Result<void> WaitUntil(HangPolicy policy, Ready&& ready) noexcept;
    // 쌓인 fence 완료 통지를 처리한다: 장치 회수 → 렌더 통지 게시. 장치를 가진 실행 흐름에서만
    // 한다.
    void ProcessInbox() noexcept;
    void PushInbox(const InboxItem& item) noexcept;
    void RunStartup() noexcept;
    // lane 스레드가 서 있는 호출 위치를 로그에 남기게 한다. 읽기는 stallWriter_가 한다: lane이
    // 드라이버 안에 서 있으면 그 위치를 읽는 스레드도 함께 멈출 수 있다. 게임 lane이 gate_를 쥐지
    // 않고 부른다.
    void ReportStall(uint64 waitedMs) noexcept;
    static void WriteStall(void* lane) noexcept;
    // SubmitFrame이 게시 전에 slot을 Queued로 바꾼다(Inline 모드는 게시 안에서 처리까지 끝난다).
    bool BeginSubmit(uint32 slot, uint64 frame) noexcept;
    void CancelSubmit(uint32 slot) noexcept;
    void StartFrame(uint32 slot) noexcept;
    void FinishFrame(uint32 slot, uint64 frame, graphics::GpuFencePoint before) noexcept;
    void RunRetire(RenderHandle handle) noexcept;
    // 장치 Retire와 GPU 완료 통지 등록이다(RunRetire와 미룬 Retire가 함께 쓴다).
    void RetireOnDevice(RenderHandle handle,
                        const RenderHandleTable::RetiredResource& retired) noexcept;
    // 지금까지의 제출이 GPU에서 끝나면 kind의 항목을 통지함에 넣는다.
    void NotifyWhenComplete(InboxKind kind, RenderHandle handle) noexcept;
    // lease가 남아 미뤘던 Retire 가운데 마지막 lease가 풀린 것을 장치로 넘긴다(lane 작업 끝).
    void FinishDeferredRetires() noexcept;
    void RunReadback(uint64 id, RenderHandle texture, uint32 mipLevel, uint32 layer) noexcept;
    void FinishReadback(uint64 id, ErrorCode error) noexcept;
    void RemoveReadback(uint64 id) noexcept;
    bool IsReadbackCancelled(uint64 id) const noexcept;
    // GPU가 끝낸 프레임의 timestamp 결과를 장치에서 꺼내 GpuTimestamp 통지로 넣는다(lane 작업).
    void PublishTimestamps() noexcept;
    static void OnReadbackFence(ErrorCode result, void* context) noexcept;
    static void OnSlotFence(ErrorCode result, void* context) noexcept;
    static void OnCompletionFence(ErrorCode result, void* context) noexcept;

    Allocator& allocator_;
    graphics::Device& device_;
    DedicatedLane lane_;
    RenderHandleTable handles_;
    RenderNotices notices_;
    RenderLaneConfig config_;
    char threadName_[platform::MaxThreadNameBytes + 1] = {};
    uint64 gameThread_ = 0;
    // 게임 lane만 읽고 쓴다.
    uint32 framesInFlight_ = DefaultFrameSlots;
    // lane 스레드의 번호다(gate_ 보호). Inline 모드와 시작 작업 전에는 0이다.
    uint64 laneThread_ = 0;
    // stallWriter_가 읽는 값이다. 게임 lane이 그 스레드가 돌지 않을 때만 쓴다.
    struct StallRecord {
        uint64 thread = 0;
        uint64 frame = 0;
        uint64 waitedMs = 0;
    };

    StallRecord stall_;
    platform::Thread stallWriter_;
    UniquePtr<FrameArena> arenas_[MaxFrameSlots];
    // slot마다 담긴 렌더 설정 snapshot이다. 게임 lane이 Recording 중에 쓰고 slot을 다시 확보할 때
    // 놓는다. 렌더 lane은 그 프레임 작업 안에서만 읽는다(게시가 순서를 정한다).
    RenderSettingsRef settings_[MaxFrameSlots];
    SlotFenceContext slotFence_[MaxFrameSlots];
    // readback 보관함이다. lane이 채우고 게임 lane이 가져간다.
    mutable platform::Mutex readbackGate_;
    Array<ReadbackEntry> readbacks_;
    uint64 nextReadback_ = 1;
    // fence 완료 통지가 넣고 lane 작업이 처리한다. inboxGate_가 보호한다(gate_보다 먼저 잡지
    // 않는다).
    platform::Mutex inboxGate_;
    Array<InboxItem> inbox_;
    bool wakePending_ = false;
    // 아래는 gate_가 보호한다.
    mutable platform::Mutex gate_;
    mutable platform::ConditionVariable changed_;
    SlotRecord slots_[MaxFrameSlots];
    uint64 nextFrame_ = 1;
    uint64 markerPosted_ = 0;
    uint64 markerReached_ = 0;
    // 등록했지만 아직 끝나지 않은 장치 fence 통지 수다. Stop은 0이 될 때까지 기다린다.
    uint64 outstandingNotifies_ = 0;
    usize closeDevicePending_ = 0;
    // 지난 DrainRetires가 돌려준 뒤의 retiresCompleted다.
    uint64 retiresDrained_ = 0;
    RenderLaneStats stats_;
    ErrorCode failure_ = ErrorCode::None;
    ErrorCode startupError_ = ErrorCode::None;
    ErrorCode closeError_ = ErrorCode::None;
    bool running_ = false;
    bool startupDone_ = false;
    bool ready_ = false;
    bool framesBlocked_ = false;
    bool ticketOut_ = false;
    // 아래는 lane 실행 흐름(또는 lane이 없을 때 게임 lane)만 쓴다.
    bool ownershipMoved_ = false;
    bool laneOwnsDevice_ = false;
};

template <class Body>
Result<void> RenderLane::PostLaneTask(Body&& body) noexcept {
    auto task = Function<void()>::TryCreate(allocator_, Forward<Body>(body));
    if (!task) {
        return Result<void>::Failure(task.Error());
    }

    return lane_.Post(Move(task.Value()));
}

template <LaneTransferable T>
Result<void> RenderLane::SubmitFrame(FrameTicket&& ticket, T&& packet,
                                     RenderFrameFunction<T> render) noexcept {
    // 모든 반환 경로에서 packet을 소비한다(5.3절 "프레임 packet 수명").
    Optional<T> held(Move(packet));
    auto checked = CheckLaneTransfer<T>();
    if (!checked || render == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    const uint32 slot = ticket.slot_;
    const uint64 frame = ticket.frame_;
    {
        platform::LockGuard lock(gate_);
        if (framesBlocked_) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }
    }

    if (!ticket.IsValid() || !BeginSubmit(slot, frame)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto posted = PostLaneTask([this, slot, frame, render, value = Move(held)]() mutable noexcept {
        ProcessInbox();
        StartFrame(slot);
        const graphics::GpuFencePoint before = device_.LastSubmittedFence();
        RenderFrameContext context(*this, slot, frame, settings_[slot]);
        render(context, *value);
        // slot을 돌려주기 전에 packet을 부순다(그 뒤 게임 lane이 프레임 arena를 비운다). 소멸자가
        // 요청한 Retire도 이 프레임의 지연 Retire로 처리한다.
        value.Reset();
        FinishDeferredRetires();
        FinishFrame(slot, frame, before);
    });
    if (!posted) {
        CancelSubmit(slot);
        return posted;
    }

    ticket.frame_ = 0;
    return Result<void>::Success();
}

template <LaneTransferable T>
Result<void> RenderLane::PostResource(T&& value, RenderLaneFunction<T> run) noexcept {
    auto checked = CheckLaneTransfer<T>();
    if (!checked || run == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return PostLaneTask([this, run, held = Move(value)]() mutable noexcept {
        ProcessInbox();
        RenderLaneContext context(*this);
        run(context, held);
        FinishDeferredRetires();
    });
}

template <LaneTransferable T>
Result<void> RenderLane::PostSurface(T&& value, RenderLaneFunction<T> run) noexcept {
    return PostResource(Move(value), run);
}

template <LaneTransferable T>
Result<void> RenderLane::PostSurfaceAndWait(T&& value, RenderLaneFunction<T> run) noexcept {
    if (!IsGameThread()) {
        return Result<void>::Failure(ErrorCode::WrongThread);
    }

    auto posted = PostSurface(Move(value), run);
    if (!posted) {
        return posted;
    }

    auto marker = PostMarker();
    if (!marker) {
        return Result<void>::Failure(marker.Error());
    }

    return WaitMarker(marker.Value());
}

} // namespace rocks::render
