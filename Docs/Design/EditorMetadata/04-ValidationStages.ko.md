## 4. 검증·단계·시험

### 4.1 MetaCompiler 진단

MetaCompiler(헤더 파서·Clang 둘 다 — 지정자 해석은 `Specifiers.cs` 공용)가 빌드 때 막는다. 번호는 RMC3401–3418이다(RMC3400은 이미 메타 shadow 차이 진단이다 — `Rocks.Build.Cli/MetadataRunner.cs:400`. 대역을 나눠 쓴다). 플래그 지정자에 값을 준 경우(`NoReset=false`)는 지금 지정자 문법이 RMC2000으로 거부한다(`Specifiers.cs:370-371`).

| 코드 | 조건 |
|---|---|
| RMC3401 | 노출 조합: `Edit`+`DisplayOnly`, 노출 없이 `EditScope`, 노출 없는 필드에 2.1절 노출 필요 지정자 |
| RMC3402 | `EditScope` 위치(7.3 (a) — WorldOnly·Widget 클래스 필드와 struct 멤버만, Atomic struct 멤버 불가, 바깥·안 모순) |
| RMC3403 | 엔진 모듈의 노출 필드에 `Category` 없음(모듈 종류는 1.6절 입력) |
| RMC3404 | 문자열 규칙(1.2절 — UTF-8·제어 문자·한도) |
| RMC3405 | 범주 경로 문법(빈 마디·앞뒤 공백·한도), 한 클래스 안 대소문자만 다른 경로(7.3 (d)) |
| RMC3406 | 숫자 한정자 값: 숫자 토큰 형식(2.3절), 정수 필드에 소수·지수, 필드 형식 범위 밖, `Step`·`SliderExponent` ≤ 0 |
| RMC3407 | 숫자 범위 순서: `Min > Max`, `SliderMin > SliderMax`, 끌기 범위가 강제 범위 밖(EM-D5), 실효 끌기 범위 양 끝이 같음(Float32는 반올림한 값으로) |
| RMC3408 | 지정자가 그 필드 종류에 맞지 않음(숫자 지정자를 문자열에, `NoAlpha`를 색이 아닌 필드에 등 — 2장 각 표의 "에만") |
| RMC3409 | `Units`: 모르는 단위 이름, 숫자가 아닌 필드, `FixedUnits`만 있고 `Units` 없음 |
| RMC3410 | 편집 조건 구문 오류(3.2절 — 위치·기대 토큰) |
| RMC3411 | 편집 조건 이름: 모르는 필드·함수·enum·열거자, 함수가 Pure·무인자·bool이 아님·EditorOnly(EM-D12), struct 식의 멤버 함수 호출(static만) |
| RMC3412 | 편집 조건 형식 규칙(3.2절 표 — 비트 시험 결과의 비교 포함), 표 길이 한도 |
| RMC3413 | `InlineToggle`: bool이 아님, `Edit`이 아님, 체크 상자를 보이는 `EnableIf` 필드 없음(`NoInlineToggle`은 세지 않는다), `EditScope` 불일치 |
| RMC3414 | `Options`: 함수 없음·Pure 아님·인자 있음·반환 형식·EditorOnly, String·Name이 아닌 필드, struct 멤버의 멤버 함수 형식 |
| RMC3415 | `AllowedTypes`·`ExcludedTypes`·`MustImplement`: 못 푼 이름, interface가 아님(`MustImplement`), 기대 타입과 무관한 타입, 대상이 아닌 필드(2.6절 — 참조·AssetId·SoftEntityId·InstancedStruct), InstancedStruct에 클래스 이름 |
| RMC3416 | `ElementTitle`: 원소가 struct가 아님, 모르는 멤버, 자리표시자 문법 |
| RMC3417 | `DisplayAfter`: 모르는 필드·자기 자신·순환·다른 범주 |
| RMC3418 | 타입 단위 지정자(7.3 (e)): 범주 목록 문법, `NotPlaceable`이 WorldOnly가 아님, `PrioritizeCategories` 등 지정자 위치 |
| RMC3419 | 필드별 enum 거름(2.11절): 대상이 Flags 아닌 enum이 아님, 모르는·숨긴·중복 열거자(도구 이름), 둘을 함께 씀, 실효 후보 없음, 상한 `MaxEditEnumFilters` |
| RMC3420 | 하위 클래스 필드 숨김·여러 줄(2.12절): 모르는 필드·노출 없는 필드·자기 행 없는 필드, 자기 필드의 `ShowFields`·`MultiLineFields`, `MultiLine` 대상 아님·이미 여러 줄, 아무 일도 하지 않는 항목, 상한 `MaxTypeFieldOverrides` |

엔진 모듈 표시 문자열의 언어(영어)는 MetaCompiler가 아니라 정책 검사가 본다(1.2절 — 모듈 종류를 정책이 안다).

### 4.2 소비 API

편집 메타를 읽는 곳은 아래 함수로 모은다(소비처가 블록을 직접 해석하지 않게).

| 함수 | 위치 | 일 |
|---|---|---|
| `EditorMetaOf(const FieldSchema&)` 등 | MetaSchema | 블록 포인터(편집 데이터가 꺼진 빌드는 null) |
| `EffectiveSliderRange(const FieldEditorMeta&)` | MetaSchema | 2.3절 결합 규칙 1·3(끌기 범위·범위 모드) |
| `ClampToEditRange(const FieldEditorMeta&, FieldValue&)` | ObjectRuntime | 2.3절 규칙 5 — 편집기 쓰기 경로 공용 |
| `EvaluateEditCondition(...)` | ObjectRuntime | 3.4절 |
| `CallEditOptions(...)` | ObjectRuntime | `Options` 함수 호출·교집합(2.5절) |
| `DefaultDisplayName(StringView, String&)` | ObjectRuntime `Object/EditorDisplayText.h` | 1.4절(MetaSchema는 헤더 전용 모듈이라 ObjectRuntime에 둔다) |
| 원문 `FieldDisplayNameSource`·`FieldHelpSource`·`FieldCategorySource`·`TypeDisplayNameSource`·`TypeHelpSource`(enum·열거자 포함), 번역 Text `FieldDisplayName`·`FieldHelp`·`TypeDisplayName`·`TypeHelp`·`EnumDisplayName`·`EnumHelp`·`EnumeratorDisplayName`·`EnumeratorHelp`·`CategoryText` | ObjectRuntime `Object/EditorDisplayText.h` | 1.3절 표시 문구 조회(Localization LZ5a1 — 원문 함수는 `Source`를 붙여 개명, Text 함수를 더함). TextId 파생은 Localization `Localization/MetadataTextId.h`(6.2절)다 |
| `DisplayUnit` 이름·환산·표시 단위 선택·입력 파싱 | Core `Math/DisplayUnit.h`(enum만 — 리플렉션 스키마가 include하므로 가볍게)·`Math/DisplayUnitNames.h`(이름) | 2.4절 |
| 범주 경로 나누기·병합(Hide/Show/AutoExpand) | ObjectRuntime `Object/EditorCategories.h`(MetaSchema는 헤더 전용 — 출력 버퍼·시험을 둘 곳) | 7.3 (d)·(e), 2.9절 |

편집기 쓰기 경로의 편집 위치 거부(7.3 (a) "강제 위치" 1항)와 저장 검증(2항)은 Prefab·Inspector 단계(PF·ST6)가 이 API로 넣는다.

### 4.3 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| CU1a | 블록 구조체(1.1절)·`DisplayUnit`(Core)·`DefaultDisplayName`·표시 문자열 조회. 스키마 포인터 3개(필드 포인터는 예전 `category` 칸 자리 — 위치 초기화가 컴파일 오류가 되게), 등록 깊은 복사·형식·의미 검사(`TypeRegistryEditorMeta`), 상속 필드 깊은 대조(어긋나면 기존과 같은 TypeMismatch). 필드 `category`·`assetBundles`를 블록으로 옮기고 쓰는 곳을 고친다(`FieldCategory`·`FieldAssetBundles`). 생성 코드가 `#if ROCKS_WITH_EDITOR_DATA` 블록을 낸다(지금 있는 `Category`·`AssetBundles`만 채워) | 기존 시험 전부 통과(Foundation·Engine·Editor·Strata), 편집 데이터 끈 빌드(Sandbox)에서 블록 null, 등록 복사·형식·의미 오류 시험, 기본 표시 이름 UE 대조 표 |
| CU1b1 | 지정자 숫자 토큰(`Specifiers.Parse` — 부호·0·소수·지수, 개수 지정자는 그대로 1–2³¹−1). 필드 지정자 `Edit`·`DisplayOnly`·`EditScope`·`Help`·표시·컨테이너 플래그·`Min`·`Max`·`SliderMin`·`SliderMax`·`Step`·`SliderExponent`·`ExclusiveMin`·`ExclusiveMax`·`Units`·`FixedUnits`·`ElementTitle`·`DisplayAfter`. 범주 경로·표시 이름 규칙 좁힘(fixture 고침). descriptor schema 16 필드 `editor`(1.5절 — 파생 모듈이 같은 블록을 낸다). 생성 블록 전체. RMC3401·3402·3404–3409·3416·3417. 등록 거부 원인 로그(`Object.TypeRegistry`) | meta 진단 시험 `Meta.Editor*`(지정자마다 음성), FoundationTests `EditorMeta_GeneratedBlocksCarrySpecifiers`(생성 블록 값 — Float32 반올림·DisplayAfter ID·struct 멤버 EditScope) |
| CU1b2a | 객체 필터(`AllowedTypes`·`ExcludedTypes`·`MustImplement`·`AllowAbstract`·`NoClear` — C++ 정규 이름 풀기), `Options`(함수 풀기 — import 함수는 descriptor의 매개변수·반환 칸을 쓴다). descriptor 17. RMC3414·3415와 플래그 종류(3408) | `Meta.EditorTypeFiltersAreChecked`·`EditorReferenceFlagsNeedReferences`·`EditorOptionsFunctionIsChecked`, 생성 블록 값(필터 ID·interface ID·함수 ID). struct 멤버 static `Options`의 양성 실행 시험은 없다(진단 시험만) |
| CU1b2b | MetaCompiler 모듈 종류 입력 `--module-kind engine\|other`(1.6절 — 빌드가 모듈 폴더 `Core/`·`Engine/` 아래, `*TestFixtures` 제외로 정한다. 엔진 모듈 노출 필드의 범주 필수 RMC3403), Widget 판정(기반 체인의 `rocks::Widget` — RMC3402), 설정 스키마 `SettingsFieldSchema::help`·콘솔 도움말 순서(Help → 표시 이름 → 도구 이름), enum 열거자 `Help`(생성 `EnumEditorMeta::enumeratorHelp`). 영어 규칙은 기존 정책 `EnglishArtifacts`가 맡는다(1.2절) | `Meta.EditorEngineFieldsNeedCategory`(엔진 거부·범주 있음·other 수락·잘못된 값 RMC1000), 표시 문자열 시험에 열거자 `Help` 음성, `Config_ConsoleSettingHelpPrefersHelpSpecifier`, `EditorMeta_EnumeratorHelpReachesTheEnumBlock`. 완료 |
| CU1b | 지정자 숫자 토큰(2.3절 — `Specifiers.Parse`). 필드 지정자 파싱·검증·생성: 노출·편집 위치·표시(2.1·2.2)·숫자 범위(2.3)·단위(2.4)·문자열·후보(2.5)·객체 필터(2.6)·컨테이너(2.7)·enum 열거자 `Help`(2.8). RMC3401–3409·3414–3417. 문자열 규칙 좁힘(fixture 고침). 설정 스키마 `help`와 콘솔 설정 도움말 우선순위(1.1절). 영어 정책 검사. `ExclusiveMin`·`ExclusiveMax`(AppInfo 13장은 개정 6에서 이 철자로 맞췄다 — EM-D13) | 지정자마다 양성·음성·golden 시험(4.4절) |
| CU1c1 | 편집 조건 MetaCompiler: `EnableIf`·`ShowIf`·`InlineToggle`·`NoInlineToggle` 지정자, 파서·형식 검사·후위 표 생성(RMC3410–3413, 3.6절 세부), descriptor 18(`editor.enableIf`·`showIf` 원문 — 파생 모듈이 다시 컴파일) | 문법·형식 표의 칸마다 양성·음성(meta 진단 `Meta.EditCondition*` — 구문·이름·형식·인라인 토글·노출), 생성 표 값(FoundationTests `EditorMeta_GeneratedBlocksCarrySpecifiers` — 연산 순서·필드·함수 ID·static·enum 값·정수 부호·Float32 반올림). 지정자 문자열 리터럴 잇기("a" "b"). 함께 CU1b 리뷰 반영: 실효 끌기 범위 뒤집힘 거부(MetaCompiler·등록), float 멤버 struct의 Float32 반올림·정수 struct 멤버 폭 검사, Atomic struct 멤버 `EditScope`·바깥과 안 위치 모순(RMC3402), 상속 필드 `Options`는 선언 타입부터, 편집 숫자 토큰 오류는 RMC3406, 실수 값은 파싱한 값의 왕복 표기로 생성, descriptor 버전 거부 시험이 현재 버전을 읽게. 등록의 struct 단위 대상 재검사는 CU1e(`CheckEditDefaults` — 레지스트리를 따라간다)로 미룸. 완료 |
| CU1c2 | `EvaluateEditCondition`(3.4·3.4.1절 — 여러 대상·Indeterminate·실패 로그 한 번), 함수 조회 타입 `EditConditionOp::functionType`·`FieldEditorMeta::optionsType`(static `Type::Function()`의 타입을 실행 중에 알 수 없어 생성 코드가 싣는다 — 등록이 0이 아닌지 본다) | `Object/EditCondition.h`(ObjectRuntime, 편집 데이터 조합만). FoundationTests `EditCondition_*`: bool·여러 대상(같음·Indeterminate)·bool == false, enum·Flags 비트, Float32 리터럴·음수·부호 없는 정수·참조 null·멤버·static 함수, 실패(모르는 필드 NotFound·struct 주인 멤버 호출 InvalidArgument·문맥 누락)와 (필드, 표, 원인)마다 한 번 Error 로그, Class·Weak null(회수된 Weak 대상은 null)·NaN·Float32 대 Float64·함수 결과 갈림 Indeterminate·struct 주인 static 호출·숫자로 시작하는 열거자 이름. 함께 CU1c 리뷰 반영: `::` 뒤 숫자 시작 이름 토큰, 정수 `-0` 생성 정규화, 로그 키에 표·필드 경로(`fieldPath`), 함수·타입 이름 규칙(3.2)·기반 토글 범위(3.5) 명시, meta 음성 시험 보강(탭·EditorOnly 함수·한정 없는 타입·String 필드·Float32 범위·부호 섞임·논리 피연산자·원자 아님·Flags `!=`), 등록 시험(functionType·optionsType 짝)과 생성 값 단언. 파생 모듈 상속 필드 재컴파일 비교 시험은 모듈 둘짜리 probe가 필요해 없다. 완료 |
| CU1d | 타입 단위(2.9 — 7.3 (c)·(e)) RMC3418, 범주 병합 함수 | 병합 규칙 시험(UE `UhtClass.cs` 규칙 대조). 구현: CLASS·STRUCT·ENUM `DisplayName`·`Category`·`Help`, CLASS 범주 목록 다섯·`HiddenInPicker`·`NotPlaceable`(MetaCompiler 병합 → 생성 `TypeEditorMeta`·`EnumEditorMeta`), descriptor 19(클래스 `editor`), 실행 `MergeTypeCategories`(`Object/EditorCategories.h`), 등록 검사(struct 블록은 표시 문자열만·NotPlaceable은 WorldOnly만·거부 원인 로그), 한 클래스 안 대소문자만 다른 필드 범주 경로(RMC3405 — 7.3 (d), CU1b에서 빠졌던 것). 시험: meta `Meta.TypeEditor*`·`Meta.EditorCategoryCaseIsConsistent`, FoundationTests `EditorCategories_*`(생성 블록 = 실행 병합, UE 규칙 표, 오류)·등록 거부. 완료 |
| CU1e1 | 소비 API: `EffectiveSliderRange`(MetaSchema 헤더 — 2.3 규칙 1·3), `ClampToEditRange`(ObjectRuntime — 규칙 5, 끝 빼기는 정수 ±1·실수는 안쪽 가장 가까운 표현 값(Float32는 float), NaN은 InvalidArgument, 숫자 종류가 블록과 다르면 TypeMismatch), `CallEditOptions`(후보 함수 호출 — 멤버·static, `Array<String>`·`Array<Name>` 결과를 String으로, 여러 대상은 첫 대상 순서의 교집합), `CheckEditDefaults`(4.4절 — 등록된 클래스 기본값 레코드·struct 기본 생성 값의 강제 범위 위반을 진단 목록으로) | 함수마다 시험 — 정수 8종·실수·경계·끝 빼기·NaN·교집합·실패. EngineTests 하나가 엔진 타입 전부에 `CheckEditDefaults` 위반 없음을 단언. 구현: `Meta/EditorMetadata.h` `EffectiveSliderRange`, `Object/EditRanges.h` `ClampToEditRange`, `Object/EditOptions.h` `CallEditOptions`(문맥은 `EditConditionTarget`), ObjectSerialization `EditDefaults.h` `CheckEditDefaults`(클래스는 기본값 레코드를 `detail::PlanDefaultValues`(PlanRevert 본체를 lease 기준으로 뺀 것 — ReadOnly 포함)로 풀고, struct는 기본 생성 값을 경로 읽기 — 강제 범위 있는 필드가 없는 타입은 레코드를 만들지 않는다, 컨테이너는 검사하지 않는다). 시험: FoundationTests `EditRanges_*`·`EditCondition_CallEditOptions`·`EditDefaults_ReportsOnlyOutOfRangeDefaults`(범위 밖 fixture 다섯 — 클래스 필드·끝 빼기·ReadOnly·숫자 struct 바깥 범위·struct 기본값), EngineTests `Engine_EditDefaultsAreWithinEditRanges`(EngineAssets 시험 묶음 — Engine과 ObjectSerialization을 함께 보는 곳). Name 결과 후보 함수의 실행 시험은 없다(static 함수가 이름 pool을 얻을 길이 없다 — 소비처 때). 리뷰 반영: unset Optional 값은 자르지·검사하지 않음, 검사 모드(`PlanDefaultValues(inspect)`)는 컨테이너·스키마 모르는 struct 멤버를 건너뜀, unset `Optional<struct>` 멤버로 내려가지 않음, Transient 필드 제외(레코드에 없다), 끝 뺀 실수 끝이 형식 범위를 넘으면 InvalidArgument, static 후보 함수는 한 번만. Float32·Float64 멤버가 섞인 숫자 struct는 범위 값을 double로 두므로(2.3절 Float32 반올림은 모든 멤버가 Float32일 때만) float 멤버 쪽에서 반올림 차이가 날 수 있다. 완료 |
| CU1e2 | `DisplayUnit` 환산(UE `UnitConversion.cpp` 단위 종류·계수 — 길이 계수는 `Core/Math/UnitConversion.h` 상수와 맞춘다), 표시 단위 선택(UE `QuantizeUnitsToBestFit`·`FUnitSettings` 기본 표시 단위), 입력 파싱(UE `FUnitExpressionParser` — 숫자 + 단위 약어(대소문자 무시)·`+ - * /`·괄호·단항 부호, 단위 없는 항은 저장 단위, 호환 안 되는 단위 오류, 0으로 나눔 오류) | 단위 종류마다 왕복 환산(UE 계수 대조), 표시 단위 선택 표, 입력 식 표(양성·음성). 구현: Core `Math/DisplayUnitConversion.h`(`DisplayUnitType`·`ConvertDisplayUnit`·`BestFitDisplayUnit`·`ChooseDisplayUnit`·`DisplayUnitSettings`·`DisplayUnitSymbol`·`EvaluateDisplayUnitExpression`·`ParseDisplayUnitInput`). 시험: FoundationTests `DisplayUnit_*`(UE 계수 대조 26단위, 77×77 왕복, 최적 단위, 표시 단위 선택, 입력 식 양성 22·음성 13). 완료 |
| CU1f | 엔진 필드 이관(4.5절) — 기록은 [5장](05-Migration/README.ko.md) | 모듈별 커밋, 이관 뒤 그 모듈 시험·Strata self-test. 진행: World 핵심(Actor·Component·SceneComponent·Level·TickSettings) |
| CU1g | 필드별 enum 거름(2.11 — `AllowedValues`·`ExcludedValues`, RMC3419)과 하위 클래스 필드 숨김·여러 줄(2.12 — `HideFields`·`ShowFields`·`MultiLineFields`, RMC3420, descriptor 20), MetaSchema 블록 칸·등록 의미 검사(Validate·Copy·Same)·소비 함수 셋, descriptor 20(필드 편집 키 둘·클래스 블록 목록 둘), UiWidget 적용(ListView·TileView `scrollbarVisibility`, HardwareVisibility `hiddenMode`, EditableText 넷). Inspector 소비는 Strata 몫 | meta 시험 양성·음성(지정자마다), 런타임 소비 함수 시험, UiWidget·UiScreens 시험, Strata self-test. 구현: MetaCompiler 지정자·검사(RMC3419·RMC3420)·생성(`int64` 값 배열, 병합한 필드 ID 배열)·descriptor 20, MetaSchema 블록 칸·소비 함수 셋, 등록 Validate·Copy·Same과 `ResolveValueTypes`의 enum 의미 검사, Sparks 범주 병합(`MergeTypeCategories`)이 부모의 두 목록을 잇는다. 시험: meta `Meta.EditorEnumFilter*`·`Meta.TypeFieldOverride*`·`Meta.EditorOverridesAcrossModules`, FoundationTests `EditorMeta_EnumFilter*`·`EditorMeta_FieldOverride*`·`EditorCategories_MergeInheritsFieldOverrides`, UiWidget·UiScreens 생성 블록. Strata 후속: Inspector 소비(콤보 거름·행 숨김·여러 줄 입력·여러 대상 규칙), 편집기 쓰기 경로의 후보 밖 값 거부(2.11절 규칙 6 — EditorBackend 명령 검증 `CommandValidation.cpp`의 붙여넣기·여러 대상 커밋·텍스트 가져오기에서 `IsEnumValueOffered`), 범주 숨김의 여러 대상 규칙 |

리뷰어는 단계마다 한 명이다. CU1a–CU1c가 Strata ST6의 선행이다(SP-RF3).

### 4.4 시험

- **MetaCompiler:** `Rocks.ToolTests`의 meta 시험에 지정자마다 양성(생성 블록 golden)·음성(진단 코드·위치) 사례. 편집 조건은 3.2절 표의 칸마다 하나 이상. 헤더 파서 모드와 Clang 모드가 같은 결과(기존 shadow 비교 경로).
- **런타임:** 블록 등록 복사·null 빌드, 기본 표시 이름 표(1.4절 예 전부와 `_`·숫자·머리글자 경계), 숫자 범위 결합 규칙 표(UE NPP 규칙 1–4를 칸마다), `ClampToEditRange`(정수 8종·실수·NaN 거부), 편집 조건 평가, 단위 환산 왕복(UE `UnitConversion.cpp` 계수와 대조).
- **기본값과 범위:** 필드 기본값은 생성자·멤버 초기화가 정하므로 MetaCompiler가 모른다(헤더 앞단은 정수 상수 식만 평가한다 — `HeaderFrontEnd.cs:233`). 그래서 실행 중 검사다: `CheckEditDefaults(TypeRegistry&)`가 등록된 타입마다 클래스 기본값 레코드(struct는 기본 생성 값)를 읽어 강제 범위 밖 기본값을 진단으로 돌려준다(CU1e). EngineTests 시험 하나가 엔진 모듈 타입 전부에 돌려 위반이 없음을 단언한다(이관한 모듈의 실수를 잡는다). Registry 컨테이너(`ObjectRefArray`·`StructRefArray`·`ObjectRefMap`)를 담은 struct는 경로의 시작 위치가 될 수 없으므로(`Object/PathTarget.h`) 값 자리 풀기(`ResolveValueLocation`)로 수 멤버의 주소를 얻어 읽는다. 예: `CompositeFontDesc::fallbackTypeface.scalingFactor`. 그런 struct 안의 `Optional<struct>` 멤버는 set 여부를 물을 길이 없어, 안에 범위가 있으면 Unsupported 위반으로 드러난다(조용히 건너뛰지 않는다).

### 4.5 엔진 필드 이관

`ROCKS_PROPERTY` 4682개 중 편집 노출 표시가 0이다(2026-12-04 확인). 이관은 UE 대응 클래스의 `UPROPERTY` 지정자·meta를 옮기는 일이다.

- **순서:** World(Actor·Component·SceneComponent·Level) → WorldIntegration 컴포넌트(메시·광원·카메라·환경) → Physics(Body·형상·이동) → Audio → 나머지 엔진 모듈 → 설정 struct(프로젝트 설정 창). 모듈 하나가 커밋 하나다.
- **원칙:** UE 대응 필드가 있으면 그 지정자·meta를 2장 대응표로 옮긴다(UE 근거 파일·행은 필드 주석이 아니라 이관 기록 표 `05-Migration/README.ko.md`에 모듈별로 남긴다 — CU1f 첫 커밋이 만든다). 대응이 없는 Rocks 고유 필드는 같은 모듈의 비슷한 필드 규칙을 따르고 표에 "Rocks 고유"로 적는다. 엔진 상태 장부 필드(`components`·`entityGuid` 등 — `ReadOnly`·구조 명령으로만 바뀌는 것)는 노출하지 않거나 `DisplayOnly`다(UE `VisibleAnywhere`와 같은 쓰임).
- 담당: World·WorldIntegration·설정은 rocks-e8, 그 밖의 모듈은 모듈 담당 세션이 같은 표를 따른다(담당이 없으면 rocks-e8).
