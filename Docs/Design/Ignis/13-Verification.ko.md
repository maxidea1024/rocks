# Ignis — 13. 검증

[목차](README.ko.md)

## 13. 검증

### 13.1 계획 LT 항목과의 대응

| 계획 ID | 계획 요구 | Ignis 시험 |
| --- | --- | --- |
| LT01 | UV overlap·invalid chart·padding·texel density·alpha geometry·normal·energy·색공간 | 13.2절 배치 시험, 13.3절 에너지 시험, 13.2절 머티리얼 시험 |
| LT02 | direct·indirect·mixed shadow 항 분리, Deferred·Forward, 5개 backend 결과 비교 | 13.5절 항 분리, 13.6절 런타임 대조 |
| LT03 | 이동 entity·대형 mesh·얇은 벽·probe validity·cell 경계 보간·누광 | 13.7절 볼륨 라이트맵 |
| LT04 | scenario 변경·혼합 | IG-S 단계(1.3절) — 변경(한 벌 선택)만. 혼합은 하지 않으므로(IGD23) 혼합 사례는 계획 대비 제외로 보고한다. 지금은 "미지원" 상태를 단언하는 음성 시험만 |
| LT05 | geometry·light·material 변경·재베이크·에셋 너겟 손상·중단/재개·stale publish 0 | 13.8절 작업 흐름 |
| LT06 | editor·headless 동일 입력 결과, 취소·실패·반복 bake의 lease·메모리 누수 0 | 13.10절 |

- 시험 보고는 계획 14.10절대로 required_cases(M4 필수: LT01–03·LT05–06의 static·기본 probe·CPU 굽기 사례)와 deferred_cases·owner_gate(LT04 scenario·adaptive volume — IG-S)를 나눠 낸다. 뒤의 것을 PASS로 합산하지 않는다.

### 13.2 단위 시험(IgnisCore·Ignis·MeshTools)

- **라이트맵 UV 생성**: 입력 UV 채널별(정상·겹침·퇴화·뒤집힘·0 면적·NaN) 결과 chart 수·겹침 0·padding ≥ 규칙·UE `FLayoutUV` 결과와 chart 수·면적 비 대조(UE 교환 묶음의 같은 메시, 허용 오차 정함). 실패는 진단 코드로(5.6절).
- **atlas 배치**: 결정성(같은 입력 같은 배치), 겹침 0, 상한 초과 진단, 인스턴스 scale·bias 왕복.
- **표본점 생성**: 삼각형 하나·texel 경계 걸침·sliver·UV seam 양쪽에서 위치·법선·덮음 비율이 해석 값과 같다.
- **머티리얼 평가기**: IR 연산 표의 연산마다 양성(값 대조 — GPU 셰이더 결과와 같은 입력 비교는 Sandbox 시험)·근사 연산의 진단·미지원 연산의 오류(노드 위치 포함)·proxy 선택·공간 판정(재질·인스턴스).
- **표본열**: C++ 표본열이 golden 표(첫 1024 값)와 같다. HLSL 쪽은 13.4절.
- **인코딩**: 방향성 라이트맵·shadow mask·볼륨 벽돌 인코딩 → 디코딩 왕복 오차 상한(9장 식), UE 디코딩 식과 같은 결과.
- **`BakeScene` 직렬화**: 왕복 같음, 판 불일치 거부, 손상 byte는 `CorruptData`.

### 13.3 해석 장면(정답이 식으로 알려진 장면)

| 장면 | 정답 | 확인 |
| --- | --- | --- |
| white furnace: 닫힌 구 안, albedo a, 균일 발광 E | 입사 휘도 = E (1 − a^N) / (1 − a), N = 경로가 더하는 발광 항의 최대 수(`maxBounces`로 정해짐 — 7.4절 5단계). 무한 반사 극한 E / (1 − a)와는 a^N만큼 다르다(a = 0.9, `maxBounces` 32면 약 3%) | 잘린 급수와 맞음 = 룰렛이 에너지를 잃거나 더하지 않음. `maxBounces` 1·2·32 각각 |
| 무한 평면 + directional 광원(그림자 없음) | 조도 = E cos θ | 단위 환산(lux) |
| 평면 + point 광원 | 조도 = I cos θ / d² | candela·감쇠 |
| 평면 + 균일 하늘 | 조도 = π L | 하늘 적분·cosine 표본 |
| 반쯤 가린 directional 광원 | 그림자 경계 위치·반그림자 폭(source angle) | shadow mask·area 그림자 |
| Cornell box | 참조 렌더(우리 CPU 백엔드 고표본 결과를 golden으로 고정, 처음 한 번 Mitsuba 3 결과와 대조해 기록) | 다중 반사·색 번짐 |

허용 오차는 표본 수에서 계산한 표준오차의 4배로 둔다(우연 실패 확률이 무시할 만한 수준 — 시간에 기대지 않는 결정적 판정. seed 고정이라 결과 자체도 고정이다).

#### 13.3.1 기본 굽기 장면(Cornell box)

라이트맵 굽기 시험(단위 시험 위 — 실제 레벨을 굽는 시험)은 모두 Cornell box 레벨을 기본 장면으로 쓴다(IGD28 — 사용자 결정). 식으로 정답을 내는 장면(위 테이블의 white furnace·평면 장면)만 따로 둔다.

- **형태**(UE 좌표·cm — X 앞, Y 오른쪽, Z 위): 안쪽 555 cm 정육면체 상자, 앞면(−X)은 열려 있다. 바닥·천장·뒷벽은 흰색, 왼쪽 벽(−Y)은 빨강, 오른쪽 벽(+Y)은 초록이다. 상자 안에 낮은 블록(165 × 165 × 165 cm, yaw −18°)과 높은 블록(165 × 165 × 330 cm, yaw 17°)을 둔다. 천장 가운데 바로 아래에 rect 광원(130 × 105 cm, −Z 방향)을 둔다.
- **재질 albedo**(선형): 흰색 (0.73, 0.73, 0.73), 빨강 (0.63, 0.065, 0.05), 초록 (0.14, 0.45, 0.091). 발광 재질은 쓰지 않고 광원으로 비춘다.
- **메시**: 벽·블록은 육면체 정적 메시 하나를 크기만 바꿔 쓴다. 라이트맵 UV는 IG2 배치가 만든다. 벽은 Static, 블록은 시험에 따라 Static 또는 Movable(이동 수신자 — 13.6절)이다.
- **변형**: 시험이 바꾸는 것은 광원 종류(rect·point·spot, 열린 앞면으로 드는 directional)와 이동성(Static·Stationary·Movable — 13.5절), 하늘(앞면으로 드는 하늘 광원), 상자 가운데 칸막이 벽(13.7절 얇은 벽 장면), 볼륨 라이트맵 범위다. 형태·재질 값은 바꾸지 않는다.
- **쓰는 곳**: 위 테이블의 Cornell box 행(golden), 13.4절 통계 대조, 13.5절 항 분리, 13.6절 런타임 대조 기준 영상, 13.7절 볼륨 시험, 13.8절 작업 흐름(벽 색·블록 위치·광원을 바꾼 stale), 13.9절 UE 대조(같은 상자를 UE로 보냄), 13.10절 editor·headless 동일성과 반복 누수, 13.11절 미리보기, Strata·Sandbox 화면 확인.
- **만드는 곳**: 장면을 코드로 만드는 시험 지원 함수가 IG3에서 생긴다(`BakeScene` 추출 시험이 처음 쓴다). 같은 함수로 만든 레벨을 Sandbox TestContent에 저장해 IG7부터 Strata Build 메뉴·`bake-lighting`·화면 확인에 쓴다.

### 13.4 CPU ↔ GPU 대조

- **단일 경로 시험**: 같은 장면·texel·표본 번호로 경로 하나를 두 백엔드가 따라가 중간 값(방향, hit 인스턴스·삼각형, throughput, NEE 기여)을 낸다. 부동소수 오차 상한 안에서 같아야 한다. 식을 HLSL로 다시 쓴 부분이 같은지 보는 주 시험이다.
- **통계 대조**: 13.3절 장면과 UE 대조 장면에서 texel별 차이 / 합성 표준오차가 정규 분포를 따르는지(평균 0 근처, 분산 1 근처, 4σ 넘는 texel 비율 상한) 본다.
- **구간 분할 불변**: 같은 장면을 GPU 표본 구간 크기 1·7·전체(그리고 `gpuDispatchBudgetMs` 여러 값)로 구우면 checksum이 같다(8.3.2절). CPU도 작업 단위를 스레드에 나누는 방식을 바꿔 같은지 본다.
- **장치**: D3D12(하드웨어 RT 장치)와 Vulkan(같은 장치, 그리고 CI용 lavapipe — ray query 지원)을 돈다. lavapipe 경로는 GALLIVM 설정을 쓴다(로컬 도구 규칙).

### 13.5 항 분리(LT02)

- Static 광원 하나만 켠 장면: 라이트맵 = 직접 + 간접, shadow mask 비어 있음.
- 같은 광원을 Stationary로: 라이트맵 = 간접만, shadow mask 채널 하나, 런타임 직접광 + mask가 Static 결과의 직접 항과 같다(허용 오차 안).
- Movable로: 라이트맵에 그 광원 기여 0.
- 이중 가산: 동적 GI 방식을 켠 view에서 정적 간접 배율 규칙(11.6절)대로 합이 맞다. Static 광원은 유효하면 동적으로 그려지지 않는다(11.6절).

### 13.6 런타임 대조

- 같은 결과를 Forward+·Deferred 두 경로와 D3D11·D3D12·Vulkan·GLES에서 그려 기준 영상과 비교한다(채널 ±8·2% — RenderBase 8절 기준). Metal은 Metal backend 단계(작업 순서상 나중)에서 같은 시험을 더한다.
- 정책 선택(11.4절): 정책 다섯 각각이 고른 조건에서 나오는지, HQ 불허 프로파일(GLES)이 LQ를 받는지.
- 미구움(11.3절): 항목 없는 인스턴스는 볼륨 라이트맵을 받고, 항목 없는 Static 광원은 동적으로, Stationary 광원은 전체 장면 동적 그림자로 그려진다. 에디터에서 굽기 뒤 Static 메시를 옮기면 지문이 달라져 미구움이 되고 viewport 문구 수가 맞다. Static 광원을 옮기면 그 광원을 관련 광원으로 가진 primitive와 그 Level 볼륨 라이트맵이 미구움이 되고, 화면 합에 그 광원 직접광이 한 번만 들어간다(11.3절).
- 이동 수신자(11.6절): 그림자 mask 없는 라이트맵 객체는 Stationary mask 0, `singleSampleShadowFromStationaryLights` 이동 객체는 볼륨 라이트맵 directional 가림을 받는다.
- 라이트맵 표본 셰이더의 디코딩 결과를 CPU 디코딩(9장 식)과 texel 단위로 대조한다.

### 13.7 볼륨 라이트맵(LT03)

- 얇은 벽 양쪽 색이 다른 장면: 벽 반대쪽 값이 새지 않는다(무효 표본 처리·벽돌 세분이 벽에서 일어남).
- 이동 객체가 경계를 지나며 값이 연속이다(벽돌 경계 보간).
- 벽 안에 들어간 표본점은 무효로 표시되고 이웃 값으로 채워진다.
- 레벨 나누기(9.5.2절): 주 Level + 다른 Level 둘을 함께 굽고, 런타임에서 셋을 편입한 표본 값이 나누기 전 전체 결과와 같다. 한 Level을 해제하면 그 벽돌이 빠지고 주 Level 값으로 돌아온다. Level 인스턴스 둘은 서로 다른 결과를 주 Level 데이터에 갖는다(9.6절).

### 13.8 작업 흐름(LT05)

- 메시·광원·머티리얼(참조 텍스처·함수 포함)·설정·하늘·portal 각각을 바꾸면 지문(앞의 셋은 항목, 뒤의 셋은 환경 — 11.3.1절)이 바뀌고 stale 수가 맞다. 관계없는 필드(이름, Movable 광원)는 지문을 바꾸지 않는다.
- 다시 굽기 영향 범위(12.5절): 바꾼 입력마다 영향 집합이 기대 집합과 같다.
- 굽기 중 취소 → 이전 에셋 그대로, 재개 → 한 번에 구운 것과 checksum 같음.
- worker 강제 종료·결과 파일 손상(byte 하나 바꿈) → 게시 0, Error.
- 저장 도중 실패 주입 → 이전 에셋 그대로.
- 에셋 너겟 손상: 굽기 머티리얼 표면 데이터 캐시(6.4절)의 byte 하나를 바꾸면 `CorruptData`로 감지하고 Warning과 함께 다시 계산한다. 손상된 값으로 굽지 않는다. `LevelLightingData` 손상은 적재 오류(`CorruptData`)이고 그 Level은 미구움 규칙(11.3절)으로 그려진다.
- 쿠킹한 게임에서 같은 영상.

### 13.9 UE 대조

UE 교환 묶음(UnrealExchange)으로 같은 장면을 UE 5.8에서 GPU Lightmass로 굽고, 결과 라이트맵을 내보내 Ignis 결과와 비교한다. 알고리즘·표본열이 달라 같은 값은 아니다. 평균 조도 비(±5%)와 그림자 경계 위치로 비교하고, 차이는 원인과 함께 기록한다. UE 쪽 내보내기는 RocksExport 플러그인에 추가한다(단계 IG-U).

### 13.10 editor·headless 동일성과 누수(LT06)

- 같은 레벨을 Strata Build Lighting과 `bake-lighting`으로 각각 구우면 `BakeScene` revision과 결과 checksum이 같다(같은 seed·설정·백엔드).
- 같은 굽기를 같은 프로세스(에디터)에서 10회 반복한다: 매회 checksum 같음, 끝난 뒤 에셋 lease 수·살아 있는 객체 수·`StaticLighting` 등록부 항목 수·프로세스 메모리(작업 집합)가 첫 회 뒤 값으로 돌아온다(메모리는 허용 폭 안 — 할당자 캐시 때문).
- 취소·worker 실패·게시 실패 각각 뒤에도 같은 값이 돌아온다. worker 프로세스는 남지 않는다(자식 프로세스 목록 대조).
- 스레드 수 불변: worker 스레드 1·4·전체로 구운 checksum이 같다(Embree BVH·동률 hit·OIDN TBB — 3.5·8.2·10.3절). 겹친 동일 평면 기하가 있는 장면을 넣는다.
- GPU 없는 전체 굽기(계획 14.10절): `bake-lighting --backend=Cpu`가 Graphics 장치를 하나도 만들지 않고(장치 생성 계수 0) 검사·굽기·후처리·게시를 끝낸다.
- 판정은 명시 gate(굽기 완료 신호) 뒤에 한다. 시간 대기에 기대지 않는다.

### 13.11 진행 중 미리보기(IG-V)

- 미리보기를 켠 에디터 굽기, 우선순위를 여러 번 바꾼 굽기, 미리보기 없는 굽기의 checksum이 같다.
- 굽기 중 편집: 메시를 옮기고 명시 flush 명령으로 재시작을 일으키면, 끝난 결과가 옮긴 뒤 장면을 처음부터 구운 것과 checksum이 같다. 옛 revision 결과는 게시되지 않는다.
- tile 스냅샷: tile마다 스냅샷 표본 수가 늘고, 마지막 스냅샷이 완료 값과 같다(denoise `None`일 때). 진행 막대는 미리보기 텍스처에만 있고 최종 텍스처에는 없다.
- `DuringInteractivePreview`: 최종 값이 tile별 denoise 값과 같고, 에디터·headless checksum이 같다.
- 취소하면 미리보기 층이 내려가고 이전 게시 결과(또는 미구움)로 돌아온다. 스냅샷 파일이 남지 않는다.
- headless는 `ignis.previewTile` 사건이 없다.
- Strata 화면: 진행 중 viewport를 스냅샷으로 직접 확인한다(IG-V 끝).
