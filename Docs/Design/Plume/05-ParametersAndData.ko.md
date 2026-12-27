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

**객체 slot 공간(PU8f4 — 개정 166, 9.15.4절)**:
- 객체 slot마다 `PlumeObjectSpace`(`Asset`·`World`)를 둔다. `SetObject(name, value, space = Asset)`이고, World는 `object` 타입만 받는다(아니면 Warning 뒤 `TypeMismatch` — 값 그대로).
- `ObjectSpaceAt(index)`·`GetObjectSpace(name)`으로 읽는다. 결합 복사(`CopyAll`·`CopyDirty`)와 slot 다시 놓기(매개변수 더하기·지우기)가 공간도 옮긴다.
- 저장(`PlumeParameterArchive`)은 World slot을 `InvalidArgument`로 거절하고, 읽은 slot은 `Asset`이다.

## 5.4 즉시 상수

모듈 입력에 직접 넣은 상수는 `Constants.<이미터>.<모듈>.<입력>` 이름의 즉시 상수가 된다(UE Rapid Iteration Parameter).
- 편집기에서 값을 바꾸면 **재컴파일 없이** 실행 저장소 값만 바뀐다. 이것이 편집 반응 속도의 핵심이다.
- 쿠킹 때 `bakeLiveConstants`가 켜져 있으면(기본 켬) 상수를 IR에 접어 넣고 다시 최적화한다(죽은 분기 제거 포함).
- static 입력(분기 선택·enum static switch)은 즉시 상수가 아니라 컴파일 입력이다(6.5절). 스택은 최상위 static 모듈 입력 값을 즉시 상수와 같은 이름 꼴로 `staticValues`에 넣는다(6.12.7절 — 이름 꼴만 같다).

## 5.5 위치와 LWC

- `position` 타입은 시뮬레이션 공간의 float3이다. 세계 원점에서 먼 효과를 위해 시스템은 **LWC tile**을 가진다(UE `FNiagaraLWCConverter`). 세계 공간 이미터는 "시스템 tile 기준 상대 위치"로 시뮬레이션하고, 렌더러가 tile을 더해 세계 위치로 만든다.
- tile 갱신 모드(UE `ENiagaraLwcTileUpdateMode`, `NI/Classes/NiagaraSystem.h:214`): `ResetSimulation`(정한 tile 수 이상 움직이면 시뮬레이션을 처음부터), `Rebase`(모든 `position` 속성을 tile 차만큼 옮김 — 포트·행렬 속성은 못 옮기므로 오차 가능), `RebaseOrResetSimulation`(Rebase하다가 더 큰 tile 수를 넘으면 reset). 기준 tile 수는 CVar `plume.LwcTileRecache`·`plume.LwcTileForceReset`(UE `fx.LWCTileRecache`·`fx.LWCTileForceReset`)다. Rebase가 못 옮기는 속성 종류는 컴파일러가 경고로 알린다(UE는 주석에만 적음 — 개선).
- Rocks 좌표는 UE와 같다(cm, Z-up). 렌더러 LWC 표현(MaterialSystem tile + offset)과 같은 tile 크기를 쓴다.

## 5.6 입자 데이터셋

`ParticleSet`은 이미터 하나의 입자 데이터이고, 프레임마다 읽기 버퍼와 쓰기 버퍼 두 개를 오간다(UE `FNiagaraDataSet` 이중 버퍼).

- **layout**: 속성마다 float·int32·half 성분을 나눠, 성분마다 연속 배열(SoA)이다. 성분 배열 사이 간격(stride)은 할당 인스턴스 수 × 4 byte(half는 2)를 32 byte 배수로 올린 값이다(열 시작을 AVX2 폭에 맞춤). UE는 16 byte로 올린 뒤 16 byte를 더 둔다(SIMD 쓰기가 옆 열을 덮지 않게). PlumeVm은 열을 chunk register로 복사해 계산하고 유효 행만 되쓰므로(7.14절) 끝 여백이 필요 없다.
- **버퍼 수명**: `ParticleBuffer`는 읽기 참조 수를 가진다. 렌더러가 읽는 동안 시뮬레이션은 다른 버퍼에 쓴다. 렌더 스레드 해제는 GPU 완료 뒤(fence)다.
- **할당**: 모드는 UE `EParticleAllocationMode` 셋이다. `AutomaticEstimate`는 인스턴스들이 보고한 최대 할당의 중앙값으로 미리 잡는다. `ManualEstimate`는 이미터의 `preAllocationCount`로 미리 잡고 더 필요하면 늘린다. `FixedCount`는 `preAllocationCount`가 상한이라 넘는 생성을 버리고 세어 둔다(디버그 HUD에 표시). 전체 상한은 전역 상수 `PlumeMaxCpuParticlesPerEmitter` = 1,000,000(UE `fx.MaxNiagaraCPUParticlesPerEmitter` 기본값, PU12에서 CVar로 옮김)이다. 넘으면 경고 로그 한 번과 버림 카운터.
- **GPU**: 같은 layout의 float·int·half 버퍼 셋, 인스턴스 수는 인스턴스 수 버퍼의 slot 하나(8.11절).
- **ID 표**: 영속 ID를 쓰면 `idToIndex` 표와 free ID 목록을 가진다(8.6절).
- **생성 수**(PU8f5 — 9.16.3절): 버퍼마다 그 버퍼를 쓴 시뮬레이션 패스가 새로 만든 입자 수(`ParticleBuffer::SpawnedCount`, UE `NumSpawnedInstances`)를 가진다. 프레임 처음 0이고, 같은 프레임의 이벤트 처리기 패스는 현재 버퍼 값을 이어받으며, `SetDestinationCount`가 인스턴스 수보다 크면 줄인다. 현재 버퍼를 새 쓰기 버퍼로 복사해 바꾸는 길(`MakeCurrentWritable`·`RemoveRowSwap`·`AppendRow`)은 그대로 옮긴다. `MakeCurrentWritable`은 ID 표·`MaxUsedId`·이번 프레임 생성 ID도 지킨다(읽기 참조가 있을 때 tile을 옮겨도 ID 읽기가 끊기지 않는다).

## 5.7 시스템·이미터 인스턴스 데이터

시스템 단계 스크립트는 인스턴스를 행으로 하는 데이터셋 위에서 돈다. 인스턴스 데이터셋의 열은 `System.*`·`Emitter.*`(이미터마다 접두) 속성이다. 실행 전에 인스턴스별 매개변수(User·인스턴스별 엔진 값)를 매개변수 데이터셋 열로 옮기는 결합 표를 컴파일 결과에 둔다(UE `FNiagaraParameterDataSetBinding`·`SpawnInstance*Binding`·`UpdateInstance*Binding`). 이 결합 표가 있으면 매개변수 이름 조회 없이 offset 복사만 한다. PU5a(8.15절)부터 구현은 데이터셋 둘이다: 0은 인스턴스 데이터셋(`System.*`·이미터 속성 — 읽고 씀, 실행 뒤 이미터 단계가 이 열을 읽음), 1은 매개변수 데이터셋(`User.`·`Engine.Owner.`·`Engine.System.`·`Engine.Emitter.`·`Engine.<이미터>.` — 읽기만, 실행 전 인스턴스마다 근원 값을 행으로 옮김). 전역 엔진 값은 묶음 전체에 uniform 하나다.

## 5.8 `Plume` 모듈 뼈대(PU2)

PU2는 `Plume` 모듈을 만들고 타입·매개변수 저장소·입자 데이터셋·ID 표를 넣는다. 자산·시뮬레이션은 PU3·PU5다. PU2의 의존은 Core·ObjectRuntime(`ObjectHandle`)·PlumeVm(실행 바인딩 타입)이고, AssetRuntime·CurveAssets는 쓰는 단계에서 더한다. 모듈이 소유한 기본 할당자를 쓰고 공개 API에 할당자 인자를 두지 않는다.

### 5.8.1 타입 등록표

- `PlumeTypeId`는 등록표 index를 감싼 값이다. 0은 무효다. 5.1절 내장 타입은 고정 id(`PlumeTypes::Float`…)이고 프로세스마다 같다. 사용자 enum·struct id는 등록 순서로 정해지므로 저장 형식에 쓰지 않는다(저장은 타입 이름).
- 타입 종류 `PlumeTypeClass`: `Numeric`(float·half·int·bool과 그 묶음 — vec·color·quat·matrix·position·id·randInfo), `Enum`, `Struct`, `Double`, `Object`, `DataPort`, `GraphOnly`(ParameterMap·GenericNumeric·Wildcard).
- 각 타입의 `PlumeTypeLayout`: 저장소 값 크기·정렬, float·int32·half 성분 수, 성분마다 값 안 byte offset(UE `FNiagaraTypeLayoutInfo`). 데이터셋 열이 될 수 있는 타입은 Numeric·Enum·Struct뿐이다. Double·Object·DataPort는 저장소 전용이고 GraphOnly는 저장소에도 못 넣는다(`InvalidArgument`).
- 값 표현: float 4 byte, half 2 byte(binary16), int32·bool·enum 4 byte, double 8 byte. struct는 성분을 선언 순서로 자연 정렬해 놓고 크기를 4의 배수로 올린다. `position`은 저장소에서 float3이고 원래 double 값을 따로 가진다(5.8.2).
- 사용자 등록: `RegisterEnum(이름, {값 이름, 값, hidden})`(hidden은 UE `UMETA(Hidden)` — 값은 유효하고 저장소도 받지만 편집기 목록·`Select`·`StaticSwitch` 경우에서 빠진다. 같은 정의 판정에 들어간다. 엔진 enum `PlumeExecutionState`의 `Disabled`가 숨긴 값이다)·`RegisterStruct(이름, {성분 이름, 타입})`. 성분 타입은 Numeric·Enum·이미 등록한 Struct만 된다(아니면 `InvalidArgument`). struct 값 크기 상한은 65535 byte다(성분 offset이 uint16). 같은 이름을 같은 정의로 다시 등록하면 기존 id를 돌려주고, 다른 정의면 `AlreadyExists`다. 정의 비교의 값·성분 이름도 ASCII 대소문자를 무시한다.
- struct 안 `position` 성분은 시뮬레이션 공간 float3로 펼친다. 저장소의 double 원값·tile 재계산(5.8.2)은 최상위 `position` 매개변수에만 하고 struct 성분에는 하지 않는다. 데이터셋 position 속성과 같은 취급이고 tile을 옮길 때의 Rebase는 PU5가 5.5절대로 한다. 리플렉션 `ROCKS_ENUM`·`ROCKS_STRUCT`에서 읽어 등록하는 연결은 PU3(자산)에서 이 함수 위에 만든다.
- 등록표는 프로세스에 하나다(UE `FNiagaraTypeRegistry`). 등록은 mutex 안에서 하고, 등록된 항목은 주소가 바뀌지 않는 블록에 두어 조회(id → 항목)는 잠금 없이 한다. 사용자 타입 상한 4096개(넘으면 `CapacityExceeded`).

### 5.8.2 매개변수 저장소

`PlumeParameterStore`(UE `FNiagaraParameterStore`):
- 매개변수 = (이름, 타입). 이름 비교는 ASCII 대소문자 무시다(UE `FName`과 같다). 이름이 같고 타입이 다르면 다른 매개변수가 아니라 충돌이다(`AddParameter`가 `AlreadyExists`).
- 저장: 값 byte 배열(매개변수마다 타입 정렬에 맞춘 offset), 객체 slot 배열(`ObjectHandle`), 포트 slot 배열(`ObjectHandle` — 포트 객체 타입은 PU8에서 정한다), position 원값 배열(double 3). 저장소는 객체 수명을 늘리지 않는다(약한 handle). 객체를 살려 두는 것은 자산·컴포넌트의 참조다.
- 이름 접근: `Set*`/`Get*`(Float·Half·Int·Bool·Vec2·Vec3·Vec4·Color·Quat·Matrix·Position·Double·Object·Port, 그 밖 타입은 `SetValue(이름, 타입, byte)`)와 index 접근(`FindIndex` 뒤 `ValueBytes`). 이름이 없으면 `NotFound`와 경고 로그, 타입이 다르면 `TypeMismatch`와 경고 로그다. 값은 바꾸지 않는다.
- User redirection: 저장소를 `userRedirection`으로 만들면 이름이 없을 때 `User.` 접두를 붙여 한 번 더 찾는다(UE `FNiagaraUserRedirectionParameterStore`).
- 변경 표지: 값·객체·포트·position 넷. 값을 쓰면(같은 값이어도) 해당 표지가 선다. `AddParameter`·`RemoveParameter`는 layout 판(`LayoutVersion`)을 올리고 이 저장소가 낀 결합을 다시 만든다.
- layout이 바뀐 뒤 결합 재생성이 실패하면(메모리 부족) 결합마다 오류 로그를 남기고 나머지 결합도 끝까지 다시 만든 뒤 첫 오류를 돌려준다.
- 결합: `Bind(대상)`은 이름·타입이 같은 매개변수 쌍마다 복사 항목(원본 offset·대상 offset·크기, 객체·포트·position slot 쌍)을 만들고 곧바로 한 번 복사한다. `Tick()`은 표지가 하나라도 서 있으면 모든 대상에 복사하고 대상의 해당 표지를 세운 뒤 자기 표지를 지운다. 사슬(User → 시스템 → 이미터)은 원본부터 Tick해야 한 프레임 안에 끝까지 간다(호출자 순서 책임 — PU5 인스턴스가 지킨다). 저장소가 없어지면 원본·대상 양쪽 결합을 모두 푼다.
- position: `SetPosition(이름, Vec3d)`은 double 원값을 두고 float 값 = 원값 − LWC tile 원점으로 쓴다. `SetLwcTileOrigin(Vec3d)`은 모든 position의 float 값을 다시 계산한다(5.5절). 결합은 원값과 float 값을 함께 옮긴다.
- 스레드: 저장소 하나는 한 스레드에서 쓴다. 결합된 저장소들은 같은 스레드(게임 스레드 또는 그 인스턴스 묶음의 작업 스레드)에서 Tick한다.

### 5.8.3 데이터셋 layout·버퍼·셋

- `PlumeDataSetLayout`(UE `FNiagaraDataSetCompiledData`): 변수(이름·타입) 목록과 변수마다 float·int32·half 성분 시작, 성분 총수, `requiresPersistentIds`, `simTarget`(Cpu·Gpu). 변수 타입은 데이터셋 열 타입만이다. 성분 총수 상한은 종류마다 65535(UE uint16 시작 index와 같다).
- `ParticleBuffer`(UE `FNiagaraDataBuffer`): float·int32·half 블록(각 32 byte 정렬), stride, 인스턴스 수·할당 수, `idToIndex` 표, 열 포인터 표(UE `BuildRegisterTable`), 참조 수(원자). 크기 정책은 UE와 같다: 늘 때는 요청 크기로, 줄 때는 할당이 요청(최소 512 byte)의 3배를 넘을 때만 줄인다. `Allocate`는 내용을 보존하지 않는다(인스턴스 수 0, `idToIndex` 비움). 앞 행 보존은 셋이 현재 버퍼에서 복사한다.
- 버퍼 소유: 버퍼는 `ParticleBuffer::Create`로만 만들고 참조 수로 산다. 셋이 소유 참조 하나를 갖고 읽는 쪽(렌더러)이 `AddReadRef`·`ReleaseReadRef`로 더한다. 마지막 참조가 놓일 때 스스로 해제한다. 그래서 셋이 `Init`으로 다시 만들어지거나 없어져도 읽히는 버퍼는 읽는 쪽이 놓을 때까지 산다(UE의 지연 해제와 같은 결과). `IsBeingRead()`는 소유 참조 밖의 참조가 있는지다.
- `ParticleSet`(UE `FNiagaraDataSet`): 버퍼 목록(처음 2개), 현재 버퍼, 쓰기 버퍼, free ID 목록·생성 ID 목록·`maxUsedId`·`acquireTag`.
  - `Init(layout)`: 버퍼 둘과 빈 현재 버퍼를 만든다. 다시 부르면 지금 버퍼의 소유 참조를 놓고 새로 만든다(읽히는 버퍼 때문에 실패하지 않는다).
  - 한 프레임 순서: `BeginSimulate` → `Allocate` → `BeginIdUpdate`(영속 ID일 때) → `MakeVmBinding`·실행(update, 그다음 spawn) → `SetDestinationCount` → `EndIdUpdate` → `EndSimulate`.
  - `BeginSimulate(resetDestination)`: 현재가 아니고 읽기 참조가 없는 버퍼를 쓰기 버퍼로 잡는다. 없으면 새로 만든다(상한 8개 — 넘으면 `CapacityExceeded`. 렌더러가 버퍼를 놓지 않는 결함을 크게 드러낸다). `EndSimulate(setCurrent)`가 쓰기 버퍼를 현재로 바꾼다. Init 전이거나 쓰기 중 다시 `BeginSimulate`는 `WrongContext`다.
  - `Allocate(count, maintainExisting)`: 쓰기 버퍼 크기를 잡는다. `maintainExisting`이면 현재 버퍼 앞 행을 성분마다 복사한다. `count`가 `PlumeMaxCpuParticlesPerEmitter`를 넘으면 `CapacityExceeded`, 쓰는 중이 아니거나 ID 갱신이 열려 있으면 `WrongContext`. 영속 ID를 쓰면 UE와 같이 ID 표 크기 = max(count, maxUsedId + 1)로 키우고 새 ID를 큰 것부터 free 목록에 넣어(작은 ID부터 나가게) 쓰기 버퍼 `idToIndex`를 −1로 채우고 `maxUsedId`를 −1로 되돌린다.
  - `MakeVmBinding(outputOffset, readCurrent)`: 현재 버퍼를 입력(`readCurrent`일 때), 쓰기 버퍼 `outputOffset` 행부터를 출력으로 한 `PlumeVmDataSetBinding`을 만든다. 영속 ID면 바인딩의 ID 표가 셋 안 `PlumeVmIdTable`을 가리킨다.
  - `BeginIdUpdate(spawnRows)` → `Result<void>`: 셋 안 `PlumeVmIdTable`(free·생성 목록, 쓰기 버퍼 `idToIndex`)을 준비하고 생성 ID 목록 용량을 잡는다. 이미 열렸거나 쓰는 중이 아니거나 영속 ID를 안 쓰면 `WrongContext`. `EndIdUpdate()`(인자 없음)가 freeCount·spawnedCount·maxUsedId를 셋에 되돌린다. 열린 채 `EndSimulate`하면 오류 로그를 남기고 닫는다(호출자 결함을 크게 드러냄).
  - `ResetBuffers()`: ID 표를 비우고 빈 현재 버퍼를 만든다(읽히는 버퍼는 건드리지 않는다).
- 할당 추정 `ParticleAllocationEstimate`(이미터 자산 데이터에 하나): `Report(reporter, count)`는 reporter마다 최대치를 기록하고 10개를 넘으면 **가장 오래된 기록**을 지운다(UE는 무작위로 지운다 — 결정성을 위해 바꿈). `Estimate()`는 기록의 중앙값(내림차순 정렬 뒤 (n−1)/2번째, UE와 같다)이다. 여러 스레드에서 부른다(mutex).
- `ComputeParticleAllocation(mode, preAllocationCount, estimate, required)` → `{allocation, dropped, overLimit}`: Automatic은 max(estimate, required), Manual은 max(preAllocationCount, required), Fixed는 UE와 같이 늘 preAllocationCount를 잡고 required가 넘친 수를 `dropped`로 센다. 음수 입력은 0으로 본다. 모두 `PlumeMaxCpuParticlesPerEmitter`로 자르고, 자르기 전 값(UE `AllocationSize` = min(max(추정, required), MaxInstanceCount) — Automatic은 max(estimate, required), Manual은 max(preAllocationCount, required), Fixed는 preAllocationCount)이 그 상한을 넘으면 `overLimit`이다. 그래서 Fixed는 preAllocationCount가 상한을 넘을 때만 `overLimit`이고(넘친 생성은 남은 자리만큼 채움), 추정·preAllocationCount가 상한을 넘으면 required가 작아도 `overLimit`이다(추정은 이때 지워져 다음 프레임에 풀린다). `overLimit`일 때 UE처럼 그 프레임 생성을 모두 버리고 추정을 지우고 경고 로그를 남기는 것은 PU5 이미터 인스턴스가 한다(이 함수는 계산만).

### 5.8.4 PU2 시험

- 타입: 내장 타입 layout 표 전부, enum·struct 등록(중첩 struct 펼침·offset), 재등록 같은 정의·다른 정의, 금지 성분 타입.
- 저장소: 추가·제거·중복, 타입별 Set·Get 왕복, `NotFound`·`TypeMismatch`(값 불변), User redirection, 결합 사슬 셋(User → 시스템 → 이미터)이 Tick 한 번에 전파·표지 없으면 복사 안 함, layout 변경 뒤 재결합, 대상·원본 소멸 뒤 결합 정리, position tile 재계산.
- 데이터셋: layout 시작·총수, stride(0·1·7·8·9·1000행, half 포함), 성장·축소 정책, `maintainExisting` 보존, 버퍼 순환(읽기 참조 중인 버퍼 건너뜀·상한), 순서 위반(`Allocate`·`BeginIdUpdate` 중복 → `WrongContext`, 열린 채 `EndSimulate` 자동 닫힘), 셋이 다시 만들어지거나 없어져도 읽히는 버퍼가 살아 있음, 영속 ID 성장 순서, PlumeVm 프로그램을 `MakeVmBinding`으로 돌려 생성·죽음·ID 재사용이 맞는지(두 프레임 이상), 할당 모드 표(`overLimit` 포함).
