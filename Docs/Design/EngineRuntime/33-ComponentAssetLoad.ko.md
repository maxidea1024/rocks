# 엔진 런타임 — 33. 컴포넌트 에셋 로드(CR4 로드 시스템)

[목차](README.ko.md)

## 33. 컴포넌트 에셋 로드(CR4 로드 시스템)

설계일 2026-11-28. 30.6절 "메시 로드"와 32장 에셋 커브 트랙이 기다리던 공용 로드 시스템이다. World 컴포넌트의 `SoftObjectRef` 에셋 참조(ERD60)를 에셋 lease로 바꾸고, 준비되면 컴포넌트에 **로드 사본**을 넣는다. 컴포넌트 종류와 무관하다: StaticMeshComponent(30장)가 처음 쓰고, 타임라인 에셋 커브(32장)·오디오 영속 사운드 참조(AudioSystem AU6)·렌더 메시 데이터(RenderBase RS0b)가 같은 시스템에 붙는다. 구현은 물리 PH6c1([물리 모듈](../PhysicsModule/07d-StageDetailsPH6.ko.md) 7.1.25절)이 한다. 렌더 세션 요구(2026-11-28)를 받았다: 종류 무관 요청·완료 통지(게임 lane)·교체·해제 순서, 늦은 옛 요청 거부(ERD64), 시스템별 다시 만들기, 확장할 수 있는 사본, 게임 lane을 막지 않는 bulk 읽기.

UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8).

### 33.1 UE 대응과 차이

- UE `UStaticMeshComponent::StaticMesh`는 하드 참조(`TObjectPtr`)라 레벨과 함께 로드되고 `SetStaticMesh`가 그 자리에서 렌더 상태를 표시하고(`E/Private/Components/StaticMeshComponent.cpp:2407` `MarkRenderStateDirty`, 렌더 상태가 없으면 `:2414` `RecreateRenderState_Concurrent`) 물리 상태를 다시 만들고(`:2418` `RecreatePhysicsState`) bounds를 갱신한다(`:2427` `UpdateBounds`).
- soft 참조의 비동기 로드는 UE `FStreamableManager::RequestAsyncLoad`(`E/Classes/Engine/StreamableManager.h:756`)가 하고, handle(`FStreamableHandle`)을 쥐는 동안 상주하며, 완료 delegate는 게임 스레드에서 불린다.
- Rocks는 World 객체 → 에셋이 soft 참조뿐이므로(ERD60) 둘을 합친다: 컴포넌트가 등록·참조 변경 때 요청하고(UE의 레벨 로드 + `RequestAsyncLoad`), 준비 통지에서 UE `SetStaticMesh`가 하던 갱신(사본 넣기·bounds·렌더 표시·물리 다시 만들기)을 한다. 그 사이 시작 준비 hook(CR4 `IsReadyToStart` — 17.4절)이 Actor 시작을 미뤄 UE의 "레벨과 함께 로드"된 상태와 같은 시점에 게임플레이가 시작된다.

### 33.2 모듈과 타입

`ComponentAssetLoader`(`EngineAssets/Public/EngineAssets/ComponentAssetLoader.h`)는 `WorldSubsystem`이다. EngineAssets에 두는 까닭: AssetManager를 가진 엔진 Subsystem(`EngineAssetsSubsystem`)과 같은 모듈이고, WorldIntegration·EngineAudio 둘 다 그 위에 있다(World·Engine은 에셋 모듈을 모른다 — 3절). WorldIntegration은 공개 의존에 EngineAssets를 더한다.

| 이름 | 뜻 |
|---|---|
| `ComponentAssetLoader` | World 하나의 컴포넌트 에셋 요청 표. 항목 키는 (컴포넌트 handle, slot) |
| `ComponentAssetReady` | 준비 통지 값: `world`, `loader`(보낸 loader — 공유 값), `component`(handle), `slot`, `asset`(요청한 대표 에셋 — 경로는 받지 않는다, 33.6절), `manager`·`lease`(성공이면 non-null), `object`(성공이면 lease의 대표 객체 handle — 공유 값 키, 실패면 null), `error`(실패면 그 코드, 성공이면 `None`), `allocator`(loader = World 할당기), `refreshed`(이미 통지한 요청의 새 판 — 33.3절 6). 통지 동안 유효 |
| `ComponentAssetShared` | 공유 값 기반(가상 소멸자). 값 타입이 파생한다(33.5절) |
| `ComponentAssetReadyFn` | `void (*)(const ComponentAssetReady&) noexcept` — 컴포넌트 타입이 주는 통지 함수 |
| `ComponentAssetLoaderStats` | 관측 값: `requests`(누적 요청), `pending`(대기 항목), `held`(lease를 쥔 항목), `refreshing`(새 판을 기다리는 항목), `failed`(실패 통지 누적), `staleNotices`(버린 늦은 통지 누적), `sharedValues`(지금 쥔 공유 값 수) |

함수(게임 스레드 전용 — AssetManager 소유 스레드):

| 함수 | 계약 |
|---|---|
| `static WorldSubsystemType Type()` | 이름 "ComponentAssetLoader", 모든 World 종류(Game·Tryout·Editor·Preview)에서 만든다 |
| `Initialize(World&)` | 엔진 Subsystem `EngineAssetsSubsystem`이 있으면 그 AssetManager를 묶는다. 없으면 World 바깥 조회 창의 계약 키 `SubsystemKeyOf<AssetManager>()`(값은 `AssetManager*` — 에디터 셸 바깥 subsystem 표가 viewport AssetManager를 넣는다, RocksStrata 37.13절 3)를 찾아 묶는다. 둘 다 없어도 성공(묶이지 않음) |
| `BindManager(AssetManager&)` | EngineAssets 없는 호스트(도구·시험)가 묶는다. 이미 다른 manager에 묶였으면 `AlreadyExists`(같은 manager는 성공). 항목은 묶인 manager가 있어야 생기므로 묶기 전 항목은 없다 |
| `Request(component, slot, asset, expectedType, ready)` | 같은 (component, slot)이 있으면 먼저 놓는다(교체). null component·asset·ready는 `InvalidArgument`, 묶인 manager가 없으면 `Unsupported`, World 종료 뒤 `ShuttingDown`, AssetManager `RequestAsset`·`OnReady`의 오류(항목을 만들지 않는다), 할당 실패 |
| `AcquireResident(component, slot, asset, ready, out)` | 이미 상주한 에셋의 항목을 바로 만든다(33.3절 7). 상주했으면 참과 준비 통지와 같은 값, 아니면 거짓(항목 없음 — 매니페스트에 없는 id도 거짓). 나머지 오류는 `Request`와 같다 |
| `Release(component, slot)` | 항목(티켓·lease)을 놓는다. 없으면 무동작. 통지는 다시 오지 않는다 |
| `ReleaseAll(component)` | 그 컴포넌트의 모든 slot을 놓는다 |
| `IsPending(component, slot)` | 첫 통지를 기다리는지(새 판을 기다리는 것은 세지 않는다) |
| `RequestChangedAssets()` | 다시 저장된 에셋의 새 판을 요청한다(33.3절 6). 프레임마다 부르고, 바뀐 것이 없으면 표를 훑지 않는다 |
| `HasPendingAssets()` | 첫 통지나 새 판을 기다리는 항목이 있는지(표를 훑지 않는다) |
| `FindLease(component, slot)` | 준비된 항목의 lease(없거나 대기·실패면 nullptr). 다음 `Release`·`Request`·`ReleaseAll`까지 유효. 나중 읽기(스트리밍 bulk — 33.5절)가 쓴다. 통지 함수 안에서는 lease가 항목 밖(지역 값)에 있어 자기 slot도 nullptr이다 — 통지 안에서는 `ready.lease`를 쓴다 |
| `FindShared<T>(ready)`·`AddShared<T>(ready, value)` | 공유 값 찾기·넣기(33.5절 — 키 (`ready.object`, `TypeKeyOf<T>`), 통지 함수 안에서) |
| `Manager()`·`Stats()` | 묶인 manager(없으면 nullptr)·관측 값 |

### 33.3 순서

1. **요청**: 컴포넌트가 등록(`OnRegister`)에서, 그리고 등록된 동안 참조가 바뀔 때 `Request`한다. 리플렉션 쓰기(인스펙터 편집·레벨 에디터 배치·prefab override·경로 쓰기)와 undo·Interactive 취소 되쓰기도 같다: 참조 필드는 `ROCKS_SETTER`(ChangeNotification CN-D13)와 `Apply`를 갖고, `Apply` 메서드가 setter와 같은 교체(옛 요청 놓기·사본 지우기·Render 다시 만들기 표시·등록된 동안 새 요청)를 한다 — 쓰기는 생성 setter(같은 값이면 무동작)가, 되쓰기는 필드 `Apply` thunk가 부른다(ERD168 — UE `UActorComponent::PostEditChangeProperty`의 재등록, `PostEditUndo`도 같다). StaticMeshComponent의 `staticMesh`(setter `AssignStaticMesh`, Apply `RestartMeshLoad`)가 처음이다. 실행 중 API `SetStaticMesh`는 그대로 Mobility를 본다(30.4절). 항목에는 일련번호(serial)를 붙이고 AssetManager `RequestAsset`(id = requested.asset, expectedType) → `OnReady(TaskLane::Game, …)`를 건다.
2. **준비 통지**: AssetManager가 다음 `Pump`(엔진에서는 `EngineAssetsSubsystem::OnFrameBegin` — World Tick 전)에서 callback을 한 번 부른다. loader는 항목이 아직 있고 serial이 같을 때만 처리한다. 성공이면 항목이 lease를 쥐고(Held) 실패면 항목이 Failed가 된다(lease 없음). 그 뒤 ready를 부른다. 통지 동안 lease는 loader의 지역 값이고, ready가 끝난 뒤 항목이 그대로면 항목으로 돌아간다(ready 안의 `Request`·`Release`가 표를 바꿔도 안전하다 — 같은 slot을 놓았으면 lease는 그 자리에서 놓인다).
3. **교체**: 같은 (component, slot)의 새 `Request`·`Release`는 옛 항목의 티켓·lease를 놓는다. 옛 티켓의 늦은 callback(Cancelled 또는 늦게 끝난 성공)은 serial이 달라 버린다(`staleNotices`). 컴포넌트 쪽도 사본을 넣을 때 요청 참조와 지금 참조를 대조한다(ERD64 — 이중 방어).
4. **해제**: 컴포넌트 `OnUnregister`(파괴 포함)가 자기가 쓰는 slot을 `Release`한다(slot을 모두 놓으려면 `ReleaseAll`). World는 등록 표지를 내린 뒤 `OnUnregister`를 부르므로 놓기는 World 연결(`HasWorld`)로 판단한다. 사본은 컴포넌트가 지운다(참조가 그대로면 다음 등록에서 다시 요청한다).
5. **World 종료**: `Deinitialize`가 남은 항목을 모두 놓고 통지 창을 닫는다. 준비 callback은 공유 inbox(`SharedPtr`)를 잡고 있어, loader가 사라진 뒤 온 callback(놓은 티켓의 Cancelled, AssetManager Shutdown의 ShuttingDown)은 받은 lease를 놓기만 한다. World의 lease·티켓은 World 파괴가 놓는다(AssetSystem 11.8절 6 종료 계약).
6. **새 판(에디터, 2026-12-23 — RocksStrata 49.5절)**: 에셋을 다시 저장하면 `AssetManager::RefreshAssets`가 다음 요청부터 새 판을 준다. `RequestChangedAssets`가 통지를 마친 항목마다 판을 확인해(`AssetVersionWatch`) 바뀐 것을 다시 요청한다. 그동안 항목은 옛 lease를 쥔다. 새 판이 오면 lease를 바꾸고 같은 ready를 `refreshed`가 참인 값으로 한 번 더 부른다. 새 판의 로드가 실패하면 Error를 남기고 통지하지 않는다. 옛 lease와 사본이 남고, 다음 저장 뒤 다시 요청한다. 로드는 되었지만 컴포넌트가 사본을 만들지 못하면 통지 안에서 `KeepCurrentVersion(ready, error)`를 부른다. 통지가 끝나면 항목이 옛 lease로 돌아가 `FindLease`와 사본이 같은 판이다. 처음부터 실패한 항목도 이 길로 살아난다. 렌더 연결(`RenderSceneConnection::BuildFrame`)이 프레임마다 부른다. 게임은 `RefreshAssets`를 부르지 않으므로 하는 일이 없다.
7. **상주 에셋 바로 얻기**(2026-12-23 — AnimationComposition 6.9절): `AcquireResident`는 로드를 시작하지 않는다. 에셋이 상주해 있으면 항목을 곧바로 Held로 만들고 준비 통지와 같은 값을 돌려준다. 부르는 쪽은 `FindShared`로 공유 값을 찾거나 그 자리에서 읽는다. 통지 함수는 부르지 않고 기억만 하며, 6의 새 판 통지에 쓴다. 재생 요청처럼 다음 `Pump`까지 기다리면 한 프레임 늦는 곳에서 쓴다. 상주하지 않았으면 `Request`를 부른다. 매니페스트에 없는 id도 오류가 아니라 거짓이다(2026-12-30). 편집기는 에셋을 처음 요청할 때 로더 테이블에 넣으므로, 여기서 `NotFound`로 끝내면 처음 쓰는 에셋을 영영 요청하지 않는다. 정말 없는 에셋은 이어서 부르는 `Request`가 `NotFound`로 알린다.

### 33.4 컴포넌트 계약

ready 함수(컴포넌트 타입의 static 함수)가 두 범위를 차례로 연다. 에셋 객체와 World 객체는 다른 Registry이고 접근 범위가 겹치지 않아야 하기 때문이다.
1. 성공이면 `manager->With(lease, …)` 안에서 대표 에셋(과 패키지 bulk)을 읽어 **로드 사본**(native 값 — 에셋 객체 포인터를 쥐지 않는다, ERD61)을 만든다.
2. 범위를 나와 `world->With<T>(component, …)` 안에서 사본을 넣는다(`ApplyLoaded…`). 컴포넌트가 이미 사라졌으면 With가 실패하고 아무것도 하지 않는다.

넣을 때(그리고 지울 때) 컴포넌트가 하는 일은 UE `SetStaticMesh`와 같다(33.1절):
- bounds 무효화.
- Render: 렌더 상태가 있으면 `MarkSystemStateDirty(Render)`(다음 갱신 지점에 렌더 상태를 지우고 다시 만든다 — 렌더는 RS0b에서 렌더 인스턴스 다시 등록, SceneChangeList 추가·제거). 없고 `WantsSystemState(Render)`가 참이면 바로 다시 만든다(UE `RecreateRenderState_Concurrent` — `StaticMeshComponent.cpp:2414`).
- Physics: `RecreateSystemStateNow(Physics)`를 조건 없이 부른다(있으면 지우고 다시, 없던 상태도 `WantsSystemState`가 참이 되면 만든다 — 메시가 들어와 형상이 생긴 경우. UE `RecreatePhysicsState` :2418). 그 프레임의 질의가 새 충돌을 본다(물리가 메시 충돌을 쓰는 PH6c2부터). 등록 전·해제 뒤에는 무동작이다.
- 다시 만들기 실패(Busy 등)는 Warning이다(조용히 넘기지 않는다).
- 다른 시스템도 같은 함수(`MarkSystemStateDirty`·`RecreateSystemStateNow` — 23.2절, 종류 무관)로 붙는다.

한 컴포넌트가 slot 여럿을 쓴다(키가 (component, slot)). slot 번호는 한 헤더(EngineAssets `ComponentAssetSlots.h` — 물리·렌더 합의 2026-12-02)에 모은다:

| slot | 상수 | 쓰는 곳 |
|---|---|---|
| 0 | `ComponentMeshAssetSlot` | StaticMeshComponent 메시 |
| 1 | `ComponentBodyMaterialAssetSlot` | body 물리 재질 override(PhysicsModule 7.1.31절 PH7a2 — `BodyMaterialResolverSubsystem`) |
| 2 | `ComponentAnimationAssetSlot` | SkeletalMeshComponent 단일 재생의 클립이나 애니메이션 블렌드(38.10절 CM7e1, CM7e4) |
| 4 | `ComponentBlackboardAssetSlot` | BlackboardComponent 기본 blackboard 에셋(AiRuntime 2.11.2절 AI1b) |
| 5 | `ComponentBehaviorTreeAssetSlot` | BehaviorTreeComponent 기본 behavior tree 에셋(AiRuntime 6.6절 AI2d2) |
| 6 | `ComponentPlumeSystemAssetSlot` | EffectComponent Plume 시스템 에셋(Plume 8.22.12절 PU5h3a) |
| 7 | `ComponentSoundAssetSlot` | AudioComponent 사운드 에셋(AudioSystem 3.63.3절 AU11a) |
| 8 | `ComponentSoundAttenuationAssetSlot` | AudioComponent 감쇠 설정 에셋(AudioSystem 3.63.5절 AU11b) |
| 9 | `ComponentSoundCategoryAssetSlot` | AudioComponent 사운드 분류 에셋(AudioSystem 3.63.5절 AU11b) |
| 10 | `ComponentStateTreeAssetSlot` | StateTreeComponent가 돌릴 에셋(StateTree 12.7절 SR6c) |
| 11 | `ComponentSmartObjectAssetSlot` | SmartObjectComponent 정의 에셋(SmartObject 4.9절 SMO3) |
| 12 | `ComponentEnvQueryAssetSlot` | EqsTestPawn이 돌릴 질의(AiRuntime 16.2절 GD4b) |
| 13 | `ComponentAnimationGraphAssetSlot` | SkeletalMeshComponent 애니메이션 그래프(AnimationGraph 15.2절) |
| 14 | `ComponentPostProcessGraphAssetSlot` | SkeletalMeshComponent 후처리 애니메이션 그래프(AnimationGraph 19.9절) |
| 15 | `ComponentPreviewBaseClipAssetSlot` | SkeletalMeshComponent 가산 블렌드의 미리 보기 바탕 클립. 편집기에서만 쓴다(AnimationBlend 10.7절) |
| 16 + i (i < 64) | `ComponentMaterialSlotFirst`·`ComponentMaterialSlotCount` | MeshComponent override 머티리얼 슬롯 i(PhysicsModule 7.1.32절 PH7b1b) — 준비 통지 하나에 시스템별 몫이 붙는다(물리: 머티리얼 사슬의 물리 재질 값, 렌더: RS0b3 섹션 머티리얼). override 수가 64를 넘으면 등록을 거부한다(오류 로그) |
| 80 + i (i < 64) | `ComponentBodyOverrideSlotFirst`·`ComponentBodyOverrideSlotCount` | SkeletalMeshComponent physics asset body override 물리 재질 i(서로 다른 에셋 순 — PhysicsModule 9.9.12절 PH9e13b). 64개를 넘는 에셋은 Warning 뒤 그 override 없이 둔다 |
| 144 + i (i < 33) | `ComponentAnimationCompositionSlotFirst`·`ComponentAnimationCompositionSlotCount` | SkeletalMeshComponent가 재생하는 애니메이션 컴포지션 i(AnimationComposition 6.9절 — 항목이 가득 차면 쓰지 않는 것부터 놓는다) |
| 177 + i (i < 8) | `ComponentSoundConcurrencyAssetSlotFirst`·`ComponentSoundConcurrencyAssetSlotCount` | AudioComponent 동시 발음 그룹 에셋 i(AudioSystem 3.63.5절 AU11b) |
| 185 + i (i < 89) | `ComponentReverbZoneAssetSlotFirst`·`ComponentReverbZoneAssetSlotCount` | ReverbZoneComponent 에셋(AudioSystem 3.63.9절 AU11d): 프리셋 1, 효과 교체의 버스 8과 효과 64, 버스 send의 버스 8과 곡선 8 |
| 274, 275 | `WorldDefaultReverbAssetSlot`, `WorldDefaultMixAssetSlot` | World 오디오 설정(AudioSystem 3.63.11절 AU11e). 키의 객체는 유효 WorldSettings Actor다 |
| 276 + i (i < 32) | `ComponentSoundParameterAssetSlotFirst`·`ComponentSoundParameterAssetSlotCount` | AudioComponent SoundGraph 파라미터가 쓰는 clip과 bank(AudioSystem 3.63.15절 AU11g2) |
| 308 + i × 8 + j (i < 4, j < 8) | `ComponentSoundModulatorAssetSlotFirst`·`ComponentSoundModulatorAssetSlotCount` | AudioComponent 모듈레이터 에셋(AudioSystem 3.63.15절 AU11g3): 대상 i의 목록 j |
| 340 + k (k < 32) | `ComponentPlumeUserObjectSlotFirst`·`ComponentPlumeUserObjectSlotCount` | EffectComponent 객체 override의 에셋(Plume 10.17.4절) |
| 372 + i (i < 64) | `ComponentStateTreeOverrideSlotFirst`·`ComponentStateTreeOverrideSlotCount` | StateTreeComponent가 연결 상태의 에셋을 바꾸는 항목 i(StateTree 12.7절). 64개를 넘는 표는 거부한다 |
| 436 + i (i < 64) | `ComponentAnimationLayerAssetSlotFirst`·`ComponentAnimationLayerAssetSlotCount` | SkeletalMeshComponent의 애니메이션 그래프에 고른 레이어(AnimationGraph 19.8절) |
| 500 + i (i < 64) | `ComponentPostProcessLayerAssetSlotFirst`·`ComponentAnimationLayerAssetSlotCount` | SkeletalMeshComponent의 후처리 그래프에 고른 레이어(AnimationGraph 19.9절) |
| 564 | `ComponentVirtualTextureAssetSlot` | VirtualTextureVolumeComponent 런타임 가상 텍스처(VirtualTexture 5.3절) |
| 565 | `ComponentPoseRetargetAssetSlot` | PoseRetargetComponent가 노드의 것 대신 쓸 에셋(PoseRetarget 5.3절) |
| 566 | `ComponentControlRigAssetSlot` | ControlRigComponent 컨트롤 rig(ControlRig 12.1절) |
| 567 | `ComponentTextFontAssetSlot` | TextRenderComponent 글꼴(Font 18.6절) |
| 568, 569 | `ComponentHapticEffectAssetSlot`, `ComponentHapticAttenuationAssetSlot` | HapticComponent 효과와 감쇠(InputActions 10.3절) |
| 570 | `ComponentSoundEffectChainAssetSlot` | AudioComponent 효과 체인(AudioSystem 3.72.3절) |
| 571–698 | `ComponentBillboardCurveAssetSlotFirst`, 128개 | MaterialBillboardComponent 요소의 크기와 불투명도 커브([48장](48-MaterialBillboard.ko.md) 48.5절) |

메시 슬롯 기본 머티리얼(`MeshMaterialSlot::material`)은 hard 참조라 메시와 함께 상주한다(따로 요청하지 않는다 — 메시 통지에서 읽는다). 렌더 RS0b의 메시 컴포넌트(렌더 세션 2026-11-28): 메시 slot 하나 + override 머티리얼 범위. 시작 준비는 모든 slot을 기다리고, 머티리얼 하나가 실패하면 그 섹션은 메시 슬롯 머티리얼로 그린다(Warning).

붙을 자리(이 단계 밖): 타임라인은 트랙마다 slot 하나(32장 `ApplyLoaded…Curve`). 오디오 `AudioComponent`의 영속 사운드 참조(AU6)는 ready 안에서 `AudioEngineSubsystem::LoadCookedClip(clip, package, manager, lease)`(Game 스레드 — 같은 쿠킹 데이터면 무동작, sidecar는 스스로 `OpenStreamedBulk`)를 부른 뒤 준비로 친다(오디오 세션 2026-11-28).

시작 준비: 요청이 성공한 slot이 대기 중이면 컴포넌트 `IsReadyToStart`가 거짓이다(17.4절 — 소유 Actor 시작을 미룬다). 통지(성공·실패)·해제가 대기를 푼다. 실패는 Warning을 남기고 준비로 친다(사본 없이 시작 — UE의 메시 없는 컴포넌트와 같다, 조용한 대체 금지). loader가 없는 World(호스트가 Subsystem 목록에 넣지 않음)·묶인 manager 없음·요청 실패도 Warning을 남기고 대기하지 않는다 — 없음은 프로세스에서 처음 한 번, 요청 실패는 매번.

### 33.5 로드 사본과 bulk 읽기

- 사본은 컴포넌트 타입마다 하나의 native struct다. StaticMeshComponent는 `StaticMeshLoadInfo`(WorldIntegration): 확장 bounds·머티리얼 슬롯 수(30.3절 지금 값), 물리 충돌 사본(PH6c2 — 단순 충돌 원소·complexity·미룬 형상 수, PhysicsModule 7.1.26절. convex 점은 PH6c3), 렌더 몫(RS0b — 메시 렌더 데이터 handle·섹션별 머티리얼 참조)이다. 시스템이 자기 필드와 채우기 함수를 더한다. 채우기는 `ReadStaticMeshLoadInfo(mesh, info)`가 한 곳에서 한다(시스템별 부분 함수를 차례로 부른다 — 패키지 bulk가 필요한 시스템이 생기면 인자를 더한다).
- **패키지 안 bulk**(쿠킹 패키지에 함께 실린 byte — `Package::BulkBytes`)는 상주 메모리라 ready 안에서 복사한다(IO 없음).
- **스트리밍 bulk**(sidecar — AssetSystem 20.6절 PR12)는 ready 안에서 기다리지 않는다. 필요한 시스템이 `FindLease`의 lease로 `AssetManager::OpenStreamedBulk`를 열어 비동기로 읽고, 완료를 자기 단계(렌더 lane 업로드 등)에서 처리한다. 게임 lane의 IO 대기는 금지다.
- **다른 lane으로 넘기는 lease**: 시스템은 lease 복제본을 자기 몫 사본에 담아 자기 lane으로 넘길 수 있어야 한다(렌더 요구 2026-11-28 — 컴포넌트가 메시를 바꾸거나 놓아도 렌더 lane은 이미 기록한 프레임(최대 frame slot 수)의 GPU 사용이 끝날 때까지 옛 메시 렌더 데이터를 쥔다. 복제본은 SceneChangeList로 렌더 lane에 넘어가고 GPU 완료 gate 뒤에 놓인다). 확인(2026-11-28): `AssetLease`는 move-only이고 소멸은 어느 스레드에서도 된다(다음 Pump가 반영 — AssetManager.h). 이동·다른 스레드 소멸은 이미 된다. **복제 함수는 없다** → 에셋 쪽 요구 CL-R1: `AssetManager::DuplicateLease(const AssetLease&) → Result<AssetLease>`(게임 스레드, 같은 상주 단위의 새 lease, 회수·무효 lease는 StaleHandle). lane 전달 표지(`ROCKS_LANE_TRANSFERABLE` — MetaSchema `<Meta/LaneTransfer.h>`)는 `AssetLease`에 붙이고, 못 붙이면 렌더가 RS0b에서 자기 포장 타입에 붙인다. CL-R1은 렌더 세션이 에셋 세션(rocks-2c)에 전달했다(2026-11-28). RS0b 전에 필요하다(이 단계는 쓰지 않는다).
- **공유 값**(2026-12-02, 물리 PH6e2 — UE 컴포넌트들이 메시의 BodySetup 하나를 쓰는 자리, `UStaticMeshComponent::GetBodySetup`): 같은 대표 에셋 객체를 읽은 통지들이 파생 값 하나를 나눈다. 값 타입은 `ComponentAssetShared`(가상 소멸자 기반)에서 파생하고, 통지 함수 안에서 `ready.loader->FindShared<T>(ready)`로 찾고 없으면 만들어 `AddShared(ready, value)`로 넣는다. 키는 (`ready.object` — lease의 대표 객체 handle, 다시 로드하면 바뀐다, `TypeKeyOf<T>`)다. 값은 그 객체를 쥔 Held 항목이 하나라도 있는 동안 살고, 마지막 항목이 놓이면(Release·교체·ReleaseAll·World 종료) 놓인다. 값은 여러 컴포넌트가 읽으므로 이미 나눠 준 내용은 바꾸지 않는다. 나중에 만든 파생 값을 게임 스레드에서 목록에 더하는 것은 된다(SmartObject 7.3절의 실행 사본 목록). 값의 할당기는 `ready.allocator`(loader = World 할당기 — World보다 오래 산다)라, 컴포넌트가 값 안의 `SharedPtr` 원천을 그대로 나눠 가져도 된다. 넣기 오류: 실패 통지(객체 없음)는 `InvalidArgument`, 같은 키가 있으면 `AlreadyExists`, 그 객체를 쥔 항목이 없으면(통지 함수가 자기 slot을 놓았고 같은 객체를 쥔 다른 항목도 없음, 또는 holder 등록 할당 실패 — loader가 원인 Warning) `NotFound`, 할당 실패. 공유 값에는 객체마다 정해지는 바꾸지 않는 값만 둔다 — 컴포넌트별 몫(lease 복제본 CL-R1·바뀌는 렌더 상태)은 넣지 않고 컴포넌트가 사본을 넣을 때 만든다(공유 값은 loader가 쥐고 여러 컴포넌트가 읽는다). StaticMeshComponent는 `StaticMeshLoadInfo`를 공유 값으로 읽고 넣을 때 원천 포인터를 나눈다(PhysicsModule 7.1.30절 PH6e2 — 원천이 컴포넌트 할당기 것이 아니면 깊게 복사).
- **객체 공유 값**(2026-12-11, 물리 PH9e4c — ERD82): 대표 에셋이 hard 참조로 상주시키는 다른 객체(예: 스킨 메시의 physics asset)에서 만든 파생 값을, 그 객체를 쓰는 여러 메시·override 통지가 나눈다(UE physics asset 객체 하나의 body setup을 모든 메시가 쓰는 자리). `ready.loader->FindObjectShared<T>(object)`로 찾고 없으면 만들어 `AddObjectShared(object, value)`로 넣는다. 키는 (객체 handle — 다시 로드하면 세대가 달라진다, `TypeKeyOf<T>`)다. loader는 값을 **약하게** 쥔다: 값은 그것을 가진 쪽(메시 공유 값·컴포넌트)이 있는 동안 살고, 아무도 안 가지면 찾기가 빈 포인터다(그 객체를 쥔 loader 항목이 없을 수 있어 holder 수명(ERD81)을 쓰지 않는다). 만료된 항목은 넣기 때 치운다(그때까지 값이 없는 control block이 남는다). T는 export 타입 키(`ROCKS_DECLARE_NATIVE_TYPE_KEY`)를 선언한다(Modular 구성에서 모듈마다 키가 갈리지 않게). 넣기 오류: null 객체·빈 값 `InvalidArgument`, 같은 키의 살아 있는 값 `AlreadyExists`, 할당 실패. 관측 값 `objectSharedValues`는 살아 있는 값 수다. World 종료(`Deinitialize`)가 표를 비운다. 게임 스레드 전용(loader와 같다).
- 사본을 만드는 CPU 비용이 큰 일(실행 중 convex hull — PH6c3)은 쿠킹 형상 너겟(PH6e)이 없앤다. 그 전까지 편집기·개발 빌드에서만 하고 그 비용은 그 단계가 적는다.

### 33.6 한계

- 하위 객체 경로가 있는 soft 참조(`SoftObjectRef`의 경로가 비지 않음)는 받지 않는다: 컴포넌트가 요청하지 않고 Warning을 남기며, 사본 넣기도 거부한다(`InvalidArgument`). loader는 에셋 id만 받는다. 메시·커브·사운드 참조는 대표 에셋이다. 필요해지면 경로 해석(AssetSystem 객체 경로)을 더한다.
- 같은 에셋을 여러 컴포넌트가 요청하면 AssetManager 요청이 컴포넌트마다 하나다(상주 단위는 AssetManager가 하나로 공유한다). 로드 사본은 같은 에셋 객체를 읽은 통지들이 공유 값으로 나눈다(33.5절 — 읽기는 객체마다 한 번, ERD81). 장면 형상 공유(PH6e1)는 그 원천 위의 물리 쪽 공유다.
- 쿠킹 의존(레벨 패키지의 soft 참조를 쿠킹 대상으로 세기 — AssetSystem 10절)은 이 장 밖이다(30.6절 그대로).
- 우선순위는 `Normal` 하나다. 거리·가시성 우선순위는 스트리밍 단계 몫이다.

### 33.7 결정·시험

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| ERD75 | 로드 시스템 자리 | EngineAssets의 World Subsystem `ComponentAssetLoader`, 컴포넌트 종류 무관(handle + slot + 통지 함수) | AssetManager 소유 모듈, WorldIntegration·EngineAudio 공용 |
| ERD76 | 통지 시점 | AssetManager Pump의 Game lane callback(엔진 프레임 시작, World Tick 전)에서 바로 사본을 넣는다 | 같은 프레임 Tick·시작 판정이 사본을 본다 |
| ERD77 | 늦은 통지 | 항목 serial(loader) + 요청 참조 대조(컴포넌트, ERD64) | 교체·해제와 완료의 순서 |
| ERD78 | 시작 준비 | 대기 slot이 있으면 `IsReadyToStart` 거짓, 실패는 Warning 뒤 준비 | UE 하드 참조의 "레벨과 함께 로드" 시점, 조용한 대체 금지 |
| ERD79 | 넣은 뒤 갱신 | bounds 무효화·Render 다시 만들기 표시·물리 상태 즉시 다시 만들기 | UE `SetStaticMesh`(33.1절) |
| ERD80 | bulk | 패키지 bulk는 ready에서 복사, 스트리밍 bulk는 lease로 비동기 | 게임 lane IO 대기 금지(렌더 요구 4) |
| ERD82 | 의존 객체 사본 | 대표 에셋이 hard 참조하는 객체의 파생 값을 loader 객체 공유 값으로 나눔(키 = 객체 handle + 값 타입, loader는 약한 참조 — 수명은 값을 가진 쪽) | UE physics asset 객체 하나를 여러 메시가 씀, 의존 객체는 loader 항목이 없어 holder 수명을 못 씀 |
| ERD168 | 리플렉션으로 바뀐 참조 | 참조 필드에 `ROCKS_SETTER` + `Apply`(교체 메서드) — 그 필드만 다시 요청한다 | UE는 편집마다 컴포넌트를 재등록한다(`PostEditChangeProperty`). Rocks `staticMesh`는 setter 없는 `ReadOnly`라 리플렉션 쓰기가 거부됐고(CN-D14) 인스펙터·배치가 메시를 바꿀 수 없었다(2026-12-18 Strata 기본 도형 배치에서 발견). setter·Apply는 쓰기와 undo 되쓰기를 한 곳에서 맞춘다(Actor `hidden` 등과 같은 꼴). 버린 대안: 타입 hook `AfterEdit`·`AfterUndo` — ReadOnly 거부가 그대로 남는다. 모든 필드 편집에 재등록 — 렌더·물리 상태를 필드마다 다시 만든다 |
| ERD183 | 새 판 통지 | 같은 ready를 다시 부른다(`refreshed`). 새 통지 함수를 받지 않는다 | ready는 원래 "사본을 만들어 바꾸어 넣기"라 두 번째 호출도 같은 일이다. 등록된 통지 함수 여덟을 확인했고 블랙보드만 고쳤다(값을 담은 뒤에는 key 배치를 바꾸지 않는다 — 다음 초기화가 새 판을 쓴다) |
| ERD81 | 인스턴스 사이 사본 | 같은 대표 에셋 객체의 통지들이 loader 공유 값 하나를 나눔(키 = 객체 handle + 값 타입, 수명 = 그 객체를 쥔 항목이 있는 동안), 실패는 공유 안 함 | UE 컴포넌트들의 BodySetup은 메시 하나(`GetBodySetup`), 물리 장면 공유 형상이 원천 주소로 맞음 |

시험 `WorldIntegration/Tests/StaticMeshLoadTests.cpp`(`MeshLoad_` 접두 — 쿠킹 StaticMesh 패키지와 손으로 돌리는 로더 IO·worker 위 AssetManager, 텍스처 렌더 캐시 시험과 같은 rig, 순서는 모두 시험이 정한다):
1. 등록 요청 → Pump 뒤 사본(bounds·슬롯 수)·bounds 갱신·`FindLease`, 대기 동안 Actor 시작 안 함 → 통지 뒤 프레임에 시작.
2. 교체: A 대기 중 B로 바꾸면 A 통지를 버리고(staleNotices) B만 들어간다. A 준비 뒤 B로 바꾸면 사본을 지우고 B 통지에서 다시 채운다. null로 바꾸면 사본 없음·대기 없음.
3. 해제: 컴포넌트 파괴(준비된 것과 대기 중인 것) 뒤 Settle하면 상주 단위 0. 파괴 뒤 온 통지는 무동작.
4. 실패: 매니페스트에 없는 id는 요청 오류(Warning, 대기 없음). 로드 실패(IO 오류)는 Failed 통지(Warning, 준비로 침, 사본 없음).
5. loader 없는 World·묶이지 않은 loader: 요청 없음, 대기 없음, Actor 바로 시작. `BindManager`의 `AlreadyExists`. EngineAssets 없는 World의 바깥 계약 키 `AssetManager` 묶기(`MeshLoad_OuterManagerBinds`).
6. 공유 값(ERD81 — `MeshShare_` 접두): loader 규칙(같은 에셋 두 slot 값 하나·다른 타입 못 찾음·`AlreadyExists`·실패 통지 `InvalidArgument`·자기 slot을 놓은 뒤 `NotFound`·한 slot을 놓으면 남고 모두 놓으면 0·ReleaseAll도 놓음), 같은 메시 컴포넌트들의 원천 포인터 공유와 물리 공유 형상 하나(PhysicsModule 7.1.30절 PH6e2 시험).
6. 객체 공유 값(ERD82 — PhysicsModule 9.9.3절 PH9e4c 시험 `SkeletalPhysicsLoad_` 접두): 다른 메시·override가 같은 physics asset 사본, 값을 가진 쪽이 모두 사라지면 0.
6. World 종료: 준비된 항목(lease)과 대기 항목이 있는 채 World를 지우고 Pump하면 늦은 callback이 무동작(inbox 닫힘)이고 상주 단위 0.
7. ready 안 재진입: 통지 함수가 같은 컴포넌트의 다른 slot을 `Request`해도(시험 컴포넌트) lease가 항목으로 돌아간다.
8. 시스템 다시 만들기: 사본을 넣고 지울 때 Render 다시 만들기 표시가 선다(Render 상태를 원하는 시험 컴포넌트의 Create 횟수). 물리 상태 즉시 다시 만들기는 메시 충돌 body가 생기는 PH6c2 시험이 확인한다.
9. 하위 객체 경로 참조: 요청하지 않는다(Warning, 대기 없음, Actor 바로 시작 — 33.6절). 실패 경로(4)와 함께 메시 로드 로그 범주의 Warning 수를 센다.
10. 리플렉션으로 바뀐 참조(ERD168 — `MeshLoad_EditRequestsNewMesh`): 등록된 컴포넌트의 `staticMesh`를 `EditField`로 A → B로 바꾸면(ReadOnly지만 setter라 받는다) A 사본이 지워지고 Pump 뒤 B 사본이 들어온다. 같은 값 편집은 쓰지 않아 요청하지 않는다(대기 없음). undo(`ApplyUndo`)로 A로 돌아가면 Apply가 다시 A를 요청해 사본이 A다.
