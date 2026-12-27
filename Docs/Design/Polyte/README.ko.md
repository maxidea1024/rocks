# Polyte 설계

기준일: 2026-12-28, 개정 32. 상태: **PY1–PY11 구현**. PY12(변위 tessellation, [9장](09-Displacement.ko.md))를 만드는 중이다. 단계는 [7장](07-StagesTests.ko.md)이다.

Polyte는 UE Nanite에 대응하는 Rocks의 가상화 지오메트리다. 메시를 작은 삼각형 묶음(cluster)의 계층으로 쿠킹하고, 실행할 때 화면에서 약 1픽셀 오차가 되는 cluster만 GPU가 골라 visibility buffer에 그린 뒤 머티리얼을 픽셀 단위로 평가한다. 삼각형 수가 화면 해상도에 묶이고, LOD를 사람이 만들지 않으며, 메모리는 보이는 만큼만 쓴다.

이름은 사용자 결정(2026-12-10)이다. UE 이름은 1장 대응표와 근거에만 쓴다.

근거는 UE 5.8.4(`release`, commit `f45729c0b6f0`)다. 약어: `NB/` = `Engine/Source/Developer/NaniteBuilder/Private/`, `NR/` = `Engine/Source/Runtime/Renderer/Private/Nanite/`, `ER/` = `Engine/Source/Runtime/Engine/Private/Rendering/`, `NS/` = `Engine/Shaders/Private/Nanite/`, `ND` = `Engine/Shaders/Shared/NaniteDefinitions.h`.

| 장 | 내용 |
|---|---|
| [1](01-ScopeNames.ko.md) | 범위, 이름 대응, 지원 대상과 대체 경로 |
| [2](02-Build.ko.md) | 빌드: 축소기, cluster, 묶음, 계층 |
| [3](03-CookedData.ko.md) | 쿠킹 데이터: 인코딩, page, 계층 노드, 대체 메시, 너겟 키 |
| [4](04-Streaming.ko.md) | GPU 저장소와 page 스트리밍 |
| [5](05-CullRaster.ko.md) | culling, LOD 고르기, 래스터, visibility buffer |
| [6](06-Shading.ko.md) | 깊이·속도 내보내기, 머티리얼 셰이딩, 다른 렌더러 기능과의 연결 |
| [7](07-StagesTests.ko.md) | 단계, 시험, 결정, 선행 요구 |
| [8](08-Skinned.ko.md) | 스킨 메시: 본 영향 인코딩, 본 목록, skin 레코드, culling |
| [9](09-Displacement.ko.md) | 변위 tessellation: 변위 식, patch 나누기, 작은 삼각형 래스터, 셰이딩 |

## 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-24 | 초안 |
| 2 | 2026-12-24 | PY1 구현 반영: 가중치와 오차를 cm로 바꾸는 식, 배율 맞추기 삭제, 정적 메시 LOD 축소 연결(MeshAnimationAssets 5.7절) |
| 3 | 2026-12-24 | PY2 구현 반영: 가중치의 뜻을 부분 크기의 배수로 정정, 속성 경계는 비용으로만, 목표 낮추기 식, 줄지 않는 묶음 넘기기와 끝내는 조건, `maxEdgeLengthFactor`, 자른 계층의 잎 |
| 4 | 2026-12-25 | PY3 구현 반영: `StaticMesh::polyte`와 표 bulk, cluster 머리 96 byte, 정점 창과 위치 정밀도 규칙, 잰 크기, page·조각·묶음 표, 대체 메시의 섹션과 tangent, 쿠킹 단계·너겟 키·경고, 엔진 기본 끔, Ignis는 원래 LOD 0(PYD12) |
| 5 | 2026-12-25 | 리뷰 반영(루트 묶음은 모두 루트 page, 읽을 때 표와 page 대조), 읽기 모듈 `PolyteData` 분리, PY4 상세: page 자리와 cluster 자리 값, "지금은 잎" bit 표(PYD13), 해제한 자리는 바로 다시 씀, 메시 자료의 길, GPU Scene 칸, 고정 LOD(PYD14) |
| 6 | 2026-12-25 | PY5 상세: 인스턴스 후보는 CPU 가시성 목록(PYD15), 양 끝에서 쓰는 목록(PYD16), pass 표, LOD 비교의 여유, 카운터는 텍스처 readback(PYD18, PYR2 없앰), 용량 늘리기와 상한 CVar |
| 7 | 2026-12-25 | PY6 상세(PY6a–c로 나눔): 정점과 채움 규칙, pass 표, 무게중심 좌표, 깊이와 velocity 내보내기, 섹션 상태 표의 자리, 시각화 셋, 래스터 대조 방법, PYD19–22 |
| 8 | 2026-12-25 | PY6b 상세: 섹션 상태 표의 줄과 갱신, view에서 후보를 고르는 규칙, 렌더러 안의 순서, 그리지 못할 때의 대체(PYD23–PYD25), 프로필을 켜는 때를 PY9 뒤로 |
| 9 | 2026-12-25 | PY6c 상세: 시각화 셋의 색과 음영 식, 사슬 안의 자리, 뷰포트 메뉴는 PY10 |
| 10 | 2026-12-25 | PY4–PY6 리뷰 반영: 대체는 엔진 셰이더를 다시 열 때까지 이어지고 GPU 자원 오류가 장면을 멈추지 않는다(PYD24). 넘쳤던 섹션 표에서 줄을 다시 얻은 행은 GPU Scene을 다시 올린다 |
| 11 | 2026-12-25 | PY7 상세(PY7a–c로 나눔): 셰이딩을 compute에서 타일 픽셀 셰이더로 바꿈(PYD26), 셰이딩 bin과 타일 목록, 정점 입력 `Polyte`, 차분으로 구하는 기울기(PYD27), usage는 프로필이 켜면 쿠커가 더함 |
| 12 | 2026-12-25 | PY7c 구현 반영: 셰이딩 pass의 자원을 따로 바인딩(PYD29), 프로젝트에 Deferred 셰이더가 없으면 Polyte를 쓰지 않음(PYD30), 셰이딩 pass에서 하지 않는 일, base pass와 대상을 나누는 규칙, 자가 검사 장면 PY의 내용 |
| 13 | 2026-12-25 | PY8 상세(PY8a, b로 나눔): 머티리얼 래스터는 하드웨어만(PYD31), bin은 셰이딩 bin의 번호(PYD32), cluster를 bin으로 나누는 pass, 머티리얼 velocity는 타일로(PYD33) |
| 14 | 2026-12-25 | PY8a 구현 반영: 머티리얼 래스터의 전용 셰이더 타입(PYD34), 섹션을 어느 래스터로 보내는지의 판정, bin 표의 줄 수, 시각화의 차이, 자가 검사. PY7 리뷰 반영: 장면 PY는 노이즈 주기의 같은 자리에서 비교하고, 셰이더가 없다는 Warning은 Polyte를 쓰는 동안에만 낸다 |
| 15 | 2026-12-25 | PY8b 구현 반영: 머티리얼 velocity의 pass 둘과 컴파일 조건, 타일 목록은 처음 쓰는 pass 앞에서 한 번, 장면 PY의 움직이는 판 |
| 16 | 2026-12-25 | PY9를 a–d로 나누고 PY9a 상세: 깊이만 그리는 view는 하드웨어로 바로 그림(PYD35), view와 칸마다의 cluster 목록, 그림자의 후보·view·캐시·그리기(PYD36–PYD38). PY8 리뷰 반영: Masked 섹션의 화소 애니메이션 표시 |
| 17 | 2026-12-25 | PY9b 상세와 구현: custom depth, 집기, 선택을 목록 하나로 그림(5.8.3절), 스텐실 키마다 view 번호(PYD39), 목록을 함께 만듦(PYD40) |
| 18 | 2026-12-25 | PY9c 상세와 구현: Radia 카드 페이지를 목록으로 바로 그림(5.8.4절, PYD41). 카드 나눠 쓰기는 나중 최적화로 옮김 |
| 19 | 2026-12-25 | PY9d: 엔진의 Windows 프로필에서 Polyte를 켬. 인스턴스 메시는 렌더러의 ISM 경로와 함께 잇는다(PYD42) |
| 20 | 2026-12-25 | PY10을 a–c로 나누고 PY10a 상세와 구현: page마다 texel 하나인 요청 판(PYD43), 자리는 읽기를 시작할 때 잡음(PYD44), 내리는 차례, 화질 배율(PYD45), `load_all_pages`. PY9 리뷰 반영: 변위 한도가 없는 WPO는 목록에서도 늘 보임, 카드 페이지가 4096장을 넘으면 넘는 물체는 보통 메시로 찍음 |
| 21 | 2026-12-25 | PY10b 상세와 구현: 나머지 시각화 열(6.5절), Overdraw는 볼 때만 다시 그림(PYD46), Fallback은 이유마다 색(PYD47), 통계와 삼각형 카운터(6.5.3절) |
| 22 | 2026-12-25 | PY10c 상세와 구현: 편집 viewport의 View Modes 메뉴에 Polyte·Radia·거리장 시각화(6.5.4절). 품질 묶음은 두지 않음(PYD48), 메시 편집기의 설정 모으기와 통계는 MeshEditor MX2c4로(6.5.5절) |
| 23 | 2026-12-25 | PY10 리뷰 반영: 최근 여덟 판의 요청을 쓰는 page로 봄, 내리기는 그림자 캐시를 무효로 만들지 않음(PYD49), 화질 배율은 실제로 쓸 수 있는 자리와 견줌(4.5절). Fallback 상자의 여유는 world 길이 |
| 24 | 2026-12-26 | 라이트맵을 가진 물체는 대체 메시로 그림(1.3절 조건 6, 6절): Polyte 재질 판정이 아직 라이트맵을 읽지 않음. Fallback 시각화에 갈색 이유를 더함(6.5.2절). 라이트맵을 읽는 단계는 Renderer 30.6절 RS7e6 |
| 25 | 2026-12-26 | 편집기의 섹션 상태(Renderer 49.10절): 집기가 섹션 번호도 씀, `PolyteSectionHidden`을 숨긴 섹션에 켬, 선택 깊이가 `PolyteSectionNotOutlined`를 뺌(5.8.3절, 6.3절) |
| 26 | 2026-12-26 | 시험 정정: visibility를 읽는 시험 셰이더의 텍스처 slot을 형식의 layout에서 찾음(Vulkan은 0번이 아니라 묶이지 않은 자리의 흰 텍스처를 읽었음). 시각화 대조는 목록 밖 cluster를 가리키는 픽셀을 실패로 셈(전에는 시험 프로그램이 멈춤) |
| 27 | 2026-12-27 | PY11 상세(8장): 정점의 본 영향, cluster와 노드의 본 목록, 배치 버전 2, `MeshPolyte`로 개명, skin 레코드의 고정된 머리 자리, morph나 천이 있는 메시는 보통 경로(PYD50–PYD54). 남은 확장을 PY12–PY16으로 나눔 |
| 28 | 2026-12-27 | PY11c 구현: 스킨 행의 culling, 래스터, 셰이딩, velocity, 그림자, `render.polyte.skinned`. 인스턴스 상자는 메시의 확장 상자(PYD55), 래스터 방식은 늘어남을 더해 고름(PYD56), 화면 크기 LOD를 넣을 때의 규칙(PYD57), velocity 조건 정정(8.7절) |
| 29 | 2026-12-27 | PY11d 구현: 장면 PY에 스킨 그림 일곱과 하드웨어 래스터 그림(8.9절). 장면 PS를 따로 두지 않고 장면 PY의 규칙을 그대로 쓴다 |
| 30 | 2026-12-27 | PY12 상세(9장): 정수 격자로 나누기, 작은 삼각형 목록과 하드웨어 래스터, 깊이로 푸는 무게중심 좌표, 섹션의 UV 밀도(PYD58–PYD62) |
| 31 | 2026-12-27 | PY12b 구현 반영: 변의 딱 절반 규칙은 틈과 상관없다(점의 집합만 같으면 된다), 변위 범위는 0을 담는다, 이웃한 삼각형의 맞물림 시험과 probe 표 |
| 32 | 2026-12-28 | PY12c 구현 반영: pass 표와 버퍼 배치, 화면 밖 시험은 넓힌 평면으로(PYD63), UV 밀도는 쿠킹 때 구해 섹션 상태 표에 실음, 바인딩 자리(스킨과 겹치던 page 버퍼의 자리도 고침), 깊이 전용 목록의 래스터를 PY12d에서 앞당김 |
