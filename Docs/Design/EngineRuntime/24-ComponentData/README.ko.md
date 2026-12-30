# 엔진 런타임 — 24. 컴포넌트 데이터 먼저(D1–D5)

[목차](../README.ko.md)

## 24. 컴포넌트 데이터 먼저(D1–D5)

설계일 2026-11-24. 사용자 결정(2026-11-24): 렌더·물리 시스템 없이 정할 수 있는 컴포넌트 데이터는 지금 넣는다. [컴포넌트 도입](../../ComponentCatalog/05-BundleOrder.ko.md) 5절 "시스템이 없으면 컴포넌트를 만들지 않는다"에 대한 예외다. 이 장은 그 상세 설계다. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`(UE 5.8.4).

### 24.1 범위

| 묶음 | 내용 | 시스템 연결(나중) |
|---|---|---|
| D1 | 광원 컴포넌트(Point·Spot·Rect·Directional·Sky)와 광원 Actor | 렌더 장면 등록(CR12 SceneChangeList·RS1·RS3) |
| D2 | `PrimitiveComponent`, Shape(`BoxComponent`·`SphereComponent`·`CapsuleComponent`)와 Trigger Actor | 렌더 proxy(RS1), 충돌·overlap(CR16) |
| D2b | `MeshComponent`·`StaticMeshComponent`와 `StaticMeshActor`(24.3.1절 — StaticMesh 에셋 MA2b 뒤, 설계 [30장](../30-MeshComponents.ko.md)) | 렌더 proxy(RS1), 충돌(CR16) |
| D3 | `SplineComponent`(끝까지 동작) | 없음 |
| D4 | 이동(Movement·Rotating·Projectile·SpringArm·PathMover), sweep 없이 끝까지 동작 | sweep·충돌 응답(CR16) |
| D5 | 대기·높이 안개·decal·후처리 볼륨·반사 캡처 데이터 | RS6·RS9 등 |

기준:
- **데이터**는 UE 5.8의 속성·기본값·단위·Mobility 규칙이다. 리플렉션 영속 필드로 넣는다(`ROCKS_PROPERTY(ReadOnly)`, 변경은 setter — CR8 전 23.3절 규칙과 같다).
- **순수 계산**(단위 변환, 원뿔 각 clamp, 경계 구)은 지금 구현하고 UE 값으로 시험한다. 렌더러가 그대로 쓴다.
- **시스템 연결**은 하지 않는다. 시스템 상태(23.2절 `WantsSystemState`)를 요청하지 않으므로 아무것도 그리지 않는다. setter는 Render 시스템 상태가 있을 때만 다시 보내기를 표시한다(`MarkSystemStateDirty(Render)` — 상태가 없으면 아무것도 하지 않는다). 그래서 RS 단계가 상태를 붙이면 setter를 고치지 않아도 된다.
- 모듈은 World다(CameraComponent와 같은 자리 — 23.4절). 에셋 참조(텍스처·머티리얼)가 필요한 속성은 그 참조 필드 체계가 World에 들어올 때 넣는다(24.2.8절).

파일 배치(2026-11-25 사용자 지시 — [코드 스타일](../../../CodingStyle.md) "파일 배치"): 클래스마다 헤더·cpp 하나, 범주 폴더 `Lights/`·`Primitives/`·`Spline/`·`Movement/`·`Camera/`(D5는 `Environment/`·`PostProcess/`)를 `Public/World/`와 `Private/`에 같이 둔다. 같이 쓰는 타입은 `LightingChannels.h`·`LightUnits.h`·`PrimitiveTypes.h`·`SplineTypes.h`다. 공용 도우미는 `World/ComponentValueChecks.h`(setter 값 검사 — `rocks::component_checks`)(24.2.5절 root 준비 `World/ActorRootSetup.h`는 PF1e가 선언 subobject로 바꾸며 지웠다)이고 World 밖 컴포넌트 모듈(`WorldIntegration` — 30.1절)도 쓰므로 공개 헤더다(2026-11-25 D2b에서 Private에서 옮김). private은 `Private/Lights/LightUnitMath.h`(24.2.4절 단위 변환 — `rocks::light_math`)다.

묶음마다 설계 → 구현 → 리뷰어 1명 → 커밋으로 간다. D2는 24.3절이다. 이 장이 길어져 D3부터는 장을 나눈다: D3 [25장](../25-SplineComponent.ko.md), D4 [26장](../26-MovementComponents.ko.md), D5 [27장](../27-EnvironmentComponents.ko.md).

절별 문서:

- [24.2 광원](24.2-Lights.ko.md)
- [24.3 Primitive·Shape·Trigger](24.3-Primitives.ko.md)
