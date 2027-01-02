# 렌더러(Renderer) 설계 — 55. 인스턴스 묶음 설계(CM6a4 — 메시 하나, 인스턴스 여럿)

[목차](README.ko.md)

## 55. 인스턴스 묶음 설계(2026-12-27, 개정 900)

`InstancedStaticMeshComponent`([엔진 런타임 43장](../EngineRuntime/43-InstancedStaticMesh.ko.md))를 그린다. 지형 세션이 설계하고 구현한다(렌더 세션 동의). `render-fu13`이 본선에 들어온 뒤에 코드를 고친다. 53장과 54장은 렌더 세션 브랜치가 쓴다. 개정 731은 설계 리뷰를 반영했다: 자리마다의 표시, 그림자 캐시, 음수 scale, chunk 상자, 늘리기 순서, 소비자 테이블. 개정 732는 `RenderData` 형식을 구현한 그대로 적었다(55.2절). 개정 733은 55.2절의 계약 둘을 더했다. 개정 736은 55.5절을 다시 정했다: 구간 목록 대신 보이는 chunk 목록과 bit, index 버퍼 하나, 거리 배율의 자리, 정적 caster 조건, velocity 하한(MRD36–MRD39). 개정 737은 거리의 자리를 고쳤다: 배율을 곱한 값을 묶음 테이블에 담는다(MRD40). fade도 인스턴스 bounds의 중심에서 재고(UE), 머티리얼 공급과 그림자 카메라, 바인딩을 구체로 적었다(55.4·55.5절). 개정 738은 RSI2b 리뷰를 반영했다: 정점 단계의 Local → World와 `ObjectPosition`은 인스턴스 값이다(MRD41). 개정 740은 RSI3을 셋으로 나누고 picking, 물체별 반투명 그림자, VCT 복셀화를 구체로 적었다(55.5절 "RSI3a"). 개정 741은 VCT를 구현에 맞췄다: 값만 바뀐 조각과 GPU 행을 기다리는 page는 dirty가 아니라 stale이다. 장면 IG에 VCT run을 더했다. 개정 742는 거리장과 Radia를 구체로 적었다(55.5절 "RSI3b", MRD44·MRD45). 개정 739는 장치 self-test 장면 IG를 적었다(55.8절). 개정 735는 RSI1 구현에 맞춰 갱신 계약(55.2절), 부호 bit(55.3절), 할당기와 버퍼 늘리기 순서(55.4절)를 고쳤다. 개정 743은 RSI3a 리뷰를 반영했다: VCT의 점유와 바뀜을 chunk 상자가 아니라 인스턴스 상자로 세고, 불투명도 voxel을 인스턴스 여럿씩 dispatch한다. 개정 744는 RSI3b 구현에 맞췄다: 카드 묶음의 키는 `SceneInstance`이고, 장면 RD에 인스턴스 묶음 run을 더했다(55.8절). 개정 745는 RSI3b 리뷰를 반영했다: 구간을 옮기거나 잃은 묶음의 객체를 모두 바뀐 자리로 내고, RSI4에서 잴 것을 더했다. 개정 747은 Polyte를 구현에 맞춰 적었다(55.5절 "RSI3c", MRD47). 개정 748은 RSI3c 리뷰를 반영했다: 그릴 인스턴스가 없는 묶음은 Polyte 목록의 view를 만들지 않고, Fallback 보기는 인스턴스의 거리를 하나씩 잰다. 장면 PY에 인스턴스 묶음 그림 넷을 더했다(55.8절). 개정 749는 컴포넌트 연결(EngineRuntime 43.12절 CM6a4b)과 함께 온 둘이다: 고르지 못하는 인스턴스의 표시 `RenderInstanceEditorUnpickable`(49.4절)과, 게임 쪽도 쓰는 장치 상한 함수 `SceneInstanceLimit`(`RenderData/SceneBufferLimits.h`)이다. 개정 753은 grass map 그리기를 구현에 맞춰 다시 적었다(55.7절): 요청과 결과의 짝은 readback tag이고, 낡은 값은 게임 쪽이 판정한다. 개정 754는 grass map 그림에 물리 머티리얼 번호 장을 더한다(55.7절, Terrain 4.7절 TN15e).

### 55.1 근거(UE 5.8)와 목표

- **한 primitive, 여러 인스턴스.** `FInstancedStaticMeshSceneProxy` 하나가 GPU Scene 인스턴스 행을 연속으로 갖는다. primitive 값(경계, actor 위치, 플래그)은 따로 한 번만 둔다.
- **인스턴스 행렬.** 인스턴스 지역 행렬 × primitive 행렬을 직교화한다(`ISMInstanceDataSceneProxy.cpp:681–685`).
- **가시성.** CPU는 primitive 전체만 판정한다. 인스턴스마다의 거리, 절두체, HZB 판정은 GPU다(`BuildInstanceDrawCommands.usf`).
- **거리.** `instanceEndCullDistance` > 0일 때만 거리로 자른다. `instanceStartCullDistance` > 0일 때만 `PerInstanceFadeAmount`가 1에서 0으로 준다. 셋 모두 view 거리 배율을 곱한다. 자르기는 인스턴스 bounds 중심까지의 거리(`NaniteCullingCommon.ush:427–445`), fade는 인스턴스 원점까지의 거리(`LocalVertexFactory.ush:921`)다.
- **음수 scale.** Nanite가 아닌 ISM은 primitive 행렬의 부호만 본다(`StaticMeshSceneProxy.cpp`). 음수 scale 인스턴스는 앞뒤가 뒤집혀 그려진다.
- **반투명.** primitive 하나가 정렬 단위다. 인스턴스끼리는 정렬하지 않는다.

목표: 컴포넌트 하나에 인스턴스 65536개, 장면에 100만 개. 움직이지 않는 묶음은 프레임마다 인스턴스 수에 비례하는 게임 스레드 일이 없어야 한다.

### 55.2 장면으로 보내는 값(RenderData)

`RenderInstanceKind::InstancedStaticMesh = 3`(2는 `render-fu13`의 `Particles`)이다. `RenderInstanceDesc`의 뜻은 정적 메시와 같다. 인스턴스는 `SceneChangeList::instanceGroupUpdates`로 온다. 적용 순서는 인스턴스 추가와 변환 갱신 뒤, 플래그 갱신 앞이다.

`RenderInstanceGroupUpdate`(`RenderData/RenderInstanceGroupUpdate.h`):

| 칸 | 뜻 |
|---|---|
| `id` | 추가한 장면 인스턴스. 종류가 다르면 계약 위반으로 세고 버린다 |
| `values` | 자리 수 `slotCount`, `customDataCount`, 거리 셋 |
| `transformSlots`, `transforms`, `transformFlags` | 바뀐 자리와 local 3×4 float(행 벡터 행렬의 열 셋), 표시 |
| `generations` | `transformSlots`와 나란한 자리의 세대(picking이 돌려준다). `Reset`이 아닌 자리는 지금과 같은 값이다 |
| `randomSlots`, `randoms` | 바뀐 random |
| `customSlots`, `customData` | 바뀐 자리와 자리마다 `customDataCount`개 |
| `emptied` | 비운 자리 |
| `all` | 값이 있으면 모든 자리를 담은 공유 객체 `RenderInstancePayload`다. 위 배열은 비어 있다 |
| `allFlags`, `allGeneration` | `all`의 표시나 세대 배열이 비었을 때 모든 자리에 쓰는 값 |

- 표시는 자리마다다(`RenderInstanceSlotFlag`): `Reset`은 새 인스턴스, `Teleport`는 이어지지 않는 이동이다. 둘 다 이전 변환을 지금 값으로 둔다. **양과 뜻은 따로다**: `all`로 보내도 표시가 없는 자리는 이전 변환이 이어진다. 모두 움직이는 묶음의 속도가 0이 되지 않게 한다.
- 한 갱신은 마지막 상태다. `emptied`와 `transformSlots`는 겹치지 않는다. 겹치면 계약 위반으로 세고 그 갱신을 버린다. 장면이 아직 모르는 자리를 비우는 것은 위반이 아니다(한 packet 안에서 생겼다 지워진 자리다). 비어 있던 자리에 오는 인스턴스에는 늘 `Reset`이 있다.
- 행렬은 모두 유한하다. float 범위를 벗어난 값은 보내는 쪽이 float의 가장 큰 값으로 자른다.
- 한 packet에 묶음 하나의 갱신은 하나다. 둘째부터는 계약 위반이다.
- `all`이 없는 갱신에서 자리 수는 줄지 않고 `customDataCount`는 지금과 같다. 둘을 바꾸는 갱신은 `all`이다. `randomSlots`와 `customSlots`의 자리에는 이 갱신을 적용한 뒤 인스턴스가 있다.
- `RenderInstancePayload`는 자리 순서의 변환, random, custom data, 점유, 세대, 표시를 갖고 만든 뒤 바뀌지 않는다. 점유 배열이 비면 모든 자리가 찼고, 세대나 표시 배열이 비면 갱신의 `allGeneration`·`allFlags`다. 워커가 만든 객체는 컴포넌트의 세대를 모르므로 그렇게 비워 둔다. 워커가 만들고 `SharedPtr`로 넘긴다(arena 복사 없음 — 65536개면 3.4 MB다). 나머지 배열은 프레임 arena에 있고 장면이 복사한다.
- `RenderInstanceDesc.localBounds`는 **메시** 상자다. 묶음 상자는 장면이 구한다(55.3절). 추가한 packet에 갱신이 없으면 자리가 0개인 묶음이다. 상자가 없으므로 보이지 않고, 오류가 아니다.
- `SceneChangeList`의 `HasSceneChanges`가 `instanceGroupUpdates`를 센다(path tracing 누적과 캐시가 다시 시작한다).

비운 자리는 묶음 안에 남는다. 그리는 쪽은 자리 점유 bit를 보고 건너뛴다. 점유가 절반 아래로 내려가도 자리를 당기지 않는다: 자리는 컴포넌트가 정한다. 컴포넌트가 비우거나 재구성할 때 새로 조밀해진다.

### 55.3 장면 보관(`RenderInstanceGroup`)

- 장면 행 하나가 묶음 하나다. `RenderScene`의 행 배열은 바꾸지 않는다. 묶음 데이터는 행마다의 `RenderInstanceGroup` 객체가 갖고 `RenderScene::InstanceGroup(행)`이 준다: local 행렬, random, custom data, 세대, 점유 bit, 음수 부호 bit, chunk 상자.
- **월드 행렬.** GPU Scene 항목을 채울 때 계산한다: local × primitive `localToWorld`(double에서 상위를 뺀 상대 값, 상위는 primitive 원점), 그 뒤 3×3 행을 직교화한다(43.8절 CM6a4 식). CPU에는 월드 행렬을 두지 않는다(인스턴스마다 48 byte 절약). 필요한 곳(chunk 경계, path tracing)은 같은 함수로 구한다. 함수는 `InstanceWorldMatrix` 하나다.
- **이전 변환.** 4.2절 규칙을 자리마다 넓힌다. 프레임의 첫 갱신 때 지금 local을 이전 local로 남긴다. 바뀐 자리만 담는 작은 목록(자리, 이전 local)이고 다음 프레임 끝에 버린다. primitive 이전 변환은 지금처럼 행이 갖는다. 그래서 묶음이 움직인 프레임의 이전 월드 = 이전 local × 이전 primitive다. `Reset`·`Teleport` 자리는 이전 = 현재다. 바뀐 자리가 절반을 넘으면 목록 대신 이전 local 배열 하나를 둔다. 움직임이 끝난 다음 프레임에 그 행을 한 번 더 올려 이전 = 현재로 만든다(지금 낱개 행의 규칙).
- **chunk.** 연속한 자리 64개가 chunk 하나다. chunk마다 상자, 점유 bit 64개, 부호 bit 64개를 둔다. 자리가 바뀐 chunk만 다시 계산한다. 가시성은 이 단위로 판정한다(55.5절).
- **chunk 상자는 그리는 행렬로 구한다.** `InstanceWorldMatrix`(직교화한 뒤)로 메시 상자를 옮겨 감싼 world 축 상자이고 primitive 원점 상대 값이다. 직교화는 축을 늘릴 수 있어 shear가 있는 행렬의 상자로는 보이는 인스턴스를 잃는다. primitive가 평행 이동만 하면 그대로 쓰고, 회전이나 scale이 바뀌면 모두 다시 구한다(chunk 32개 = 자리 2048개 단위 병렬). 낱개 행과 같은 여유를 더한다: `boundsScale`, 머티리얼의 최대 WPO.
- **행의 상자**는 점유한 chunk 상자의 합이다. 절두체 첫 판정, 화면 반지름, 그림자가 이것을 쓴다.
- **부호.** 묶음은 인스턴스 local 행렬식의 부호 bit만 갖는다. 읽을 때 primitive 행렬식 부호를 곱한다(primitive가 뒤집혀도 다시 구하지 않는다). 직교화는 행렬식을 바꾸지 않는다. 음수인 자리는 그리기가 앞뒤를 나눠 묶는다(55.5절, MRD34).
- **순서.** chunk가 좋은 단위가 되려면 이웃한 자리가 공간에서도 이웃해야 한다. grass는 배치가 공간 순서로 낸다(지형 6.8.3절). 순서 없이 넣은 일반 ISM은 chunk 상자가 크고 CPU 판정이 거의 거르지 못한다. 그때는 GPU 판정(HZB 단계)과 정점 셰이더가 거른다. UE ISM도 CPU에서는 거르지 않는다. 렌더러가 몰래 다시 정렬하지 않는다.

65536개 묶음의 보관은 local 48 + random 4 + 점유 = 약 3.4 MB다.

### 55.4 GPU Scene

**자리 하나 = GPU 행 하나다.** 항목 형식을 그대로 쓰므로 정점 셰이더, picking, Polyte(PY9)가 바뀌지 않는다.

- **연속 구간.** 묶음의 행은 연속이다: 행 = `firstRow` + 자리. `GpuScene`의 낱개 빈 목록을 구간 할당기로 바꾼다. 가장 낮은 빈 구간부터 주고 이웃한 빈 구간을 합치는 일은 이미 있는 `ElementRangeAllocator`가 한다. `GpuRowRanges`는 그 위에 격리(놓은 구간을 frame slot 수만큼 늦게 돌려준다), 지금까지 준 가장 큰 행, 용량 늘리기를 더한다. 낱개 행은 길이 1인 구간이다. 많은 구간이 한꺼번에 돌아와도 선형이다(정렬한 목록을 한 번에 합친다). 묶음 행의 `GpuRowOf`는 `NoGpuSceneRow`이고 구간은 `GroupRowsOf`가 준다: 행 하나로 다루는 곳이 묶음을 자리 0 하나로 그리는 일이 없다.
- **늘리기.** 첫 구간은 자리 수를 64의 배수로 올린 크기다. 자리가 구간을 넘으면 필요한 수의 1.5배를 64의 배수로 올려 새로 잡고 전부 다시 올린다. 그 크기가 들어가지 않으면 꼭 필요한 크기로 한 번 더 찾는다. 버퍼가 더 늘 수 없으면 처음부터 여유를 두지 않는다(앞 묶음의 여유가 뒤 묶음의 행을 빼앗지 않는다). 옛 구간은 격리 뒤 돌아간다. 하나씩 더하는 비용이 분할 상환 O(1)이다.
- **줄이기.** 모든 자리를 다시 올리는 갱신에서 구간이 필요한 크기(64의 배수로 올린 자리 수)의 4배를 넘으면 새로 잡는다. 들어갈 곳이 없으면 지금 구간을 그대로 쓴다. 자리 0개가 되면 구간을 놓는다.
- **모자랄 때.** 묶음은 장면에 남아 기다린다. 버퍼가 더 늘 수 없으면 Error 한 줄(필요한 행 수, 남은 행 수, 늘릴 설정 이름)을 낸다. 필요한 수가 그대로면 늘리기를 다시 해 본 뒤에도 되풀이하지 않는다. 자리 수가 상한보다 큰 묶음은 버퍼를 늘려도 들어가지 않으므로 늘리지 않고 바로 Error를 낸다. 일부만 그리지 않는다. 다음 `Update`가 다시 잡는다. 묶음 번호나 custom data 원소가 모자란 것은 행과 따로 센다(버퍼를 늘려도 풀리지 않는다). 그 Error는 모자라기 시작할 때 한 번이다.
- **바깥 행**(지형 — 45.2.3절). `AcquireExternalRow`는 버퍼가 늘 수 있으면 `NotReady`, 더 늘 수 없으면 `CapacityExceeded`를 돌려준다. 지형 테이블은 둘 다 다음 프레임에 다시 잡고, 뒤의 것일 때만 기다리는 수가 바뀌면 Error를 낸다.
- **용량.** 전의 상한 262144는 100만 개 목표에 모자란다. 버퍼는 128K 행으로 시작하고, 필요한 행 수와 지금의 1.5배 가운데 큰 쪽을 128K 행 단위로 올려 늘린다. 남은 행이 1/8 아래로 내려가도 미리 늘린다. 새 버퍼의 옛 행은 **GPU가 복사하고 바뀐 행만 올린다**(개정 942). UE도 늘어난 버퍼의 내용을 CPU에서 다시 올리지 않는다: 기본은 reserved resource(`r.GPUScene.UseReservedResources`)이고, 못 쓰면 GPU로 복사한다(`ResizeStructuredBufferIfNeeded`, `GPUScene.cpp:946`). 복사는 업로드 기록에 쌓는다(`Device::UploadBufferFromBuffer`). 프레임 기록의 복사는 그 프레임의 올리기보다 늦게 실행돼 새 값을 옛 값으로 덮기 때문이다. 새 버퍼는 0을 올리지 않고 만든다(`Device::CreateZeroedBuffer`).
  - 전에는 크기만큼의 0을 올려 버퍼를 만들고, 다음 프레임에 모든 행을 CPU에서 다시 올렸다. 데모에서 그 두 프레임의 렌더 스레드가 각각 205 ms와 90 ms를 거기서 썼다.
  - reserved resource는 쓰지 않는다. 복사로 바꾼 뒤에도 버퍼를 만드는 시간이 프레임을 멈추면 그때 더한다.
  - **순서.** 행을 나눠 주는 일(`Update`)이 버퍼를 만드는 일보다 먼저다. 그래서 늘리기는 두 프레임에 걸친다. 프레임 N의 `Update`가 원하는 크기를 적고, `UploadScene`이 옛 버퍼로 그 프레임을 올린 뒤 새 버퍼를 만든다. 프레임 N+1의 `Update`가 용량을 올리고, `UploadScene`이 옛 행의 복사를 쌓고 버퍼를 바꾼 뒤 그 프레임에 바뀐 행을 올린다. 복사를 쌓지 못하면 버퍼를 바꾸지 않고 그 프레임이 실패한다. 다음 프레임이 다시 복사하고 모든 행을 다시 올린다. 볼륨 라이트맵 행은 버퍼 끝에 있어 자리가 바뀌므로 복사하지 않고 다시 쓴다. 그 프레임에 지우고 같은 번호로 다시 추가한 행도 다른 자리를 받는다. 옛 버퍼는 지연 해제로 돌아간다. 첫 버퍼를 만들기 전에는 바로 늘린다(장면을 여는 프레임에 빠지는 물체가 없다).
  - **그 사이.** 자리를 못 받은 새 행은 한 프레임 늦게 나타난다. 구간을 옮겨야 하는 묶음은 옛 구간으로 계속 그린다. 옛 구간에 없는 자리만 한 프레임 늦는다.
  - **실패.** 새 버퍼를 만들지 못하면 Error를 한 번 내고 옛 버퍼로 계속 그린다. 기다리는 묶음은 위 "모자랄 때"와 같다. 64 프레임마다 다시 해 본다.
  - `InstanceGroupData`와 `InstanceCustomData`는 작아서 CPU 테이블을 그대로 따라가는 `SceneTableBuffer`를 쓴다(그 프레임에 바로 는다). 놓은 묶음 번호와 custom data 구간도 frame slot 수만큼 격리한다. 두 테이블의 원소 번호는 2^24보다 작아야 한다(float에 정수로 담는다).
  - 상한은 설정 `render.gpu_scene.max_instances`(기본 2097152)와 장치가 버퍼 하나에 허용하는 원소 수(`texelBufferElements`와 `bufferBytes` ÷ 16 가운데 작은 쪽) ÷ 항목 크기 가운데 작은 쪽이다. 최소 보장 장치(65536 원소)는 5,461행이 끝이다. 그 장치에서 모자라면 위의 Error다.
  - 늘리는 단위는 `GpuSceneDesc::growthRows`(렌더러는 `RendererDesc::gpuSceneGrowthRows`)다. 시험이 작은 수로 늘리는 길을 본다.

**항목에 담는 값.** 남은 float 둘을 쓴다.

| 칸 | 값 |
|---|---|
| BoundsCenter.w | `PerInstanceRandom` |
| BoundsExtent.w | 묶음 번호 + 1. 0은 묶음 아님 |

**묶음 값.** `InstanceGroupData`(RGBA32Float typed buffer, 묶음마다 float4 열하나). 정수는 2^24 미만의 float로 담는다(21.7절 denormal 규칙).

| float4 | 값 |
|---|---|
| 0 | x: fade 시작 거리. y: fade 기울기. z: 최소 그리기 거리의 제곱. w: 끝 거리의 제곱. z와 w는 0이면 제한이 없다. 끝 거리가 없으면 넷이 모두 0이다. 모두 장면의 거리 배율(`RenderScene::ViewDistanceScale`)을 곱한 뒤의 값이다(MRD40). 배율이 바뀌면 `DependsOnViewDistance`인 묶음의 값만 다시 올린다. 끝 거리가 있는데 배율이 0이면 w는 아주 작은 양수다(모두 자른다) |
| 1 | `firstRow`, custom data 시작(float 단위 ÷ 4), custom data 수, 예약 |
| 2 | 합친 local 경계 중심(xyz), 경계 반지름 |
| 3–5 | primitive의 local → 상대 world 행렬의 열 셋. 상위(high)는 항목의 것과 같다 |
| 6 | 합친 local 경계 반 크기(xyz), 예약 |
| 7–10 | 이전 프레임의 primitive 행렬: 상위(xyz)와 열 셋. 움직인 다음 프레임에 지금 값과 같게 올린다. WPO의 이전 위치와 `ActorPosition`의 이전 값이 읽는다 |

custom data는 `InstanceCustomData`(RGBA32Float typed buffer)에 있다. 자리마다 ceil(수 ÷ 4) 원소를 쓴다. 위치 = 시작 + (행 − `firstRow`) × 원소 수. 구간 할당기는 GPU Scene과 같은 타입이다.

**머티리얼 공급**(21.6.1절 테이블을 고친다). 묶음 번호가 0이면 지금 값 그대로다.

| 값 | 묶음 인스턴스 |
|---|---|
| `PerInstanceRandom` | 항목 칸 |
| `PerInstanceFadeAmount` | 1 − saturate((\|인스턴스 bounds 중심 − 카메라\| − 시작) × 기울기). 재는 점은 UE와 같다(`LocalVertexFactory.ush:914–925`의 `LocalBoundsCenter`). 기울기도 같다(`InstancedStaticMesh.cpp:1372–1391`): 끝 ≤ 0이면 0, 끝 ≤ 시작이면 1, 그 밖은 1 ÷ (끝 − 시작). 시작 ≤ 0이면 fade는 늘 1이다(기울기 0) |
| `PerInstanceCustomData(i, 기본값)` | i가 범위 안이면 그 값, 아니면 기본값. `PerInstanceCustomData3Vector`는 i, i + 1, i + 2를 따로 본다. 범위 밖 성분만 기본값의 그 성분이다(UE `MaterialTemplate.ush:1501–1609`) |
| `ObjectBounds`·`ObjectRadius`·`ObjectOrientation`, `ObjectLocalBounds*` | primitive 전체의 값이다(UE와 같다). 묶음 float4 2–6에서 21.6.1절 식으로 구한다 |
| `ObjectPosition` | 정점 단계의 world 값은 인스턴스의 원점이다. 픽셀 단계와 translated 값은 primitive의 경계 중심이다(UE `MaterialTemplate.ush:1787–1793, 1878–1899`. ISM은 `EnableObjectWorldPositionFix`가 꺼진다 — `PrimitiveSceneProxy.cpp:845`). Polyte는 두 단계 모두 primitive다(MRD41) |
| Local → World(행렬, 위치, 벡터, 이전 프레임) | 정점 단계는 인스턴스 행렬, 픽셀 단계는 primitive 행렬이다(UE `MaterialTemplate.ush:1616–1656, 1720–1739`). Polyte는 두 단계 모두 primitive다(MRD41) |
| World → Local, `primitivePosition` | 두 단계 모두 primitive 행렬이다(UE `:1674–1712`). 묶음 float4 3–5 |
| `InstanceToWorld…`, `localPosition`, `InstanceLocalBounds*` | 인스턴스 값이다. 항목 |
| `ActorPosition` | actor 값이다. 모든 행에 같은 값이 들어간다. 이전 값은 primitive의 이전 행렬(묶음 float4 7–10)로 옮긴다 |
| `PreSkinnedLocalBounds*` | 메시 bounds다. 항목(UE `InstancedStaticMesh.cpp:2345`) |
| `TwoSidedSign` | 인스턴스의 행렬식 부호다. 항목 |

공급 소스(`MaterialPassSupply.rsh`)는 공간을 셋 둔다. `MaterialPassInstance`는 그리는 항목, `MaterialPassObject`는 primitive 전체, `MaterialPassLocalToWorldSpace`·`MaterialPassInstanceSpace`는 Local → World와 instance 변환이 쓰는 공간이다. 묶음을 받는 정점 입력(정적 메시, Polyte)만 `MATERIAL_SUPPLY_INSTANCE_GROUP`을 1로 정의한다. 그 셰이더는 묶음 번호가 0이 아닐 때 `MaterialPassObject`를 묶음 값으로 만들고, 0이면 항목을 복사한다. 다른 정점 입력(스킨, 지형, 입자)에서는 `MaterialPassObject`가 `MaterialPassInstance`의 다른 이름이라 묶음 버퍼를 읽는 코드가 생기지 않는다. World → Local은 늘 `MaterialPassObject`를 쓴다. `MaterialPassLocalToWorldSpace`는 정점 입력이 단계마다 채우고, instance 공간은 늘 항목이다.

항목의 위치 상위(high)는 묶음 안에서 모두 primitive 원점의 것을 쓴다. 그래야 묶음 행렬 하나를 모든 인스턴스가 같이 쓴다. 인스턴스가 primitive 원점에서 멀면 정밀도가 float 한 개 수준으로 준다: 10 km에서 약 0.06 cm다. UE ISM도 인스턴스를 primitive 상대 float로 둔다.

### 55.5 가시성과 그리기

**CPU 판정**(`InstanceVisibility`). 행 판정(절두체, `maxDrawDistance`)은 합친 경계로 지금처럼 한다. 통과한 묶음은 chunk마다 절두체와 거리를 판정한다. chunk 상자는 그 행의 최대 WPO 변위만큼 늘린다. 병렬 단위는 chunk 1024개다. 결과는 **보이는 chunk 목록** `VisibleInstances`다.

| 값 | 내용 |
|---|---|
| `groups` | 행 오름차순의 `{ row, firstChunk, chunkCount, instanceCount }` |
| `chunks` | `{ chunk, firstInstance }`. `firstInstance`는 그 묶음의 보이는 인스턴스 안에서 이 chunk의 첫 순번이다 |

어느 자리를 그리는가는 목록에 적지 않는다. 쓰는 쪽이 chunk마다 묶음의 bit를 읽는다: 점유 bit, 부호 bit, 이 프레임에 움직인 bit(`RenderInstanceGroup::MovingMask`). bit 연산이 빈 자리, 부호, velocity를 한 번에 거르므로 자리 구간 목록을 만들고 쪼개는 일이 없다. 묶음 행이 `groups`에 없으면 **모든 인스턴스를 그린다**. 판정을 거치지 않은 행 목록을 넘긴 곳이 묶음을 조용히 빠뜨리지 않는다. 항목이 있고 `instanceCount`가 0이면 그릴 것이 없다.

거리: 재는 점은 인스턴스 bounds의 **중심**이다. 끝 거리가 0보다 클 때만 자른다: 거리 > 끝이거나 거리 < 최소면 뺀다. 끝 거리가 없으면 최소 거리도 보지 않는다(UE `GetInstanceDrawDistanceMinMax` — `InstancedStaticMesh.cpp:1767–1790`). 두 거리에 view의 거리 배율을 곱한다. 직교 view도 카메라에서 잰 거리로 자른다. 낱개 메시의 규칙과 같고(UE `SceneVisibility.cpp:867–1032`), UE의 Nanite 인스턴스 cull도 투영을 가리지 않는다(`NaniteCullingCommon.ush:434–446`).
- CPU: chunk 상자의 가장 가까운 점이 끝보다 멀거나 가장 먼 점이 최소보다 가까울 때만 chunk를 뺀다. 상자가 중심을 모두 담으므로 놓치지 않는다. 비교에 상대 1e-4의 여유를 둔다(셰이더의 float 거리와 어긋나도 chunk를 먼저 버리지 않는다).
- 정점 셰이더: 화면과 그림자의 모든 pass가 부른다. 정점 입력이 `VertexInputDrawLimits(instance)`로 묶음 float4 0을 준다. 묶음이 없는 정점 입력(지형, 입자, 스킨, Polyte)은 0이다. Polyte는 인스턴스 cull이 자른다(RSI3). 뺄 인스턴스의 정점은 모두 clip 공간 밖의 같은 점 (2, 2, 2, 1)로 내보낸다. 한 인스턴스의 정점은 모두 같은 답을 얻으므로 삼각형이 통째로 사라진다. NaN은 쓰지 않는다(빠른 수학을 켠 셰이더 컴파일러마다 다르다). HZB가 없는 장치에서도 화면이 같다. **화면을 정하는 것은 이 판정 하나다.** 나머지 둘은 일을 줄일 뿐이다.
- HZB 단계: candidate 판정에서 같은 셰이더 함수(`InstanceDrawDistance.rsh`)로 뺀다. 1차와 2차 모두 지금 카메라와 지금 변환으로 잰다(1차의 직전 행렬로 재면 방금 들어온 인스턴스를 뺀다). 1차에서 거리로 뺀 것은 2차에서도 빠진다. 늘 보이는 후보(WPO 한도 없음)도 거리로는 뺀다.

셰이더의 거리 배율은 묶음 값에 이미 들어 있다(55.4절). view 상수는 바꾸지 않는다. VCT 복셀화와 Radia 카드 capture는 거리로 버리지 않는다(화면 카메라와 무관하다). 두 셰이더는 거리 판정을 부르지 않는다.

**그림자.** cascade와 local 그림자도 같은 chunk 판정을 쓴다. 거리는 그림자를 쓰는 view의 카메라로 잰다. 그림자 view 상수(`ShadowDepthConstants`)에 `shadowCullCameras[4]`를 더한다. xyz는 카메라 위치 − 그림자 문맥 view의 카메라 위치(그림자 정점의 translated world와 같은 원점)다. 수는 `shadowLinearDepth.z`에 담는다. 하나라도 범위 안이면 남긴다(지금 `ShadowCasterInDrawDistance`와 같은 뜻). 수가 0이면 거리로 버리지 않는다. 어느 카메라를 담는지는 CPU 판정과 상수 채우기가 같은 함수(`ShadowDistanceViews`, `ShadowInstanceDistanceViews`)로 정한다.

| 그림자 view | 카메라 |
|---|---|
| `Cascade` | 그 cascade의 view 하나 |
| local(spot, point 면) | 그 그림자를 쓰는 같은 묶음의 view 모두. 넷을 넘으면 0 |
| 물체별 그림자(inset, 자기 전용) | local과 같다 |
| `VoxelSun` | 0 |

반사 capture view의 그림자는 그 view가 자기 묶음을 가지므로 위 줄을 그대로 따른다. chunk 판정은 그림자 구와 상자의 겹침을 `ShadowCasterOverlaps`로 본다(chunk 상자를 감싼 구).

**그림자 캐시.** 캐시에 담는 깊이는 카메라에 따라 달라지면 안 된다.
- 거리 제한(끝, 최소)과 fade가 없고, `mobility`가 Movable이 아니고, 켜진 WPO가 없는 묶음은 정적 caster다. 서명은 낱개 행과 같은 `ShapeFrame`과 `MaterialRevision`이다. 묶음 갱신이 모양을 바꾸면 `ShapeFrame`이, random이나 custom data를 바꾸면 `MaterialRevision`이 오른다(RSI1). 정적 caster는 그림자와 겹친 chunk를 모두 그린다. 겹침은 광원과 묶음에만 달렸으므로 서명이 같으면 고른 chunk도 같다.
- GPU 행을 기다리는 물체(낱개도)는 그동안 움직이는 caster다. 버퍼가 느는 프레임에 캐시가 그 물체 없이 굳지 않는다.
- 그 밖의 묶음은 움직이는 caster다. 프레임마다 캐시 위에 다시 그린다. grass가 여기에 든다. 비용은 chunk 판정이 줄인다. fade도 거리 제한처럼 보는 까닭: 머티리얼이 `PerInstanceFadeAmount`를 opacity mask에 쓰면 깊이가 카메라에 달린다.

**묶음 만들기**(`InstanceBatches`). 입력은 `DrawRows { rows, instances }`다. `instances`는 위의 `VisibleInstances`이고, 행 목록만 있는 곳은 비운다. 묶음 행은 보이는 chunk의 bit를 돌며 `InstanceIndices`에 GPU 행(`firstRow` + 자리)을 쓴다. 그 묶음이 아직 갖지 못한 GPU 행의 자리는 건너뛴다(55.4절 "그 사이").

- **부호.** 한 묶음은 (메시, section, 머티리얼, 부호)마다 instanced draw 하나다. 음수 scale 인스턴스가 섞이면 둘이고, 음수 쪽은 앞뒤를 뒤집은 cull 상태로 그린다. 양면(cull 없음)이면 나누지 않는다. 행의 그리기 항목에 primitive의 부호가 이미 들어 있으므로 여기서는 local 부호 bit만 본다. 그림자를 포함한 모든 pass가 같다. 메시와 머티리얼이 같은 다른 컴포넌트, 낱개 메시와도 합쳐진다.
- **candidate 번호.** 행의 첫 번호 + 그 묶음의 보이는 인스턴스 안 순번이다. 순번은 pass와 무관하다(움직인 것만 그리는 velocity도 depth와 같은 번호를 쓴다). 낱개 행은 번호 하나다. 지형 candidate는 전체 수 뒤에서 시작한다. `RendererGpu`는 같은 순서로 candidate마다 GPU 행을 적는다. 둘 다 행의 후보 수를 `CandidatesOfRow`로 센다.

**index 버퍼.** `InstanceIndices`는 버퍼 하나이고 프레임마다 필요한 크기로 만든다. 상한은 장치의 `texelBufferElements`다. 전에는 상한을 넘은 묶음을 통째로 건너뛰었다. 합쳐진 grass 전체가 사라질 수 있으므로 들어가는 데까지 그리고 자른다. 돌려주는 값은 건너뛴 묶음 수가 아니라 **그리지 못한 인스턴스 수**이고, 렌더러가 Error에 그 수와 상한을 적는다. 여러 page로 나누지 않는다(MRD38). candidate 번호는 28 bit다. 보이는 인스턴스가 그 수를 넘을 수 없다(`render.gpu_scene.max_instances`의 상한이 그 아래다).

펼치기는 먼저 CPU가 한다(원소마다 uint32 하나). 완료 조건에 측정을 둔다: 장면 100만 개, 보이는 인스턴스 26만 개에서 depth, base, velocity, cascade 넷과 HZB candidate 배열까지 **모두 합친** 렌더 스레드 시간. 0.5 ms를 넘으면 RSI4에서 chunk 목록과 bit만 올리고 compute가 펼친다(UE load balancer). compute가 없는 장치는 CPU 길에 남는다.

**velocity.** primitive가 움직였거나, WPO나 pixel animation이 velocity를 쓰면 보이는 인스턴스 모두가 대상이다. 그렇지 않고 바뀐 자리만 있으면 `MovingMask`의 자리만 넣는다. velocity의 화면 크기 하한은 UE처럼 primitive 하나의 경계(합친 경계)로 잰다(`PrimitiveHasVelocityForView`).

**다른 소비자.** 행 하나를 물체 하나로 보는 곳은 모두 정한다. 정하지 않은 곳이 묶음을 원점의 메시 하나로 그리는 일은 없다: 묶음 행의 `GpuRowOf`는 `NoGpuSceneRow`다. 인스턴스를 도는 일은 `ForEachDrawnChunk`(chunk와 그릴 자리의 bit를 준다) 하나로 한다.

| 소비자 | 규칙 |
|---|---|
| 반투명(색, SingleLayerWater, Distortion, TranslucentVelocity, Radia 앞 layer) | 묶음이 정렬 단위다. 인스턴스는 자리 순서로 그린다. 부호가 섞이면 앞면 쪽, 뒤집힌 쪽 순서의 draw 둘이다 |
| wireframe, HitProxy(반투명 포함), MotionVectorOffset, 하늘 pass | 불투명과 같은 chunk 목록 |
| 하늘·반사 capture view | 자기 카메라로 chunk를 판정한다. 거리 제한은 capture 위치로 잰다(낱개 행과 같다) |
| VolumetricFogVoxelize, TranslucencyVolumeMark | 보이는 chunk 목록 |
| 물체별 반투명 그림자, inset 그림자 | 합친 경계로 그림자 하나 |
| 편집 picking | GPU 행 → (장면 인스턴스 id, 자리). `editorPickInstanceIds_`의 행마다의 값에 자리를 더하고, 결과에 `instanceSlot`과 그린 때의 세대를 담는다 |
| 편집 선택 외곽선, custom depth | 묶음이 선택되거나 켜졌으면 보이는 chunk 모두 |
| VCT 복셀화 | chunk마다 page와 겹치는지 보고 겹친 구간만 넣는다. 다시 그릴 영역도 바뀐 chunk의 상자만 표시한다(`VoxelGroupTracker`) |
| path tracing | 인스턴스마다 TLAS 항목 하나. BLAS는 공유 |
| 거리장(`DistanceFieldScene`), Radia(`RadiaScene`) | 인스턴스마다 물체 하나(UE와 같다). 번호를 (행, 자리)로 찾는다(`SceneInstanceMap`). `affectDistanceFieldLighting`이 꺼진 묶음(grass 기본)은 넣지 않는다 |
| Polyte 인스턴스 cull(`PolyteInstanceCull`) | 그릴 인스턴스마다 후보 하나다(가상 그림자는 이어진 인스턴스의 구간, VirtualShadows 14.9절). 정점 셰이더로 버리는 길이 없으므로 이 셰이더가 `InstanceInDrawDistance`를 부른다. candidate 행 번호는 24 bit다(16 Mi). 그래서 묶음 전체의 GPU 행도 그 안이어야 한다(`render.gpu_scene.max_instances` 2 Mi라 지금은 남는다) |
| Polyte 행 나누기(`SplitPolyteRows`, `PolyteViewRows`) | 장면 행을 Polyte로 그릴 수 있는지만 `PolyteRowSource::Draws`가 정한다. GPU 행은 `DrawRows`가 고른 인스턴스마다 넣는다. velocity 표시는 행이 아니라 자리마다다(`MovingMask`) |
| Polyte section 테이블(`PolyteSectionTable`) | 장면 행마다 section 구간 하나를 만들고 GPU 행의 `WorldOffset.w`가 가리킨다. 묶음의 모든 자리가 같은 구간을 나눈다. 자리마다 `WorldOffset.w`에 같은 값을 쓰고, 늘린 자리와 다시 준 자리에도 쓴다 |
| `WorldOffset.x`·`.y`·`.z` | 자리마다 자기 값이다. 묶음 원점 하나를 나누지 않는다 |
| Polyte shading bin, tile | 영향 없음(visibility buffer 뒤의 화면 단위) |
| 스킨, 천 | 해당 없음(정적 메시만) |

**RSI3a — picking, 물체별 반투명 그림자, VCT.**

- **picking.** hit proxy 값은 GPU 행이라 셰이더는 그대로다. "GPU 행 → id" 버퍼의 칸을 둘에서 넷으로 늘린다: (장면 행, generation, 자리, 자리 세대). 묶음이 아닌 행은 뒤의 둘이 0이다(자리 세대는 1부터다). 결과 항목도 이 넷을 담고 섹션 번호가 뒤에 붙는다(형식 5 — 49.4절). 사각형은 (인스턴스, 자리)의 집합이라 같은 인스턴스 id가 자리마다 온다. 받는 쪽은 결과의 `instanceSlots`로 자리를 알고, 세대가 다르면 버린다. 레벨 편집기는 `InstancedStaticMeshComponent::FindInstance`로 그 자리가 아직 같은 인스턴스인지 본다. 아니면 아무것도 고르지 않는다.
- **물체별 반투명 그림자.** 묶음 하나가 합친 경계로 그림자 하나를 갖고, 모든 인스턴스를 그린다. 거리로 버리는 것은 정점 셰이더다. 카메라는 화면 view의 묶음(그림자 묶음 0) 전부이고 `ShadowInstanceDistanceViews`가 고른다. self-shadow를 찾는 식은 GPU 행 하나가 아니라 구간이다: 그림자 테이블 행 8이 `(atlas, 광원 행, GPU 행 수, 첫 GPU 행)`이고 셰이더는 구간 안인지 본다.
- **VCT 복셀화.** 점유와 다시 만들기의 단위가 인스턴스다. 화면 pass의 chunk 상자에는 GPU 판정이 뒤따르지만 VCT에는 없다. 자리 순서가 공간과 무관한 묶음은 chunk 상자가 묶음 전체만 해서, 상자로 점유하면 빈 페이지가 brick을 차지하고 인스턴스 하나만 움직여도 창 전체를 다시 만든다(개정 743).
  - `VoxelPageCounts`(`Renderer/VoxelPageCounts.h`)가 층마다 창 안 페이지에 닿는 상자를 센다. 상자가 들어오거나 나갈 때 그 상자가 닿는 칸만 고치고 dirty나 stale을 표시한다. 바뀐 것이 없는 프레임의 비용은 인스턴스 수와 무관하다. 창이 움직인 단계만 모든 상자를 다시 세고, chunk 상자가 그 창에 닿지 않으면 건너뛴다. `VoxelClipmap`은 층마다의 수(`staticCounts`, `movableCounts`)와 표시(`MarkPages`)를 받는다. 낱개 행은 이 길이 아니라 `VoxelRowTracker`와 clipmap의 행 목록을 쓴다(36.7.3절, 개정 906).
  - `VoxelGroupTracker`는 묶음의 자리마다 world 상자(primitive 원점 기준 float, 24 byte, 최대 WPO 변위를 더한 값)를, chunk마다 모양 해시(점유 bit와 local 행렬)와 값 해시(random과 custom data)를 기억한다. 행 전체 값(primitive 행렬, 메시와 그 상자, section, 층, WPO 여유)이 바뀌면 모든 자리의 옛 상자와 새 상자가 대상이다. primitive의 움직임은 가장 세밀한 voxel의 4분의 1(`VoxelRowMoveThreshold`)을 넘을 때만 넣는다. 묶음 안에서 바뀐 인스턴스에는 문턱이 없다: 자리의 변환은 게임이 명시적으로 고친 값이고, 다시 만드는 것은 그 인스턴스가 닿는 페이지뿐이다. 문턱보다 작게 움직인 낱개 메시는 옛 voxel을 유지하므로, 그동안 두 방식의 voxel은 다르다(장면 IG의 voxel run은 문턱보다 크게 움직인다 — 개정 908). 갱신만 왔으면 `ChangedSlots`의 chunk만 해시를 다시 구하고, 다른 chunk에서 바뀐 자리만 고친다. 한 프레임이라도 건너뛰었으면 바뀐 자리를 모르므로 해시가 다른 chunk의 모든 자리를 고친다.
  - 모양은 그대로이고 random, custom data, 머티리얼만 바뀐 자리는 stale로 표시한다. opacity는 그대로이고 재질 voxel만 달라지기 때문이다. 머티리얼을 바꾸면 `DirtyFrame`이 오르지 않으므로 행 전체 값은 프레임마다 비교한다. 머티리얼 값만 바뀐 것은 낱개 행처럼 `VoxelRowMaterialInterval` 프레임에 한 번까지다.
  - 갱신할 페이지는 36.7.3절의 순서(기다린 시간과 비용)로 고른다. clipmap에는 stale 단계가 따로 없으므로 stale 표시도 dirty로 둔다(개정 906).
  - 너무 빨라 voxel이 따라가지 못하는 묶음은 낱개 행과 같은 규칙(`VoxelRowMotion` — 36.8절)으로 통째로 뺀다. 재는 상자는 묶음의 합친 local 상자다.
  - page마다 상자가 닿는 자리를 `VisibleInstances`로 만든다(`VisibleInstanceChunk::slots`). 불투명도와 재질 voxel이 이 목록을 같이 쓴다. 인스턴스가 64개 이하이고 메시에 삼각형 묶음이 있으면 인스턴스마다 겹치는 묶음만 그린다(36.7.2절). 많으면 고르는 비용이 더 크므로 section마다 dispatch 하나가 그 page의 인스턴스를 모두 그린다. 인스턴스마다의 행렬은 버퍼(`voxelInstances`)로 준다.
  - 재질 voxel의 인스턴스 목록 상한은 view pass와 같다(`Renderer::MaxInstanceIndices`). 앞선 page들이 목록을 다 써서 인스턴스가 빠진 page는 dirty로 남긴다. 혼자서도 상한을 넘는 page는 다시 만들어도 같으므로 Warning만 낸다.
  - GPU 행을 기다리는 행(묶음은 구간이 자리 수보다 짧은 행)은 재질 voxel에서 빠진다. 그 행을 적어 두고, 행을 받은 프레임에 그 행이 닿는 page를 한 번 다시 만든다. 기다리는 동안 page를 되풀이해 만들지 않는다. 낱개 행도 같다.
  - 할당이나 그래프 실패로 중간에 그만둔 프레임이 있으면 다음 프레임에 clipmap과 atlas를 처음부터 만든다. 고른 page를 만들지 못한 채 잃지 않게 하려는 것이다.
  - `RenderInstanceNoDistanceField`나 `RenderInstanceNoDynamicIndirect`인 행은 넣지 않는다(낱개도). 거리장과 Radia 장면의 규칙과 같다(MRD42).
- **`MeshPass` 시험.** 시험이 `MeshPass`마다 어떤 규칙으로 묶음을 그리는지 `switch`로 적는다(`default`가 없어 새 값을 더하면 컴파일되지 않는다). 화면 pass는 묶음의 모든 인스턴스가 묶음에 들어가는지 확인한다.

**RSI3b — 거리장과 Radia.** 인스턴스마다 물체 하나다(MRD44).

- **같이 쓰는 것.**
  - `SceneInstance {row, slot}`(`Renderer/SceneInstance.h`): 장면 행과 자리의 짝이다. 낱개 행의 자리는 0이다. world 행렬(`InstanceWorldMatrix`), world 상자(메시 상자 + WPO 여유), 거울 여부, GPU 행을 구하는 함수가 함께 있다. 낱개 행이면 `RenderScene`과 `GpuScene`의 값 그대로다.
  - `SceneInstanceMap`(`Renderer/SceneInstanceMap.h`): (행, 자리) → 번호 테이블이다. 자리가 하나인 행은 값을 행 칸에 바로 두고, 여럿인 행은 `ElementRangeAllocator`가 준 구간을 쓴다. 낱개 물체만 있는 장면의 비용은 그대로다.
- **어느 자리를 다시 보는가.** 변경 행이 묶음이면 `AllChanged`일 때 모든 자리, 아니면 `ChangedSlots`만 본다. 행 전체 값(행렬, 플래그, 메시, 머티리얼 구성)은 모두 `AllChanged`로 온다(55.3절). 처음 보는 행은 모든 자리다. 두 장면 모두 적용 하나를 놓치면 전체를 다시 훑으므로 건너뛴 프레임은 따로 다루지 않는다.
- **거리장(`DistanceFieldScene`).**
  - 넣는 조건의 배율 하한과 반지름 상한(37.5b절 3.2)은 인스턴스마다 본다. 나머지(플래그, 머티리얼)는 행의 값이다. UE는 인스턴스가 둘 이상이면 반지름을 보지 않는다. 여기서는 같은 인스턴스를 낱개 메시로 놓은 것과 결과가 같도록 본다.
  - 그리기 거리는 행의 값이다(UE `PrimitiveBounds`). 인스턴스의 끝 거리(`endDrawDistance`)는 쓰지 않는다. 멀리서 사라진 풀의 그림자를 막으려면 `affectDistanceFieldLighting`을 끈다(grass 기본).
  - 묶음의 GPU 행 구간이 옮겨지거나 없어지면(자리가 늘어남, GPU Scene이 가득 참) 그 묶음의 모든 자리를 다시 잇는다. 행마다 마지막 구간을 기억해 안다. 같은 적용에 지우고 다시 쓴 행도 목록에 한 번만 있다. GPU 행을 기다리는 낱개 행은 따로 적어 두고 받는 프레임에 잇는다.
  - GPU 행이 달라진 객체의 자리는 바뀐 자리(`ModifiedStaticBounds`)로도 낸다. 전역 거리장의 object grid 칸이 GPU 행을 담고 있어, 다시 합치지 않으면 옛 행의 카드와 재질을 읽는다.
  - 물체 수 상한은 2^24개다(object grid 칸이 담는 수 — UE `MAX_INSTANCE_ID`와 같은 규칙). 넘은 인스턴스는 빠지고 Warning을 한 번 낸다.
- **Radia(`RadiaScene`).**
  - 카드 묶음(`RadiaMeshCards`)이 `instance`(`SceneInstance`)를 갖는다. 크기와 거울 판정은 인스턴스마다다. 직각 판정도 그렇지만, 인스턴스의 축은 GPU Scene에 올릴 때 직각이 되므로(55.4절) 묶음의 기울어진 자리도 카드를 갖는다. random, custom data, 세대가 바뀐 인스턴스는 카드를 다시 찍는다(머티리얼이 읽을 수 있다).
  - 카드를 놓을 후보를 고를 때 묶음은 세 단계로 거른다: 행의 상자, chunk 상자, 인스턴스 상자. 카드 거리 밖의 묶음은 인스턴스를 보지 않는다(UE의 primitive → instance 두 단계). 이미 놓은 카드는 후보와 따로 카드 묶음 번호 순서로 돌며 뺄 것과 해상도를 정한다. 후보 수가 아니라 놓은 수에 비례한다.
  - 카드 capture는 인스턴스 하나만 그린다. `VisibleInstanceChunk`에 그릴 자리의 bit(`slots`, 기본값은 모두)를 더하고, 한 자리만 켠 목록을 `AppendInstanceBatches`에 준다. 후보 번호는 이 bit와 무관하다.
  - GPU 행 → 카드 묶음 테이블은 지금처럼 프레임마다 견주므로 구간이 옮겨져도 맞다.
- **Polyte 카드 capture**는 RSI3c가 잇는다.

**RSI3c — Polyte.** Polyte의 culling은 GPU 행만 보므로, 묶음은 그릴 인스턴스마다 후보 하나가 된다(PYD42).

- **그릴 수 있는가.** 판정은 장면 행마다 한 번이다(`PolyteRowSource::Draws`). 묶음은 메시와 머티리얼이 하나이므로 답도 하나다. 후보의 행 번호는 24 bit라서 묶음의 GPU 행 구간 전체가 그 안이어야 한다. 벗어나면 묶음 전체를 대체 메시로 그린다.
- **GPU Scene.** 묶음의 모든 자리가 같은 Polyte 메시 행과 같은 section 구간을 가리킨다. Masked 플래그도 자리마다 쓴다. 메시, 머티리얼 구성, section 구간이 바뀌면 모든 자리를 다시 올린다.
- **후보.** 화면(`PolyteViewRows`), custom depth·집기·선택(`PolyteListRows`), 그림자(`ShadowCasterLists`)가 모두 `DrawRows`로 자리를 돈다. chunk 판정이 고른 자리만 들고, 그런 자리가 없는 묶음은 아무것도 넣지 않는다. velocity 표시와 그림자의 정적·움직임 몫은 자리마다다. 후보는 word 둘이고 CPU가 view마다 올린다. 보이는 인스턴스 10만 개면 view마다 0.8 MB다. RSI4에서 잰다.
- **그리기 거리.** `PolyteInstanceCull`이 정점 셰이더와 같은 식, 같은 묶음 값으로 판정한다. 여유를 두지 않는다: Polyte에서는 이 판정이 화면을 정한다(MRD37의 정점 셰이더 자리). 뺀 인스턴스는 보류 목록에도 넣지 않는다. "늘 보임"도 거리는 본다.
- **거리를 재는 카메라.** culling view가 자기 카메라 목록을 갖는다(최대 4 — MRD47). 화면 view는 자기 카메라 하나, 그림자는 그것을 보는 화면 view들(`ShadowInstanceDistanceViews`), Radia 카드는 없음이다. 목록이 비면 자르지 않는다. 여럿이면 하나라도 안이면 그린다.
- **Radia 카드.** 카드의 주인 인스턴스 하나만 후보로 넣는다.
- **Fallback 시각화.** 보통 메시로 그린 묶음은 보이는 인스턴스마다 상자를 그리고, 이유의 수도 인스턴스로 센다.
- **셰이딩.** `Polyte` 정점 입력이 `MATERIAL_SUPPLY_INSTANCE_GROUP`을 켜므로 custom data, random, fade, primitive 값은 보통 메시의 묶음과 같은 공급을 지난다(55.4절).

종류를 직접 비교하는 곳도 함께 고친다: `GpuScene.cpp`, `RenderScene.cpp`의 행 검사, `RendererShadows.cpp`의 `ShadowCasterOftenMoving`(정적 메시가 아니면 모두 움직이는 것으로 본다), `DistanceFieldScene.cpp`, `RadiaScene.cpp`. `MeshPass`의 모든 값이 위 테이블의 한 줄에 드는지를 시험이 본다(새 pass를 더하면 실패한다).

### 55.6 LOD(RSI5)

정적 메시는 게임 쪽 렌더 장면이 화면 크기로 LOD를 골라 인스턴스 하나에 메시 하나만 보낸다([EngineRuntime 30.9절](../EngineRuntime/30-MeshComponents.ko.md)). 묶음은 한 행에 가까운 인스턴스와 먼 인스턴스가 함께 있으므로 그렇게 할 수 없다. 묶음의 LOD는 렌더러가 카메라마다 인스턴스마다 고른다.

**UE 5.8 근거.**

- `bUseGpuLodSelection`이 켜진 ISM은 CPU가 묶음 경계 안에서 나올 수 있는 LOD의 범위를 구해(`ComputeLODForMeshes`의 인스턴스 반지름 판 — `SceneManagement.cpp:1168–1193`) 범위의 LOD마다 그리기를 내고, GPU가 인스턴스마다 자기 화면 크기에 맞는 LOD만 남긴다(`BuildInstanceDrawCommands.usf`의 `Cull.ScreenSize`, `NaniteCullingCommon.ush:558–`). 끄면 묶음 전체의 경계로 LOD 하나를 고른다.
- 문턱의 배율은 `r.StaticMeshLODDistanceScale × (1 ÷ InstanceLODDistanceScale)`이고(`StaticMeshSceneProxy.cpp:2883`, `InstancedStaticMesh.cpp:1791–1794`) view의 `LODDistanceFactor`도 곱한다(`SceneVisibility.cpp:1250`). `InstanceLODDistanceScale`이 0 이하면 1로 본다.
- 그림자는 그 그림자를 쓰는 화면 view의 화면 크기로 고른다(`CalcAndUpdateLODToRender` — `ShadowSetup.cpp:1822–1870`). UE는 여기에 그림자 LOD 배율과 먼 cascade의 단계 더하기를 더 두는데, 낱개 정적 메시가 갖지 않은 값이라 묶음에도 두지 않는다.

**LOD 목록.** 게임은 묶음 메시의 LOD를 최소 LOD부터 마지막까지 모두 올리고, 인스턴스마다 목록으로 보낸다. 가상 텍스처에 그리는 물체가 이미 쓰는 길이다([VirtualTexture 6.2.1절](../VirtualTexture/06-PageRendering.ko.md)). 두 쓰임이 목록 하나를 나눠 쓴다.

| 전 | 뒤 |
|---|---|
| `RenderVirtualTextureLod(s)`, `RenderMaxVirtualTextureLods`, `RenderVirtualTextureLods.h` | `RenderInstanceLod(s)`, `RenderMaxInstanceLods`, `RenderInstanceLods.h` |
| `SceneChangeList::virtualTextureLods` | `SceneChangeList::instanceLods` |
| `VirtualTexturePrimitives`의 `VirtualTextureLod`, `SetLods`, `Lods`, `LodMaterials` | `SceneInstanceLods`(렌더 장면이 갖는 행별 목록) |
| `RenderScene`의 `Apply`·`Release`·`TouchVirtualTextureLods` | `ApplyInstanceLods`, `ReleaseInstanceLods`, `ApplyLodMaterialChanges` |
| `VirtualTextureLodLists`, `VirtualTextureLodSource`, 로그 분류 `LogVirtualTextureLods` | `InstanceLodLists`, `InstanceLodSource`, `LogInstanceLods` |
| `RenderSceneSubsystem`의 `…VirtualTextureLods…` 함수와 칸 | `…InstanceLods…` |

지형의 `TerrainVirtualTextureLods…`와 `virtualTextureLodBias`는 다른 것이라 그대로다.

- `RenderInstanceLod`에 `screenSize`를 더한다. 이 LOD를 쓰기 시작하는 화면 크기(경계 구의 지름 ÷ 화면의 짧은 변)이고 배율을 곱하지 않은 값이다. 유한하지 않거나 음수면 계약 위반이다. LOD 번호는 `RenderMaxInstanceLods`보다 작아야 한다.
- 목록을 받는 행은 가상 텍스처에 그리는 행과 인스턴스 묶음 행이다. 둘 다인 행은 목록 하나를 두 곳이 쓴다. 그래서 저장 자리는 가상 텍스처의 표가 아니라 `SceneInstanceLods`다.
- 묶음은 LOD를 고르는 컴포넌트만 목록을 보낸다: LOD가 둘 이상이고, 고정 LOD가 아니고, Polyte가 없고, 실행 중 만든 메시가 아니다.
- 행의 메시는 지금처럼 컴포넌트가 정한 LOD(최소 LOD)다. **목록의 첫 LOD가 행의 메시와 같을 때만 LOD를 고른다.** 다르면(메시가 바뀌는 중이다) 모든 인스턴스를 행의 메시로 그린다. 최소 LOD를 올리지 못한 컴포넌트는 행이 없어 아무것도 그리지 않는다(ERD246).
- **메시 교체(개정 918).** 행을 유지한 채 메시를 바꾸면(`meshUpdates` — 53.14절) 그 자리에서 목록을 새 메시와 다시 맞춘다. 첫 LOD가 새 메시가 아니면 모든 인스턴스를 새 메시로 그리고, 목록은 남겨 둔다. 새 목록은 교체와 같은 packet에 싣는다. 나눠 보내면 그 사이 모든 인스턴스를 한 LOD로 그린다. 새 메시를 준비하는 동안 옛 프리미티브는 새 목록을 만들기만 하고 보내지 않는다. 행은 앞 목록으로 계속 그린다(개정 919). 새 목록이 아직 다 정해지지 않았으면 메시부터 바꾸고 목록은 나중에 보낸다. 행에 있는 목록과 그 판 번호는 옛 프리미티브가 안다. 새 프리미티브는 교체가 받아들여질 때 그것을 이어받고, 같은 목록이면 다시 보내지 않는다.
- **나눠 도착한다.** 묶음은 첫 LOD가 준비되면 준비된 LOD만으로 목록을 보내고, 더 준비될 때마다 다시 보낸다. 아직 없는 LOD의 거리는 한 단계 자세한 LOD로 그린다. 올리지 못한 LOD도 같다(MRD60). Warning은 올리지 못한 때에만 낸다. 가상 텍스처에도 그리는 묶음은 지금처럼 목록이 모두 정해진 뒤에 한 번 보낸다. 페이지를 LOD가 늘 때마다 다시 그리지 않기 위해서다. 같은 장면 인스턴스에 이미 보낸 목록을 다른 목록으로 바꿀 때도(실패했던 머티리얼이 살아났다) 새 목록이 모두 정해진 뒤에 바꾼다. 그리던 거친 LOD가 잠깐 사라지지 않는다.
- 화면 크기는 목록에 있는 LOD의 것만 본다.
- **텍스처 스트리밍.** 목록의 머티리얼은 크기를 재는 사용자(`MaterialUserKind::Measured`)로 잡고, 컴포넌트의 텍스처 사용 기록([TextureStreaming 5.7.4절](../TextureStreaming/05-MipTransfer.ko.md))에 모든 LOD의 섹션을 더한다. 재지 않는 사용자로 잡으면 묶음 하나가 그 머티리얼의 텍스처를 모두 전체 상주로 만든다. 거리는 모든 LOD가 묶음 경계까지의 거리를 함께 쓴다. 먼 LOD만 쓰는 텍스처는 필요보다 클 수 있지만 모자라지는 않는다(MRD64). 머티리얼을 잡은 LOD부터 적으므로 그 LOD를 보내기 전에 mip을 올리기 시작한다. 다른 목록으로 바꾸는 동안에는 보낸 목록과 새 목록을 모두 적는다. 묶음이 아닌 물체의 목록은 화면에 그리지 않으므로 이 기록에 넣지 않는다(개정 919). 가상 텍스처에도 그리는 묶음은 준비된 모든 LOD를 페이지의 기록에 따로 더한다. 그 크기는 카메라가 아니라 볼륨의 texel이 정한다([TextureStreaming 5.10.6절](../TextureStreaming/05d-BudgetEnforcement.ko.md)).

**목록을 바꾸면 모양이 바뀐다.** 목록을 받거나 지우면 행의 `ShapeFrame`이 오른다. 정적 그림자 캐시가 옛 LOD의 깊이를 남기지 않게 한다(순번은 같고 메시가 달라질 수 있다 — `[0, 2]` → `[0, 1, 2]`). 합친 값(아래)이 바뀌었으면 GPU 항목도 다시 올린다.

**묶음 값.** `RenderInstanceGroupValues`에 둘을 더한다. 값만 바뀌면 값만 다시 보낸다.

| 칸 | 뜻 |
|---|---|
| `lodSelection` | `Fixed`: 행의 메시로 그린다(기본 — 목록이 없는 묶음). `Group`: 묶음 전체의 경계로 카메라마다 LOD 하나를 고른다(`useGpuLodSelection`이 거짓). `Instance`: 인스턴스마다 고른다 |
| `lodScreenScale` | 문턱에 곱하는 배율이다. `render.static_mesh.lod_distance_scale` × (`instanceLodDistanceScale` > 0이면 1 ÷ 그 값, 아니면 1). 0 이상의 유한한 값이다 |

`render.force_lod`가 0 이상이거나 LOD를 고정한 컴포넌트는 `Fixed`다. 두 CVar나 컴포넌트의 고정·최소 LOD가 바뀌면 묶음 값을 다시 보낸다. 고정한 LOD가 행의 메시와 같으면 행은 다시 만들지 않으므로 값만으로 방식이 바뀐다.

**선택식**(`InstanceLodRule.h`). 화면 반지름의 제곱은 정적 메시와 같은 식이다: (배율 × 구 반지름)² ÷ max(1, 거리²). 배율은 `max(M00, M11) ÷ 2`이고 직교 투영은 거리를 보지 않는다. 문턱은 `(screenSize × lodScreenScale × view의 lodDistanceFactor ÷ 2)²`다. 문턱이 화면 반지름의 제곱보다 큰 LOD 가운데 가장 거친 것이다. 없으면 첫 LOD다. 카메라가 여럿이면(local 그림자) 가장 자세한 것이다. 카메라가 없으면 첫 LOD다.

- **구.** 그리는 행렬(`InstanceWorldMatrix`)로 옮긴 메시 경계 구다. 컴포넌트의 `boundsScale`이 1이면 같은 자리에 놓은 낱개 정적 메시와 같은 거리에서 LOD가 바뀐다. UE의 GPU 판정은 상자의 반 대각선을 반지름으로 쓰는데(`NaniteCullingCommon.ush:569`), GPU Scene에 구 반지름이 없어서이고 UE 주석도 구 반지름이 더 맞는다고 적었다(`InstancedStaticMesh.cpp:1796–1801`).
- **chunk 먼저.** 카메라가 정해지면 LOD는 `반지름² ÷ max(1, 거리²)`에 대해 단조다(문턱이 LOD 순으로 줄지 않는 메시도 그렇다. 화면 크기가 줄면 문턱이 더 큰 LOD는 늘기만 한다). chunk마다 (가장 큰 반지름, 상자까지 가장 가까운 거리)와 (가장 작은 반지름, 가장 먼 거리)로 두 번 고른다. 같으면 chunk 전체가 그 LOD다. 다르면 자리마다 고른다. 자리 순서가 공간 순서인 묶음(grass)은 LOD 경계에 걸친 chunk만 자리마다 본다. 순서가 흩어진 묶음은 대부분의 chunk를 자리마다 보지만 답은 같다.
- `InstanceChunk`에 `smallestRadius`를 더한다. 상자는 바깥으로 올림하고 이 값은 안으로 내린다. 묶음은 자리마다의 구(world 축, primitive 원점 상대, float 넷)를 갖는다. `lodSelection`이 `Instance`인 묶음만 갖고, chunk 상자를 구할 때 함께 구한다. `Instance`로 바뀌면 모든 chunk를 다시 구하고, 벗어나면 돌려준다. 자리마다 16 byte다(65536개면 1 MB).

**판정표**(`InstanceLodSelection`). 카메라 집합 하나가 표 하나를 갖는다. LOD를 고르는 장면의 모든 묶음을, 보이는가와 무관하게 chunk마다 판정한다. 화면 밖의 묶음도 그림자를 드리우기 때문이다.

| 표 | 쓰는 쪽 |
|---|---|
| view마다 하나 | 그 view의 모든 화면 pass, 그 view의 cascade |
| 그림자 묶음마다 하나 | 그 묶음의 local, 물체별 그림자. view가 하나인 묶음은 그 view의 표를 그대로 쓴다 |

- 표는 묶음마다 chunk의 LOD(byte)와, 섞인 chunk의 LOD별 자리 bit(uint64 여덟), 쓰는 LOD의 bit, 고른 결과의 해시를 갖는다. 병렬로 채운다.
- 보이는 chunk의 목록(`VisibleInstances`)은 바뀌지 않는다. `DrawRows`가 표의 주소를 함께 갖고, `RowInstances`가 LOD 하나를 받아 그 LOD의 자리만 남긴다. chunk마다 항목 하나라는 규칙이 그대로라 후보 번호도 바뀌지 않는다.
- 표를 주지 않은 소비자(`VoxelSun`, VCT, Radia 카드)는 첫 LOD의 항목으로 모든 자리를 그린다.
- 같은 그림자 묶음의 view가 넷을 넘어도 LOD는 모든 view로 고른다. 넷은 거리로 버리는 GPU 목록의 상한이다.

**그리기 항목.** 행은 LOD마다 `RowSections`를 갖는다. 첫 LOD는 행 자신의 것이고 나머지는 목록에서 만든다. `RenderScene::DrawItems(행)`은 지금처럼 첫 LOD만 준다. 다른 LOD는 `LodDrawItems(행, 순번)`으로만 얻으므로 LOD를 모르는 소비자가 두 LOD를 겹쳐 그리는 일이 없다. `AppendInstanceBatches`와 `AppendTranslucentBatches`는 표가 말한 LOD마다 그 LOD의 항목을 그 LOD의 자리로 묶는다. 묶음 항목(`BatchEntry`)은 LOD 순번을 갖고, 컬 방향별 인스턴스 수는 (행, LOD)마다 한 번만 센다. 반투명 정렬은 물체 하나로 하고 같은 물체 안에서는 LOD 순이다.

- **합치는 값.** 래스터가 읽는 행 하나의 값은 모든 LOD를 합쳐 정한다: 켜진 WPO가 있는가, 최대 변위, 변위(displacement) 길이, 화소 애니메이션. 합치지 않으면 먼 LOD의 머티리얼이 미는 정점이 chunk 상자 밖으로 나가 사라진다.
- **첫 LOD만 보는 값.** 거리장, Polyte, 광선 장면, voxel의 구성은 첫 LOD만 그린다. 켜진 WPO와 최대 변위도 이쪽에는 첫 LOD의 것을 준다(`FirstLodWorldOffsetActive`, `FirstLodWorldOffsetExtent`). 먼 LOD의 WPO 때문에 광선 장면이 묶음을 매 프레임 다시 만들거나 voxel이 묶음을 움직이는 물체로 보지 않게 한다.
- **머티리얼.** 머티리얼이 바뀌면 그 머티리얼을 쓰는 LOD의 항목을 다시 만들고 행의 `MaterialRevision`을 올린다. 깊이가 머티리얼을 읽는가(`DepthUsesMaterial`)도 모든 LOD를 본다. 대기, 기본 머티리얼 부족, 하늘 섹션의 수는 모든 LOD를 세고, 목록을 바꾸거나 행을 지울 때 함께 뺀다.
- **섹션 상태.** 편집 화면이 섹션을 숨기거나 외곽선에서 뺀 행(49.10절)은 LOD를 고르지 않는다. 섹션 번호가 LOD마다 다르다. 메시가 끈 섹션은 LOD마다 자기 메시의 값을 따른다.
- **picking.** 결과에 섹션과 함께 LOD를 싣는다(49.10절 1, 2, 5, 6). 목록이 없는 물체는 LOD 없음이다.

**누가 어떤 LOD를 쓰는가.**

| 소비자 | LOD |
|---|---|
| 화면의 모든 pass(depth, base, velocity, 반투명, 물, custom depth, HitProxy, 외곽선, wireframe, 볼륨 안개, 앞층 반사) | 그 view의 표 하나. pass마다 다시 고르지 않는다. depth와 base의 모양이 달라지면 화소가 사라진다 |
| 하늘과 반사 capture view | 자기 카메라의 표 |
| cascade 그림자 | 그 cascade의 화면 view의 표 |
| local, 물체별 그림자(반투명 그림자 포함) | 그림자 묶음의 표. 물체별 반투명 그림자를 만들지는 표가 쓰는 LOD 가운데 투명 섹션이 있는가로 정한다 |
| `VoxelSun`, VCT, 거리장, Radia, 광선 장면, 경로 추적 | 첫 LOD. 화면 카메라와 무관하거나 물체마다 자료 하나를 갖는다 |
| 간접 메시를 받은 행의 Radia 카드와 VCT의 voxel화 | 간접 메시(53.14.7절). LOD 목록을 보지 않는다. `AppendInstanceBatches`는 간접 메시를 묶을 때 판정표를 받지 않는다 |
| 가상 텍스처의 페이지 | 목록에서 자기 규칙으로(VirtualTexture 6.2절) |

**그림자 캐시.** 캐시에 담는 정적 묶음의 서명(`ShadowStaticCaster`)에 표의 해시를 더한다. 그것만으로는 카메라가 걷는 동안 거의 매 프레임 어떤 chunk의 LOD가 바뀌어 캐시 전체를 매 프레임 다시 그린다. 그래서 LOD가 바뀐 묶음은 `InstanceLodSettleFrames`(16) 프레임 동안 움직이는 caster다. 캐시 밖에서 그 묶음만 매 프레임 그리고, 16 프레임 동안 바뀌지 않으면 정적 몫으로 돌아와 캐시를 한 번 다시 그린다. 표는 묶음마다 마지막 해시와 바뀐 프레임을 프레임 사이에 갖는다. 표의 카메라 집합이 달라졌거나 처음 보는 묶음은 방금 바뀐 것이다. 이 값은 어디에 그릴지만 정하고 그림은 어느 쪽이든 같다. 거리 제한이 있는 묶음(grass)은 지금처럼 늘 움직이는 caster다.

**velocity.** LOD가 바뀐 프레임에는 새 LOD의 정점을 이전 변환으로 옮긴다. 정점마다 같은 물체의 움직임이므로 값이 맞는다. 행을 바꾸지 않아서 낱개 메시의 LOD 교체가 잃는 것(30.9.5절 — 거리장, 카드, 이전 변환)이 묶음에는 없다.

**하지 않는 것.** dither 전환(정적 메시와 같이 한 프레임에 바뀐다 — ERD243). GPU에서 고르기: compute와 indirect가 없는 장치도 같은 그림이어야 하고(27장), CPU가 고르면 LOD마다 자리 수를 미리 알아 빈 그리기를 내지 않는다. RSI4의 측정이 넘으면 chunk 목록을 펼치는 일과 함께 GPU로 옮긴다.

**알려진 한계.** 광선 추적 그림자와 반사는 첫 LOD의 모양과 만난다. 화면이 거친 LOD를 그리는 자리에서는 표면과 광선 장면이 어긋나 자기 그림자가 생길 수 있다.

### 55.7 grass map 그리기(TNR10)

17.3절 TNR10의 설계다. 지형 component의 머티리얼에서 `GrassWeight` 출력을 읽어 CPU로 돌려준다(UE `FLandscapeGrassWeightExporter_RenderThread`). 부르는 쪽은 지형 에디터의 `TerrainGrassMapRenderer`다([Terrain 6.8절](../Terrain/06-Grass.ko.md)).

- **요청.** `RendererFramePacket::terrainGrassMaps`는 `RenderTerrainGrassMapRequest { request, terrain, weightCount, readsPhysicalMaterial }`의 목록이다(`RenderData/RenderTerrainGrassMap.h`). `request`는 부르는 쪽이 정하는 32 bit 번호다. 요청 하나에 결과가 꼭 하나 온다: `ReadbackReady` 통지의 tag가 `[0x4752 | 오류 16 bit | request 32 bit]`다. 오류가 0이면 blob이 그림이고, 아니면 blob은 비어 있다. 통지 자체의 오류(장치 손실)도 실패다.
- **그림.** 출력 텍스처는 RGBA8Unorm, 높이는 component 정점 수(`componentSizeQuads + 1`), 너비는 정점 수 × 장 수다. 장 0은 높이 상위 byte(R), 하위 byte(G), weight 1(B), weight 0(A)이다. 장 k는 weight 4k−2부터 넷이다. 장 수 = 1 + ceil(max(0, weight 수 − 2) ÷ 4)다. weight 수는 0–32다. 0이면 높이만 있다. `readsPhysicalMaterial`이면 뒤에 한 장이 더 있고 R이 물리 머티리얼 번호다: 가장 큰 `PhysicalMaterial` 출력의 번호 + 1이고, 같으면 앞의 것, 모두 0 이하면 0이다. `DecodeTerrainGrassMap`이 높이, weight 평면, 번호로 푼다. 번호는 픽셀 셰이더가 정수 ÷ 255로 써서 그대로 돌아온다.
- **정점.** LOD 0 고정 격자를 쓴다(`TERRAIN_VERTEX_FULL_DETAIL` — LOD 블록을 읽지 않는다). 정점마다 자기 픽셀 하나를 덮는 삼각형을 정점 버퍼 없이 그린다: vertex id ÷ 3이 격자 정점이고, 세 꼭짓점은 clip 위치만 다르고 보간 값이 모두 같다. 장 하나가 인스턴스 하나다. 미분이 0이라 텍스처는 mip 0을 읽는다(UE의 점 그리기와 같은 값). 점 topology는 쓰지 않는다(GL ES와 Metal의 점 크기 규칙이 다르다).
- **높이.** 정점의 local z에 WPO의 local z를 더해 `round(z × 128) + 32768`로 만들고 0–65535로 자른다(UE `LandscapeGrassWeight.usf`).
- **머티리얼이 보는 값.** world 위치, 지형 좌표, 법선, vertex color는 옮기기 전 격자 정점의 값이다(UE `PositionPreOffset`). View는 component 원점에서 똑바로 내려다보는 직교 view이고 시간은 0이다(UE와 같다). 카메라나 시간에 기대는 weight는 저장할 수 있는 값이 아니므로 `CheckGrassOutput`이 Warning을 낸다.
- **셰이더.** `TerrainGrassPass.rsf`의 `TerrainGrassVertex`와 `TerrainGrassPixel`이다. `Terrain` 정점 입력이 있고 `GrassWeight` 출력, `PhysicalMaterial` 출력, World Position Offset 가운데 하나라도 있는 머티리얼에만 컴파일한다(`MaterialShaderTraits::usesTerrainGrass`). `MeshPass`에는 값을 더하지 않는다: 이 그림은 그리기 목록에 들어가지 않고 정렬이나 묶음도 없다.
- **자리.** 장면 자원을 올린 뒤, view pass 앞이다. view가 없는 장면도 그린다. 화면 밖이거나 숨은 component도 행이 있으면 그린다.
- **준비.** 행의 지형 레코드, heightmap, LOD 0 머티리얼의 셰이더와 텍스처가 모두 준비돼야 그린다. 엔진 기본 머티리얼이나 검정 heightmap으로 대신 그리지 않는다. 아직 준비되지 않았으면 `NotReady`다. 머티리얼의 텍스처는 모든 mip이 상주해야 한다. 이 pass는 화면 미분이 없어 가장 큰 mip을 읽으므로, 덜 올라온 텍스처로 그리면 뭉갠 값이 정상 키로 저장된다. 그래서 요청을 확인할 때마다 장면 연결이 그 텍스처들의 전체 mip을 요구하고(`RenderSceneConnection::RequireLatestMaterial`), 다 올 때까지 `NotReady`다. 요구는 마지막 요청 뒤 120프레임이 지나면 푼다. 끝까지 올리지 못한 텍스처는 `DependencyFailed`다(`MissingMips::Fail`). 저장되는 값이라 있는 mip으로 대신하지 않는다.
- **낡은 값.** 렌더러는 packet이 담은 상태로 그린다. 그 상태가 요청한 데이터와 머티리얼의 것인지는 게임 쪽이 판정한다: World 쪽(`RenderSceneSubsystem`)은 요청을 받을 때 값, 텍스처 갱신, 머티리얼 에셋(`MaterialRenderInfo::revision` — 텍스처의 새 버전으로 칸만 바뀌어도 오른다), 런타임 머티리얼 값의 번호를 적어 두고, packet을 만들 때 다시 본다. 하나라도 바뀌었거나 아직 렌더러로 가지 않았으면 요청을 싣지 않고 바로 `NotReady`로 끝낸다. 머티리얼은 새 버전을 읽는 중이거나 읽지 못했으면 최신이 아니다(`MaterialRenderInfo::refreshPending`). 화면은 텍스처를 읽는 동안 앞 텍스처로 그리므로 텍스처도 따로 본다(`RequireLatestMaterial`): 읽거나 올리는 중이면 `NotReady`, 실패했거나 새 버전이 실패해 옛 버전이 남았거나 셰이더가 읽지 못하는 차원이면 `DependencyFailed`다. CPU 전용 텍스처는 원래 빈 칸으로 그리므로 그대로 받는다. packet은 순서대로 적용되므로 실은 뒤에는 다시 비교하지 않는다: 그림은 언제나 요청할 때의 데이터다. 옛 텍스처로 그린 값이 새 키로 저장되지 않는다.
- **결과 하나.** 요청마다 결과가 꼭 하나 나온다. 연결이 끝나거나 통지를 잃으면(통지 목록 할당 실패) 기다리던 요청을 `NotReady`로 끝낸다. lane이 결과를 보관하지 못해도 오류를 실은 통지는 보낸다(`RenderLane::PostReadbackResult`). pass가 실행되다 바인딩에 실패하면 지운 그림을 주지 않고 `DependencyFailed`다. 취소한 요청의 결과는 버린다.
- **실패.** component 행이 없으면 `NotFound`, 지형 자료가 장치 상한을 넘으면 `CapacityExceeded`, 읽기가 끝난 머티리얼에 이 pass가 읽을 것이 하나도 없으면(`usesTerrainGrass`가 거짓) `Unsupported`, 읽을 것은 있는데 셰이더가 없거나(옛 쿠킹) 머티리얼이 그릴 수 없는 것이면 `DependencyFailed`, 그 밖의 장치 오류는 그 오류다.

### 55.8 단계와 시험

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| RSI1 | RenderData 형식, `RenderInstanceGroup`, 구간 할당기, GPU Scene 행과 버퍼 늘리기 | 장치 없는 시험 1–3 |
| RSI2 | a: chunk 판정, chunk 목록 입력 묶음, candidate, 주 view·그림자·velocity. b: 묶음 테이블 바인딩, 머티리얼 공급, 거리로 버리기, HZB. c: 장치 self-test | 시험 4–6, 화면, 작은 `gpuSceneGrowthRows`로 버퍼를 늘리는 장치 self-test(늘기 전후 그림이 같음) |
| RSI3 | 나머지 소비자(55.5절 테이블). a: picking, 물체별 반투명 그림자, VCT, `MeshPass` 시험. b: 거리장, Radia. c: Polyte | 소비자마다 시험, 화면 |
| RSI4 | 측정(버퍼를 늘리는 두 프레임의 시간 — 새 버퍼를 0으로 채우고 다음 프레임에 모든 행을 올린다. 캐시를 그대로 쓰는 그림자 view가 정적 몫을 펼치는 시간 — 캐시 방식이 정해지기 전에 묶음을 만든다. 많은 인스턴스가 한 VCT page에 닿을 때의 불투명도 dispatch 시간 — page마다의 인스턴스 수에 상한이 없다. 카드 거리 안의 묶음에서 Radia가 프레임마다 인스턴스를 훑는 시간. 65,536개 묶음의 구간이 옮겨질 때 전역 거리장을 다시 합치는 시간), 기준을 넘으면 GPU 펼치기 | 측정값을 이 절에 적음 |
| RSI5 | 55.6절. a: LOD 목록의 이름과 화면 크기, `SceneInstanceLods`, 자리마다의 구, 판정표, LOD별 항목과 묶음, 그림자 서명, picking의 LOD. b: 게임 쪽 목록과 묶음 값. c: 장치 self-test, 측정 | 시험 9, 장면 IG의 LOD run, 같은 grass 장면에서 삼각형 수와 렌더 스레드 시간, 순서를 섞은 100만 인스턴스에서 카메라가 움직일 때의 판정과 묶기 시간 |
| TNR10 | 55.7절 | 시험 7 |

1. 구간 할당기를 단순 참조 모형과 무작위 대조(겹침 없음, 격리 지킴, 합치기).
2. 부분 갱신, 비우기, 늘리기, 행이 모자랄 때 기다렸다 그림. 이전 변환: 모든 자리가 움직임, 한 갱신의 teleport와 보통 이동, 같은 packet에서 다시 준 자리, 인스턴스만·primitive만 움직임, 멈춘 다음 프레임. 버퍼 늘리기와 같은 프레임의 행 갱신, frame slot이 도는 동안의 번호와 구간 다시 쓰기. 묶음 갱신만 있는 프레임의 `HasSceneChanges`.
3. 직교화가 UE 식의 참조 값과 같음(shear 있는 비균일 scale, 음수 scale, 0 축).
4. chunk 판정이 인스턴스마다 판정한 참조 결과를 빠뜨리지 않음(shear와 비균일 scale, WPO 여유 포함).
5. 묶음으로 그린 그림이 같은 인스턴스를 낱개 정적 메시로 그린 그림과 같음(장치마다, 그림자와 velocity, 음수 scale 포함). 그림자 캐시를 켜고 카메라를 움직인 그림이 캐시를 끈 그림과 같음. view 둘이 local 그림자 하나를 같이 씀. 직교 view와 `VoxelSun`. index page를 넘는 묶음.
6. fade(끝 ≤ 시작, 시작 0, 끝 0), 최소·끝 거리, random, custom data를 색으로 내보내는 머티리얼로 픽셀 값 대조.
7. 장치(장면 TG — `Programs/Sandbox/Private/MaterialSceneTerrainGrass.{h,cpp}`): weight를 1, 2, 3, 6, 7, 32개 읽은 결과가 상수, world 위치, 경사의 CPU 식과 같음(연결하지 않은 입력과 머티리얼에 없는 출력은 0), 높이가 heightmap + WPO와 같음, heightmap 준비 전 `NotReady`, 물리 머티리얼 번호가 weight 1, 2, 16개와 같은 값, 모두 0일 때 CPU 답과 같음, 높이만 읽은 결과(weight 0개)가 weight와 함께 읽은 높이와 같음, 읽을 것이 없는 머티리얼 `Unsupported`, 없는 component `NotFound`, view가 없는 장면과 있는 장면의 결과가 같음, 요청마다 결과가 하나. 장치 없는 시험(`RenderTerrainGrassMapTests`, `RenderSceneTerrainGrassTests`): tag와 배치 풀기, 기다리는 사이에 지형이나 머티리얼이 바뀌면 `NotReady`, 취소, 연결 끝, 잃은 통지.
8. 다시 준 자리에 늦게 온 picking 답이 아무것도 고르지 않음. `MeshPass`의 모든 값이 소비자 테이블에 있음.
9. LOD.
   - 선택: 게임 쪽 `SelectStaticMeshLod`와 같은 답(원근, 직교, 1 cm 미만, 배율, 카메라 여럿, 다섯이 넘는 카메라). chunk를 먼저 보는 답이 자리마다 고른 참조와 같음(무작위 위치와 크기, 크기가 다른 이웃, 카메라가 상자 안). 목록이 없음, 첫 LOD가 행의 메시와 다름, 빠진 LOD, 문턱이 단조가 아님, `Fixed`와 `Group`. 값만으로 `Fixed` → `Instance` → `Fixed`.
   - 묶음: 인스턴스마다 정확히 한 LOD에 한 번, 후보 번호가 LOD와 무관, 음수 scale과 섞임, 움직인 자리만, 상한에서 자름, 반투명 순서. 섹션 수가 첫 LOD보다 많은 LOD.
   - 항목: LOD마다 다른 머티리얼의 WPO와 최대 변위가 행에 합쳐지고 첫 LOD의 값은 따로 남음. 먼 LOD만 쓰는 머티리얼의 구조 변경과 값 변경. 목록 교체와 행 제거 뒤 사용 수, 대기, 기본 머티리얼 부족, 하늘 섹션 수가 0. LOD 1만 masked인 묶음의 custom data 갱신이 깊이를 바꾼 것으로 셈.
   - 그림자: LOD가 바뀐 뒤 16 프레임 동안 움직이는 caster, 그 뒤 정적. 목록 `[0, 2]` → `[0, 1, 2]`가 서명을 바꿈. cascade가 자기 view를 따름. 먼 묶음의 물체별 반투명 그림자가 그 LOD로 그려짐.
   - 텍스처(`RenderSceneInstanceLodTextureTests.cpp`): 먼 LOD만 쓰는 텍스처가 묶음의 기록에 듦, 나눠 쓰는 텍스처는 큰 계수, 재지 않는 사용자가 없음. 늦게 온 LOD, 머티리얼의 새 판, 런타임 머티리얼의 텍스처 교체, 목록 교체 뒤 옛 텍스처가 남지 않음.
   - 첫 LOD를 쓰는 쪽: 목록이 있는 묶음의 Radia 카드와 VCT 그리기가 자리마다 한 번. 간접 메시를 받은 묶음도 같다.
   - 메시 교체: 첫 LOD가 새 메시가 아닌 목록은 쓰지 않고, 메시가 돌아오거나 새 목록이 함께 오면 다시 고름. 최소 LOD를 바꾸면 메시와 목록이 한 packet에 가고, 거부되면 둘 다 다시 가며, 늦은 목록은 같은 행으로 나중에 감. LOD를 고정했다 풀어도 목록은 다시 보내지 않음.
   - picking: 첫 LOD가 아닌 인스턴스의 결과가 그 LOD와 섹션을 줌.
   - 게임 쪽: 준비된 LOD부터 나눠 보냄, 가상 텍스처에도 그리는 묶음은 한 번에 보냄, 배율과 고정 LOD와 CVar가 값만 다시 보냄, 두 쓰임이 목록을 나눠 씀.

**장면 IG**(RSI2c — `Programs/Sandbox/Private/MaterialSceneInstanceGroups.{h,cpp}`). 시험 5와 6을 장치에서 본다. 같은 cube 216개를 두 렌더 경로에서 방법마다 그린다. 묶음은 셋이고 머티리얼이 다르다(조명, 마스크, 정점 변위). 묶음마다 자리 사이에 빈 자리가 있고 다섯에 하나는 음수 scale이다. 다섯 프레임 동안 더하기, 그대로, 몇 개 이동, 몇 개 지우기와 컴포넌트 이동, 다시 더하기와 카메라 이동을 한다. view는 둘이다: 원근 view와 옆의 직교 view. 태양과 spot 하나가 비추고, spot 그림자는 두 view가 나눠 쓴다.

| 비교 | 기준 | 허용 |
|---|---|---|
| 묶음 | 같은 변환의 낱개 메시 | 화면, 깊이, velocity, 그림자 atlas에서 물체 경계의 화소(0.4 %). 변환을 float로 다시 곱하기 때문이다 |
| 거리 제한이 있는 묶음(520–640 cm) | 같은 제한의 낱개 메시 | 위와 같음. 직교 view도 같은 거리로 자른다 |
| 처음 512행에서 버퍼를 늘리는 묶음 | 묶음 | 모든 프레임이 bit까지 같음 |
| 그림자 캐시를 끈 묶음 | 묶음 | 깊이와 velocity는 bit까지 같다. 그림자 atlas는 텍셀마다 D16 한 단계 + 이웃 텍셀과의 기울기 × 1/64까지다: 캐시와 atlas의 viewport 자리가 달라 꼭짓점이 1/256 텍셀 격자에 다르게 붙는다. 화면은 물체 경계의 화소(0.4 %) |
| VCT를 켠 묶음(가운데 묶음은 동적 층) | VCT를 켠 낱개 메시 | 화면과 그림자 atlas(`VoxelSun` 포함)는 물체 경계의 화소(0.4 %). voxel은 page마다 대조해 opacity와 albedo가 다른 것이 채워진 voxel의 0.4 %까지. 한쪽에만 있는 brick은 비어 있어야 한다 |
| LOD 목록이 있는 묶음(RSI5c, 원근 view만) | 정적 메시의 식(`SelectStaticMeshLod`)과 정적 메시 컴포넌트의 경계 반지름(`TransformBoxSphereBounds`)으로 고른 LOD의 메시를 쓰는 낱개 메시 | 첫 행과 같음 |
| custom data, random, fade를 색으로 내는 묶음과 낱개 메시 | CPU 식 | 0.002 |

거리에 걸리는 인스턴스가 한도에서 0.01 cm 넘게 떨어져 있는지 먼저 확인한다. 물체가 움직인 프레임에 velocity 화소가 늘었는지, 버퍼가 실제로 늘었는지, 묶음의 그림자가 캐시에 담겨 그대로 쓰였는지도 본다. velocity는 이전 프레임이 있는 둘째 프레임부터 대조한다. 머티리얼은 `M_InstanceValues`와 `M_InstanceSpace`다. 뒤의 것은 정점 변위에 Local → World 변환과 `ObjectPosition`을 써서 MRD41을 확인한다. VCT run은 바뀐 것이 없는 둘째 프레임에 다시 만든 page가 0인지도 본다. 장치가 VCT를 받지 못하면 두 run을 건너뛴다.

LOD run의 거친 LOD는 같은 cube에서 면을 뺀 것이라 잘못 고르면 화면, 깊이, 그림자가 모두 달라진다. 셋째 LOD는 섹션이 둘이고 앞의 두 묶음은 둘째 섹션에 서로의 머티리얼을 쓴다. 세 LOD를 모두 쓰는지, 카메라가 움직인 마지막 프레임에만 LOD가 바뀌는지, 문턱에 붙은 인스턴스가 없는지, 거친 LOD가 그림을 바꾸는지를 먼저 확인한다. 낱개 메시 하나는 LOD도 하나라 두 view에 다른 LOD를 줄 수 없어서 직교 view는 그리지 않는다. view마다 따로 고르는 것은 유닛 시험이 본다.

**장면 PK의 묶음 LOD run**(RSI5c — `MaterialSceneSelfTest.cpp`). picking 장면(49.8절 9)의 벽을 묶음의 자리 하나로 놓는다. 첫 LOD는 섹션이 하나이고 렌더러가 고르는 LOD는 섹션이 둘이다. LOD 번호는 목록의 순번과 다르고 자리 번호는 0이 아니다. 점 지도의 벽 칸은 그 LOD 번호, 섹션, 자리, 자리의 세대를 주고 다른 칸에는 자리와 LOD가 없어야 한다.

**장면 RD의 묶음 run**(RSI3b — `MaterialSceneRadiaCards.{h,cpp}`). Radia 카드 capture 장면(37.5g절 5)을 낱개와 묶음으로 한 번씩 돌린다. 물체 넷을 묶음 셋으로 놓는다: 같은 머티리얼의 둘은 한 묶음의 서로 다른 chunk에 있고 하나는 거울상이다. 컴포넌트는 회전하고 배율이 2다. 두 run 모두 atlas의 texel을 CPU 식과 대조하므로 허용 오차가 같다. 거리장 object와 Radia 테이블은 CPU가 채우는 자료라 유닛 시험이 낱개와 견준다(`DistanceFieldInstances_*`, `RadiaInstances_*`, `RadiaSceneTables_Groups*`).

**장면 PY의 묶음 그림**(RSI3c — `MaterialScenePolyte.{h,cpp}`). 움직이는 그림, 그림자, 편집(custom depth, 집기, 선택), Radia 카드를 물체마다 인스턴스 묶음으로 놓고 한 번씩 더 그린다. 보통 메시로 그린 그림도 묶음이라, 두 그림의 차이는 Polyte 경로뿐이다. 자리 0은 묶음 변환의 역을 곱해 물체의 원래 자리에 놓인다. 자리 1은 화면 안의 빈 곳이고 끝 거리 밖이다. 같은 chunk라 후보에는 들고 GPU의 거리 판정이 버려야 한다. 버리지 못하면 덮은 픽셀이 달라진다.

**LOD 판정과 묶기 시간**(RSI5c, 2026-12-29, Development 최적화, Intel Core i5-13600KF, 다른 빌드가 도는 중이라 참고값). 인스턴스 65536개인 묶음 16개(1,048,576개, 512 m 사방)를 LOD 셋으로 놓고 카메라를 프레임마다 10 cm 옮긴 41회의 중앙값이다. "차례"는 이웃한 자리가 이웃한 위치이고(chunk가 4 m), "섞음"은 묶음 안에서 자리와 위치가 무관하다. 묶기는 장면을 자르지 않고 모든 인스턴스를 깊이 pass 하나로 묶은 상한이다.

| 배치 | 자리마다 고른 chunk | 판정, worker 1 / 4 | 묶기, LOD 없음 | 묶기, LOD 있음 |
|---|---|---|---|---|
| 차례 | 315 / 16384 | 0.36 / 0.30 ms | 6–8 ms | 7–10 ms |
| 섞음 | 9216 / 16384 | 3.2 / 1.7 ms | 6–8 ms | 8–10 ms |

LOD가 있으면 그리기 항목이 17 % 많다(둘째 LOD의 섹션이 둘이다). 묶기 시간이 느는 만큼과 비슷하다. 판정은 view마다 한 번이고 카메라가 멈춰 있어도 같은 시간이 든다. 삼각형 수와 렌더 스레드 시간은 장치 self-test와 grass 장면에서 잰다.

### 55.9 결정

| ID | 결정 | 근거 |
|---|---|---|
| MRD30 | 인스턴스마다 GPU Scene 행 하나 | 정점 셰이더, picking, Polyte가 그대로다. 대안(행을 나눈 인스턴스 버퍼)은 메모리가 1/3이지만 모든 소비자를 고친다. 100만 개에 192 MB이므로 측정 뒤 문제가 되면 이전 변환을 나눈다 |
| MRD31 | 연속 구간 | 묶음 값과 custom data 위치를 뺄셈 하나로 찾고, 올리기가 한 번이다 |
| MRD32 | CPU chunk 판정 + GPU 인스턴스 판정 | GPU 판정만 쓰면(UE) compute와 indirect가 없는 장치에서 큰 묶음을 자를 길이 없다 |
| MRD33 | 거리 밖 인스턴스는 정점 셰이더가 버린다 | HZB 단계가 없는 pass와 장치에서도 같은 화면 |
| MRD34 | 음수 scale 인스턴스는 앞뒤를 바르게 그린다 | UE(Nanite 아닌 ISM)는 뒤집힌다. draw 하나가 느는 것으로 낱개 메시와 같은 그림이 된다 |
| MRD35 | 거리 제한이나 fade가 있는 묶음은 atlas의 그림자 캐시에 넣지 않는다(가상 그림자는 넣는다 — VirtualShadows VSD30) | 캐시에 담으면 카메라가 움직일 때 낡는다. 카메라를 서명에 넣으면 매 프레임 다시 그려 캐시가 없는 것과 같다 |
| MRD36 | 보이는 것은 자리 구간이 아니라 chunk 목록과 bit로 나타낸다 | 빈 자리, 부호, 움직임마다 구간을 쪼개면 최악에 인스턴스 하나가 구간 하나다. bit는 chunk마다 uint64 연산 하나이고 묶음이 이미 갖고 있다 |
| MRD37 | 거리로 버리는 답은 정점 셰이더 하나가 정한다 | CPU와 HZB 판정은 상대 여유 1e-4를 두어 놓치지 않는 쪽으로만 틀린다. 셋의 식이 한 bit까지 같을 필요가 없다 |
| MRD38 | index 버퍼를 page로 나누지 않고, 넘으면 자르고 Error를 낸다 | 최소 보장 장치(65536 원소)는 GPU Scene이 먼저 5,461행에서 찬다. 데스크톱의 상한은 1억이 넘는다. page는 모든 pass의 바인딩을 draw마다 바꾸는데, 그 길이 필요한 장치가 없다 |
| MRD40 | 거리 배율은 view 상수가 아니라 묶음 테이블의 값에 곱해 둔다 | `ViewConstants`에 빈 칸이 없고, 배율은 view마다가 아니라 렌더러 설정 하나다. WPO 끄기 거리도 이미 곱해서 담는다. 배율이 바뀌는 프레임에 거리 제한이 있는 묶음의 값(176 byte씩)만 다시 올린다 |
| MRD41 | 묶음의 정점 단계는 Local → World와 `ObjectPosition`이 인스턴스 값이고 World → Local은 primitive 값이다. Polyte는 모두 primitive 값이다 | UE와 같다. 두 방향이 서로 역이 아니지만, 바꾸면 UE에서 가져온 바람과 pivot 머티리얼이 다르게 움직인다. 인스턴스 공간이 꼭 필요한 머티리얼은 방향과 그리기 방식에 상관없이 Instance 공간을 쓴다 |
| MRD39 | velocity의 화면 크기 하한은 합친 경계로 잰다 | UE와 같다. 인스턴스마다 재면 같은 묶음 안에서 motion blur가 켜진 것과 꺼진 것이 섞인다 |

| MRD47 | Polyte culling view마다 거리 카메라 목록을 담는다 | 그림자 view의 카메라는 광원이라 자기 위치로 재면 화면과 다른 인스턴스가 빠진다. 거리는 화면 view에서 재야 하고, 그림자 하나를 여러 화면이 볼 수 있다. 정점 셰이더의 그림자 상수(`shadowCullCameras`)와 같은 목록을 쓰므로 Polyte와 대체 메시의 그림자가 같다 |
| MRD42 | 간접 조명에 넣지 않는 행의 규칙은 거리장, Radia, VCT가 같다 | UE Lumen의 software 추적 장면은 `bAffectDistanceFieldLighting`과 `bAffectDynamicIndirectLighting`이 모두 켜진 물체만 넣는다. VCT만 이 표시를 무시하면 grass 수십만 개가 voxel이 되고, 사용자가 끈 표시가 방식에 따라 다르게 듣는다 |
| MRD43 | picking 결과 항목은 모든 종류가 uint32 넷이다 | 자리와 세대를 따로 담는 둘째 목록을 두면 점 지도의 칸과 짝을 맞춰야 한다. 항목이 커지는 만큼 결과 텍스처 폭을 1024로 늘려 높이 상한(장치 2D 크기)에 걸리는 요청이 늘지 않게 한다 |
| MRD44 | 거리장과 Radia의 물체는 인스턴스마다 하나다 | UE도 인스턴스마다 거리장 object와 `FLumenPrimitiveGroup`을 하나씩 둔다. 여러 인스턴스를 카드 하나로 합치는 UE의 `r.LumenScene.SurfaceCache.MeshCardsMergeInstances`는 기본이 꺼짐(0)이고, 합친 카드는 서로 가린 면을 담지 못한다. 만들지 않는다 |
| MRD45 | Radia는 놓은 카드와 놓을 후보를 따로 돈다. 후보는 행, chunk, 인스턴스 상자 순으로 거른다 | 후보를 한 목록으로 돌면 카드 거리 밖의 인스턴스 수십만 개를 프레임마다 본다. 놓은 카드는 수가 예산으로 묶여 있으므로 그 수만큼만 돌면 된다 |
| MRD46 | VCT는 페이지마다 닿는 상자를 센다 | chunk 상자로 점유하면 자리 순서가 흩어진 묶음 하나가 창 안의 빈 페이지를 모두 차지해 다른 물체의 brick까지 빼앗는다. 세는 방식은 바뀐 상자만 고치면 되어 움직이지 않는 묶음에 프레임 비용이 없다. 대가는 자리마다 24 byte다 |
| MRD56 | 묶음의 LOD는 렌더러가 view마다 인스턴스마다 고른다 | UE와 같다. chunk 단위로 고르면 자리 순서가 흩어진 묶음은 거의 모든 chunk가 카메라 곁의 인스턴스를 담아 모두 자세한 LOD가 된다. 게임 쪽이 고르면 view가 여럿일 때 가장 자세한 것 하나로 모인다 |
| MRD57 | LOD 목록은 가상 텍스처와 묶음이 하나를 나눠 쓴다 | 올리는 LOD, 머티리얼 잡기, 실패 규칙, 사용 수가 모두 같다. 둘을 따로 두면 같은 메시를 두 번 관리한다 |
| MRD58 | 섞인 chunk도 목록의 항목은 하나다 | 항목을 LOD마다 나누면 후보 목록을 차례로 채우는 쪽이 같은 인스턴스를 두 번 센다. LOD를 모르는 소비자도 고칠 것이 없다 |
| MRD59 | 정적 그림자 캐시의 서명에 고른 LOD의 해시를 넣고, LOD가 바뀐 묶음은 16 프레임 동안 움직이는 caster로 둔다 | 첫 LOD로 고정하면 캐시는 안정되지만 먼 물체의 그림자와 표면의 모양이 달라 자기 그림자 얼룩이 생긴다. 늘 움직이는 caster로 두면 LOD가 있는 모든 묶음이 캐시를 잃는다. 서명만 두면 카메라가 걷는 동안 매 프레임 캐시 전체를 다시 그린다 |
| MRD60 | 올리지 못한 LOD의 거리는 더 자세한 LOD로 그린다 | 정적 메시(ERD246)는 그리지 않는다. 묶음에서 그러면 고리 모양으로 수천 개가 사라진다. Warning이 있어 조용한 대체가 아니다 |
| MRD61 | LOD는 카메라 집합마다 표 하나로 한 번만 고른다 | 그림자 view마다 고르면 같은 답을 cascade와 point 면마다 다시 구한다. 표를 보이는 목록과 떼어 두면 목록을 만드는 코드와 후보 번호가 바뀌지 않고, LOD를 모르는 소비자도 그대로다 |
| MRD62 | WPO와 최대 변위는 합친 값과 첫 LOD의 값을 둘 다 둔다 | 래스터의 상자는 모든 LOD를 덮어야 하고, 첫 LOD만 쓰는 광선 장면과 voxel은 먼 LOD의 WPO로 비용을 내면 안 된다 |
| MRD63 | LOD 목록은 가상 텍스처의 표가 아니라 `SceneInstanceLods`가 갖는다 | 가상 텍스처를 쓰지 않는 묶음도 목록을 갖는다. 그 표에 빈 자료를 두면 "자료가 있으면 가상 텍스처에 그린다"는 규칙이 깨진다 |
| MRD64 | LOD 목록의 텍스처는 컴포넌트의 기록 하나에 합친다 | LOD마다 사용자를 두면 LOD가 바뀌는 거리로 mip을 줄일 수 있지만, 그 거리는 인스턴스와 카메라마다 다르고 LOD가 대개 같은 텍스처를 쓴다. UE도 LOD와 상관없이 메시의 모든 머티리얼 슬롯을 컴포넌트 bounds로 센다(`InstancedStaticMesh.cpp:4768–4778`) |

**알려진 한계.** 움직이는 묶음은 움직인 프레임과 멈춘 다음 프레임에 모든 행을 다시 올린다(65536개면 12.6 MB). 인스턴스가 많은 묶음을 매 프레임 움직이는 용도는 측정 뒤 이전 변환을 나누는 안(MRD30)과 함께 본다.

### 55.10 인스턴스 목록을 구간으로 올리기(VS10c, 개정 944 — 설계만, 미룸)

**문제.** 화면과 CSM의 그리기 목록은 CPU가 인스턴스마다 채워 프레임마다 올린다. 데모의 활공에서 렌더 스레드의 표본으로 어림한 값이다(2027-01-02, 3440×1440, 프레임마다 ms).

| 일 | 가상 그림자 | CSM |
|---|---|---|
| 목록 채우기(`AppendInstanceBatches`) | 2.0 | 2.9 |
| 그래프 메모리로 한 번 더 복사(`CopyToArena`. 모든 업로드의 합) | 1.7 | 1.3 |
| 판정 후보 채우기(`FillInstanceCullCandidates`) | 0.5 안팎 | 0.5 안팎 |
| 곧 덮어쓸 배열을 0으로 지우기(다른 배열까지 합친 값) | 0.45 | 0.45 |

UE는 그리기마다 이어진 인스턴스의 구간만 올리고 GPU가 편다(`InstanceCullingLoadBalancer.h`, `BuildInstanceDrawCommands.usf`). 가상 그림자는 VS10a에서 이미 그렇게 바꿨다.

**미룬 까닭.** 위의 값은 선언 찾기와 자원 재사용을 고치기 전(RenderBase 개정 133)의 것이다. 고친 뒤 같은 활공에서 프레임 간격과 GPU 시간의 차이는 첫 4초를 빼면 두 방식 모두 약 1 ms 이하다(2027-01-02, 두 번씩, 가상 그림자 23.4–25.4/22.8–24.8, CSM 23.3–25.4/22.7–24.5 ms). 이 구간은 GPU가 정하므로 CPU를 더 줄여도 프레임이 빨라지지 않고, 펴는 CS만큼 GPU 일이 는다. CPU가 다시 묶는 장면이나 해상도가 나오면 VS10c2부터 한다.

**바뀌지 않는 것.** 목록의 내용과 순서, 그리기의 묶음과 자리(`instanceListOffset`), HZB 판정, 간추리기, 간접 인자, 정점 셰이더. GPU가 편 버퍼는 지금 CPU가 올리는 버퍼와 한 word도 다르지 않다. 그래서 뒤의 pass는 고치지 않는다.

**자료.** VS10a의 구간(`InstanceRunLayout.h`, `InstanceRunBatcher`)과 묶음을 그대로 쓴다. mask 칸에는 구간의 첫 후보 번호를 넣는다. 구간은 이어진 자리이고 후보 번호는 점유한 자리의 순번이므로, 구간 안의 k번째 인스턴스는 행과 후보 번호가 모두 첫 값 + k다. 그리기마다 하나인 갈래에는 묶음의 시작, 소속 비트를 둔다. 구간이 쓸 자리는 묶음(인스턴스 64개)의 번호로 나온다. 목록이 구간을 넣은 순서 그대로이므로 펴진 인스턴스의 번호가 곧 목록의 자리다.

**GPU.** CS 하나(`InstanceListExpandCompute`)가 묶음마다 thread group 하나로 목록 셋을 쓴다: 행(`InstanceIndices`), 후보(`InstanceCandidates`), 묶음의 시작(`InstanceBatchStarts`). 판정 후보(`InstanceCullCandidates`)도 같은 CS를 한 번 더 불러 편다. 늘 보임 비트는 행마다의 값이라 갈래에 둔다.

**끝이 64의 배수가 아닌 것.** view마다 목록의 범위가 이어져야 하고 입자와 지형은 항목을 하나씩 직접 넣는다. 둘 다 인스턴스가 하나인 구간으로 넣으면 번호가 어긋나지 않는다.

**CPU의 길을 남기는 곳.** compute가 없는 장치, CPU가 목록을 다시 읽는 곳(picking의 인스턴스 번호 등 — 구현할 때 `InstanceIndices()`를 읽는 곳을 모두 찾는다), 작은 일회성 목록(Radia 카드, voxel, 가상 텍스처). 목록을 만드는 함수는 하나로 두고 받는 쪽(구간 모으기 또는 배열)만 바꾼다.

**단계.**

| 단계 | 내용 |
|---|---|
| VS10c2 | 행과 후보의 목록을 구간으로 |
| VS10c3 | 판정 후보를 구간으로 |

**복사만 없애는 단계(VS10c1)는 두지 않는다.** 그래프 메모리로 복사하는 시간의 대부분(가상 그림자 1.66 ms 가운데 약 1.6 ms)은 행 목록, 후보 목록, 판정 후보 셋의 것이고, 셋 모두 VS10c2와 c3에서 작은 구간으로 바뀐다. 행과 후보의 목록은 원본을 바로 가리킬 수도 없다. 장면마다 `Renderer`의 같은 배열을 지우고 다시 쓰는데 장면 여럿이 그래프 하나에 들어가므로, 그래프가 실행될 때에는 마지막 장면의 값만 남는다. UE는 목록을 그래프의 메모리에 만들어 `ERDGInitialDataFlags::NoCopy`를 쓸 수 있다.

**시험.**
- 임의의 장면(구멍, 뒤집힌 자리, 섞인 LOD, 움직인 자리만, 입자, 지형, view 둘)에서 구간을 편 것이 CPU 목록과 word마다 같다.
- GPU 자기 시험은 같은 입력을 펴서 읽어 CPU 목록과 견준다. 묶음이 64의 배수로 끝나는 것과 아닌 것을 모두 지난다.
- 그래프 하나에 장면이 둘이면 장면마다 자기 목록이 올라간다.

**잴 것.** 앞뒤의 프레임 간격과 GPU 시간(활공, CSM과 가상 그림자), 편 CS의 GPU 시간. CPU가 묶지 않는 구간에서 GPU 시간이 늘면 넣지 않는다.
