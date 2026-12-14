# 5. 매개변수와 데이터

## 5.1 타입

UE `FNiagaraTypeDefinition`의 정의 함수(`NI/Public/NiagaraTypes.h`)에 나오는 타입을 모두 둔다.

| Plume 타입 | UE | 저장 | 비고 |
|---|---|---|---|
| `float` | Float | float 성분 1 | |
| `half` | Half | half 성분 1 | 속성 압축 대상(6.7절). 스크립트 안에선 float로 계산 |
| `vec2`·`vec3`·`vec4` | Vec2·Vec3·Vec4 | float 2·3·4 | |
| `halfVec2`·`halfVec3`·`halfVec4` | HalfVec* | half 2·3·4 | |
| `color` | Color(LinearColor) | float 4 | |
| `quat` | Quat | float 4 | |
| `matrix` | Matrix4 | float 16 | |
| `position` | Position | float 3 | LWC 위치. 5.5절 |
| `int` | Int | int32 1 | |
| `bool` | Bool | int32 1 | 참 = −1(모든 비트), 거짓 = 0. VM·GPU 같은 표현(UE와 같다) |
| `id` | ID(`FNiagaraID`) | int32 2(index, acquireTag) | 영속 ID |
| `randInfo` | RandInfo | int32 3 | 무작위 시드 묶음 |
| enum | 사용자 enum(`UEnum`) | int32 1 | 리플렉션 `ROCKS_ENUM`을 그대로 쓴다 |
| 단순 struct | `UScriptStruct`(POD 성분만) | 성분별 펼침 | `ROCKS_STRUCT`, 성분이 위 타입만일 때. 예: `CollisionEvent` |
| `double` | Double | — | 매개변수 저장소(게임 쪽)에만. 스크립트로 넘길 때 `position`·`float`로 바꾼다 |
| 객체 참조 | UObject·Material·StaticMesh·Texture·RenderTarget | 저장소 객체 slot | 포트·렌더러 binding 용 |
| 포트 | DataInterface | 저장소 포트 slot | 9장 |
| 매개변수 맵 | ParameterMap | — | 그래프 전용(핀 타입) |
| 일반 수치 | GenericNumeric·Wildcard | — | 그래프 전용, 컴파일 때 구체 타입으로 정해짐 |

타입 등록표 `PlumeTypeRegistry`는 사용자 enum·struct를 등록받는다. 등록 조건(성분이 수치·bool·enum만)을 어기면 `InvalidArgument`다.

## 5.2 이름공간

UE 이름공간(`NIC/` `PARAM_MAP_*_STR`)을 그대로 쓴다. 이름은 사용자가 보고 UE 문서·자료와 1:1로 맞아야 하는 표시 문자열이라 바꾸지 않는다(PUD7).

| 이름공간 | 쓰기 가능 | 수명 | 설명 |
|---|---|---|---|
| `Engine.` | 아니오 | 프레임 | 엔진이 채우는 값: `Engine.DeltaTime`, `Engine.Time`, `Engine.RealTime`, `Engine.Owner.Position`·`Velocity`·`Rotation`·`Scale`·`SystemLocalToWorld`…, `Engine.System.Age`·`TickCount`…, `Engine.Emitter.NumParticles`·`TotalSpawnedParticles`…, `Engine.ExecutionCount` |
| `User.` | 시스템 밖(컴포넌트·Sparks) | 인스턴스 | 노출 매개변수 |
| `System.` | 시스템 스크립트 | 인스턴스 | 시스템 속성 |
| `Emitter.` | 이미터 스크립트 | 이미터 인스턴스 | 이미터 속성. 시스템 단계에선 `<이미터 이름>.`으로 접근 |
| `Particles.` | 입자 스크립트 | 입자 | 입자 속성(데이터셋) |
| `Particles.Initial.` / `Particles.Previous.` | 자동 | 입자 | 생성 시 값 / 이전 프레임 값(쓰면 컴파일러가 속성을 만든다) |
| `Module.` | 모듈 입력 | 호출 | 모듈 입력. 스택에서 값 설정 |
| `Output.Module.`·`Output.` | 모듈 | 단계 | 모듈 출력 |
| `Local.Module.`·`Local.` | 모듈 | 호출 | 모듈 지역 |
| `Transient.` | 모두 | 단계 | 단계 안에서만 사는 임시 |
| `StackContext.` | 모두 | 단계 | 현재 단계의 문맥 이름공간(입자·이미터·시스템 중 하나로 바뀐다) |
| `Constants.` | 아니오 | 정적 | 즉시 상수(5.4절) |
| `NPC.` | 아니오 | 월드 | 매개변수 컬렉션 |
| `Array.` | 내부 | — | 배열 index |
| `ScriptPersistent.`·`ScriptTransient.` | 내부 | — | 컴파일러 내부 |

이름공간 수식자(namespace modifier) `Initial`·`Previous`와 사용자 정의 수식자를 지원한다(UE 매개변수 패널과 같다).

## 5.3 매개변수 저장소

`ParameterStore`는 매개변수 목록(이름·타입·offset)과 값 byte 배열, 객체 slot 배열, 포트 slot 배열을 가진다(UE `FNiagaraParameterStore`).
- 저장소 사이 **결합**: 원본 저장소의 값 변경이 대상 저장소들에 복사된다(UE `Bind`·`Tick`). 시스템 인스턴스는 User → 시스템 스크립트 실행 저장소 → 이미터 스크립트 실행 저장소 순서로 결합한다. 변경 표지(dirty)가 있을 때만 복사한다.
- **layout 고정**: 쿠킹된 실행 저장소 layout은 바뀌지 않는다. 컴포넌트가 없는 이름을 설정하면 `NotFound`를 돌려주고 경고 로그를 낸다(조용히 버리지 않는다).
- **User 매개변수 redirection**: `User.X`와 `X` 둘 다로 설정할 수 있다(UE `FNiagaraUserRedirectionParameterStore`).
- 값 읽기·쓰기는 형 검사 함수만 연다(`SetFloat(name, v)` 등). 형이 다르면 `TypeMismatch`.

## 5.4 즉시 상수

모듈 입력에 직접 넣은 상수는 `Constants.<이미터>.<모듈>.<입력>` 이름의 즉시 상수가 된다(UE Rapid Iteration Parameter).
- 편집기에서 값을 바꾸면 **재컴파일 없이** 실행 저장소 값만 바뀐다. 이것이 편집 반응 속도의 핵심이다.
- 쿠킹 때 `bakeLiveConstants`가 켜져 있으면(기본 켬) 상수를 IR에 접어 넣고 다시 최적화한다(죽은 분기 제거 포함).
- static 입력(분기 선택·enum static switch)은 즉시 상수가 아니라 컴파일 입력이다(6.5절).

## 5.5 위치와 LWC

- `position` 타입은 시뮬레이션 공간의 float3이다. 세계 원점에서 먼 효과를 위해 시스템은 **LWC tile**을 가진다(UE `FNiagaraLWCConverter`). 세계 공간 이미터는 "시스템 tile 기준 상대 위치"로 시뮬레이션하고, 렌더러가 tile을 더해 세계 위치로 만든다.
- tile 갱신 모드(UE `ENiagaraLwcTileUpdateMode`, `NI/Classes/NiagaraSystem.h:214`): `ResetSimulation`(정한 tile 수 이상 움직이면 시뮬레이션을 처음부터), `Rebase`(모든 `position` 속성을 tile 차만큼 옮김 — 포트·행렬 속성은 못 옮기므로 오차 가능), `RebaseOrResetSimulation`(Rebase하다가 더 큰 tile 수를 넘으면 reset). 기준 tile 수는 CVar `plume.LwcTileRecache`·`plume.LwcTileForceReset`(UE `fx.LWCTileRecache`·`fx.LWCTileForceReset`)다. Rebase가 못 옮기는 속성 종류는 컴파일러가 경고로 알린다(UE는 주석에만 적음 — 개선).
- Rocks 좌표는 UE와 같다(cm, Z-up). 렌더러 LWC 표현(MaterialSystem tile + offset)과 같은 tile 크기를 쓴다.

## 5.6 입자 데이터셋

`ParticleSet`은 이미터 하나의 입자 데이터이고, 프레임마다 읽기 버퍼와 쓰기 버퍼 두 개를 오간다(UE `FNiagaraDataSet` 이중 버퍼).

- **layout**: 속성마다 float·int32·half 성분을 나눠, 성분마다 연속 배열(SoA)이다. 성분 배열 사이 간격(stride)은 인스턴스 수 × 4 byte(half는 2)를 16 byte 배수로 올린 값이다. VM은 4개씩 읽으므로 끝 여백이 필요하다.
- **버퍼 수명**: `ParticleBuffer`는 참조 수를 가진다. 렌더러가 읽는 동안 시뮬레이션은 다른 버퍼에 쓴다. 렌더 스레드 해제는 GPU 완료 뒤(fence)다.
- **할당**: `AutomaticEstimate`는 최근 최대치 기록으로 크기를 정한다(UE `FNiagaraEmitterInstance` 추정). `FixedCount`는 넘는 생성을 버리고 세어 둔다(디버그 HUD에 표시). 상한은 이미터 설정과 전역 상수 `MaxParticlesPerEmitter`(구현에서 측정해 정함)다. 넘으면 경고 로그 한 번과 버림 카운터.
- **GPU**: 같은 layout의 float·int·half 버퍼 셋, 인스턴스 수는 인스턴스 수 버퍼의 slot 하나(8.11절).
- **ID 표**: 영속 ID를 쓰면 `idToIndex` 표와 free ID 목록을 가진다(8.6절).

## 5.7 시스템·이미터 인스턴스 데이터

시스템 단계 스크립트는 인스턴스를 행으로 하는 데이터셋 위에서 돈다. 열은 `System.*`·`Emitter.*`(이미터마다 접두)·`Engine.*` 값이다. 실행 전에 매개변수 저장소 값을 데이터셋 열로, 실행 뒤 열 값을 저장소로 옮기는 결합 표를 컴파일 결과에 둔다(UE `FNiagaraParameterDataSetBinding`·`SpawnInstance*Binding`·`UpdateInstance*Binding`). 이 결합 표가 있으면 매개변수 이름 조회 없이 offset 복사만 한다.
