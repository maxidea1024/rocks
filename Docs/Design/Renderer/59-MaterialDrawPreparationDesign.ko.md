# 렌더러(Renderer) 설계 — 59. 머티리얼 그리기 준비 줄이기(MDP1–MDP4)

[목차](README.ko.md)

## 59. 머티리얼 그리기 준비 줄이기(2027-01-02, 개정 948)

같은 프레임 안에서 되풀이하는 그리기 준비(파이프라인 찾기, 머티리얼 묶기 값 만들기, pass 파라미터 풀기)를 없앤다. UE에서는 cached mesh draw command(`FMeshDrawCommand`, `FMeshPassProcessor`)가 이 비용을 없앤다. 파이프라인 상태 번호는 UE의 `FGraphicsMinimalPipelineStateId`(`MeshPassProcessor.h:619`)에 해당한다. 구현은 아직이다.

### 59.1 문제와 잰 값

데모 능선, Development, render lane 프레임 30.9 ms(Rendering, 2027-01-02, 스택 표본 678개 × 프레임 시간).

| 함수 | 시간 | 안에서 큰 것 |
|---|---:|---|
| `PipelineCache::FindOrCreate` | 1.87 ms | `BuildPipelineKey` 1.60 ms |
| `GraphPassContext::SetParameters` | 1.91 ms | 테이블 훑기 1.50 ms(279, 286, 288줄), 자리 묶기 0.23 ms |
| `RendererGpu::BuildMaterialDraw` | 1.69 ms | 텍스처 import 찾기, arena 배열, 자리 훑기 |

부르는 쪽(`RecordPolyteBinDraw` 2.64 ms)과 겹치므로 더하지 않는다.

코드에서 본 원인:

- `BuildPipelineKey`는 셰이더가 같아도 부를 때마다 고정 기능 상태 전체와 **자리 이름 72개**(`MaxPipelineNamedSlots` 24 × 3)의 글자를 배열에 덧붙이고 그 byte를 해시한다. 상태의 가짓수는 그리기 수보다 훨씬 적다.
- `SetParameters`는 그리기마다 `ShaderResourceMap`의 테이블 전체를 훑는다. 테이블은 파라미터 구조체의 모든 자원 멤버이고, 셰이더가 쓰지 않는 것은 자리가 없어 건너뛴다. 메시 pass의 구조체는 멤버가 많아서, 시간의 대부분이 **건너뛸 항목을 확인하는 데** 든다. 선언 확인은 이미 bit 집합이라 싸다(`PassMemberSet`).
- `BuildMaterialDraw`는 머티리얼마다 텍스처 handle을 import 목록에서 처음부터 찾고(`FindOrImportTexture`), pass 선언 목록도 처음부터 찾는다(`declared`). 같은 머티리얼을 래스터, velocity, base pass, 그림자가 저마다 다시 한다.

### 59.2 원칙: 프레임을 넘겨 기억하지 않아도 되게 한다

낡은 값을 쓰면 그림이 조용히 틀린다. 그래서 **바뀔 수 있는 값은 프레임을 넘겨 기억하지 않는다**. 비싼 까닭이 "다시 계산"보다 "같은 프레임 안에서 되풀이"와 "긴 키"에 있으므로 이것으로 충분하다.

| 바뀌는 것 | 지금 반영되는 길 | 이 설계에서 |
|---|---|---|
| 머티리얼 값, 텍스처 override | `PrepareMaterial`이 `revision`으로 상수 버퍼와 `textures`를 바꿈 | 값은 프레임마다 `MaterialGpu`에서 읽는다. 기억하지 않는다 |
| 컬렉션 값 | 프레임마다 컬렉션 상수 버퍼 | 같다 |
| 텍스처 스트리밍 | `RenderHandle`의 장치 텍스처가 바뀜 | graph마다 다시 import한다. 기억하는 단위는 graph 하나다 |
| 셰이더 다시 읽기, 구조 변경 | `structureRevision`으로 `MaterialGpu`를 새로 만듦 | 자리 목록은 `MaterialPassShaders`의 일부라 함께 사라진다 |
| 구운 조명(라이트맵 atlas, volume lightmap) | bin의 `lightmapAtlas`와 프레임의 볼륨. 셰이더도 갈린다(`baked.lightmap`, `baked.volume`) | 지금처럼 그리기마다 고른다 |
| 대상 형식, view | 부르는 쪽의 `PipelineDesc` | pass가 상태를 한 번 등록하고 번호를 쓴다. 형식이 다르면 번호가 다르다 |
| 파이프라인 회수(`Clear`, `Collect`, 집합 Retire) | 캐시 항목이 사라짐 | 장치 handle을 밖에 기억하지 않는다. 늘 캐시에서 찾는다 |

### 59.3 MDP1: 파이프라인 상태를 한 번만 키로 만든다

- `PipelineCache::AddState(const graphics::PipelineDesc&) -> Result<PipelineStateId>`. 지금의 키에서 셰이더 코드를 뺀 byte를 만들고, 같은 byte면 이미 준 번호를 돌려준다. **byte를 온전히 견준다.** 해시가 같아도 내용이 다르면 번호가 다르다. byte와 해시는 잠금 밖에서 만든다.
- **상태의 수명.** 상태마다 따로 할당해 주소가 움직이지 않는다. 만든 뒤에는 바꾸지 않고 캐시가 사라질 때만 놓는다. 드라이버를 부르는 동안은 `gate_`를 놓으므로(`FindOrMake`, `CompileQueued`), 배열에 두면 다른 스레드의 등록이 배열을 키울 때 만드는 쪽이 사라진 메모리를 읽는다.
- **담는 것.** 정점 배치와 이름의 글자까지 복사한다. 키에 들지 않는 세 필드(`compile`, `vertexShader`, `pixelShader`)는 비워 담고 만들 때 채운다. `compile`은 부른 쪽의 스택을 가리킨다. `QueuedPipeline`은 번호만 들고, 상태를 베끼는 코드(`CopyNames` 등)는 없앤다.
- **번호로 찾는 길.** `FindOrCreate(const PipelineShaders& shaders, PipelineStateId state)`. 상태를 또 받으면 둘이 어긋날 수 있으므로 받지 않는다. 부르는 쪽은 `StringView` 72개가 든 `PipelineDesc`를 그리기마다 복사하지 않는다. 번호는 상태의 주소를 담는다. 주소가 움직이지 않고 내용도 바뀌지 않으므로 상태를 읽는 데 잠금이 들지 않는다.
- **키.** (정점 코드 해시, 픽셀 코드 해시, 상태)의 고정 크기이고 찾을 때 할당하지 않는다. 상태가 없으면 compute이고 셰이더 코드만으로 찾는다. 미리 준비(`Request`, `QueuedPipeline`)도 같은 키를 쓴다. 상태로 청하는 길(`GraphicsPipelineRequest`)은 상태를 등록한 뒤 같은 길로 간다. 그래서 `gate_`를 두 번 잡지만, 그리기마다 도는 길이 아니고 잠금 안의 일은 표 찾기뿐이다.
- **번호와 캐시.** 번호에 캐시의 일련번호를 함께 담는다. 다른 캐시의 번호는 가리키는 것을 읽기 전에 `InvalidArgument`로 거절한다(그 캐시가 이미 사라졌을 수 있다).
- **가짓수.** pass와 대상 형식에 메시의 정점 배치, decal의 blend와 깊이, 표본 수가 곱해진다. 놓지 않으므로 수를 `StateCount`로 읽을 수 있게 하고, 4096을 넘으면 Warning을 한 번 남긴다. 거절하지는 않는다.
- **실패.** 등록이 메모리 부족으로 실패하면 그 상태를 쓰는 그리기마다 지금의 실패 길로 간다: 머티리얼마다 한 번 알리고, `LastFailure`를 채우고, 목록 pass는 `undrawnBins`에 적는다. 다음 프레임에 다시 등록한다.
- **부르는 쪽.** 상태가 묶음마다 같은 Polyte pass(래스터, velocity, base pass, 목록 pass와 가상 그림자)가 그리기 루프 밖에서 등록한다. base pass의 상태는 셰이더가 GBuffer D와 E를 쓰는가로 갈리므로 넷을 처음 쓸 때 등록한다. 정점 배치와 blend가 그리기마다 달라지는 보통 메시와 decal은 지금처럼 상태로 청한다. 그 몫이 크면 MDP4에서 다시 정한다.
- 그대로 지키는 것: 쓰는 집합 적기(`AddUserLocked`), `Compiling`인 항목을 기다리기, 적중과 실패의 수, 오류 문구.

### 59.4 MDP2: 텍스처 import와 선언을 handle로 바로 찾는다

- import 목록(`Array<ImportedTexture>`)에 handle → 줄 번호 색인을 붙인다(`ImportedTextures` 형). 줄의 순서와 내용은 그대로다.
- `Array<GraphTexture>& declared`를 `GraphTexture`의 번호로 찾는 bit 집합으로 바꾼다. 집합은 지금의 배열처럼 접근 목록(`GraphPassAccesses`)마다 하나다. import 줄에 "마지막으로 선언한 pass"를 적는 방법은 쓰지 않는다.
  - 선언할 때는 pass 번호가 아직 없다(`AddPass`가 준다). 선언만 하고 pass를 넣지 않은 경우 다음 pass가 같은 번호를 받아 선언을 빠뜨린다. pass 둘을 번갈아 기록해도 틀린다.
  - `declared`에는 import 줄이 없는 텍스처도 든다: volume lightmap, sparse volume과 가상 텍스처의 페이지, 피드백 판.
- 쓰는 자리만 모은 목록(초안)은 두지 않는다. 셰이더가 읽지 않는 slot의 텍스처도 지금처럼 import하고 선언해야 하므로(건너뛰면 지금은 실패로 빠지는 그리기가 나타나고 형식이 맞지 않는다는 로그가 사라진다) 어차피 slot을 모두 돈다. 남는 일은 slot마다 자리 둘을 읽는 것뿐이다.

### 59.5 MDP3: 셰이더가 쓰는 파라미터만 훑는다

- `ShaderResourceMap`을 만들 때, 멤버와 자리가 모두 있는 항목의 번호를 모은 목록(`ShaderResourceMap::BoundMembers()`)을 함께 만든다. `SetParameters`는 테이블 대신 이 목록을 돈다. 순서는 테이블과 같다.
- 지도는 만든 뒤 바뀌지 않으므로 낡을 것이 없다. 묶는 값, 묶는 순서, 선언하지 않은 멤버의 오류는 지금과 같다.
- 멤버를 한 번만 풀어 두고 나눠 쓰는 API(초안의 `ResolveParameters`)는 두지 않는다. 푸는 값은 이미 싸고, 푼 값의 수명과 새 할당 실패가 늘어난다.

### 59.6 하지 않는 것

- **그리기 명령을 프레임을 넘겨 기억하기.** UE는 uniform buffer를 제자리에서 바꿔 handle을 유지하고, 바뀌면 `FScene`이 primitive의 명령을 다시 만든다. Rocks는 graph가 프레임마다 view를 새로 주므로 같은 방식이면 버리는 조건이 많아진다. MDP1–MDP3 뒤에 59.1절과 같은 방법으로 다시 재어(MDP4), 세 함수를 겹치지 않게 더한 몫이 **1.5 ms를 넘으면** 들인다. 그때는 59.2절의 줄마다 버리는 조건을 먼저 정한다.
- 앞 그리기와 같은 자리를 건너뛰는 일은 명령 계층의 몫이라 여기서 다루지 않는다.

### 59.7 시험

- MDP1: 같은 상태는 같은 번호, 한 칸만 다른 상태(형식, blend, 이름 한 자)는 다른 번호. **해시가 같고 내용이 다른 상태도 다른 번호**(상태 목록을 해시 함수를 받는 내부 형으로 두고, 시험이 늘 같은 값을 내는 함수를 준다). 부르는 쪽이 이름과 정점 배치의 메모리를 바꿔도 등록한 상태는 그대로다. 번호로 찾은 것, 상태로 찾은 것, 미리 준비한 것이 같은 항목이다. 여러 스레드가 같은 상태를 함께 등록해도 번호가 하나다. 만드는 도중에 다른 스레드가 상태를 많이 등록해도 만든 결과가 맞다. 다른 캐시의 번호를 거절한다. `Clear`와 Retire 뒤에 옛 파이프라인을 돌려주지 않는다. 할당 실패가 그 그리기만 빠뜨리고 다음 프레임에 돌아온다.
- MDP2: 같은 handle은 한 번만 import, 두 pass가 저마다 선언, **번갈아 기록하는 두 pass와 넣지 않고 버린 pass 뒤에도 선언이 빠지지 않음**, import 줄이 없는 텍스처(volume lightmap, 가상 텍스처 페이지)도 한 번만 선언(집합은 텍스처 번호만 보므로 import 줄이 없는 번호로 본다), 스트리밍으로 장치 텍스처가 바뀐 다음 graph는 새 것을 씀, 목록이 커져도 순서가 같음.
- MDP3: 쓰는 항목의 목록이 테이블을 훑은 것과 같다(모든 구조체가 같은 `Build`를 지나므로 자원 종류를 두루 가진 구조체 하나로 본다), 명령 기록이 고치기 전과 같음, 선언하지 않은 멤버는 쓰는 지도에서만 오류.
- 화면: 장면 묶음의 그림이 고치기 전과 byte로 같음(세 장치). 값은 바뀌지 않는 최적화이므로 허용 오차를 두지 않는다.
- 속도: 데모 능선에서 같은 방법으로 다시 잰다. 지금 세 함수의 합은 약 5.5 ms이고 목표는 1.5 ms 이하다. 넘으면 59.6절의 명령 기억을 들인다. 결과는 이 장에 적는다.

### 59.8 순서

| 번호 | 내용 | 고치는 모듈 |
|---|---|---|
| MDP3 | 쓰는 파라미터만 훑기(작고 얻는 것이 커서 먼저 한다) | RenderBase, RenderGraph |
| MDP1 | 파이프라인 상태 번호 | RenderBase, Renderer(부르는 곳) |
| MDP2 | import 색인, 선언 집합 | Renderer |
| MDP4 | 다시 재기, 명령을 기억할지 정하기 | — |

바탕은 파이프라인 미리 준비(PPW3b)가 든 렌더 묶음이다. 같은 파일(`PipelineCache`, `PipelineCacheKey`, `QueuedPipeline`, `RenderGraph`)을 고치기 때문이다.
