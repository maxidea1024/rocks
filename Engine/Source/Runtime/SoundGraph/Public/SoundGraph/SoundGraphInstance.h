#pragma once

#include <Audio/AudioGenerator.h>
#include <AudioAssets/SoundSourceRef.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <SoundGraph/SoundGraphCarry.h>
#include <SoundGraph/SoundGraphProbes.h>
#include <SoundGraph/SoundGraphProgram.h>
#include <SoundGraph/SoundGraphClipStreams.h>
#include <SoundGraph/SoundGraphServices.h>
#include <SoundGraph/SoundGraphSharedStates.h>

// SoundGraph 인스턴스와 생성기다(Docs/Design/AudioSystem 3.57.5·3.57.6·3.57.8절).
// - 인스턴스: 재생 하나의 칸·노드 상태 arena(제어 쪽에서 한 번 할당). RenderBlock·Reset은
//   AudioRT에서 무할당·무잠금이다.
// - 파라미터: 입력마다 64비트 원자 값 칸(값 타입 — 마지막 값만 의미)과 trigger 계수다. 제어 쪽이
//   Set*·Trigger로 쓰고 AudioRT가 블록 시작에 읽는다(넘침 없음 — trigger는 블록에 최대 B개, 남은
//   수는 다음 블록으로).
// - 생성기: audio::AudioGenerator. 1배속으로 그래프 블록을 렌더해 요청 frame을 채우고, OnFinished
//   frame에서 끝(EndFrame)을 정한다(그 frame부터 0).
//
// 스레드: TryCreate·Set*·Trigger·놓기는 제어 쪽, RenderBlock·Reset·생성기 함수는 AudioRT 하나.
namespace rocks::soundgraph {

// 교체 한 번에 옮기는 노드 상태 byte 상한이다(3.60b절). AudioRT가 블록 하나에서 복사한다. 넘는
// 노드는 처음 상태로 시작한다(Warning). 5초 48 kHz 딜레이 하나는 약 1 MB다.
inline constexpr usize MaxSoundGraphCarryBytes = usize{4} * 1024 * 1024;

class ROCKS_SOUNDGRAPH_API SoundGraphInstance {
public:
    // program의 인스턴스를 만든다(제어 쪽 — 할당). 노드 상태를 초기화하고 첫 블록에 OnPlay를 낸다.
    // 오류: program null·PCM 없는 clip 칸(AddClipSlot)이 있음 InvalidArgument, 할당 실패
    // OutOfMemory.
    // shared는 같은 프로그램 인스턴스가 나누는 공유 테이블이다(3.57.32절 — null이거나 미리 듣기면
    // 공유 노드도 자기 상태를 쓴다). waveTableBanks는 프로그램 bank 칸의 bank 테이블이다(3.57.47절
    // f10d1 — 인스턴스가 쥔다, null bank는 bank 없음). 프로그램 bank 칸이 있는데 테이블이 없거나
    // count가 칸 수와 다르면 InvalidArgument다(칸이 없으면 테이블을 보지 않는다).
    [[nodiscard]] static Result<UniquePtr<SoundGraphInstance>>
    TryCreate(SharedPtr<const SoundGraphProgram> program, const SoundNodeEnvironment& environment,
              Allocator& allocator, SharedPtr<SoundGraphSharedStates> shared = {},
              SharedPtr<const SoundGeneratorWaveTableBanks> waveTableBanks = {}) noexcept;

    SoundGraphInstance(Allocator& allocator, SharedPtr<const SoundGraphProgram> program,
                       const SoundNodeEnvironment& environment) noexcept;
    ~SoundGraphInstance() noexcept;

    SoundGraphInstance(const SoundGraphInstance&) = delete;
    SoundGraphInstance& operator=(const SoundGraphInstance&) = delete;

    const SoundGraphProgram& Program() const noexcept {
        return *program_;
    }

    const SoundNodeEnvironment& Environment() const noexcept {
        return environment_;
    }

    // --- 제어 쪽 ---

    // 값 파라미터를 쓴다(입력 번호 — 타입이 다르면 InvalidArgument, 번호 밖 InvalidArgument).
    // Clip은 제어 쪽이 쥐는 SoundGraphClip 주소다(그 값을 읽는 블록이 끝난 뒤에 놓아야 한다
    // — 3.57.6절).
    Result<void> SetValue(uint32 input, const SoundValue& value) noexcept;

    // trigger 파라미터를 한 번 낸다(Trigger 입력만 — 아니면 InvalidArgument).
    Result<void> Trigger(uint32 input) noexcept;

    // 압축 clip의 디코더를 이 인스턴스의 Clip Player마다 준비한다(3.57.34절 — 값으로 넣기 전에,
    // 같은 clip은 한 번). stream이 없는 clip·Clip Player가 없는 프로그램은 아무것도 하지 않는다.
    // host는 sidecar clip에 필요하다(3.60.4a절). 오류는 SoundGraphClipStreams::Prepare와 같다.
    Result<void> PrepareClipStream(const SoundGraphClip& clip,
                                   const audio::AudioDecoderTable& decoders,
                                   SoundGraphClipStreamingHost* host = nullptr) noexcept;

    // from(지금 재생 중인 인스턴스)에서 이을 짝과 앞 소유자 목록을 만든다(3.60b절 — 새 인스턴스를
    // 내놓기 전). 오류: 어느 쪽이든 노드 키가 없음·mix rate가 다름 InvalidArgument, 할당 실패.
    Result<void> PrepareCarry(const SoundGraphInstance& from) noexcept;

    // 교체가 끝난 from을 놓기 직전에 부른다: 이은 상태가 가리키는 소유물만 남기고 나머지를 놓는다.
    void AdoptPrevious(SoundGraphInstance& from) noexcept;

    // PrepareCarry가 찾은 짝 수와 지금 쥔 앞 소유자 수다(진단·시험).
    usize CarriedNodes() const noexcept {
        return carryPairs_.Size();
    }

    usize PreviousOwners() const noexcept {
        return previousOwners_.Size();
    }

    // 중간 출력 감시 묶음을 건다(3.60b.4절 — null이면 끈다). AudioRT가 다음 블록부터 쓴다. 앞
    // 묶음은 AudioRT가 새 것을 받은 뒤에 놓고, 받기 전에 또 걸면 마지막 것만 건다. 오류: 묶음의
    // 프로그램이 이 인스턴스의 것이 아님 InvalidArgument.
    Result<void> SetProbes(SharedPtr<SoundGraphProbeSet> probes) noexcept;

    // AudioRT가 받은 것을 확인해 앞 묶음을 놓고 기다리던 묶음을 건다(제어 쪽, 묶음마다).
    void CollectProbes() noexcept;

    // --- AudioRT ---

    // PrepareCarry가 찾은 짝의 상태를 from에서 옮긴다(블록 경계 — from은 그 뒤에도 페이드 동안
    // 돈다). 무할당.
    void CarryFrom(SoundGraphInstance& from) noexcept;

    // 다음 블록의 교체 페이드 자리다(생성기가 RenderBlock 앞에 정한다 — 3.60b절).
    void SetBlockFade(const SoundBlockFade& fade) noexcept {
        blockFade_ = fade;
    }

    // 그래프 블록 하나를 실행한다.
    void RenderBlock() noexcept;

    // 다음 블록 시작의 믹스 frame을 정한다(AudioRT — 생성기가 RenderBlock 앞에, 모르면
    // NoSoundMixFrame, 3.57.44절 f7e).
    void SetBlockMixFrame(uint64 mixFrame) noexcept {
        blockMixFrame_ = mixFrame;
    }

    // 출력 채널 블록(B frame)이다(RenderBlock 뒤).
    const float* Output(uint32 channel) const noexcept;

    // 값 출력 칸(형식은 program ValueOutputs()[index].type — RenderBlock 뒤, 3.57.44절 f7a1)이다.
    // 환경에 services가 있으면 RenderBlock이 켜진 감시 칸에도 쓴다(f7a1b — SoundGraphServices.h).
    const void* ValueOutput(uint32 index) const noexcept;

    // 이번 블록의 OnFinished 첫 frame이다(없으면 NoSoundSlot).
    uint32 FinishedFrame() const noexcept;

    // 처음 상태로 되돌린다(노드 상태 초기화·칸 비움·다음 블록 OnPlay — 값 파라미터는 지금 값을
    // 유지한다, 3.57.8절).
    void Reset() noexcept;

    // 블록 시작에 적용하지 못하고 다음 블록으로 넘긴 trigger 누계다(진단).
    uint64 TriggerCarries() const noexcept {
        return triggerCarries_;
    }

    // 인스턴스 arena 크기(칸 + 노드 상태 — 진단 graphInstanceBytes)다.
    usize ArenaBytes() const noexcept {
        return arenaBytes_;
    }

private:
    void* SlotAddress(uint32 slot) const noexcept;
    // 프로그램 값(상수·입력 기본값)의 bank 칸 번호·bank 배열 상수를 이 인스턴스의 bank
    // 테이블·사본으로 푼다(그 밖은 그대로 — 할당 없음).
    SoundValue ResolveTableValue(SoundValue value) const noexcept;
    const SoundGraphWaveTableBank* BankAt(int32 slot) const noexcept;
    void ApplyConstants() noexcept;
    void ApplyParameters() noexcept;
    void InitializeNodes() noexcept;
    void PublishWatches() noexcept;
    // 이 블록에 쓸 감시 묶음이다(제어 쪽이 내놓은 것 — 물러나는 인스턴스면 null).
    SoundGraphProbeSet* AcceptProbes() noexcept;
    // 노드 번호의 init 환경이다(node·shared·resource).
    SoundNodeEnvironment NodeEnvironment(usize index) const noexcept;
    // 짝인 노드의 지연 칸을 옮긴다.
    void CarrySlots(SoundGraphInstance& from) noexcept;

    // 이을 노드 짝(새·옛 실행 번호)과 블록을 넘어 사는 칸 짝이다.
    struct CarryPair {
        uint32 to = 0;
        uint32 from = 0;
        usize stateBytes = 0;
        usize sharedBytes = 0;
    };

    struct CarrySlot {
        uint32 to = 0;
        uint32 from = 0;
        // 칸을 쓰는 노드 짝(carryPairs_ 번호)이다.
        uint32 pair = 0;
    };

    Allocator& allocator_;
    SharedPtr<const SoundGraphProgram> program_;
    SharedPtr<SoundGraphSharedStates> shared_;
    SoundNodeEnvironment environment_;
    // Clip Player 노드 번호(sourceNode)와 그 디코더 테이블이다(Clip Player가 없으면 비었다).
    Array<uint32> clipPlayers_;
    UniquePtr<SoundGraphClipStreams> clipStreams_;
    // bank 테이블과 프로그램 bank 배열 상수의 주소 사본(프로그램 배열 번호마다 사본 번호 — bank
    // 배열이 아니면 NoSoundSlot)이다(3.57.47절 f10d1 — 생성 때 만든다).
    SharedPtr<const SoundGeneratorWaveTableBanks> waveTableBanks_;
    Array<SoundGraphArray> bankArrays_;
    Array<uint32> bankArrayIndex_;
    uint8* arena_ = nullptr;
    usize arenaBytes_ = 0;
    // 노드 실행 문맥의 칸 포인터 배열(program PinSlots 순)과 노드 상태 포인터(실행 순)다.
    Array<void*> pinAddresses_;
    Array<void*> nodeStates_;
    // 노드 자원 자리(없으면 null — 만든 것만 채운다)와 그 저장소다(3.57.38절).
    Array<void*> nodeResources_;
    uint8* resources_ = nullptr;
    // 입력마다 64비트 값 칸(원자 — 제어 쪽이 쓰고 RT가 블록 시작에 읽는다), trigger 계수와 RT가 본
    // 계수다.
    Array<uint64> values_;
    Array<uint64> triggers_;
    Array<uint64> triggersSeen_;
    uint64 triggerCarries_ = 0;
    bool playPending_ = true;
    // Send·Receive 채널(주소 번호마다 — 못 잡으면 null)과 그 테이블이다(3.57.44절 f7b — 소멸 때
    // 놓는다).
    SharedPtr<SoundGraphTransmitter> transmitter_;
    Array<SoundGraphTransmitChannel*> channels_;
    // 모듈레이터 칸이다(3.57.44절 f7c — 생성 때 서비스에서 쥔다, 없으면 null).
    SharedPtr<SoundGraphModulation> modulation_;
    // 신호 버스 patch 공급자다(3.57.44절 f7d — Read·Write 노드 자원이 소멸 때 링을 놓으므로
    // 자원보다 오래 산다, 없으면 null).
    SharedPtr<SoundGraphSignalPatcher> patcher_;
    // Wave Writer 쓰기 칸 공급자다(3.57.44절 f7f — 노드 자원이 소멸 때 칸을 놓으므로 자원보다 오래
    // 산다, 없으면 null).
    SharedPtr<SoundGraphWaveWriterHost> waveWriters_;
    // 장치 시계 테이블과 프로그램 시계 이름마다 푼 시계다(3.57.44절 f7e — 생성 때, 없으면 null·빔).
    SharedPtr<SoundGraphBeatClocks> beatClocks_;
    Array<SoundGraphBeatClockRef> beatClockRefs_;
    uint64 blockMixFrame_ = NoSoundMixFrame;
    SoundBlockFade blockFade_;
    // 상태 잇기(3.60b절): PrepareCarry가 채우고 CarryFrom이 읽는다. carryInputs_는 입력마다 옛 입력
    // 번호(이름·타입이 같은 것 — 없으면 NoSoundSlot)다.
    Array<CarryPair> carryPairs_;
    Array<CarrySlot> carrySlots_;
    Array<uint32> carryInputs_;
    // 이은 상태가 가리키는 앞 소유물이다. 페이드 동안 옛 인스턴스와 나누어 쥔다.
    Array<SharedPtr<SoundGraphPreviousOwner>> previousOwners_;
    Array<SoundGraphPreviousOwner*> ownerViews_;
    // 넘겨받은 디코더가 든 앞 테이블이다(AudioRT만 읽는다 — CarryFrom이 채우고 Reset이 청크를
    // 놓는다. 제어 쪽은 자리만 잡는다).
    Array<SoundGraphClipStreams*> takenStreams_;
    // 감시 묶음(3.60b.4절)이다. 제어 쪽이 offeredProbes_를 probeOffer_에 내놓고, AudioRT가 받은
    // 주소를 probeSeen_에 적는다. 둘이 같아지면 retiredProbes_를 놓고 waitingProbes_를 내놓는다.
    SharedPtr<SoundGraphProbeSet> offeredProbes_;
    SharedPtr<SoundGraphProbeSet> retiredProbes_;
    SharedPtr<SoundGraphProbeSet> waitingProbes_;
    bool probesWaiting_ = false;
    SoundGraphProbeSet* probeOffer_ = nullptr;
    SoundGraphProbeSet* probeSeen_ = nullptr;
};

// 그래프 인스턴스 생성기다(3.57.8절).
class ROCKS_SOUNDGRAPH_API SoundGraphGenerator final : public audio::AudioGenerator {
public:
    explicit SoundGraphGenerator(UniquePtr<SoundGraphInstance> instance) noexcept;

    SoundGraphInstance& Instance() noexcept {
        return *instance_;
    }

    uint32 Channels() const noexcept override;
    uint32 SampleRate() const noexcept override;
    void Generate(const audio::PlanarView& out) noexcept override;
    uint64 EndFrame() const noexcept override;
    void Reset() noexcept override;
    void Started(uint64 mixFrame, uint64 sourceFrame) noexcept override;

    // 블록 예산이다(3.57.8절 — 제어 쪽이 재생 전에 정한다). 블록 실행 시간이 blockNanoseconds
    // 이상인 블록이 연속 blocks개면 그 블록에서 끝낸다(EndFrame = 지금까지 낸 frame, 뒤는 0).
    // blocks 0은 끔이다.
    void SetBudget(uint64 blockNanoseconds, uint32 blocks) noexcept;

    // 진단 계수다(AudioRT가 쓰고 제어 쪽이 읽는다 — 원자): 렌더한 블록 수, 블록 시간 합·최대(ns),
    // 예산으로 끝났는지.
    uint64 RenderedBlocks() const noexcept;
    uint64 BlockNanoseconds() const noexcept;
    uint64 MaxBlockNanoseconds() const noexcept;
    bool BudgetStopped() const noexcept;

    // 재생 교체(3.57.10절 — 제어 쪽): 새 인스턴스를 내놓는다. AudioRT가 다음 블록 경계에서 받아
    // fadeFrames 동안 옛 인스턴스와 선형 교차 페이드하고(0이면 바로 바꾼다), 그 뒤 옛 인스턴스를
    // 놓을 수 있게 표시한다(CollectRetired가 제어 쪽에서 놓는다 — AudioRT는 해제하지 않는다). 오류:
    // null·출력 채널이 다름 InvalidArgument, 앞 교체가 끝나지 않음 Busy. mode가 KeepState면
    // PrepareCarry의 오류도 낸다(3.60b절).
    Result<void>
    OfferReplacement(UniquePtr<SoundGraphInstance> next, uint32 fadeFrames,
                     SoundGraphReplaceMode mode = SoundGraphReplaceMode::Restart) noexcept;

    // 교체가 끝난 옛 인스턴스를 놓는다(제어 쪽, 묶음마다). 없으면 아무것도 하지 않는다.
    void CollectRetired() noexcept;

    // 살아 있는 인스턴스 수다(교체 중이면 둘 — 진단 graphInstances).
    uint32 LiveInstances() const noexcept;

private:
    // 교체 상태다(제어 쪽 Offered·Idle, AudioRT Fading·Retired — 원자).
    static constexpr uint32 ReplaceIdle = 0;
    static constexpr uint32 ReplaceOffered = 1;
    static constexpr uint32 ReplaceFading = 2;
    static constexpr uint32 ReplaceRetired = 3;

    UniquePtr<SoundGraphInstance> instance_;
    UniquePtr<SoundGraphInstance> incoming_;
    UniquePtr<SoundGraphInstance> previous_;
    uint32 replaceState_ = ReplaceIdle;
    uint32 fadeFrames_ = 0;
    // 받을 때 상태를 잇는가(KeepState).
    bool carryState_ = false;
    uint64 fadeDone_ = 0;
    // 생성 때 정한 출력 채널·rate다(교체로 바뀌지 않는다 — 제어 쪽이 읽어도 경합이 없다).
    uint32 channels_ = 0;
    uint32 sampleRate_ = 0;
    uint64 budgetNanoseconds_ = 0;
    uint32 budgetBlocks_ = 0;
    uint32 overBudget_ = 0;
    uint64 renderedBlocks_ = 0;
    uint64 blockNanoseconds_ = 0;
    uint64 maxBlockNanoseconds_ = 0;
    uint32 budgetStopped_ = 0;
    // 지금 블록에서 아직 내지 않은 frame 위치(B면 다음 블록을 렌더한다)와 생성 누계·끝이다.
    uint32 blockRead_ = SoundGraphBlockFrames;
    uint32 blockValid_ = SoundGraphBlockFrames;
    uint64 generated_ = 0;
    uint64 end_ = audio::NoGeneratorEndFrame;
    // voice 시작(Started — 3.57.44절 f7e): 생성 frame startSource_가 믹스 frame startMix_에 들린다.
    bool started_ = false;
    uint64 startMix_ = 0;
    uint64 startSource_ = 0;
};

} // namespace rocks::soundgraph
