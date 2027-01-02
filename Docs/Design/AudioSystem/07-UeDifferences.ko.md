## 7. UE와 다르게 정한 점

| 항목 | UE 5.8 | Rocks | 이유 |
|---|---|---|---|
| 모듈 의존 | Engine과 AudioMixer가 서로 의존 | `Audio` ← `EngineAudio` 단방향, `Audio`는 Object를 모름 | 믹서를 Object 없이 시험·재사용 |
| 런타임 코덱 | BINKA·RADA·OGG·ADPCM·PCM·Opus | PCM·ADPCM·Opus | 독점 코덱 제외, Vorbis는 Opus로 대체 |
| 기본 코덱 | `ProjectDefined` → 모든 플랫폼 BINKA(`PlatformSpecific`이면 ini 형식) | Opus(짧은 clip ADPCM) | 위와 같음 |
| 임포트 디코더 | libsndfile | 형식별 참조 구현 + minimp3, SIMD 고정 | LGPL 회피, 기기 간 결정성 |
| 원본 bulk | 16비트 교차 WAV byte(헤더 포함) | 24비트·float 정밀도 유지 planar PCM | 고해상도 원본 보존 |
| 소스 렌더 병렬 | 기본으로 소스별 step을 task로 띄우고 `Wait`(`FAudioRenderScheduler` — `au.UseRenderScheduler` 1, `au.DisableParallelSourceProcessing` 0) | 단일 AudioRT가 차례로 렌더 | AU9d2 측정(3.50.11절)에서 voice 128 + 스트림 8도 p99.9 19%·over50 0이라 필요 없고, task 대기로 생기는 AudioRT 지연 변동을 피한다. 모바일 측정에서 기준을 넘으면 다시 연다 |
| 박자 시계 위치 | Quartz 시계를 렌더 블록마다 tick | 제어 쪽 해석적 상태(tempo 구간 목록), 명령은 mix frame으로 믹서 정렬 pending에 | AudioRT 일을 늘리지 않고 같은 frame 정밀도, 오프라인 재현(3.52.2절) |
| 박자 대기 명령의 tempo 변경 | 기한을 다시 계산하지 않음(비율이 늘 1 — 결함) | 확정 전 대기 명령은 다시 계산, 확정 뒤는 고정 | UE 결함 수정 |
| 박자 재생의 voice | 기본으로 즉시 voice를 잡고 일시정지(`au.Quartz.bAlwaysTakeVoiceSlot` 1) | 기한까지 voice 없음(BeatPending), 확정 때 평소 수락 | voice 상한을 대기 재생이 차지하지 않게 |
| 박자 재생 준비 늦음 | 준비 뒤의 경계로 조용히 밀림 | 준비 티켓을 미리 쥐고, 늦으면 `Rescheduled`(사유)·notReady 정책 | 조용한 대체 금지 |
| 박자 통지 | 메트로놈 선행 통지 없음, 시계 쪽 AboutToStart 고정 40 ms | 구독별 선행 통지·이동 정정 `Moved`, AboutToStart는 확정 여유 | 화면·게임 반응을 박자에 맞추기 |
| 복합 박자 pulse | 넘쳐도 Warning만 남기고 자르지 않음, bar를 덜 채운 자투리는 남겨 beat 격자가 bar에서 어긋남 | 넘치면 bar에서 자르고, 자투리는 짧은 pulse 하나로 채워 bar를 정확히 채움(칸 64 넘으면 CapacityExceeded) | UE 결함·경고 문구와 동작 불일치 수정 |
| bar보다 긴 길이의 BarRelative | bar 단위로 바꾸며 tick과 bar 단위가 섞인 식 | 지금부터 세기(CurrentTimeRelative)와 같음 | UE 식이 단위가 맞지 않음 |
| 박자표 변경 뒤 격자 | 각 길이의 남은 frame을 이어 감(bar와 맞지 않는 길이는 transport 시작 격자 유지) | 다음 bar부터 새 박자표, 모든 격자를 그 bar 시작에서 다시 셈 | 박자표 구간 기준점 하나로 계산 |
| 박자 시계 상한·headless | 시계·명령·큐 무제한, 장치 없으면 게임 시간 시계 | 시계 32·명령 256·구독 64, 오디오 출력 없는 실행은 NotReady | 고정 용량·할당 없음, mix clock 없는 시계는 박자 재생과 맞지 않음 |
| 모듈레이션 갱신 위치 | 렌더 콜백마다 렌더 스레드(`ProcessModulators`), 버퍼마다 선형 fade | 제어 쪽 묶음마다, 모듈레이터가 걸린 값은 묶음 간격 길이로 ramp, dt 상한 0.1 s | AudioRT 일을 늘리지 않음. 게임 스레드가 멈추면 LFO·fade가 그만큼 늦다(3.53.5절) |
| bypass·없는 모듈레이터 | 대상에서 1.0으로 읽어 섞음(HPF면 20 kHz, Bipolar면 +6 반음) | 건너뜀 | UE 결함 수정 |
| patch 기본값 | sample-and-hold 자리로 한 번 더 섞음(동작하지 않는 S&H 코드) | 한 번만, S&H 필드 없음 | UE 결함 수정 — 항등 기본값이면 같다 |
| AD 엔벨로프 | attack 곡선 인자 무시(늘 선형), 표본 수를 int(1/dt)로 셈, loop 경계 한 갱신 유지 | attack 곡선 적용, 시간으로 셈 | UE 결함 수정 |
| LFO RandomSampleHold | `FRand`, 걸음 수로 다시 뽑음 | 생성기 키 씨앗의 결정적 난수, 1/frequency초마다 | 오프라인 재현 |
| 전역 버스 값 해제 fade | 준 fade를 무시하고 단계의 옛 release 사용 | 준 fade로 release | UE 결함 수정 |
| `IsControlBusMixActive` | duration으로 스스로 꺼져도 참 | 제어 쪽 통지로 거짓 | UE 결함 수정 |
| 모듈레이션 Solo·전역 값 재설정 | Solo는 해제 중 믹스를 되살리지 않음, ClearGlobal 뒤 SetGlobal은 새 믹스(옛 것은 release 계속) | 해제 중 믹스·전역 값 믹스를 현재 값에서 되살림 | 같은 버스에 믹스 둘이 겹쳐 값이 튀지 않게 |
| 신호 버스 재생 voice 사이 지연 | 렌더 스케줄러 의존 순서로 깊이와 상관없이 지연 0(순환만 한 블록), 이전 경로 되먹임은 원본 버스의 지난 블록 날것 | 보통 voice → 버스 → 재생 voice는 지연 0, 재생 voice의 신호 send는 다음 블록(단마다 한 블록) — 처리된 출력을 보냄 | AudioRT 한 스레드 차례 렌더, 순서와 무관한 결정성(3.54.3절) |
| PreEffect 신호 send의 정지·일시정지 | 사본이 정지 fade 앞이라 버스 쪽이 뚝 끊김 | 정지 fade·일시정지 gain을 사본에도 곱함(재생 볼륨은 빼고) | 클릭 제거 |
| 신호 버스 envelope follower | 제어율 patch pop(최대 한 블록 늦음), 패치 연결이 멈출 수 없는 수동 버스를 남김, 버스 Stop 뒤 마지막 값에 멈출 수 있음 | AudioRT 블록 끝 값을 게시, 생성기 참조로 버스 수명, Stop 뒤 자동 버스로 남아 0으로 내려감 | 결정성·수명 정리 |
| 수동 Stop의 신호 버스 재생 voice | fade 없이 즉시 멈춤 | 짧은 정지 fade | 클릭 제거 |
| 모듈레이션 걸린 재생의 반응 | 소스 볼륨 등을 렌더 버퍼마다 fade | 모듈레이터가 걸린 재생·버스는 모든 게시 값을 묶음 간격 ramp로 잇는다(감쇠·차폐 변화도 최대 한 묶음 늦음) | 묶음 주기 갱신의 계단 제거(3.53.5절) |
| 모듈레이션 hitch | 렌더 시간으로 계속 진행 | 묶음 dt 상한 0.1 s — 넘는 시간은 버려 믹스 duration·fade·LFO가 그만큼 늦게 끝남 | 묶음 주기 갱신(3.53.5절) |
| 모듈레이터 설정 변경 | 기존 proxy는 고치지 않음(`UpdateModulator` 따로) | 새 revision 스냅숏이 오면 상태를 두고 설정 교체 | 스냅숏 원칙과 맞춤 |
| 버스 address 필터 | 한쪽이 끝나면 맞음(접두 일치), 괄호 판정 색인 결함 | OSC 1.0 전체 일치 | UE 결함 수정 |
| 모듈레이션 매개변수 등록 | 짧은 이름 전역 등록부(같은 이름이면 덮어씀), 엔진 대상 매개변수를 설정에서 교체 | `ObjectRef`·값 복사, 엔진 대상 매개변수 고정 | 이름 충돌 제거 |
| 장치 backend | 플랫폼별 직접 구현 | miniaudio 저수준 장치 IO(같은 인터페이스로 직접 구현 추가 가능) | 초기 구현·검증 비용 |
| 기본 블록 | 1024 frame, 블록 = 콜백 크기 | 256 frame, 콜백 크기와 다를 수 있고 링 칸 수를 계산 | 계획 §18 지연 목표, backend가 콜백 크기를 정하는 경우 |
| 렌더 깨우기 | `FEvent` | 잠금 없는 `RealtimeWakeSignal` | 장치 콜백과 AudioRT의 우선순위 역전 방지 |
| 리버브 bypass 전환 끝 | early·late 이력 즉시 지움(꼬리 잘림) | 꼬리 에너지가 임계 아래로 머문 뒤 지움 | 꼬리 보존 |
| 블록 안 offset | Quartz 예약만 | 모든 시작·정지 | 결정적 시각과 시험 |
| 리버브 보간 진행률 | 벽시계(`FApp::GetCurrentTime`), 게임 틱 단위 | mix clock frame, 블록 단위 | 오프라인 렌더 결정성 |
| Android | OpenSL ES만 | AAudio 우선(miniaudio), 없으면 OpenSL ES | AAudio가 현재 권장 API |
| 실행 판정 | `FApp::CanEverRenderAudio` 정적 지역 변수 | `RunTraits` 값 | AppInfo 설계(명령줄 고정 시점 명시) |
| 오류 | `check`·로그 | `Result`, 원래 OS 오류 코드 보존 | Rocks 원칙 |
| 렌더 명령 경로·슬롯 재사용 | 오디오 스레드 → 렌더 스레드 이중 버퍼(잠금 교체)·MPSC 큐, source id는 FIFO 순서에 기대 바로 재사용 | 정렬 pending 배열 + 잠금 없는 seqlock·mailbox·epoch, generation·ACK로 재사용(3.23절) | 예약 명령 정렬이 FIFO를 깨므로, 대기 금지 |
| ADPCM 블록 배치·계수 | 채널마다 블록을 끝까지 이어 붙임, 인코더 계수 색인 0 고정 | 블록 묶음마다 채널 교차, 블록마다 7개 계수 중 오차 최소 | 청크 독립 디코드(3.11.3절), 음질 — 디코더 형식은 같다 |
| 파라미터 ramp | 블록 단위 보간(블록 크기에 따라 길이가 다름) | 명령의 `rampFrames`(기본 256), 채널 이득도 frame 단위 ramp | Q와 무관한 같은 출력(3.22.4절) |
| 마스터 출력 | dynamics 없음, 출력 clamp ±1 | limiter(−1 dBFS, 지연 0) + clamp ±1 | 3.6절 limiter, AU2 int16 변환 |
| 렌더 FP 환경 | 기존 설정 + FTZ(`FScopedFTZFloatMode`) | 결정적 기준(nearest-even·trap 끔) + FTZ, 실행 함수 방식 | compiler 재배치 방지, 결정성 |
| dynamics 계수·지연 계산 | float(`FMath::Exp`, `CeilToInt(ms·fs/1000.0f)`) | double 계산 뒤 float(계수 ulp 차이, 정수 경계에서 지연 1 frame 차이 가능 — 예: 0.020833334 ms에서 UE 1, Rocks 2) | 결정적 기준값 대조 |
| dynamics 비유한 key | 거르지 않음(엔벌로프가 NaN에 갇힘) | 0으로 봄, ratio < 1e-8·gain ±96 dB 밖 거부 | 마스터 limiter 무력화 방지 |
| 런타임 리샘플러 위치 | 16.16 고정소수점(`RuntimeResampler.cpp:17`) | 32.32 고정소수점(3.20.5절) | 비율·위치 정밀도(16.16은 비율 오차 2^-17), 블록 분할과 무관한 bit 동일 출력(결정적 시험) |
| 방위각 경계 | 정왼쪽(x = 0·y < 0) 90°, 정후면(x < 0·y = 0) 0°, 수직(수평 성분 0) 90°(경계 결함) | 270°·180°·0°(atan2와 같음, 수직은 정면) | 결함 수정, 다른 방향은 같음 |
| 5.1 서라운드 쌍 | 장치 마스크(Windows 기본 BL·BR 210°·150°) | 패너는 SL·SR 250°·110° 고정, 장치에 SL·SR이 없으면 SL·SR 칸을 장치 BL·BR로 잇는다(3.50.3절) | ITU-R BS.775 배치, 내부 순서 고정(3.3절) |
| 3·5·7채널 출력 | 실험 행렬로 그 채널 수 그대로 | 아래 레이아웃(Stereo·Quad·5.1)으로 맞추고 남는 장치 칸 0(3.50.3절). LFE 없는 5.0·7.0 장치는 Quad(FC는 2D 맵이 앞 두 칸에 0.707로 섞는다) | 지원 배치 다섯으로 시험 범위 한정 |
| 다채널 임포트 순서 | 채널 수로만 정함(마스크 무시), 7.1은 출력 칸 순서(BL BR SL SR)와 상쇄해 맞음 | 마스크·표준 순서로 위치를 정해 내부 순서로 바꿈, 배치 밖 위치 마스크는 표준 순서 + 경고, AIFF 다채널 거부(3.50.5절) | 위치 기반 장치 대응과 맞춤, 표준 7.1 파일의 side·back 뒤바뀜 방지 |
| 4채널 ambiX·FuMa | 앰비소닉으로 다룸 | Quad로 봄(앰비소닉은 AU10 soundfield) | 범위 |
| 장치 채널 상한 | 장치 칸 수 그대로(위치 배열) | 앞 16칸만 위치를 보고 나머지 0(3.50.3절) | 고정 테이블·무할당 콜백 |
| 다채널 스트림 슬롯 | 소스마다 디코드 버퍼를 따로 잡아 다채널 동시 재생 수는 voice 상한만 따름 | 2채널 풀과 8채널 넓은 풀(`audio.stream.widestreams`, 기본 16)을 미리 잡아 넓은 풀 크기가 다채널 동시 재생의 상한(3.50.7절 — AU9a1의 ADPCM·통째 디코드 임시 대체는 해제) | AudioRT·디코드 무할당, 링 메모리 |
| HPF 계수 | `FastTan` 근사 | `PlatformMath::Tan` | 정확한 기준값 대조 |
| 다채널 분리 임포트 | `_L`·`_R` 파일 묶음 임포트 | 받지 않음 | 수요 생기면 |
| 파일 loop 구간 | `USoundWave` looping은 늘 파형 전체, `smpl` loop는 cue point(loop region)로만 남고 믹서가 쓰지 않는다 | looping이면 사용자 `loopOverride` > 파일 loop > 전체(개정 33, 3.36.2절) | intro + loop 음악을 그래프 없이 |
| 원본 bulk 정밀도 | 16비트 교차 WAV byte | 디코드 PCM planar, Int16·Int24·Float32(3.10.1절) | 24비트·float 원본 정밀도 유지 |
| 합성 사운드 에셋 | Sound Cue(`USoundNode` 트리)와 MetaSounds 둘 다 | `SoundGraph`(MetaSounds 대응) 하나 | UE도 새 작업은 MetaSounds가 주력이고 Sound Cue 기능(랜덤·레이어·switch·지연·loop)은 그래프 노드로 덮인다. 두 체계를 따로 유지하지 않는다(AD29) |
| Opus 플랫폼 rate | `bResampleForDevice`면 Opus도 등급 rate(8·12·16·24·48 kHz 중)로 인코드 | Opus 플랫폼 데이터는 늘 48 kHz, 등급 rate는 PCM16·ADPCM만 | 디코더·청크 규칙을 rate 하나로 둔다(3.32절), byte는 품질 배수로 줄인다(3.39.3절) |
| 짧은 loop 디코드 | non-streaming은 길이와 상관없이 `DTYPE_RealTime`(`AudioDevice.cpp:7027`), loop는 디코더 seek | loop 길이가 1 s(`StreamMinLoopSeconds`) 미만인 looping clip은 로드 때 통째 디코드(3.40.3절) | 스트림 디코더가 바퀴마다 loop 시작을 다시 열고 pre-roll을 디코드하므로(3.40.2절) 짧은 loop의 비용 상한 |
| voice 상한 동률 | 볼륨 가중 우선순위 `Sort`(안정 정렬 아님 — 동률 순서 미정) | 동률은 먼저 수락한 재생이 voice를 갖는다(3.41.1절) | 결정적 출력·시험 |
| SeekRestart 위치 | voice가 있던 wave에서만 기록(`AudioVirtualLoop.cpp:129–152`) — 수락 때부터 가상이던 loop는 처음부터, 상한으로 빠졌던 loop는 낡은 `SeekRestartTimes`(`SoundWave.cpp:3720–3733`) | 언제나 논리 커서(pitch 적분)에서, `ResumeFadeFrames` 256 fade-in(3.41.1·3.41.3절). Restart는 UE처럼 `startFrame`부터 | 정식 기능, 가운데 시작의 끊김 방지(UE 믹서 초기 ramp 여부는 미확인) |
| 동시 발음 재시작 간격·ducking·steal fade 시간 | 실시간(`FPlatformTime`)·게임 delta | mix clock frame(3.41.2절) | 오프라인 렌더·Inline 시험 결정성 |
| 동시 발음 그룹 목록 순서 | `RemoveSwap`으로 지워 순서가 섞임 | 수락 순을 지킴(3.41.2절) | `StopOldest` 동률·cull 동률이 결정적 |
| 2D 재생의 동시 발음 거리 | ActiveSound Transform 위치로 잼 | 위치가 없어 0(3.41.2절) | NonSpatial 재생은 위치를 갖지 않는다 |
| 기본 동시 발음 | `UAudioSettings::DefaultSoundConcurrency`(BaseEngine.ini에서는 비어 있음) | 두지 않음 — 그룹 없는 사운드는 제한 없음(3.41.2절) | 필요해지면 프로젝트 설정 개정 |
| voice 상한 단위 | render cost 합(`au.EnableRelativeRenderCostVoiceLimit` 1, wave 1.0) | 개수(3.41.1절) | wave만 있는 동안 같다. SoundGraph(AU10)에서 다시 본다 |
| 여유 부족 때 정지 중 voice 끊기 | `StopNow`(fade 없음 — `AudioDevice.cpp:4377–4446`), 동률이면 배열 앞쪽, 정지 중 voice가 없으면 loop 아닌 voice·아무 voice | 64 frame fade(`MinStopFadeFrames`), 동률이면 먼저 수락한 재생, 정지 중 voice만(스트림 슬롯 부족이면 스트림 clip을 쥔 것만 — 3.41.1절) | 끊김 방지·결정성, 자리 안 활성 voice는 상한 정렬이 지킴 |
| 최대 가청 거리의 거리 배수 | 없음(`GetMaxFalloffDistance`) | `falloffDistance ÷ distanceScale`(3.41.3절) | Rocks 감쇠 평가의 `distanceScale` 칸과 같은 끝 |
| 분류 값의 계산 단위 | 장치에 등록된 분류 전체를 프레임마다 에셋 값으로 되돌려 계층·믹스를 적용(공유 값 — 에셋 변경이 재생 중 소리에도 바로 닿는다) | 재생마다 수락 때의 분류 사슬 스냅숏으로 같은 식을 계산(3.43.2절) | 스냅숏 원칙(3.35.3절) — 에셋을 고치면 새 재생부터. 결과는 같은 사슬이면 같다 |
| 분류 없는 재생 | 프로젝트 `DefaultSoundClass`(설정이 비면 분류 없음) | 엔진 기본 분류(`SetDefaultCategory`, 호스트가 단다) 또는 분류 없음(3.43.1절) | 프로젝트 설정 로드는 호스트 몫이다 |
| 분류별 사용자 볼륨 | 엔진 기능 없음(사용자 믹스 `SetSoundMixClassOverride` 관행) | CVar 넷(`audio.volume.music`·`effects`·`dialogue`·`interface`)을 분류 `userVolume`으로 곱함(3.43.3절) | 게임마다 같은 관행을 엔진이 준다. 믹스가 사용자 값을 바꾸지 않는다 |
| always-play 동률 | 모두 `FLT_MAX/4`라 불안정 정렬이 순서를 정함 | 먼저 수락한 쪽(3.43.4절) | 결정적 출력·시험 |
| 수락 직후의 분류 always-play | wave instance 전이라 첫 동시 발음 평가에서 보이지 않음(`ActiveSound.cpp:1908–1929`) | 수락 때부터 사슬 값으로 봄(3.43.4절) | 사슬 스냅숏이 수락 때 이미 있다. 첫 평가만 다르다 |
| 믹스 다시 걸기(fade-out 중) | `duration ≥ 0`은 `FIS = now`·FIE를 고치지 않아 바로 t = 1, `duration < 0`은 `1 − t`로 역전(`AudioDevice.cpp:2744–2763`) — 레벨이 튄다 | 지금 레벨에서 이어 fade-in(`FIS = now − t × fadeIn`, 3.43.7절) | 튀는 것은 UE 결함으로 본다 |
| fade-out 중 믹스를 base로 | 바로 t = 1 | 다시 걸기 규칙(연속, 3.43.7절) | 같은 이유 |
| override·분류 거리 배수 fade 시간 | device delta(0.5 s로 자름 — `AudioDevice.cpp:7394–7398`) | mix clock(자르지 않음 — 3.43.7절) | 오프라인 렌더·Inline 시험 결정성. 끊긴 프레임에서만 다르다 |
| 차폐 질의 시점 | 기본은 매 검사 동기 trace(`au.UseAsyncOcclusionTraces` 0 — `ActiveSound.cpp:25–27·1602`) | 첫 검사만 Play 때 동기, 이후는 제어 쪽 요청 → 게임 쪽 공급자 → 명령 왕복(3.42.7절) | 제어 쪽은 게임 스레드에서 질의할 수 없다. 결과가 한 프레임 이상 늦다 |
| 첫 차폐 검사의 focus 볼륨 조건 | 첫 검사도 parse 안이라 focus 볼륨 뒤 `Volume > 0`일 때만(`ActiveSound.cpp:2178`) | Play 때 게임 쪽에서 하므로 focus 볼륨을 보지 않는다(3.42.8절) | 게임 쪽은 focus 계수를 모른다. 이후 검사는 같은 조건이다 |
| focus 첫 갱신 보간(`InitializeFocusFactorOnFirstUpdate` 0) | 첫 parse의 게임 delta만큼 움직인다 | 첫 갱신이 수락과 같은 묶음이라 dt 0 — 다음 묶음부터 움직인다(3.42.8절) | 수락과 첫 갱신을 같은 묶음에서 한다. 한 묶음 차이다 |
| 차폐 보간 시간 | `FDynamicParameter`가 게임 delta로 진행, 값은 한 프레임 늦게 읽음 | mix frame으로 세고 그 묶음 값을 씀(3.42.7절) | 오프라인 렌더·Inline 시험 결정성 |
| focus 보간 dt | 게임 delta | 묶음 사이 mix frame(3.42.5절) | 같은 이유 |
| 스테레오 spread의 영거리 방위각 | L 90°·R 270°(`AudioMixerSource.cpp:2187–2188` — 좌우가 바뀜) | L 270°·R 90°(3.42.6절) | 좌우를 맞춘다. 비공간화 반경이 0이면 이 거리에서 출력이 다르다 |
| Cone 원점에서의 방향 | 0 벡터 정규화 → `acos(0)` = 90° | 원뿔 안(θ = 0)으로 본다(3.42.2절) | 정의되지 않은 방향 — 원뿔 소리가 원점에서 끊기지 않게 |
| 공기 흡수 거리 구간 | Min > Max도 받음(로그 사상이 깨짐 — `Dsp.h:337–345`) | `InvalidArgument`(3.42.1절) | 잘못된 설정을 에셋 검사에서 막는다 |
| 빈 retrigger 그룹 | 비어도 영구히 남음 | 간격이 지나면 지움(3.41.2절) | 동작은 같고 테이블이 쌓이지 않음 |
| cull로 가상이 된 loop의 그룹 멤버십 | 원래 ActiveSound가 steal fade를 마칠 때까지 그룹에 남음(가상 사본은 그룹 밖 — `SoundConcurrency.cpp:1066–1104`) | 바로 그룹에서 빠짐, voice는 분리 목록에서 fade(3.41.2절) | 분리 voice는 재생 기록이 아니라 그룹 링크를 쥐지 않는다. fade 동안 cull 수가 하나 적다 |
| 가상 강제 검사 범위 | 리스너 이동이 크면 장치의 모든 가상 loop(`AudioDevice.cpp:3479–3488`) | 크게 움직인 리스너의 scene 재생만(3.41.3절) | World마다 리스너가 따로라 다른 World 재생을 볼 이유가 없다 |
| 빼앗겨 가상이 된 loop의 fade 중 voice | 원래 ActiveSound가 fade 중에도 공간 갱신 | 떼어 낼 때의 파라미터에 고정, scene 해제 때 짧게 끊음(3.41.3절) | 분리 voice는 기록이 없다. fade는 길어야 `voiceStealReleaseTime` |
| 살아 있는 재생 수 | 제한 없음(ActiveSound 배열) | `MaxPlaybacks` 1024(voice 없는·가상 포함), 그룹 8개·활성 그룹 1024 | 고정 용량 테이블(3.35.4절) |
| 정지 fade 중 voice의 경쟁 | stopping이면 `v × P − 101`로 정렬에 남음 | 정지·steal fade 중인 재생은 경쟁하지 않고 voice를 끝까지 쥠, 상한 수에 세지 않음(3.41.1절) | 별도 stopping 풀(UE `NumStoppingSources`)과 같은 자리를 믹서 여유 voice가 받음 |
| 장면 일시정지의 범위 | 장치 전체 + `IsGameOnly`(`AudioDevice.cpp:4113–4157`) | scene마다, 엔진 scene은 멈추지 않음(3.44.1절) | World마다 pause가 따로다 |
| pause 중 UI 소리의 재생 시간 | 게임이 멈추면 UI 소리의 `PlaybackTime`도 멈춤(`AudioDevice.cpp:4311–4329`), fader 동결은 컴포넌트 `bIsUISound`만 봄 | 실효 UI 값(옵션 OR 분류) 하나로 voice·시계를 함께 판정, UI는 모두 흐름(3.44.2절) | 한 판정이 두 갈래로 갈리지 않게 |
| pause 중 정지·steal fade | steal fader·FadeOut은 멈춤(delta 0), Stop은 pause를 풀고 512 frame 꼬리(`AudioMixerSource.cpp:1182–1189`) | fade는 mix 시계로 진행해 무음으로 끝남, 꼬리 없음(3.44.3·3.44.5절) | pause 중 소리가 새지 않고 자원이 제때 풀린다 |
| pause·해제 | fade 없이 source를 건너뜀(`AudioMixerSourceManager.cpp:2059–2071`) | `PauseFadeFrames` 64 frame fade(3.44.5절) | 클릭 방지 |
| 재생이 끝난 알림과 `autoDestroy` | 컴포넌트를 파괴한 뒤 `OnAudioPlayStateChanged`를 알림(`AudioComponent.cpp:1203–1242`) | 알린 뒤 파괴. 알림 안에서 다시 `Play`하면 파괴하지 않음(3.63.7절) | 파괴한 객체는 알림을 내지 못함 |
| 재생별 pause 중 시계 | `ActiveSound::bIsPaused`여도 `PlaybackTime`은 device delta, fader는 game delta로 진행(`AudioDevice.cpp:4227–4231·4311–4329`), Stop은 pause를 풀고 512 frame 꼬리 | scene pause와 같이 record 시계 동결, Stop은 꼬리 없음(3.58.2절) | 풀린 뒤 fade·ramp가 멈춘 곳에서 이어지고, pause 중 소리가 새지 않는다 |
| 엔진이 두는 submix | Main·BaseDefault·Reverb·EQ 필수 submix 에셋(`ERequiredSubmixes`) | Master 하나(AU7h부터 `ReverbReturn`), Master 값·BaseDefault는 `SetMasterBus`·`SetBaseDefaultBus`(3.45.2절) | EQ는 레거시, 나머지는 같은 역할 |
| source당 send 수 | 제한 없음(`TArray`) | `MaxVoiceSends` 8(기본 send 포함), 넘으면 뒤쪽을 버리고 Warning·계수(3.45.7절) | AudioRT 고정 테이블 |
| submix 수 | 제한 없음 | 믹서 칸 `maxBuses`(기본 64), 모자라면 send를 버리고 기본 버스는 Master로 — Warning·계수(3.45.8절) | 미리 잡은 버퍼 |
| submix 인스턴스 수명 | 에셋이 로드된 동안 장치에 등록 | 재생 라우팅이 참조하는 동안(AU7g부터 꼬리까지), 실행 배수는 키로 따로 유지(3.45.8절) | 고정 칸을 쓰는 만큼만 차지 |
| background mute | 마스터 볼륨(비활성 창 배수 포함)이 거의 0이면 처리 뒤 버퍼를 바로 0으로 채움(`AudioMixerDevice.cpp:1571–1587`) | 같은 조건, output gain을 한 블록 ramp로 0(3.45.8절) | 클릭 방지 |
| 마스터 볼륨 위치 | `PrimaryVolume`을 source volume에 곱함(`AudioMixerSource.cpp:1515`) — 버스 효과 꼬리는 자연 감쇠 | Master 버스 출력 뒤 구간별 마스터 gain 곡선 → limiter(3.45.6절) — 꼬리도 바로 줄어듦 | 블록 중간 `SetMasterGain`의 frame 정확성, 마스터 한 곳에서 처리 |
| submix 깊이·dB 범위 | 깊이 제한 없음, 범위 밖 dB는 자름(`AudioMixerSubmix.cpp:388–390`) | `MaxMixBusDepth` 16, 범위 밖 dB는 `MakeRef` InvalidArgument(3.45.7절) | 고정 사슬, 잘못된 에셋을 검사에서 막음 |
| submix 부모 변경 | 다음 처리부터 바로 옮김 | 같다 — 채택 블록에서 바로 옮김, 교차 fade 없음(3.45.8절) | (기록용) |
| 스냅숏 사이 부모 순환 | 에디터가 막음 | 바뀐 키의 옛 부모 유지 + Warning·계수(3.45.8절) | 실행 중 게시가 막히지 않게 |
| 감쇠 send의 Pre 단계 | 구조체에 단계가 없음(늘 post) | 같은 `MixBusSend`를 쓰고 Pre면 Warning + post(3.45.7절) | 구조체 하나로 통일 |
| 버스가 null인 send | 건너뜀(`AudioMixerSource.cpp` `SendInfo.SoundSubmix != nullptr`) | 에셋 검사에서 `MakePlayable` InvalidArgument(3.45.7절) | 잘못된 에셋을 검사에서 막는다 |
| background mute 조건의 장치 mute | `PrimaryVolume`만 봄(장치 mute는 따로) | 마스터 gain에 장치 mute도 들어가 함께 본다(3.45.8절) | 마스터 gain 한 값으로 판정 |
| 스트리밍 읽기 우선순위 올리기 | `UpdatePriority`가 진행 중 요청에도 효과(ASC 845–856) | `SetPriority`는 아직 제출하지 않은 요청에만 효과(AssetSystem 20.6 7 — 진행 상한 8) (3.46.4절) | 에셋 범위 읽기 제출 큐 구조 |
| 스트리밍 첫 음의 IO | 기본 zeroth chunk = 헤더만(`AudioDerivedData.cpp` 831–832), 첫 오디오 청크 인라인은 플랫폼 옵션 `bInlineFirstAudioChunk`(기본 꺼짐) — 첫 음이 청크 1 IO(또는 Retain·Prime)를 기다림 | 청크 0 = 시작 수위(4096 frame)를 덮는 첫 오디오 청크, 늘 상주(3.46.10절) | 첫 음에 IO가 없다(clip마다 수 KB 상주) |
| 재생 준비 | `PrimeSoundForPlayback`(청크 1만 청하고 완료 callback — `AudioMixerBlueprintLibrary.cpp` 600–625)·`PrimeSound`, 고정·기한·시작 위치 없음 | 준비 티켓: 시작 위치·pre-roll 범위 청크를 pin, `Query` 상태 여섯(기한 `MissedDeadline` 포함), `PlayOptions::notReady`(3.46.11절) | 박자 맞춘 음악 전환·예약 시작(AU10)의 전제 |
| 스트림 굶음 정책 | 없음(렌더 스레드가 디코드를 기다림) | clip 설정 `starvationPolicy` Resume(이어 재생)·Skip(굶은 만큼 원본 위치를 건너뜀), 시작 정책 `SkipToNow`(3.46.11절) | transport가 mix clock을 따라가야 하는 음악 |
| submix EQ 밴드 | 배열 길이 제한 없음, 끈 밴드도 그 값으로 거름(`ProcessAudioFrame`이 `bEnabled`를 안 봄), 밴드 수가 줄어도 지운 밴드를 옛 값으로 계속 거름(`SetEnabled(false)`만 하고 처리는 전체 밴드), 채널 쌍만 처리(mono·홀수 채널 미처리) | 밴드 8개 상한, 켠 밴드만, 모든 채널(3.47.4절) | 고정 크기 POD 파라미터, UE 결함 고침 |
| biquad 상태 회복·계수 이름 | 비유한 상태는 회복 안 됨, a = 분자·b = 분모 | 비유한 상태는 0으로 되돌림, 관례 이름(b = 분자)(3.47.2절) | AudioRT가 NaN 하나로 영구히 막히지 않게 |
| submix delay 길이 옮김 | ease가 채널마다 진행(옮김 시간이 채널 수로 나뉘고 같은 frame의 채널마다 지연이 다름), `FLinearEase`는 마지막 tick에도 목표에 닿지 않음(start + Δ·(D−1)/D에 머묾), 목표가 바뀐 첫 표본은 옛 지연(처리 뒤 세팅) | frame마다 한 번(모든 채널 같은 지연), 처리 전에 다음 값을 써 옮김이 2 frame 이르고 마지막 frame에서 목표에 닿음(3.47.4절) | 설정한 시간·값 그대로 |
| 리버브 효과 Gain 기본·출력 배치 | 구조체 기본 0(새 에셋만 1 — `PostInitProperties`), 출력 2채널 미만은 처리 안 함, 5채널부터 quad(5채널이면 frame 밖에 씀), quad 뒤 짝은 4·5번 칸 = 7.1 장치의 Back | 기본 1, mono 출력 = ½(L + R), 6채널부터 quad, 4·5번 칸 = Rocks 5.1·7.1의 Side(3.47.5절) | 옛 에셋이 없음, mono 버스에서도 리버브가 들림, 결함 고침(7.1에서 리버브 뒤가 Back 대신 Side) |
| submix 자동 비활성 | 무음 판정은 부모 누적 버퍼(형제 소리면 안 꺼짐), 비활성 중 fade·wet·dry 멈춤 | 무음 판정은 그 버스 출력, 비활성 중에도 ramp·체인 fade 진행(3.47.6절) | 결함 고침, 비활성 중 시작한 교차 페이드도 끝난다 |
| 효과 설정 범위 | 범위 밖은 자른다 | 범위 밖은 InvalidArgument(3.47.3절) | 3.45.7절과 같은 방침 |
| 스트리밍 캐시 상한 초과 | 모두 쓰는 중이면 새 청크를 못 얻음 | 재생에 필요한 읽기는 상한을 넘어 할당(`cacheOvercommitBytes`), 미리 읽기만 거부(3.46.4절) | 재생이 영구히 기다리지 않게 |
| send 변화 | `SetSubmixSendInfo`의 level을 다음 버퍼에 바로 씀 | `DefaultParamRampFrames` ramp, 새 send는 0에서, 빠진 send는 0으로(3.45.5절) | 클릭 방지 |
| pause 중 가상 loop의 재생 시간 | device delta로 진행(`AudioVirtualLoop.cpp:302–337`) | 멈춤(3.44.3절) | voice 있는 재생과 같은 시계, 풀린 뒤 이어 듣는다 |
| 스트림 디코드 지연 | 렌더 스레드가 디코드 작업 완료를 기다림(`AudioMixerSourceBuffer.cpp:550` `EnsureCompletion`) — 늦으면 렌더가 멈춤 | AudioRT는 기다리지 않음 — 링이 모자라면 그 voice만 무음(굶음)이고 이어 재생(3.40.1절) | AudioRT 무대기 계약(3.2절), 한 스트림의 지연이 전체 출력을 멈추지 않게 |
| 리버브 전환 시계 | 벽시계(`FApp::GetCurrentTime`) 진행률 — 일시정지·underrun에도 진행 | mix clock frame 진행률, 제어 묶음마다 게시(3.48.3절) | 오프라인 렌더·시험 결정성 |
| 리버브 bypass 단계 끄기 | 전환 끝에 바로 bypass — 남은 꼬리 잘림(`ReverbFast.cpp:46–57`) | 단계별 mix clock 기한(early 0.4 s, late lateDelay + decayTime × 2) 또는 버스 무음 뒤(3.48.3절 AD27) | 꼬리 보존 |
| 리버브 보간 값 범위 | bypass 쪽 0으로 보간한 값을 그대로 변환(`DecayCurve`·clamp가 흡수) | 효과 값 검사 범위로 잘라 게시(3.48.3절) | 값 검사 계약 유지, 차이는 하한 근처뿐 |
| 활성 리버브 동률·volume | `ValueSort` 불안정 정렬, volume > 1은 Warning만 | 동률은 먼저 켠 것, volume [0, 1] 밖은 InvalidArgument(3.48.3절) | 결정성, 범위 계약 |
| 감쇠 리버브 wet 범위 | `ReverbWetLevelMin/Max` 검사 없음, 결과만 [0, 1] | [0, 1] 밖 InvalidArgument(3.48.2절) | 범위 계약 |
| submix 무음 판정 | 처리한 블록 출력으로 셈, 0.1 s | 입력이 들어온 블록은 0으로 돌림(3.47.6·3.48.3절) | 지연 효과의 짧은 소리가 묻히지 않게 |
| 리버브 send와 send 칸 | submix send 수 제한 없음 | voice send 칸 8 — 리버브 send가 감쇠·사운드 send보다 앞(3.48.3절) | 고정 크기 라우팅 |
| 리버브 영역 동률·경계 | priority 불안정 정렬, hysteresis 없음 | 동률은 id 오름차순, 리스너만 10 cm hysteresis(재생 질의는 없음 — 경계 안 재생은 다른 영역일 수 있음, 3.48.5절) | 결정성, 경계 깜박임 방지 |
| World 기본 리버브·안팎 | World마다 | 장치 하나(마지막 SetDefault*) — 여러 World 동시는 마지막 것(3.48.5절) | 장치 리버브가 하나 |
| 영역 효과 교체 대상 | 마스터 리버브 submix 포함 모든 submix | 에셋 버스만(ReverbReturn은 키가 없음) | 엔진 버스 보호 |
| 2D 재생의 영역 send | 재생 transform 위치 영역의 Inside send가 붙음 | 붙이지 않음(위치 재생만 — 3.48.5절) | 2D 재생은 위치가 의미 없음 |
| 영역 안팎 bIsWorldSettings 분기 | 코드는 있으나 값이 늘 거짓이라 실행되지 않음 | 실행되는 동작만 따름 | 같은 결과 |
| 안팎 감쇠와 voice 판단 | InteriorVolumeMultiplier가 VolumeMultiplier에 들어가 가청·볼륨 가중 priority에 반영 | 재생 gain에만 곱함 — 가상화·동시 발음 추정(UpdateEstimates)은 보지 않음(3.48.5절) | 단순화, 필요하면 추정에 넣는다 |
| 출력 녹음 | StartRecordingOutput(ExpectedDuration, Submix) — Reserve 뒤 Stop까지 늘어남, 지정 submix, 16-bit PCM WAV | 고정 길이(초·256 MB 상한), 최종 출력만, float32 WAV(3.49.4절) | 무할당 RT 쓰기, 진단 정밀도 |
| submix meter | envelope follower(attack·release) | 묶음 사이 최대 peak·RMS(3.49.3절) | 진단 단순형 |
| 오디오 trace 기록 스레드 | 렌더 스레드에서도 기록 | 게임 스레드만(3.49.2절) | AudioRT 무대기 계약 |
| 장치 교체의 채널 | 채널 수가 바뀌면 `UpdateDeviceChannelCount`로 믹서 채널 맵을 바로 다시 만듦 | 믹서 레이아웃은 엔진 시작까지 유지하고 다른 장치에는 콜백에서 AC-3 이득 행렬로 줄이거나 넓힘(3.50.8절) | 믹서·제어 상태 재전송 없이 교체 |
| 장치 교체 스레드 | 오디오 렌더 스레드·플랫폼 스레드 | 게임 스레드는 gate만 닫고 장치 작업 스레드가 Stop·Close·Open(3.50.8절) | 게임 프레임 막힘 방지 |
| 오디오 품질 | 시작 때 `AudioQualityLevel` → `QualityLevels[i].MaxChannels`(기본 32), 실행 중 배율 둘(CVar × API)과 `au.SetAudioChannelCount`(시작 때 MaxSources를 늘릴 수도 — 시험용) | 부팅 값은 기기 프로필, 실행 중 `audio.voices.scale`(배율 하나)·`audio.voices.count`(늘리지 않음)와 품질 묶음 `quality.audio`(Rocks 새 묶음)(3.50.9절) | Rocks 설정 층·품질 묶음 체계에 맞춤 |
| 공간화 plugin을 못 쓰는 재생 | 조용히 일반 패닝 | 일반 패닝 + 원인 Warning(사운드마다 한 번)·`spatializerFallbacks` 계수(3.55.2절) | 조용한 대체 금지 |
| 점 소스 FOA 인코드 방향 | radian을 도로 다시 바꾸고 방위·극각이 뒤바뀌며 emitter 회전을 청자 회전처럼 섞음(SOB 384–430, SFR 622–645) | 청자 기준 방향으로 인코드해 decode 왕복이 방위를 보존(3.55.3절) | UE 식은 방향 의미가 맞지 않음 |
| 앰비소닉 버스 장의 기준 | world 고정, 부모로 decode할 때 그 블록 마지막 소스의 청자 회전을 검 | 청자 기준 장(소스를 넣을 때 청자 × 소스 회전), 부모로는 회전 없이 decode(3.55.3절) | 청자 여럿인 scene에서 뜻이 있게 |
| 앰비소닉 차수·효과 | 버스 1–5차, soundfield effect 체인 | 1차만, 앰비소닉 버스 효과 체인 없음(InvalidArgument — 3.55.3절, 2–5차는 후속) | UE 기본 decode·회전이 1차 전제 |
| 앰비소닉 계수 규약 | ACN·N3D 크기·Y·X 부호 반전(AmbiX SN3D 원본을 변환 없이 받음) | 같음(3.55.3절) | UE 출력과 같게 |
| SoundGraph 블록 | block rate 100 Hz 기본(48 kHz 480 frame, 품질·플랫폼 override) | 256 frame 고정, 믹서 블록과 독립(3.57.5절) | 같은 seed·mix rate면 믹서 블록과 상관없이 같은 출력 |
| SoundGraph 생성기 실행 | 소스 디코드 task에서 한 버퍼 앞서 생성 | AudioRT 인라인 + 인스턴스 블록 예산 정지(3.57.8절) | 지연 없음·결정적, 예산이 xrun을 막는다 |
| SoundGraph 끝 | `OnFinished`를 한 블록 늦춰 끝냄 | 끝 frame에서 바로(3.57.5절) | frame 정확 |
| SoundGraph 파라미터 | 무한 SPSC 큐(블록 시작 dequeue) | 입력마다 값 칸 + trigger 계수(3.57.6절) | 넘침 없음·무할당 |
| SoundGraph 난수 seed −1 | 시각 기반(재현 안 됨) | 엔진 seed 흐름(`audio.graph.seed` — 3.57.5절) | 오프라인 재현 |
| SoundGraph trigger 중복 | 같은 frame trigger를 여럿 둔다(Any·합침에서 같은 frame 두 번) | 같은 frame은 하나(3.57.3절) | 블록 용량 B로 넘침 없음, 세는 노드(Counter)는 같은 frame 둘을 하나로 센다 |
| SoundGraph seed −1 노드 | 노드마다 `FPlatformTime::Cycles()` | 인스턴스 seed + 노드 번호 PCG stream(3.57.25절) | 재현·노드마다 다른 수열 |
| SoundGraph Trigger Pipe | 대기 목록 무한 | 1024개(넘치면 새 trigger 버림) | RT 무할당 |
| SoundGraph Stereo Panner Linear | 왼쪽 = 비율·오른쪽 = 1 − 비율(pan −1이 오른쪽 — 핀 설명과 반대), 법칙만 바꾸면 반영 안 됨 | 핀 설명대로(−1 = 왼쪽), 법칙 변화도 반영(3.57.26절) | UE 결함 |
| SoundGraph Map Range Audio | Clamped 핀을 무시하고 늘 자름 | 핀대로 | UE 결함 |
| SoundGraph AD Envelope | Float 변형이 지금 값을 기억하지 않아 다시 trigger가 0에서, Audio loop 지점 표본을 쓰지 않음 | 지금 값에서·loop 지점도 씀(3.57.27절) | UE 결함 |
| SoundGraph 변수 | Init 노드와 `Variable` 사슬 핀으로 순서를 잇는다 | 같은 이름이 한 변수(노드마다 이름·처음 값 속성, 다르면 진단), 순서는 컴파일러(3.57.28절) | 문서 단순화(의미 같음) |
| SoundGraph 배열 노드 | 길이 상한 없음·trigger마다 할당, Random Get·Shuffle은 trigger 종류별로 모아 처리(블록 안 순서 바뀜), Shuffle은 치우친 교환, seed −1은 시계 | 원소 256 상한·무할당(Concatenate 자름), frame 순서 처리, Fisher–Yates, seed −1은 인스턴스 seed와 노드 stream(3.57.29절) | 실시간 제약·UE 결함 |
| SoundGraph 상수 | 리터럴 노드(실행 없는 출력 참조) | 런타임 노드 없이 받는 핀 기본값(3.57.29절) | 같은 의미 |
| SoundGraph Random Get·Shuffle 공유 상태 | 전역 관리자(잠금·할당), Shuffle은 소리마다 하나(노드끼리 섞임)·해제·크기 변경 없음, SameData는 hash마다 무한히 | 장치·에셋 범위 테이블(AudioRT 하나 — 잠금 없음), Shuffle은 노드마다·크기 변경 때 다시, SameData는 노드마다 16칸 LRU(3.57.32절 — Patch 사본 사이에서도 노드마다, 3.57.46절 f9b1), Patch 사본은 SameNode·SameNodeInComposition·Shuffle 키로 묶는다(3.57.46절 f9b1) | 실시간 제약·UE 결함 |
| SoundGraph Clip Player 굶음 | 위치를 멈추고 기다림. `Maintain Audio Sync`(생성자 핀)를 켜면 굶은 만큼 건너뜀(loop와 함께 쓸 수 없음) | 같음. 노드 설정이고 loop와 함께 쓸 수 있음(3.65.2절). 굶은 frame 수는 통계 `graphClipStarvedFrames` | 디코더가 loop를 감은 순서로 내므로 버릴 수를 세는 것만으로 맞음 |
| SoundGraph Clip Player cue·Clip Info | 파일 loop 구간도 cue로 넣음(불안정 정렬), Get Wave Info는 Duration·Name·Path | loop 구간은 cue 아님(clip `hasFileLoop`), cue는 frame·id 안정 정렬, Clip Info는 Duration·Sample Rate·Channel Count·Frame Count(이름 문자열 없음 — 3.57.33절) | 자료 구조 차이 |
| SoundGraph 오실레이터·LFO | 음수 위상 감기 오류, 생성 때 위상 도 단위, FM 단극 Nyquist 누락, Bhaskara·Triangle 극성 반전, Square 생성기별 펄스 폭 극성, Sync가 glide 지움, 사인 테이블 최근접, Type 핀은 빌드 때만, LFO 블록 rate 100 Hz | 모두 고침, Type은 문서 변형, LFO 블록 rate는 mix rate ÷ 256(3.57.36절) | UE 결함·구조 차이 |
| SoundGraph 잡음·Envelope Follower | Noise seed −1은 CPU 시계, LF Noise Cubic 한 구간 늦음·Step Limit 기준 값·Normalized 넘침, Perlin Float는 음수 X·Seed가 0으로·시각 int32, Envelope Follower Reset이 Peak로 | seed −1은 인스턴스 seed, 모두 고침, Noise·Perlin 변형은 문서 종류(3.57.37절) | UE 결함·재현성 |
| SoundGraph Super Oscillator·Additive Synth | entropy seed 없음, detune 뒤 Nyquist 없음, 빈 Pan Amounts는 1.0·1.0(+3 dB), 위상 칸 공유, 부분음 상한 없음 | 인스턴스 seed, 자름, 빈 pan = 0, 부분음마다 위상, 상한 256(3.57.38절) | UE 결함·실시간 제약 |
| SoundGraph 필터 | SVF·Ladder는 FastTan 근사, Dynamic Filter는 기본 주파수에서 G를 계산하지 않아 통과·High Shelf G/√A0(혹), Band Splitter는 보정 꺼도 band 0 allpass·보정 AllPass biquad Q 불일치(띠 합 −3 dB)·Six·Eight Pole 같은 단 Q(띠 합 +2.6 dB), Dynamic Filter·Band Splitter 사이드체인·띠 수는 연결 여부·등록 변형, Dynamic Filter 출력 핀 Audio | 정확한 tan, 고침·Cytomic G·√A0, 고침·LP + HP 병렬 보정·LR 단 Q, 문서 변형, Out(핀 키 유일)(3.57.39절) | UE 결함·구조 차이 |
| SoundGraph 지연·변조 | Stereo Delay 최대 넘는 지연의 묵은 ease, Flanger 블록 계단 지연·5 s 지연선·Reset에 남는 LFO 위상, Bitcrusher·WaveShaper 입출력 핀 이름, Grain Delay trigger frame 두 번·반음 두 번·블록당 무작위·묵은 위상·핀과 DSP 범위 차이·지연 0 탭이 가장 오래된 칸 | 자르고 바로, 블록 안 선형·40 ms·처음부터, Out, 모두 고침(3.57.40절) | UE 결함·구조 차이 |
| SoundGraph dynamics | Compressor Analog Mode 핀 무시·dry 지연 자름(1 frame 어긋남)·Bypass 지연 없는 복사·Bypass Gain Envelope 0·출력 핀 Audio, Reset이 엔벌로프·lookahead를 남김, Limiter Input Gain 100 dB까지 | 넘김·처리기 frame 그대로·dry 지연 거침·1·Out, 지움(노드 자원 Reset), Rocks 처리기 범위 ±96 dB(3.57.41절) | UE 결함·처리기 범위 |
| SoundGraph 리버브·음높이 | Diffuser Depth 생성 때만, Delay Pitch Shift 지연 1 frame 미만 탭이 가장 오래된 칸·Reset에 남는 위상, Subharmonizer 자르지 않은 핀으로 필터·모드 경로 LP 두 번·HP 안 정함·Reset에 남는 극성, Plate Reverb 초기화 없는 bypass 마커·Reset에 남는 앞 wet | 블록마다, 지금 입력·처음부터, 자른 S·LP·HP 같은 나눗수·처음부터, init이 처음부터(3.57.42절) | UE 결함·노드 모델 |
| SoundGraph 공간·음악 | ITD 지연 ease 안 씀·엇갈린 변경 판정·굳는 왼쪽 이득, Mid-Side Side 페이드 건너뜀·클래스 이름 뒤바뀜, MIDI To Frequency Int 결과 정수 Hz, Linear To Log Frequency 범위 핀 변경 놓침, Note Quantizer 꼭대기 후보 늘 12 | τ 0.1 s ease·늘 선형 페이드, 따로 페이드·Rocks id는 표시 이름대로, float, 블록마다, 범위(3.57.43절) | UE 결함 |
| SoundGraph Patch | 참조 Patch를 재생 때 하위 그래프 operator로 빌드(Patch 에셋을 런타임에 올림) | 쿠킹 컴파일 때 펼침(프로그램에 Patch 없음, Patch는 Build 의존 — 3.57.46절) | 쿠킹 때 컴파일(3.57.4절) |
| SoundGraph Random Get SameNode(Patch 안) | 그 Patch를 쓰는 모든 소리가 한 상태(전역 관리자) | 같은 그래프 에셋·장치 안(묶음 키는 UE와 같은 (노드, Patch 에셋 사슬) — 3.57.46절 f9b) | 공유 테이블이 팩토리·장치 범위(3.57.32절) |
| SoundGraph 형식 잇기(편집) | 결합 테이블(`TryGetInterfaceBoundEdges`)은 노드 출력 형식 → 노드 입력 형식에만, 그래프 입력·출력 쪽은 같은 interface끼리 이름으로만 잇는다(DocumentBuilder) | 입력 형식 노드·문서 출력 노드에도 결합 테이블을 써서 형식이 달라도 잇는다(예: Stereo Patch → Mono 출력은 왼쪽만 — 3.57.46절 f9b2) | 확장(같은 규칙 하나) |
| SoundGraph 재생 중 고치기 | live update(노드 상태를 이음) | `ReplaceGraph` 새 인스턴스 + 교차 페이드, 제자리 고치기는 AU10h(3.57.10절) | 단순·꼬리 보존 |
| 절차 PCM 큐 | `QueueAudio` 무한 큐, 언더플로 delegate | `SoundPcmQueue` 고정 용량(CapacityExceeded), 굶음 이벤트(3.57.11절) | 무할당 |
| WaveTable sampler | one-shot이 테이블 끝을 넘어 블록 끝까지 테이블 앞부분을 냄·끝 판정이 출력을 지우지 않아 다음 블록도 통째로 냄·끝 판정이 phase·phaseMod 더한 색인(반만·여러 번 끝남), sync 블록 끝 색인이 틀려 다음 블록 위상이 튐, 음수 색인 `%`, Cubic 접선이 비트 깊이마다 다르고 P1 접선이 한 칸 짧음, MaxValue 보간·freqMod 인자 | 끝 frame부터 무음·한 번만 끝남, sync 뒤 연속, floor 나머지 감기, Catmull-Rom 한 식(정규화 값), MaxValue·freqMod 없음(노드가 쓰지 않음 — 3.57.47절 f10a) | UE 결함 수정 |
| WaveTable bank 에셋 | 원본을 16비트 PCM(1/32767)으로 줄여 담음, entry 상한 없음, 없는 Shared 곡선은 경사, Pcm16 곡선 finalValue 미설정(≈ 1.2e−38)·Float 곡선 finalValue가 테이블 끝 값과 다름, FadeOut이 테이블 끝을 한 표본 넘음, 빈 테이블·표본 수 0 허용(Player freq inf), 파일 표본률 비율 float 곱 | 원본 float(16비트 1/32768 — 디코더 규칙), entry 256, 없는 Shared InvalidArgument, finalValue는 같은 식, FadeOut 끝 맞춤, 표본 수 0·상한 초과 InvalidArgument·로더 CorruptData, 정수 계산(3.57.47절 f10b) | 조용한 대체 금지·UE 결함 수정 |
| WaveTable File 원본 | 에디터 화면이 경로·Channel Index 변경 때 고른 채널만 SoundFactory로 다시 읽음(앞 지연 그대로) | `wave_table_bank` 임포터(역할 `entry:<n>`, 임포트 기록·재임포트), 모든 채널 planar 보관·테이블 만들기가 Channel Index로 고름(편집 즉시 반영), 손실 원본 priming 자름, 채널·frame 0 원본은 실패, 경로는 임포트 기록(에셋에 OS 경로 없음 — f10c) | 원본 관리를 임포트 기록으로 통일·결정적 에셋 byte |
| WaveTable 그래프 타입 | 모든 타입에 변수, WaveTable 리터럴 길이 상한 없음 | WaveTable 변수 없음(bank·bank 배열 변수는 둠), 리터럴·그래프 입력은 Float 256 표본, bank는 에셋 테이블 칸(재생 스냅숏 — ReplaceGraph는 교체 원본 스냅숏, 칸 수가 다르면 교체 실패·옛 그래프 유지 — f10d·f10f) | 무할당 블록·결정적 재생 |
| WaveTable 블록 값 노드 | Bank Evaluate 빈 bank 0 나눗셈·bank가 바뀌어도 캐시 값·음수 Index를 절댓값으로 캐시해 비교가 늘 어긋남(매 블록 재계산), 색인 입력의 비유한 값 정의되지 않은 int 변환, Input NaN은 Clamp 최댓값, Get은 섞은 테이블을 블록마다 Float 복사·버퍼 크기 제한 없음(할당) | 빈 bank 0, 캐시 키에 bank 주소·자른 Input·Index(정확히 같음), 비유한 색인 0·Input NaN 0, Get은 복사 없는 view(섞을 때만 노드 자원 버퍼 — 넘치면 floor entry·`graphWaveTableUnblended` 계수·재생당 경고, f10e1) | 무할당·UE 결함 수정 |
| WaveTable Envelope | 끝 판정 `>`(정수배 Duration이면 한 블록 늦음), OnFinished frame 거울상, 멈춘 둘째 블록부터 정지 값, 같은 블록 Play 뒤 Pause는 정지 값, elapsed float | `≥`, 넘친 지점 frame, 멈춘 동안 앞 값, 시작 값, double(f10e2) | UE 결함 수정 |
| WaveTable Oscillator·Player | Play가 위상·one-shot 상태를 지우지 않아 끝난 one-shot 재생 불가, Stop frame 0이면 블록을 지우지 않음, 같은 블록 Stop 뒤 Play인데 Stop frame부터 지움·끝을 놓쳐 재생 상태로 남음, 멈추는 블록 끝 frame은 늘 Stop frame, `Abs(INT_MIN)`, Freq·Pitch NaN은 Clamp 최댓값(+20000 Hz·+72), 빈 entry one-shot이 끝나지 않음 | Play가 Reset, frame 0도 지움, 재생·정상 끝, 끝 frame이 앞이면 그 frame, int64 절댓값, Freq NaN 블록 무음·위상 유지·Pitch NaN 0, 빈 entry one-shot은 frame 0 끝(멈추는 블록이어도 0 — bank 자체가 없거나 비면 Stop frame, f10e3) | UE 결함 수정 |
| IR 임포트 고르기 | SoundWave에서 IR 팩토리(사운드 에셋을 거침) | 오디오 원본 파일에서 `impulse_response` 임포터, 기본 확장자 없음(`--importer=` — 3.56.10절) | 확장자마다 기본 임포터 하나(결정적) |
| convolution IR 채널 | 임의 채널 수, 짝수면 true stereo | 1·2·4·6·8만, true stereo는 2·4·8만(3.56.4절) | 채널 처리가 clip 배치를 쓴다(6채널 true stereo는 출력 3) |
| convolution 기본 블록 | 1024 | 256(3.56.5절) | 기본 믹서 블록과 같아 지연·최악 블록 몰림이 없다 |
| convolution 지연 | 입력·출력 블록 버퍼가 콜백 크기에 따라 정함 | P ≤ B 0, P > B는 P − B(3.56.3절) | 결정식 |
| convolution 형태 | 입력 FFT 한 칸 + 출력 쪽 분할 수 누산 고리, 효과마다 IR 스펙트럼 | 입력 쪽 주파수 지연선 + 한 누산기, IR 분할은 (IR·P·rate) 키로 공유(3.56.3절) | 역FFT·메모리 절감(수학은 같다) |
| convolution 생성 | 비동기 task(준비 전 출력 0), 버스 채널 수가 바뀌면 다시 만듦 | 제어 쪽 동기(공유 캐시·길이 상한 20 s), 버스 채널 고정(3.56.3절) | 단순·결정적(생성 시간은 AudioBench로 본다) |
| convolution bypass | 입력을 복사한 뒤 wet·dry를 적용, 상태가 멈춰 풀릴 때 옛 꼬리 | wet 0·dry 1, 풀 때 상태를 지움(3.56.2절) | 다른 리버브 효과와 같은 뜻, 옛 꼬리 없음 |
| convolution wet·normalization | 즉시 적용 | 블록에 걸쳐 ramp(dry는 체인 step — 3.56.2절) | 계단 소리 없음 |
| convolution 업믹스 bleed 보상 | 이득 식이 마지막 쌍 값을 씀(SCF 615 `=` — 결함) | 쌍 합의 평균(3.56.2절) | UE 결함 수정 |
| convolution 모노 버스 + mono→true stereo IR | 버스 1채널 검사가 먼저라 IR 0만 써 오른쪽 출력 0(ECR 182·187) | mono→true stereo 쌍(3.56.2절) | UE 결함 수정 |
| convolution IR 길이 | 상한 없음 | rate 변환 뒤 20 s(CapacityExceeded — 3.56.3절) | CPU 예산(측정 뒤 다시 정함) |
| 효과 꼬리·자동 비활성 | 자동 비활성이 IR 무음 구간에서 꼬리를 끊고, 재개 때 멈춘 상태가 옛 꼬리를 냄 | 자동 비활성 판정에 효과 TailFrames, 재개 때 Reset(3.56.2절) | 꼬리 보존·옛 꼬리 없음 |
| 장치 리버브 convolution | 장치 리버브는 알고리즘만(convolution은 submix 효과로) | `ReverbPreset::kind = Convolution`으로 존·ActivateReverb가 쓴다(교차 페이드 전환 — 3.56.6절) | Rocks 확장 |
| 자막을 재생에 묶는 기준 | 자막 값이 같은 것을 찾아 지움(같은 줄 두 재생이 서로의 자막을 지움) | 재생 handle(3.59.3절) | UE 결함 수정 |
| 자막이 뜨는 때 | active sound를 만들 때 | 재생 결과 `Started`(3.59.3절) | 준비 대기·박자 재생·일시정지 시작 동안 소리보다 먼저 뜨지 않음 |
| 대사 자막과 시작 위치 | 요청 시작 위치를 `StartOffset`으로 넘겨 그만큼 늦게 뜸 | 이미 흐른 시간으로 봄(3.59.3절) | UE 결함 수정 |
| 재생별 일시정지 중 자막 시간 | World 타이머라 계속 흐름 | 그 재생에 묶인 항목은 멈춤(3.59.3절) | 소리와 자막이 어긋나지 않음 |
| 대사 문맥의 목소리 | 강한 참조, 객체 주소 비교 | Soft 참조, 에셋 ID 비교(3.59.2절) | 비교 키일 뿐이라 로드할 필요가 없음, 참조 struct 배열 원소는 참조 배열을 담지 못함(RMC2304) |
| 들리지 않는 재생의 자막 유지 | 대사·옛 자막만(`bAllowPlayWhenSilent`일 때), AssetUserData 자막은 유지하지 않음 | 보일 자막이 있는 모든 재생, `audio.virtual.allowplaywhensilent`와 무관(3.59.3절) | 접근성: 소리가 안 들릴 때 자막이 더 필요함 |
| 자막 억제·우선순위 덮어쓰기 | 대사·옛 자막에만 | 사운드의 모든 자막(3.59.3절) | 이름대로 동작 |
| 자막 끄기 | 새로 넣을 때만 봄(떠 있는 것은 남음) | 다음 프레임에 떠 있는 것도 지움(3.59.3절) | 설정이 바로 보임 |
| 자막 종류와 화면 | 종류 구분 없이 맨 앞 하나 | 종류마다 하나(3.59.3·3.59.4절) | 대사가 화면 해설을 가리지 않음 |
| 실행 중 자막 Widget 바꾸기 | 자막이 떠 있거나 기다리면 오류 로그 뒤 거부 | 언제든 바꾸고 떠 있는 자막을 옮김(3.59.4절) | 바꾸려고 자막을 지울 필요가 없음 |
| 범위 밖 자막 길이 | 0.05초로 올림 | InvalidArgument, 편집기 최솟값 0.05(3.59.2절) | 조용한 대체 금지 |
| 대사 문맥별 번역 | 문맥마다 키를 자동으로 만들고 없으면 줄 공통 번역 | 다르게 번역할 문맥만 자기 `Text`(3.59.2절) | 에셋 문구는 `Text`마다 id 하나 |
| 녹음 파일 이름 | 설정한 서식(`DialogueFilenameFormat`)과 정확히 같아야 함 | `<줄 이름>_<코드>`, 들일 때는 끝 코드만 봄(3.59.5절) | 이름을 바꿔도 맞음 |
| 녹음을 나눠 쓰는 범위 | 한 대사 에셋 안에서 말하는 이와 글자가 같은 문맥끼리, 사운드 에셋도 하나 | 다른 줄과도 녹음 파일을 나눠 쓰고 clip은 줄마다(3.59.5절) | 같은 말을 두 번 녹음하지 않음, 다른 언어에서 번역이 갈리면 판을 따로 둬야 함 |
| 대본의 성우 지시 | 언어마다 번역문 | 모든 언어에서 적은 그대로(3.59.5절) | 게임에 싣지 않는 제작 글자라 번역 대상으로 모으지 않음 |
| 원문 언어의 녹음 여부 | 문맥의 사운드 에셋이 언어별 폴더(`L10N`)에 있는지 | clip 이름이 단위 코드로 끝나는지(3.59.5절) | 임시 음성을 녹음으로 세지 않음 |
| 새 녹음 clip의 설정 | 기본값 | 문맥에 걸린 clip의 설정(3.59.5절) | 언어마다 크기·분류가 달라지지 않게 |
| 대본에서 고친 번역 들이기 | `ImportDialogueScript` | `text-import`(3.59.5절) | 번역을 들이는 길은 하나 |
| 쓰이지 않는 녹음 에셋 | 자기가 만든 것은 지움 | 지우지 않음(3.59.5절) | 지우기는 `asset-delete`로 확인하고 |
| 미리듣기 격리 | 에디터 오디오 장치에서 재생(Play 소리와 버스·동시 발음을 나눠 씀) | 미리듣기만의 엔진(3.60.5절) | 게임 상태와 섞이지 않음 |
| 대사 미리듣기 | 문맥 메뉴만, 음성이 없으면 재생 중이던 소리만 멈춤 | Space·타일 단추도, 음성이 없으면 알림(3.60.5절) | 다른 사운드와 같은 조작, 조용한 실패 금지 |
| 사운드 메뉴의 Mute·Solo | 에셋 이름으로 끄는 진단 | 없음(3.60.5절) | 분류·버스 단위 진단(AU8) |
| 오류가 있는 그래프의 Play | 단추는 눌리지만 재생하지 않음 | 단추가 꺼지고 툴팁이 첫 오류를 말함(3.60a.5절) | 누를 수 없는 것을 꺼 보임 |
| Delete Unused Members | 노드가 없는 멤버를 지움 | 이어지지 않은 멤버를 지움(3.60a.7절) | 멤버가 노드의 묶음이라 노드 없는 멤버가 없음 |
| Members 탭의 복사·붙여넣기 | 새 멤버를 만듦 | 캔버스 붙여넣기와 같음. 같은 입력과 변수는 그 멤버의 노드가 됨(3.60a.7절) | 멤버가 노드의 묶음 |
| 이름이 같은 출력 노드 붙여넣기 | 노드를 지움 | 새 이름의 출력이 됨(3.60a.7절) | 붙인 것을 조용히 버리지 않음 |
| 변수 노드 붙여넣기 | 이름과 타입이 같으면 그 변수에 붙음 | 기본값까지 같아야 붙고, 아니면 새 이름(3.60a.7절) | 변수의 기본값이 노드에 있음 |
| 읽는 노드가 없는 변수를 Ctrl로 놓기 | 아무 일도 하지 않음 | 받지 않고 까닭을 끌기 표시에 적음(3.60a.7절) | 조용히 무시하지 않음 |
| 핀 올리기 항목 | 핀 방향만 보고 켬. 전체 올리기는 이어지지 않은 입력이 있는 노드를 셈 | 그 타입의 노드 종류가 없으면 보이지 않고 세지도 않음(3.60a.8절) | 할 수 없는 항목을 보이지 않음 |
| 전체 올리기 뒤 | 선택이 그대로임 | 새 노드를 고름(3.60a.8절) | 바로 옮기거나 지울 수 있음 |
| 에셋을 Shift로 빈 곳에 놓기 | 메뉴에 그 에셋을 기본값으로 갖는 새 입력·변수·출력 항목도 보임. 여럿이면 그 항목만 보임 | 노드만 보임. 여럿이면 Shift를 보지 않음(3.60a.8절) | 새 입력은 Alt로, 변수는 핀 올리기로 만듦 |
| 놓은 노드와 새 입력의 자리 | 입력을 놓은 점에, 노드를 오른쪽 300에 둠 | 노드를 놓은 점에, 입력을 왼쪽 300에 둠(3.60a.8절) | 고른 노드가 놓은 곳에 옴 |
| 여러 Patch 놓기 | 모두 같은 자리 | 아래로 차례로(3.60a.8절) | 겹쳐서 가려지지 않음 |
| 놓을 때의 재귀 검사 | 메모리의 문서 | 저장된 색인. 저장하지 않은 재귀는 자동 검사가 노드에 표시(3.60a.8절) | 끄는 동안 패키지를 열지 않음 |
| 입력과 출력의 같은 이름 | 서로 다른 목록이라 같아도 됨 | 한 이름 공간이라 뒤의 것이 `_1`을 받음(3.60a.6절) | Patch 노드에서 두 핀의 키가 겹치지 않음 |
| 그래프 입력·출력 노드 제목 | 제목 바탕이 투명 | 입력·출력 제목색(3.60a.4절) | `GraphView`의 노드 모양이 하나 |
| 재생 중 그래프 고치기 | 바뀐 연산자만 갈아 끼우고, 새로 넣거나 지운 노드에만 페이드 | 새 인스턴스를 만들어 바뀌지 않은 노드의 상태를 잇고 20 ms 교차 페이드(3.60b.2절) | 도는 그래프의 구조를 고치지 않음. 들리는 결과는 같음 |
| 숫자 연결선의 색 | 연결선마다 두 색과 범위를 고르는 칸 | 0이면 흐리게, 아니면 평소 색(3.60b.5절) | 첫 단계에 넣지 않음 |
| Trigger·Audio 연결선의 모양 | 크기에 따라 굵기와 채도가 바뀜 | 굵기만 바뀜(3.60b.5절) | 타입 색이 흔들리지 않음 |
| 핀 값 감시 | 지원하는 모든 출력에 분석기를 달고 메시지로 받음 | 화면에 보이는 핀만 원자 칸으로 두고 게임 스레드가 바로 읽음(3.60b.4절) | 한 프레임 이르고 메시지가 쌓이지 않음 |
| 컨트롤 믹스 명령 | Details 안의 단추 넷. 늘 눌림 | 편집기 창의 툴바. 켜진 곳이 없으면 Deactivate Mix가 꺼짐(3.60c.4절) | 누를 수 있는지가 곧 켜져 있는지임 |
| Tryout 중 모듈레이터 편집 | PIE가 편집 객체를 그대로 씀 | Tryout은 에셋을 따로 로드하므로 편집한 스냅숏을 넘겨 바꿔 둠(3.60c.4절) | 저장된 값으로 되돌아가지 않음 |
| 모듈레이션 키 | 객체의 고유 id | 에셋 id. 실행 중에 만든 객체는 handle(3.60c.4절) | 다시 읽은 에셋과 다른 엔진이 같은 스냅숏을 씀 |
| 생성기와 매개변수 만들기 | 항목 하나를 고른 뒤 클래스 고르기 창 | 클래스마다 항목 하나(3.60c.4절) | 한 번에 고름 |
| LFO와 AD 엔벨로프 에셋 창 | 속성만 보임 | 속성 위에 출력 곡선(3.60c.5절) | 듣지 않고도 모양을 앎 |
| 앱이 뒤로 갈 때의 에디터 소리 | `bAllowBackgroundAudio` 설정 | `audio.unfocused.volume` 하나(3.60c.3절) | 게임과 같은 CVar |
| PIE가 없을 때의 에디터 음량 | `EditorVolumeLevel` | 없음(3.60c.7절) | 미리듣기는 게임과 같은 크기로 들림 |
| SoundGraph 분석기의 자리 | 분석기마다 도킹 탭, 배치를 따로 저장 | Analyzers 탭 하나에 세로로 쌓음(3.60c.6절) | 창 배치 하나로 충분 |
| 분석기가 도는 때 | 재생을 시작하면 늘 | 탭이 보일 때만(3.60c.6절) | 보지 않는 계산을 하지 않음 |
| Oscilloscope trigger 기본값 | None | Rising(3.60c.6절) | 파형이 멈춰 보임 |
| Spectrum의 여러 채널 | 하나로 섞음 | 가장 큰 채널(3.60c.6절) | 위상이 반대인 채널이 서로 지우지 않음 |
| Spectrum 계산 | CQT와 FFT를 고르고 크기·창·눈금을 메뉴로 바꿈 | FFT 4096, Hann, 로그 띠 128개(3.60c.6절) | 고를 것 없이 읽힘 |
| Loudness를 재는 시간 | 30분까지 | 상한 없음. 0.1 LU 묶음에 셈(3.60c.6절) | 메모리가 늘지 않음 |
| Vectorscope의 축 | 칸의 비율대로 늘어남. 채널 하나는 가로선 | 두 축의 배율이 같음. 채널 하나는 기운 선(3.60c.6절) | 기울기가 위상을 말함 |
| Loudness의 눈금과 보이는 값 | 상대 눈금, 값마다의 보이기와 최대 붙잡기, 시간 감추기 | 절대 눈금과 정해진 값(3.60c.7절) | 고를 것 없이 읽힘 |
| Spectrogram의 계산 | FFT와 CQT를 고르고 크기와 bin 묶기를 메뉴로 바꿈 | Spectrum의 FFT 4096과 로그 띠 128개를 함께 씀(3.60c.6절) | 계산이 한 번 |
| Spectrogram의 색과 방향 | 메뉴로 고름 | 밝기 하나, 가로가 시간(3.60c.6절) | 고를 것 없이 읽힘 |
| 재생을 들여다보는 길 | trace를 거침(Audio Insights). 저장한 기록도 봄 | 도는 엔진의 스냅숏을 바로 읽음(3.61.3절) | 켤 것이 없고 한 프레임 만에 보임. 기록은 Trace 도구가 맡음 |
| 재생 테이블의 줄 | SoundCue의 wave마다 자식 줄 | 재생 하나가 한 줄(3.61.5절) | SoundGraph는 재생 하나가 소리 하나 |
| 월드 표시의 값 | 흰 구와 색 글자 | 구와 글자가 같은 색(3.61.4·3.61.8절) | 멀어서 글자를 읽기 어려워도 상태가 보임 |
| 월드 표시의 글 | 재생 시간 둘(가상까지, 가상 빼고). 거리는 늘 Max를 적음 | 재생 시간 하나. 감쇠가 없으면 Max를 뺌(3.61.8절) | 가상인 시간은 가상 재생의 글에 따로 있음. 감쇠가 없으면 Max의 뜻이 없음 |
| 월드 표시의 크기 색 | 두 방식 모두 dB | 1은 선형, 2는 dB(3.61.4절) | 이름대로 다르게 보임 |
| 월드 표시의 대상 | 공간화하는 소리만. 감쇠 모양은 듣는 자리에서 1 m보다 멀 때만 | 자리가 있는 소리 모두. 감쇠 모양은 거리와 무관(3.61.4절) | 패닝만 끈 소리도 감쇠함. 가까이 가도 모양이 사라지지 않음 |
| 앱 수명 알림의 스레드 | OS 콜백 스레드나 이벤트 스레드에서 delegate를 바로 부름 | 큐에 넣고 게임 스레드가 꺼냄(3.62.4절) | 콜백 안에서 게임 상태를 만지지 않음 |
| 앱이 비활성일 때의 iOS 소리 | AudioUnit을 멈춤 | 화면에 보이는 동안은 돌고(`audio.unfocused.volume`), 뒤로 갈 때만 멈춤(3.62.3절) | 게임이 도는 동안 소리 시간도 흐름 |
| iOS 인터럽션이 끝나지 않음 | 끝 알림이 와야 되살림 | 앱이 다시 활성이 될 때 다시 열어 보고, 안 되면 장치 재시도가 이음(3.62.7절) | 끝 알림은 오지 않을 수 있음 |
| 오디오 포커스를 잃음(Android) | 게임에 알리기만 함 | 마스터 이득을 0으로 둠(3.62.6절) | 게임마다 같은 처리를 다시 쓰지 않음 |
| 버스를 재는 화면 | Submix와 Audio Bus dashboard가 따로임. 켤 버스를 줄마다 고름 | Buses 탭 한 테이블(3.61.5절). 탭이 보이는 동안 모든 버스를 잼 | 어느 버스에서 소리가 줄었는지 한눈에 견줌 |
| 감쇠 모양을 보일 소리 | 에셋의 debug 표시 | `AudioInspector`에서 고른 재생, 없으면 모두(3.61.4절) | 에셋을 고치지 않음 |
| 엔진 단위 임시 주 볼륨의 범위 | 막지 않음 | 0에서 1까지만 받음(3.60c.3절) | 증폭은 주 볼륨 CVar의 일임 |
| 대사 자막 우선순위 | 줄에 필드가 없고 10000(`DEFAULT_SUBTITLE_PRIORITY`), 그 밖의 자막은 1 | `DialogueLine::subtitlePriority`, 기본은 모두 1(3.59.2절) | 척도 하나 |
| 레벨에 놓은 소리의 에셋 참조 | 하드 참조. 레벨과 함께 로드됨 | soft 참조. 로드가 끝날 때까지 게임 시작과 `Play`가 기다림(3.63.3절) | World 객체는 에셋을 하드로 가리키지 않음 |
| 컴포넌트의 감쇠 값 | `bOverrideAttenuation`이면 컴포넌트 안에 값을 직접 적음 | 감쇠 에셋으로만 정함(3.63.5절) | 사운드와 같은 길 하나. 값을 여러 곳에 흩지 않음 |
| 리버브 영역의 버스 send | 리스너 상태마다 send 목록. 곡선을 안에 적을 수 있음 | 항목마다 `listenerInside`. 곡선은 에셋만(3.63.9절) | 재생 값과 같은 모양. World 컴포넌트에서 고칠 수 있는 곡선은 에셋뿐 |
| 리버브 영역의 값을 고침 | 나고 있는 소리는 움직일 때까지 옛 안팎 설정과 send를 씀(`ActiveSound.cpp:1136`) | 바로 새 값을 씀(3.48.5절) | 에디터에서 고친 값이 그 자리에서 들림 |
| 기본 믹스가 없는 레벨로 넘어감 | 엔진 기본 믹스도 없으면 앞 레벨의 base 믹스가 남음(`SetBaseSoundMix(null)`이 아무 일도 하지 않음) | 앞 레벨이 건 base를 풂(3.43.5절) | 앞에 연 레벨에 따라 소리가 달라지지 않음 |
| 컴포넌트 하나의 겹친 재생 | `bCanPlayMultipleInstances`면 여러 재생을 가짐 | 재생 하나. 겹치는 소리는 `PlayAttached` 등으로 냄(3.63.15절) | `Stop`, `PlayState`, 페이드, 알림의 뜻이 하나로 남음 |
| 컴포넌트에 저장된 모듈레이션 | 하드 참조. 레벨과 함께 로드됨 | 모듈레이터를 soft 참조로 둠. 로드가 끝나야 재생을 시작함(3.63.15절) | World 객체는 에셋을 하드로 가리키지 않음 |
| 소리마다 거는 효과의 꼬리 | 원본이 나는 중에도 조용하면 꼬리가 끝났다고 적고 되돌리지 않음. 시간 상한 없음 | 원본이 끝난 뒤부터 셈. 상한 30초(3.72.2절) | 조용히 시작하는 소리와 젖은 소리만 내는 delay가 꼬리를 잃지 않음 |
| 가상화와 동시 발음으로 빼앗긴 소리의 꼬리 | 남김 | 자름(3.72.2절) | 돌아온 소리와 옛 메아리가 겹치지 않음 |
| 효과 체인의 bypass와 꼬리 없는 정지 | bypass는 바로 바뀌고, 정지 fade는 체인 앞에만 걸어 메아리가 잘림 | 짧게 섞어 옮기고, 정지 fade를 체인 뒤에 걺(3.72.2절) | 딱 소리가 나지 않음 |
| 꼬리가 있는 재생이 끝났다는 알림 | 정지한 소리는 꼬리 앞에 알림 | 소리가 정말 끝난 때, 꼬리 뒤에 알림(3.72.3절) | 자연 끝과 정지의 뜻이 같음 |
| 꼬리가 난 뒤의 음소거와 FadeOut | 체인 앞의 볼륨이라 꼬리에 닿지 않음 | 체인 뒤에 걸어 꼬리도 줄임(3.72.3절) | 끈 소리가 계속 들리지 않음 |
| 소스 효과 체인의 길이와 3채널 이상 | 길이 제한 없음. 3채널 이상은 Verbose로만 남김 | 최대 여덟. 3채널 이상은 소리마다 Warning 한 번(3.72.3절) | 효과 칸을 미리 잡음. 걸리지 않은 까닭을 알 수 있음 |
| 소스 효과의 결함 | 거리 지연 10배, stereo ring modulation의 주파수 두 배 등 | 바로잡음(3.72.4절의 표) | 적힌 값대로 들림 |
| 필터 소스 효과가 못 내는 종류 | one-pole의 band-pass와 band-stop, ladder의 band-stop은 low-pass로 남 | InvalidArgument(3.72.4절) | 고른 종류와 다른 소리가 나지 않음 |
| phaser의 LFO | 사인은 포물선 근사. Random은 소리마다 다른 순서 | 사인은 정확한 값. Random은 재생마다 같은 순서(3.72.4절) | 같은 입력이면 같은 소리가 남 |
| 소스 효과의 채널 수 | 2까지 | 음색·변조 효과 일곱은 버스에서 8까지(3.72.4절) | 버스에도 같은 효과를 씀 |
| 스크립트에서 SoundGraph의 배열과 에셋 파라미터를 정함 | `SetWaveParameter` 등 | 저장된 `parameters`로만 정함(3.63.15절). 숫자, 문자열, 트리거는 스크립트에서도 정함 | 에셋을 로드하고 놓는 길이 컴포넌트 하나에 남음 |
| 믹스 프로필의 자리와 키 | `AudioModulation` 폴더의 ini. 믹스와 버스를 경로로 찾음 | Config 사용자 층의 설정 하나. `AssetId`로 찾음(3.65.3절) | 에셋을 옮기거나 이름을 바꿔도 저장한 값이 이어짐 |
| 프로필을 불러오며 켜기 | 에셋 값으로 켠 다음 프로필 값으로 고침 | 처음부터 프로필 값으로 켬 | 옛 값이 잠깐 들리지 않음 |
| 꺼지는 중인 믹스를 프로필로 저장 | 단계 값이 이미 버스 기본값으로 가는 중이라 그 기본값을 저장 | 켜지 않은 믹스처럼 `mix`의 값(3.65.3절) | 끄자마자 저장해도 사용자 값이 기본값으로 바뀌지 않음 |
| 프로필의 버스가 로드되지 않음 | 게임 스레드에서 동기로 로드 | 그 단계를 빼고 Warning(3.65.3절) | 게임 스레드를 세우지 않음. 믹스가 쓰는 버스는 믹스와 함께 로드됨 |
| 프로필 단추와 번호 | Details의 `Mix` 범주 단추(CallInEditor)와 `ProfileIndex` 속성 | 믹스 창의 툴바 명령과 번호 칸(3.65.3절) | 다른 믹스 명령(3.60c.4절)과 같은 자리. 저장하지 않는 값을 에셋 속성으로 두지 않음 |
| 콘솔 `LoadMixProfile` | 프로필로 고친 뒤 에셋 값으로 다시 켜 프로필 값이 사라짐. 인자 순서는 경로, 번호, activate | 프로필 값으로 켬. 번호, activate, 경로 순서(3.65.3절) | 불러온 값이 실제로 들림. 빈칸이 든 경로를 받음 |
| 프로필 번호와 수 | `uint32`. 프로필마다 ini 파일 하나라 상한이 없음 | 0–255, 모두 합쳐 256개(3.65.3절) | 한 설정 파일에 모두 들어 있어 읽고 쓰는 양을 묶음 |
| 프로필 지우기 | 없음 | `DeleteControlMixProfile`(3.65.3절) | 지울 길이 없으면 사용자 파일에 남기만 함 |
| 편집기의 프로필 불러오기 실패 | 실패해도 믹스를 켜고, 알림은 성공 때만 냄 | 믹스를 켜지 않고 까닭을 알림으로 보임(3.65.3절) | 불러오지 못한 값이 들리는 것으로 오해하지 않음 |
| 레벨 미터의 화면 판독기 값 | 없음(`SAudioMeter`) | 채널마다 dB, 무음, 넘침(3.65.5절) | 미터의 값이 그림으로만 보임 |
| 없는 프로필을 불러옴 | Warning을 남긴다. 켜져 있을 때는 믹스를 빈 단계로 고침 | `NotFound`. 믹스는 그대로 | 저장한 적 없는 믹스가 풀리지 않음 |
| Patch 창의 세로 범위(자르지 않는 출력) | 매개변수 종류의 정규화 한계 | 보이는 점과 기본값까지(3.65.4절) | 한계가 거의 무한인 종류에서도 곡선이 보임 |
| Patch 창에서 [0, 1] 밖으로 끈 키 | 편집이 끝나면 지움(`TrimKeys`) | 경계에서 멈춤(3.66.4절) | 여럿을 함께 끌다 끝을 넘겨도 키가 사라지지 않음 |
| bypass인 Patch의 곡선 | 창에서 뺌 | 흐리게 보이고 고칠 수 있음(3.66.3절) | 새 patch는 bypass로 만들어져, 켜기 전에 곡선을 그려 둘 수 있어야 함 |
| 만들기 메뉴의 Advanced | Audio 안에 Advanced 하위 메뉴를 두고 머리글로 나눔 | Audio 바로 아래의 머리글과 하위 메뉴 둘(3.67.3절) | 한 겹 덜 들어가고 다른 범주의 메뉴와 모양이 같음 |
| Reverb Effect와 Sound Class Mix의 자리 | Legacy | Properties(3.67.3절) | Rocks에서는 옛 기능이 아님 |
| 효과 프리셋 만들기 | 항목 하나를 고른 뒤 클래스를 고르는 창 | 클래스마다 항목 하나(3.67.3절) | 모듈레이션 종류와 같은 방식(3.60c.4절) |
| 클립 하나로 만드는 임펄스 응답의 이름 | 묻지 않고 바로 만듦 | 브라우저에서 이름을 지은 뒤 만듦(3.67.4절) | 문맥 메뉴로 만드는 다른 에셋과 같음 |
| 원본이 없는 클립의 임펄스 응답 | 빈 에셋을 만듦 | 만들지 않고 까닭을 알림(3.67.4절) | 소리가 나지 않는 에셋이 까닭 없이 남지 않음 |
| 임펄스 응답이 읽는 원본 | 16비트로 임포트한 데이터 | 클립 원본의 형식 그대로(3.67.4절) | 24비트와 float 원본의 정밀도를 지킴 |
| 음성 채팅에서 잃은 묶음 | 건너뛰어 뒤의 말이 앞당겨짐 | 다음 묶음의 FEC나 손실 은닉으로 채움(3.69.5절) | 말의 시간이 어긋나지 않음 |
| 음성 채팅의 재생 지연 | 0.3초 고정 | 말마다 도착 편차로 40–300 ms(3.69.5절) | 고른 연결에서 덜 늦음 |
| 음성 채팅의 표본 형식 | 16·24 kHz, 채널 1–2 | 48 kHz mono만(3.69.2절) | 비트레이트를 직접 정하므로 보내는 양이 rate와 무관함 |
