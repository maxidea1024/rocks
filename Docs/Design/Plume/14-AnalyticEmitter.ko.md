# 14. 해석 이미터

## 14.1 개념

해석 이미터(`AnalyticEmitter`, UE Stateless Emitter, 편집기 표시 이름 Lightweight Emitter)는 입자 상태를 저장하지 않는다. 입자의 생성 시각과 index만 알면 나이(age)로부터 모든 속성을 닫힌 식으로 계산한다. 그래서 프레임마다 시뮬레이션 데이터셋을 갱신하지 않고, 렌더 직전에 GPU(또는 CPU)에서 필요한 속성을 한 번에 계산한다. 단순한 효과(불티·먼지·폭발 섬광)를 아주 싸게 많이 그리기 위한 것이다.

제약(UE와 같다): 그래프·사용자 스크립트 없음, 정해진 C++ 모듈만, 이벤트·시뮬레이션 단계·포트 대부분 없음, 모듈은 나이에 대한 식이어야 함(충돌 같은 상태 의존 동작 불가).

## 14.2 자산 구성

| 항목 | 내용 | UE |
|---|---|---|
| 템플릿 | 허용 모듈 목록(`AnalyticEmitterTemplate` 자산) | `UNiagaraStatelessEmitterTemplate::Modules` |
| 생성 목록 | 생성 정보 배열: 종류(Burst·Rate), 시작 시각, 수 분포(정수 범위), 비율 분포, 사용 여부, 생성 확률, 반복 횟수 제한 | `FNiagaraStatelessSpawnInfo` |
| 모듈 | 템플릿이 허용한 모듈 인스턴스와 설정(분포 값) | `Modules` |
| 렌더러 | 일반 렌더러 설정 재사용(sprite·mesh·ribbon·light — 모듈이 내는 속성만 binding 가능) | `RendererProperties` |
| 이미터 상태 | 수명 주기(한 번·반복, 반복 시간·횟수, 비활성 반응) | `FNiagaraEmitterStateData` |
| 결정성·시드 | | `bDeterministic`·`RandomSeed` |
| 고정 경계 | 항상 Fixed(기본 ±100 cm) | `FixedBounds` |
| 플랫폼·규모 | `PlatformFilter`·규모 override | 같음 |
| 기능 mask | CPU·GPU 등 허용 기능 | `AllowedFeatureMask` |

## 14.3 모듈

UE 27종(`NI/Internal/Stateless/Modules/`, 28번째 파일은 공용 `NiagaraStatelessModuleCommon`)을 같은 이름·같은 식으로 둔다: AccelerationForce, AddVelocity, ApplyOwnerScaleToAttributes, CalculateAccurateVelocity, CameraOffset, CurlNoiseForce, DecalAttributes, Drag, DynamicMaterialParameters, GravityForce, InitialMeshOrientation, InitializeParticle, LightAttributes, MeshIndex, MeshRotationRate, RotateAroundPoint, ScaleColor, ScaleMeshSize, ScaleMeshSizeBySpeed, ScaleRibbonWidth, ScaleSpriteSize, ScaleSpriteSizeBySpeed, ShapeLocation, SolveVelocitiesAndForces, SpriteFacingAndAlignment, SpriteRotationRate, SubUVAnimation.

모듈 계약(UE `NiagaraStatelessModule.h:51–65` 주석과 같다):
1. **기능 mask**: 모듈이 지원하는 대상(GPU 미지원이면 GPU 비트 제거). 템플릿·모듈 조합의 mask가 비면 편집 오류.
2. **빌드**: 쿠킹(또는 편집 변경) 때 모듈이 차례로 빌드 데이터를 쌓는다(분포 → LUT·상수).
3. **매개변수 구조**: 빌드 결과로 셰이더 매개변수 layout을 정한다.
4. **실행 시 설정**: 실행 중엔 미리 만든 값만 넣는다(가볍게).

분포 값(`PlumeDistribution` — UE `FNiagaraDistributionRange*`·`NiagaraStatelessDistribution.h`): 상수·범위(균등)·커브·색 그라데이션·User 매개변수 binding. 분포 편집기는 18.4절.

**분포 표현식**(UE `NI/Internal/Stateless/Expressions/`): 분포 값 자리에 작은 식 나무를 둘 수 있다. 타입 다섯(Float·Vec2·Vec3·Vec4·Color)마다 노드 종류 Constant·Binding(User·시스템 매개변수)·Add·Subtract·Multiply·Divide가 있다. 빌드 때 상수로 접히는 것은 접고, binding이 남으면 실행 시 설정 단계(4번)에서 한 번 계산해 셰이더 상수로 넣는다(입자마다 계산하지 않음 — UE와 같다). Plume 이름은 `PlumeAnalyticExpression`이고 편집기는 분포 편집기 안의 식 모드다.

## 14.4 실행

- CPU: 렌더 데이터가 필요할 때 살아 있는 입자 index 범위를 생성 목록에서 계산하고, 모듈 식을 순서대로 평가해 렌더러 버퍼를 채운다. 구현은 C++ SIMD(PlumeVm 해석기를 거치지 않음 — 식이 고정이라).
- GPU: compute 셰이더 하나(`Engine/Shaders/Private/Plume/Analytic/*.rsf`, UE `NISH/Private/Stateless/`)가 모듈 셰이더 조각을 순서대로 실행해 렌더 버퍼를 만든다. 간접 draw 인자도 같은 dispatch에서.
- 같은 이미터 CPU·GPU 결과는 허용 오차 안에서 같아야 한다(22.2절).
- 시뮬레이션 데이터셋이 없으므로 파티클 읽기 포트·기록·이벤트의 원천이 될 수 없다. 편집기는 이런 연결을 만들 수 없게 막는다.

## 14.5 일반 이미터로 바꾸기

편집기에서 "일반 이미터로 변환"을 제공한다(UE `NiagaraConvertInPlace*` 유틸리티 대응): 해석 모듈을 같은 동작의 그래프 모듈(19장)로 바꾼 일반 이미터를 만든다. 반대 방향(일반 → 해석)은 모든 모듈이 해석 대응을 가질 때만 허용하고, 아니면 대응 없는 모듈 목록을 보여 준다.
