# 렌더러(Renderer) 설계 — 55. 인스턴스 묶음 설계(CM6a4 — 메시 하나, 인스턴스 여럿)

[목차](README.ko.md)

## 55. 인스턴스 묶음 설계(2026-12-25, 개정 730)

`InstancedStaticMeshComponent`([엔진 런타임 43장](../EngineRuntime/43-InstancedStaticMesh.ko.md))를 그린다. 지형 세션이 설계하고 구현한다(렌더 세션 동의). `render-fu13`이 본선에 들어온 뒤에 코드를 고친다. 53장과 54장은 렌더 세션 브랜치가 쓴다.

### 55.1 근거(UE 5.8)와 목표

- **한 primitive, 여러 인스턴스.** `FInstancedStaticMeshSceneProxy` 하나가 GPU Scene 인스턴스 행을 연속으로 갖는다. primitive 값(경계, actor 위치, 플래그)은 따로 한 번만 둔다.
- **인스턴스 행렬.** 인스턴스 지역 행렬 × primitive 행렬을 직교화한다(`ISMInstanceDataSceneProxy.cpp:544–547`).
- **가시성.** CPU는 primitive 전체만 판정한다. 인스턴스마다의 거리, 절두체, HZB 판정은 GPU다(`BuildInstanceDrawCommands.usf`).
- **거리.** `instanceEndCullDistance` > 0일 때만 거리로 자른다. `instanceStartCullDistance` > 0일 때만 `PerInstanceFadeAmount`가 1에서 0으로 준다. 셋 모두 view 거리 배율을 곱한다.
- **반투명.** primitive 하나가 정렬 단위다. 인스턴스끼리는 정렬하지 않는다.

목표: 컴포넌트 하나에 인스턴스 65536개, 장면에 100만 개. 움직이지 않는 묶음은 프레임마다 인스턴스 수에 비례하는 게임 스레드 일이 없어야 한다.

### 55.2 장면으로 보내는 값(RenderData)

`RenderInstanceKind::InstancedStaticMesh = 3`(2는 `render-fu13`의 `Particles`)이다. `RenderInstanceDesc`의 뜻은 정적 메시와 같다. 인스턴스는 `SceneChangeList::instanceGroupUpdates`로 온다. 적용 순서는 인스턴스 추가와 변환 갱신 뒤, 플래그 갱신 앞이다.

`RenderInstanceGroupUpdate`(`RenderData/RenderInstanceGroup.h`):

| 칸 | 뜻 |
|---|---|
| `id` | 추가한 장면 인스턴스. 종류가 다르면 계약 위반으로 세고 버린다 |
| `values` | 자리 수 `slotCount`, `customDataCount`, 거리 셋, 모든 인스턴스를 감싼 local bounds |
| `isFull` | 참이면 자리 0부터 `slotCount`까지 전부다. 앞의 내용과 이전 변환을 버린다 |
| `slots` | 부분 갱신의 자리 번호. 전체면 비어 있다 |
| `transforms` | 자리마다 local 3×4 float(행 벡터 행렬의 열 셋). 부분 갱신에서 비어 있으면 변환은 그대로다 |
| `randoms`, `customData` | 자리마다 값과 `customDataCount`개. 비어 있으면 그대로다 |
| `emptied` | 비운 자리 |
| `teleport` | 이 갱신이 바꾼 자리의 이전 변환을 지금 값으로 둔다 |

배열은 프레임 arena에 있고 장면이 복사한다. 추가한 packet에 전체 갱신이 없으면 자리가 0개인 묶음이다. 그리지 않을 뿐 오류가 아니다.

비운 자리는 묶음 안에 남는다. 그리는 쪽은 자리 점유 bit를 보고 건너뛴다. 점유가 절반 아래로 내려가도 자리를 당기지 않는다: 자리는 컴포넌트가 정한다. 컴포넌트가 비우거나 재구성할 때 새로 조밀해진다.

### 55.3 장면 보관(`RenderInstanceGroupTable`)

- 장면 행 하나가 묶음 하나다. `RenderScene`의 행 배열은 바꾸지 않는다. 묶음 데이터는 행 → 묶음 번호로 찾는 별도 테이블이 갖는다: local 행렬, random, custom data, 점유 bit, chunk 경계.
- **월드 행렬.** GPU Scene 항목을 채울 때 계산한다: local × primitive `localToWorld`(double에서 상위를 뺀 상대 값, 상위는 primitive 원점), 그 뒤 3×3 행을 직교화한다(43.8절 CM6a4 식). CPU에는 월드 행렬을 두지 않는다(인스턴스마다 48 byte 절약). 필요한 곳(chunk 경계, path tracing)은 같은 함수로 구한다. 함수는 `InstanceWorldMatrix` 하나다.
- **이전 변환.** 4.2절 규칙을 자리마다 넓힌다. 프레임의 첫 갱신 때 지금 local을 이전 local로 남긴다. 바뀐 자리만 담는 작은 목록(자리, 이전 local)이고 다음 프레임 끝에 버린다. primitive 이전 변환은 지금처럼 행이 갖는다. 그래서 묶음이 움직인 프레임의 이전 월드 = 이전 local × 이전 primitive다. 새로 생긴 자리와 전체 갱신은 이전 = 현재다.
- **chunk.** 연속한 자리 64개가 chunk 하나다. chunk마다 local 경계 상자와 점유 수를 둔다. 자리가 바뀐 chunk만 다시 계산한다. 가시성은 이 단위로 판정한다(55.5절).

65536개 묶음의 보관은 local 48 + random 4 + 점유 = 약 3.4 MB다.

### 55.4 GPU Scene

**자리 하나 = GPU 행 하나다.** 항목 형식을 그대로 쓰므로 정점 셰이더, picking, Polyte(PY9)가 바뀌지 않는다.

- **연속 구간.** 묶음의 행은 연속이다: 행 = `firstRow` + 자리. `GpuScene`의 낱개 빈 목록을 구간 할당기(`GpuRowRanges`)로 바꾼다. 가장 낮은 빈 구간부터 준다. 이웃한 빈 구간은 합친다. 놓은 구간은 지금처럼 frame slot 수만큼 격리한다. 낱개 행은 길이 1인 구간이다.
- **늘리기.** 자리가 구간을 넘으면 새 구간(필요한 수의 1.5배와 64의 배수 가운데 큰 쪽으로 올림)을 잡고 전부 다시 올린다. 옛 구간은 격리 뒤 돌아간다. 하나씩 더하는 비용이 분할 상환 O(1)이다.
- **모자랄 때.** 묶음은 테이블에 남아 기다린다. Error 한 줄(필요한 행 수, 남은 행 수, 늘릴 설정 이름)을 낸다. 일부만 그리지 않는다. 다음 `Update`가 다시 잡는다.
- **용량.** `DefaultGpuSceneMaxInstances` 262144는 100만 개 목표에 모자란다. 버퍼를 128K 행 단위로 늘린다: 새 버퍼를 만들고 살아 있는 행을 GPU 복사로 옮긴다. 상한은 설정 `render.gpu_scene.max_instances`(기본 2097152)와 장치 `texelBufferElements` ÷ 항목 크기 가운데 작은 쪽이다. 최소 보장 장치(65536 원소)는 5,461행이 끝이다. 그 장치에서 모자라면 위의 Error다.

**항목에 담는 값.** 남은 float 둘을 쓴다.

| 칸 | 값 |
|---|---|
| BoundsCenter.w | `PerInstanceRandom` |
| BoundsExtent.w | 묶음 번호 + 1. 0은 묶음 아님 |

**묶음 값.** `InstanceGroupData`(RGBA32Float typed buffer, 묶음마다 float4 일곱). 정수는 2^24 미만의 float로 담는다(21.7절 denormal 규칙).

| float4 | 값 |
|---|---|
| 0 | fade 시작 거리, fade 배율, 최소 그리기 거리, 끝 거리(0 = 자르지 않음) |
| 1 | `firstRow`, custom data 시작(float 단위 ÷ 4), custom data 수, 예약 |
| 2 | 합친 local 경계 중심(xyz), 경계 반지름 |
| 3–5 | primitive의 local → 상대 world 행렬의 열 셋. 상위(high)는 항목의 것과 같다 |
| 6 | 합친 local 경계 반 크기(xyz), 예약 |

custom data는 `InstanceCustomData`(RGBA32Float typed buffer)에 있다. 자리마다 ceil(수 ÷ 4) 원소를 쓴다. 위치 = 시작 + (행 − `firstRow`) × 원소 수. 구간 할당기는 GPU Scene과 같은 타입이다.

**머티리얼 공급**(21.6.1절 테이블을 고친다). 묶음 번호가 0이면 지금 값 그대로다.

| 값 | 묶음 인스턴스 |
|---|---|
| `PerInstanceRandom` | 항목 칸 |
| `PerInstanceFadeAmount` | 1 − saturate((\|인스턴스 원점 − 카메라\| − 시작) × 배율). 시작 거리가 0이면 1 |
| `PerInstanceCustomData*(i, 기본값)` | i가 범위 안이면 그 값, 아니면 기본값 |
| `ObjectPosition`·`ObjectBounds`·`ObjectRadius`·`ObjectOrientation`, `ObjectLocalBounds*` | primitive 전체의 값이다(UE와 같다). 묶음 float4 2–6에서 21.6.1절 식으로 구한다 |
| `LocalToWorld…`, `primitivePosition` | primitive 행렬이다. 묶음 float4 3–5 |
| `InstanceToWorld…`, `localPosition`, `InstanceLocalBounds*` | 인스턴스 값이다. 항목 |
| `ActorPosition` | actor 값이다. 모든 행에 같은 값이 들어간다 |

항목의 위치 상위(high)는 묶음 안에서 모두 primitive 원점의 것을 쓴다. 그래야 묶음 행렬 하나를 모든 인스턴스가 같이 쓴다. 인스턴스가 primitive 원점에서 멀면 정밀도가 float 한 개 수준으로 준다: 10 km에서 약 0.06 cm다. UE ISM도 인스턴스를 primitive 상대 float로 둔다.

### 55.5 가시성과 그리기

**CPU 판정**(`SceneVisibility`). 행 판정(절두체, `maxDrawDistance`)은 합친 경계로 지금처럼 한다. 통과한 묶음은 chunk마다 절두체와 거리를 판정한다. 결과는 구간 목록 `VisibleInstanceRun { row, firstSlot, count }`이다. 붙은 chunk는 합친다. 빈 자리가 있는 chunk는 점유 bit로 구간을 쪼갠다. 병렬 단위는 chunk 1024개다.

거리: 끝 거리가 0이면 자르지 않는다. 0보다 크면 chunk 경계의 가장 가까운 점이 끝 거리보다 멀거나, 가장 먼 점이 최소 거리보다 가까우면 뺀다. chunk 안에서 갈리는 인스턴스는 GPU가 뺀다: 묶음 인스턴스의 정점 셰이더가 거리를 넘으면 위치를 NaN으로 내보내 삼각형을 버린다. HZB 단계를 타는 pass는 candidate 판정에서 먼저 뺀다. 그래서 HZB가 없는 장치에서도 화면이 같다.

**그림자.** cascade와 local 그림자도 같은 chunk 판정을 쓴다. 거리는 주 view의 카메라로 잰다(UE와 같다). 정점 셰이더가 쓰는 카메라 위치도 주 view 것이어야 하므로 그림자 view 상수에 칸 `cullCameraPosition`을 더한다.

**묶음 만들기**(`InstanceBatches`). 입력이 행 목록에서 구간 목록으로 바뀐다. 낱개 행은 길이 1인 구간이다. `InstanceIndices`에는 구간의 GPU 행을 차례로 쓴다. candidate는 구간의 첫 candidate 번호 + 순번이다. 한 묶음은 (메시, section, 머티리얼)이 같으므로 instanced draw 하나다. 메시와 머티리얼이 같은 다른 컴포넌트와도 합쳐진다.

펼치기는 먼저 CPU가 한다(원소마다 uint32 하나). 완료 조건에 측정을 둔다: 보이는 인스턴스 26만 개에서 펼치기와 올리기의 렌더 스레드 시간. 0.5 ms를 넘으면 RSI4에서 구간 목록만 올리고 compute가 펼친다(UE load balancer).

**velocity.** `IsInstanceMoving`은 "primitive가 움직였거나 이 자리가 바뀜"이다. 바뀐 자리만 있으면 그 자리들만 구간으로 넣는다.

**다른 소비자.** 행 하나를 물체 하나로 보는 곳은 모두 정한다. 정하지 않은 곳이 묶음을 원점의 메시 하나로 그리는 일이 없도록, 장면 행 순회는 종류를 묻는 함수 `ForEachDrawnInstance`(구간을 돌려준다)로만 한다.

| 소비자 | 규칙 |
|---|---|
| 반투명 | 묶음이 정렬 단위다. 인스턴스는 자리 순서로 그린다 |
| 물체별 반투명 그림자, inset 그림자 | 합친 경계로 그림자 하나 |
| 편집 picking | GPU 행 → (장면 인스턴스 id, 자리). 결과 형식에 `instanceSlot`을 더한다 |
| 편집 선택 외곽선, custom depth | 묶음 전체 |
| VCT 복셀화 | 인스턴스마다. 구간을 그대로 쓴다 |
| path tracing | 인스턴스마다 TLAS 항목 하나. BLAS는 공유 |
| 거리장, Radia | 인스턴스마다 물체 하나(UE와 같다). 자리 번호를 키에 더한다. 수 상한은 그 장치의 기존 규칙이다 |
| Polyte | GPU 행 구간을 그대로 받는다(PY9) |
| 스킨, 천 | 해당 없음(정적 메시만) |

### 55.6 LOD

지금 렌더러는 화면 크기로 정적 메시 LOD를 고르지 않는다. 컴포넌트가 정한 LOD 하나를 모든 인스턴스에 쓴다. 자동 LOD 단계가 생기면 chunk 판정이 chunk마다 LOD를 고르고, `instanceLodDistanceScale`은 그 화면 크기에 1 ÷ 배율로 곱한다. 그 전에는 두 필드를 읽지 않는다. grass의 `minLod`는 컴포넌트가 고르는 LOD의 하한으로 동작한다.

### 55.7 grass map 그리기(TNR10)

17.3절 TNR10의 설계다. 지형 component의 머티리얼에서 `GrassWeight` 출력을 읽어 CPU로 돌려준다.

- **요청.** `RendererFramePacket::terrainGrassMaps`: `RenderTerrainGrassMapRequest { terrain, tag, weightCount }`. 결과는 `RenderLane::PostReadbackResult`로 오고 `tag`로 짝을 찾는다(편집 picking과 같은 길).
- **그림.** 출력 텍스처는 RGBA8Unorm, 높이는 component 정점 수(`componentSizeQuads + 1`), 너비는 정점 수 × pass 수다. pass 0은 높이 상위 byte(R), 하위 byte(G), weight 둘(B, A)이다. 뒤 pass는 weight 넷씩이다. pass 수 = 1 + ceil(max(0, weight 수 − 2) ÷ 4)다.
- **정점.** LOD 0 고정 격자를 쓴다. morph와 이웃 LOD는 끈다. 정점마다 자기 픽셀 하나를 덮는 삼각형을 그린다: vertex id ÷ 3이 격자 정점이고, 세 꼭짓점은 clip 위치만 다르고 보간 값이 모두 같다. 미분이 0이라 텍스처는 mip 0을 읽는다(UE의 점 그리기와 같은 값). 점 topology는 쓰지 않는다(GL ES와 Metal의 점 크기 규칙이 다르다).
- **높이.** 정점의 local z에 WPO의 local z를 더해 `round(z × 128) + 32768`로 만들고 0–65535로 자른다(UE `LandscapeGrassWeight.usf`).
- **셰이더.** `MeshPass::TerrainGrass = 24`. `Terrain` 정점 입력과 `GrassWeight` 출력이 모두 있는 머티리얼에만 컴파일한다.
- **준비.** 머티리얼 셰이더와 텍스처가 모두 준비돼야 그린다. 아니면 결과 대신 `NotReady`를 돌려준다. 텍스처 mip이 다 올라오지 않은 상태의 값을 저장하지 않는다.
- **실패.** component가 없으면 `NotFound`, 장치 오류면 그 오류다. 요청 하나에 결과가 꼭 하나 온다.

### 55.8 단계와 시험

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| RSI1 | RenderData 형식, `RenderInstanceGroupTable`, 구간 할당기, GPU Scene 행과 버퍼 늘리기 | 장치 없는 시험 1–3 |
| RSI2 | chunk 판정, 구간 입력 묶음, 주 view·그림자·velocity, 머티리얼 공급 | 시험 4–6, 화면 |
| RSI3 | 나머지 소비자(55.5절 테이블), picking | 소비자마다 시험, 화면 |
| RSI4 | 측정, 기준을 넘으면 GPU 펼치기 | 측정값을 이 절에 적음 |
| TNR10 | 55.7절 | 시험 7 |

1. 구간 할당기를 단순 참조 모형과 무작위 대조(겹침 없음, 격리 지킴, 합치기).
2. 부분 갱신, 비우기, 늘리기, 이전 변환, teleport, 행이 모자랄 때 기다렸다 그림.
3. 직교화가 UE 식의 참조 값과 같음(shear 있는 비균일 scale, 음수 scale, 0 축).
4. chunk 판정이 인스턴스마다 판정한 참조 결과를 빠뜨리지 않음.
5. 묶음으로 그린 그림이 같은 인스턴스를 낱개 정적 메시로 그린 그림과 같음(장치마다, 그림자와 velocity 포함).
6. fade, 최소·끝 거리, random, custom data를 색으로 내보내는 머티리얼로 픽셀 값 대조.
7. weight가 1, 2, 3, 6, 32개인 머티리얼의 결과가 소스 weight와 같음, 높이가 heightmap과 같음, WPO가 더해짐, 준비 전 `NotReady`.

### 55.9 결정

| ID | 결정 | 근거 |
|---|---|---|
| MRD30 | 인스턴스마다 GPU Scene 행 하나 | 정점 셰이더, picking, Polyte가 그대로다. 대안(행을 나눈 인스턴스 버퍼)은 메모리가 1/3이지만 모든 소비자를 고친다. 100만 개에 192 MB이므로 측정 뒤 문제가 되면 이전 변환을 나눈다 |
| MRD31 | 연속 구간 | 묶음 값과 custom data 위치를 뺄셈 하나로 찾고, 올리기가 한 번이다 |
| MRD32 | CPU chunk 판정 + GPU 인스턴스 판정 | GPU 판정만 쓰면(UE) compute와 indirect가 없는 장치에서 큰 묶음을 자를 길이 없다 |
| MRD33 | 거리 밖 인스턴스는 정점 셰이더가 버린다 | HZB 단계가 없는 pass와 장치에서도 같은 화면 |
