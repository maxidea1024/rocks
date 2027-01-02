# 편집 메타데이터(CU1)

기준일: 2027-01-03 · 개정 30 · 상태: **설계 확정**(교차 검증 반영)

리플렉션 필드·타입이 Inspector(디테일 패널)·프로젝트 설정·선택 목록에 어떻게 보이고 편집되는지를 정하는 데이터다. UiToolkit [7장](../UiToolkit/07-CorePrerequisites.ko.md) CU1과 7.3절(편집 위치·도움말·타입 표시·분류 계층·타입 단위 지정자)의 세부 설계이고, Strata [SP-RF3](../RocksStrata/08-Prerequisites.ko.md)의 내용이다. 소비처는 Strata Inspector(ST6 — UiToolkit 35장 PropertyGrid에 원본 서술을 넘긴다), UiDemo 프로젝트 설정 창, 클래스·자산 선택 목록, Sparks 언어 서버다.

UE 기준은 5.8.4(로컬 클론 `C:\github\UnrealEngine`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`)다. UE 경로는 `Engine/Source/` 아래 상대 경로로 쓴다.

| 장 | 내용 |
|---|---|
| [1. 저장과 공통 규칙](01-Storage.ko.md) | 편집 메타 블록(필드·타입·enum), 편집 데이터가 꺼진 빌드, 문자열 규칙, 현지화 키, 기본 표시 이름, 모듈 사이(descriptor), Sparks 발급 |
| [2. 어휘](02-Vocabulary.ko.md) | 지정자 전체 — 노출·표시·숫자 범위·단위·문자열·객체 필터·컨테이너·enum·타입 단위. UE 대응표 |
| [3. 편집 조건](03-EditCondition.ko.md) | `EnableIf`·`ShowIf` 문법, 컴파일 형식, 평가, 인라인 토글 |
| [4. 검증·단계·시험](04-ValidationStages.ko.md) | MetaCompiler 진단(RMC34xx), 소비 API, 단계 CU1a–CU1f, 엔진 필드 이관, 시험 |
| [5. 엔진 필드 이관 기록](05-Migration/README.ko.md) | 모듈별 UE 대응 필드·지정자 행, 단위 약어 대응, 이관 표기 규칙 |

## 요약

- **노출은 명시한다.** `Edit` 또는 `DisplayOnly`가 없는 필드는 Inspector에 나오지 않는다(UE `EditAnywhere`·`VisibleAnywhere`). 위치는 `EditScope = "Archetype" | "Instance"`(UiToolkit 7.3 (a)).
- **범위 이름은 Rocks식이다.** `Min`·`Max`는 편집기 쓰기가 지키는 강제 범위(UE `ClampMin`·`ClampMax`), `SliderMin`·`SliderMax`는 끌기 범위(UE `UIMin`·`UIMax`), `Step`은 끌기·화살표 단위(UE `Delta`), `Units`는 저장 단위(UE `Units`·`ForceUnits`).
- **편집 조건은 컴파일한다.** `EnableIf = "식"`(UE `EditCondition`)과 `ShowIf = "식"`(UE `EditCondition` + `EditConditionHides`)을 MetaCompiler가 파싱·형식 검사해 후위 연산 표로 생성한다. 편집기에 식 파서가 없다. UE는 이 식을 실행 중에만 파싱하고 오류를 로그로만 낸다(`Editor/PropertyEditor/Private/EditConditionParser.cpp:199-219`).
- **모든 값을 빌드 때 검증한다.** UE UHT가 검사하지 않는 키(편집 조건·후보 함수·단위 고정·배열 제목·표시 순서 — 조사 기록 4.3절)도 Rocks는 MetaCompiler 오류로 막는다. 못 찾은 클래스 이름을 조용히 건너뛰는 UE 동작(`Editor/PropertyEditor/Private/PropertyCustomizationHelpers.cpp:1244-1290`)도 오류로 바꾼다.
- **값이 없는 지정자는 존재만 뜻한다.** UE는 키마다 "존재"와 "값이 true"를 다르게 읽는다(`Runtime/CoreUObject/Public/UObject/Field.h:978-989`와 `Editor/PropertyEditor/Private/PropertyHandleImpl.cpp:3145-3154`). Rocks의 플래그 지정자는 값을 받지 않는다(`NoReset=false`는 오류).
- **편집 데이터가 꺼진 빌드에는 블록이 없다.** `ROCKS_WITH_EDITOR_DATA=0`이면 생성 코드가 블록을 만들지 않아 포인터가 null이다(UE `WITH_METADATA` = `WITH_EDITORONLY_DATA`, `Runtime/Core/Public/Misc/CoreMiscDefines.h:29-31`). 실행 중 쓰는 값(필드 `displayName`, 설정·명령줄 `Help`)만 실행 스키마에 남는다.

## 결정

| ID | 결정 | 근거 |
|---|---|---|
| EM-D1 | 편집 값은 필드·타입·enum 스키마의 블록 포인터 하나에 둔다. 편집 데이터가 꺼진 빌드는 null | UiToolkit 7.3 공통 규칙, UE `WITH_METADATA` |
| EM-D2 | 필드 `category`·`assetBundles`를 블록으로 옮긴다. `displayName`은 실행 스키마에 남는다 | 7.3 공통 규칙(콘솔 설정 도움말이 `displayName`을 쓴다 — `ConsoleSettings.cpp:642`), `TypeSchema.h:578-584` 주석의 예고 |
| EM-D3 | 지정자 이름은 Rocks식이고 UE 이름은 2장 대응표에만 쓴다 | 저장소 용어 규칙 |
| EM-D4 | 강제 범위는 편집기 쓰기 경로 전부(Inspector·붙여넣기·여러 대상 커밋·텍스트 가져오기)가 같은 함수로 지킨다. 실행 중 쓰기·로드는 지키지 않는다 | UE는 붙여넣기·여러 값 커밋이 범위를 건너뛴다(`PropertyHandleImpl.cpp:2829-2832`, `SPropertyEditorNumeric.h:541-563`). 실행 중 미적용은 UE와 같다 |
| EM-D5 | 끌기 범위가 강제 범위 밖이면 빌드 오류다(UE는 교집합으로 조용히 줄인다 — `Editor/PropertyEditor/Public/NumericPropertyParams.h:75-81`) | 원문을 정규형으로 강제(7.3 (d)와 같은 태도) |
| EM-D6 | 편집 조건은 MetaCompiler가 컴파일한다. 논리·비교 연산 우선순위는 C++와 같다(`&&`가 `||`보다 먼저) | UE는 둘이 같은 우선순위이고 오른쪽 결합이다(`EditConditionParser.cpp:774-775`, `Runtime/Core/Public/Misc/ExpressionParserTypes.h:588`) — 따라 하지 않는다 |
| EM-D7 | 편집 조건 평가 실패는 편집 가능으로 보되 Error 로그를 남긴다(조용히 넘기지 않는다) | UE는 실패를 편집 가능으로 본다(`PropertyNode.cpp:1542-1554`) |
| EM-D8 | 단위 이름은 UE `EUnit`과 같은 집합을 Rocks `DisplayUnit`으로 둔다. 저장 값은 늘 `Units` 기준이고 단위는 표시·입력 변환에만 쓴다 | 목록 `Runtime/Core/Public/Math/UnitConversion.h:19-97`, 표시·입력 변환 `Runtime/Slate/Public/Widgets/Input/NumericUnitTypeInterface.inl:19-97` |
| EM-D9 | 표시 문자열(DisplayName·Help·Category)은 영어 원문을 블록에 저장하고 키는 안정 ID로 만든다. 조회는 함수 하나로 모은다 | Localization 6.2절(rocks-ed 합의), UiToolkit 7.3 지역화 |
| EM-D10 | 사용 빈도가 낮거나 소비처가 아직 없는 UE 키는 2.10절 "미룸" 표에 적고 첫 소비처가 생길 때 더한다 | 조사 기록 5절 빈도 |
| EM-D11 | 편집 블록은 모듈 descriptor에 실어 다른 모듈의 기반 필드·함수·타입을 보는 검사가 동작하게 한다(1.5절) | UiToolkit 7장 CU1 "버전 있는 manifest" |
| EM-D12 | 편집 메타가 가리키는 함수(편집 조건·후보)는 EditorOnly가 아니어야 한다 | `ROCKS_WITH_EDITOR_DATA=1`·`ROCKS_WITH_EDITOR=0` 타깃(Commandlet·Foundation)에 EditorOnly 함수가 없다 |
| EM-D13 | 명령줄 Command struct도 같은 지정자(`Help`·`Min`·`Max`)를 쓴다 — 범위 철자를 둘 두지 않는다 | [AppInfo·CommandLine](../AppInfoCommandLine/README.ko.md) 13장을 함께 고친다 |

## 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 2 | 2026-12-04 | 교차 검증 반영(차단 2·중요 11·사소 15): descriptor 1.5절, 숨김·재생성 표지(2.2), 숫자 리터럴 문법(2.3), 기본값 범위 검사는 실행 중 검사로(4.4), EditorOnly 함수 금지(EM-D12), 실행 `Help` 위치(설정 스키마·명령줄 바인더), AppInfo 철자 통일(EM-D13), 모듈 종류·Widget 판정 입력(1.6), Sparks 발급 검증(1.7), 섞임 체크 상자(3.4 — 35장 요구), `Step` 맞춤 순서(2.3), static 함수(2.5·3.2), AssetId·InstancedStruct 필터(2.6), 기본 표시 이름을 UE 알고리즘으로(1.4), 문법 우선순위 서술 정정, 인라인 토글 UE 규칙, 끌기 범위 같은 끝 금지, Float32 반올림, 인용 줄 정정, RMC3418 제거 |
| 3 | 2026-12-04 | CU1c를 CU1c1(MetaCompiler)·CU1c2(평가기)로 나눔, 편집 조건 판정 세부 3.6절(원자 피연산자·Float32 리터럴 반올림·enum 이름 세 형식·자기 참조·`NoInlineToggle` 규칙·descriptor 18 원문) |
| 4 | 2026-12-04 | CU1c2 평가 대상·API(3.4.1절), 함수 조회 타입 `functionType`·`optionsType`(static 함수의 타입을 실행 중에 알 수 없음), CU1b 리뷰 반영 기록(04 CU1c1 행), `sliderExponent` 기본값 0 정정 |
| 5 | 2026-12-05 | CU1d 결정(2.9절 — UHT 병합 규칙, 병합은 MetaCompiler, descriptor 19, 실행 병합 함수 위치 ObjectRuntime), CU1c 리뷰 반영(3.2 함수 이름 규칙·3.4.1 Weak null·로그 키·3.5 기반 토글 범위·3.6 열거자 이름 토큰) |
| 6 | 2026-12-05 | CU1e를 CU1e1·CU1e2로 나눔, CU1e2 결정(2.4절 — 환산 헤더 위치, 호환 안 되는 환산은 오류, 정확한 계수, 표시 단위 설정은 인자, 입력 식 문법·`+=`의 지금 값은 저장 단위), CU1e1 리뷰 기록 |
| 7 | 2026-12-07 | CU1e2 끝, CU1f 이관 기록 5장(표기 규칙 — 값 필드는 setter 유무와 관계없이 UE 노출을 옮김·장부·구조 명령 필드는 DisplayOnly, UE 상세 커스터마이즈의 범주 표시 이름·struct 펼치기, Help는 Rocks 문구 · 단위 약어 대응 · World 핵심·프리미티브·광원·환경·카메라·스플라인·이동·후처리·WorldIntegration·Collision body·EngineAudio·Gameplay·InputActions·Animation·설정 struct·Material(에셋·traits·인스턴스·노드 속성 — UE 제품 이름 범주는 Rocks 용어, `MaterialAssetReference` 멤버 노출) — 5장은 절별 폴더), 2.2절 `FlattenStruct` 멤버 범주 규칙(struct 표시 이름과 같은 범주는 바깥 필드 범주) |
| 8 | 2026-12-08 | CU1f NodeGraph 이관(5.21절): 주석 상자 `color`·`fontSize`만 노출(UE `UEdGraphNode_Comment`), 기본값을 UE와 같이 흰색·18로, 나머지 문서·배치 struct는 UE처럼 노출 안 함 |
| 9 | 2026-12-08 | 5.19절 MaterialAggregate(MaterialSystem 개정 88): `attributes` EditorOnly·`ElementTitle = "name"`(UE에 없는 원소 제목), 칸 struct 범주·`aggregate`의 `ShowIf`(UE `EditConditionHides`) |
| 10 | 2026-12-09 | CU1f 에셋 공용 이관(5.29절): StreamableRenderAsset LOD 세 필드(Advanced), PerPlatform 값 struct `Default`·`PerPlatform`, ColorCurveAtlas(`Texture Width`·`Gradient Curves`·`Disable All Adjustments` — UE CanEditChange의 기반 텍스처 잠금은 옮기지 못함), LevelAssets·MeshSource·BulkData 장부는 노출 안 함 |
| 11 | 2026-12-09 | 5.29절 리뷰 반영(UE 행 번호는 `UPROPERTY` 매크로 줄 — 5.1절 열 설명에 적음). CU1f Texture 이관(5.30절): `UTexture` 편집 필드 전부(Adjustments·Compression·Texture·Level Of Detail·Compositing), `EditConditionHides`는 `ShowIf`, VT 우선순위 인라인 토글, 파생 텍스처 주소·원본, 색 관리 struct, 임포트 PNG infill. 클래스 조건(VT는 2D만, Downscale은 2D 재정의)과 PerPlatform 범위는 옮기지 못함 |
| 12 | 2026-12-09 | 5.30절 리뷰 반영(임포트 옵션 Help, adaptation 조건은 sRGB 고정 작업 색 공간 기준, 쿠킹 거부 칸 기록). CU1f Mesh StaticMesh 몫(5.31절): UE 스태틱 메시 편집기 커스터마이즈(General Settings·LOD Settings·Material Slots·Build·Reduction·Nanite 레이아웃)의 범주·표시 이름·조건, BodySetup 자식은 Collision, Quadric 축소 행만, 바깥 필드 조건(자동 화면 크기·Nanite 켬)은 옮기지 못함 |
| 13 | 2026-12-10 | 5.31절 리뷰 반영(`visibleInRayTracing` 표시 이름, 빌드·Nanite 레이아웃 spin 범위, LOD 배열 `FixedSize`, 슬롯·섹션 `ElementTitle`, 빌드 보존 칸·UE 숨김·빠진 UE 필드 기록). CU1f Mesh SkeletalMesh 몫(5.32절): Persona 커스터마이즈(LOD Settings·LOD Info·Skin Weights·Material Slots·Mesh·Physics)의 범주·표시 이름, 스킨 축소는 UE 기본 축소기 행만(종료 기준 `ShowIf`), 스킨 가중치 프로필 — PerPlatform bool 조건·LOD 번호 상한은 옮기지 못함 |
| 14 | 2026-12-10 | 5.32절 리뷰 반영(스킨 가중치 프로필 행 번호, Persona LOD Info가 그리는 빠진 UE 필드). CU1f CurveAssets(5.33절): 색 커브 조정(Color, UE Clamp 범위), 인라인 커브 원천의 외부 커브 칸(Runtime Float Curve·"External Curve"), 커브 표 행 참조("Curve Table"·"Row Name"), CSV 보간 선택. 커브 키는 UE처럼 노출 안 함(커브 위젯은 Strata), 행 이름 combo는 struct 멤버 Options 문맥이 없어 Strata 몫. 에셋 모듈 CU1f 끝 |
| 15 | 2026-12-10 | 5.19절 SubsurfaceProfile(MaterialSystem 개정 94): `settings` `FlattenStruct`(UE `ShowOnlyInnerProperties`)·업그레이드 뒤 필드 범주, MaterialInstance `overrideSubsurfaceProfile` `InlineToggle` + `subsurfaceProfileOverride` `EnableIf`(UE `bOverrideSubsurfaceProfile`) |
| 16 | 2026-12-11 | 1.1절 `TypeEditorMeta::fieldOrder`(Strata 29장 ST6b1): 스키마 `fields`는 안정 ID 순이라 표시 순서(2.2절 선언 순서)를 잃는다 — 생성기가 자기 편집 블록 필드 ID를 선언 순서로 싣고(상속 안 함, 소비자가 조상부터 잇는다), 등록이 필드 표에 있는지·반복 없는지 검사·깊게 복사, 범주 병합은 own 것을 그대로 둔다. 개정 15에서 머리말 개정 번호를 올리지 않은 것도 고침 |
| 17 | 2026-12-11 | CU1f UiWidget 첫 몫(5.34절, UiToolkit 46장 WM2): Widget 기반(Behavior·Render Transform·Rendering·Performance·Accessibility·Navigation, 탐색 선언 순서 UE대로), `WidgetTransform`·`WidgetNavigationRule` 멤버, UserWidget·slot 기반 정렬, Controls(Button·Slider·RadialSlider·InputKeySelector·Throbber·CircularThrobber·ProgressBar·CheckBox·MenuAnchor·Image·ExpandableArea·ComboBox 셋). Widget 필드는 `ReadOnly`라 setter 생성 전까지 표시 전용, 스타일 세트는 `ROCKS_NATIVE()`라 UWS 몫. 2.2절 `MultiLine`이 `Text` 필드를 받는다(검증기 RMC3408 — 값 종류 Text가 생겨 조건 충족) |
| 18 | 2026-12-11 | CU1f UiWidget Layout(5.35절, UiToolkit 46장 WM3): AnchorCanvas·Grid·UniformGrid·Stack·WrapStack slot, Border·SafeZone·ScaleLayer·SizeBox·Spacer·StackBox·WidgetSwitcher·WrapStack 패널. slot 범주는 `Layout` 하나(SafeZone만 UE처럼 `Safe Zone`), SizeBox 너비·높이 재정의는 `InlineToggle` 토글 + 값(-1 표지 제거), 크기 규칙에 따른 `EnableIf`(Fill 가중치·FillContent 줄임 몫·User 배율). 비율·채움 0 표지는 Help로 알린다 |
| 19 | 2026-12-11 | CU1f UiWidget Lists·Scrolling·Numeric·Text(5.36절, UiToolkit 46장 WM4): Carousel·DynamicEntryBox(방사 설정 struct)·ListView·TileView·ScrollBox·SpinBox·NumericEntryBox·VectorInputBox·TextLayout·TextLabel·RichText·Markdown·EditableText. 숫자 최소·최대 토글은 `InlineToggle`, 막대 설정은 `showScrollbar` 조건, 윤곽은 `Appearance|Outline`. TextLayout `clipText`를 지우고 기반 `clipping` 하나로. **요구 기록:** 필드별 enum 거름(2장 마지막 표 `ValidEnumValues`) — ListView 막대 가시성이 첫 사용처다(지금은 Help·setter 거부). 하위 클래스별 메타 재정의 요구도 같은 표에 적었다(EditableText `errorText`·`text`) |
| 20 | 2026-12-11 | CU1f UiWidget·UiScreens·UiWorld 마지막 몫(5.37절, UiToolkit 46장 WM5): BackgroundBlur(반경 -1 표지를 `InlineToggle` 토글 + 값으로)·GlassSurface·OffscreenLayer·PostBufferUpdate·ShadowBox·Viewport·WindowTitleBarArea, HardwareVisibility·Screen·`ScreenInputConfig`, WorldWidgetComponent. WidgetAsset·애니메이션·뷰 상태·탭 장부는 노출 안 함(Designer·Sequencer·함수 몫). UI 모듈 CU1f 끝 |
| 21 | 2026-12-14 | CU1g 설계: 필드별 enum 거름 2.11절(`AllowedValues`·`ExcludedValues` — UE `ValidEnumValues`·`InvalidEnumValues`, 빌드 때 풀기, RMC3419), 하위 클래스 필드 숨김·여러 줄 2.12절(ROCKS_CLASS `HideFields`·`ShowFields`·`MultiLineFields` — 범주 병합과 같은 모양, RMC3420, descriptor 20), 2.10절 두 행을 옮김. 교차검증 반영(높음 2·중간 4·낮음 5): 자기 필드 숨김 허용, enum 거름도 descriptor 20·등록 Validate·Copy·Same, Allowed·Excluded 함께 쓰기 금지(UE 경로마다 엇갈림), 열거자는 도구 이름, 등록 의미 검사·상한 상수, Sparks 하위는 가장 가까운 조상 블록, 여러 대상은 하나라도 숨기면 숨김 |
| 22 | 2026-12-14 | CU1g 구현 기록(4장 CU1g 행): MetaCompiler 지정자·RMC3419·RMC3420·생성·descriptor 20, MetaSchema 블록 칸·`IsEnumValueOffered`·`IsFieldHiddenByType`·`FieldEditFlagsFor`, 등록 의미 검사, Sparks 범주 병합이 부모의 숨김·여러 줄 목록을 잇는다. UiWidget ListView·TileView `scrollbarVisibility`, UiScreens HardwareVisibility `hiddenMode`, EditableText 넷에 적용하고 Help 우회를 지웠다(5.36·5.37절). 리뷰 반영(중간 2·낮음 5): Sparks 병합에 own 목록이 오면 거부, 값 순서는 지정자 순서로 표기, 소비 함수 시그니처 정정, Hidden 열거자 등록 거부 시험. Inspector 소비와 편집기 쓰기 경로 거부(규칙 6)는 Strata 후속(4장 CU1g 행) |
| 24 | 2026-12-19 | 5.19절: 머티리얼 UE `Nanite` 범주를 "Virtualized Geometry"에서 사용자 결정 Rocks 이름 "Polyte"로(5.31절 메시 Polyte Settings와 맞춤), `MaterialAggregateAttributeType::SubstrateData` 표시 이름 "Surface", `virtualizedGeometryOverride` 표시 이름 "Polyte Override Material"(머티리얼·인스턴스, MaterialSystem 개정 145) |
| 23 | 2026-12-16 | 기본 표시 이름은 원천 끝 밑줄을 뗀다(1.4절 — Rocks private 멤버 `id_`가 "Id "로 끝나던 것, Localization LZ5a2d3 리뷰에서 발견) |
| 1 | 2026-12-04 | 초안: UE 5.8 Details 메타 조사(키 목록·소비처·UHT 검증·빈도)와 Rocks 현재 상태(`FieldSchema`의 `category`·`displayName`만, `Specifiers.cs:364-368`) 대조 |
| 25 | 2026-12-22 | 2.3·2.4절(Strata 29장 ST6d8b): 숫자 struct 판정이 컨테이너 멤버의 원소·Map 값을 본다(`PerPlatformFloat`·`PerPlatformInt32`에 범위·단위), 편집 명령은 경로의 모든 필드 범위로 자른다(벡터 성분 쓰기가 바깥 필드 범위를 놓치던 것). 텍스처 `downscale` 0–8(5.30절), `SkinWeightProfileInfo::defaultProfileFromLod` 0 이상 |
| 26 | 2026-12-25 | 5.18절 `SimpleCollision`과 형상 struct, 5.31절 `sockets`·`simpleCollision` 노출(MeshEditor 16.4·16.5절): 노출하지 않은 필드는 편집 명령이 거부해 Collision 메뉴와 Socket Manager가 고치지 못했다. 형상은 UE처럼 Collision 범주의 "Primitives"로 보인다 |
| 27 | 2026-12-23 | 3.6절(지형 TN7b3): `InlineToggle` bool을 보이는 필드가 따로 있으면 같은 bool을 읽는 필드에 `NoInlineToggle`을 쓸 수 있다(UE `HideEditConditionToggle`). RMC3413은 보이는 필드가 하나도 없을 때만 난다 |
| 28 | 2026-12-29 | 5.32절(Plume PU8g4a): SkeletalMesh `samplingRegions`, SkeletalMeshSourceLod `supportUniformlyDistributedSampling`(UE 조건 `bAllowCPUAccess`는 없음 — PUD364), SkeletalMeshSamplingRegion·MaterialFilter·BoneFilter 표를 더하고 "Rocks에 없는 UE 필드"에서 `SamplingInfo`·`bSupportUniformlyDistributedSampling`을 뺌 |
| 29 | 2026-12-30 | 4.4절 `CheckEditDefaults`: Registry 컨테이너를 담은 struct(처음은 Font의 `FallbackFontDesc`·`CompositeFontDesc`)의 수 멤버를 값 자리 풀기로 읽는다. 전에는 경로 읽기가 Unsupported라 범위 안 기본값도 위반으로 나왔다. 시험 fixture `EditorMetaReferenceEntry` |
| 30 | 2027-01-03 | 2.6절 `Instanced`, 2.9절 `CollapseCategories`(RocksStrata 64장 IO1). 2.10절 미룸 표에서 `Instanced`를 뺌 |
