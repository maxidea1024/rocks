#pragma once

#include "AudioModulationTypes.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <EngineAudio/AudioInspection.h>

// 제어 쪽 모듈레이션 상태다(Docs/Design/AudioSystem 3.53.3·3.53.5절 AU10b3, UE
// FAudioModulationSystem). 모듈레이터 칸(키마다 하나 — 참조 수로 수명), 자산 믹스·전역 버스 값
// 믹스, 대상 없이 살려 둔 모듈레이터를 든다. 묶음마다 명령을 적용하고 Update가 UE ProcessModulators
// 순서로 생성기 → 버스(생성기 곱) → 믹스 → patch를 갱신한다. 제어 스레드만 쓴다(할당은 Initialize
// 때).
namespace rocks::engine_audio_detail {

class ModulationSystem {
public:
    // envelope follower 생성기가 믹서 follower 칸을 잡고 값을 읽는 hook이다(장치 문맥이 단다 —
    // 3.54.4절). acquire가 InvalidModulatorEntry면 값은 0(invert면 1)이다.
    struct FollowerHooks {
        void* context = nullptr;
        uint32 (*acquire)(void* context,
                          const ControlEnvelopeFollowerValue& follower) noexcept = nullptr;
        // 잡은 칸의 설정(버스 포함)을 envelope을 이은 채 바꾼다. 새 버스를 잡지 못하면 칸은
        // 그대로다.
        void (*update)(void* context, uint32 slot,
                       const ControlEnvelopeFollowerValue& follower) noexcept = nullptr;
        void (*release)(void* context, uint32 slot) noexcept = nullptr;
        float (*value)(void* context, uint32 slot) noexcept = nullptr;
    };

    explicit ModulationSystem(Allocator& allocator) noexcept;

    void SetFollowerHooks(const FollowerHooks& hooks) noexcept {
        followerHooks_ = hooks;
    }

    // 표를 미리 잡는다. 오류: 할당 실패.
    Result<void> Initialize(uint32 sampleRate) noexcept;

    void SetSettings(const ModulationSettings& settings) noexcept {
        settings_ = settings;
    }

    const ModulationSettings& Settings() const noexcept {
        return settings_;
    }

    void Apply(const ModulationCommand& command) noexcept;

    // mixFrame까지 진행한다(dt = 지난 갱신과의 mix frame 차, 상한 MaxModulationStepSeconds
    // — 3.53.5절).
    void Update(uint64 mixFrame) noexcept;

    // 참조를 하나 더한다(칸이 없으면 만들고 하위 참조도 잡는다, 더 새 serial이면 설정을 바꾼다).
    // 표가 차면 InvalidModulatorEntry이고 Dropped가 오른다. 바꿔 둔 스냅숏(OverrideModulator)이
    // 있는 키는 준 것 대신 그것을 쓴다.
    uint32 Acquire(const ControlModulatorRef& modulator) noexcept;
    void Release(uint32 entry) noexcept;

    // 대상·patch가 읽을 수 있는지다(살아 있고 bypass가 아님).
    bool Readable(uint32 entry) const noexcept;
    float ValueOf(uint32 entry) const noexcept;

    // 대상 값(정규화)이다(UE FModulationDestination::ProcessControl — 매개변수 기본 n에 읽을 수
    // 있는 모듈레이터를 섞고 마지막에 기본 단위 값을 섞는다).
    float EvaluateDestination(const audio::ControlParameterValues& parameter, float baseUnit,
                              const uint32* entries, uint32 count) const noexcept;

    // 조회 표·믹스 끝 통지를 묶음에 싣는다(통지는 꺼내며 비운다).
    void FillValues(Array<ModulationValueRecord>& out, Array<ModulationNameRecord>& names) noexcept;
    void TakeMixEnded(Array<ModulationMixEnded>& out) noexcept;
    // CaptureMix의 답을 싣고 비운다.
    void TakeMixCaptures(Array<ModulationMixCapture>& out) noexcept;
    // 켠 믹스를 모두 싣는다(진단 — 용량은 부르는 쪽이 잡는다).
    void FillMixes(Array<AudioControlMixSnapshot>& out) const noexcept;

    uint32 LiveModulators() const noexcept;
    uint32 LiveMixes() const noexcept;
    // 앞으로 Update가 값이나 수명을 바꿀 믹스 수다: 목표로 옮기는 중, 꺼지는 중, 끝날 시간이 정해진
    // 것. 모듈레이션을 껐으면(값이 멈춘다) 0이다.
    uint32 MovingMixes() const noexcept;

    uint64 Dropped() const noexcept {
        return dropped_;
    }

    uint64 NonFinite() const noexcept {
        return nonFinite_;
    }

    // 값이나 bypass가 바뀔 때마다 오르는 번호다(대상 dirty 판정).
    uint64 ValuesVersion() const noexcept {
        return valuesVersion_;
    }

private:
    static constexpr uint32 MaxEntryChildren = MaxControlBusGenerators > MaxControlPatchInputs
                                                   ? MaxControlBusGenerators
                                                   : MaxControlPatchInputs;

    struct Entry {
        uint64 key = 0;
        ControlModulatorRef data;
        uint32 refs = 0;
        float value = 1.0f;
        float generatorValue = 1.0f;
        float mixValue = 1.0f;
        bool mixTouched = false;
        bool warnedNonFinite = false;
        // 게임 쪽에 스냅숏(이름)을 보냈는지다(칸이 생기거나 설정이 바뀌면 다시 보낸다).
        bool announced = false;
        // envelope follower의 믹서 follower 칸(hook 색인)이다.
        uint32 follower = InvalidModulatorEntry;
        audio::ControlLfoState lfo;
        audio::ControlAdState ad;
        uint32 childCount = 0;
        uint32 children[MaxEntryChildren] = {};
    };

    enum class MixStatus : uint8 {
        Enabled,
        Stopping
    };

    struct MixStage {
        uint32 bus = InvalidModulatorEntry;
        uint64 busKey = 0;
        audio::ControlMixValue value;
        float assetTarget = 1.0f;
        bool finished = false;
    };

    struct Mix {
        bool live = false;
        bool global = false;
        uint64 key = 0;
        uint64 activation = 0;
        // 마지막으로 받은 스냅숏이다(전역 버스 값이면 null).
        ControlMixRef data;
        MixStatus status = MixStatus::Enabled;
        float durationSeconds = -1.0f;
        double remainingSeconds = 0.0;
        bool retrigger = false;
        uint32 stageCount = 0;
        MixStage stages[MaxControlMixStages];
    };

    struct Retained {
        uint64 key = 0;
        uint32 entry = InvalidModulatorEntry;
        uint32 count = 0;
    };

    uint32 FindEntry(uint64 key) const noexcept;
    void AcquireChildren(const ControlModulatorData& data, uint32* children,
                         uint32& count) noexcept;
    void ReplaceData(uint32 index, const ControlModulatorRef& modulator) noexcept;
    ControlModulatorRef* FindOverride(uint64 key) noexcept;
    void UpdateModulator(const ControlModulatorRef& modulator) noexcept;
    void OverrideModulator(const ControlModulatorRef& modulator) noexcept;
    void ClearOverride(uint64 key) noexcept;
    float BusDefault(uint32 entry) const noexcept;
    float BusStartValue(uint32 entry) const noexcept;
    Mix* FindMix(uint64 key, bool global) noexcept;
    Mix* AllocateMix() noexcept;
    void SetMixData(Mix& mix, const ControlMixRef& source) noexcept;
    void EnableMix(Mix& mix) noexcept;
    void RemoveMix(Mix& mix, bool notify) noexcept;
    void ActivateMix(const ControlMixRef& mix, uint64 activation) noexcept;
    void StopMix(Mix& mix) noexcept;
    void SetGlobalBusValue(const ControlModulatorRef& bus, float value, float fadeSeconds) noexcept;
    void ClearGlobalBusValue(Mix& mix, float fadeSeconds) noexcept;
    void ApplyStages(const ModulationCommand& command) noexcept;
    void ApplyFilter(const ModulationCommand& command) noexcept;
    void CaptureMix(const ModulationCommand& command) noexcept;
    void Retain(const ControlModulatorRef& modulator) noexcept;
    void ReleaseRetained(uint64 key) noexcept;
    void MixIn(uint32 entry, float value) noexcept;
    void UpdatePatch(uint32 index) noexcept;
    void NoteDropped(const char* what) noexcept;
    uint32 AcquireFollower(const ControlModulatorData& data) noexcept;
    void UpdateFollower(uint32 slot, const ControlModulatorData& data) noexcept;
    void ReleaseFollower(uint32 slot) noexcept;

    Array<Entry> entries_;
    Array<Mix> mixes_;
    Retained retained_[MaxRetainedModulators];
    // 앞 overrideCount_개만 쓴다.
    ControlModulatorRef overrides_[MaxModulatorOverrides];
    uint32 overrideCount_ = 0;
    Array<ModulationMixEnded> ended_;
    Array<ModulationMixCapture> captures_;
    ModulationSettings settings_;
    FollowerHooks followerHooks_;
    uint32 sampleRate_ = 0;
    uint64 lastMixFrame_ = 0;
    bool haveLastMixFrame_ = false;
    bool warnedFull_ = false;
    uint32 liveEntries_ = 0;
    uint64 dropped_ = 0;
    uint64 nonFinite_ = 0;
    uint64 valuesVersion_ = 0;
};

} // namespace rocks::engine_audio_detail
