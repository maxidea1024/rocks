# 12. 게임 연결

## 12.1 `EffectComponent`

CD16의 효과 컴포넌트다. UE `UFXSystemComponent`(추상) + `UNiagaraComponent`를 하나로 합친다. 위치는 `EnginePlume`이고 컴포넌트 카탈로그에 등록한다(PUR1).

**필드**(UE `NiagaraComponent.h` 필드 대응)

| 필드 | 설명 |
|---|---|
| `system` | `SoftObjectRef<PlumeSystem>` — World 객체 → 에셋은 soft 참조뿐(EngineRuntime ERD60, 8.22.5절) |
| `autoActivate` | 등록 시 활성(Scene 컴포넌트 공통) |
| `tickBehavior` | 8.2절 4값 |
| `randomSeedOffset` | 결정성 시드 offset |
| `parameterOverrides` | `User.` 매개변수 override(값·객체·포트). 프리팹 override 대상 |
| `warmupOverride` | `Optional<{tickCount, tickDelta}>` |
| `autoDestroy` | 완료 시 소유 Entity에서 제거 |
| `renderingEnabled` | 시뮬레이션은 하되 그리지 않음 |
| `autoManageAttachment` + 부착 부모·소켓·위치/회전/크기 규칙 | 활성 때 붙이고 비활성 때 떼기(UE 자동 부착) |
| `maxTimeBeforeForceUpdateTransform` | 오래 안 움직인 컴포넌트 변환 강제 갱신 |
| `occlusionQueryMode` | 가림 질의 기본·켬·끔 |
| `allowScalability`·`forceLocalPlayerEffect`·`forceSolo` | 규모 조절 참여, 로컬 플레이어 효과, 묶음 실행 제외(디버그·특수 경우) |
| `recording` | `ObjectRef<PlumeRecording>` — 있으면 기록 재생(13.2절) |
| `parameterCollectionOverrides` | 컬렉션 인스턴스 override |
| `ageUpdateMode`·`desiredAge`·`seekDelta`·`maxSimTime`·`lockDesiredAgeToSeekDelta`·`canRenderWhileSeeking` | 컷신·편집기 seek(8.10절) |
| `customTimeDilation` | 시간 배율 |
| `fixedBounds` | `Optional<Box>` — 시스템 경계 덮기 |
| `previewLodDistance`(편집) | 미리보기 LOD 거리 |

**API**(UE 공개 함수 대응. Sparks에도 같은 이름으로 노출)

| 무리 | 함수 |
|---|---|
| 수명 | `Activate(reset)`, `Deactivate()`, `DeactivateImmediate()`, `ResetSystem()`, `ReinitializeSystem()`, `SetPaused(bool)`, `IsPaused()`, `IsActive()`, `IsComplete()` |
| 자산 | `SetSystem(ref, resetOverrides = true)`, `GetSystem()` — `resetOverrides`면 override를 비운다(UE `SetAsset`) |
| 매개변수 | `SetFloat(name, v)`, `SetInt`, `SetBool`, `SetVec2`, `SetVec3`, `SetVec4`, `SetPosition`, `SetQuat`, `SetMatrix`, `SetColor`, `SetObject`, `SetEntity`(UE Actor), `SetMaterial`, `SetStaticMesh`, `SetTexture`, `SetRenderTarget`, 같은 이름 `Get*` |
| 배열 | `SetArrayFloat(name, values)` 등 배열 포트 함수 라이브러리(UE `UNiagaraDataInterfaceArrayFunctionLibrary`) |
| 시간 | `AdvanceSimulation(ticks, delta)`, `AdvanceSimulationByTime(seconds, delta)`, `SeekToDesiredAge(age)`, `SetDesiredAge(age)`, `SetAgeUpdateMode(mode)`, `SetCustomTimeDilation(x)` |
| 경계 | `SetSystemFixedBounds(box)`, `ClearSystemFixedBounds()`, `SetEmitterFixedBounds(emitter, box)`, `ClearEmitterFixedBounds(emitter)` |
| 기타 | `SetRandomSeedOffset`, `SetRenderingEnabled`, `SetAllowScalability`, `SetForceSolo`, `SetRecording`, `SetParameterCollectionOverride`, `SetTickBehavior` |
| 알림 | `OnFinished`(MulticastDelegate — Sparks 이벤트) |

매개변수 설정 함수는 이름이 없거나 형이 다르면 실패 결과를 돌려주고 개발 빌드에서 경고 로그를 낸다(5.3절). Sparks에서는 실패가 런타임 오류 경계 규칙(Sparks 8.4절)을 따른다.

**효과 생성 편의 함수**(UE `UNiagaraFunctionLibrary::SpawnSystemAtLocation`·`SpawnSystemAttached` 대응): `Plume.SpawnAt(world, system, location, rotation, scale, autoDestroy, autoActivate, poolMethod, preCullCheck)`, `Plume.SpawnAttached(system, parent, socket, location, rotation, scale, locationType, autoDestroy, autoActivate, poolMethod, preCullCheck)`. 단계별 동작과 풀 방식은 8.22.8절이다. 사전 컬링 검사가 켜지면 거리·인스턴스 수 판정에서 이미 컬링될 효과는 만들지 않고 빈 결과를 돌려준다.

## 12.2 Sparks 노출

- `EffectComponent`·`PlumeSystem`·`Plume.Spawn*`·효과 채널 쓰기를 Sparks 바인딩(SparksBinding)으로 노출한다.
- 유지 자원 규칙(EIP 23절 — 반복 VFX는 필드·지역 변수에 담을 때만 유지, 소유 범위가 끝나면 자동 정리)을 따른다. `Plume.SpawnAt`의 반환 값을 버리면 "한 번 재생 후 자동 파괴"로 동작한다.
- User 매개변수 이름은 Sparks 쪽에서 문자열이 아니라 자산이 노출한 이름 목록으로 자동완성한다(Sparks LSP — PUR7).
- Export 포트 handler 계약(`IPlumeParticleCallbackHandler`·`PlumeBasicParticleData` — 9.15.3절)과 `EffectComponent::SetWorldObject`를 binding에 싣고, 시험 `PlumeExport_ScriptHandler`(Sparks class가 interface를 구현해 받음 — 9.15.11절)를 이 단계에서 쓴다.

## 12.3 애니메이션 알림

애니메이션 클립의 알림(clip event)에서 효과를 재생한다(UE `NiagaraAnimNotifies`: `UAnimNotify_PlayNiagaraEffect`·`UAnimNotifyState_TimedNiagaraEffect`·고급 판). 알림 종류 둘: 한 번 재생(소켓·offset·크기·부착 여부), 구간 재생(구간 시작 활성·끝 비활성, 끝 즉시 제거 여부). Animation 문서의 알림 틀에 등록한다(PUR8).

## 12.4 효과 채널(`PlumeChannel`)

UE Data Channel의 목적과 규칙(2.7절)을 따른다. 게임 코드·Sparks·효과가 이름 있는 채널에 payload를 쓰고, 효과들이 읽어 입자를 만든다. 총탄 충돌 수백 개를 효과 하나가 몰아 그리는 데 쓴다.

| 요소 | 내용 |
|---|---|
| 채널 자산 | payload 변수 목록(이름·타입 — 게임 쪽은 LWC·`double` 저장), 처리기 종류와 설정, 이전 프레임 남기기, 마지막 쓰기 단계(12.14.4절) |
| 처리기 | Global(월드 하나), Islands(공간을 섬으로 나누고 섬마다 효과 하나를 자동 생성·관리), GameplayBurst(짧은 폭발 이벤트용 — 격자 칸 키로 자료를 나누는 `MapBase` 위) — UE 5.8 구체 처리기 셋(Map은 추상 기반, 12.10.4절) |
| 쓰기 | `PlumeChannelSubsystem::BeginWrite(채널, access context, count, 가시성)` → `PlumeChannelWriter::Set(slot 또는 이름, index, 값)`, 쓰기마다 Game·CPU·GPU 가시성 선택(12.14.7절). 효과 쪽은 `ChannelWritePort` |
| 읽기 | 효과는 `ChannelReadPort`(현재 프레임 — 지연 0, 쓰는 쪽 뒤에 tick 필요 / 이전 프레임 — 1프레임 지연, 순서 무관). 게임 쪽은 `BeginRead` → `PlumeChannelReader`(현재·이전 프레임), 구독(새 원소 알림) |
| 변환 | 게임 AoS(LWC) → 효과 SoA(LWC tile 상대) 변환은 처리기가 프레임마다 한 번 |
| 순서 | 현재 프레임 읽기를 고르면 컴파일러·월드 관리자가 쓰는 쪽 tick 그룹 뒤로 읽는 효과를 미룬다. UE 머리 주석의 "프레임 의존은 다듬어야 함" 한계는 명시 tick 순서 gate로 해결(개선 — 메모리 "No timing dependence") |

PU11 하위 단계·요청·결정은 [12.10절](12-GameplayIntegration/12.10-Pu11Plan.ko.md)에 있다. 게임 쪽 API·소비 시점은 [12.14절](12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md)이다(상한과 채널 기본 가시성은 UE에 없어 뺐다 — PUD522).

## 12.5 매개변수 컬렉션

- 월드마다 컬렉션 자산별 기본 인스턴스. 게임·Sparks가 값을 바꾸면 그 프레임 1단계에 모든 효과 실행 저장소로 퍼진다(5.3절 결합).
- 머티리얼 컬렉션과 연결된 컬렉션은 두 쪽 값을 같은 원천에서 쓴다.

## 12.6 레벨 배치·프리팹

- Asset Browser에서 시스템을 끌어 놓으면 `EffectComponent` 하나를 가진 Entity를 만든다(Strata PlaceActor — UE `ANiagaraActor`·`UActorFactoryNiagara` 대응).
- 프리팹 override는 `parameterOverrides` 항목 단위다(UE `TemplateParameterOverrides`·`InstanceParameterOverrides` 구분을 Rocks 프리팹 override가 대신한다).
- Tryout(편집 World 복제)에서 효과 상태는 복제하지 않고 새로 시작한다.

## 12.7 네트워크

EIP 21절 그대로: 개별 입자를 복제하지 않는다. 복제 대상은 효과 시작·정지 이벤트와 User 매개변수(필요한 것만, 게임 코드가 고름)다. 효과는 시각 전용이라 서버 판정에 쓰지 않는다. GPU 충돌 결과는 게임 판정에 쓰지 않는다.

## 12.8 전용 서버

전용 서버 타깃은 `PlumeRender`(ClientOnly)를 싣지 않으므로 `PlumeSceneBridge` 구현이 없다(3.3절). `EffectComponent`가 활성되지 않는 것은 서버에 `PlumeWorldSubsystem`이 없어서다(PUD159 — bridge가 없는 것은 장면 행이 없다는 뜻일 뿐이다, 10.18.4절). UE와 같다: 그릴 수 없는 환경(전용 서버·commandlet)에서는 `Activate`가 시뮬레이션을 시작하지 않고, 자동 파괴 컴포넌트는 바로 제거한다(`NI/Private/NiagaraComponent.cpp:1323–1330`). 효과 결과(Export 포트 콜백 등)에 기대는 게임 규칙은 서버에서 성립하지 않으므로 검증 규칙(18.9절)이 "Export 포트를 쓰는 효과가 게임 판정 경로에 연결됨"을 경고한다.

## 12.9 컷신·시간 제어

컷신 재생기(SequencePlayer)가 효과를 시간 축에 올릴 때 `DesiredAge` 모드로 seek한다. 되감기는 reset 후 앞으로 시뮬레이션(최대 시간 제한), 또는 기록 재생(13장). 트랙 편집 UI는 컷신 편집기 문서가 정한다(PUR9).

## 절 목록

- [12.10 PU11 효과 채널·매개변수 컬렉션·등급 B 나머지 포트 계획](12-GameplayIntegration/12.10-Pu11Plan.ko.md)
- [12.11 PU11a1 컬렉션 컴파일](12-GameplayIntegration/12.11-Pu11a1CollectionCompile.ko.md)
- [12.12 PU11a2 컬렉션 런타임](12-GameplayIntegration/12.12-Pu11a2CollectionRuntime.ko.md)
- [12.13 PU11a3 머티리얼 컬렉션 연결](12-GameplayIntegration/12.13-Pu11a3MaterialCollectionLink.ko.md)
- [12.14 PU11b1 효과 채널 핵심](12-GameplayIntegration/12.14-Pu11b1ChannelCore.ko.md)
- [12.15 PU11c1 채널 포트 CPU](12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md)
