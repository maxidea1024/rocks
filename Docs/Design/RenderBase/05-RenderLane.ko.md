## 5. 렌더 lane

### 5.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 스레드 | 전용 OS 스레드 하나를 task graph의 렌더 스레드로 붙이고 그 큐를 처리한다 | `RC/Private/RenderingThread.cpp:321, 227–262` |
| 시작 | 스트리밍 정지 → flush → 게임 스레드가 RHI 소유권을 놓음 → RHI 스레드 모드 결정 → 스레드 생성·붙음 대기 → 설정 전파기 등록 → 펜스 왕복 → heartbeat 스레드 | `:561–654`(소유권 `:582`) |
| 종료 | heartbeat 정지 → flush → RHI 스레드 삭제 → 렌더 루프 탈출 작업 → Join → 게임 스레드가 소유권을 다시 잡음 → 지연 정리 묶음 삭제 | `:668–760`(소유권 `:746`) |
| 스레드 없는 경로 | 렌더 스레드가 없으면 명령을 바로 실행한다 | `RC/Public/RenderingThread.h:149, 504–525`, `Launch/Private/LaunchEngineLoop.cpp:2869–2872` |
| 명령 | 이동 전용 함수 세 형태(인자 없음·명령 목록·immediate 명령 목록) | `RC/Public/RenderingThread.h:180–184, 1087–1089` |
| 명령 큐 | 데스크톱 기본 모드: 뮤텍스로 보호하는 큐에 넣고, 비어 있다 처음 찰 때만 렌더 스레드용 task 하나를 띄워 FIFO로 비운다. 모바일 셰이더 플랫폼과 렌더하지 않는 앱: 명령마다 task 하나 | `RC/Private/RenderingThread.cpp:129–149, 1905–1935`, `RC/Public/RenderingThread.h:394–435, 508–515` |
| 보조 직렬 pipe | worker에서 직렬 실행하는 pipe. Engine 모듈의 SkeletalMesh와 플러그인 Niagara·Cable·Groom이 쓴다 | `RC/Public/RenderingThread.h:561`, `RC/Private/RenderingThread.cpp:2380–2416`, `Engine/Private/Rendering/RenderCommandPipes.cpp:5`, `Plugins/FX/Niagara/…/NiagaraComponent.cpp:58`, `Plugins/Runtime/CableComponent/…/CableComponent.cpp:20`, `Plugins/Runtime/HairStrands/…/GroomResources.cpp:45` |
| 지연 기록 명령 목록 | 다른 스레드에서 잠금 없이 기록해 두었다가 나중에 끼워 넣는다 | `RC/Public/RenderingThread.h:725–740, 803–832` |
| 동기화 | 펜스는 깊이 셋(렌더 스레드 처리·GPU 제출·스왑체인 flip). 게임 대기는 1 ms 단위로 기다리며 메시지 펌프와 상태 검사를 돌리고, 120초를 넘기면 hang 보고 후 종료 | `RC/Public/RenderCommandFence.h:14–53`, `RC/Private/RenderingThread.cpp:977–1051, 1089, 1096–1257` |
| 프레임 지연 한도 | 렌더 스레드 펜스는 N−1 프레임, 더 깊은 단계는 설정에 따라 기본 N−2까지 겹친다 | `:2435–2451, 2454–2572` |
| 실패 | Windows SEH로 잡아 상태를 기록하고 게임 스레드가 감지해 종료 | `:381–408, 816–842` |
| 렌더 스레드 tickable | heartbeat 스레드가 sleep 폴링으로 tick 명령을 넣는다 | `:466–484`, `RC/Public/TickableObjectRenderThread.h:61–95` |

### 5.2 Rocks 구조

```text
게임 lane                                렌더 lane(DedicatedLane)                   장치
RenderNotices 비우기(완료 결과 수신)  ◀── 완료 통지
FrameSlot 확보(메시지 펌프하며 대기)
World → FramePacket 추출
RenderLane::Post(프레임 packet) ──────▶ 그래프 구성·기록 ──────────────────────▶ Submit → GpuFencePoint
RenderLane::Post(자원·Retire) ────────▶ DeviceResourceOwner 갱신                   │
RenderLane::Post(표면 작업) ──────────▶ 스왑체인 생성·resize·파괴                  │
                                       fence 완료 이벤트 수신 → slot 완료·회수 ◀──┘
```

- 렌더 lane은 CP1 `DedicatedLane`의 인스턴스다. lane 작업 종류는 넷으로 닫는다: 프레임 packet 처리, 장치 자원 생성·갱신·`Retire`, 표면 작업(스왑체인 생성·resize·파괴, 표면 소실·재생성), lane 표지.
- **전달 가능한 타입.** lane 작업이 받는 값 타입은 "렌더 전달 가능" 표시를 명시 등록한 것만 허용한다(등록되지 않은 타입은 컴파일 오류). 등록 타입이 리플렉션 스키마를 가지면 Development에서 Object 참조 필드가 없는지 검사한다. **이벤트 필드(`FieldKind::Event` — `Event<Args...>`, 이벤트 리플렉션 ED9)도 거부한다(개정 61):** 강한 참조는 아니지만 구독(대상 객체·함수)과 발행자를 붙잡으므로, 렌더 lane으로 넘어가면 게임 객체의 수명·스레드 규칙(게임 lane 전용 — Object 접근)을 렌더 lane이 어기게 된다. 판정은 `IsEventField`이고 거부는 다른 Object 참조와 같은 `InvalidArgument`다. 원시 포인터는 C++ 타입 검사로 걸러낼 수 없으므로(trivially copyable 구조체 안의 포인터) 이 두 단계가 강제할 수 있는 범위다. 프레임 packet의 가변 길이 목록은 그 프레임 slot의 프레임 arena(CP3)에 둔다.
  - **위치(개정 66).** 등록 표지·개념·스키마 검사는 RenderBase가 아니라 Core `MetaSchema`(헤더 전용)의 `Meta/LaneTransfer.h`에 둔다: 표지 `LaneTransferRegistered<T>`, 등록 매크로 `ROCKS_LANE_TRANSFERABLE(T)`(전역 이름공간), 개념 `LaneTransferable`(등록·참조 아님·포인터 아님·nothrow 이동 생성·nothrow 소멸), Development 검사 `CheckLaneTransfer<T>()`(리플렉션 스키마가 보이면 `detail::LaneTransferSchemaAllowed`, 실패 `InvalidArgument`, Release는 생략), 모두 `rocks` 이름공간. 렌더 lane 작업은 이것을 그대로 요구한다. 이유: 장치·그래프에 의존하지 않는 모듈(UI 장면 추출 `UiCore` — UiToolkit 18.6절 요청 4, 장면 기술 값 `RenderData` — [렌더러](../Renderer/README.ko.md) 3.2절)도 렌더 lane으로 넘길 값에 같은 규칙을 걸어야 하는데, 스키마를 아는 가장 낮은 모듈이 `MetaSchema`다(`TypeSchema`·`GeneratedType`·`IsEventField`가 거기 있다). 판정 함수는 `constexpr` 인라인이어서 모듈이 헤더 전용으로 남는다. 이름은 렌더 전용이 아니므로 "lane 전달"로 했다. 버린 대안: (1) RenderBase에 두고 UiCore가 약한 자체 개념을 쓴다 — 규칙이 둘로 갈린다. (2) 새 작은 모듈 — 헤더 하나에 모듈 경계·빌드 규칙만 늘고 의존은 `MetaSchema`와 같다. (3) Core `Task`(`DedicatedLane`)에 둔다 — 스케줄러가 리플렉션 스키마에 의존하게 된다. UE 5.8 대응은 없다: 가장 가까운 것은 렌더 명령 lambda(`ENQUEUE_RENDER_COMMAND`)의 캡처 관례인데 UE는 캡처 내용을 검사하지 않는다(1절 결정표 "게임 → 렌더 전달").
- **인라인 모드**는 CP1 인라인 모드(trampoline)를 쓴다. 두 모드의 결과(장치 호출 열, 자원 상태)가 같아야 한다.
- **완료 통지 큐** `RenderNotices`: readback 결과, timestamp, `Retire` 회수 완료, 셰이더 공급 완료 같은 결과를 렌더 lane이 넣고, 게임 lane이 프레임 시작 때 비운다. 게임 쪽 CPU 데이터를 GPU 완료 뒤까지 붙잡아야 하는 경우(ObjectRuntime `BackendLease`, `ObjectRefs.h:216–220`) 그 해제는 게임 쪽 통합 계층(WorldIntegration)이 이 통지를 받아 한다. RenderBase는 ObjectRuntime에 의존하지 않는다. 텍스처 스트리밍의 mip 전송 완료는 이 큐를 쓰지 않는다. 전송 큐가 자기 결과를 돌려준다([텍스처 스트리밍](../TextureStreaming/README.ko.md) 5.6절, 개정 116).
- **fence 관찰.** 렌더 lane은 GX7 완료 이벤트를 lane 작업으로 받는다(폴링하지 않는다). 그래서 lane이 놀고 있어도 slot 완료와 회수가 진행된다.
- 보조 직렬 pipe와 지연 기록 명령 목록은 후속이다. 병렬 장면 준비(계획 8.4절)가 생길 때 CP2 직렬 체인으로 만든다.

### 5.3 프레임 slot과 대기 규칙

- 프레임 slot은 2–3개다(계획 8.2절, 개수는 설정). slot마다 완료 표지가 둘이다: **lane 처리 완료**와 **GPU 완료**(그 프레임의 모든 queue `GpuFencePoint` 완료). UE 펜스 깊이 셋 가운데 앞의 둘에 해당한다.
- 게임 lane은 프레임 시작 때 slot을 확보한다. 빈 slot이 없으면 가장 오래된 slot의 GPU 완료를 기다린다. 렌더 lane은 게임 lane을 기다리지 않으므로 한 방향 대기다.
- **대기 중 메시지 펌프.** 게임 lane이 창 스레드이면 slot 대기는 OS 메시지를 펌프하는 이벤트 대기다. DXGI의 present·resize는 창 스레드로 동기 메시지를 보내므로, 창 스레드가 펌프 없이 막히면 교착이 난다(Microsoft DXGI 문서 "Multithread Considerations"). UE도 대기 중 메시지를 펌프한다(5.1절 동기화 행).
- **예외.** (1) 표면 소실 handshake: Android가 surface를 거둘 때 앱 스레드는 렌더 lane의 surface 사용 중단(표면 작업 완료)을 동기로 기다려야 한다(P13). (2) 전체 비우기 `RenderLane::Drain`: 종료·장치 재생성·시험 전용이며 호출 이유(열거)를 인자로 받아 계측에 남긴다. 일반 자원 해제는 `Retire`로 하고 비우기를 쓰지 않는다. 자원 해제 뒤 비우기까지 하는 API는 두지 않는다.
- 대기 시간 상한(UE 120초 hang 판정, 5.1절)은 진단 전용이다. 프레임 slot을 기다리는 `BeginFrame`은 상한을 넘기면 hang을 보고하고 실패로 끝낸다. 나머지 대기(`WaitMarker`, `WaitFramesIdle`, `DrainRetires`, `CloseResources`, `Drain`, `Stop`)는 실패하지 않고 끝까지 기다린다(개정 121, 5.5절). 상한을 기능 판정에 쓰지 않고, 디버거 연결·명시 정지 계수가 있으면 끈다. 시험은 시간 초과에 기대지 않는다. 시작 작업(`OnLaneStart`)이 끝나기 전의 대기는 상한을 넘겨도 실패가 아니다: 셰이더 캐시가 비면 엔진 셰이더를 모두 컴파일하느라 오래 걸린다. Warning 한 줄과 `RenderLaneStats::startupWaitReports`를 남기고 다시 잰다(개정 97). 시작 작업만 기다릴 때는 `RenderLane::WaitReady`를 부르며 같은 규칙이다. 첫 `BeginFrame`도 이것으로 기다린다(개정 98).
- 렌더 설정(CP4)은 프레임 packet에 snapshot으로 담는다. 렌더 쪽 사본 주소에 쓰는 전파는 하지 않는다.
- **프레임 packet 수명(개정 60).** packet은 그 slot의 프레임 arena를 가리킬 수 있으므로(가변 길이 목록) slot을 돌려주기 전에 끝나야 한다. `SubmitFrame`은 진입 직후 packet을 지역 값으로 옮겨 **모든 반환 경로에서 소비**한다(빈 함수·잘못된 ticket·종료 단계·전달 검사·게시 실패 — 실패 뒤 호출자의 packet은 옮겨진 원본이다). lane 작업은 `render(context, packet)` → **packet 파괴** → 지연 Retire 처리(`FinishDeferredRetires` — packet 소멸자가 요청한 Retire도 이 프레임에서 처리한다) → lane 처리 완료 표지(`FinishFrame`, slot 반환 시작) 순서다. 그래서 게임 lane이 다음 `BeginFrame`에서 그 slot의 arena를 비울 때 lane 스레드가 같은 arena를 읽지 않는다. 이전에는 packet이 lane 작업 객체에 담긴 채 작업이 끝난 뒤(`DedicatedLane` 작업 객체 해제) 파괴되어, Thread 모드에서 slot이 Free가 된 뒤 arena Reset과 경쟁할 수 있었다(UI 세션 보고). 자원·표면 작업의 값은 arena를 쓰지 않으므로 그대로다.
- **GPU가 놀지 않게 하는 두 상한(개정 113).** slot이 둘이어도 장치 안에서 렌더 lane이 GPU를 기다리면 다음 프레임을 미리 내지 못해 GPU가 논다.
  - 기록 저장소: D3D12의 `MaxCommandAllocators`는 512다(graphics와 compute가 저마다. 개정 122 전에는 64). UE는 상한 없이 만든다(`FD3D12Device::ObtainCommandAllocator`). 겹치는 양은 프레임 slot이 정하므로, 이 상한은 끝나지 않은 제출이 끝없이 쌓이는 잘못만 막는다. 정상 실행이 닿으면 결함이다. 128일 때는 세 프레임이 겹친 항모(Medium, 수직 동기화 끔)가 닿아 약 3분에 20724번 기다렸다. 닿으면 소유 스레드가 아닌 쪽의 업로드는 기다리지 않고 `Busy`로 실패하며, 이것도 Warning으로 남긴다. 프레임 기록, 업로드, readback 요청이 저마다 하나씩 쓰므로 프레임 하나가 여러 개를 쓴다. 저장소는 쓰는 만큼만 만들고 장치가 없어질 때까지 갖는다. 상한에 닿아 기다리면 횟수와 시간을 Warning으로(graphics만), 끝날 때 만든 수를 Info로 남긴다.
  - 잰 값(2026-12-29, GTX 1060 3GB, Release, SkyCarrier 라이팅 룸, Radia, 같은 실행 파일에서 상한만 바꿈). 기다린 횟수는 1280x720 110프레임이다.

    | 상한 | 기다린 횟수 | 쓴 수 |
    | --- | --- | --- |
    | 8 | 713–911 | 8 |
    | 16, 24, 32 | 1071–1236 | 상한 |
    | 64 | 3–10(시작할 때) | 64 |

    상한이 32 이하면 프레임마다 7–11번 기다렸다. 저장소 자체의 메모리는 작다: 두 프레임이 이미 겹치는 때에는 상한 8과 64의 전용 메모리가 2145와 2166 MB로 비슷하다.
  - **기다림이 없어지면 두 프레임이 정말로 겹치고, 그래프의 임시 메모리가 두 벌이 되었다(개정 119에서 고침).** transient heap은 그것을 쓴 그래프의 fence가 끝나야 다시 썼기 때문이다(8장 RG5). 640x360에서 전용 메모리가 상한 8은 1756 MB, 32와 64는 약 2160 MB였다. GI를 끄면 늘지 않았다(1411 MB). 3 GB 카드는 이때 메모리가 넘쳐 프레임이 약 50 ms에서 350 ms로 느려지곤 한다. 상한 8에서도 가끔 그랬다. 개정 119부터 같은 graphics queue에서 이어지는 그래프는 fence를 기다리지 않고 heap을 다시 쓴다(8절 "프레임 사이 heap 재사용"). 위 메모리 값은 고치기 전 것이다.
  - 표시 버퍼: `SwapChainDesc::bufferCount`(2–3)가 Direct의 버퍼 수다. 3이면 표시를 기다리는 그림이 있어도 그릴 버퍼가 남는다. 장치 기본은 2다(UE 5.8 D3D12의 기본은 3). 메모리를 그림 한 장만큼 더 쓰고 수직 동기화에서 입력이 한 프레임까지 늦어질 수 있어 창마다 고른다. UI 창은 `UiWindowSurfaceDesc::tripleBuffer`다.
  - 겹치는 프레임 수(개정 122): slot 수는 시작할 때 정하지만, GPU가 아직 끝내지 않은 프레임의 상한은 `RenderLane::SetFramesInFlight`로 실행 중에 바꾼다(`MinFrameSlots`부터 slot 수까지, 시작은 slot 수). 상한이 slot 수보다 작으면 `BeginFrame`은 다음 slot이 비어 있어도 상한만큼 앞선 프레임의 GPU 완료를 기다린다. slot마다 갖는 것(프레임 arena, 설정 snapshot)과 렌더러의 격리 길이는 slot 수를 따르므로, 상한을 바꿔도 자원을 다시 만들지 않는다. 호스트는 렌더러(`RendererDesc::frameSlots`)에도 상한이 아니라 slot 수를 준다. 더 작은 수를 주면 GPU가 아직 읽는 장면 행을 다시 쓴다. 3이면 CPU가 늦은 프레임에도 GPU가 일할 것이 남을 수 있지만, GPU가 병목이면 속도는 그대로이고 입력이 한 프레임까지 더 늦는다. 그래서 기본은 2다. 상한 3에서는 기록 저장소 64개로 모자랐다(1060, 라이팅 룸, 간접광 끔, 1920x1080, 130프레임에서 244번 기다림. 상한 2는 46개로 한 번도 기다리지 않음). 그래서 저장소 상한을 128로 올렸다.
  - 1060은 이미 GPU를 97–100% 써서 두 변경이 사용률을 올리는지 볼 수 없었다. 더 빠른 카드에서는 아직 재지 않았다.

### 5.4 장치 스레드 모델(GX10·GX11)

지금 `Device`와 최소 렌더러(현 Sandbox `SampleRenderer`)는 "생성한 스레드에서만 사용"이고(`Device.h:43`) D3D12·OpenGL backend 어디에도 호출 스레드 검사가 없다. 지연 셰이더 생성·병렬 기록·게임 lane handle 예약을 하려면 계약을 다음처럼 나눈다.

| 호출 종류 | 규칙 |
|---|---|
| 제출·present·fence 신호·장치 상태 변경 | 소유 스레드(렌더 lane) 전용 |
| 기록 객체 | 기록하는 스레드마다 하나. 기록 객체는 소유 스레드가 제출한다 |
| 자원·셰이더·파이프라인 생성 | backend가 `DeviceCaps`로 스레드 안전 여부를 공개한다. D3D12·Vulkan·Metal은 스레드 안전 생성(backend 내부 잠금). D3D12·D3D11·Vulkan은 드라이버가 파이프라인을 컴파일하는 동안 그 잠금을 놓는다(개정 127, PipelinePrewarm 5.1절). OpenGL ES는 context가 스레드에 묶이므로 소유 스레드에서만 만들고, 다른 스레드의 생성 요청은 lane 작업으로 넘긴다 |
| handle 예약 | 게임 lane은 장치 handle이 아니라 RenderBase의 `RenderHandle`을 예약받는다. RenderBase 표가 `RenderHandle` → 장치 handle을 잇고, 장치 내부 slot 표는 소유 스레드만 만진다 |
| 소유권 이관(GX10) | 소유 스레드가 놓고 새 스레드가 잡는다. 그 사이 소유 스레드 전용 호출은 `WrongThread`로 거부한다(Development 검사, Release에서는 검사 생략) |

렌더 lane 시작 때 장치 소유권을 lane으로 넘기고, 종료 때 되돌린다(UE도 시작·종료 때 소유권을 넘긴다, `RC/Private/RenderingThread.cpp:582, 746`, `RHI/Public/DynamicRHI.h:1497`). 장치를 렌더 lane 안에서 만드는 방식도 가능하지만 창·스왑체인 생성이 게임 lane 쪽 PlatformWindow와 엮이므로 이관 방식을 기본으로 한다.

### 5.5 시작·종료 순서

**시작:** 창·장치 생성(게임 lane) → `DeviceCaps` 조회 → 렌더 lane 시작(스레드 이름 붙임) → 장치 소유권 이관 → 스왑체인 생성(표면 작업) → 엔진 셰이더 집합 열기와 검사(9.2절) → 내장 자원 팩 생성·업로드(6.3절, fallback 셰이더 포함) → fence → `BuiltinReady` → 일반 에셋·프레임 시작.

**종료**(계획 3.2절 Shutdown 순서의 "GPU fence 완료"부터 "owner/retire/queue closure 확인"까지, CP6 hook):
1. 새 프레임 packet 차단.
2. 마지막 slot의 GPU 완료 대기.
3. 최종 GC와 `Retire` drain을 closure가 닫힐 때까지 반복한다. 최종 GC가 에셋을 파괴해 생긴 `Retire`도 이 반복에서 처리된다. 렌더 lane은 이 단계 내내 살아 있다.
4. 엔진 셰이더 집합·내장 자원 `Retire`, 파이프라인 캐시 비우기, 회수 완료 대기. `OnLaneStop`은 lane 작업 안에서 `Retire`를 게시하므로, 게임 lane은 종료 작업이 끝난 것(마커)을 먼저 기다린 뒤 `Retire` drain을 한다. 종료 작업과 함께 게시한 마커 하나로는 그 뒤에 선 `Retire`를 놓쳐 남은 handle을 `Busy`로 잘못 알린다(2026-12-22 — Strata 셀프 테스트에서 확인).
5. 스왑체인 파괴(표면 작업).
6. 렌더 lane Drain(남은 작업 0 확인).
7. 장치 소유권을 게임 lane으로 되돌림 → lane Join.
8. 장치 `WaitIdle`·소멸 → 창 파괴.

실패한 단계는 뒤 단계를 건너뛰지 않고 오류로 보고한다. 계획 3.2절은 timeout을 실패로 보며 강제 free하지 않는다.

**돌아오면 놓아도 된다(개정 121).** 종료 단계와 표지 대기의 호출자는 대기가 돌아오자마자 lane이 읽던 것을 놓는다. 대기가 상한에서 실패로 돌아오면 줄 서 있던 프레임이 해제된 메모리를 읽는다. WARP에서 한 프레임이 4분 넘게 걸린 종료가 그렇게 죽었다(`Renderer::AddMeshes`가 메시 캐시의 section 목록을 읽음). 그래서 이렇게 정한다.
- 이 대기들은 상한을 넘겨도 실패하지 않는다. 상한의 1배, 2배, 4배마다 `RenderLaneStats::hangReports`를 올리고 Error를 남기며 끝까지 기다린다. lane이 영영 돌아오지 않으면 프로세스도 끝나지 않는다. 그때는 로그와 5.7절의 멈춘 위치가 원인을 알려 준다.
- `WaitFramesIdle`이 lane 실패(장치 손실 등)를 돌려줄 때도 낸 프레임은 모두 끝나 있다. lane은 실패한 뒤에도 줄 선 작업을 차례로 끝내고 slot을 돌려준다.
- 줄 선 프레임을 버리지 않는다. 마지막 프레임의 캡처와 readback이 없어지기 때문이다.
- 상한에서 실패하는 대기는 `BeginFrame` 하나다. 실패해도 호출자가 놓는 것이 없다. 호스트는 그 실패를 보고 종료로 넘어간다.
- 소프트웨어 장치(`DeviceInfo::software`)의 상한은 30분(`SoftwareHangTimeoutMs`)이다. 120초로는 느린 프레임과 멈춘 lane을 가르지 못한다. `RenderLane::Start`가 설정값에 적용하며 0(끔)은 그대로 둔다.

### 5.6 실패 전파

렌더 lane의 장치 손실·치명 오류는 lane 상태에 기록하고, 게임 lane은 다음 slot 확보 결과(`Result`)와 완료 통지로 관찰한다. 기다리던 fence 대기는 GX7이 오류로 깨운다. 렌더 lane 스레드의 치명 오류 포착은 플랫폼 Fatal 처리(`Platform/Fatal.h`) 쪽 일이다. 장치 손실 뒤 재생성은 계획 11.2절(device epoch, 구 장치 recovery domain)을 따른다.

- **프레임을 내지 않는 호스트의 손실 확인(개정 74).** `RenderLane::IsDeviceLost()`는 어느 스레드에서나 부를 수 있다(스레드 안전). 근거는 `graphics::Device::IsLost()`의 스레드 안전 계약이다 — 모든 backend 구현이 fence timeline의 손실 표지를 잠금 아래 읽는다(`FenceTimeline::IsLost`). slot 확보를 하지 않는 호스트(시작 화면·원격 이미지 대기처럼 업로드 완료만 기다리는 경우)가 이것으로 손실을 본다.
- **프레임 없이 업로드를 이어 가는 쪽(개정 111).** 자원 작업이 쌓은 업로드는 다음 프레임이 제출한다. 프레임이 없으면(최소화한 창) 아무도 제출하지 않아 staging과 `Retire`한 자원이 돌아오지 않는다. 그래서 텍스처 스트리밍처럼 프레임과 상관없이 올리는 쪽은 `RenderLane::SubmitUploads()`를 부른다.
  - lane 작업 하나가 장치 `SubmitUploads`를 부르고, 그 제출이 끝나면 통지함으로 lane을 깨워 회수(`ReclaimCompleted`)를 하게 한다. Inline 모드에서는 다음 lane 작업이 회수한다. 통지함을 처리하는 작업은 꺼낸 묶음마다 회수한다. 앞 묶음의 회수가 도는 동안 끝난 제출은 그 회수가 보지 못했기 때문이다.
  - 쌓인 것이 없으면 회수만 한다. 제출 실패는 lane 실패로 남는다. lane이 장치 소유권을 놓은 뒤(종료 중)의 작업은 아무것도 하지 않는다. 종료의 `WaitIdle`이 모두 끝낸다.
  - 부른 쪽이 한 번에 묶는다. 전송 큐는 `Update`마다 많아야 한 번 부른다.
- **UI 렌더러의 대응(개정 74, UiCore `UiRenderer`).** `UiRenderer::IsDeviceLost()`는 렌더 lane의 위 함수를 그대로 돌려준다(lane 없는 `NullUiRenderer`는 false). `UiTextureDesc::trackInitialUpload`를 켠 Static 텍스처는 초기 픽셀 업로드의 GPU 완료를 `UiRenderer::IsInitialUploadComplete(texture)`로 물을 수 있다: handle Pending이면 false, Failed면 생성 오류, 장치 손실이면 Destroyed, Ready면 업로드를 담은 제출의 fence 완료 여부다. 추적하지 않은 텍스처를 물으면 InvalidArgument다.
- **추적 업로드 제출 묶기(개정 74, LaneUiRenderer).** 추적 텍스처를 만들 때마다 업로드를 따로 제출하지 않는다(썸네일 수백 장이면 제출 수백 번). lane 작업은 텍스처를 만들어 handle을 바로 Ready로 잇고(그리기는 곧바로 쓸 수 있다 — 업로드는 장치 계약대로 다음 제출 앞에 실행된다), 그 텍스처의 업로드 표지를 lane 쪽 대기 목록에 넣는다. 완료 지점은 묶음 제출 작업 하나가 정한다: 장치 `SubmitUploads`를 한 번 부르고(쌓인 것이 없으면 — 그사이 EndFrame 등이 이미 제출했으면 — `LastSubmittedFence`) 그 지점을 대기 목록의 모든 표지에 쓴 뒤 "제출됨"을 release로 게시한다. 게임 lane은 묶음 제출 작업을 (가) 완료를 처음 물을 때(`IsInitialUploadComplete` — 아직 제출되지 않은 추적 텍스처가 있으면 한 번만 게시)와 (나) UI 프레임 packet을 만들 때(`RecordWindows`) 게시한다. "제출됨"이 서기 전의 완료 질의는 false다. 렌더러가 사라질 때 대기 목록이 남아 있으면 묶음 제출 작업을 handle Retire보다 먼저 게시한다(lane FIFO). 대기 목록 칸을 얻지 못하면 그 텍스처만 바로 제출한다(옛 경로). 텍스처를 놓거나(`ReleaseTexture`) 렌더 타깃 크기를 바꿀 때도 handle Retire 앞에 묶음 제출을 게시한다(장치 Retire의 마지막 사용은 그때까지 제출한 fence라 제출 전 업로드는 들지 않는다 — 리뷰 반영). 자원 작업은 lane에서 프레임 기록 사이에 돌므로 `SubmitUploads`의 Busy는 계약 위반이고, 실패는 표지마다 `submitError`로 남아 완료 질의가 그 오류를 돌려준다. `Device::IsLost` 스레드 안전의 backend 근거: D3D12·D3D11·Vulkan·OpenGL ES 모두 `FenceTimeline::IsLost`(timeline 잠금 아래 표지)를 돌려준다.

### 5.7 완료 기준(RB1)

**구현(2026-11-17).** 새 모듈 `Engine/Source/Runtime/RenderBase`(의존 Graphics·Task·MetaSchema)에 `RenderLane`·`FrameTicket`·`RenderLaneProcessor`·`RenderNotices`·`RenderHandleTable`·`RenderBlob`을 두었다(전달 가능 등록은 처음 RenderBase에 두었다가 개정 66에서 `MetaSchema` `ROCKS_LANE_TRANSFERABLE`로 옮겼다). 아래 기준은 기록 backend(`RenderBase/Tests/RecordingDevice`) CPU 시험과 Sandbox self-test(D3D12·WARP·OpenGL, Thread·Inline)로 확인한다. 구현 메모:
- 작업 함수는 캡처 없는 함수 포인터만 받는다. 캡처로 게임 주소를 넘기는 길을 막기 위해서다. lane 쪽 객체는 `RenderLaneContext::Processor`로 얻는다.
- `ObjectRef`는 이동할 수 없으므로 그 필드를 가진 struct는 등록해도 C++ 타입 검사가 먼저 거부한다. Development 스키마 검사는 이동할 수 있는 `WeakObjectRef`·참조 컨테이너 필드를 거부한다(중첩 struct는 보지 않는다).
- slot의 GPU 완료 표지는 그 프레임 작업 안의 마지막 제출 fence이며 `NotifyFence`로 받는다. fence 완료는 lane inbox로 들어가 lane 작업(Inline 모드는 기다리는 게임 lane이 실행하는 lane 작업)이 장치 회수 → 통지 순서로 처리한다.
- 대기 중 펌프는 1 ms 간격(UE와 같다)이며 펌프 hook이 없으면 이벤트만 기다린다. 대기 진단 상한(120초)의 디버거 연결 감지는 아직 없다.
- **느린 프레임 진단(개정 101).** 넘긴 프레임이 GPU까지 끝나는 데 0.5초를 넘기면 Warning을 남긴다. lane을 기다린 시간, 기록한 시간, 그 뒤 GPU가 끝낼 때까지의 시간을 나누어 적는다. D3D12는 `Present`가 0.25초를 넘겨 막히면 창 크기·수직 동기화·GPU 메모리 사용량과 함께 따로 적는다(기록한 시간에 들어 있다). 처음 여덟 번은 모두 적고 그 뒤로는 60번에 한 번 적는다. 화면이 멈춘 듯한데 로그에 아무것도 없던 문제를 가르는 데 쓴다. `RenderLaneStats::slowFrames`.
- **막힌 lane의 위치(개정 102).** 느린 프레임 진단은 프레임이 끝나야 남고, 어느 호출이 막았는지는 알려 주지 않는다. 그래서 게임 lane이 렌더 lane을 `stallReportMs`(기본 2초)보다 오래 기다리면 그때 lane 스레드가 서 있는 호출 위치를 Warning으로 남긴다(`platform::CaptureThreadStack`). 한 대기 안에서는 2초, 4초, 8초처럼 두 배마다 다시 적어 같은 곳에 서 있는지 보여 준다. 모두 여덟 번까지다. 위치는 게임 lane이 아니라 잠깐 띄우는 스레드(`RenderLaneStall`)가 읽는다. lane이 드라이버 안에 서 있으면 읽는 쪽도 멈출 수 있어서다. 다음 차례까지 읽지 못했으면 읽지 못했다고 남긴다. 위치는 `모듈+오프셋`이며 Release도 심볼 파일로 함수 이름을 찾는다. 시작 작업을 기다리는 동안과 Inline 모드에서는 남기지 않는다. `RenderLaneStats::stallReports`.
- `Start`는 시작 작업 완료를 기다리지 않는다(`WaitReady`나 첫 `BeginFrame`이 기다린다). 프레임 전에 표지(`WaitMarker`)를 기다리는 호스트는 `WaitReady`를 먼저 부른다. 그래서 이관 중에 게시한 표면 작업도 lane이 소유권을 얻은 뒤 FIFO로 실행된다.
- 설정 snapshot(12절)은 `RenderLane::AttachSettings(ticket, RenderSettingsRef)`로 slot에 담고 `RenderFrameContext::Settings`로 읽는다(개정 8).

- 인라인 모드와 lane 모드에서 같은 프레임 packet 열이 같은 장치 호출 열을 낸다(기록 backend 대조). lane 작업 안의 재진입 `Post` 순서도 같다.
- slot 2개 설정에서 GPU 완료 이벤트를 gate로 막으면 게임 lane이 세 번째 slot 확보에서 대기하고, gate를 열면 진행한다. 대기 중 메시지 펌프가 도는지 계수로 확인한다.
- 등록되지 않은 값 타입을 받는 lane 작업은 컴파일 오류다. Object 참조 필드가 있는 등록 타입은 Development 검사가 거부한다.
- 종료 순서: 진행 중 packet과 최종 GC가 만든 `Retire`가 있는 상태의 종료에서 남은 작업 0, 해제 누락 0, 장치 소유권 복귀, 스왑체인이 창보다 먼저 파괴.
- 소유권 이관 중 resize 요청이 표면 작업으로 처리된다(거부 0).
- 장치 손실 주입 뒤 다음 slot 확보가 오류를 돌려주고, 기다리던 fence 대기가 깨어난다.
