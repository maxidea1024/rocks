# 1. 목적·범위

## 1.1 사용자 지시

- 2026-12-14: "언리얼의 나이아가라 시스템을 도입해야함. 이름은 Plume임. 우선 자료조사를 해봐. `c:\github\UnrealEngine` 코드를 기본으로 하고, 런타임 뿐만 아니라 에디터도 완성하기 위한 스펙을 작성해야함."
- 같은 날: "스펙 작성후 반드시 리뷰어를 붙여야함." 리뷰 결과와 조치는 24장 개정 기록에 표로 남긴다.

기존 결정과의 관계는 다음과 같다.

| 기존 결정 | 내용 | 이 문서에서 |
|---|---|---|
| EIP 21절 | VFX는 System/Emitter/Module/Parameter, CPU 입자 기준 다음 GPU compute·indirect draw. typed module IR에서 CPU bytecode·GPU shader 생성. bounded counter, GPU 충돌은 시각 전용, 네트워크엔 효과 이벤트·매개변수만 | 그대로 따른다(6·8·12장) |
| EIP 21.1절 | ribbon·mesh·decal renderer, event, data interface, GPU readback 지연, simulation cache | 10·9·13장 |
| EIP 표 "VFX·simulation cache" | CPU/GPU·ribbon/mesh·data interface·reaction/motion·scrub 필수 M4–M8, 고급 fluid·sparse volume 후속 | 20장 단계에 반영. fluid는 1.4절 |
| CC CD16 | UE `UFXSystemComponent`·`UNiagaraComponent` 대응 `EffectComponent` 하나, Cascade 제외 | 12.1절 |
| CC CR38·CM21 | VFX 시스템(System·Emitter·Module, CPU → GPU) 선행, 효과 컴포넌트 묶음 | 20장 PU5·PU9 |
| CC 9장 | `UNiagaraCullProxyComponent`는 효과 내부 기능 | 11.7절 |
| EngineShaders SLQ3 | Niagara 플러그인 셰이더는 후속(VFX 문서가 정함). A21 정렬·A05 정점 입력·A07 메시 pass 재사용 | 10장, PUR3 |
| NodeGraph | 공통 그래프 모델·GraphView | 6·17장. Plume 스크립트 그래프는 NodeGraph 문서다 |
| 머티리얼 에디터 | UE 동일 수준 실사용 편집기, 축소 금지, 평면 UI | 편집기도 같은 기준(15장) |

## 1.2 목표

1. UE 5.8 Niagara로 만들 수 있는 효과를 Plume에서 같은 방식으로 만들 수 있다. 같은 모듈 구성·같은 매개변수 의미·같은 렌더 결과(허용 오차 안)다.
2. 런타임: CPU·GPU 시뮬레이션, 렌더러 8종, 데이터 포트 UE 목록 전부(우선순위로 단계 분할), 이벤트·시뮬레이션 단계·격자, 규모 조절, 기록·굽기, 해석 이미터, 효과 채널.
3. 편집기: 시스템·이미터·스크립트·매개변수 컬렉션·매개변수 라이브러리·스케일 프로필·효과 채널·기록·검증 규칙 집합·해석 이미터 템플릿 편집기. UE 기능을 빠짐없이 갖추고, UE 한계는 같은 단계에서 개선한다(메모리 "UI better than UE").
4. 성능: 같은 효과가 같은 장비에서 UE와 같거나 더 빠르다(22.4절 측정 기준).

## 1.3 범위

| 영역 | 포함 |
|---|---|
| 자산 | 시스템, 이미터(버전·상속), 스크립트(모듈·함수·동적 입력), 매개변수 컬렉션·인스턴스, 매개변수 라이브러리(UE Parameter Definitions), 스케일 프로필(UE Effect Type), 효과 채널(UE Data Channel), 기록(UE Sim Cache), 해석 이미터 템플릿, 검증 규칙 집합 |
| 실행 | 월드 관리자, 시스템 시뮬레이션 묶음, 인스턴스 상태 기계, 이미터 수명, 생성(rate·burst·보간), 죽음·압축, 영속 ID, 로컬 공간·LWC, 경계, warmup·seek·고정 틱, 결정성 |
| VM | 바이트코드 형식, SIMD 해석기, 외부 함수 호출, 로드 시 검증, 병렬 chunk |
| GPU | compute 백엔드, 인스턴스 수 관리, free ID, 정렬, 간접 dispatch·draw, readback, 반투명 지연 설정, 시뮬레이션 단계·격자 |
| 렌더 | sprite·ribbon·mesh·light·component·decal·volume, 정렬, 머티리얼 매개변수 결합, motion vector, cutout |
| 데이터 포트 | UE 5.8 목록 전체(9장 표) |
| 규모 | 품질 수준, 플랫폼 필터, 스케일 프로필, 중요도, 컬링, 전역 예산, 풀링, cull proxy |
| 게임 | `EffectComponent`, Sparks 노출, 효과 채널, 매개변수 컬렉션, 애니메이션 알림, 프리팹·레벨 배치, 네트워크 규칙, 컷신 연결점 |
| 도구 | 컴파일러, 쿠킹, commandlet(검증·덤프·일괄 컴파일), 기록·굽기 |
| 편집기 | 15–18장 전부 |
| 라이브러리 | 19장 기본 모듈·동적 입력·함수·템플릿·예제 |

## 1.4 범위 밖과 후속

| 항목 | UE | 판정 | 근거 |
|---|---|---|---|
| Cascade와 변환기 | `PL/FX/Cascade`, `CascadeToNiagaraConverter` | 제외 | CD16. 옛 FX 시스템 |
| `NiagaraFluids` | 베타 플러그인(격자 유체 콘텐츠) | 후속 | EIP "고급 fluid 후속". 필요한 런타임 기반(격자 데이터 포트·시뮬레이션 단계·neighbor grid)은 이 문서 범위라 후속은 콘텐츠·전용 모듈만 |
| `NiagaraUIRenderer` | 실험 | 후속 | UI 툴킷 결정 뒤. 23장 PUO5 |
| `NiagaraNanite` | 실험 | 후속 | Polyte(UE Nanite 대응) 구현 뒤 |
| `NiagaraMRQ` | 베타, Movie Render Queue 연결 | 후속 | Rocks에 MRQ 대응 없음 |
| `NiagaraInsights` | Unreal Insights 연결 | 대체 | Rocks TraceSystem 채널로 직접(8.13절) |
| `NiagaraSimCaching`·본체 `NI/Public/MovieScene/`(시스템 트랙·생성 구간·매개변수 트랙) | Sequencer 트랙 | 계약만 | 기록 자산·재생은 13장. 효과 트랙(시스템 생성 구간·User 매개변수 트랙)과 기록 트랙은 컷신 편집기 `EditorSequence`가 생길 때 그 문서가 만들고, 트랙 모델은 18.3절 효과 타임라인과 공유한다(PUR9, PUD27) |
| OpenVDB 출력 | `NiagaraOpenVDB.h` | 후속 | 외부 라이브러리 판단 필요(23장 PUO6) |
| Verse 연결 | `INiagaraVerseReflectionUtilities.h` | 제외 | Rocks 스크립트는 Sparks |
| Python 갱신 스크립트 | 이미터 버전 `PythonUpdateScript` | 대체 | Sparks 도구 스크립트 또는 C++ 변환 hook(16.9절) |
| 레거시 | `_DEPRECATED` 필드, 옛 Interpolated 표지, 옛 SubUV V1 모듈 | 제외 | 메모리 "No backward compat". UE 레거시는 근거로 삼지 않는다 |

## 1.5 원칙

- **UE 구조 따르기.** 애매하면 UE 5.8 방식이다. 다른 점은 21장 결정과 각 장 "UE와 다른 점"에 근거와 함께 적는다.
- **이름은 Rocks식.** 업계 공용어(emitter·particle·sprite·ribbon·module·spawn·burst·renderer)는 그대로 쓰고, Niagara 고유 용어는 새로 짓는다(3장).
- **좌표·단위는 UE와 같다.** cm, Z-up, 왼손 좌표계, UE 회전 순서. 모듈 기본값도 UE 값 그대로다.
- **조용한 대체 금지.** 지원하지 않는 기능·플랫폼은 컴파일 오류 또는 로그와 명시 상태로 드러낸다. 예: GPU 전용 데이터 포트를 CPU 이미터에 쓰면 컴파일 오류.
- **엔진 계층.** `Engine/Source/Runtime`에는 런타임 핵심만 둔다. 컴파일러·쿠킹은 Developer, 편집기는 Editor다(3.3절).
- **시험은 과하게.** VM 연산마다 스칼라 기준 비교, 모듈마다 golden, 렌더러마다 기준 영상(22장).
