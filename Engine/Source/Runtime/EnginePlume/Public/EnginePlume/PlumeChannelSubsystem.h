#pragma once

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/AssetVersionWatch.h>
#include <Core/Containers/Array.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Core/TypeKey.h>
#include <EnginePlume/PlumeChannelAccess.h>
#include <EnginePlume/PlumeChannelAccessContext.h>
#include <EnginePlume/PlumeChannelPortTarget.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumeChannelHandlerKind.h>
#include <Plume/PlumeChannelLayout.h>
#include <Plume/PlumeChannelStore.h>
#include <Plume/PlumeChannelVisibility.h>
#include <Plume/PlumeChannelWritePhase.h>
#include <World/World.h>

namespace rocks {

class PlumeChannelHandler;

// World 하나의 효과 채널이다(Docs/Design/Plume/12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md
// 12.14.6절 — UE UNiagaraDataChannelManager). 이름 "PlumeChannels", 모든 World 종류에 생긴다(전용
// 서버 포함 — 서버에서는 처리기를 만들지 않고 모든 접근이 Warning 없는 Unsupported다, PUD574).
//
// 게임 코드·Sparks·효과가 이름 있는 채널에 원소를 쓰고, 효과와 게임 코드가 읽는다. 쓰기는 다음
// tick 단계 시작(World OnPhaseBegin)에 채널로 간다(UE tick 그룹 맨 앞 소비 — PUD575):
//   프레임 시작 OnFrameBegin      프레임 열기(지금 → 이전, 새 판 반영)
//   PrePhysics·Physics·PostPhysics·LateUpdate·PreRender 시작   앞 단계 쓰기 소비
//   PreRender 끝                  마지막 소비(그 프레임 PreRender 쓰기)
// pause 중에는 프레임 열기와 마지막 소비만 한다.
//
// 채널 자산은 World의 자산 관리자(ComponentAssetLoader::Manager)에 상주해 있어야 한다. 처음 쓰거나
// 읽을 때 상주 lease를 쥐고 처리기를 만든다(PUD585). 새 판(핫 리로드)은 다음 프레임 시작에
// 반영한다(12.14.8절).
//
// 사용 예:
//   PlumeChannelSubsystem* channels = world.GetSubsystem<PlumeChannelSubsystem>();
//   PlumeChannelAccessContext context;
//   context.location = impact;
//   auto writer = channels->BeginWrite(impactsChannel, context, 1, PlumeChannelVisibility::All);
//   if (writer) {
//       (void)writer.Value().SetPosition("Position", 0, impact);
//   }
//
// 공통 오류: Deinitialize 뒤 WrongContext, 전용 서버 Unsupported(로그 없음), 빈 채널 id
// InvalidArgument, 자산 관리자 없음·자산이 상주하지 않음 NotReady(채널마다 한 번 Warning), 잘못된
// 채널 CorruptData(Error는 처음 한 번 — PlumeChannelLayout), 아직 없는 처리기 종류 Unsupported(채널
// 마다 한 번 Error), 할당 실패 OutOfMemory.
//
// 스레드: World 게임 스레드 전용이다.
class ROCKS_ENGINEPLUME_API PlumeChannelSubsystem final : public WorldSubsystem {
public:
    // 센 값이다(Stats).
    // - lateWrites: 마지막 쓰기 단계보다 늦은 쓰기의 원소 수(쓴 단계마다 — PUD576).
    // - stuckElements: 소비가 할당에 실패해 남긴 원소 수(누적).
    // - droppedElements: 새 판으로 처리기를 다시 만들며 버린 원소 수(누적).
    // - handlers: 살아 있는 처리기 수.
    struct Stats {
        uint64 lateWrites[PlumeChannelSourceCount] = {};
        uint64 stuckElements = 0;
        uint64 droppedElements = 0;
        uint32 handlers = 0;
    };

    explicit PlumeChannelSubsystem(Allocator& allocator) noexcept;
    ~PlumeChannelSubsystem() override;

    PlumeChannelSubsystem(const PlumeChannelSubsystem&) = delete;
    PlumeChannelSubsystem& operator=(const PlumeChannelSubsystem&) = delete;

    // World subsystem 목록에 넣을 생성 정보다(이름 "PlumeChannels", 모든 World — 미리보기 포함).
    static WorldSubsystemType Type() noexcept;

    Result<void> Initialize(World& world) noexcept override;
    // 모든 처리기와 lease를 놓는다. 남은 쓰기는 버린다. 뒤로 writer·reader는 WrongContext다.
    void Deinitialize(World& world) noexcept override;
    void OnFrameBegin(World& world, const TickContext& context) noexcept override;
    void OnPhaseBegin(World& world, const TickContext& context) noexcept override;
    void OnPhaseEnd(World& world, const TickContext& context) noexcept override;

    // channel에 원소 count개를 쓸 writer다(0으로 채운 자리 — UE WriteToNiagaraDataChannel).
    // visibility는 Game·Cpu·Gpu bit 조합이다. debugSource는 쓰기 기록(PU22)이 쓸 이름이다(지금은
    // 보지 않는다). 오류: 공통 오류, count ≤ 0·visibility None이나 범위 밖
    // InvalidArgument(Warning).
    Result<PlumeChannelWriter> BeginWrite(AssetId channel, const PlumeChannelAccessContext& context,
                                          int32 count, PlumeChannelVisibility visibility,
                                          StringView debugSource = {}) noexcept;

    // channel의 game 원소를 읽을 reader다(UE ReadFromNiagaraDataChannel). 자료가 없으면 만든다.
    // 오류: 공통 오류, previousFrame인데 채널이 이전 프레임을 남기지 않으면 Unsupported(채널마다
    // 한 번 Warning — PUD579).
    Result<PlumeChannelReader> BeginRead(AssetId channel, const PlumeChannelAccessContext& context,
                                         bool previousFrame) noexcept;

    // reader Num과 같다. 오류: BeginRead와 같다.
    Result<int32> ElementCount(AssetId channel, const PlumeChannelAccessContext& context,
                               bool previousFrame) noexcept;

    // 새 game 원소가 소비될 때마다 callback을 부른다(UE SubscribeToNiagaraDataChannel). 소비 안에서
    // 구독한 차례로 부른다(PUD582). 콜백 안의 쓰기는 다음 소비에 들어가고, 해제는 남은 차례에서
    // 바로 빠지고, 새 구독은 다음 소비부터다. 오류: 공통 오류, 빈 callback InvalidArgument.
    Result<PlumeChannelSubscription>
    Subscribe(AssetId channel, const PlumeChannelAccessContext& context,
              Function<void(const PlumeChannelUpdate&)> callback) noexcept;

    // 구독을 푼다. 오류: 없는 token NotFound, Deinitialize 뒤 WrongContext.
    Result<void> Unsubscribe(PlumeChannelSubscription subscription) noexcept;

    Stats GetStats() const noexcept;

    // writer·reader가 부른다(구현 세부): 처리기 handler의 자료 data다. 오류: 다시 만들어졌거나
    // 정리된 처리기 StaleHandle.
    Result<PlumeChannelData*> ResolveData(uint64 handler, uint32 data) noexcept;

    // 효과 채널 포트가
    // 부른다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md 12.15.4절):
    // channel의 문맥 context 자료 자리를 찾는다(없으면 만든다 — BeginRead와 같은 찾기). 오류: 공통
    // 오류.
    Result<PlumeChannelPortTarget> FindForPort(AssetId channel,
                                               const PlumeChannelAccessContext& context) noexcept;

    // 효과 쓰기 포트의 publish다: store 앞 count 원소를 가시성 visibility로 target 자료에 지금 단계
    // 표지로 붙인다(다음 단계 시작에 소비된다). count 0은 아무것도 하지 않는다. 오류: Deinitialize
    // 뒤 WrongContext, 낡은 target StaleHandle, layout이 다름·가시성 None InvalidArgument, 할당
    // 실패.
    Result<void> AppendForPort(const PlumeChannelPortTarget& target, const PlumeChannelStore& store,
                               usize count, PlumeChannelVisibility visibility) noexcept;

    // 새 판 요청의 공유 통지 창이다(구현 세부).
    struct Inbox {
        PlumeChannelSubsystem* owner = nullptr;
    };

private:
    struct Subscriber {
        uint64 token = 0;
        PlumeChannelAccessContext context;
        Function<void(const PlumeChannelUpdate&)> callback;
        bool removed = false;
    };

    // 채널 자산 하나다. ok가 거짓이면 error를 돌려주는 실패 기록이다(로그를 되풀이하지 않는다).
    struct Entry {
        // 처리기 타입은 이 모듈 안에만 있어 생성·소멸은 cpp에 둔다.
        explicit Entry(Allocator& allocator) noexcept;
        ~Entry() noexcept;

        Entry(const Entry&) = delete;
        Entry& operator=(const Entry&) = delete;

        AssetId asset{};
        bool ok = false;
        ErrorCode error = ErrorCode::NotReady;
        AssetLease lease;
        AssetVersionWatch watch;
        LoadTicket nextTicket;
        uint64 nextSerial = 0;
        AssetLease nextLease;
        bool failed = false;
        SharedPtr<const PlumeChannelLayout> layout;
        PlumeChannelHandlerKind kind = PlumeChannelHandlerKind::Global;
        bool keepPrevious = true;
        bool enforce = false;
        PlumeChannelWritePhase finalPhase = PlumeChannelWritePhase::Physics;
        UniquePtr<PlumeChannelHandler> handler;
        // 처리기를 만든 차례 번호다(writer·reader가 쥔다, 0은 없음).
        uint64 serial = 0;
        Array<UniquePtr<Subscriber>> subscribers;
        // 한 번만 내는 Warning이다(늦은 쓰기는 쓴 단계 bit).
        uint32 lateWarned = 0;
        bool stuckWarned = false;
        bool droppedWarned = false;
        bool previousWarned = false;
    };

    AssetManager* Manager() const noexcept;
    // 채널의 기록을 찾거나 만든다. 오류: 공통 오류.
    Result<Entry*> FindEntry(AssetId channel) noexcept;
    // 기록에 자산 객체의 설정·layout·처리기를 채운다(처음과 새 판). reuse면 layout·종류가 같을 때
    // 처리기를 그대로 둔다.
    void Build(Entry& entry, bool reuse) noexcept;
    // 자료 하나를 문맥으로 찾는다(만들 수 있다). 오류: 할당 실패.
    Result<uint32> DataFor(Entry& entry, const PlumeChannelAccessContext& context,
                           bool create) noexcept;
    // 모든 처리기의 요청을 소비하고 늦은 쓰기를 판정하고 구독을 알린다.
    void ConsumeAll() noexcept;
    void Notify(Entry& entry, uint32 data, const PlumeChannelConsumed& consumed) noexcept;
    // 알림 밖에서 해제된 구독을 지운다.
    void Compact() noexcept;
    void RequestChangedAssets(AssetManager& manager) noexcept;
    void OnAssetReady(AssetId asset, uint64 serial, Result<AssetLease> lease) noexcept;
    void ApplyAssetChanges() noexcept;
    bool Serving() const noexcept;

    Allocator& allocator_;
    World* world_ = nullptr;
    SharedPtr<PlumeChannelLife> life_;
    SharedPtr<Inbox> inbox_;
    Array<UniquePtr<Entry>> entries_;
    Array<AssetId> notReadyWarned_;
    Stats stats_;
    // 다음 쓰기의 쓴 자리 표지다(tick 단계 번호, 프레임 밖은 PlumeChannelSourceCount − 1).
    uint32 source_ = PlumeChannelSourceCount - 1;
    uint64 nextHandler_ = 1;
    uint64 nextToken_ = 1;
    uint64 nextSerial_ = 1;
    uint64 seenRefreshes_ = 0;
    uint32 notifying_ = 0;
    bool removedPending_ = false;
    bool assetsReady_ = false;
    bool recheck_ = false;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::PlumeChannelSubsystem, ROCKS_ENGINEPLUME_API)
