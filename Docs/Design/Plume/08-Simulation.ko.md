# 8. 시뮬레이션 실행 모델

## 8.1 층

```text
PlumeWorldSubsystem (월드마다 하나, EnginePlume — 8.22.3절)
  ├─ SystemBatch (공유 실행 데이터·Plume phase마다 하나 — 같은 시스템 인스턴스 묶음)
  │    └─ SystemInstance (EffectComponent 하나마다)
  │         └─ EmitterInstance (이미터 slot마다) ── ParticleSet
  ├─ PlumeScaleManager (스케일 프로필마다)
  ├─ EffectPool
  ├─ CullProxyRegistry
  └─ PlumeChannelManager
PlumeGpuSimulator (장면마다 하나, PlumeRender)
```

`SystemBatch`·`SystemInstance`·`EmitterInstance`는 `Plume` 모듈이고 World를 모른다. World·tick 연결은 `PlumeWorldSubsystem`이 한다. 그래서 도구·시험은 World 없이 `PlumeSimulationHost`(가짜 시간·매개변수 공급)로 같은 시뮬레이션을 돌린다.

## 8.2 tick 순서

UE는 월드 관리자가 tick 그룹마다 tick 함수를 걸고, 컴포넌트 tick 그룹·선행(부착 부모·포트 의존)에 따라 시스템 인스턴스를 해당 그룹에 넣는다(`ENiagaraTickBehavior` 4값). Plume은 Rocks World tick 단계(EngineRuntime 문서의 tick phase)에 같은 규칙으로 붙는다.

| 단계 | 스레드 | 내용 |
|---|---|---|
| 1 준비 | 게임 | 컴포넌트 변경 반영(User 매개변수, 활성·비활성, 변환), 규모 판정(11장), 새 인스턴스 등록 |
| 2 시스템 실행 | worker | `SystemBatch`마다 시스템 생성(새 인스턴스) → 시스템 갱신(전체) 스크립트를 VM으로 묶어 실행. 이미터 생성·갱신이 여기 합쳐져 있다(8.3절) |
| 3 이미터 실행 | worker | 인스턴스·이미터마다 CPU 입자 생성·갱신·이벤트·시뮬레이션 단계. 이미터 의존 순서를 지킨다 |
| 4 마무리 | 게임 | 완료 처리(완료 delegate, 자동 파괴·풀 반환), 경계 갱신, 렌더 데이터 제출, GPU tick 제출 |
| 5 GPU | 렌더 | `PlumeGpuSimulator`가 장면 렌더의 정해진 지점에서 dispatch(8.11절) |

- tick 동작 enum은 UE 4값 그대로 `EffectTickBehavior`{UsePrerequisites, UseComponentTickGroup, ForceFirst, ForceLast}다. UE tick 그룹은 Rocks tick phase(`PrePhysics → Physics → PostPhysics → LateUpdate → PreRender`, EngineRuntime 8장)로 다음처럼 옮긴다.

| UE | Rocks | 규칙 |
|---|---|---|
| `UsePrereqs`: 부착 부모·포트 선행 중 가장 늦은 그룹 + 1 | 실효 phase = 선행(부착 부모 설정 phase, `Late` hook이면 `LateUpdate`와 늦은 쪽)의 **다음** Plume phase, 부모 없으면 `PrePhysics`. 자기 phase와 max 안 함(8.22.6절 PUD162 정정) | World subsystem tick 함수(ERD195)를 Plume phase 넷에 건다. Rocks `Physics` phase에는 Plume 항목이 없어 부모 `PrePhysics`·`Physics`면 `PostPhysics`(UE는 `TG_StartPhysics`·`TG_EndPhysics` — 대응 차이) |
| `UseComponentTickGroup` | 컴포넌트 phase 그대로 | — |
| `ForceTickFirst`(`TG_PrePhysics` 처음) | `PrePhysics`, priority 최소 | — |
| `ForceTickLast`(`TG_LastDemotable`) | `PreRender`, priority 최대 | Rocks에 `TG_LastDemotable`이 없으므로 렌더 추출 직전 단계로 둔다. 같은 프레임 렌더에 반영된다 |
| 포트 `CalculateTickGroup`(예: 스켈레탈 메시 포트는 메시 tick 뒤) | 포트가 "최소 phase"와 선행 handle을 돌려준다(`PlumeDataPort::RequiredTickPhase`) | 인스턴스 실효 phase 계산의 선행으로 들어간다 |

  월드 관리자는 phase마다 tick 항목 하나를 등록하고 그 phase에 속한 `SystemBatch`만 실행한다(UE 월드 관리자가 그룹마다 tick 함수를 두는 것과 같다).
- 1과 4 사이에 게임 쪽이 같은 인스턴스를 바꾸면 다음 프레임에 반영한다(게임 스레드는 실행 중 인스턴스 데이터를 직접 만지지 않는다).
- `requireCurrentFrameData = false`인 시스템은 렌더가 이전 프레임 결과를 쓰고, 2–4가 프레임 끝까지 다른 일과 겹친다(UE `ENiagaraWorldManagerTickPass::Overlapping`).

## 8.3 묶음 실행

시스템 생성·갱신 스크립트는 그 시스템의 모든 인스턴스를 행으로 한 데이터셋(5.7절)에 대해 VM을 한 번 돌린다. 이미터 생성·갱신 스크립트는 시스템 스크립트 안에 이미터 순서대로 합쳐져 있어서, 이미터 수명 관리·생성 수 계산도 묶음으로 끝난다. 인스턴스 1,000개짜리 시스템이 VM 호출 두 번으로 끝나는 것이 이 구조의 이점이다(UE와 같다).

이미터 실행 순서: 기본은 slot 순서. 데이터 포트가 다른 이미터 데이터를 읽으면(파티클 읽기 포트 등) 컴파일러가 의존을 기록하고 위상 정렬한다. 순환은 컴파일 오류다.

## 8.4 인스턴스·이미터 상태

- 인스턴스 상태: UE `ENiagaraSystemInstanceState`{None, PendingSpawn, PendingSpawnPaused, Spawning, Running, Paused}.
- 실행 상태: UE `ENiagaraExecutionState`{Active, Inactive, InactiveClear, Complete, Disabled}(`NI/Public/NiagaraTypes.h:582`). Inactive = 새 생성 멈춤·남은 입자는 끝까지, InactiveClear = 즉시 비움, Complete = 끝남. 실행 상태는 시스템·이미터 스크립트가 `System.ExecutionState`·`Emitter.ExecutionState`로 쓰고(19장 `SystemState`·`EmitterState` 모듈), 외부(컴포넌트 비활성 등)가 요청한다. 누가 바꿨는지 `ExecutionStateSource`(Scalability·Internal·Owner·InternalCompletion)를 함께 기록하고, 낮은 권한이 높은 권한 결정을 뒤집지 못한다(UE와 같다).
- 시스템 완료 = 모든 이미터 Complete. 완료 시 `OnFinished` 알림, 자동 파괴면 컴포넌트 파괴 또는 풀 반환.
- 재설정(reset): 처음부터(입자 비움·나이 0). 재초기화(reinitialize): 컴파일 결과·포트 다시 결합 + 재설정.

## 8.5 생성

- 생성 수는 이미터 갱신 단계의 모듈(Spawn Rate·Spawn Burst Instantaneous·Spawn Per Unit 등)이 `SpawnInfo`{count, interpStartDt, intervalDt, spawnGroup}(UE `FNiagaraSpawnInfo`)를 이미터 속성으로 써서 정한다. 이미터 인스턴스가 이 값을 모아 그 프레임 생성 수를 정한다.
- 생성 단계: 새 행에 대해 입자 생성 스크립트 실행. `interpolatedSpawn`:
  - `NoInterpolation`: 새 입자는 그 프레임 갱신 스크립트를 건너뛴다.
  - `RunUpdateScript`: 생성 뒤 갱신도 실행. 모든 새 입자의 생성 시각이 같다(`dt − interpStartDt`). UE 주석은 "값 보간 없음"이지만 코드는 매개변수 보간도 한다(PUD142 — 8.18.1절).
  - `Interpolation`: 생성 시점이 프레임 안에 고르게 퍼졌다고 보고(`interpStartDt + i × intervalDt`), 남은 시간만큼 갱신을 돈다. 빠르게 움직이는 이미터에서 끊김이 없다.
- 생성 index: `Engine.ExecIndex`, 생성 묶음 안 index, spawn group(UE와 같다).
- 상한: `FixedCount`는 넘는 생성을 버린다. GPU는 `maxGpuSpawnPerFrame` 상한(8.11절).

## 8.6 죽음과 압축·영속 ID

- 입자 갱신 스크립트가 `DataInstance.Alive`를 거짓으로 쓰면 죽는다(19장 `UpdateAge`·`KillParticles` 모듈 등).
- CPU: 출력 쓰기 때 `acquireindex`로 살아남은 행만 앞으로 모아 쓴다(별도 압축 단계 없음 — UE와 같다).
- 영속 ID(`persistentIds`): 생성 때 free 목록에서 ID를 얻고 죽으면 돌려준다. ID → index 표는 프레임마다 갱신한다. 리본(입자 순서 연결)·파티클 읽기 포트·이벤트가 쓴다.

## 8.7 이벤트

- 이벤트 생성: 입자 스크립트가 `Plume.WriteEvent` 노드로 이벤트 payload(단순 struct — 기본 `LocationEvent`·`CollisionEvent`·`DeathEvent`)를 이벤트 데이터셋에 쓴다.
- 이벤트 처리기: 받는 이미터가 `{원본 이미터 id, 이벤트 이름, 실행 모드, 생성 수}`로 등록한다. 모드는 UE `EScriptExecutionMode`{EveryParticle, SpawnedParticles, SingleParticle}이고, SingleParticle은 UE에서 `Hidden`(편집기에 안 보임 — `NI/Public/NiagaraEmitter.h:113`)이라 Plume도 enum 값만 두고 편집기 목록에서 뺀다. SpawnedParticles면 이벤트마다 입자를 생성하고 이벤트 스크립트를 새 입자에 실행한다.
- **CPU 전용**이다(UE와 같다). GPU 이미터는 이벤트 대신 파티클 읽기 포트·효과 채널을 쓴다. GPU 이미터에 이벤트 처리기를 넣으면 컴파일 오류.
- 프레임 지연: 같은 프레임에 생성 이미터가 먼저 돌면 지연 0, 아니면 1프레임(실행 순서에 따름 — 편집기 "Emitter Execution Order" 표시로 보인다).

## 8.8 시뮬레이션 단계

이미터마다 추가 실행 단계를 넣는다(UE `UNiagaraSimulationStageGeneric`의 필드 전부).
- 반복 원천: Particles(살아 있는 입자 전부), DataPort(격자·렌더 타깃 등 포트가 정한 원소 수와 차원), DirectSet(사용자 정한 원소 수 1–3D).
- 반복 횟수(binding 가능), 실행 조건(Always·OnSimulationReset·NotOnSimulationReset), 사용 여부 binding, 부분 갱신 끄기(쓰지 않은 속성 복사 생략 금지), 입자 반복 상태 범위(속성 값이 범위에 있는 입자만), dispatch 차원·thread 수 override, 강제 선형 dispatch.
- 단계 묶음 반복(UE `SimStageExecutionLoops`): 여러 단계를 N번 되풀이(유체 압력 반복 등).
- GPU 이미터에서만 돈다. CPU 이미터에 켜진 단계가 있으면 컴파일 오류다(UE 5.8도 CPU 단계를 지원하지 않는다 — 스택 Error "Simulation stages are not supported on CPU", NiagaraStackSimulationStageGroup.cpp:113–149. UE는 단계 없이 돌리지만 Plume은 막는다 — PUD501). 개정 228 전의 "CPU는 Particles 원천만 지원"은 사실 오류였다(8.32절).
- PU10 나눔·자산 필드·검사·kernel 단계 함수는 [8.32절](08-Simulation/08.32-Pu10aSimulationStages.ko.md)에 있다.

## 8.9 공간

- **로컬 공간**(`localSpace`): 입자 위치를 시스템(컴포넌트) 좌표로 저장, 렌더러가 컴포넌트 변환을 곱한다.
- **세계 공간**: LWC tile 상대(5.5절).
- `Engine.Owner.*` 변환 값은 1단계에서 컴포넌트 변환으로 채운다. 이전 프레임 변환도 둔다(속도 상속·motion vector).

## 8.10 시간·결정성

- 나이 갱신: UE `ENiagaraAgeUpdateMode`{TickDeltaTime, DesiredAge, DesiredAgeNoSeek} — 컴포넌트가 원하는 나이로 seek(고정 간격 `seekDelta`로 따라감, 최대 시간 `maxSimTime` 넘으면 자름).
- warmup: 시작 때 `warmup.tickCount`번 `tickDelta`로 미리 돌린다. 그동안 렌더하지 않는다.
- 고정 틱: `fixedTick`이 있으면 프레임 시간을 고정 간격으로 나눠 여러 번(상한 있음) 돈다.
- 시간 배율: 컴포넌트 custom time dilation.
- **결정성**: 시스템·이미터 `determinism`이 켜지면 (1) 무작위는 시드 난수만(시드 값은 UE처럼 따로 둔다 — `Engine.System.RandomSeed` = 인스턴스 시드 + 컴포넌트 시드 offset, `Emitter.RandomSeed` = 이미터 시드 + offset, 8.16.4절), (2) 같은 입력·같은 프레임 간격이면 같은 바이트 결과. VM 쪽(행 번호 기반 난수, 행 순서 출력 압축, 행 번호 순 영속 ID — 7.6·7.13·7.14절)은 결정성 flag와 무관하게 항상 분할·폭·아키텍처와 무관하므로(PUD42·PUD46·PUD48), flag가 바꾸는 것은 무작위 원천과 시간 처리다. CPU는 x64·Arm64 사이도 bitwise 동일을 시험한다. GPU는 허용 오차다(PUO3).

## 8.11 GPU 시뮬레이션

PU9 단계 나눔·렌더 요청·HLSL 백엔드 모양은 [8.25절](08-Simulation/08.25-Pu9GpuPlan.ko.md)에 있다.

| 요소 | 내용 | UE 대응 |
|---|---|---|
| 실행기 | 장면마다 `PlumeGpuSimulator`. Renderer frame graph의 정해진 지점 셋(view 준비 전·view 준비 뒤·불투명 렌더 뒤)에 pass를 넣는다. 이미터마다 "데이터 준비 단계"를 정한다 | `FNiagaraGpuComputeDispatch`, `ENiagaraGpuComputeTickStage` |
| 제출 | 게임 마무리 단계에서 인스턴스별 GPU tick(상수·포트 데이터·생성 수)을 렌더 스레드로 보낸다. 묶음 제출 | `FNiagaraGPUSystemTick`, `ENiagaraGPUTickHandlingMode` |
| 실행 | 이미터마다 compute dispatch: 생성+갱신 하나, 시뮬레이션 단계마다 하나. 같은 단계의 이미터는 barrier 하나로 묶음 | 같음 |
| 인스턴스 수 | 전역 인스턴스 수 버퍼 하나(이미터마다 slot). 생성 수 + 생존 수를 GPU 원자 연산으로 센다. CPU readback은 지연 있음 | `FNiagaraGPUInstanceCountManager` |
| free ID | GPU free ID 버퍼와 ID → index 표 | `NiagaraComputeFreeIDs.usf`·`NiagaraInitFreeIDBuffer.usf` |
| 간접 인자 | 살아 있는 수로 간접 dispatch·draw 인자 생성 | `NiagaraDrawIndirectArgsGen.usf`·`NiagaraDispatchIndirectArgsGen.usf` |
| 정렬 | 반투명 정렬이 필요한 렌더러는 GPU 정렬 키 생성 + 공용 정렬(EngineShaders A21) | `NiagaraSortKeyGen.usf`·GPUSortManager |
| readback | 편집기 디버그·경계 계산(Programmable)·기록용 비동기 readback. 결과는 n프레임 뒤 | `FNiagaraGpuReadbackManager` |
| 반투명 지연 | 렌더러 설정 셋: ProjectDefault(프로젝트 설정 값 — 11.9절), Immediate(이번 프레임 데이터 — 불투명 뒤 시뮬레이션이면 같은 프레임 반투명에 쓸 수 있음), Latent(이전 프레임) | `ENiagaraRendererGpuTranslucentLatency`(`NI/Classes/NiagaraRendererProperties.h:185`) |
| 경계 | GPU는 Fixed 또는 Programmable(readback 기반)만. Dynamic은 컴파일 오류 | 같음 |

GPU 경로는 Renderer의 compute·간접 dispatch·async compute 규칙을 따른다(Renderer 15장 렌더 그래프 사용 방식). async compute 결과의 queue 의존은 RenderGraph에 선언한다(EIP 21절).

## 8.12 경계

- Dynamic(CPU): 마무리 단계에서 위치 속성 min·max + 렌더러별 크기 여유(sprite 크기·메시 경계)로 계산(UE `FNiagaraBoundsCalculator`).
- Fixed: 이미터 또는 시스템 고정 경계.
- Programmable: 스크립트가 이미터 속성 포트로 경계를 쓴다.
- 경계가 없으면(Programmable인데 아무도 안 씀) 컬링되지 않도록 무한 경계가 아니라 **경고 + 시스템 고정 경계 요구**(UE는 "no bounds" 상태로 둠 — 개선, 조용히 사라지는 효과를 막는다).

## 8.13 계측

- TraceSystem 채널 `Plume`: 시스템별 게임 스레드 시간·worker 시간·GPU 시간·입자 수·메모리. UE NiagaraInsights 대응.
- 통계 CVar `plume.Stats` 화면 표시, 디버그 HUD(18.6절)와 같은 원천.
- 메모리 보고: 시스템별 데이터셋·포트·GPU 버퍼 byte(UE `NiagaraSystemMemReport`).

## 8.14 PU5 세부

- [8.14 PU5 세부 단계](08-Simulation/08.14-Pu5Plan.ko.md)
- [8.15 시스템 단계 인스턴스 매개변수 데이터셋(PU5a)](08-Simulation/08.15-Pu5aInstanceParameters.ko.md)
- [8.16 시뮬레이션 핵심(PU5b)](08-Simulation/08.16-Pu5bSimulationCore.ko.md)
- [8.17 인스턴스 상태 기계(PU5c)](08-Simulation/08.17-Pu5cInstanceStateMachine.ko.md)
- [8.18 생성 세부 — 보간 생성·영속 ID(PU5d)](08-Simulation/08.18-Pu5dSpawnDetails.ko.md)
- [8.19 공간·경계 — 소유자 값·LWC tile·경계(PU5e)](08-Simulation/08.19-Pu5eSpaceAndBounds.ko.md)
- [8.20 시간·결정성 — 묶음 시간·solo·전진·warmup·나이 갱신(PU5f)](08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md)
- [8.21 이벤트 — 생성기·처리기·실행 순서(PU5g)](08-Simulation/08.21-Pu5gEvents.ko.md)
- [8.22 World 연결·`EffectComponent`(PU5h)](08-Simulation/08.22-Pu5hWorldAndComponent.ko.md)
- [8.23 실효 phase 다시 계산·solo·시간·경계 API(PU5h3c)](08-Simulation/08.23-Pu5h3cPhaseSoloTime.ko.md)
- [8.24 효과 생성 함수·효과 Actor·카탈로그(PU5h4)](08-Simulation/08.24-Pu5h4SpawnFunctions.ko.md)
- [8.25 GPU 시뮬레이션 계획(PU9)](08-Simulation/08.25-Pu9GpuPlan.ko.md)
- [8.26 PU9a HLSL 백엔드](08-Simulation/08.26-Pu9aHlslBackend.ko.md)
- [8.27 PU9b1 GPU kernel 컴파일과 형식](08-Simulation/08.27-Pu9b1GpuCompileFormat.ko.md)
- [8.28 PU9g1 포트 GPU 함수 틀](08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md)
- [8.29 PU9g2 렌더러 정보·MousePosition 포트 GPU 함수](08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md)
- [8.30 PU9g3a 배열 포트 GPU 읽기](08-Simulation/08.30-Pu9g3ArrayPortsGpuRead.ko.md)
- [8.31 PU9g4 EmitterPropertiesPort GPU 함수](08-Simulation/08.31-Pu9g4EmitterPropertiesGpu.ko.md)
- [8.32 PU10a 시뮬레이션 단계 — 자산·컴파일·kernel 단계 함수](08-Simulation/08.32-Pu10aSimulationStages.ko.md)
