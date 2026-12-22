# Rocks Strata — 49. 고친 에셋을 화면에 다시 보이기(AP3a 상세 설계)

개정 2(2026-12-23 — AP3a2 구현 맞춤). [48장](48-AssetPreview.ko.md) 48.5절 1항의 상세 설계다. AssetManager가 새 판을 로드하는 계약은 [AssetSystem 22.9절](../AssetSystem/22-EditorPackageSource/22.9-RefreshAssets.ko.md)이다. 이 장은 렌더 캐시·장면 연결·컴포넌트가 새 판으로 옮기는 규칙과 셸이 부르는 때를 정한다. 머티리얼 교체는 [MaterialSystem 11.5절](../MaterialSystem/11-CompilePreviewReload.ko.md)의 교체 규칙(프레임 경계에서 한 묶음, 옛 것은 GPU가 끝난 뒤 회수)을 따른다.

## 49. 고친 에셋을 화면에 다시 보이기

### 49.1 확인한 사실

| 사실 | 근거 |
|---|---|
| UE는 메시를 고치면 그 메시를 쓰는 컴포넌트의 렌더 상태를 부수고 다시 만든다 | `Runtime/Engine/Private/StaticMesh.cpp` `FStaticMeshComponentRecreateRenderStateContext` |
| UE는 머티리얼을 고치면 그 머티리얼과 instance의 자원을 바꾸고 쓰는 컴포넌트를 다시 등록한다 | `Runtime/Engine/Private/Materials/MaterialShared.cpp` `FMaterialUpdateContext` |
| UE 텍스처는 참조가 가리키는 RHI 텍스처를 바꾼다. 머티리얼을 다시 만들지 않는다 | `Runtime/Engine/Private/Texture.cpp` `SetTextureReference`를 부르는 렌더 명령 |
| Rocks 렌더 캐시 넷(텍스처·머티리얼·메시·SVT)은 에셋 id마다 항목 하나이고 lease를 쥔다 | `WorldIntegration` `*RenderCache.h` |
| 장면 연결은 준비된 desc를 렌더러에 한 번 추가하고 값 교체 길이 없다 | `RenderSceneConnection::BuildFrame` |
| 렌더러는 머티리얼 파라미터·텍스처 교체(`materialUpdates`)를 받지만 보내는 쪽이 없다. artifact가 바뀌면 제거 + 추가다. 메시 교체는 없다 | `SceneChangeList.h`, `RenderMaterialTable::Update` |
| 렌더 머티리얼 id를 쥔 곳은 인스턴스 section, 광원 함수, 구름, 이종 볼륨, 지형이다. 메시 id를 쥔 곳은 프리미티브뿐이다 | `RenderSceneSubsystem.h` |
| 컴포넌트는 `ComponentAssetLoader`로 받은 사본(경계·충돌·물리 재질)을 갖는다 | EngineRuntime 33장 |

### 49.2 결정

- **STD310 바꾸는 자리는 하나다.** 모든 판 바꾸기는 `RenderSceneConnection::BuildFrame` 시작에서 한다. 한 packet 안에서 옛 판과 새 판이 섞이지 않는다.
- **STD311 옛 판은 새 판이 준비될 때까지 그린다.** 캐시 항목은 `다음 판`을 옆에 준비한다. 다음 판이 Ready가 되기 전까지 `Find`는 옛 판을 준다. 물체가 사라지거나 기본 머티리얼로 보이는 프레임이 없다.
- **STD312 다음 판이 실패하면 옛 판을 그대로 둔다.** Error 한 줄을 남긴다. 그 에셋이나 다른 에셋을 다시 저장하면 다시 시도한다(49.3절 1항).
- **STD313 머티리얼은 id를 지키고 내용을 바꾼다.** 렌더러에 `materialReplaces`를 더한다. id를 쥔 다섯 곳을 고치지 않아도 된다. 추가와 같은 검증을 하고, 사용자 수와 id는 그대로 두며 revision을 올린다. GPU 자원은 이미 revision으로 다시 만들어진다.
- **STD314 메시는 새 id로 바꾼다.** section 수와 경계가 달라질 수 있어 인스턴스를 다시 만들어야 한다(UE와 같다). 같은 packet에 옛 인스턴스 제거와 새 인스턴스 추가를 싣는다.
- **STD315 텍스처는 새 handle로 바꾼다.** 텍스처를 쥔 머티리얼은 표를 다시 만들어 STD313으로 바꾼다. 광원은 값을 다시 보내고, 시각화 sprite는 프레임마다 찾으므로 저절로 바뀐다. UE처럼 handle 안의 텍스처를 바꾸지 않는 까닭은 lane이 handle과 GPU 자원을 일대일로 다루고, bindless 색인·대기 상태가 handle에 묶여 있어서다.
- **STD316 셰이더를 기다린다.** 머티리얼의 다음 판은 텍스처뿐 아니라 셰이더 묶음 게시까지 기다린다. 원천 실행에서 셰이더 컴파일이 몇 초 걸려도 그동안 옛 모습이다. UE는 이때 기본 머티리얼을 보인다.

### 49.3 캐시

텍스처·SVT·머티리얼 캐시가 같은 규칙이다(메시는 49.5절). 한 판의 자원(티켓·lease·표시 값·사본)을 `Version`으로 묶고, 항목은 `current`와 `UniquePtr<Version> next`, 마지막으로 요청한 판 `AssetVersionWatch`를 갖는다. 아래의 `Next`는 이 `next`다.

1. **알아채기.** `Update()`가 항목마다 `AssetVersionWatch::NeedsRequest`를 본다. 판 번호(`AssetManager::AssetRevision`)가 요청 때와 다르면 `Next`를 만들고 새 티켓을 요청한다. 이미 `Next`가 있고 판 번호가 또 올랐으면 그 `Next`를 버리고 다시 만든다.
   - `Loading` 항목(아직 첫 판이 없음)도 같은 길이다. 첫 판과 `Next`가 함께 준비되고, 먼저 준비된 첫 판을 보인다.
   - `Failed` 항목도 같은 길로 살아난다. 첫 판이 실패했어도 `Next`가 준비되면 그것이 된다.
   - **실패한 뒤에는 판 번호만으로 다시 시도할 때를 알 수 없다.** 로드에 실패한 에셋은 상주하지 않아 다시 저장해도 `AssetRevision`이 오르지 않는다. 까닭이 의존 에셋일 수도 있다(텍스처가 깨지면 그것을 쓰는 머티리얼의 새 판도 로드하지 못하고, 고치는 저장은 텍스처만 가리킨다). 그래서 마지막 요청이 실패로 끝난 항목은 `AssetManager::CompletedRefreshes()`가 요청 때와 다르면 다시 요청한다. 셰이더 판정이 버린 `Next`는 그 머티리얼이 상주하므로 판 번호로 다시 시도한다.
2. **준비.** `Next`는 지금 항목과 같은 단계(로드 → 올리기 → Ready)를 자기 자원으로 밟는다. 텍스처는 `Uploading`이 아니라 lane의 `ResourceReady` 통지까지 기다린다. 첫 로드와 달리 이미 보이는 것이 있어서다.
3. **바꾸기.** `PublishNext()`: Ready인 `Next`를 항목으로 옮기고 옛 자원을 `retired` 줄에 넣은 뒤, 바뀐 id를 돌려준다. 실패한 `Next`는 티켓 callback 안에서 지우지 않고 다음 `Update()`가 지운다. 장면 연결만 부른다.
4. **놓기.** `ReleaseRetired(count)`: 연결이 packet 수락 뒤 lane 마커가 도달했을 때 부른다. handle을 Retire하고 lease를 놓는다. 머티리얼은 텍스처 사용자도 놓는다.

머티리얼 캐시의 추가 규칙:

- 텍스처 표가 가리키는 텍스처가 `PublishNext`로 바뀌면, 머티리얼은 새로 로드하지 않고 desc의 텍스처 칸만 새 handle로 다시 채운다. 바뀐 머티리얼로 알린다.
- 바뀐 텍스처의 차원이 다르면(2D → 배열) 그 칸을 비우고 Warning을 남긴다. 옛 셰이더는 옛 차원으로 읽는다. 머티리얼의 새 판이 오면 새 handle로 그린다.
- 텍스처를 저장하면 AssetManager가 그 텍스처를 가리키는 머티리얼도 지난 판으로 만든다(22.9절 EPS13). 텍스처가 먼저 바뀌어 위 규칙으로 보이고, 머티리얼은 그다음에 바뀐다.
- `Next` 머티리얼은 쓰는 텍스처가 새 판을 준비하는 동안(`TextureRenderInfo::refreshing`) Ready가 되지 않는다. 새 셰이더가 옛 차원의 텍스처를 읽는 프레임이 없다. 처음 보이는 머티리얼은 기다리지 않고 그 칸을 비워 두었다가 텍스처가 바뀔 때 채운다. 연결이 첫 머티리얼을 기다리므로 여기서 막으면 화면 전체가 멈춘다.

### 49.4 장면 연결과 렌더러

`BuildFrame` 시작에서, 월드 `Prepare`보다 먼저 한다.

1. 텍스처 → SVT → 머티리얼 → 메시 순으로 `PublishNext()`를 부른다.
2. 머티리얼은 셰이더 묶음 판정(`JudgeRenderSceneShaderReadiness`와 같은 규칙, 대상만 그 desc)이 `Ready`나 `NotSource`일 때만 바꾼다. 실패 갈래면 그 `Next`를 버리고 STD312를 따른다. 판정 함수는 이름을 `JudgeMaterialShaderReadiness`로 바꿔 함께 쓴다.
3. 바뀐 머티리얼이 렌더러에 있으면(`added`) `replaceNeeded`를 세운다. 없으면 보통 추가가 새 desc를 싣는다.
   - profile·SVT 사용자는 새 desc로 새로 잡고, 옛 것은 새 것을 잡은 다음 놓는다. 같은 profile이 0이 되는 순간이 없다. 이미 있는 profile은 새 값을 `subsurfaceProfileUpdates`로 보낸다.
   - SVT의 새 판은 렌더러 id도 새로 받는다. 옛 id의 제거를 놓기 줄에 넣고, 쓰는 머티리얼을 다시 싣는다. 아직 추가하지 않은 SVT면 id를 그대로 쓴다.
   - `replaceNeeded`인 머티리얼은 packet의 `materialReplaces`에 싣는다. 수락되면 지우고, 거부되면 다음 packet에 다시 싣는다.
4. 바뀐 메시의 프리미티브는 월드가 다시 시작한다(49.5절).
5. 바뀐 텍스처를 쓰는 광원에 `valuesDirty`를 세운다. sky는 장면 sky도 다시 보낸다.
6. 이번에 나온 옛 자원은 `Retiring` 항목 하나(`Superseded`)로 묶어, 마커가 도달하면 `ReleaseRetired`를 부른다. 마커는 옛 자원을 가리키는 것이 남지 않은 다음에 단다: 싣지 못한 머티리얼 replace가 없고, 값을 다시 보내야 하는 광원이 남은 월드가 없을 때다. profile·SVT 제거도 replace가 남아 있으면 미룬다(렌더러가 `Busy`로 거부한다). 옛 메시 id의 제거는 기존 `Unuse` 길이 싣는다.
7. 월드가 하나도 없어도(텍스처 편집기 창만 떠 있을 때) `HasReadyRefresh()`가 참이면 셸이 연결의 프레임을 만든다. replace가 있으면 살림 packet에 싣고, 텍스처만 바뀌었으면 packet 없이 다음 마커에서 놓는다.

렌더러:

- `SceneChangeList::materialReplaces`(`RenderMaterialAdd`와 같은 꼴)는 `materialAdds` 다음, `materialUpdates` 앞에 적용한다.
- `RenderMaterialTable::Replace(id, desc)`: 없는 id `StaleHandle`, 나머지 검증은 `Add`와 같다. 실패하면 행이 그대로다. 성공하면 revision을 1 올리고 바뀐 목록에 넣어, 장면·지형이 section 판정을 다시 한다.
- 머티리얼 revision을 기억하는 자리는 둘이고 모두 새 판을 본다. GPU 자원(`RendererGpu::PrepareMaterial`)은 쓸 때마다 행의 revision과 비교하므로 decal·광원 함수·구름·이종 볼륨·안개 voxel화도 다시 만든다. 그림자 캐시는 렌더러 전체의 `MaterialRevision()`으로 버린다. 지형은 머티리얼을 프레임마다 고르고 기억한 값은 로그에만 쓴다.

### 49.5 메시와 컴포넌트

- `RenderMeshKey`에 판 번호를 더한다. 메시 캐시는 판마다 항목이 따로라 `Next`를 쓰지 않는다. 옛 판 항목과 새 판 항목이 사용자 수로 산다.
- `ComponentAssetLoader`는 World 프레임마다 Held 항목의 판 번호를 비교한다. 다르면 새 티켓을 걸고 옛 lease를 쥔 채 기다린다. 새 판이 오면 lease를 바꾸고 같은 통지 함수를 다시 부른다. 실패하면 옛 lease를 두고 통지하지 않는다.
  - 통지 함수는 "준비되면 정확히 한 번"에서 "판마다 한 번"으로 바뀐다. 지금 등록된 통지 함수 여덟을 모두 읽어 두 번째 호출에서 옳은지 확인한다: 정적 메시, skinned 메시, 물리 에셋, 단일 클립, body override, 머티리얼 물리 재질, 행동 트리, 블랙보드.
  - 게임·Tryout World의 AssetManager는 `RefreshAssets`를 부르지 않으므로 판 번호가 늘 0이다.
- 프리미티브는 컴포넌트가 새 사본을 받은 뒤 새 판 메시를 `다음`으로 잡는다. 메시와 그 section 머티리얼이 모두 보낼 수 있게 되면 옛 인스턴스를 제거하고 새 인스턴스를 추가한다. 그 전까지 옛 인스턴스를 그린다. 선택 표시는 컴포넌트 표에서 오므로 이어진다.
- 에디터 프레임에서 컴포넌트 사본(경계)이 먼저 바뀌고 그림이 몇 프레임 뒤에 바뀔 수 있다. 고르기는 GPU 그림 기준이라 어긋나지 않는다.

### 49.6 셸이 부르는 때

`ShellAssetRefresh`(EditorFramework 비공개)가 맡는다.

| 때 | 대상 |
|---|---|
| 에셋 문서 저장 성공 | 그 에셋 |
| 재임포트 성공 | 다시 쓴 에셋 전부 |
| 색인이 바깥 변경을 봄(파일 시스템 갱신) | 내용 해시가 바뀐 에셋. 새로 생긴 id와 지운 id는 제외 |
| 편집본이 바뀜(AP3b) | 그 에셋 |

- 저장은 색인 갱신이 끝난 다음 부른다. 먼저 부르면 원천이 옛 파일 지문으로 다시 쿠킹한다.
- 레벨 저장은 부르지 않는다. 편집 레벨은 쿠킹 패키지가 아니다.
- 에셋 삭제·이름 바꾸기는 지금 규칙 그대로다.

### 49.7 시험

- **캐시**(WorldIntegration): 네 캐시마다 새 판 준비 중 옛 판 유지, 바꾼 뒤 새 desc·handle, 옛 자원은 마커 전 유지·뒤 놓임, 새 판 실패, 준비 중 또 바뀜, 준비 중 `Release`·`Shutdown`, 첫 로드 중 바뀜, Failed에서 살아남.
- **연결**: 텍스처만 바뀜 → 머티리얼 replace 하나, 머티리얼 replace의 profile·SVT 사용자 수, packet 거부 뒤 다시 싣기, 셰이더 대기·실패, 아직 추가되지 않은 머티리얼, 기본 머티리얼, 월드 둘이 같은 자원을 쓸 때 replace 하나.
- **장면**: 메시 바뀜이 같은 packet의 제거 + 추가인지, section 수가 늘고 줄 때, 대기 중인 프리미티브, 선택 표시 유지, 광원·지형이 새 판을 받는지.
- **렌더러**: `Replace` 검증 오류마다 행 그대로, 사용자 수·id 유지, revision 증가, GPU 자원 다시 만들기, section 판정 변화(불투명 → 반투명).
- **컴포넌트**: 통지 함수 여덟의 두 번째 호출, 충돌 사본과 body가 새 값.
- **셸 self-test**: 레벨에 놓인 큐브와 메시 편집기 창을 띄우고 머티리얼 색을 바꿔 저장한다. 두 화면이 새 색이고, 그 사이 모든 프레임에서 물체 픽셀이 옛 색이나 새 색인지 본다. 텍스처와 메시도 같은 방법으로 본다.

### 49.8 단계

| 단계 | 내용 |
|---|---|
| AP3a1 | AssetSystem AS5g — `RefreshAssets`·판 번호와 시험 |
| AP3a2 | 렌더러 `materialReplaces`, 텍스처·SVT·머티리얼 캐시의 다음 판, 연결의 바꾸기 |
| AP3a3 | 메시 판 키, 프리미티브 바꾸기, `ComponentAssetLoader` 다시 통지 |
| AP3a4 | 셸이 부르는 때, self-test |

AP3a2는 렌더러 파일을 고치므로 push 뒤 렌더 세션에 알린다.

### 49.9 UE와 다른 점

- UE는 저장과 무관하게 메모리 객체를 고쳐 바로 보인다. Rocks는 파일에서 다시 쿠킹하므로 저장(AP3a)이나 편집본 쓰기(AP3b) 뒤에 보인다. 쿠킹 시간만큼 늦다.
- UE는 셰이더를 컴파일하는 동안 기본 머티리얼을 보인다. Rocks는 옛 모습을 보인다. 컴파일 중이라는 표시는 상태바의 셰이더 수가 한다.

### 49.10 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 2 | 2026-12-23 | AP3a2 구현 맞춤: 실패 뒤 다시 시도(`AssetVersionWatch`·`CompletedRefreshes`), 텍스처 차원 변경과 새 판의 텍스처 대기, SVT 새 id, profile 값 갱신, 마커를 다는 조건, 월드 없는 프레임, revision을 기억하는 자리 확인 |
| 1 | 2026-12-23 | 설계: 사실, STD310–STD316, 캐시·연결·메시·셸 규칙, 시험, AP3a1–AP3a4 |
