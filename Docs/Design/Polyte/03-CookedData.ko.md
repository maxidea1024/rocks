# 3. 쿠킹 데이터

## 3.1 담는 자리

`StaticMeshRenderData`에 `polyte`(`StaticMeshPolyte`, 비어 있을 수 있음)를 더한다. 거리장·카드와 같은 방식이다.

| 부분 | 자리 | 내용 |
|---|---|---|
| 머리 | 렌더 데이터 안 | 버전, 계층 노드, 루트 page 묶음, page 테이블(파일 위치·크기·종속 page·cluster 수), 머티리얼 슬롯 목록, 위치 정밀도, UV 채널 수, 통계 |
| 루트 page | 렌더 데이터 안 | 늘 상주하는 page. 루트 묶음부터 넓이 우선으로 채운다 |
| 스트리밍 page | bulk 청크 | 요청할 때 읽는다. page마다 따로 압축한다(LZ4) |

Polyte가 없는 프로필(D3D11·GLES·서버)에는 쿠킹하지 않는다. 대상 프로필에 `polyte` 켬·끔을 둔다. Windows 기본은 켬이다.

## 3.2 cluster 인코딩

값은 모두 고정 격자의 정수로 만든 뒤 cluster 최솟값과의 차이만 필요한 비트로 적는다. 격자가 cluster가 아니라 **메시** 단위이므로 두 cluster가 같이 쓰는 정점은 같은 값으로 풀린다. 이것이 틈이 없는 조건이다.

| 값 | 격자 | 근거 |
|---|---|---|
| 위치 | 2^-p cm. p는 `positionPrecision`, 자동이면 cluster 모서리 평균 길이로 정한다. 축마다 21비트 이하, 넘으면 p를 낮춘다 | `ND` 위치 정밀도 -20–43 |
| 법선 | octahedral, 축마다 `normalPrecision` 비트(자동 8) | `ND` 상한 15 |
| tangent | `explicitTangents`일 때만. 법선 둘레 각 + 부호. 없으면 셰이딩에서 UV 기울기로 만든다 | `ND` 상한 12 |
| UV | 부호·지수 5·가수 14비트의 작은 실수를 크기 순서가 유지되는 정수로 | `ND` |
| 색 | 채널마다 8비트. cluster 안에서 모두 같으면 한 번만 | `ND` |

색인은 삼각형마다 18비트다: 기준 정점 8비트와 두 차이 5비트씩. 정점은 처음 쓰는 순서로 번호를 다시 매기고, 삼각형의 세 정점이 32칸 창 안에 들도록 순서를 정한다. 들지 않으면 정점을 복제한다. 복제 때문에 정점이 256개를 넘으면 cluster를 둘로 나눈다. UE의 strip 인코딩(삼각형당 약 5비트 + 표)보다 크다(PYD6).

cluster 머리는 float4 8개(128 byte)다: 개수·비트 수·offset, 위치 최솟값, LOD 구, 상자, LOD 오차와 모서리 길이(half 2개), 머티리얼 범위, 플래그. 정확한 비트 배치는 `Engine/Shaders/Shared/PolyteLayout.h` 하나가 정하고 C++ 인코더·디코더와 셰이더가 함께 쓴다. 디코더가 C++에도 있으므로 GPU 없이 왕복을 시험한다.

머티리얼 범위가 3개 이하이면 머리에 바로 적고, 넘으면 page 안 표를 가리킨다.

## 3.3 page

- 루트 page 32 KiB, 스트리밍 page 128 KiB다. 단위는 GPU에 올라간 크기다.
- 한 묶음의 cluster는 한 page나 이어진 page들에 놓는다. 나뉜 조각은 묶음마다 32개 이하다.
- 가까운 묶음끼리 같은 page에 놓는다. 순서는 단계, 그다음 Morton 순서다.
- page 테이블은 page마다 종속 page 목록을 가진다. 어떤 묶음을 그리려면 그 묶음의 부모가 든 page가 먼저 있어야 한다.
- 디스크 형식과 GPU 형식이 같다. UE는 디스크에서 더 줄인 형식을 GPU가 풀어 쓰지만(`NS/NaniteTranscode.usf`), Rocks는 일반 압축만 한다(PYD7).

## 3.4 계층 노드

노드 하나가 자식 4칸을 가진다. 칸마다 다음을 적는다.

- LOD 구, 경계 상자 중심과 반크기
- 아래 cluster의 최소 LOD 오차, 최대 부모 LOD 오차(half 2개, 최소는 내림·최대는 올림)
- 내부 노드면 자식 노드 번호, 잎이면 cluster 시작과 수, page 범위
- 잎의 cluster 시작은 page가 올라올 때 CPU가 채운다. 비어 있으면 "아직 없음"이다

트리는 단계마다 따로 만든 뒤 단계 트리들을 한 루트 아래에 묶는다(`NB/Encode/NaniteEncodeHierarchy.cpp`). 단계마다 따로 만들어야 오차 범위가 좁아 일찍 끊긴다. 노드 수는 메시마다 65536개 이하다.

## 3.5 대체 메시

보통 메시 경로·물리·Ignis·내비게이션·거리장이 쓰는 메시다. `fallbackTarget`에 따라 만든다.

| 값 | 동작 |
|---|---|
| `Auto` | 상대 오차 1(UE 기본) |
| `PercentTriangles` | `fallbackPercentTriangles` |
| `RelativeError` | `fallbackRelativeError`. 0이면 줄이지 않는다 |

상대 오차의 기준 길이는 `sqrt(min(2 · 표면적, 상자 겉넓이)) / 100`이다. 하한은 삼각형 64개다. 계층에서 목표보다 4096개쯤 많은 절단면을 꺼낸 뒤 마지막으로 한 번 더 줄인다(`NB/NaniteBuilder.cpp:407–460`).

결과는 LOD 0 자리에 들어간다. 원본 메시에 사람이 만든 LOD가 더 있으면 LOD 1부터 그대로 둔다. 따라서 Polyte를 켠 메시의 LOD 0은 원본과 다르다. 원본 그대로가 필요한 소비자는 이미 쿠킹 때 원본에서 따로 만든다: 거리장(37.5a절)·카드(37.5e절)·정밀 충돌은 대체 메시가 아니라 LOD 0 원본을 입력으로 받는다. 이 순서를 지키도록 `StaticMeshCook`은 그 셋을 대체 메시로 바꾸기 전에 만든다.

`generateFallback`이 `PlatformDefault`이고 대상 프로필이 Polyte 전용이라고 해도 Rocks는 대체 메시를 늘 만든다(PYD8).

## 3.6 너겟

Polyte 결과는 메시 렌더 데이터와 따로 담는다: bucket `NuggetBucketPolyte`. 키는 LOD 0 빌드 결과 해시, 섹션별 머티리얼 번호, `VirtualGeometrySettings` 전체, `PolyteBuildVersion`이다. 머티리얼 교체로는 다시 빌드하지 않는다. 형식을 올리면 `StaticMeshBuildVersion`이 아니라 `PolyteBuildVersion`만 올린다.
