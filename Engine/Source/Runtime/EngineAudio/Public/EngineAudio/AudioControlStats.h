#pragma once

#include <Base/Types.h>
#include <Object/AssetId.h>

// 제어 쪽(AudioDeviceContext) 계수다(Docs/Design/AudioSystem 3.35.6절 — 진단·시험). 제어 쪽이
// 묶음마다 사본을 결과 묶음에 실어 보내므로, 게임 스레드는 원자값 없이 그 사본을 읽는다.
namespace rocks {

struct AudioControlStats {
    // voice 상한에 세는 voice 수(정지 fade 중 제외 — 3.41.1절), 정지·steal fade 중이거나 재생에서
    // 떼어 낸 voice 수, 놓기 대기 voice 수.
    uint32 activeVoices = 0;
    uint32 stoppingVoices = 0;
    uint32 releasingVoices = 0;
    // 지금 voice 없이 살아 있는 재생 수(상한 밖 loop·remainActive, 무음 loop — 3.41.1절).
    uint32 voicelessPlaybacks = 0;
    // 등록된 clip 수(해제 대기 포함).
    uint32 registeredClips = 0;
    // 명령 링이 차서 미룬 Play 수(누계)와 지금 미룬 수.
    uint64 deferredPlays = 0;
    uint32 pendingDeferred = 0;
    // 상한 밖이라 시작하지 못한 새 one-shot 수, clip 실패로 끝낸 재생 수(누계).
    uint64 voiceLimitRejects = 0;
    uint64 failedPlays = 0;
    // 상한으로 voice를 빼앗은 수, 들리지 않아 끝낸 재생 수, 복귀 때 voice·슬롯을 얻지 못한 수,
    // 여유가 없어 정지 fade 중 voice를 짧게 끊은 수(누계 — 3.41.1절).
    uint64 voiceSteals = 0;
    uint64 inaudibleEnds = 0;
    uint64 resumeFailures = 0;
    uint64 headroomCuts = 0;
    // 동시 발음(3.41.2절): 그룹이 받지 않은 재생 수, 그룹이 빼앗은 재생 수(누계), 지금 쓰는 그룹
    // 수.
    uint64 concurrencyRejects = 0;
    uint64 concurrencySteals = 0;
    uint32 concurrencyGroups = 0;
    // 가상화(3.41.3절): 지금 가상 재생 수, 가상이 된 수·실현된 수(누계).
    uint32 virtualPlaybacks = 0;
    uint64 virtualizations = 0;
    uint64 realizations = 0;
    // 실현 때 동시 발음 그룹 테이블이 가득해 가상으로 남은 수(누계 — 다음 간격에 다시 본다)다.
    uint64 failedRealizations = 0;
    // 차폐 질의 요청 수(누계 — 3.42.7절)다.
    uint64 occlusionRequests = 0;
    // 믹스(3.43절): 지금 활성 믹스 수, 테이블이 차서 무시한 push·passive·base·override·분류 거리
    // 배수(누계).
    uint32 activeMixes = 0;
    uint64 mixRejects = 0;
    uint64 mixOverrideRejects = 0;
    uint64 categoryScaleRejects = 0;
    // 보낸 마스터 gain 명령 수(누계)와 링이 차서 다음 묶음으로 미룬 수(누계).
    uint64 masterGainCommands = 0;
    uint64 masterGainRetries = 0;
    // 지금 잡은 스트림 슬롯 수(회수 대기 포함)와 슬롯이 없어 VoiceLimit로 끝낸 재생 수(누계)다
    // (3.40.3절).
    uint32 activeStreams = 0;
    uint64 streamSlotRejects = 0;
    // 그 가운데 8채널 넓은 풀(2채널 초과 재생 — 3.50.7절)의 잡은 수와 거부 수(누계)다.
    uint32 activeWideStreams = 0;
    // 지금 실효 voice 상한이다(audio.voices.count·scale을 반영한 값 — 3.50.9절).
    uint32 effectiveVoiceLimit = 0;
    uint64 wideStreamSlotRejects = 0;
    // 지금 일시정지된 재생 수(scene·재생별 어느 쪽이든 — 3.44.2절)와 그 가운데 재생별 일시정지가
    // 걸린 수다(3.58.2절 — 현재값).
    uint32 pausedPlaybacks = 0;
    uint32 manualPausedPlaybacks = 0;
    // 박자 시계(3.52.5절): 시계 수·대기 박자 명령 수·확정 전 박자 재생 수(현재값), 미룬 수·
    // 다음 묶음으로 넘긴 메트로놈 이벤트 묶음 수·묶음 용량이 차서 잃은 박자 이벤트 수(누계).
    uint32 beatClocks = 0;
    uint32 beatCommandsPending = 0;
    uint32 beatPendingPlays = 0;
    uint64 beatReschedules = 0;
    uint64 beatEventsDeferred = 0;
    uint64 beatEventsDropped = 0;
    // 모듈레이션(3.53.7절): 살아 있는 모듈레이터 칸·믹스 수(현재값), 테이블이 차서 빠진 참조
    // 수·유한하지 않은 patch 입력 수(누계).
    uint32 controlModulators = 0;
    uint32 controlMixes = 0;
    // 그 믹스 가운데 값을 옮기는 중이거나 꺼지는 중이거나 끝날 시간이 정해진 수다(현재값 —
    // 전역 버스 값 포함).
    uint32 movingControlMixes = 0;
    uint64 modulationDropped = 0;
    uint64 modulationNonFinite = 0;
    // 신호 버스(3.54.4절): 칸·원본 재생·follower 수(현재값), 칸이 없어 뺀 send·원본 수와 채널이
    // 다른 요청 수(누계).
    uint32 signalBuses = 0;
    uint32 signalBusVoices = 0;
    uint32 signalBusFollowers = 0;
    // 게임 스레드가 신호 버스와 최종 출력을 듣는 수다(3.60c.6절 — 놓았지만 믹서가 아직 볼 수 있는
    // 것도 센다).
    uint32 signalBusListeners = 0;
    // 생성기 원본 재생 수(현재값 — 3.57.11절)다.
    uint32 generatorVoices = 0;
    // SoundGraph 파라미터 중 그래프 재생이 아니거나 이름이 없거나 타입이 다른 것(누계 — 3.57.6절,
    // UE도 무시)이다.
    uint64 graphParameterUnknown = 0;
    // Clip·String·배열 파라미터 값 중 재생마다 쥘 수 있는 수(MaxGraphValueHolds)를 넘어 버린
    // 것(누계 — 3.57.31절)이다.
    uint64 graphParameterDropped = 0;
    // 그래프가 재생할 수 없는 clip(압축 디코더 준비 실패 — 디코더 없음 등, 누계
    // — 3.57.34절)이다.
    uint64 graphClipUnsupported = 0;
    // 그래프 Clip Player가 sidecar 청크를 기다리느라 무음으로 낸 출력 frame 수와, 청크·디코드
    // 실패로 끝난 재생 수(누계 — 3.60.4a절)다.
    uint64 graphClipStarvedFrames = 0;
    uint64 graphClipStreamFailures = 0;
    // SoundGraph(3.57.13절): voice가 있는 그래프 재생·인스턴스 수·인스턴스 arena byte(현재값), 살아
    // 있는 인스턴스의 블록 평균·최대 실행 시간(µs), 블록 예산으로 멈춘 재생 수(누계)다.
    uint32 graphVoices = 0;
    uint32 graphInstances = 0;
    uint64 graphInstanceBytes = 0;
    double graphBlockMicroseconds = 0.0;
    double graphBlockMaxMicroseconds = 0.0;
    uint64 graphBudgetStops = 0;
    // 재생 교체(3.57.10절): 적용한 수와 새 인스턴스를 만들지 못했거나 앞 교체가 끝나지 않아 버린
    // 수(누계)다.
    uint64 graphReplacements = 0;
    uint64 graphReplaceFailures = 0;
    // Debug Log 기록 중 재생 로그 링(SoundGraphLogCapacity)이 가득 차 버린 수(누계 — 3.57.44절
    // f7a2)다.
    uint64 graphLogDropped = 0;
    // Get WaveTable From Bank가 버퍼보다 큰 bank를 섞지 못하고 floor entry를 낸 수(누계 —
    // 3.57.47절 f10e1, 늘어날 때 Warning)다.
    uint64 graphWaveTableUnblended = 0;
    // Send·Receive 채널 테이블(MaxGraphTransmitChannels)이 가득 차 잇지 못한 주소 수(누계 —
    // 3.57.44절 f7b)다.
    uint64 graphTransmitRejected = 0;
    // 그래프 신호 버스 Read·Write(3.57.44절 f7d): 산 patch 수(현재값), Read 링이 모자란 블록·Write
    // 링이 가득 차 버린 블록·버스나 patch 칸이 없어 잡지 못한 patch 수(누계)다.
    uint32 graphBusPatches = 0;
    uint64 graphBusUnderruns = 0;
    uint64 graphBusDropped = 0;
    uint64 graphBusRejected = 0;
    // 그래프 Wave Writer(3.57.44절 f7f): 열린 파일 수(현재값), 파일에 쓴 frame·쓰기 링이 가득 차
    // 버린 frame·파일 열기·쓰기 실패 수(누계)다.
    uint32 graphWaveFiles = 0;
    uint64 graphWaveFrames = 0;
    uint64 graphWaveDropped = 0;
    uint64 graphWaveFailures = 0;
    uint64 signalBusDropped = 0;
    uint64 signalBusChannelMismatches = 0;
    // 공간화(3.55.5절): plugin voice·Soundfield voice·앰비소닉 버스 수(현재값), plugin을 쓰지 못해
    // 패닝한 재생·4채널이 아니라 무시한 앰비소닉 마커·공간 파라미터를 못 읽은 블록 수(누계)다.
    uint32 spatializerVoices = 0;
    uint32 ambisonicVoices = 0;
    uint32 ambisonicBuses = 0;
    uint64 spatializerFallbacks = 0;
    uint64 ambisonicsIgnored = 0;
    uint64 spatialParamsStale = 0;
    // 믹서의 읽지 않은 누적을 읽지 못해 커서 진행을 다음 묶음으로 미룬 수다(누계 — 3.44.6절).
    uint64 cursorUnreadRetries = 0;
    // 버스(3.45.8절): 지금 plan에 든 버스 수(Master 제외), plan 게시 수·미채택이 차서 미룬 수,
    // 칸 부족 대체 수, 스냅숏 사이 부모 순환 수, send 수 초과로 버린 재생 수(누계)다.
    uint32 liveBuses = 0;
    uint64 busPlanPublishes = 0;
    uint64 busPlanRetries = 0;
    uint64 busCapacityFallbacks = 0;
    uint64 busParentCycles = 0;
    uint64 droppedBusSends = 0;
    // 버스 효과(3.47.6절): 지금 잡은 효과 수(놓기 대기 포함)·꼬리를 기다리는 버스 수(현재값), 효과
    // 재생성 수(프리셋 열·delay 최대 길이 변경)·만들기·칸 실패 수, key 버스를 쓰지 못하고 입력을
    // key로 쓴 효과 수(효과마다 한 번 — 누계)다.
    uint32 liveEffects = 0;
    uint32 drainingBuses = 0;
    uint64 effectRebuilds = 0;
    uint64 effectCreateFailures = 0;
    uint64 effectKeyFallbacks = 0;
    // 소리마다 거는 효과(3.72.3절): 지금 잡은 효과 수, 원본이 끝나고 꼬리만 나는 재생 수(현재값),
    // 효과를 만들지 못해 체인 없이 낸 수, voice 여유를 지키려고 자른 꼬리 수(누계)다.
    uint32 liveVoiceEffects = 0;
    uint32 tailPlaybacks = 0;
    uint64 voiceEffectFailures = 0;
    uint64 tailCuts = 0;
    // convolution(3.56.7절): 지금 convolution 효과 수·그 분할 합·공유 분할 메모리 byte(현재값),
    // 마지막·최대 분할 생성 시간(μs — 캐시 적중은 세지 않는다)이다.
    uint32 convolutionEffects = 0;
    uint32 convolutionPartitions = 0;
    uint64 convolutionImpulseBytes = 0;
    uint64 convolutionBuildMicroseconds = 0;
    uint64 convolutionBuildMaxMicroseconds = 0;
    // 리버브(3.48.3절): 지금 리버브 send를 실은 재생 수, 지금 게시한 wet·끝 프리셋 키·bypass를 잡아
    // 둔 단계 수(현재값), 시작한 전환 수(누계)다.
    uint32 reverbSends = 0;
    float reverbWet = 0.0f;
    uint64 reverbPresetKey = 0;
    uint32 reverbBypassHolds = 0;
    uint64 reverbTransitions = 0;
    // 장치 리버브 영역 id(0 = 영역 없음 — 3.48.5절)다.
    uint64 reverbZoneId = 0;
};

// 버스 meter 한 줄이다(3.49.3절 — key 0은 Master, 값은 지난 묶음 이후 최대 peak·RMS 선형). 버스
// 체인에 convolution 효과가 있으면 첫 효과의 분할 수·지연 frame·출력 방식(audio::
// ConvolutionOutputMode 번호)을 싣는다(3.56.7절).
struct AudioBusMeterSample {
    uint64 key = 0;
    float peak = 0.0f;
    float rms = 0.0f;
    bool convolution = false;
    uint32 convolutionPartitions = 0;
    uint32 convolutionLatency = 0;
    uint8 convolutionOutput = 0;
    // 버스 에셋이다(Master와 엔진 리버브 버스는 null)와 지금 도는 효과 수다(바뀌는 중이면 앞 체인도
    // 센다).
    AssetId asset{};
    uint32 effects = 0;
};

// 신호 버스 meter 한 줄이다(3.61.5절). 크기는 AudioBusMeterSample과 같이 잰다.
struct AudioSignalBusMeterSample {
    uint64 key = 0;
    AssetId asset{};
    uint32 channels = 0;
    // StartSignalBus로 켠 버스다.
    bool manual = false;
    // 이 버스의 소리를 읽는 수다: SignalBusSound 재생, envelope follower, 그래프의 읽기 노드, 게임
    // 쪽 듣기.
    uint32 readers = 0;
    float peak = 0.0f;
    float rms = 0.0f;
};

// sidecar 청크 캐시 계수다(Docs/Design/AudioSystem 3.46.9절 —
// AudioEngineSubsystem::ChunkCacheStats).
struct AudioChunkCacheStats {
    uint64 limitBytes = 0;
    // 지금 버퍼 byte 합(읽는 중 포함)과 그중 상한을 넘은 byte다(현재값).
    uint64 usedBytes = 0;
    uint64 overcommitBytes = 0;
    uint32 entries = 0;
    // Retain 고정이 있는 항목 수다(현재값 — 3.46.10절).
    uint32 retainedEntries = 0;
    // 낸 읽기 수, Ready 항목을 바로 준 수, 미리 읽기 거부 수, 읽기 실패 수(종료 취소 제외), 내보낸
    // 항목 수, Trim이 지운 주인 없는 항목 수다(누계).
    uint64 reads = 0;
    uint64 hits = 0;
    uint64 denials = 0;
    uint64 readFailures = 0;
    uint64 evictions = 0;
    uint64 trimmed = 0;
};

} // namespace rocks
