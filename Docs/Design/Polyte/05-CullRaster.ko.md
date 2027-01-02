# 5. culling과 래스터

## 5.1 한 프레임의 순서

1. **요청 처리와 page 올리기**(4장)
2. **Main pass.** 이전 프레임 HZB로 보이는 인스턴스 → 계층 노드 → cluster를 고르고 래스터한다. 가려졌다고 본 것은 세 단계(인스턴스·노드·cluster) 각각의 보류 목록에 둔다.
3. **깊이 내보내기 1.** visibility buffer의 깊이를 장면 깊이에 쓴다.
4. 보통 메시의 depth prepass를 같은 장면 깊이에 그린다.
5. **현재 HZB.** 합친 깊이로 만든다.
6. **Post pass.** 보류 목록만 현재 HZB로 다시 판정해 보이는 것을 같은 visibility buffer에 더 그린다.
7. **깊이 내보내기 2.** 더 그린 픽셀의 깊이, 그리고 스텐실·velocity(6.1절).
8. 머티리얼 셰이딩(6.2절)

Polyte 인스턴스는 이 순서에서 보통 메시의 1차 depth prepass와 함께 돈다. 이 순서는 Renderer 5장의 V1–V4 두 단계 구조와 같다. 이전 HZB에서 탈락한 것을 버리지 않으므로 카메라가 갑자기 움직여도 구멍이 없다. 카메라가 끊기거나 이전 HZB가 없으면 Main pass가 가림 판정 없이 모두 그리고 Post pass는 없다.

### 5.1.1 view에서 후보 고르기

렌더러는 view마다 V1이 고른 행을 둘로 나눈다. 아래를 모두 만족하면 Polyte 후보이고, 나머지는 보통 메시로 그린다.

- view: `RenderPath::Deferred`이고 Wireframe이 아니며 하늘 메시만 그리는 view가 아니다
- 메시: Polyte 데이터가 있고 루트 page가 올라와 있다
- 행: 1.3절의 플래그와 머티리얼 조건, 메인 pass에 그림, 섹션 상태 표의 자리가 있음, 머티리얼 래스터가 필요 없음(PYD23)
- GPU Scene 행이 있고 24비트 안이다

후보는 depth prepass, velocity, base pass의 항목을 만들지 않고 인스턴스 가림 후보에도 들어가지 않는다. 그림자는 PY9a부터 5.8절로 그린다. custom depth, 집기, 선택은 PY9b부터 5.8.3절로 그린다. 카드 캡처는 PY9c부터 5.8.4절로 그린다.

GPU가 그리지 못하는 일이 생기면(셰이더 없음, page와 표 버퍼를 포함한 할당 실패, 용량 상한) 그 프레임의 후보는 비고, `RendererPolyte`가 Error를 한 번 내고 자기를 끈다. 다음 프레임부터 모두 대체 메시다(PYD24). 엔진 셰이더를 다시 열면(장치 자원 재생성, 셰이더 다시 읽기) 다시 켠다. Polyte의 GPU 자원 오류는 장면의 다른 pass를 멈추지 않는다.

## 5.2 view

culling은 view 여럿을 한 번에 받는다(`PolyteCullViews` 표, 최대 4096). 메인 view 하나, 그림자 cascade·cube 면·spot, 카드 캡처가 모두 같은 경로다. view마다 이동 행렬, 이전 행렬, 대상 사각형, HZB 사각형, LOD 배율, 가까운 평면, 플래그(HZB 시험, 가까운 평면 자르기, 앞뒤 뒤집기, 거리 culling)를 가진다. 좌표는 렌더러의 카메라 상대 규칙(큰 좌표 나눔)을 따른다.

## 5.3 LOD 고르기

cluster 하나는 아래 두 조건이 함께 참일 때 그린다.

- 자기 오차가 허용 오차 이하다(또는 "지금은 잎"이다)
- 부모 오차가 허용 오차보다 크다

허용 오차 비교는 LOD 구를 화면에 투영한 최소 배율로 한다. 구 전체에서 가장 가까운 점과 가장 비스듬한 각을 쓰는 UE 식(`NS/NaniteCullingCommon.ush` `GetProjectedEdgeScales`)이다. 직교 투영은 배율 1이다. 인스턴스 배율은 오차에 최소 축 배율을 곱한다.

`LODScale = (투영 배율 · view 높이 / 2) / maxPixelsPerEdge`이고 `render.polyte.max_pixels_per_edge`의 기본값은 1이다. 업스케일러를 쓸 때는 렌더 해상도 기준이다(UE와 같다). 화질 배율(4.5절)은 `maxPixelsPerEdge`를 나눈다.

식은 노드와 cluster가 같은 셰이더 함수(`Polyte/PolyteCull.rsh`)로 계산하고 `precise`를 붙인다. 두 가지를 더한다.

- 안쪽 칸은 투영 배율을 1/1024 줄여서 비교한다. 안쪽 칸의 구는 잎의 구를 감싸지만 반올림 때문에 잎은 통과하고 안쪽은 탈락하는 일이 생길 수 있다. 그러면 구멍이 난다. UE에는 없는 여유다.
- 최소 축 배율은 0이 되지 않게 아주 작은 값으로 막는다. 한 축을 0으로 누른 물체에서 뿌리의 무한대 오차와 0을 곱하면 NaN이 되어 물체가 사라지기 때문이다.

노드의 칸은 최대 부모 오차로만 거른다. 최소 오차로도 거르려면 "지금은 잎"인 cluster가 든 칸은 빼야 한다. 최소 오차가 허용 오차보다 커도 그 cluster는 그리기 때문이다.

스플라인 메시는 구, 상자, 오차를 휜 뒤의 값으로 바꾸어 같은 식에 넣는다. 구의 포함 관계가 남도록 반지름에는 휘는 함수의 거리 배율 상한을 곱한다(Renderer 56.10.2절).

같은 부모 묶음에서 나온 cluster는 구와 오차가 같으므로 모두 같은 답을 낸다. 셰이더의 부동소수 계산도 같아야 하므로 계층 잎 칸과 cluster 머리는 **같은 값을 같은 인코딩으로** 가진다. half로 줄인 부모 오차는 잎 칸에서만 쓰고 cluster의 자기 오차와 비교하는 쪽도 같은 half 값을 쓴다.

## 5.4 순회

인스턴스 culling이 루트 노드를 후보 목록에 넣고, 계층은 **단계마다 간접 dispatch 하나**로 내려간다. 간접 인자의 다음 단계 그룹 수를 셰이더가 채운다. 최대 깊이는 등록된 메시의 가장 깊은 트리이고 상한은 32다. 끝나지 않고 기다리는 스레드를 쓰는 방식(persistent thread)은 GPU가 진행을 보장하지 않으며 UE도 기본으로 끈다(`r.Nanite.PersistentThreadsCulling` 0).

| 목록 | 기본 용량 | 넘치면 |
|---|---|---|
| 노드 후보 | 2 Mi | 그 프레임에 넘친 노드를 버리고 통계에 적는다. 다음 프레임 용량을 두 배로 한다(상한은 CVar) |
| cluster 후보 | 4 Mi | 같음 |
| 보이는 cluster | 2 Mi | 같음 |

항목은 word 셋(12 byte)이므로 처음 용량은 모두 96 MiB다. UE의 고정 용량(후보 16 Mi, 보이는 것 4 Mi)은 3 GiB 장치에서 크다. Rocks는 작게 시작해 자란다(PYD10). 넘침은 조용하지 않다: 처음 넘칠 때 Warning을 한 번 낸다.

### 5.4.1 입력

인스턴스 후보는 CPU 가시성 V1이 view마다 고른 목록이다(PYD15). 그 가운데 Polyte로 그리는 것의 GPU Scene 행과 view 번호를 word 둘로 올린다. 첫 word의 최상위 bit는 "늘 보임"이다: 경계를 믿을 수 없는 인스턴스(변위 한도 없는 WPO)와 custom depth 인스턴스는 화면 밖과 가림을 시험하지 않는다. V1의 규칙(숨김, 그리기 거리, 소유자 보기 등)이 그대로 적용되므로 GPU에서 다시 만들 것이 없다. 인스턴스 메시(ISM)는 인스턴스마다 GPU Scene 행이 하나이므로, chunk 판정이 고른 인스턴스마다 후보 하나를 올린다(PYD42). 인스턴스의 그리기 거리만은 GPU에서 본다(5.4.3절).

view는 float4 스물한 행이다(`Shared/PolyteCullLayout.h`): 현재와 이전의 translated world → clip, 카메라 위치(상위와 하위로 나눔), 가까운 평면, `LODScale`, 하드웨어 기준 배율, 보는 방향, 플래그, 화면 크기와 HZB 크기, 투영의 M22·M32, HZB mip 수, 인스턴스의 그리기 거리를 재는 카메라의 수와 위치 넷.

### 5.4.2 목록

항목은 word 셋이다: GPU Scene 행과 플래그, 가리키는 것(노드 번호와 자식 마스크, 또는 cluster 자리), view 번호.

노드 목록과 cluster 후보 목록은 저마다 버퍼 하나이고 Main은 앞에서부터, Post는 뒤에서부터 쓴다. 넣을 때는 합계 카운터를 먼저 올려 용량 안일 때만 자기 쪽 카운터를 올린다. 그래서 두 쪽이 만나지 않고, 합계 카운터의 마지막 값이 필요한 용량이 된다. 보이는 cluster 목록도 같은 방식으로 소프트웨어 래스터 것은 앞에서부터, 하드웨어 것은 뒤에서부터 쓴다. Post는 Main의 뒤에 이어 쓰고, Post가 시작할 때의 두 카운터 값을 적어 두어 래스터가 Post에서 더해진 것만 그린다.

목록에는 쓰지 않은 자리가 남는다. 버퍼는 재사용한 메모리라 그 자리에는 다른 pass의 옛 값이 있을 수 있고, 소프트웨어 cluster가 없는 프레임에는 0번도 그렇다. 그래서 할 일이 없는 스레드는 목록에서 읽은 값을 주소로 쓰지 않는다. 범위를 확인한 뒤에 읽거나, 항목을 통째로 0으로 바꾼 뒤에 page를 읽는다. 0번 page 자리는 cluster가 있는 프레임이면 늘 버퍼 안이다. D3D는 버퍼 밖 읽기에 0을 주어 잘못이 드러나지 않지만, Vulkan은 `robustBufferAccess` 없이는 결과를 정하지 않는다.

### 5.4.3 pass

| 차례 | CS | 일 |
|---|---|---|
| 1 | `PolyteInstanceCullCompute` | 인스턴스 상자를 시험하고 뿌리 노드를 넣는다. Main에서 가려진 인스턴스는 보류 목록에 둔다 |
| 2 | `PolyteCullArgsCompute` + `PolyteNodeCullCompute`, 단계 수만큼 | 단계의 구간 [시작, 끝)을 정하고 노드의 자식마다 thread 하나로 시험한다. 안쪽 칸은 자식 노드를, 잎 칸은 cluster를 넣는다 |
| 3 | `PolyteCullArgsCompute` + `PolyteClusterCullCompute` | cluster마다 오차·화면 밖·가림을 시험하고 래스터 방식을 골라 보이는 목록에 넣는다 |

Post는 같은 셋을 보류한 것으로 다시 한다. Main이 보류한 노드와 cluster가 이미 뒤쪽 목록에 있으므로 단계 수도 같다. 보류한 것의 LOD 시험은 Main과 같은 답이라 표시를 두지 않고 처음부터 다시 시험한다(PYD17).

묶음의 인스턴스는 상자 시험 앞에서 그리기 거리를 본다(UE `NaniteCullingCommon.ush`의 `DrawDistance`). view의 거리 카메라 가운데 어느 것에서도 범위 안이 아니면 노드도 보류도 넣지 않는다. "늘 보임"인 것도 같다. 카메라가 없는 view(카드)는 거리로 자르지 않는다. 직교 화면도 자기 카메라에서 잰다(Renderer 55.5절, MRD47).

상자 시험은 UE 순서다: 현재 변환으로 화면 밖과 픽셀 중심을 덮는지를 보고, Main이면 이전 변환과 이전 HZB로, Post면 현재 변환과 현재 HZB로 가림을 본다. 이전 상자가 가까운 평면에 걸치거나 앞뒤 평면 밖이면 가림이 아니다. 이전 화면의 옆으로 벗어난 상자는 화면 가장자리로 눌러 시험하고, 틀리면 Post가 되살린다. 사각형·mip·4×4 표본 계산은 인스턴스 가림(Renderer 27.3절)과 같은 식이라 `Scene/HzbOcclusion.rsh` 하나로 함께 쓴다.

HZB는 view 하나의 것 하나를 묶는다. 그림자처럼 HZB가 없는 view는 플래그로 가림을 끄고, 그런 view만 있는 호출은 Main 하나만 돈다.

### 5.4.4 통계와 용량

카운터 버퍼를 프레임 끝에 RGBA8 텍스처로 옮겨 기존 텍스처 readback으로 읽는다. light grid 넘침과 Radia 되먹임이 쓰는 길이고, 버퍼 readback(PYR2)은 필요 없다(PYD18). 읽은 값은 몇 프레임 늦다. 합계가 용량을 넘었으면 다음 프레임부터 그 목록을 필요한 만큼 두 배씩 늘리고 `render.polyte.max_nodes`, `render.polyte.max_candidate_clusters`, `render.polyte.max_visible_clusters`에서 멈춘다. 상한에서도 넘치면 CVar 이름을 담은 Warning을 한 번 낸다.

## 5.5 래스터 고르기

cluster마다 둘 중 하나를 고른다.

- **하드웨어**: 투영한 가장 긴 모서리가 `render.polyte.min_pixels_per_edge_hw`(기본 32, 1–64)보다 크거나, 가까운 평면에 걸친다
- **소프트웨어**: 나머지. compute가 삼각형을 직접 채운다

모서리의 투영 길이는 LOD 구에서 가장 작은 거리로 어림한 위쪽 한계다. 그래서 소프트웨어로 가는 삼각형은 어느 축으로도 한계 픽셀보다 넓지 않다. 한계의 최댓값이 64인 것은 정수 계산이 32비트에 들게 하기 위해서다(PYD21).

`render.polyte.compute_raster`(기본 켬, UE `r.Nanite.ComputeRasterization`)를 끄면 `Auto`인 view의 모든 cluster가 하드웨어로 간다. 그림은 같다. 그림이 이상할 때 어느 래스터의 탓인지 가르고 비용을 견줄 때 쓴다.

### 5.5.1 정점

두 방식은 같은 함수(`Polyte/PolytePage.rsh`, `Polyte/PolyteRaster.rsh`)로 같은 차례로 정점을 구하고 모두 `precise`를 붙인다. 격자 위치를 풀고, GPU Scene의 현재 변환과 카메라 위치의 상위와 하위로 translated world를 만들고, view의 clip 행렬(jitter 포함)을 곱한다. 이웃 cluster가 서로 다른 방식으로 그려져도 같은 정점은 같은 clip 값이다.

### 5.5.2 소프트웨어

thread group 하나(64 thread)가 cluster 하나를 맡는다. 정점을 모두 변환해 groupshared에 두고, 그다음 thread마다 삼각형을 최대 둘씩 채운다.

1. NDC를 화면 픽셀로 바꾸고 1/256 단위로 반올림한다. 하드웨어와 같은 16.8 고정소수다. D3D11부터는 이 정밀도가 정해져 있고, Vulkan은 `subPixelPrecisionBits`가 8 이상인지 확인한다. 아니면 `PolyteCaps::supported`가 거짓이다.
2. 넓이의 부호로 앞뒤를 정한다. 뒤집는 조건은 음수 배율과 view의 뒤집기다. 뒷면이고 양면이 아니면 버린다. 양면이면 두 정점을 바꿔 같은 식을 쓴다. 넓이 0은 버린다.
3. 정점에서 상자를 구해 픽셀 중심이 들 수 있는 범위로 줄이고 view 사각형으로 자른다.
4. 상자의 첫 픽셀 중심을 원점으로 옮긴 정수 모서리식 셋을 만든다. 왼쪽과 위 모서리가 아니면 1을 뺀다. 상자가 4픽셀보다 넓으면 줄마다 시작과 끝을 나눗셈으로 구하고, 아니면 모두 본다.
5. 깊이는 화면에서 선형인 device Z를 무게중심 좌표로 보간한다.

정점 뒤의 계산은 `PolyteRasterTriangle.rsh`(정점을 그룹이 나눠 옮기는 부분은 `PolyteRasterGroupTriangle.rsh`), brick은 `PolyteRasterVoxels.rsh`에 있고 가상 그림자의 소프트웨어 래스터(VirtualShadows 12장)와 함께 쓴다. 화소를 쓰는 함수(`WritePolyteRasterPixel`)와 자르는 사각형만 쓰는 쪽이 정한다.

모서리식이 정수라서 이웃한 두 삼각형이 같은 픽셀을 함께 채우거나 함께 놓치지 않는다. UE는 같은 식을 float로 계산한다.

### 5.5.3 하드웨어

cluster마다 인스턴스 하나이고 정점은 384개다. 간접 그리기 한 번이 모두 그린다. VS는 `SV_InstanceID`로 보이는 목록의 뒤쪽 항목을, `SV_VertexID`로 삼각형을 찾아 page에서 읽는다. 삼각형 수를 넘은 정점과 숨긴 섹션의 정점은 NaN 위치를 내서 버리게 한다.

PS는 색 대상 없이 visibility buffer에 `InterlockedMax`한다. 장면 깊이를 `[earlydepthstencil]`로 붙이고 GreaterEqual로 시험하며 쓰지 않는다(PYD19). 첫 그리기가 장면 깊이를 0으로 지운다. Post에서는 이미 그려진 것 뒤의 픽셀이 여기서 걸러진다. 뒷면은 파이프라인이 아니라 PS가 `SV_IsFrontFace`로 버린다(PYD20). 그래서 양면인 섹션과 아닌 섹션이 한 번의 그리기에 섞일 수 있다.

메시 셰이더 경로는 나중 최적화다.

### 5.5.4 pass

| 차례 | 셰이더 | 일 |
|---|---|---|
| 1 | `PolyteClearCompute` | Main만. visibility buffer를 0으로 지운다 |
| 2 | `PolyteRasterArgsCompute` | 이번 단계에 더해진 두 구간으로 간접 dispatch와 간접 그리기 인자를 만든다. Main의 구간은 0부터이고 Post는 Main이 적어 둔 두 카운터부터다 |
| 3 | `PolyteRasterSoftwareCompute` | 목록 앞쪽 cluster마다 group 하나 |
| 4 | `PolyteRasterHardwareVertex`·`Pixel` | 목록 뒤쪽 cluster마다 인스턴스 하나 |
| 5 | `PolyteRasterVoxelVertex`·`Pixel` | voxel을 가진 메시가 그릴 후보에 있을 때만. 하드웨어 쪽 voxel cluster마다 인스턴스 하나([10.6.3절](10-Voxel.ko.md)) |

Group 수가 65535를 넘을 수 있으므로 인자는 `ComputeDispatch.rsh`의 접기 규칙을 쓴다. 한 번의 래스터는 view 하나다. 그림자처럼 view가 여럿인 경우는 5.8절이다. culling 객체는 한 프레임에 여러 view가 차례로 쓰고, 카운터는 프레임마다 view 하나씩 돌아가며 읽는다.

visibility buffer는 view의 렌더 크기이고 원점은 view 사각형의 왼쪽 위다. 하드웨어 래스터가 붙이는 장면 깊이는 여러 view가 나눠 쓰는 대상일 수 있으므로 viewport를 view 사각형으로 두고, 픽셀 셰이더가 사각형의 시작을 빼서 적는다. 내보내기 pass도 같은 viewport를 쓰고 같은 값을 빼서 읽는다.

 용량은 한 번이라도 넘친 view에 맞춰 자란다.

`PolyteRasterGpu`가 이 pass들을 소유하고 `PolyteCullOutput`을 받는다. 시험은 강제 방식(`PolyteRasterMode`: 섞음, 소프트웨어만, 하드웨어만)을 준다. culling이 방식을 고르므로 강제는 cluster culling의 배율로 한다. 소프트웨어만은 가까운 평면에 걸친 cluster가 없는 장면에서만 쓴다.

## 5.6 visibility buffer

`R64Uint` 이미지 하나다. 위 32비트는 reversed-Z 깊이의 float bit, 아래 32비트는 `보이는 cluster 번호 + 1`(25비트)과 삼각형 번호(7비트)다. `InterlockedMax`가 깊이 시험을 겸한다. 0은 빈 픽셀이다. 깊이가 같으면 번호가 큰 쪽이 이기므로 결과는 GPU 실행 순서와 무관하다.

보이는 cluster 번호는 목록의 자리(0부터 용량 − 1까지)다. 양 끝에서 쓰는 목록이라 소프트웨어와 하드웨어가 겹치지 않는다. 그래서 `render.polyte.max_visible_clusters`의 상한은 2^25 − 1이다.

배치와 부호화는 `Shared/PolyteVisibilityLayout.h`와 `Polyte/PolyteVisibility.rsh`가 정한다. 읽는 pass는 `Texture2D<uint2>`(아래 word, 위 word)로 읽는다. 64비트 형식을 샘플할 수 없는 Vulkan 장치가 있기 때문이다([PixelFormat](../PixelFormat/README.ko.md) 8.5절). 픽셀에서 표면을 되찾는 순서는 cluster 번호 → 목록 항목(GPU Scene 행, cluster 자리, view) → page의 삼각형 → 정점 셋이다.

깊이만 필요한 view는 visibility buffer를 쓰지 않는다(5.8절).

### 5.6.1 무게중심 좌표

`PolyteBarycentrics`는 세 정점의 clip 위치와 픽셀의 NDC에서 원근이 맞는 무게중심 좌표를 구한다. 먼저 각 정점을 픽셀 기준으로 옮긴다: `offset = clip.xy − ndc · clip.w`. 한 정점의 무게는 나머지 두 `offset`의 2차원 외적이고, 셋의 합으로 나눈다. 정점을 (x, y, w) 벡터로 보고 세 외적을 내적하는 식과 수학적으로 같지만, 그 식은 픽셀 크기의 삼각형에서 거의 같은 큰 수를 빼므로 쓰지 않는다. w로 나누지 않으므로 w가 음수인 정점이 있어도(가까운 평면에 걸친 삼각형) 맞다. 결과를 쓰는 곳은 velocity(6.1절)와 PY7의 정점 속성이고, 화면 기울기는 PY7에서 더한다.

## 5.7 머티리얼 래스터

깊이를 머티리얼이 정하는 섹션은 고정 기능 래스터로 그릴 수 없다. WPO(정점), Masked의 opacity mask와 pixel depth offset(픽셀)이 그렇다. 양면은 여기 들지 않는다. 섹션 상태의 bit로 정한다(PYD20).

이런 섹션은 **하드웨어 래스터로만** 그린다(PYD31). 셰이더는 정점 입력 `Polyte`로만 컴파일하는 머티리얼 셰이더 `PolyteMaterialRasterVertex`·`PolyteMaterialRasterPixel`이다(PYD34). 머티리얼 함수와 mask·offset 규칙은 보통 메시의 depth pass와 같은 것을 부른다. UE는 머티리얼마다 compute 래스터도 만든다. 작은 삼각형이 많은 잎사귀에서 빠르지만, 머티리얼마다 셰이더가 하나 더 생기고 opacity mask의 기울기도 스스로 구해야 한다. 최적화로 남긴다.

### 5.7.1 bin

래스터 bin의 번호는 셰이딩 bin의 번호를 그대로 쓴다(PYD32). 셰이딩 bin의 키에 머티리얼이 있으므로 같은 bin의 삼각형은 같은 래스터 셰이더를 쓴다. 그리기 플래그만 다른 bin이 둘로 나뉘지만 번호 표, 쓰는 bin의 집합, 넘침 처리를 다시 만들지 않는다.

섹션 상태의 bit `PolyteSectionMaterialRaster`가 "고정 기능으로 그리지 않음"이다. 소프트웨어와 하드웨어 고정 래스터는 이 bit가 선 섹션의 삼각형을 건너뛴다. cluster 하나에 두 종류가 섞이면 고정 래스터와 머티리얼 래스터가 저마다 자기 삼각형만 그린다.

### 5.7.2 pass

view의 bin 가운데 머티리얼 래스터가 필요한 것이 있을 때만, Main과 Post마다 고정 래스터 뒤에 돈다. 깊이 내보내기는 그 뒤에 한 번이다.

| 차례 | 셰이더 | 일 |
|---|---|---|
| 1 | `PolyteMaterialClusterCountCompute` | 이번 단계에 더해진 cluster(목록의 앞쪽과 뒤쪽 두 구간)마다, 그 안의 서로 다른 머티리얼 래스터 bin의 cluster 수를 1 늘린다 |
| 2 | `PolyteMaterialClusterArgsCompute` | bin마다 목록 자리를 나누고 간접 인자 `{384, cluster 수, 0, 0}`을 쓴다 |
| 3 | `PolyteMaterialClusterListCompute` | bin의 목록에 보이는 cluster 번호를 적는다 |
| 4 | `Renderer.PolyteMaterialRaster` | bin마다 간접 그리기 하나. 색 대상 없이 장면 깊이로 시험만 하고 visibility buffer에 `InterlockedMax`한다 |

- bin의 상태 word와 목록은 버퍼 하나에 둔다. 앞쪽이 상태, 뒤쪽이 목록이다. 버퍼를 나누면 목록을 채우는 셰이더의 raw 버퍼가 다섯이 되어 Vulkan 상한을 넘는다.
- cluster 하나가 여러 bin에 들 수 있어 목록이 보이는 cluster 수보다 길 수 있다. 용량은 `render.polyte.max_material_clusters`까지 자란다(5.4.4절과 같은 방식). 넘치면 뒤의 cluster가 그 프레임에 빠지고 Warning을 낸다.
- VS는 `SV_InstanceID`로 bin의 목록에서 cluster를, `SV_VertexID`로 삼각형을 찾는다. 삼각형의 섹션이 그리는 bin의 것이 아니면 NaN 위치를 낸다. 정점 값은 셰이딩 pass와 같은 함수(`MeshPassPolyteTriangle.rsh`)로 만든다. 그래서 두 pass의 WPO가 같다.
- PS는 보간한 값으로 보통 메시의 depth pass처럼 mask를 시험하고 pixel depth offset을 더한다. 하드웨어가 만든 quad이므로 텍스처의 미분도 그대로다. 앞뒤는 5.5.3절처럼 PS가 고르고, 머티리얼을 평가하기 전에 버린다.
- 앞의 셋은 이번 단계에 더해진 cluster 수로 간접 dispatch한다. 그 인자는 고정 래스터의 인자 버퍼에 함께 적는다. 표의 줄 수는 준비된 bin이 아니라 view가 쓰는 가장 큰 bin 번호로 정한다. 셰이더는 섹션 상태의 번호를 그대로 자리로 쓰기 때문이다.
- 래스터 방식 시각화(5.6.2절)는 culling이 고른 방식을 보인다. 머티리얼 래스터의 픽셀도 cluster의 방식대로 칠한다. 이름 있는 차이다.
- 장면 깊이는 `[earlydepthstencil]`로 먼저 시험한다. pixel depth offset은 멀어지는 쪽으로만 밀므로, 밀기 전 깊이가 가려지면 민 뒤에도 가려진다.
- 고정 래스터와 만나는 모서리: WPO가 없는 정점의 clip 위치는 두 래스터가 같은 식(`precise`)과 같은 view 값으로 구한다.

### 5.7.3 경계와 가림

WPO가 켜진 인스턴스의 상자는 컴포넌트가 정한 최대 변위만큼 넓혀 시험한다. 최대 변위가 없으면 "늘 보임"이라 화면 밖과 가림을 시험하지 않는다. 보통 메시의 가림(Renderer 53.5절)과 같은 규칙이고 GPU Scene의 같은 값을 읽는다.

멀리 있어 WPO가 꺼진 인스턴스는 고정 기능으로 그린다(5.7.4절). 먼 Masked를 고정 기능으로 바꾸는 것(UE `NanitePixelProgrammableDistance`)은 그림이 달라지므로 하지 않는다.

### 5.7.4 WPO가 꺼진 인스턴스

인스턴스의 `worldPositionOffsetDisableDistance` 밖에서는 머티리얼의 정점 셰이더가 정점을 옮기지 않는다. 그래도 머티리얼 래스터로 그리면 작은 삼각형까지 하드웨어로 간다. 나무와 풀이 많은 장면에서는 대부분의 나무가 이 거리 밖에 있다. 그래서 **WPO가 꺼진 인스턴스의 cluster는 고정 기능으로 그린다**(PYD100). 소프트웨어 래스터를 쓸 수 있고 머티리얼 목록에도 들지 않는다. UE의 `bFallbackRaster`와 같다(`NS/NaniteCullingCommon.ush`).

- 대상은 머티리얼이 깊이를 정하는 까닭이 WPO뿐인 섹션이다. 섹션 상태 표가 `PolyteSectionOffsets`로 적는다. 늘 평가하는 WPO(`alwaysEvaluatesWpo`)는 꺼지지 않는다. 변위, opacity mask, pixel depth offset을 함께 쓰면 WPO가 꺼져도 머티리얼이 깊이를 정하므로 지금처럼 머티리얼로 그린다.
- culling(`PolyteClusterCull.rsf`의 `PolyteOffsetStops`)이 view마다 정하고, 보이는 목록의 행에 `PolyteDrawsFlat`을 켠다. 변위가 사라진 cluster(9.4.2절)와 같은 bit다. cluster의 섹션이 모두 제자리에 있어야 켠다.
- 꺼졌는가의 판정은 머티리얼의 정점 셰이더(`GpuSceneEvaluatesWorldOffset`)보다 좁다. 카메라에서 상자 중심까지의 거리²가 끄는 거리²보다 1/512 이상 커야 한다. 경계에 있는 인스턴스는 머티리얼로 그리는데, 정점이 움직이지 않으므로 그림은 같다.
- 그림자 view는 화면의 카메라로 잰다(`PolyteViewCullCameras`). 카메라가 여럿이면 어느 것으로 재도 꺼져야 한다. 거리를 재는 카메라가 없는 view는 거리로 끄지 않는다.
- 가상 그림자는 맵마다의 범위(`VirtualShadowMapWorldOffsetRange`)로도 꺼진다(VirtualShadows 9.7절). 정점 셰이더와 같은 함수(`WorldOffsetStopsInRange`)를 쓴다.
- 인스턴스가 WPO를 끈 것(`evaluateWorldPositionOffset`이 거짓)도 같다.
- 최대 변위를 정하지 않은 WPO는 인스턴스에 "늘 보임"이 켜져 있다. 모든 섹션이 제자리에 있는 cluster는 상자를 믿을 수 있으므로, cluster 단계에서 화면과 그림자 페이지를 벗어난 것을 버리고 소프트웨어 래스터도 쓴다. 인스턴스와 노드 단계는 그대로 "늘 보임"이라, 최대 변위를 정하는 쪽이 여전히 빠르다. 늘 평가하는 WPO, 그리고 마스크나 PDO와 함께 쓰는 WPO의 섹션이 하나라도 있으면 상자를 믿지 않는다. 머티리얼 래스터가 그리는 그 표면은 아직 움직일 수 있다.
- voxel cluster는 처음부터 고정 기능으로 그리므로 이 판정을 하지 않는다(10.6.4절).
- 셰이딩과 velocity는 그대로 머티리얼 셰이더가 한다. 꺼진 WPO는 거기서도 0이다.
- Radia 카드는 표를 주지 않는다.

## 5.8 깊이만 그리는 view

그림자, custom depth, 선택과 집기는 픽셀마다 어느 삼각형인지 되찾을 필요가 없다. 그래서 visibility buffer 없이, 고른 cluster를 **하드웨어로 대상에 바로** 그린다(PYD35). 보통 메시와 같은 대상, 같은 깊이 식, 같은 bias를 쓴다.

UE는 그림자를 compute로 `R32Uint` 임시 atlas에 그린 뒤 그림자 atlas로 옮긴다(`NaniteEmitShadow.usf`). 작은 삼각형에서 빠르지만 atlas 크기의 텍스처가 하나 더 들고, 면의 방향을 잃어 상수 bias만 더할 수 있다. 소프트웨어 래스터는 나중 최적화다.

### 5.8.1 목록

culling은 view 여럿을 한 번에 받는다(5.2절). HZB가 없으므로 단계는 `PolyteCullAll` 하나다. 그 결과를 **view마다, 칸마다** 나눈다. 칸 0은 고정 기능으로 그리는 섹션이고, 1부터는 머티리얼 셰이더로 그리는 bin이다.

5.7.2절의 CS 셋을 그대로 쓴다. 표의 줄 번호만 다르다. culling과 이 목록을 함께 만드는 클래스가 `PolyteListGpu`다.

| | 메인 view(5.7절) | 깊이만 그리는 view |
|---|---|---|
| 줄 번호 | 셰이딩 bin 번호 | `view 번호 · 칸 수 + 칸` |
| 고정 기능 섹션 | 목록에 없다 | 칸 0 |
| 머티리얼 섹션 | 그 bin | `polyteBinRemap[bin]`의 칸 |
| 목록 용량 | `max_material_clusters` | 보이는 목록의 용량 + `max_material_clusters` |

`polyteBinRemap`은 bin 번호를 칸으로 바꾸는 표다. 이 pass에서 머티리얼 셰이더가 필요 없는 bin은 칸 0으로 간다. 예를 들어 그림자는 pixel depth offset을 쓰지 않으므로, 그것만 쓰는 머티리얼은 고정 기능으로 그린다. 칸은 이 호출의 view들이 실제로 쓰고 이 pass의 머티리얼 셰이더가 필요한 bin에만 준다. 그래서 표의 크기가 장면의 머티리얼 수가 아니라 그 수에 비례한다. 셰이더가 아직 없는 bin도 칸 0이다. 변위 섹션도 같다: 셰이더가 없으면 작은 삼각형의 목록(9.4절)에 없으므로 칸 0이 밀지 않은 모양을 그린다.

voxel을 가진 메시가 있으면 view마다 칸을 하나 더하고 마지막 칸에 voxel cluster를 모은다(10.6.5절).

목록의 끝을 세는 word는 표 뒤에 줄 하나를 더 두고 거기에 둔다. 칸 0도 목록을 갖기 때문이다.

변위 한도가 없는 WPO의 인스턴스는 여기서도 "늘 보임"이다. 그러지 않으면 변위 전의 상자가 그림자 타일이나 화면 밖에 있을 때 안으로 움직인 부분이 빠진다. custom depth를 켰다는 까닭만으로는 세우지 않는다.

### 5.8.2 그림자(PY9a)

**후보.** `Renderer::BuildShadows`가 그림자 view마다 고른 시전 물체를 둘로 나눈다. Polyte로 그릴 수 있는 행은 GPU Scene 행을 `ShadowFrame::polyteCasters`에 모으고(인스턴스 묶음은 광원의 chunk 판정이 고른 인스턴스마다 하나), 나머지는 지금처럼 묶음을 만든다. 정적 몫과 움직임 몫의 차례도 같다. 화면에 보이지 않고 그림자만 드리우는 물체도 Polyte로 그린다.

그림자는 그것을 보는 view 가운데 Polyte를 그리는 것(Deferred)이 있을 때만 Polyte를 쓴다(PYD37). 방향광의 단과 voxel 태양 그림자는 자기 view 하나를 보고, spot과 point와 물체별 그림자는 묶음의 모든 view를 본다. Forward+ view만 있으면 표면이 대체 메시이므로 그림자도 대체 메시여야 한다. 반사 캡처의 면도 화면과 같은 쪽을 그린다(PYD96).

`RenderInstanceCastShadowTwoSided`인 물체는 후보에 `PolyteDrawsTwoSided`를 붙인다. 그러면 섹션이 단면이어도 PS가 뒷면을 버리지 않는다.

묶음 하나에서 Polyte를 쓰는 그림자 view는 2048개(`MaxPolyteShadowViews`)까지다. 캐시를 새로 그리는 view가 culling의 view 번호를 둘 쓰기 때문이다. 그 뒤의 view는 대체 메시로 그린다.

**view.** 광원의 위치(직교면 투영 원점)를 카메라로 보는 view 하나다. 그림자 투영은 가까운 쪽이 0이고 culling은 reversed-Z를 받으므로, culling에 주는 행렬은 깊이를 `w − z`로 뒤집은 것이다. 그리기는 원래 그림자 행렬을 쓴다. 직교 view는 가까운 평면으로 자르지 않는다: 그 앞의 시전 물체도 가까운 평면에 눌러 그린다. view 크기는 타일의 한 변이다.

허용 오차는 `render.shadow.polyte_lod_bias`(기본 1)만큼 성기게 한다. `maxPixelsPerEdge`에 `2^bias`를 곱한다(UE `r.Shadow.NaniteLODBias`, PYD36).

**캐시.** 정적 몫을 캐시하는 view는 정적 몫과 움직임 몫이 view 번호 둘을 쓴다. 캐시를 새로 그리는 프레임에만 정적 몫을 후보에 넣는다. 캐시의 서명에는 그 메시의 page가 마지막으로 바뀐 번호를 더한다(PYD38). 그러지 않으면 page가 올라오기 전의 성긴 그림자가 캐시에 남는다. 목록의 용량이 늘거나 허용 오차 설정이 바뀌어도(`PolyteListGpu::Revision`) 다시 그린다: 앞의 것은 넘쳐서 빠진 cluster가, 뒤의 것은 다른 자세함이 캐시에 남기 때문이다.

**그리기.** culling과 목록은 묶음마다 한 번 돌고, 그리기는 보통 메시의 그림자 pass 바로 뒤에 같은 대상에 이어서(Load) 한다.

| 칸 | 셰이더 |
|---|---|
| 0 | `PolyteShadowDepthVertex`·`PolyteShadowDepthPixel`. 정점은 page에서 읽고, 깊이는 `ShadowDepthCommon.rsh`의 식이다 |
| 1부터 | `PolyteShadowMaterialVertex`·`PolyteShadowMaterialPixel`. 정점 입력 `Polyte`의 머티리얼 셰이더이고 Masked나 WPO를 쓰는 머티리얼만 컴파일한다. 가상 그림자의 풀에도 같은 셰이더로 그린다(PYD90) |

view와 칸마다 간접 그리기 하나다. viewport와 상수(`View`, `ShadowDepth`)는 보통 메시의 그 그림자 view와 같은 것이다. 뒷면은 5.5.3절처럼 PS가 섹션마다 버린다. 보통 메시의 그림자 항목도 base pass와 같은 cull을 쓰므로 섹션 상태의 양면 bit 하나로 같아진다.

목록과 카운터는 메인 view와 따로 갖는다(`PolyteListGpu` 하나를 그림자만 쓴다). 그림자의 cluster 수에 메인 view의 용량이 끌려가지 않게 한다. 상한 CVar는 같다.

### 5.8.3 custom depth, 선택과 집기(PY9b)

셋은 장면 view 하나의 카메라로 다른 대상에 그리는 pass다. 대상, 깊이 상태, 스텐실 규칙은 보통 메시의 것 그대로다(Renderer 49.4절, 49.5절, 51.9.5절).

**후보.** `RenderViewResult::polyteLists`(`PolyteListRows`)에 모은다. 화면의 표면이 Polyte일 때만, 곧 Deferred이고 Wireframe이 아닌 view에서만 쓴다. 나머지 행과 나머지 view는 지금처럼 보통 메시의 묶음으로 간다. 주 pass에서 숨긴 행도 이 셋에는 그려지므로(보통 메시도 그렇다) 후보에 넣는다. 가림을 보지 않으므로 가려진 물체도 남는다. 인스턴스 묶음은 보이는 인스턴스마다 후보 하나다.

| 쓰는 곳 | 행 | 대상의 크기와 카메라 |
|---|---|---|
| custom depth | 보이는 행 가운데 custom depth를 켠 것 | 장면 view와 같다. jitter는 설정을 따른다(`MakeCustomDepthViewConstants`) |
| 집기(hit proxy) | 보이는 행 | 출력 크기, jitter 없음(`editorConstants`) |
| 선택 깊이 | 보이는 행 가운데 선택했거나 하위 선택인 것. 후보에 `PolyteDrawsTwoSided`를 붙인다(UE도 컬하지 않는다) | 위와 같다 |

**view.** 장면 view 하나의 셋을 culling 한 번, 목록 한 번으로 고른다(PYD40). custom depth의 스텐실 값과 mask는 그리기 상태이므로 한 그리기 안에서 바꿀 수 없다. 그래서 (값, mask)마다 culling view 번호를 하나씩 준다(PYD39). 카메라는 같고 후보만 나뉜다. LOD는 대상의 크기로 고르고 허용 오차는 메인 view와 같다.

**칸.** 세 pass 모두 WPO, 마스크, pixel depth offset 가운데 하나라도 쓰는 머티리얼에 칸을 준다(`DepthPassVertexNeeded`). 집기와 선택은 보통 메시처럼 pixel depth offset의 깊이를 쓰지 않는다.

| 칸 | 정점 | 픽셀 |
|---|---|---|
| 0 | `PolyteViewDepthVertex` | `PolyteViewDepthPixel`, `PolyteHitProxyPixel`, `PolyteEditorSelectionPixel` |
| 1부터 | `PolyteViewDepthMaterialVertex` | `PolyteViewDepthMaterialPixel`, `PolyteHitProxyMaterialPixel`, `PolyteEditorSelectionMaterialPixel` |

픽셀 셰이더는 custom depth에서도 있다. 섹션마다 버리는 쪽을 PS가 정하기 때문이다. 집기는 보통 메시처럼 대상 둘에 쓴다: GPU Scene 행 + 1과, 삼각형의 섹션 번호 + 1이다(Renderer 49.10절). 선택은 섹션 상태에 `PolyteSectionNotOutlined`가 켜진 삼각형을 버린다. 선택 코드도 GPU Scene 행의 플래그로 만들므로, 보통 메시로 그린 물체와 한 그림에 섞여도 결과를 읽는 쪽은 바뀌지 않는다.

**그리기.** 보통 메시의 같은 pass 바로 뒤에 같은 대상에 이어서 한다. 그림자와 같은 코드가 pass의 종류만 바꿔 그린다(`RendererPolyteListPass.cpp`). 보통 메시가 하나도 없으면 그 pass는 대상을 지우기만 한다. 목록은 처음 쓰는 pass가 만들고, 용량과 카운터는 그림자와 따로 갖는다. 그리지 못하면 PYD24를 따른다.

### 5.8.4 Radia 카드 캡처(PY9c)

Radia는 이번 프레임에 찍을 카드 페이지마다 직교 카메라로 주인 인스턴스를 임시 캡처 atlas에 그린다(Renderer 37.5g절). Polyte 물체의 페이지는 그 대상에 cluster로 그린다. UE도 이 pass를 Nanite로 그리며 프로그래머블 래스터를 끈다(`bIsLumenCapture`, `bDisableProgrammable`).

**후보.** `BuildRadiaCaptureDraws`가 찍을 행을 모을 때 나눈다. 묶음의 view 가운데 Polyte를 그리는 것이 있고(PYD37과 같은 조건) 그 행을 Polyte로 그릴 수 있으면, 보통 메시의 묶음 대신 GPU Scene 행과 셰이딩 bin 목록을 적는다. 인스턴스 묶음의 카드는 주인 인스턴스 하나의 행이다.

**view.** 페이지 하나가 culling view 하나다. 카메라는 `RadiaCardView`이고 크기는 페이지의 texel 수라서 삼각형의 모서리가 texel 하나쯤 되게 고른다(UE `NaniteLODScaleFactor` 1). 이 크기는 화면의 `render.polyte.max_pixels_per_edge`를 따르지 않는다(`PolyteCardSettingsOf`, PYD72). UE는 두 값을 곱하지만, 그러면 화면의 상세도를 낮출 때 카드에서 가는 발광 띠가 단순화로 사라져 장면 전체가 어두워진다. 라이팅 룸에서 4픽셀로 낮추자 발광 띠 둘레의 밝기가 118에서 85로 떨어졌다. 카드는 프레임마다 몇 장만 찍으므로 상세도를 낮춰 얻는 것도 거의 없다(GTX 1060, 라이팅 룸 720p Low에서 4픽셀일 때 프레임당 평균 0.16 ms, 1픽셀일 때 0.17–0.18 ms). 변위 표면을 나누는 크기도 `maxPixelsPerEdge × dicingRate`라서, 화면의 값이 1보다 크면 변위 메시의 카드도 화면보다 잘게 나뉜다. 자리가 모자라 낮춘 화질(4.5절)은 따른다. 가림은 보지 않는다. 모든 페이지를 culling 한 번, 목록 한 번으로 고른다. culling 한 번이 받는 view는 4096개이므로, 프레임마다 모두 다시 찍는 설정 등으로 페이지가 그보다 많으면 넘는 물체는 보통 메시로 찍는다.

**칸.** 이 pass는 깊이만이 아니라 색을 쓰므로 고정 기능 칸이 없다. 섹션마다 자기 머티리얼의 칸에 든다: 목록을 만들 때 `PolyteListEveryBin`을 켜면 깊이를 정하지 않는 머티리얼도 `polyteBinRemap`의 칸으로 간다(PYD41). 칸 0에는 base pass에 그리지 않는 섹션만 남고 그리지 않는다.

**셰이더.** 머티리얼 셰이더 `PolyteRadiaCardVertex`와 `PolyteRadiaCardPixel`이다. 표면 값은 보통 메시의 캡처와 같은 함수(`Radia/RadiaCardSurface.rsh`)다. 그래서 WPO를 더하지 않고 마스크로 버리지 않는다. 거리장이 그렇게 만들어졌기 때문이다. 뒷면은 PS가 섹션마다 버린다. 불투명과 마스크 머티리얼이면 늘 컴파일하고, `Polyte` 판의 다른 pass처럼 빠지면 대체 메시로 간다.

voxel cluster도 같은 칸에 들고, 셰이더가 cluster마다 삼각형과 brick을 가른다(10.6.5절).

**그리기.** 보통 메시의 캡처 pass 뒤에 같은 대상에 이어서 한다(`RendererPolyteListPass.cpp`). 목록과 카운터는 그림자, 장면 view와 따로 갖는다. 그리지 못하면 PYD24를 따르고, 그 카드는 다시 찍기 목록에 넣는다(RDD45).

**남는 어긋남.** 아직 올라오지 않은 page 때문에 성기게 찍은 카드나 목록이 넘쳐 빠진 cluster는 카드를 다시 찍을 때 고쳐진다. Radia는 오래된 카드부터 조금씩 늘 다시 찍는다. UE도 같다.

카드 나눠 쓰기(RDD39, UE `r.LumenScene.SurfaceCache.CardSharing`)는 같은 메시와 머티리얼의 카드를 한 번만 찍는 최적화다. 결과가 같으므로 나중 최적화로 옮긴다.
