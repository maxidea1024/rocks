# 24. 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 0 | 2026-12-14 | 첫 초안. UE 5.8.4 Niagara 조사(2장), 런타임(3–14장)·편집기(15–19장)·단계 PU0–PU24·결정 PUD1–PUD40·요청 PUR1–PUR12·열린 항목 PUO1–PUO8 |
| 1 | 2026-12-14 | 리뷰 반영(24.1절). 25장(콘텐츠 전수 목록) 추가, 11.9절(프로젝트 설정)·16.13절(편집 API) 추가, 결정 PUD41–PUD44·요청 PUR13–PUR15·열린 항목 PUO9 추가 |
| 2 | 2026-12-14 | PU0 요청 알림 결과(23.1절 상태 표 — PUR1·PUR2·PUR6·PUR7·PUR14 닫힘), 머티리얼 회신 반영(10.8절 쿠킹 태그·편집기 진단). PU1 세부: 7.9–7.15절(모듈·부호화·검증기·연산 의미 표·수치 핵·실행·NaN), SIMD 기준 SSE2(PUD12), 영속 ID 결정성 확대(PUD42), 결정 PUD45–PUD48, PUO2·PUO7 닫힘, 22.2절 VM 시험 |

## 24.1 개정 0 리뷰

리뷰어 하나(초안을 모르는 서브에이전트)가 UE 5.8 원문과 다른 Rocks 설계 문서에 대조했다. 22건(높음 5·중간 9·낮음 8)과 의견 3건이다. 높음 다섯 중 넷(noise 미구현, gitdeps 목록, 단축키 주석 처리, 연산 수)은 UE 원문을 다시 열어 직접 확인했다. 모두 반영했다.

| # | 심각도 | 지적 | 조치 |
|---|---|---|---|
| 1 | 높음 | UE VM `noise`는 0을 돌려주는 미구현인데 "UE 식 golden 대조"로 씀. `random`은 batch별 xorwow라 값 대조 불가 | 7.4절: noise는 Plume 기준 simplex 식(PUD41), random은 분포 시험·시드 해시만 UE 대조. 20장 PU1·22.2절 고침 |
| 2 | 높음 | `EnginePlume`이 `PlumeRender`에 의존하는데 "서버는 Plume·EnginePlume만" — Server 타깃은 ClientOnly 링크 금지 | 3.3절: `PlumeRender`를 ClientOnly로, `EnginePlume`은 `PlumeSceneBridge` interface(PUD2). 22.2절 서버 링크 시험, PUR15 |
| 3 | 높음 | chunk별 free ID 구간과 "chunk 크기 바꿔도 bitwise 동일"이 모순. NEON bitwise 요구와 PUO2가 모순 | 7.6·8.10절: 결정성 이미터는 행 index 순 ID 배정(PUD42). 22.2절 VM 폭 줄을 아키텍처 안 bitwise로 |
| 4 | 높음 | gitdeps에 Niagara 콘텐츠 1,157개 uasset 경로가 있는데 "로컬 근거 없음"으로 범위를 작게 잡음 | 25장 전수 목록 생성, 19장 등급 P 신설·D 등급 폐지·범위 = 전수(PUD32), 2.10절·README·PUO1 고침 |
| 5 | 높음 | PUD36의 `Shift+D` 충돌은 UE에 없음 — Select Next·Previous Emitter·LOD 셋은 UE에서 주석 처리된 미구현 | 15.5절: 다섯 명령을 "UE 미구현, Plume 개선"으로 분리, PUD36 근거 고침, PUD44 |
| 6 | 중간 | VM 기본 98·합친 81(이전 100·79), 최적화기는 로드 시가 아니라 컴파일 시 | 2.4·7.4절·PU1·PUD13 고침, 1.3·3.3절 "로드 시 검증"으로 |
| 7 | 중간 | Sprite Alignment·Facing `Automatic`(기본값) 누락, GPU 반투명 지연 ProjectDefault 누락, SingleParticle은 Hidden | 10.3·8.11·8.7절 고침 |
| 8 | 중간 | 포트 표: Landscape GPU 전용, RenderTarget 계열 CPU도 가능, Array mesh 중복, MousePosition은 예제, "B = PU12" 오기, GPU 전용 A 포트가 PU8에 | 9.4·9.5절 고침, Texture 계열 B(PU9), A 포트 GPU 함수는 PU9 확인, PU9 내용 보강 |
| 9 | 중간 | 규모 모드 배치(v31·Emitter v1·Scalability Context·Active Scalability)와 다른 편집기 배치 누락 | 18.8·18.11절에 배치 이름·탭 구성, 디버거 배치 v1.11 |
| 10 | 중간 | SystemAdapter, 프로젝트 설정, GeometryCache 렌더러, Stateless Expressions, commandlet 넷, 레이 트레이싱 instance, 본체 MovieScene 트랙 누락 | 16.13절(PUD43)·11.9절·10.7절(PUO9)·14.3절·18.11절 표·10.1절 추가, 1.4절 MovieScene 행 고침 |
| 11 | 중간 | UE tick 그룹 → Rocks tick phase 대응 없음 | 8.2절 대응표(ERD3 demotion, ForceTickLast → PreRender) |
| 12 | 중간 | 장치 프로필을 TargetProfiles(쿠킹용)로 씀 | 11.2절: 실행 중 ConfigSystem `DeviceProfile`, 쿠킹 거르기만 TargetProfile |
| 13 | 중간 | 품질 수준을 CVarGroup이라 씀 — UE는 CVar + `sg.EffectsQuality` | 11.1절·3.4절·PUD22 고침 |
| 14 | 중간 | 스택 색이 틀림(UE는 System 파랑·Emitter 주황), 근거 파일 이름 틀림 | 16.2절 UE 값 표(`NiagaraEditorWidgetsStyle.cpp:103–113`) |
| 15 | 낮음 | 연산 범주 "Position 1"은 "Vector3"(Cross) | 6.3절 고침 |
| 16 | 낮음 | Stateless 모듈 27종(28번째는 공용 파일) | README·2장·14.3절·PU14·PUO1 고침 |
| 17 | 낮음 | 15.2절 "자산 종류 9개"인데 표는 11개 | 고침 |
| 18 | 낮음 | 의존 `Object` 모듈 없음 — `ObjectRuntime` | 3.3절 고침 |
| 19 | 낮음 | 6.7절 `ShaderMathSemantics`가 어느 문서에도 없음 | 소유 문서 요청 PUR13 |
| 20 | 낮음 | Strata 묶음 F `EditorPlume` 줄, ComponentCatalog 문구, PUR5 전제(A25가 HV 장을 이미 둠) | PUR14 추가, PUR1 범위 넓힘, PUR5 고침. "Strata 4장"을 9.3절로 고침 |
| 21 | 낮음 | 전역 예산을 EIP AAA05에 연결 안 함 | 11.4절 연결 |
| 22 | 낮음 | PU18 이미터 추가가 PU23 마법사에 기댐, PU5 `poolMethod`가 PU12 풀보다 먼저 | PU18에 이미터 고르기 화면만 앞당김, PU5는 None만 동작·다른 값은 경고 로그 |
| 의견 | — | PUD27 트랙 모델을 `EditorSequence`와 공유 | 18.3절·PUD27·PUR9 반영 |
| 의견 | — | PUD31 근거 — SystemAdapter 대응이 생기면 Sparks 안 기각 근거가 약해짐 | PUD31: hook은 편집 API 위, Sparks 바인딩은 후속으로 열어 둠 |
| 의견 | — | 시험 추가: 서버 링크, `CorruptData`·`VersionMismatch` 구분, 컴파일 결과 byte 재현, 분할 화면·VR view별 정렬 | 22.2·22.3절에 넷 모두 추가 |
