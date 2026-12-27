# Rocks Strata — 49. 고친 에셋을 화면에 다시 보이기(AP3a 상세 설계)

개정 10(2026-12-27 — 빈 메시와 섹션 상태를 합침). 개정 9(2026-12-26 — 런타임 머티리얼과 실행 중 메시). 개정 8(2026-12-26 — 다른 머티리얼로 바뀐 메시도 셰이더를 기다림, 49.5절 3항). 개정 7(2026-12-24 — LOD가 바뀔 때의 규칙). 개정 6(2026-12-24 — self-test의 멎음 판정). [48장](48-AssetPreview.ko.md) 48.5절 1항의 상세 설계다. AssetManager가 새 판을 로드하는 계약은 [AssetSystem 22.9절](../AssetSystem/22-EditorPackageSource/22.9-RefreshAssets.ko.md)이다. 이 장은 렌더 캐시·장면 연결·컴포넌트가 새 판으로 옮기는 규칙과 셸이 부르는 때를 정한다. 머티리얼 교체는 [MaterialSystem 11.5절](../MaterialSystem/11-CompilePreviewReload.ko.md)의 교체 규칙(프레임 경계에서 한 묶음, 옛 것은 GPU가 끝난 뒤 회수)을 따른다.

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
   - **실패한 뒤에는 판 번호만으로 다시 시도할 때를 알 수 없다.** 로드에 실패한 에셋은 상주하지 않아 다시 저장해도 `AssetRevision`이 오르지 않는다. 까닭이 의존 에셋일 수도 있다(텍스처가 깨지면 그것을 쓰는 머티리얼의 새 판도 로드하지 못하고, 고치는 저장은 텍스처만 가리킨다). 그래서 마지막 요청이 실패로 끝난 항목은 `AssetManager::CompletedRefreshes()`가 요청 때와 다르면 다시 요청한다. 셰이더 판정이 버린 `Next`도 같다(셰이더를 고치는 저장은 머티리얼 판 번호를 올리지 않는다).
2. **준비.** `Next`는 지금 항목과 같은 단계(로드 → 올리기 → Ready)를 자기 자원으로 밟는다. 텍스처는 `Uploading`이 아니라 lane의 `ResourceReady` 통지까지 기다린다. 첫 로드와 달리 이미 보이는 것이 있어서다.
3. **바꾸기.** `PublishNext()`: Ready인 `Next`를 항목으로 옮기고 옛 자원을 `retired` 줄에 넣은 뒤, 바뀐 id를 돌려준다. 머티리얼은 새 판(`materials`)과 텍스처 칸만 다시 채운 것(`refilledMaterials`)을 나누어 알린다. profile 값을 다시 읽거나 실패한 section을 되살리는 일은 새 판에만 한다. 실패한 `Next`는 티켓 callback 안에서 지우지 않고 다음 `Update()`가 지운다. 장면 연결만 부른다.
4. **놓기.** `ReleaseRetired(count)`: 연결이 packet 수락 뒤 lane 마커가 도달했을 때 부른다. handle을 Retire하고 lease를 놓는다. 머티리얼은 텍스처 사용자도 놓는다.

머티리얼 캐시의 추가 규칙:

- 텍스처 표가 가리키는 텍스처가 `PublishNext`로 바뀌면, 머티리얼은 새로 로드하지 않고 desc의 텍스처 칸만 새 handle로 다시 채운다. `refilledMaterials`로 알린다.
- 편집기가 아직 적용하지 않은 수 기본값(`SetDraftDefaults`)도 새 판 없이 desc의 값만 바꾸고 `refilledMaterials`로 알린다([MaterialEditor 15.9절](../MaterialEditor/15-InstancesAndFunctions.ko.md) MED116).
- 바뀐 텍스처의 차원이 다르면(2D → 배열) 그 칸을 비우고 Warning을 남긴다. 옛 셰이더는 옛 차원으로 읽는다. 머티리얼의 새 판이 오면 새 handle로 그린다.
- 텍스처를 저장하면 AssetManager가 그 텍스처를 가리키는 머티리얼도 지난 판으로 만든다(22.9절 EPS13). 텍스처가 먼저 바뀌어 위 규칙으로 보이고, 머티리얼은 그다음에 바뀐다.
- `Next` 머티리얼은 쓰는 텍스처가 새 판을 준비하는 동안(`TextureRenderInfo::refreshing`) Ready가 되지 않는다. 새 셰이더가 옛 차원의 텍스처를 읽는 프레임이 없다. 처음 보이는 머티리얼은 기다리지 않고 그 칸을 비워 두었다가 텍스처가 바뀔 때 채운다. 연결이 첫 머티리얼을 기다리므로 여기서 막으면 화면 전체가 멈춘다. 비워 둔 칸은 그 텍스처의 새 판이 실패해도 채운다(옛 텍스처를 쓴다).
- 알려진 틈: 텍스처의 새 판이 로드는 되고 올리기에서만 실패하면, 다른 차원을 기대하는 새 머티리얼에 옛 텍스처가 묶일 수 있다. 장치 메모리가 모자랄 때만 생기고 lane이 이미 Error를 남긴다.

### 49.4 장면 연결과 렌더러

`BuildFrame` 시작에서, 월드 `Prepare`보다 먼저 한다.

1. 월드마다 `ComponentAssetLoader::RequestChangedAssets()`를 부른 다음, 텍스처 → SVT → 머티리얼 순으로 `PublishNext()`를 부른다.
2. 머티리얼은 셰이더 묶음 판정(`JudgeMaterialShaderReadiness` — 첫 판과 같은 규칙, 대상만 그 desc)이 `Ready`나 `NotSource`일 때만 바꾼다. 실패 갈래면 그 `Next`를 버리고 STD312를 따른다.
3. 바뀐 머티리얼이 렌더러에 있으면(`added`) `replaceNeeded`를 세운다. 없으면 보통 추가가 새 desc를 싣는다.
   - profile·SVT 사용자는 새 desc로 새로 잡고, 옛 것은 새 것을 잡은 다음 놓는다. 같은 profile이 0이 되는 순간이 없다. 이미 있는 profile은 새 값을 `subsurfaceProfileUpdates`·`toonProfileUpdates`·`specularProfileUpdates`로 보낸다.
   - SVT의 새 판은 렌더러 id도 새로 받는다. 옛 id의 제거를 놓기 줄에 넣고, 쓰는 머티리얼을 다시 싣는다. 아직 추가하지 않은 SVT면 id를 그대로 쓴다.
   - `replaceNeeded`인 머티리얼은 packet의 `materialReplaces`에 싣는다. 수락되면 지우고, 거부되면 다음 packet에 다시 싣는다. desc의 텍스처 표는 packet arena에 복사한다. 캐시가 다음 프레임에 그 표를 제자리에서 고친다.
   - 텍스처 칸만 다시 채운 머티리얼은 profile 목록을 새로 잡지 않는다. 그 머티리얼이 쥔 옛 profile 값이 다른 머티리얼의 새 값을 덮지 않게 하기 위해서다. toon profile의 패턴 텍스처와 specular profile의 텍스처만 새 handle로 옮겨 각 갱신 목록으로 보낸다.
4. 준비에 실패해 기본 머티리얼로 그리던 section·지형의 머티리얼이 새 판을 얻으면 다시 그린다(49.5절).
5. 바뀐 텍스처를 쓰는 광원에 `valuesDirty`를 세운다. sky는 장면 sky도 다시 보낸다. 바뀐 텍스처를 쓰는 라이트맵 atlas는 `lightmapAtlasReplaces`로 바꾼다(Renderer 30.6.11절).
6. 이번에 나온 옛 자원은 `Retiring` 항목 하나(`Superseded`)로 묶어, 마커가 도달하면 `ReleaseRetired`를 부른다. 마커는 옛 자원을 가리키는 것이 남지 않은 다음에 단다: 싣지 못한 머티리얼 replace·라이트맵 atlas replace와 toon profile 갱신이 없고, 값을 다시 보내야 하는 광원이 남은 월드가 없을 때다. profile·SVT 제거도 replace가 남아 있으면 미룬다(렌더러가 `Busy`로 거부한다). 옛 메시 id의 제거는 기존 `Unuse` 길이 싣는다.
7. 월드가 하나도 없어도(텍스처 편집기 창만 떠 있을 때) `HasReadyRefresh()`가 참이면 셸이 연결의 프레임을 만든다. replace가 있으면 살림 packet에 싣고, 텍스처만 바뀌었으면 packet 없이 다음 마커에서 놓는다.
8. 머티리얼 replace는 packet 하나에만 실리지만 그 머티리얼을 쓰는 모든 장면의 모습이 바뀐다. 셸은 `render::HasSharedContentChanges`가 참인 packet이 받아들여지면 모든 장면의 viewport를 다시 그린다.

렌더러:

- `SceneChangeList::materialReplaces`(`RenderMaterialAdd`와 같은 꼴)는 `materialAdds` 다음, `materialUpdates` 앞에 적용한다.
- `RenderMaterialTable::Replace(id, desc)`: 없는 id `StaleHandle`, 나머지 검증은 `Add`와 같다. 실패하면 행이 그대로다. 렌더러 전체의 추가·교체 단계는 실패한 교체의 내용을 `DropContent(id)`로 비운다. 보내는 쪽은 packet이 수락된 뒤 옛 텍스처를 놓으므로, 옛 내용을 남기면 사라진 텍스처를 가리킨다. 비운 행은 다음 교체까지 값 갱신을 조용히 넘긴다. 실패한 값 갱신도 같은 까닭으로 파라미터 표만 `DropParameters(id)`로 비우고, 다음 갱신이 되살린다. 성공하면 revision을 1 올리고 바뀐 목록에 넣어, 장면·지형이 section 판정을 다시 한다.
- 머티리얼 revision을 기억하는 자리는 둘이고 모두 새 판을 본다. GPU 자원(`RendererGpu::PrepareMaterial`)은 쓸 때마다 행의 revision과 비교하므로 decal·광원 함수·구름·이종 볼륨·안개 voxel화도 다시 만든다. 그림자 캐시는 렌더러 전체의 `MaterialRevision()`으로 버린다. 지형은 머티리얼을 프레임마다 고르고 기억한 값은 로그에만 쓴다.

### 49.5 메시와 컴포넌트

**판을 정하는 쪽은 컴포넌트다.** 경계·충돌 사본과 화면의 메시가 다른 판이면 안 되므로, 메시 캐시는 컴포넌트가 쥔 lease의 객체를 올린다.

- `RenderMeshKey::version`은 그 lease의 객체 handle(`AssetLease::Object`)이다. 다시 읽은 에셋은 새 객체라 옛 판과 새 판이 다른 항목이 되고 사용자 수로 산다. 메시 캐시는 `Next`를 쓰지 않는다. 판 번호를 쓰지 않는 까닭은 번호가 "저장했음"만 뜻해서다. 컴포넌트가 아직 옛 객체를 쥔 동안 번호가 먼저 오른다.
- `MeshRenderCache::Acquire(key, held)`는 `held`를 복제해 바로 올린다. 같은 에셋을 또 요청하지 않는다. loader가 없는 호스트는 `version`이 null이고 캐시가 지금처럼 요청한다.
- 컴포넌트가 사본을 받기 전에는 메시를 잡지 않는다. 그동안 캐시에는 기다리는 항목이 없으므로, 로드가 남았는지는 `RenderSceneConnection::HasPendingAssets()`를 함께 본다(셸의 첫 프레임 cut과 유휴 대기).
- `ComponentAssetLoader`의 다시 통지는 [EngineRuntime 33.3절](../EngineRuntime/33-ComponentAssetLoad.ko.md) 6항이다. 게임·Tryout World의 AssetManager는 `RefreshAssets`를 부르지 않으므로 새 통지가 없다.

**프리미티브 바꾸기.** 컴포넌트가 새 사본을 받으면 렌더 상태를 부수고 다시 만든다(`RemovePrimitive` → `AddPrimitive`). UE와 같다. 다른 점은 옛 인스턴스가 바로 사라지지 않는 것이다.

1. 렌더러에 있는 인스턴스를 빼면 `superseded`로 표시하고 컴포넌트별 표에 맡는다.
2. 같은 컴포넌트가 같은 메시 에셋으로 다시 들어오면 새 프리미티브가 그것을 `predecessor`로 갖는다. 다른 메시면 갖지 않는다. 실행 중 만든 메시(`SceneMesh`)는 에셋이 없으므로 같은 컴포넌트면 갖는다. 다음 `Prepare`가 맡은 채 남은 것을 뺀다(컴포넌트를 지웠거나, 숨겼거나, 메시를 바꾼 때).
3. 새 메시의 버퍼가 `Ready`이고 모든 section 머티리얼을 보낼 수 있을 때까지 옛 인스턴스를 그린다. 옛 인스턴스가 있으면 처음 쓰는 머티리얼의 셰이더 묶음 게시도 기다린다(STD316과 같은 규칙 — 기다리지 않으면 컴파일하는 동안 기본 머티리얼이 보인다). 만들지 못한 셰이더는 기다리지 않고 기본 머티리얼로 그린다. 실행 중 만든 메시와 런타임 머티리얼(부모의 셰이더)도 같다. 이동과 선택 표시, 섹션 상태(Renderer 49.10절)는 옛 인스턴스에 보낸다. 그림자·보이기 같은 다른 속성은 보내지 않고 새 인스턴스와 함께 바뀐다(기다리는 시간이 짧고, 옛 값과 새 값이 섞인 모습을 만들지 않는다). pose·천은 두 인스턴스의 메시가 같은 판일 때만 보낸다(bone 수가 다를 수 있다).
4. 준비되면 같은 packet에 옛 제거와 새 추가를 싣는다. 거부되면 둘 다 다시 싣는다. 옛 인스턴스의 자원은 수락 다음 `Prepare`가 놓는다.
5. 기다리는 동안 또 다시 만들면 새 프리미티브만 바뀌고 `predecessor`는 이어진다.
6. 기다려도 올 것이 없는 프리미티브(메시 없음, 로드 실패, 올리기 실패)는 `stalled`다. 준비 중인 수(`PendingPrimitives`·`pendingLoads`)에 세지 않는다. 첫 프레임 cut과 유휴 대기가 끝나지 않는 일을 막는다.
   - **올리기만 실패하면** 옛 인스턴스를 계속 그린다(STD312).
   - **로드가 실패했거나 요청이 없으면** 옛 인스턴스를 뺀다. 컴포넌트에 사본이 없어 경계·충돌이 이미 사라졌으므로 그림만 남기지 않는다.
   - **새 메시가 비어 있으면**(LOD 없음 — [MeshAnimationAssets](../MeshAnimationAssets/README.ko.md) 5.5.2절 5) 옛 인스턴스를 뺀다. 메시에 그릴 것이 없는 것이 맞는 모습이다. 오래 기다린다는 기록도 남기지 않는다.
7. 메시·머티리얼 사용자는 `Prepare` 끝과 연결을 뗄 때 한꺼번에 놓는다. 옛 것을 먼저 놓아 사용자 수가 0이 되었다가 같은 자원을 다시 올리는 일이 없다.
8. 컴포넌트가 새 판의 사본을 만들지 못하면(읽기 오류) `ComponentAssetLoader::KeepCurrentVersion`을 부른다. loader가 옛 lease로 돌아가므로 경계·충돌·그림이 모두 옛 판이다.

같은 길을 쓰는 다른 두 곳:

- **그릴 LOD가 바뀔 때**([MeshEditor 13.3절](../MeshEditor/13-MX5SkeletalPreview.ko.md) MXR17). 새 LOD의 메시와 머티리얼이 준비될 때까지 옛 LOD를 그린다. skinned는 프레임마다 LOD를 보고, 정적 메시는 `MarkLodDirty`로 알린 것만 본다.
  - 기다리는 중에 앞 LOD로 되돌아가면 그리던 인스턴스를 그대로 되살린다. 제거와 추가를 보내지 않는다. 그 사이 컴포넌트가 렌더 상태를 다시 만들었거나 머티리얼이 살아났으면 되살리지 않고 새로 보낸다.
  - 같은 판의 새 LOD가 실패하면 옛 LOD를 뺀다. 앞 LOD로 가리지 않는다. 더 올 것이 없으므로 적재 중(`PendingPrimitives`)으로 세지 않는다. 새 판의 올리기가 실패한 것은 STD312대로 옛 그림을 둔다.
- **실패한 머티리얼이 살아날 때.** 준비에 실패한 머티리얼은 사용자를 쥔 채 렌더 id만 비운다. 그 머티리얼이 새 판을 얻으면(`swap.materials`) 인스턴스를 다시 만든다. 지형은 인스턴스를 다시 만들지 않고 값 교체로 보낸다.

에디터 프레임에서 컴포넌트 사본(경계)이 먼저 바뀌고 그림이 몇 프레임 뒤에 바뀔 수 있다. 고르기는 GPU 그림 기준이라 어긋나지 않는다.

### 49.6 셸이 부르는 때

`ShellAssetRefresh`(EditorFramework 비공개)가 맡는다.

저장·재임포트·바깥 변경을 따로 잇지 않고 **길 하나**로 받는다. `ShellAssetEvents`가 알리는 색인 revision이 오를 때마다 항목의 패키지 지문(`PackageFingerprint`)을 지난번 값과 비교하고, 달라진 id를 묶어 `AssetManager::RefreshAssets`를 부른다. 어느 창이 저장했는지, 에디터 밖에서 고쳤는지 구별할 필요가 없다. 새 저장 기능이 생겨도 이을 곳이 없다.

- 색인 갱신이 끝난 다음에만 온다. 먼저 부르면 소스가 옛 파일 지문으로 다시 쿠킹한다.
- 처음 보는 id는 지문만 적고 알리지 않는다. 아직 그 옛 판을 쥔 곳이 없다.
- 지운 id의 지문은 남긴다. 지웠다가 다른 내용으로 되살린 에셋도 바뀐 것으로 본다.
- id가 겹친 항목은 건너뛴다. 어느 파일이 그 에셋인지 정해지지 않았다.
- `RefreshAssets`가 실패하면 Error를 남기고 목록을 둔다. 다음 revision에 함께 다시 부른다.
- 레벨을 저장해도 지문이 바뀌어 id가 넘어간다. 편집 레벨은 쿠킹 패키지로 로드하지 않으므로 하는 일이 없다.
- 편집본(AP3b)은 파일이 바뀌지 않으므로 이 길이 아니라 문서가 직접 알린다.
- 에셋 삭제·이름 바꾸기는 지금 규칙 그대로다.

### 49.7 시험

- **캐시**(WorldIntegration): 네 캐시마다 새 판 준비 중 옛 판 유지, 바꾼 뒤 새 desc·handle, 옛 자원은 마커 전 유지·뒤 놓임, 새 판 실패, 준비 중 또 바뀜, 준비 중 `Release`·`Shutdown`, 첫 로드 중 바뀜, Failed에서 살아남.
- **연결**: 텍스처만 바뀜 → 머티리얼 replace 하나, 머티리얼 replace의 profile·SVT 사용자 수, packet 거부 뒤 다시 싣기, 셰이더 대기·실패, 아직 추가되지 않은 머티리얼, 기본 머티리얼, 월드 둘이 같은 자원을 쓸 때 replace 하나.
- **장면**: 올리기 실패면 옛 그림 유지, 로드 실패면 옛 그림 제거, 두 경우 모두 준비 중으로 세지 않음, 바꾸는 동안 같은 자원을 다시 올리지 않음, 메시 바뀜이 같은 packet의 제거 + 추가인지, section 수가 늘고 줄 때, 대기 중인 프리미티브, 선택 표시 유지, 광원·지형이 새 판을 받는지.
- **렌더러**: `Replace` 검증 오류마다 행 그대로, 사용자 수·id 유지, revision 증가, GPU 자원 다시 만들기, section 판정 변화(불투명 → 반투명).
- **컴포넌트**: 통지 함수 여덟의 두 번째 호출, 충돌 사본과 body가 새 값, 새 판을 읽지 못하면 사본과 lease가 옛 판.
- **셸 규칙**: 지문이 바뀐 id만 한 번, 새 id·겹친 id 제외, 지웠다 되살린 id, 실패 뒤 다시 부르기.
- **셸 self-test**(AP3a4): `/Game`에 복사한 큐브를 메시 편집기로 연다. 첫 머티리얼 칸을 단색 빨강(`/Engine/Editor/Tests/M_AssetRefreshBefore`)으로 바꿔 저장하고, 이어서 단색 파랑(`M_AssetRefreshAfter`)으로 바꿔 저장한다. 창을 다시 열지 않아도 새 색이 보여야 한다. 파랑으로 바뀌는 동안은 셸 프레임마다 찍어, 물체 픽셀이 두 색 사이를 벗어나지 않는지 본다. 기본 머티리얼은 회색이라 한 프레임만 보여도 걸린다. 시험 머티리얼은 Unlit이라 셰이더가 작고 조명에 기대지 않는다. 이어진 두 프레임의 차이가 큐브 윤곽선 길이(1000픽셀)보다 작고 로드가 남지 않으면 멎은 것으로 본다(윤곽선은 TAA로 떨린다). 멎은 뒤 32프레임 동안 달라진 픽셀 수를 로그로 남긴다. 상한 300초는 실패 판정에만 쓴다.
- **셸 self-test 나머지**: 머티리얼 그래프의 색을 고쳐 저장하는 경우는 AP3b와 함께 머티리얼 편집기 검사가 본다(편집기 모듈만 그래프 명령을 안다). 레벨 viewport는 메시 편집기와 같은 캐시·연결을 쓰므로 self-test를 따로 두지 않는다. 텍스처와 메시의 새 판은 캐시·장면 시험이 본다.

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
| 10 | 2026-12-27 | 물리 세션의 빈 메시와 섹션 보기를 합침: 새 메시가 비어 있으면 옛 인스턴스를 뺌(49.5절 6). 섹션 상태도 선택 표시처럼 옛 인스턴스에 보냄 |
| 8 | 2026-12-25 | UI 세션의 실행 중 메시(UiToolkit UH6e2)와 병합: 실행 중 메시의 `predecessor` |
| 7 | 2026-12-24 | 물리 세션의 정적 메시 고정 LOD(MXR17)와 병합: `MarkLodDirty`, 앞 LOD로 되돌아갈 때 되살리기, 실패한 LOD는 가리지 않음 |
| 6 | 2026-12-24 | self-test가 윤곽선 TAA의 떨림을 "멎지 않음"으로 보지 않게 하고, 멎은 뒤의 떨림을 기록(49.7절) |
| 5 | 2026-12-23 | AP3a4 리뷰 반영: self-test 머티리얼을 기본 머티리얼과 구별되는 단색 둘로, 프레임마다 찍기, self-test가 보지 않는 경우와 그 자리(49.7절) |
| 4 | 2026-12-23 | AP3a3 리뷰 반영: `stalled`, 로드 실패와 올리기 실패의 갈래, 사용자를 한꺼번에 놓기, `KeepCurrentVersion`, 기다리는 동안 보내는 값의 범위. AP3a4: 저장·재임포트·바깥 변경을 색인 지문 비교 하나로 |
| 3 | 2026-12-23 | AP3a2 리뷰 반영: 버린 셰이더 판의 다시 시도, `refilledMaterials`, 비워 둔 텍스처 칸, 텍스처 표 복사, 실패한 교체의 `DropContent`, 모든 장면 다시 그리기. AP3a3 구현 맞춤: 메시 판은 lease의 객체, `predecessor` 규칙, skinned LOD·실패한 머티리얼, `HasPendingAssets` |
| 2 | 2026-12-23 | AP3a2 구현 맞춤: 실패 뒤 다시 시도(`AssetVersionWatch`·`CompletedRefreshes`), 텍스처 차원 변경과 새 판의 텍스처 대기, SVT 새 id, profile 값 갱신, 마커를 다는 조건, 월드 없는 프레임, revision을 기억하는 자리 확인 |
| 1 | 2026-12-23 | 설계: 사실, STD310–STD316, 캐시·연결·메시·셸 규칙, 시험, AP3a1–AP3a4 |
