## 2. 어휘

지정자는 `ROCKS_PROPERTY(...)`·`ROCKS_CLASS(...)`·`ROCKS_STRUCT(...)`·`ROCKS_ENUM(...)`·`ROCKS_ENUMERATOR(...)`에 쓴다. 값 없는 지정자는 존재만 뜻하고 값을 받지 않는다(요약 넷째 항). 목록 값은 공백 없이 `,`로 잇는다(기존 `AssetBundles`와 같다). 범주 목록만 `;`로 잇는다(`|`는 경로 안 구분자 — 7.3 (e)).

UE 근거의 약칭: PE = `Editor/PropertyEditor/Private`, PHI = `PE/PropertyHandleImpl.cpp`, PN = `PE/PropertyNode.cpp`, PEH = `PE/PropertyEditorHelpers.cpp`, NPP = `Editor/PropertyEditor/Public/NumericPropertyParams.h`, Spin = `Runtime/Slate/Private/Widgets/Input/SSpinBox.cpp`, OM = `Runtime/CoreUObject/Public/UObject/ObjectMacros.h`. 빈도는 `Runtime` 헤더의 대략 사용 수다(조사 기록).

### 2.1 노출과 편집 위치

UiToolkit 7.3 (a) 표 그대로다: `Edit`(UE `EditAnywhere`, 11554회), `DisplayOnly`(UE `VisibleAnywhere`, 817회), `EditScope = "Archetype" | "Instance"`(UE `*DefaultsOnly`·`*InstanceOnly`). `Edit`과 `DisplayOnly`를 함께 쓰거나 둘 다 없이 `EditScope`를 쓰면 오류다. `ReadOnly`(경로 쓰기 거부)와 `DisplayOnly`(Inspector 표시 전용)는 다르다(7.3 (a) 셋째 항).

**노출이 필요한 지정자.** 2.3–2.8절 지정자(범위·단위·편집 조건·문자열·객체 필터·컨테이너·표시 플래그)와 `Category`는 `Edit`·`DisplayOnly` 필드에만 쓴다(아니면 오류). UE UHT는 편집 노출 없는 필드의 Category를 경고만 한다(`Programs/Shared/EpicGames.UHT/Types/UhtProperty.cs:2563-2568`). `DisplayName`·`Help`는 실행 중 소비처(콘솔 설정·명령줄)가 있으므로 노출 없이도 받는다. 이벤트 필드의 `Category`도 노출 없이 받는다([이벤트 리플렉션](../EventReflection.ko.md) ED14 — 이벤트는 Inspector 행이 아니라 이벤트 바인딩 UI가 범주로 묶는다).

**숨김.** 노출이 없는 것이 숨김이다. UE `HideInDetailPanel`(`ObjectMacros.h:1457-1458`, 12회)은 Actor 상세 Events 범주에서 Blueprint 이벤트 델리게이트를 숨기는 데만 쓴다(`Editor/DetailCustomizations/Private/ActorDetails.cpp:506-513`). Rocks 이벤트 필드는 Inspector 행이 아니므로 대응 지정자가 필요 없다. 이벤트 바인딩 UI가 생길 때 숨김이 필요하면 그때 더한다.

**엔진 모듈의 범주 필수.** 엔진 저장소의 `Edit`·`DisplayOnly` 필드는 `Category`가 있어야 한다(오류). UE와 같다(`UhtProperty.cs:2552-2560`). 게임 프로젝트는 없으면 클래스 표시 이름을 범주로 쓴다(UE는 클래스 이름 `Outer.EngineName`을 넣는다 — `UhtPropertyParser.cs:944`. Rocks는 표시 이름이라 다르다).

### 2.2 표시

| Rocks | UE 5.8 | 값 | 의미 |
|---|---|---|---|
| `DisplayName = "…"` | `DisplayName`(3319회) | 문자열(1.2절) | 표시 이름. 없으면 1.4절 |
| `Help = "…"` | `ToolTip`(명시 239회 — 대부분 UHT가 주석에서 생성, `UhtParsingScope.cs:176-213`) | 문자열 | tooltip. 첫 줄이 짧은 설명(UE `ShortToolTip`을 두지 않는다 — 7.3 (b)). C++ 주석은 가져가지 않는다(7.3 (b) 넷째 항) |
| `Category = "A\|B"` | `Category`(16596회) | 범주 경로 | 7.3 (d) |
| `Advanced` | `AdvancedDisplay`(1364회) | — | 범주 안 고급 묶음 |
| `DisplayAfter = "field"` | `DisplayAfter`(146회) | 같은 타입(기반 포함) 필드의 도구 이름 | 그 필드 바로 뒤에 보인다. 대상 없음·자기 자신·순환·다른 범주는 오류(UE는 경고 없이 끝에 둔다 — PEH:1340-1433) |
| `FlattenStruct` | `ShowOnlyInnerProperties`(80회) | — | struct 필드의 머리 행 없이 멤버를 한 단계 위로 올린다(중첩 struct에 재귀 — `PE/DetailLayoutHelpers.cpp:69, 91-92`). 올린 멤버는 자기 `Category`에 보이고, 멤버 `Category`가 struct 타입의 표시 이름(7.3 (c))과 같으면 바깥 필드의 범주에 보인다(UE는 struct 이름과 같으면 부모 범주 — `PE/DetailLayoutHelpers.cpp:147-153`). struct 필드와 InstancedStruct 필드에만(InstancedStruct는 모든 대상이 같은 형으로 차 있을 때 담긴 struct 멤버를 올린다 — 설정 화면 대리 객체, RocksStrata 31장 STD129) |
| `NoAlpha` | `HideAlphaChannel`(59회) | — | 색 필드의 alpha 편집 없음. `LinearColor`·`Color` 필드에만 |
| `NoReset` | `NoResetToDefault`(24회) | — | 되돌리기 열 단추 없음 |
| `RebuildOnChange` | `ForceRebuildProperty`(6회 — `ObjectMacros.h:1445-1446`) | — | 이 필드 값이 바뀌면 Inspector가 행 구조를 다시 짓는다(UiToolkit 35장 `Refresh`). UE는 다시 지을 필드 이름을 값으로 받지만 Rocks는 격자 전체를 다시 짓는다(행 구조가 값에 따라 바뀌는 필드 — 예: 모드 enum에 따라 다른 struct가 보이는 경우) |

표시 순서는 기반 클래스부터 선언 순서다(7.3 (d) 마지막 항). `DisplayAfter`만 그 순서를 바꾼다. UE `DisplayPriority`(23회)는 미룬다(2.10절).

### 2.3 숫자 범위

정수·실수 스칼라 필드와 그 배열·StaticArray·Optional(원소에 적용 — UE도 컨테이너 원소는 컨테이너 필드 메타를 쓴다, PN:3814-3828), 그리고 숫자 struct(2.4절 단위와 같은 판정) 필드에 쓴다. struct 필드의 범위는 그 안의 모든 숫자에 적용된다(벡터 성분, `PerPlatform*`의 기본값과 플랫폼별 값).

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `Min = n`, `Max = n` | `ClampMin`·`ClampMax`(1045·452회) | 강제 범위(양 끝 포함). 편집기 쓰기 경로가 지킨다(EM-D4) |
| `ExclusiveMin`, `ExclusiveMax` | (없음 — Rocks 추가) | `Min`·`Max` 끝을 뺀다(예: `Min = 0, ExclusiveMin` = 0보다 크다). 명령줄 `--fps`처럼 0을 받을 수 없는 값에 쓴다([AppInfo](../AppInfoCommandLine/14-ParserBehavior.ko.md) 103행). Inspector는 끝 바로 안의 값으로 자른다(정수 ±1, 실수는 가장 가까운 표현 가능 값). 짝 `Min`·`Max`가 없으면 오류 |
| `SliderMin = n`, `SliderMax = n` | `UIMin`·`UIMax`(850·667회) | 끌기 범위 |
| `Step = n` | `Delta`(43회) | 끌기·화살표 키 커밋 값을 이 배수로 맞춘다. 직접 입력은 맞추지 않는다(Spin:1033-1041). 0보다 커야 한다 |
| `SliderExponent = x` | `SliderExponent`(47회) | 끌기 비선형 지수(> 0). 범위 있으면 채움 비율 `1-(1-t)^x`, 없으면 증분 `|v|^x·dx/폭`(Spin:270-282, 565-568) |

**값 형식.** 따옴표 없는 숫자 토큰 `-?(0|[1-9][0-9]*)(\.[0-9]+)?([eE][+-]?[0-9]+)?`이다. 지금 지정자 문법(`Specifiers.Parse`)은 따옴표 문자열과 1–2^31−1 정수만 받으므로(`Specifiers.cs:806-815, 893-907` — 0·음수·소수는 RMC2000) CU1b가 이 토큰을 더한다(헤더 파서·Clang 두 앞단이 같은 함수를 쓴다). 정수 필드는 소수·지수 없는 정수이고 그 필드 형식 범위 안이어야 한다. 실수 필드는 소수·지수를 받고 접미(`f`)는 없다. UE UHT는 부호·숫자·점만 받고(`Utils/UhtFCString.cs:207-234`) 필드 형식은 보지 않는다 — Rocks는 형식 범위까지 본다.

**Float32 반올림.** `Float32` 필드의 한정자 값은 생성 때 float로 반올림해 저장한다(`Max = 0.1`이면 저장 값은 `0.1f`). 그래야 값 `0.1f`가 `Max`를 넘었다고 판정되지 않는다. 범위 순서 검사(규칙 2)도 반올림한 값으로 한다.

**결합 규칙**(UE 구현 그대로 — NPP:48-81, Spin:996-1009, 1143-1146 — 단 EM-D5):
1. `SliderMin`이 없으면 `Min`을, `SliderMax`가 없으면 `Max`를 끌기 범위로 쓴다.
2. `Min > Max`, `SliderMin > SliderMax`, `SliderMin < Min`, `SliderMax > Max`, 그리고 규칙 1로 채운 실효 끌기 범위의 양 끝이 같음은 빌드 오류다(UE는 `>=`를 경고하고 교집합으로 줄인다 — NPP:70, 83).
3. 끌기는 양 끝이 다 정해졌을 때만 범위 슬라이더다. 한쪽만 있으면 범위 없는 끌기이고 강제 범위는 그대로 지킨다.
4. 끌기·화살표 커밋은 `Step` 맞춤 → 끌기 범위 → 강제 범위 순이다. 강제 범위가 마지막이라 `Min = 0.3, Step = 1`이어도 결과가 강제 범위 안이다(UE는 자른 뒤 맞춰 범위를 벗어날 수 있다 — Spin:998-1009 뒤 1033-1041). 직접 입력은 강제 범위만 자른다(끌기 범위 밖이어도 받는다).
5. 편집 명령은 쓰는 값의 경로에 있는 모든 필드의 강제 범위로 바깥부터 차례로 자른다. 잎 필드만 보면 struct 필드에 붙은 범위(`boxExtent.x` 쓰기의 `boxExtent`)를 놓친다. Inspector의 숫자 칸도 같은 필드들의 범위를 겹쳐 쓴다(칸의 수와 저장 값이 어긋나지 않게). 바깥 범위와 안 멤버의 범위가 겹치지 않으면 빌드 오류다(RMC3407 — 둘을 함께 지킬 값이 없다). 기본값 검사(`EditDefaults`)도 경로의 모든 범위를 보지만 struct 안 컨테이너의 값은 보지 않는다. 강제 범위는 정수·실수 모두 같은 함수 `ClampToEditRange(const FieldEditorMeta&, FieldValue&)`로 자른다(UE float 경로의 `%f` 문자열 왕복 정밀도 손실 — PHI:4231-4238 — 은 따라 하지 않는다). 붙여넣기·여러 대상 커밋·텍스트 가져오기도 같은 함수를 지난다(EM-D4).
6. 실행 중 쓰기·저장 로드·스크립트 쓰기는 자르지 않는다(UE도 직렬화 경로에 소비처가 없다).

### 2.4 단위

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `Units = "Centimeters"` | `Units`(48회) | 저장 값의 단위. 표시는 편집기 설정이 켜져 있으면 크기에 맞춰 고른 단위다(UE `CalculateDisplayUnit` — `NumericUnitTypeInterface.inl:106-113`) |
| `Units = "…", FixedUnits` | `ForceUnits`(63회) | 저장·표시 모두 이 단위로 고정(설정과 무관 — `SPropertyEditorNumeric.h:283-290`) |

- 이름은 `DisplayUnit` 열거자 이름이고 대소문자를 구분한다(정규형). UE 엔진 소스는 주로 약어를 대소문자 무시로 쓴다(`Units=cm`·`s`·`deg`·`Hz` — `Runtime/Core/Private/Math/UnitConversion.cpp:690-706`). Rocks는 약어를 받지 않고, 이관 기록(4.5절 `05-Migration/README.ko.md`)에 약어 → `DisplayUnit` 대응을 둔다. 목록은 UE `EUnit`(`UnitConversion.h:19-97`)과 같되 철자 `Farenheit` → `Fahrenheit`로 바로잡고 `Unspecified`는 두지 않는다(값 없음 = 단위 없음). 대응표는 `DisplayUnit` 선언 주석에 둔다.
- 저장 값은 늘 `Units` 기준이고, 입력 `"0.5km"`은 저장 단위로 바꿔 쓴다(UE `NumericUnitTypeInterface.inl:58-97`). 강제·끌기 범위 값도 저장 단위다.
- 붙일 수 있는 필드: 숫자 스칼라와 그 컨테이너, 숫자 struct(모든 리플렉션 멤버가 재귀로 정수·실수인 struct — `Vec3d`·`Rotator` 등). 컨테이너 멤버는 원소로 판정하고, Map 멤버는 값으로 판정한다(키는 보지 않는다). 그래서 `PerPlatformFloat`·`PerPlatformInt32`도 숫자 struct이고 `PerPlatformBool`은 아니다. UE UHT도 숫자·struct 필드만 받는다(`Specifiers/UhtDefaultSpecifiers.cs:229-245`). UE는 `ForceUnits`를 검사하지 않는다 — Rocks는 같은 규칙으로 본다.
- 공간 단위는 UE와 같은 cm·kg·초다(`Core/Math/UnitConversion.h` 머리 주석). 위치·거리 필드는 `Units = "Centimeters"`가 기본 표기다.
- 단위 환산표·표시 단위 선택·입력 파싱은 Core `Math/DisplayUnitConversion.h`(`DisplayUnit.h`는 리플렉션 스키마가 include하므로 enum만)에 두고 숫자 입력 부품(UiToolkit 24장)이 쓴다(4.3절 CU1e2). 길이 차원 계수는 기존 `Core/Math/UnitConversion.h` 상수를 쓴다(공용 유틸을 둘로 두지 않는다).

CU1e2 구현 결정(UE `Core/Private/Math/UnitConversion.cpp`·`Public/Math/UnitConversion.inl`·`Slate/Public/Widgets/Input/NumericUnitTypeInterface.inl` 그대로, 다음만 다르다):

- **종류·계수:** UE `EUnitType` 24종과 종류별 통일 계수(길이는 m, 각도는 도, 속도는 km/h …)를 쓴다. 온도는 켈빈을 거치는 아핀 변환이다. 계수 없는 종류(밝기·dB·EV·임펄스 N·s·픽셀 밀도)는 같은 단위끼리만 의미가 있다. UE `cm/s² → m/s²` 계수는 float 리터럴 `0.01f`라 오차가 있지만 Rocks는 정확한 0.01이다(`UnitConversion.h` 정확도 정책).
- **호환 안 되는 환산은 오류다.** UE `Convert`는 종류가 다르면 값을 그대로 돌려준다(조용한 대체) — Rocks `ConvertDisplayUnit`은 TypeMismatch다. `None`(UE `Unspecified`)은 어느 단위와도 호환이고 값을 그대로 둔다.
- **표시 단위:** `FixedUnits`면 저장 단위, 아니면 설정(`DisplayUnitSettings` — UE `FUnitSettings` 기본 표시 단위표)의 종류별 표시 단위 목록으로 고른다(UE `CalculateDisplayUnit` — 목록이 비면 `QuantizeUnitsToBestFit` 최적 단위). 설정은 전역 상태가 아니라 인자다(편집기 설정이 가진다).
- **입력 식:** UE `FUnitExpressionParser`와 같은 문법이다 — 숫자(소수점 `.`, 지수 없음 — `1EV`·`1e`가 단위와 겹치지 않게), 숫자 뒤 공백 허용 단위 약어(가장 긴 대소문자 무시 일치, UE 후보표 + `Fahrenheit` 철자), `+ - * /`, 괄호, 단항 `+ -`, 맨 앞 `+= -= *= /=`(지금 값과 연산). 단위 없는 항은 입력 단위로 보고, 호환 안 되는 단위 더하기·빼기, 단위끼리 곱하기, 단위로 나누기, 0으로 나누기는 오류다. UE는 `+=`의 지금 값을 단위 없는 값(= 입력 단위)으로 다뤄 저장 단위와 입력 단위가 다르면 틀린 값이 된다 — Rocks는 지금 값을 저장 단위 값으로 넘긴다. 맨 앞 연산은 나머지 식 전체에 건다(`*= 1 + 2`는 지금 값 × 3 — UE는 토큰을 끼워 지금 값 × 1 + 2가 된다).
- **UE와 다른 그 밖의 것(CU1e2 리뷰):** 숫자는 공용 `TryParseDouble`로 읽는다(가장 가까운 값). 단위 후보는 길이가 같으면 대소문자까지 맞는 것(`1ns`는 나노초 — UE는 표 순서라 뉴턴초), 표시 약어 `hr`도 받는다(UE 후보는 `hrs`뿐). 중첩은 64단계까지(UE는 재귀하지 않는다). 밀도 크기 맞춤은 크기 순 사슬이다(UE 표는 값이 틀린 단위로 간다). rpm은 주파수 크기 맞춤 계열에서 뺀다(UE는 0 Hz가 된다). 라디안 계수는 정확한 double π다(UE `UE_PI`는 float). 결과가 유한하지 않으면 Overflow(UE는 Clamp한다). 설정의 다른 종류 표시 단위는 `ValidateDisplayUnitSettings`가 거르고 선택은 건너뛴다.

### 2.5 문자열·후보

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `MultiLine` | `MultiLine`(20회) | 여러 줄 입력(Shift+Enter 줄바꿈 — `SPropertyEditorText.cpp:94-118`). 문자열(`Utf8String`) 필드와 표시 문구 `Text` 필드([현지화](../Localization/README.ko.md) 6.4절), 그 배열에만 |
| `Options = "Function"` 또는 `"Type::Function"` | `GetOptions`(21회) | 값 후보 목록 콤보. 앞 형식은 같은 클래스(기반 포함)의 `ROCKS_FUNCTION(Pure)` 인자 없는 멤버 함수, 뒤 형식은 그 타입의 static `ROCKS_FUNCTION(Pure)`이다(UE도 `"Class.Function"` static을 받는다 — `PE/PropertyEditorUtils.cpp:49-58`). 반환은 `Array<String>` 또는 `Array<Name>`(UE `TArray<FString>`·`TArray<FName>` — 같은 파일 45-140행). EditorOnly 함수는 안 된다(EM-D12). String·Name 필드와 그 배열에만. struct 멤버는 static 형식만 쓴다(주인 객체가 없다). 여러 대상이면 후보의 교집합(UE와 같다) |

UE `MaxLength`·`PasswordField`·`AllowedCharacters`·`PropertyValidator`·`GetKeyOptions`·`GetValueOptions`는 미룬다(2.10절).

### 2.6 객체·클래스 필터

`ObjectRef`·`WeakObjectRef`·`SoftObjectRef`·`ClassRef` 필드(ValueKind `ObjectReference`·`WeakObjectReference`·`SoftObjectReference`·`ClassReference`), `AssetId` 필드(자산 선택 목록의 자산 타입 필터), `SoftEntityId` 필드(레벨의 객체를 고르는 목록 — 개정 27, RocksStrata 29장 ST6d16), `InstancedStruct` 필드(struct 선택 목록 — 이름은 struct 타입, UE `BaseStruct`·`ExcludeBaseStruct`)와 그 컨테이너에 쓴다. Map은 값에만 쓰고 키 필터는 미룬다(2.10절). 소프트 클래스 참조 형식은 아직 없다.

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `AllowedTypes = "A,B"` | `AllowedClasses`(65회) | 선택 목록을 이 타입과 파생으로 좁힌다. interface면 구현 클래스 전체(UE와 같다 — `PropertyCustomizationHelpers.cpp:1244-1290`) |
| `ExcludedTypes = "A,B"` | `DisallowedClasses`(14회) | 이 타입과 파생을 뺀다 |
| `MustImplement = "IFoo"` | `MustImplement`(10회) | `ROCKS_INTERFACE`를 구현한 클래스만 |
| `AllowAbstract` | `AllowAbstract`(15회) | 클래스 선택에 Abstract 클래스도 보인다. ClassRef 계열에만 |
| `NoClear` | `NoClear` 지정자(31회) | None으로 비울 수 없다 |

- 이름은 리플렉션 타입의 C++ 정규 이름(`rocks::StaticMesh` — `Within` 지정자와 같은 철자)이고 MetaCompiler가 TypeId로 푼다. 도구 이름은 받지 않는다(모듈 사이에서 모호하지 않게). 못 풀면 오류(UE는 조용히 건너뛴다). 다른 모듈 타입은 그 모듈이 의존 목록에 있어야 한다.
- 필드의 기대 타입과 관계가 없는 타입(기대 타입의 파생도 조상도 아닌 클래스)은 오류다.
- `MetaClass`(38회)는 Rocks `ClassRef<Base>`의 기대 타입이 이미 맡는다(별도 지정자 없음).

**`Instanced`**(UE `Instanced`·`EditInline`)는 고른 클래스의 객체를 그 필드를 가진 객체 안에 만들어 담는다. Inspector가 클래스 콤보와 그 객체의 속성 행을 보인다([RocksStrata 64장](../RocksStrata/64-InlineObjects.ko.md)). 강한 객체 참조(`ObjectRef`, `ObjectRefArray`, Map 값, struct 멤버)에만 쓴다. 에셋 타입과 선언 subobject(`Subobject`)에는 쓸 수 없다(RMC3408).

### 2.7 컨테이너

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `FixedSize` | `EditFixedSize` 지정자(40회) | 원소 더하기·지우기·복제 없음. Array·Map·Set에만(StaticArray는 이미 고정) |
| `FixedOrder` | `EditFixedOrder`(16회) | 끌어 옮기기 없음. Array에만 |
| `NoDuplicate` | `NoElementDuplicate`(4회) | 원소 복제 메뉴 없음 |
| `ElementTitle = "{name} ({count})"` | `TitleProperty`(25회) | struct 원소(또는 Map struct 값)의 접힌 행 제목. `{멤버 도구 이름}` 자리표시자, 멤버 하나면 `"name"`만 써도 `"{name}"`과 같다(UE도 두 형식 — `UserInterface/PropertyEditor/SPropertyEditorArrayItem.cpp:18-60`). 멤버는 MetaCompiler가 확인한다(UE는 실행 중 "Invalid Title Property!") |

### 2.8 enum

| Rocks | UE 5.8 | 위치 | 의미 |
|---|---|---|---|
| `DisplayName`·`Hidden`(있음) | `UMETA(DisplayName)`·`UMETA(Hidden)` | ROCKS_ENUMERATOR | 기존 그대로(`TypeSchema.h:969-979`) |
| `Help = "…"` | `UMETA(ToolTip)` | ROCKS_ENUMERATOR | 열거자 tooltip(블록 `enumeratorHelp`) |
| `DisplayName`·`Category`·`Help` | `UENUM(meta=(DisplayName…))` | ROCKS_ENUM | 타입 표시(7.3 (c)) |

`Flags` enum(`EnumFlags::Flags`) 필드는 Inspector가 체크 목록으로 보인다(UE `Bitmask`+`BitmaskEnum` — `SPropertyEditorNumeric.h:61-140`). Rocks는 enum 형식이 이미 플래그임을 알므로 필드 지정자가 필요 없다. 정수 필드에 enum 마스크를 씌우는 UE 방식(`Bitmask` 12회)은 두지 않는다 — Flags enum 필드를 쓴다.

### 2.9 타입 단위

UiToolkit 7.3 (c)·(e) 그대로다: CLASS·STRUCT·ENUM의 `DisplayName`·`Category`·`Help`, CLASS의 `HideCategories`·`ShowCategories`·`AutoExpandCategories`·`AutoCollapseCategories`·`PrioritizeCategories`(UE 병합 규칙 `Types/UhtClass.cs:919-941, 1349-1380`), `HiddenInPicker`(UE `HideDropdown`), `CollapseCategories`(UE와 같다 — 안쪽 객체의 속성을 범주로 묶지 않음), `NotPlaceable`(WorldOnly 클래스, 상속). 상속하지 않는 것: `DisplayName`·`Category`·`Help`.

CU1d 구현 결정:

- **값 형식:** 범주 목록은 `;`로 이은 범주 경로(1.2절 범주 문법 — 빈 항목·중복 항목 오류), 전체 `MaxCategoryListBytes`(1024) 이하다. 위반은 RMC3418이다. `DisplayName`·`Help`는 1.2절 표시 문자열(RMC3404), `Category`는 범주 경로(RMC3405)다.
- **위치:** 범주 목록 다섯과 `HiddenInPicker`·`CollapseCategories`·`NotPlaceable`은 CLASS만 받는다(STRUCT·ENUM에 쓰면 모르는 지정자 오류 RMC2000 — 지정자 표에 없다). `NotPlaceable`은 실효 WorldOnly(상속 포함) 클래스만이다(RMC3418).
- **병합은 MetaCompiler가 한다.** UHT처럼 생성 시점에 부모의 병합된 목록과 합친 결과를 `TypeEditorMeta`에 싣는다(UE도 병합한 목록을 메타데이터에 넣는다 — `UhtClass.cs:935-941`). 규칙(UE 그대로):
  - `HideCategories` = 자기 목록 뒤에 부모 목록. 자기 `ShowCategories` 항목이 그 안에 있으면 지운다.
  - `ShowCategories` = 부모 목록에서 시작해, 자기 `ShowCategories` 항목 중 숨김 목록에 없고 상위 경로(`A|B|C`의 `A`, `A|B`)가 숨김 목록에 있는 것만 더한다(중복 없이).
  - `AutoExpandCategories`·`AutoCollapseCategories` = 자기 목록에서 반대 목록 항목을 빼고, 부모 반대 목록에서도 자기 목록 항목을 뺀 뒤 부모 목록을 뒤에 붙인다.
  - `PrioritizeCategories` = 자기 목록이 비었을 때만 부모 목록.
  - `NotPlaceable`은 상속한다(UE `CLASS_Inherit`). `HiddenInPicker`는 상속하지 않는다(UE `CLASS_HideDropDown`은 상속 플래그가 아니다 — `CoreUObject/Public/UObject/ObjectMacros.h:292`). `CollapseCategories`도 C++ 클래스는 상속하지 않고 Sparks 클래스는 상속한다(UE `CLASS_ScriptInherit` — 302행).
  - 지울 때 남은 항목 순서는 유지한다(UE `RemoveSwap`은 순서를 바꾸지만 숨김·펼침 목록은 집합이라 뜻이 같고, 결정적 출력을 위해 순서를 지킨다).
  - 중복은 하나로 합친다. UE는 이전 UHT 호환으로 부모 목록의 중복을 남겨(`UhtClass.cs:1539`) 보임 하나가 사본 하나만 지우므로, 조부모·부모가 모두 숨긴 범주는 자식 보임으로 풀리지 않는다. Rocks는 보임 하나로 푼다.
  - 뿌리 클래스(기반이 `rocks::Object`)도 빈 부모와 병합한다(UHT도 SuperClass 없이 병합을 돈다). 숨김에 없고 상위 경로도 숨겨지지 않아 아무것도 다시 보이지 않는 `ShowCategories` 항목은 오류다(RMC3418 — UE는 조용히 버린다).
- **철자:** 범주 경로에는 `;`를 쓸 수 없다(목록 구분자 — 필드·타입 `Category`도, RMC3405). 범주 목록 대조는 대소문자를 구분하므로(UE는 FName이라 무시한다), 한 클래스의 필드 범주와 병합한 범주 목록의 경로(상위 마디 포함)가 대소문자만 다르면 오류다(RMC3405 — 숨김이 조용히 듣지 않는 것을 막는다). 한 모듈 안 타입 `Category`도 같다.
- **모듈 사이:** descriptor 19가 클래스의 타입 편집 블록(병합된 목록·플래그와 표시 문자열)을 싣고, 파생 모듈이 부모 목록으로 쓴다.
- **실행 병합 함수:** Sparks 클래스(1.7절)가 같은 규칙으로 병합하도록 ObjectRuntime `Object/EditorCategories.h`에 `MergeTypeCategories`(부모 블록 + 자기 목록 → 병합 목록, 고정 크기 출력)와 범주 목록 순회를 둔다. MetaCompiler 병합과 같은 사례 표로 시험한다.

### 2.10 미룸

| UE 5.8 키(빈도) | 판단 |
|---|---|
| `DisplayPriority`(23) | `DisplayAfter`와 기반 우선 선언 순서로 충분하다. 소비처 요구 때 |
| `LinearDeltaSensitivity`(5)·`Multiple`(4)·`ArrayClamp`(1)·`NoSpinbox`(8)·`WheelStep`·`MaxFractionalDigits`(0) | 숫자 입력 부품 요구 때 |
| `MaxLength`·`PasswordField`·`AllowedCharacters`·`PropertyValidator`·`HintText` | 사용 0–소수. 문자열 검증은 리플렉션 `Validate` hook이 맡는다 |
| `GetKeyOptions`·`GetValueOptions`·`ReadOnlyKeys`·`ForceInlineRow`, Map 키의 범위·단위·타입 필터 | Map 편집 소비처 때(2.3·2.6절 지정자는 Map 값에만 적용된다) |
| `ExactClass`(2)·`ShowTreeView`·`BlueprintBaseOnly`·`OnlyPlaceable`·`DisplayThumbnail`(8)·`ThumbnailSize`·`GetAssetFilter`·`GetClassFilter` | 선택 목록 부품 때 |
| `GetRestrictedEnumValues`·`EnumValueDisplayNameOverrides` | 함수·표시 이름 재정의 요구 때. `ValidEnumValues`·`InvalidEnumValues`는 2.11절(CU1g) |
| (UE 없음) 하위 클래스별 메타 재정의 | 숨김과 `MultiLine`은 2.12절(CU1g). 다른 지정자의 재정의는 요구 때 |
| (UE는 `TSoftObjectPtr<UCommonInputActionDomain>` 에셋 참조라 에셋 선택 목록이 뜬다) Guid로 가리키는 정의의 선택 목록 | 요구 발생(개정 20): UiScreens Screen `actionDomain`(입력 동작 영역 Guid — 5.37절). 지금은 Guid를 그대로 고친다. 영역이 에셋이 되든 `Options`가 Guid를 받든 입력 동작 정의 쪽 설계 때 정한다 |
| `ShowInnerProperties` | 다른 객체의 속성을 펼쳐만 보이는 것이다. 소비처 요구 때. 안쪽 객체의 편집은 `Instanced`다(2.6절) |
| 경로 struct 메타(`ContentDir`·`RelativePath`·`FilePathFilter`·`LongPackageName`) | 경로 선택 struct를 설계할 때 |
| `ConsoleVariable` | CVar와 설정 struct 동기화는 CVar 설계 몫 |
| `DeprecatedProperty`·`DeprecationMessage` | Rocks 필드 폐기는 안정 ID `ids retire`로 한다 |
| `ConfigRestartRequired` | Rocks `RestartRequired` 지정자가 이미 있다(`Specifiers.cs:365`) |
| `ExposeOnSpawn`·`Interp` | spawn 인자·애니메이션 트랙 설계 몫 |

### 2.11 필드별 enum 거름(CU1g)

요구: UiWidget ListView `scrollbarVisibility`는 Auto·Always만, UiScreens HardwareVisibility `hiddenMode`는 Collapsed·Hidden만 받는다(5.36·5.37절). 지금은 Help로 알리고 setter가 거부한다.

| Rocks | UE 5.8 | 의미 |
|---|---|---|
| `AllowedValues = "A,B"` | `ValidEnumValues`(2) | 콤보가 이 열거자만 보인다 |
| `ExcludedValues = "A,B"` | `InvalidEnumValues` | 콤보에서 이 열거자를 뺀다 |

UE 근거: `Editor/PropertyEditor/Private/PropertyEditorHelpers.cpp` 1191행(`GetValidEnumsFromPropertyOverride`)·1213행(`GetInvalidEnumsFromPropertyOverride`). UE는 이름을 실행 중에 풀고 못 푼 이름은 조용히 빠진다. 둘을 함께 쓴 경우 UE 안에서도 동작이 엇갈린다. 콤보(`SPropertyEditorCombo.cpp` 283–290)와 Set 원소 추가(`PropertyHandleImpl.cpp` 6270–6280)는 Invalid 판정이 Valid 판정을 덮어 Valid가 사실상 무시되고, `PropertyHandleImpl.cpp` 3438–3448은 `else if`라 Valid가 이긴다.

규칙:
1. 대상은 대상 종류(필드 `TargetKind`)가 Flags 아닌 enum인 필드다. Array·StaticArray·Set 원소, Optional 값, Map 값을 포함하고 Map 키는 미룬다(2.6절과 같다). Flags enum은 체크 목록이라 오류다.
2. 값은 열거자 도구 이름(`ToolPrefix` 없이)을 쉼표로 잇는다. 3장 편집 조건의 `Enum::열거자`와 같은 철자다(UE의 짧은 이름도 이것에 해당한다). 빈 항목·중복·모르는 이름은 오류다. UE와 달리 빌드 때 푼다.
3. `Hidden` 열거자를 쓰면 오류다(이미 보이지 않는다).
4. 한 필드에 둘 중 하나만 쓴다. 둘을 함께 쓰면 오류다(UE는 함께 쓸 때 경로마다 다르게 동작하고, Allowed에서 Excluded를 빼는 것은 Allowed를 짧게 쓰는 것과 같다). 실효 후보는 `AllowedValues`면 그 목록, `ExcludedValues`면 숨기지 않은 열거자에서 그 목록을 뺀 것이다. 실효 후보가 비면 오류다.
5. 필드 기본값은 MetaCompiler가 모른다(4.4절). 지금 값이 후보 밖이면 Inspector는 그 값을 그대로 보이되 콤보 목록에는 넣지 않는다(UE 콤보와 같다).
6. 편집기 쓰기 경로(붙여넣기·여러 대상 커밋·텍스트 가져오기)는 후보 밖 값을 거부한다(EM-D4와 같은 태도 — UE는 붙여넣기가 거름을 건너뛴다). 실행 중 쓰기는 보지 않는다(setter의 몫).
7. 목록 하나의 상한은 `MaxEditEnumFilters`(64 — 2.6절 `MaxEditTypeFilters`와 같은 꼴)다.
8. 진단은 RMC3419다.

저장·전달:
- `FieldEditorMeta::allowedValues`·`excludedValues`(`Span<const int64>` — 열거자 값, 지정자에 쓴 순서). enum 별칭은 금지라(`TypeSchema.h` 1012행) 값이 열거자 하나를 가리킨다.
- 파생 모듈은 상속 필드의 편집 블록을 descriptor 값으로 다시 내고(`CppEmitter.cs` 2095–2125행), 등록이 상속 필드 블록을 깊게 대조한다(`SameFieldEditorMeta`). 그래서 descriptor 20의 필드 편집 키에 `allowedValues`·`excludedValues`(열거자 도구 이름 목록 — import enum의 열거자 항목으로 다시 푼다)를 더한다.
- 등록(MetaSchema `TypeRegistry`)은 블록의 Validate·Copy·Same 세 곳에 두 span을 넣는다. 의미 검사(1.5절 — Sparks·수동 발급자가 있다): 대상 종류가 Flags 아닌 enum(Map 키 아님), 값마다 그 enum의 숨기지 않은 열거자, 중복 없음, 두 목록 중 하나만, 실효 후보가 비지 않음, 상한 이하. 어기면 InvalidArgument다.
- 소비 함수 `IsEnumValueOffered(const FieldEditorMeta*, const EnumSchema&, int64)`(MetaSchema — 블록이 null이면 거름 없음)가 규칙 3·4를 한 곳에서 판정한다. Inspector 콤보는 Hidden 열거자를 거르는 같은 자리(`ValueEditorSupport.cpp` 190행)에서 부른다.

### 2.12 하위 클래스 필드 숨김·여러 줄(CU1g)

요구: UiWidget `EditableTextWidget`(상자 없음 — final 아닌 구체 클래스)의 `errorText`는 상자 있는 하위(`EditableTextBoxWidget`·`MultiLineEditableTextBoxWidget`)에만 보여야 하고, `text`는 여러 줄 하위(`MultiLineEditableTextWidget`과 그 하위)에서만 `MultiLine`이어야 한다(5.36절). UE는 하위 클래스가 필드를 따로 선언해서 풀지만(`UMultiLineEditableText::Text`), Rocks는 기반 Element 하나가 값을 쥐므로 필드를 둘로 나누지 않는다.

| Rocks(ROCKS_CLASS) | 의미 |
|---|---|
| `HideFields = "a;b"` | 이 클래스와 하위에서 필드를 Inspector에 보이지 않는다(자기 필드도 된다 — 하위가 `ShowFields`로 다시 보인다) |
| `ShowFields = "a;b"` | 조상이 숨긴 필드를 이 클래스와 하위에서 다시 보인다 |
| `MultiLineFields = "a;b"` | 이 클래스와 하위에서 기반 필드를 여러 줄로 편집한다(2.5절 `MultiLine`) |

UE에 대응 지정자가 없다. 범주 숨김(`HideCategories`·`ShowCategories` — 2.9절)과 같은 모양·병합을 필드 단위로 둔다. 적용: `EditableTextWidget`이 `HideFields = "errorText"`, `EditableTextBoxWidget`·`MultiLineEditableTextBoxWidget`이 `ShowFields = "errorText"`, `MultiLineEditableTextWidget`이 `MultiLineFields = "text"`.

규칙:
1. CLASS만 받는다(STRUCT·ENUM은 RMC2000). 항목은 필드 도구 이름이고 `;`로 잇는다(범주 목록과 같은 구분자). 빈 항목·중복은 오류다.
2. 대상은 노출(`Edit`·`DisplayOnly`)된 필드다. `HideFields`는 자기 필드와 조상(다른 모듈 포함) 필드를, `ShowFields`·`MultiLineFields`는 조상 필드만 받는다(자기 필드의 여러 줄은 필드 지정자 `MultiLine`으로 쓴다).
3. 자기 행이 없는 필드는 오류다. `InlineToggle` 짝의 bool은 값 필드 행 안의 토글이라(`InspectorBuilder.cpp` 81–84행) 숨기려면 짝 값 필드를 숨긴다.
4. `MultiLineFields` 대상은 2.5절 `MultiLine` 대상(String·Text와 그 배열)이어야 하고, 이미 `MultiLine`(필드 지정자나 조상의 `MultiLineFields`)이면 오류다. 되돌리는 지정자는 없다(요구가 없다).
5. 병합(MetaCompiler, 2.9절처럼 생성 때): 숨김 = 부모 숨김 ∪ 자기 `HideFields` − 자기 `ShowFields`, 여러 줄 = 부모 여러 줄 ∪ 자기 `MultiLineFields`. 남은 순서는 부모 순서 뒤 자기 선언 순서다.
6. 아무 일도 하지 않는 항목은 오류다: 조상이 이미 숨긴 필드의 `HideFields`, 숨겨지지 않은 필드의 `ShowFields`, 같은 클래스에서 `HideFields`·`ShowFields`에 함께 쓴 필드. UE `ShowCategories`가 조용히 버리는 것을 2.9절에서 오류로 한 것과 같다.
7. 숨김은 Inspector 표시만 바꾼다. 리플렉션 쓰기·저장·스크립트 노출은 그대로다. 주의: 보이는 필드의 `EnableIf`가 숨긴 bool을 가리키면 그 행의 편집 가능 여부는 Inspector에서 바꿀 수 없는 값이 정한다. 오류로 하지 않는다(하위 클래스가 그 값을 고정하려는 뜻일 수 있다).
8. 여러 대상 선택(Inspector): 행은 대상 클래스 하나라도 숨기면 숨기고(UE 범주 숨김 — `ObjectPropertyNode.cpp` 532–538행과 같은 쪽), 여러 줄은 모든 대상 클래스가 여러 줄일 때만이다. 차이: 지금 Rocks Inspector의 범주 숨김은 공통 기준 타입 블록만 본다(`InspectorSource.cpp` 357행, `InspectorBuilder.cpp` 397행). 범주도 이 규칙에 맞추는 것을 Strata 후속으로 적는다.
9. Sparks 클래스: Sparks는 이 세 지정자를 받지 않는다(모르는 지정자 진단 그대로). 지금 Sparks 클래스는 타입 편집 블록을 내지 않으므로(1.7절), 소비처는 구체 타입 블록이 null이면 블록이 있는 가장 가까운 조상의 `hiddenFields`·`multiLineFields`를 쓴다. Sparks가 블록을 내게 되면(1.7절 `MergeTypeCategories`) 부모의 두 목록을 그대로 물려받는다.
10. 목록 하나의 상한은 `MaxTypeFieldOverrides`(64)다(병합 뒤 목록에도 적용).
11. 진단은 RMC3420이다.

저장·전달:
- `TypeEditorMeta::hiddenFields`·`multiLineFields`(`Span<const Guid>` — 필드 안정 ID, 병합한 값).
- descriptor 20이 클래스 타입 편집 블록에 두 목록(필드 ID)을 실어 다른 모듈 파생이 부모 값으로 쓴다(EM-D11). 도구 이름이 아니라 ID라 필드 개명에 흔들리지 않는다.
- 등록 의미 검사: ID마다 그 타입(기반 포함) 필드이고 노출됨, 중복 없음, `multiLineFields` 대상은 String·Text(와 그 배열), 상한 이하. 어기면 InvalidArgument다.
- 소비 함수(MetaSchema): `IsFieldHiddenByType(const TypeEditorMeta*, Guid field)`, `FieldEditFlagsFor(const FieldEditorMeta&, const TypeEditorMeta* concrete, Guid field)`(필드 플래그에 실효 `MultiLine`을 더한 값). Inspector는 지금 `MultiLine`을 쓰는 곳이 없으므로 여러 줄 편집 연결은 Strata가 새로 한다. 필드 숨김은 `InspectorSource::HiddenByTargetClass`가 규칙 8·9대로 판정한다(2026-12-26 — RenderTargetTexture 개정 5, 시험 `InspectorSource_HideFieldsOfTheTargetClass`). 그 전에는 Inspector가 이 목록을 읽지 않았다.
