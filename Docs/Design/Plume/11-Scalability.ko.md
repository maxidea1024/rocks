# 11. 규모 조절

## 11.1 품질 수준

- 효과 품질 수준은 CVar `plume.QualityLevel`(값 0–4 = Low·Medium·High·Epic·Cinematic)이다(UE `fx.Niagara.QualityLevel`과 같은 단계 수). 값은 효과 품질 묶음 `CVarGroup`(UE `sg.EffectsQuality` 대응)이 다른 효과 CVar와 함께 정한다(메모리 "CVar supersedes console settings"). 시스템이 읽는 것은 CVar 값 하나이고, 묶음은 그 값을 쓰는 쪽이다.
- 품질 수준 이름·수는 프로젝트 설정에서 바꿀 수 있다(UE `UNiagaraSettings::QualityLevels`).

## 11.2 `PlatformFilter`

UE `FNiagaraPlatformSet`(`NI/Classes/NiagaraPlatformSet.h:308`)과 같은 세 축의 조건이다.

| 축 | 내용 |
|---|---|
| 품질 수준 mask | 켜지는 품질 수준 비트 |
| 장치 프로필 상태 | 프로필 이름 → 품질 mask(프로필마다 덮기). 실행 중 판정은 ConfigSystem 기기 프로필 `DeviceProfile`(부모 상속 포함)로 한다. 쿠킹 때 거르기는 대상 플랫폼의 TargetProfile(Developer, AssetSystem 10장)에 속한 기기 프로필 전부를 모아 "어느 기기에서도 안 켜짐"일 때만 뺀다 |
| CVar 조건 | CVar 이름, 통과·실패 반응(None·Enable·Disable), bool 값 또는 int·float 범위 |

- 판정 결과는 "이 플랫폼·이 품질에서 켜짐"이다. 쿠킹 때 대상 플랫폼에서 절대 켜지지 않는 이미터·렌더러·모듈은 **쿠킹에서 뺀다**(UE와 같다 — 용량·컴파일 절약). 실행 중 품질 변경으로 켜질 수 있는 것은 남긴다.
- 같은 대상에 서로 겹치는 필터(이미터 규모 override 둘이 같은 품질에 걸리는 등)는 편집기 충돌 표시(UE `FNiagaraPlatformSetConflictInfo`)와 검증 오류로 알린다.

## 11.3 `PlumeScaleProfile`(UE Effect Type)

| 필드 | UE | 설명 |
|---|---|---|
| `updateFrequency` | `UpdateFrequency` | 규모 판정 빈도: SpawnOnly·Low·Medium·High·Continuous |
| `cullReaction` | `CullReaction` | 컬링될 때: Kill(`Deactivate`), Kill and Clear, Asleep(`DeactivateResume`), Asleep and Clear, Pause(UE `ENiagaraCullReaction` 5값) |
| `significance` | `SignificanceHandler` | 중요도 계산기: 거리(가까울수록 중요)·나이(새것일수록) — 확장 가능 클래스 |
| `systemSettings` | `SystemScalabilitySettings` | 품질별(`PlatformFilter`) 설정 배열(11.4절) |
| `emitterSettings` | `EmitterScalabilitySettings` | 품질별 이미터 설정: 생성 수 배율(`SpawnCountScale`) |
| `allowCullingForLocalPlayers` | 같음 | 로컬 플레이어 소유 효과도 컬링할지 |
| `performanceBaseline`(편집) | `PerformanceBaselineController` | 기준 효과와 성능 비교(18.8절) |

## 11.4 시스템 규모 설정

UE `FNiagaraSystemScalabilitySettings` 필드 그대로다.
- **거리 컬링**: `maxDistance`.
- **인스턴스 수**: 스케일 프로필 전체 최대 `maxInstances`, 시스템당 최대 `maxSystemInstances`. 넘으면 중요도 낮은 것부터 컬링.
- **가시성**: 렌더되지 않으면 컬링, view frustum 밖이면 컬링, frustum 밖 사전 컬링 허용, frustum 밖 최대 시간·렌더 없는 최대 시간.
- **전역 예산**: 효과 전체 시간 예산 사용률로 컬링·거리 배율·인스턴스 수 배율 조정(선형 ramp 셋). 예산 값은 CVar `plume.GlobalBudget.Ms`(UE `fx.Budget.*` 대응), 측정 원천은 8.13절 계측. 이 예산 제어기는 EIP AAA05(공통 budget arbitration)의 VFX 참가자로 등록해 비용 근거·우선순위·최저 품질·히스테리시스를 공통 조정기에 낸다. 공통 조정기가 생기기 전에는 효과 예산만 단독으로 돈다.
- **cull proxy**: 모드(UE `ENiagaraCullProxyMode` 그대로 None·Instanced_Rendered), 최대 proxy 수(기본 32).
- 시스템·이미터 자산의 override는 항목별 Optional로 프로필 값을 덮는다.

## 11.5 판정 흐름

`PlumeScaleManager`(스케일 프로필마다, 월드 관리자 소유)가 `updateFrequency`마다 등록된 인스턴스를 모아:
1. 플랫폼 필터로 꺼진 시스템 제외.
2. 거리·가시성 판정. view 정보는 Renderer의 지난 프레임 가시성(primitive 가시 표지)을 쓴다.
3. 중요도 계산, 인스턴스 수 상한 적용(중요도 정렬).
4. 전역 예산 배율 적용.
5. 결과를 `cullReaction`으로 인스턴스에 적용(실행 상태 원천 = Scalability, 8.4절).

판정은 worker에서 병렬로 하고(인스턴스 수 수천), 결과 적용만 게임 스레드다. 판정 비용은 TraceSystem에 따로 보인다.

## 11.6 풀링

- 효과 풀(`EffectPool`, 월드마다): 자주 생성·파괴되는 효과(총탄 충돌 등)의 컴포넌트·인스턴스를 재사용한다. 풀 방식은 UE `ENCPoolMethod` 그대로다: 공개 값 None·AutoRelease(완료 시 자동 반환)·ManualRelease(호출자가 반환), 내부 값 ManualRelease_OnComplete(반환 요청 뒤 완료 때 반환)·FreeInPool(풀 안에 있음 표지).
- 반환 시 상태 초기화 규칙: 매개변수 override 제거, 부착 해제, 변환 초기화. 반환된 효과를 계속 참조하는 코드는 개발 빌드에서 검출(풀 세대 번호 불일치 → 오류 로그).
- 풀 크기 상한·미리 채우기·오래된 항목 정리는 프로젝트 설정(UE `UNiagaraSettings`의 풀 항목 대응).

## 11.7 cull proxy

컬링된 효과를 아주 싸게 대신 그리는 기능(UE `UNiagaraCullProxyComponent`). 같은 시스템의 컬링된 인스턴스 여럿을 proxy 하나가 대표 시뮬레이션 하나로 instanced 렌더한다. 렌더러의 `allowInCullProxies`가 거짓이면 proxy에서 빠진다. CD16대로 별도 컴포넌트가 아니라 `EnginePlume` 내부 기능이다.

## 11.8 미리보기

시스템 편집기 규모 모드(18.8절)가 품질 수준·플랫폼·거리를 바꿔 미리보고, 각 이미터·렌더러가 켜지는지 표시한다.

## 11.9 프로젝트 설정

UE `UNiagaraSettings`(`NI/Public/NiagaraSettings.h`)·`UNiagaraEditorSettings`(`NIE/Public/NiagaraEditorSettings.h`) 대응이다. 런타임 설정은 ConfigSystem `Engine` branch의 설정 struct `PlumeSettings`, 편집기 설정은 `Editor` branch의 `PlumeEditorSettings`다. 각 enum의 `ProjectDefault` 값은 이 설정을 따른다.

| 묶음 | 필드(UE 대응) |
|---|---|
| 타입 등록 | 추가 매개변수 타입·payload 타입·enum(`AdditionalParameterTypes`·`AdditionalPayloadTypes`·`AdditionalParameterEnums`) |
| 시뮬레이션 | LWC 사용·tile 갱신 모드(`bSystemsSupportLargeWorldCoordinates`·`LargeWorldCoordinateTileUpdateMode` — 5.5절), 프레임 시간 상한(`bLimitDeltaTime`·`MaxDeltaTimePerTick`), 정확한 quaternion 보간 |
| 규모 | 기본 스케일 프로필(`DefaultEffectType`), 품질 수준 이름(`QualityLevels` — 11.1절), 플랫폼 필터 이름 바꿈(`PlatformSetRedirects`) |
| 렌더 기본값 | motion vector·pixel coverage·정렬 정밀도·GPU 반투명 지연(8.11절)·광원 노출 혼합 기본값, 기본 렌더 타깃·격자 형식, Component 렌더러 클래스별 경고 |
| 컴파일 | 이름공간 쓰기 위반 심각도(`InvalidNamespaceWriteSeverity`), 엄격한 스택 타입, 바이트코드 제거 방식(`ByteCodeStripOption`), 컴파일 방식, 컴파일 때 메타데이터 생성 |
| 기록 | 기록 보조 파일 기본 경로(`SimCacheAuxiliaryFileBasePath` — 13장) |
| PSO | 기본 PSO 미리 컴파일 설정(`DefaultPSOPrecacheSettings` — ShaderSystem PSO 캐시 규칙) |
| 풀 | 풀 크기 상한·미리 채우기·정리 주기(11.6절) |
| 편집기(`PlumeEditorSettings`) | 기본 템플릿·자산, 새 자산 마법사 동작, 미리보기 viewport(궤도 모드 — UE `bSystemViewportInOrbitMode`), 스택 표시(변환 가능한 입력 보이기 등), 그래프 핀 색, 자동 재생·자동 컴파일, 검증 규칙 묶음 기본값(18.9절) 등 UE 편집기 설정 82개 항목 |

필드 이름은 Rocks식(camelCase, `b` 접두 없음)으로 옮기고 UE 이름은 이 표에만 둔다.
