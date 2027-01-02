# 렌더러(Renderer) 설계 — 59. 머티리얼 그리기 준비 줄이기(MDP1–MDP4)

[목차](README.ko.md)

## 59. 머티리얼 그리기 준비 줄이기(2027-01-02, 개정 948)

같은 프레임 안에서 되풀이하는 그리기 준비(파이프라인 찾기, 머티리얼 묶기 값 만들기, pass 파라미터 풀기)를 없앤다. UE에서는 cached mesh draw command(`FMeshDrawCommand`, `FMeshPassProcessor`)가 이 비용을 없앤다. 구현은 아직이다.

### 59.1 문제와 잰 값

데모 능선, Development, render lane 프레임 30.9 ms(Rendering, 2027-01-02, 스택 표본 678개 × 프레임 시간).

| 함수 | 시간 | 안에서 큰 것 |
|---|---:|---|
| `PipelineCache::FindOrCreate` | 1.87 ms | `BuildPipelineKey` 1.60 ms |
| `GraphPassContext::SetParameters` | 1.91 ms | view 조회와 선언 확인, 자리 묶기 |
| `RendererGpu::BuildMaterialDraw` | 1.69 ms | 텍스처 import 찾기, arena 배열, 자리 훑기 |

부르는 쪽(`RecordPolyteBinDraw` 2.64 ms)과 겹치므로 더하지 않는다.

코드에서 본 원인:

- `BuildPipelineKey`는 셰이더가 같아도 부를 때마다 고정 기능 상태 전체와 **자리 이름 72개**(`MaxPipelineNamedSlots` 24 × 3)의 글자를 배열에 덧붙이고 그 byte를 해시한다. 상태는 pass마다 한 가지뿐이다.
- `SetParameters`는 한 pass의 모든 그리기에 같은 `parameters`를 받으면서, 그리기마다 멤버를 graph view로 풀고 pass가 선언했는지 다시 묻는다.
- `BuildMaterialDraw`는 머티리얼마다 텍스처 handle을 import 목록에서 처음부터 찾고(`FindOrImportTexture`), pass 선언 목록도 처음부터 찾는다(`declared`). 같은 머티리얼을 래스터, velocity, base pass, 그림자가 저마다 다시 한다.

### 59.2 원칙: 프레임을 넘겨 기억하지 않아도 되게 한다

낡은 값을 쓰면 그림이 조용히 틀린다. 그래서 **바뀔 수 있는 값은 프레임을 넘겨 기억하지 않는다**. 비싼 까닭이 "다시 계산"보다 "같은 프레임 안에서 되풀이"와 "긴 키"에 있으므로 이것으로 충분하다.

| 바뀌는 것 | 지금 반영되는 길 | 이 설계에서 |
|---|---|---|
| 머티리얼 값, 텍스처 override | `PrepareMaterial`이 `revision`으로 상수 버퍼와 `textures`를 바꿈 | 값은 프레임마다 `MaterialGpu`에서 읽는다. 기억하지 않는다 |
| 컬렉션 값 | 프레임마다 컬렉션 상수 버퍼 | 같다 |
| 텍스처 스트리밍 | `RenderHandle`의 장치 텍스처가 바뀜 | graph마다 다시 import한다. 기억하는 단위는 graph 하나다 |
| 셰이더 다시 읽기, 구조 변경 | `structureRevision`으로 `MaterialGpu`를 새로 만듦 | 자리 목록은 `MaterialPassShaders`의 일부라 함께 사라진다 |
| 대상 형식, view | 부르는 쪽의 `PipelineDesc` | pass가 상태를 한 번 등록하고 번호를 쓴다. 형식이 다르면 번호가 다르다 |
| 파이프라인 회수(`Clear`, `Collect`, 집합 Retire) | 캐시 항목이 사라짐 | 장치 handle을 밖에 기억하지 않는다. 늘 캐시에서 찾는다 |

### 59.3 MDP1: 파이프라인 상태를 한 번만 키로 만든다

- `PipelineCache::AddState(const graphics::PipelineDesc&) -> Result<PipelineStateId>`. 지금의 키에서 셰이더 코드를 뺀 byte를 만들고, 같은 byte면 이미 준 번호를 돌려준다. **byte를 온전히 견준다.** 해시가 같아도 내용이 다르면 번호가 다르다.
- 캐시가 상태를 복사해 가진다(정점 배치와 이름의 글자도). 번호와 함께 상태를 또 받으면 둘이 어긋날 수 있으므로, 번호로 찾는 길은 상태를 받지 않는다: `FindOrCreate(const PipelineShaders& shaders, PipelineStateId state)`. 만들어야 하면 캐시가 가진 상태를 쓴다. 부르는 쪽은 `StringView` 72개가 든 `PipelineDesc`를 그리기마다 복사하지 않는다.
- 이 길의 키는 (종류, 정점 코드 해시, 픽셀 코드 해시, 상태 번호)의 고정 크기다. 지금의 `GraphicsPipelineRequest`는 안에서 `AddState`를 부른 뒤 같은 키를 쓴다. 그래서 두 길과 미리 준비(`Request`, 기다리는 `QueuedPipeline`)가 모두 같은 항목을 찾는다. compute의 키는 셰이더 코드 하나이고 바꾸지 않는다.
- 번호는 캐시가 사는 동안 그대로이고 다시 쓰지 않는다. `Clear`와 `Collect`는 파이프라인을 버려도 상태 목록은 버리지 않는다. 가짓수는 pass와 대상 형식의 수라 작다. 진단에 수를 낸다.
- 부르는 쪽: Polyte의 래스터, velocity, base pass, 그림자와 decal이 그리기 루프 밖에서 등록한다. 그리기마다 상태가 갈리는 base pass는 갈래마다 한 번 등록한다.
- 그대로 지키는 것: 쓰는 집합 적기(`AddUserLocked`), `Compiling`인 항목을 기다리기, 적중과 실패의 수, 오류 문구. 번호 목록은 `gate_`가 지킨다.

### 59.4 MDP2: 텍스처 import와 선언을 handle로 바로 찾는다

- import 목록(`Array<ImportedTexture>`)에 handle → 줄 번호 색인을 붙인다(`ImportedTextures` 형). 줄의 순서와 내용은 그대로다.
- 줄에 "마지막으로 선언한 pass" 표시를 둬 `declared` 찾기를 없앤다. 표시는 graph 안에서만 뜻이 있고, 목록과 함께 사라진다.
- `MaterialPassShaders`에 쓰는 자리만 모은 목록(텍스처 slot, 단계, 묶기 자리)을 만든다. 셰이더를 열 때 한 번이고, 셰이더가 바뀌면 객체째 새로 만든다. 지금은 없는 자리까지 그리기마다 훑는다.

### 59.5 MDP3: pass의 파라미터를 한 번만 푼다

- `GraphPassContext::ResolveParameters(layout, parameters) -> ResolvedParameters`: 멤버마다 장치 handle과 선언 여부를 pass 안에서 한 번 푼다(그래프 arena).
- `SetParameters(map, resolved)`는 지도의 자리에 푼 값을 묶기만 한다. 선언하지 않은 멤버의 오류는 **그 지도가 그 멤버를 쓸 때만** 낸다. 지금과 같다.
- 푼 값은 그 pass의 실행 안에서만 산다. 다른 pass에 넘기면 오류다(pass 번호와 graph 번호를 함께 적는다).
- 쓰는 곳: `polyte_bins::ExecuteKind`, 메시 pass.

### 59.6 하지 않는 것

- **그리기 명령을 프레임을 넘겨 기억하기.** UE는 uniform buffer를 제자리에서 바꿔 handle을 유지하고, 바뀌면 `FScene`이 primitive의 명령을 다시 만든다. Rocks는 graph가 프레임마다 view를 새로 주므로 같은 방식이면 버리는 조건이 많아진다. MDP1–MDP3 뒤에 59.1절과 같은 방법으로 다시 재어(MDP4), 세 함수를 겹치지 않게 더한 몫이 **1.5 ms를 넘으면** 들인다. 그때는 59.2절의 줄마다 버리는 조건을 먼저 정한다.
- 앞 그리기와 같은 자리를 건너뛰는 일은 명령 계층의 몫이라 여기서 다루지 않는다.

### 59.7 시험

- MDP1: 같은 상태는 같은 번호, 한 칸만 다른 상태(형식, blend, 이름 한 자)는 다른 번호. **해시가 같고 내용이 다른 상태도 다른 번호**(시험이 해시 함수를 고정값으로 바꾼다). 부르는 쪽이 이름과 정점 배치의 메모리를 바꿔도 등록한 상태는 그대로다. 번호로 찾은 것, 상태로 찾은 것, 미리 준비한 것이 같은 항목이다. 여러 스레드가 같은 상태를 함께 등록해도 번호가 하나다. `Clear`와 Retire 뒤에 옛 파이프라인을 돌려주지 않음. 할당 실패.
- MDP2: 같은 handle은 한 번만 import, 두 pass가 저마다 선언, 스트리밍으로 장치 텍스처가 바뀐 다음 graph는 새 것을 씀, 목록이 커져도 순서가 같음.
- MDP3: 푼 것과 풀지 않은 것의 명령 기록이 같음, 선언하지 않은 멤버는 쓰는 지도에서만 오류, 다른 pass의 것은 거절.
- 화면: 장면 묶음의 그림이 고치기 전과 byte로 같음(세 장치). 값은 바뀌지 않는 최적화이므로 허용 오차를 두지 않는다.
- 속도: 데모 능선에서 같은 방법으로 다시 잰다. 목표는 세 함수의 합을 절반 아래로 줄이는 것이고, 결과는 이 장에 적는다.

### 59.8 순서

| 번호 | 내용 | 고치는 모듈 |
|---|---|---|
| MDP1 | 파이프라인 상태 번호 | RenderBase, Renderer(부르는 곳) |
| MDP2 | import와 선언의 색인, 쓰는 자리 목록 | Renderer |
| MDP3 | 한 번만 푸는 pass 파라미터 | RenderGraph, Renderer |
| MDP4 | 다시 재기, 명령을 기억할지 정하기 | — |

바탕은 파이프라인 미리 준비(PPW3b)가 든 렌더 묶음이다. 같은 파일(`PipelineCache`, `PipelineCacheKey`, `QueuedPipeline`, `RenderGraph`)을 고치기 때문이다.
