# 14. 인스턴스를 구간으로 올리기(VS10)

[목차](README.ko.md)

상태: **VS10a는 데모에서 컴파일하고 앞뒤를 쟀다**(14.8절. 엔진 시험은 아직). **VS10b는 구현 중이다**(14.9절). VS10c는 미룬다.

## 14.1 문제

지금은 CPU가 광원마다, 그 광원에 닿는 인스턴스마다 후보 하나(20 byte)를 만들어 프레임마다 올린다(5.5절). 꽉 찬 chunk 하나(64개)가 1280 byte다. CPU가 만들고 옮기는 시간도 인스턴스 수만큼 는다. 나무가 많은 장면에서 이것이 커진다.

UE는 이어진 인스턴스의 구간을 올리고, 인스턴스 하나하나는 GPU가 편다.

| | UE 5.8 | 지금 | 이 장 |
|---|---|---|---|
| 목록의 단위 | 이어진 인스턴스 최대 64개 | 인스턴스 하나 | 이어진 인스턴스 최대 64개 |
| 항목의 크기 | 8 byte | 20 byte | 12 byte |
| 묶음(thread group 하나의 일) | 4 byte | 없음 | 4 byte |
| 여럿이 함께 쓰는 값 | 그리기 명령의 자료에 한 번 | 인스턴스마다 되풀이 | 갈래(14.3절)에 한 번, 16 byte |
| 꽉 찬 chunk 하나, 묶음의 경계에 맞을 때 | 12 byte | 1280 byte | 16 byte |
| 꽉 찬 chunk 하나, 어긋나 둘로 잘릴 때 | 20 byte | 1280 byte | 28 byte |

UE의 근거: `InstanceCullingLoadBalancer.h`(`FPackedItem`, `FPackedBatch`, `Add`), `InstanceCullingLoadBalancer.ush`(`InstanceCullingLoadBalancer_Setup`). 가상 그림자도 같은 것을 쓴다(`VSS/VirtualShadowMapBuildPerPageDrawCommands.usf` 189행).

**바뀌지 않는 것.** 그림, 그리기의 묶음, GPU가 인스턴스마다 하는 시험, 그 뒤의 CS 셋, 머티리얼 셰이더. 편 결과의 집합은 지금의 후보 목록과 같다. 그래서 줄어드는 것은 CPU 시간과 올리는 양이고, 그림자를 그리는 GPU 시간은 그대로다.

## 14.2 UE와 견준 것

**같은 것.** UE도 CPU가 먼저 거른다. 5.8의 ISM은 공간 해시의 칸마다 절두체, 거리, LOD의 화면 크기 범위를 보고 보이는 칸의 구간만 넣는다(`InstanceCullingContext.cpp` 1640행부터, `r.SceneCulling.HierarchicalCPUCulling` 기본 켬). HISM은 스스로 거른 `InstanceRuns`를 준다. 가상 그림자에서는 인스턴스가 하나인 것도 따로 모으지 않고 같은 목록에 넣는다(`ShadowSetup.cpp` 2690행).

| 다른 점 | 까닭 |
|---|---|
| 항목에 맵의 mask(word 하나)가 더 있다 | UE의 메시 경로는 인스턴스를 그 광원의 맵 모두(clipmap의 단계 전부, 점 광원의 여섯 면)와 견준다. 우리는 CPU가 chunk마다 닿는 맵을 이미 안다(8.2절). 버리면 인스턴스마다 닿지 않는 단계까지 투영한다 |
| 인스턴스의 LOD를 CPU가 끝까지 고른다 | UE는 칸 안에서 갈리는 LOD를 GPU가 화면 크기로 거른다. 우리 LOD는 화면의 그리기와 그림자가 함께 쓰는 답(Renderer 55.6절)이라 갈라지면 안 된다 |

## 14.3 자료

CPU가 올리는 입력의 앞부분이 후보에서 묶음, 항목, 갈래의 셋으로 바뀐다. 뒤(그리기 목록, 광원, 카메라, 틀)는 그대로다.

**자리.** 묶음은 word 0에서 시작한다. 항목과 갈래가 시작하는 자리는 상수에 칸 하나(`virtualShadowMeshRuns`)를 더해 준다. 상수는 64 byte에서 80 byte가 된다(한도 128). `virtualShadowMeshSizes.x`는 후보의 수에서 묶음의 수가 된다. 나머지 칸의 뜻은 바꾸지 않으므로, 같은 상수를 읽는 Args와 Sort의 코드는 그대로다.

**갈래(`VirtualShadowMeshGroup`, word 넷).** (광원, 장면 행, LOD의 순번, 컬 방향)마다 하나다. 지형 section과 입자 물체는 저마다 하나다.

| word | 값 |
|---|---|
| 0 | 행의 플래그(`PolyteCullLayout.h`의 24번 bit부터). GPU 행의 자리는 0이다 |
| 1 | 광원 번호 |
| 2, 3 | 그리기 목록의 시작과 수. 수가 0인 갈래는 만들지 않는다 |

**항목(`InstanceRun`, word 셋).**

| word | 값 |
|---|---|
| 0 | 첫 GPU 행(25 bit)과 인스턴스 수(7 bit, 1–64) |
| 1 | 갈래 번호(26 bit)와, 묶음 안에서 앞 항목들의 인스턴스 수(6 bit) |
| 2 | 맵의 mask |

**묶음(word 하나).** 첫 항목의 번호(25 bit)와 항목 수(7 bit, 1–64)다. 인스턴스 64개가 차면 닫고, 넘는 항목은 잘라 다음 묶음에 잇는다. 마지막 묶음만 덜 찰 수 있다.

GPU 행은 24 bit라 첫 칸에 든다.

**칸을 넘을 때.** 갈래나 항목이 칸을 넘으면 `Finish`는 성공하되 목록을 비우고 넘쳤다고 남긴다. `VirtualShadowMeshGpu`가 그것을 보고 `CapacityExceeded`로 실패하므로 8.6절대로 atlas로 돌아간다. `Finish`가 바로 실패하면 안 된다. `BuildShadows`의 오류는 프레임 준비 전체를 실패시켜 화면이 나오지 않는다. 빈 목록이면 부르지 않는 곳(`RendererGpu`의 `addVirtualShadowMeshes`)도 넘침을 먼저 본다. 잘라서 틀린 그림을 내지 않는다.

**구멍.** chunk의 그릴 자리는 64 bit mask다. 켜진 bit가 이어진 곳마다 항목 하나를 낸다. 가장 나쁜 꼴(하나 건너 하나)에서도 인스턴스마다 12 byte라 지금의 20 byte보다 작다. 갈래에 인스턴스가 하나뿐이면(낱개 메시) 12 + 16 byte에 묶음의 몫이 붙어 지금보다 40% 남짓 크다. 낱개 메시가 많은 장면에서 손해인지는 14.8절에서 잰다.

## 14.4 CPU

| 곳 | 지금 | 바뀐 뒤 |
|---|---|---|
| `VirtualShadowCasters` | `MeshCasters`에 인스턴스마다 하나 | `MeshChunks`에 chunk마다 하나: 첫 GPU 행, chunk 번호, 맵 mask, 자리 mask 둘(그대로 그릴 것, 뒤집을 것). 낱개 메시는 자리가 하나인 chunk다 |
| `AddLight` | 후보를 옮기고 인스턴스마다 `OrderOf` | 행마다 (컬 방향, LOD)를 돌며 `자리 & SlotsOf(LOD)`가 0이 아닌 chunk를 모은다. `lods`는 부르는 동안만 살아 있으므로 여기서 나눠야 한다 |
| `Finish` | 후보를 앞으로 당기며 목록을 적음 | 그리기 목록이 빈 갈래를 건너뛰고 갈래, 항목, 묶음을 낸다 |
| `EncodeVirtualShadowMeshInputs` | 칸마다 옮김 | 이미 셰이더의 배치이므로 통째로 복사한다 |

- 자리의 mask는 `RowInstances`에 chunk마다 부르는 함수를 더해 얻는다. 점유, 보이는 chunk, GPU 행을 아직 받지 못한 자리를 보는 규칙이 한 곳에 남는다.
- 보통 메시의 목록을 만드는 데에 인스턴스마다 도는 반복이 남지 않는다. 비용은 chunk의 수와 구멍의 수를 따른다. LOD가 섞인 chunk에서 LOD를 고르는 일(`InstanceLodSelection`)은 여전히 인스턴스마다 돈다. Polyte의 후보는 14.9절에서 바꾼다.
- 그릴 자리가 하나도 없는 chunk는 넣지 않는다. `HasDeforming`은 지금처럼 실제로 넣은 것이 있을 때만 켠다. 그러지 않으면 GPU 행을 기다리는 물체만 있는 광원이 작은 광원의 미루기(13.4절)에 걸린다.
- `Rows()`와 `ViewRows()`(그리지 못한 그리기의 무효화, 5.8절)의 뜻은 그대로다. 행마다의 인스턴스 수는 자리 mask의 bit를 세어 얻는다.

**공용으로 두는 것.** 항목과 묶음을 채우는 일은 그림자와 상관이 없다. `InstanceRunBatcher`(`Add(firstRow, count, group, mask)`, `Finish()`)로 떼고, 비트 배치는 `Shared/InstanceRunLayout.h`에 둔다. 나중에 다른 목록(14.7절)이 같은 것을 쓴다.

## 14.5 GPU

셰이더는 `VirtualShadowMeshCullCompute`만 바뀐다. 묶음마다 thread group 하나를 낸다(dispatch의 수 = 묶음의 수).

1. group의 번호가 묶음의 수보다 크거나 같으면 그만둔다. dispatch를 두 축으로 감싸면 남는 group이 생기고, 그것이 묶음 뒤의 항목을 묶음으로 읽는다.
2. 묶음의 항목이 64개면 thread마다 항목 하나다.
3. 아니면 `groupshared` 배열을 0으로 지우고 기다린다. 첫 값은 정해져 있지 않다. 항목마다 thread 하나가 "앞 항목들의 인스턴스 수" 자리에 자기 번호를 적고, 항목도 `groupshared`에 둔 뒤 기다린다.
4. 항목이 넷보다 적으면 뒤에서부터 차례로 견줘 자기 항목을 찾는다. 꽉 찬 chunk는 거의 모두 여기에 든다. 넷부터는 앞에서부터의 최댓값을 구한다(여섯 번).
5. `첫 GPU 행 + (thread 번호 − 앞의 수)`가 자기 인스턴스다. 항목의 수를 넘으면 그만둔다.
6. 갈래를 읽어 지금의 `MeshCandidate`를 채운다. 그 뒤의 코드(거리, 맵, 가림, 창)는 그대로다.

1–5는 UE의 `InstanceCullingLoadBalancer_Setup`과 같은 차례다.

푸는 코드는 `Private/Scene/InstanceRuns.rsh`에 둔다. 갈래의 번호와 mask까지만 알고, 갈래의 뜻은 부르는 쪽이 안다.

- 한 group에 인스턴스 64개의 일이 모이는 것은 지금과 같다(지금도 group 하나가 후보 64개다).
- dispatch가 축의 한도(65535)를 넘으면 지금처럼 두 축으로 감싼다.

## 14.6 시험

| 시험 | 방법 |
|---|---|
| 편 결과가 같음 | 임의의 장면(낱개, 묶음, 구멍, 뒤집힌 것, LOD가 섞인 chunk, GPU 행을 기다리는 자리, 지형, 입자, 광원 여럿)에서 목록을 펴 (GPU 행, 플래그, 광원, 맵, 그리기)의 집합을 얻고, 장면을 인스턴스마다 직접 돌며 구한 것과 견준다. 빠진 것도 두 번 든 것도 없어야 한다 |
| 묶음 채우기 | 임의의 구간을 넣어 본다: 마지막 말고는 모두 64개, 앞의 수가 맞음, 잘린 구간을 이으면 처음과 같음, 1개·63개·64개·65개의 경계, 칸을 넘으면 실패 |
| 크기 | 낱개, 구멍, 꽉 찬 chunk를 섞어도 `항목 수 ≤ 넣은 구간의 수 + 묶음의 수 − 1`이고 `묶음의 수 = ⌈인스턴스 ÷ 64⌉`다. 인스턴스마다 올리는 방식으로 돌아가면 실패한다 |
| 넘침 | 구간의 한도를 작게 준 `VirtualShadowMeshDraws`가 성공하되 목록을 비우고 넘쳤다고 남기는지 본다. 그 뒤 atlas로 돌아가는 길은 목록이 장치의 버퍼에 들지 않을 때와 같고, 넘침에서 시작해 끝까지 잇는 시험은 아직 없다 |
| GPU | 지금의 자기 시험(`VirtualShadowMeshSelfTest`, `VirtualShadowTerrainSelfTest`)이 CPU 기준 구현과 같은 집합을 낸다. 항목이 1개, 3개, 4개, 63개, 64개인 묶음을 모두 지나게 한다. 지금 자기 시험은 행마다 값이 달라 인스턴스 하나짜리 항목만 나오므로, 값이 같은 이웃 행을 구간 하나로 잇는다. 묶음마다의 항목 수는 아무 맵에도 그리지 않는 구간(mask 0)을 끼워 맞춘다 |
| 그림 | 장면 VS와 VC가 그대로 통과한다 |
| 변이 | 앞의 수를 하나 어긋나게, 뒤집힌 자리를 빼지 않게, 맵 mask를 행의 것으로 바꿈. 셋 다 시험이 잡는다 |

CPU 기준 구현(`VirtualShadowMeshReference`)은 목록을 펴는 함수 하나를 거쳐 지금의 코드를 그대로 쓴다. 후보를 직접 보는 시험(`VirtualShadowMeshDrawsTests`, `VirtualShadowMeshReferenceTests`, `VirtualShadowViewDrawsTests`, `RendererVirtualShadowsTests`)도 그 함수로 편 것을 본다. `RendererGpuVirtualShadowTests`는 후보의 수(3)로 dispatch를 알아보므로 묶음의 수로 고친다.

## 14.7 단계

| 단계 | 내용 | 시작하는 조건 |
|---|---|---|
| VS10a | 보통 메시의 가상 그림자(이 장) | 14.8절의 측정 |
| VS10b | Polyte의 후보(`PolyteMapCandidate`, 인스턴스마다 12 byte)도 같은 구간으로 | 14.9절. UE와 견주었고, CPU 표본이 까닭이다 |
| VS10c | 화면과 CSM의 인스턴스 목록(그리기마다 인스턴스 번호 4 byte, GPU가 거르면 4 byte 더) | 설계는 [Renderer 55.10절](../Renderer/55-InstancedMeshDesign.ko.md)에 있다. 렌더 스레드가 프레임을 묶는 것을 확인했다(2027-01-02) |

## 14.8 측정

구현 앞뒤를 같은 장면, 같은 시각에서 견준다. Showcase의 활공 구간을 쓴다.

| 잴 것 | 볼 것 |
|---|---|
| 프레임마다 올리는 양, 버퍼의 이름마다 | 가상 그림자의 몫과, 나머지에서 큰 것 |
| 렌더 lane에서 `VirtualShadowCasters::Collect`, `VirtualShadowMeshDraws`, 입력 쓰기의 시간 | 인스턴스마다의 반복이 쓰던 시간 |
| 후보의 수: 보통 메시의 낱개, 보통 메시의 묶음, Polyte | 이 장이 줄이는 것은 가운데뿐이다. Polyte가 많으면 VS10b를 함께 한다 |
| 업로드 ring을 기다린 횟수 | ring을 키운 것(RenderBase 개정 130)만으로 풀린 몫 |
| `VirtualShadowMeshCull`의 GPU 시간 | 늘지 않아야 한다 |

- 이름마다의 양은 render graph의 `UploadBuffer`가 기록을 켰을 때만 더해 trace에 남긴다. 꺼져 있으면 비용이 없다. 지금은 합계를 ring이 돈 횟수로 어림할 수밖에 없으므로 이것을 먼저 만든다.
- 데모에는 앞뒤를 재서 빨라진 것을 확인한 뒤 넣는다.

**결과(2027-01-02, RTX 3070 Ti, 3440×1440, 데모의 활공, Epic, 앞뒤 두 번씩).** 프레임 간격 / GPU 시간의 중앙값(ms)이다.

| 구간 | 앞 | 뒤 |
|---|---|---|
| 4–8초 | 45.5/27.4, 43.7/27.0 | 29.9/26.3, 30.2/27.6 |
| 8–12초 | 47.0/28.9, 46.3/29.1 | 30.2/28.4, 29.8/28.6 |
| 20–24초 | 39.4/28.5, 38.9/28.1 | 28.4/27.6, 28.5/27.9 |
| 28–32초 | 37.2/19.8, 36.4/19.7 | 22.8/20.1, 22.1/20.3 |

- CPU가 묶던 9–17 ms가 1–3 ms로 줄어 GPU가 묶는다. 늘어난 pass(`VirtualShadowSortMeshes`)의 중앙값은 0.08 ms다.
- 그래서 VS10c와 이름마다의 양을 재는 기능은 미룬다. VS10b도 미루었으나, 그 뒤의 CPU 표본에서 큰 몫임이 드러나 거두었다(14.9절). 다음에 줄일 것은 그리는 GPU 시간이다(4.1절 VSD30).
- 가장 느린 프레임은 앞 270/264, 뒤 362/277 ms로 남아 있다. 이 장이 고치는 것이 아니다.
- 숲의 그림자는 앞뒤가 같다(960×540, 활공 140–190초). 밝기가 12 넘게 달라진 화소는 프레임마다 많아야 0.01%이고, 같은 exe에서 캐시만 껐다 켠 차이와 같은 크기다. 갑판과 190초 뒤는 보지 않았다.

## 14.9 Polyte의 후보(VS10b)

**먼저 잰 값(2027-01-02, 데모의 활공, Ridge, Development).** render lane은 프레임마다 30.9 ms다. 스택 표본 678개의 비율에 프레임 시간을 곱했다.

| 하는 일 | ms |
|---|---|
| `VirtualShadowCasters::AppendPolyte`: 인스턴스마다 8 byte를 적는다. 그 가운데 배열이 자라며 옮기는 것이 2.7 | 4.9 |
| `PolyteVirtualShadowBatch::Build`: 그것을 12 byte 후보로 다시 적는다 | 2.05 |
| `PolyteCullGpu::CreateLists`: 후보를 올린다 | 0.77 |
| `MapInstancesOf`: 후보를 모두 훑어 맞는지 보고 보류할 자리의 수를 센다 | 1.05 |
| 합 | 8.8 |

넷 모두 인스턴스마다 돈다. 목표는 같은 장면에서 합이 1 ms 아래인 것이다.

**UE와 견준 것.** UE의 Nanite도 그림자에서 인스턴스를 하나씩 올리지 않는다.

| | UE 5.8 | 이 절 |
|---|---|---|
| 단위 | 장면을 나눈 칸 안의 chunk. 최대 64개 | 묶음의 chunk. 최대 64개 |
| group 하나의 일 | `FInstanceCullingGroupWork`: view 묶음, chunk, 볼 view의 mask. 12 byte | 묶음 4 byte와 구간마다 12 byte: 첫 행과 수, 첫 view와 플래그, 맵의 mask |
| 번호가 이어지지 않은 인스턴스 | 그런 chunk만 번호 64개를 GPU에 늘 둔다(`InstanceIds`). 이어진 chunk는 첫 번호만 든다 | 구간 여럿이 묶음 하나에 든다 |
| 낱개 물체 | 같은 칸에 함께 든다 | 인스턴스가 하나인 구간 |
| chunk를 맵과 견주는 곳 | CPU나 GPU(`SceneCulling`) | CPU(worker). 지금과 같다 |

UE의 근거: `SceneCullingDefinitions.h`의 `FInstanceCullingGroupWork`와 `INSTANCE_HIERARCHY_MAX_CHUNK_SIZE`, `SceneCulling.ush`의 `UnpackChunkInstanceId`, `NaniteInstanceCulling.usf`의 `ActiveViewMask` 반복.

장면의 칸을 GPU가 거르는 것은 들이지 않는다. 표본에서 chunk를 고르는 몫은 작고, 줄일 것은 인스턴스마다의 반복이다.

**자료.** `InstanceRun`(14.3절)을 그대로 쓴다. 표가 따로 필요 없다. payload 26 bit에 모두 든다.

| payload의 bit | 값 |
|---|---|
| 0–11 | 광원의 첫 view(`PolyteMaxCullViews` 4096) |
| 12–19 | 행의 플래그 8 bit(`PolyteCullLayout.h`의 24번 bit부터) |

mask는 지금처럼 그릴 맵이다. 버퍼 하나에 묶음, 구간의 차례로 둔다. 구간은 묶음의 수만큼 뒤에서 시작하므로 상수의 칸을 늘리지 않는다. `polyteControl.y`는 Main에서 후보의 수가 아니라 묶음의 수가 된다.

**CPU.**

| 곳 | 지금 | 바뀐 뒤 |
|---|---|---|
| `VirtualShadowCasters::Polyte` | 인스턴스마다 `VirtualShadowCaster` | chunk마다 `VirtualShadowPolyteChunk`: 첫 GPU 행, 플래그, 맵 mask, 자리 mask. 컬 방향은 나누지 않는다 |
| `RendererVirtualShadows` | 광원마다의 목록을 배열 하나에 이어 붙인다 | 같다. chunk를 이어 붙인다 |
| `PolyteVirtualShadowBatch` | 후보의 배열 | `InstanceRunBatcher`. 광원마다 chunk의 구간을 넣고 끝에서 닫는다 |
| `PolyteVirtualShadowInputs` | 후보 | 묶음과 구간 |
| `MapInstancesOf` | 후보마다 | 구간마다. 인스턴스의 수를 곱한다. 맞는지 보는 일은 그대로 둔다 |

`PolyteVirtualShadowBatch`는 `PolyteVirtualShadowGpu`가 들고 있어 배열을 프레임마다 새로 키우지 않는다.

**GPU.** `PolyteInstanceCullCompute`의 가상 그림자 쪽에서 Main과 All만 `ExpandInstanceRuns`로 편다. Post는 지금처럼 보류 목록을 번호로 읽는다. 단계는 root 상수라 group 안에서 갈리지 않는다. 편 뒤의 일은 같다. 머티리얼 셰이더는 바뀌지 않아 엔진 셰이더만 다시 쿠킹한다.

**바뀌지 않는 것.** 그리는 인스턴스와 맵의 집합, 보류할 자리의 수, 그림, GPU 시간. 후보의 차례도 같다(광원, 장면 행, chunk, 자리).

**칸을 넘을 때.** `Build`가 `CapacityExceeded`로 실패한다. 할당에 실패한 때와 같은 길이다. 구간이 2²⁵개(올리는 양 400 MB)를 넘어야 하므로 따로 돌아가는 길을 두지 않는다.

**시험.**

| 시험 | 방법 |
|---|---|
| 편 집합이 같음 | 낱개, 묶음, 구멍, 광원 여럿에서 묶음을 펴 (행과 플래그, view, 맵)을 얻고, 장면의 인스턴스를 직접 돌며 구한 것과 차례까지 견준다 |
| 크기 | 이어진 인스턴스 400개가 chunk마다 하나로 나온다. 인스턴스마다 적는 방식으로 돌아가면 실패한다. 구간의 수는 14.6절의 시험이 본다 |
| dispatch의 수와 보류할 자리 | 인스턴스 8,321개를 131개의 묶음으로 넣는다. group의 수와 `polyteControl.y`가 131이고, 보류할 자리가 인스턴스와 맵의 짝의 수다 |
| 잘못된 입력 | mask 0이나 광원의 맵을 넘는 mask면 `InvalidArgument`다 |
| GPU | 장면 POLYTE의 가상 그림자 검사가 그대로 통과한다. 첫 광원은 낱개와, 메시가 없어 버려지는 행 64개를 넣어 구간 64개짜리 묶음과 둘째 묶음을 지난다. 나머지 광원은 플래그가 같은 이웃 행을 잇는다 |
| 변이 | 앞의 수를 어긋나게, 플래그를 한 칸 밀리게, 구간의 시작을 어긋나게, 보류할 자리에서 인스턴스의 수를 빼게, group의 수를 64로 나누게 바꿈. 모두 시험이 잡는다 |

**움직이는 층에 무엇이 있는가.** 길가에서는 쓰는 2,313쪽 가운데 1,458쪽을 프레임마다 다시 그린다. 이때 정적 층에 들지 못한 인스턴스의 수를 까닭별로 trace에 남긴다.

| 카운터 | 세는 것 |
|---|---|
| `virtual_shadow.casters.still` | 정적 층에 그린다 |
| `virtual_shadow.casters.offset_by_distance` | 끄는 거리가 있는 WPO. 가까운 맵에서만 움직인다 |
| `virtual_shadow.casters.deforming` | 늘 변한다 |
| `virtual_shadow.casters.moving` | 그 밖(움직이는 물체, GPU 행을 일부만 받은 묶음). 행이 하나도 없는 물체는 그리지 않으므로 세지 않는다 |

Polyte와 보통 메시를 함께 세고, 광원마다 더한다. 나무인지 풀인지는 렌더러가 알지 못한다. 까닭별로 큰 것을 찾은 뒤 콘텐츠를 하나씩 꺼 보고 가린다.

**남는 것.** `SelectRows`와 행마다의 일은 낱개 물체의 수를 따른다. VS10b 뒤에 다시 표본을 떠서 크면 나눈다.
