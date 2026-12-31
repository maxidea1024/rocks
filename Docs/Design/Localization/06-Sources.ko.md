## 6. 문구의 출처

### 6.1 공용 문구

여러 모듈이 같이 쓰는 UI 문구는 UiFramework가 상수로 준다. 같은 문구를 한 번만 번역한다.

```cpp
// Engine/Source/Runtime/UiFramework/Public/UiFramework/Text/CommonText.h
namespace rocks::ui::CommonText {
inline constexpr TextLiteral Ok = Loc("Common.Ok", "OK");
inline constexpr TextLiteral Cancel = Loc("Common.Cancel", "Cancel");
inline constexpr TextLiteral Apply = Loc("Common.Apply", "Apply");
inline constexpr TextLiteral Close = Loc("Common.Close", "Close");
inline constexpr TextLiteral Yes = Loc("Common.Yes", "Yes");
inline constexpr TextLiteral No = Loc("Common.No", "No");
inline constexpr TextLiteral Save = Loc("Common.Save", "Save");
// 편집 동작 이름: Undo·Redo·Cut·Copy·Paste·SelectAll·Delete·Duplicate·Rename
}
```

- 처음 목록은 LZ2d2에서 중복 원문 grep으로 정했다(9.2d절 LZ2d2 행 — 대화상자 단추와 편집 동작 이름). 서식이 붙는 문구와 문맥마다 번역이 갈릴 수 있는 접두 글자는 넣지 않는다.
- 서로 다른 키가 같은 원문이고 그 원문이 `CommonText`에 있으면 `text-check`가 공용 상수를 쓰라고 경고한다.
- 단추·메뉴 항목·명령 이름의 경고는 공용 상수로 바꾼다. 원문이 같아도 언어에 따라 번역이 갈리는 문구는 부품 키를 그대로 두고 경고를 남긴다: 실행 취소 서식의 인자인 작업 이름(`AssetBrowser.Operation.*`·`GraphView.Edit.*`), 다른 문장에 끼우는 글(`AssetBrowser.Drop.Copy`), 창 제목(`AssetBrowser.DeleteFolder.Title`), 메뉴 묶음 머리글(`Gallery.Menu.SaveSection`), 도구 이름(`TerrainEditor.Tool.Delete`), 키보드 키 이름(`KeyChord.Key.Delete`). `UiFramework`에 의존하지 않는 모듈(`FontTools`의 `FontImport.Yes`·`No`)도 부품 키를 둔다. 문구 하나 때문에 UI 모듈 의존을 더하지 않는다.

### 6.2 리플렉션 메타데이터

```cpp
ROCKS_PROPERTY(Edit, Category = "Stats", DisplayName = "Max Health", Help = "Health when spawned.")
float maxHealth = 100.0f;

ROCKS_ENUM()
enum class AdditiveType : uint8 {
    None = 0,
    LocalSpace ROCKS_ENUMERATOR(DisplayName = "Local Space") = 1,
};
```

- 쓰는 사람이 따로 할 일은 없다. `DisplayName`·`Help`·`Category`는 지금처럼 영어 문자열이다([UiToolkit](../UiToolkit/07-CorePrerequisites.ko.md) 7장 언어 규칙).
- `DisplayName`·`Help`의 TextId = `DeriveGuid("Rocks.Text.Meta.v1", [TypeId, 항목 id(FieldId·FunctionId·enum 값), 종류])`. 안정 ID를 쓰므로 필드 이름을 바꿔도 번역이 남는다(UE는 경로 키 — UiToolkit 7장 52행).
- `Category`는 필드마다가 아니라 **분류 이름마다** 하나다. `|`로 나눈 계층(`Rendering|Lighting`)의 각 경로(`Rendering`, `Rendering|Lighting`)가 항목이고, TextId = `DeriveGuid("Rocks.Text.Category.v1", [경로 문자열])`. 같은 분류 이름은 모든 타입에서 한 번만 번역한다.
- 메타데이터 문구는 패턴이 아니다(노드의 패턴 마커가 꺼짐 — 4.4·5.2절). `{`가 든 도움말이 깨지지 않게 원문도 번역문도 글자 그대로다.
- 에디터 빌드에만 있다. 인스펙터·노드 그래프·enum 선택기가 표시할 때 `Text`를 만들어 쓴다. 메타데이터 조회 API가 `Text`를 돌려주는 것은 LZ5에서 리플렉션 쪽과 맞춘다.
- 수집은 `text-sync`가 리플렉션 등록부를 순회해 한다(7.3절). 생성 파일을 따로 두지 않는다. 번역 파일의 항목 키는 TextId이고, 사람이 읽는 경로는 문맥 필드다(이름을 바꿔도 항목이 유지된다 — 형식 `rocks::AdditiveType::LocalSpace DisplayName`은 7.3절 "LZ5a2d1 구현 규칙", LZ5a2d1에서 바뀜).
- `DisplayName`을 쓰지 않은 필드·타입·열거자도 기본 표시 이름(도구 이름에서 만든 `DefaultDisplayName` — EditorMetadata 1.4절)이 원문인 메타데이터 문구다. UE도 `DisplayName` 메타데이터가 없으면 `FName::NameToDisplayString` 값을 같은 namespace·키로 번역 대상 Text로 만든다(`Runtime/CoreUObject/Private/UObject/Field.cpp` 913–931행 `FField::GetDisplayNameText`). 도구 이름을 바꾸면 원문이 바뀌어 번역이 낡음이 된다(id는 그대로).

**LZ5a1 구현 규칙** (2026-12-16)

- **노드**: `Text::Metadata(id, source) -> Result<Text>`(Localization `Text.h`)는 패턴 마커가 꺼진 Localized 보통 노드다(참조 계수 — intern하지 않는다). sourceRevision은 `CodeTextSourceRevision(source)`(4.3절 — 원문이 바뀌면 낡음)다. 해석은 사슬에서 TextId로 번역을 찾아 글자 그대로 내고(서식 문법으로 읽지 않는다 — `{`가 든 도움말), 없으면 원문 글자 그대로다. 찾기·놓침 셈·낡음 셈·관찰자 알림은 서식 문구와 같다. pseudo 문맥은 원문 전체를 pseudo로 바꾼다(8.5절 — 서식이 아닌 문구와 같다). 오류: id가 0이거나 원문이 비면 InvalidArgument, `MaxTextSourceBytes` 초과 CapacityExceeded, 잘못된 UTF-8은 그 검사 오류, 할당 실패(시험 override)는 그 오류다.
- 메타데이터 Text는 저장하지 않는다: `TryGetPersistentForm`은 Unsupported(Format·숫자 이력과 같다 — Localized로 저장했다 읽으면 패턴 문구가 되어 다른 값이 된다). `Format`의 pattern으로 쓰면 계약 위반(`"Text::Format received a metadata text as its pattern"` — 4.6절 "pattern은 원문을 가진 Text"의 예외, 원문이 서식 문법을 따르지 않는다). `Format`의 Text 인자로는 쓴다. `IsIdentical`은 패턴 마커도 비교한다(같은 id·원문의 에셋 Localized와 다르다). `SourcePattern`은 원문이다. 키 보기(7.8절)는 저장 형태 대신 `ReadTextKeyPart`로 id를 읽어 `meta <TextId>` 줄로 보인다.
- **id**(Localization `Localization/MetadataTextId.h` — 수집기와 byte 배치가 같아야 하므로 한 곳에 둔다):
  - `MetadataTextId(owner, item, kind)` = `DeriveGuid("Rocks.Text.Meta.v1", [GuidBytes(owner), GuidBytes(item), [kind]])`. owner는 선언한 타입의 TypeId(상속 필드도 기반 타입 — EditorMetadata 1.3절, enum이면 enum의 TypeId), item은 필드면 FieldId, 타입·enum 자체면 빈 Guid, 열거자면 `Guid{high = 0, low = 값의 2의 보수 uint64}`다.
  - `MetadataTextKind`(uint8): TypeDisplayName 1, TypeHelp 2, FieldDisplayName 3, FieldHelp 4, EnumDisplayName 5, EnumHelp 6, EnumeratorDisplayName 7, EnumeratorHelp 8. 함수의 표시 문구는 세부 패널 버튼(ScriptRuntime 55.4절, 2026-12-27)이 쓴다: FunctionDisplayName 9, FunctionHelp 10. item은 함수 ID, owner는 버튼을 선언한 클래스다.
  - `CategoryTextId(path)` = `DeriveGuid("Rocks.Text.Category.v1", [path byte])`. path는 `|`로 이은 범주 경로 앞부분 전체다(`Rendering|Lighting`).
- **조회**(ObjectRuntime `Object/EditorDisplayText.h`): 지금 원문을 돌려주는 함수는 이름에 `Source`를 붙인다(`DefaultDisplayName`은 그대로, `FieldDisplayNameSource`·`TypeDisplayNameSource`·`TypeHelpSource`·`FieldHelpSource`·`FieldCategorySource`, 새로 `EnumDisplayNameSource`·`EnumHelpSource`·`EnumeratorDisplayNameSource`·`EnumeratorHelpSource` — 수집기와 검색이 원문을 쓴다. Text 함수는 원문을 인라인 버퍼(256 byte, 넘치면 모듈의 정적 allocator)에 지어 `Text::Metadata`에 넘긴다). 번역 Text를 돌려주는 함수를 더한다: `FieldDisplayName(declaring, field)`·`FieldHelp(declaring, field)`·`TypeDisplayName(schema)`·`TypeHelp(schema)`·`EnumDisplayName(schema)`·`EnumHelp(schema)`·`EnumeratorDisplayName(schema, index)`·`EnumeratorHelp(schema, index)`·`EditorButtonDisplayName(declaring, button)`·`EditorButtonHelp(declaring, button)`·`CategoryText(path)` — 모두 `Result<Text>`다. 원문이 빈 도움말은 빈 Text(성공)다. `CategoryText`의 원문은 경로의 끝 조각이다(`Rendering|Lighting` → `Lighting`). declaring은 필드를 가진 가장 먼 조상이고 찾는 일은 호출자가 한다(Inspector는 조상 lease를 이미 쥔다 — 파생 타입의 필드 테이블에도 상속 필드가 있어 함수가 가릴 수 없다). 오류: declaring의 필드 테이블에 field.id가 없으면 InvalidArgument, 열거자 색인 범위 밖 InvalidArgument, 빈 경로·빈 조각(`A||B`, 앞뒤 `|`)·잘못된 UTF-8(앞 조각도 id 입력이라 경로 전체를 본다) InvalidArgument, 그리고 `Text::Metadata`·`DefaultDisplayName`의 오류다. enum 표시 이름의 기본값은 enum 이름의 `DefaultDisplayName`이다(도구 이름이 없다).
- 표시하는 곳(Inspector·PropertyGrid·enum 콤보·배치 목록·설정 화면)을 Text로 바꾸는 것은 LZ5a3이다. LZ5a1은 원문 함수 이름만 바꿔 쓰는 곳을 그대로 둔다.

**LZ5a3 구현 규칙** (2026-12-16 — 메타데이터 표시 연결. 원문 함수 `…Source`는 수집기·원문 검색·식별 용도로만 남는다)

- **나눔**: LZ5a3a PropertyGrid(ToolElements — UI 세션 모듈), LZ5a3b Inspector(Strata 세션 모듈), LZ5a3c 배치 목록·설정 화면(LevelEditor·SettingsEditor — Strata), LZ5a3d 허용 목록 정리와 pseudo 언어 스냅샷 확인. 각 단계 전에 그 모듈 소유 세션에 알리고 겹치는 작업이 없을 때 고친다.
- **LZ5a3a PropertyGrid**: `PropertyGridItem::displayName`·`toolTip`은 `Text`(값 — 참조 계수라 복사가 싸다, 원본이 Describe 때 채운다)다. 행 이름 label·범주 행·툴팁은 그 Text를 그대로 쓴다(지금 `Text::FromValue`로 감싸던 것을 없앤다 — 언어를 바꾸면 label이 다시 해석한다). 검색(이름 단어 일치)·"Copy Display Name"·접근성 이름은 행 label과 같은 언어 문맥으로 해석한 글자다(UE `SDetailsView`의 검색도 표시 이름 Text의 지금 글자 — 번역한 이름으로 찾는다). 검색은 내부 이름(`internalName` — 영어 도구 이름)도 계속 본다(번역 화면에서도 영어 이름으로 찾게). `internalName`·`valueText`·`filterText`·`persistId`는 문자열 그대로다(식별자·값). `toolTipNote`는 그대로 `const Text*`다. 빈 Text 툴팁은 툴팁 없음이다(지금 빈 문자열 규칙).
  - 구현(2026-12-16): `Text`는 복사가 지워져 있으므로(이동·`Clone`) 두 필드는 복사 가능한 감싸개 `PropertyGridText`(필드 `text` — 복사는 `Clone`, `Text`·`TextLiteral`에서 암묵 변환이라 `out.displayName = Loc(...)`로 쓴다)다. 격자가 항목을 값으로 복사하기 때문이다. 접근성 이름은 행이 쥔 `Text` 자체다(질의 때 그 창 언어로 풀린다 — 언어가 바뀌어도 행을 다시 짓지 않는다). 검색·이름 복사는 격자가 붙은 호스트의 `TextContext`(붙지 않았으면 원문 문맥)로 풀고, 풀지 못하면 경고를 남긴다(검색은 이름 없이 나머지 글자로 찾고 거르기 한 번에 경고 하나, 복사는 클립보드를 건드리지 않는다). 원본이 이름을 비운 항목(기본 `PropertyGridText` — 무효 Text)은 빈 이름 행이다(격자 label이 빈 글자로 묶는다 — label은 무효 Text를 받지 않는다). 검색 중 언어가 바뀌면 격자가 다음 프레임 시작에 다시 거른다(맞음이 번역 이름이라 옛 언어 결과가 남지 않게 — 배치 순회 안이라 `DeferFrameAction`, UiToolkit 22.6절). 범주 행도 속성 행처럼 언어가 바뀐 뒤 이름을 먼저 풀고 검색 강조를 다시 건다. LZ5a3b 전까지 Inspector는 노드의 표시 이름·도움말 문자열을 빌드 때 `Text::FromValue`로 한 번 감싸 쥔다(행 Describe마다 만들지 않는다 — 빈 이름도 빈 FromValue, 빈 도움말은 툴팁 없음, 할당 실패는 빌드 실패 OutOfMemory). UiDemo 견본(세부 패널은 `Loc` — `UiDemo.EditorParts.Details.*`, 예산 견본은 측정 데이터라 `FromValue`를 초기화 때 한 번, 설정 견본의 고정 테이블은 LZ5a3c 설정 화면 연결 전까지 임시로 `FromValue`). 허용 목록에서 두 필드 항목을 지운다(LZ5a3d가 나머지를 정리한다).
- **LZ5a3b Inspector**: 필드 행 이름·툴팁은 `FieldDisplayName(declaring, field)`·`FieldHelp`, 타입 헤더·struct 행 이름은 `TypeDisplayName`, 범주 행은 `CategoryText(경로)`, enum 콤보 항목은 `EnumeratorDisplayName`·툴팁 `EnumeratorHelp`(Hidden 열거자는 지금처럼 고르지 못한다)다. 공개 `FieldHandle`의 `displayName`은 `Text`다. 레이아웃 사용자 정의(`InspectorLayoutBuilder`)의 범주·필드 이름 인자는 식별자(범주 경로·도구 이름)라 문자열 그대로다(허용 목록 사유를 "identifier"로 고친다 — LZ5a3d). 정렬은 지금처럼 schema 순·범주 우선순위다(번역 글자로 정렬하지 않는다 — 언어마다 순서가 바뀌지 않게).
  - 나눔(2026-12-16): LZ5a3b1 짓기 행(필드·범주·묶음·객체 구획·원소·남은 원소 수 행), LZ5a3b2 값 편집기와 헤더(enum 콤보 항목·툴팁, 형 고르기 후보 `InspectorTypeChoice::displayName`, 이름 칸의 타입 이름 — "`FieldHandle`의 `displayName`"은 이 후보의 것이다).
  - LZ5a3b1 구현 규칙: 짓기(`InspectorBuilder`)가 마디를 만들 때 격자용 `nameText`·`toolTipText`를 함께 만든다(Describe마다 만들지 않는다 — LZ5a3a의 `FromValue` 다리를 없앤다). 필드 행은 `FieldDisplayName(declaring, field)`·`FieldHelp(declaring, field)`이고 declaring은 그 필드를 가진 가장 먼 조상이다(클래스는 짓기가 쥔 조상 lease, struct 멤버는 struct 기반 사슬을 열어 찾는다 — 수집기 `GatherMetadataTexts`가 id를 짓는 타입과 같다). 범주 행은 `CategoryText(맨 위 조각)`, 묶음 행은 `CategoryText(그 묶음까지의 경로)`다. 범주가 없는 필드의 범주 행(선언 타입 표시 이름 범주)은 `TypeDisplayName(선언 타입)`이다(그 이름은 범주 문구가 아니라 타입 문구로 수집된다 — 같은 맨 위 범주에 명시 범주 필드가 먼저 오면 그 행은 `CategoryText`다, 먼저 지은 쪽). 객체 구획 행 이름은 레이아웃이 준 `TextLiteral`(`InspectorSectionRow::name` — 예 `Inspector.Transform.Location`)의 Text다. 원소 행(번호)·Map 원소(키 글자)는 값이라 `Text::FromValue`이고 툴팁은 컨테이너 필드의 도움말 Text 복제다(UE 배열 원소와 같다). 남은 원소 수 행은 `Loc("Inspector.Rows.MoreElements", "{Count, plural, one {# more element} other {# more elements}}")` 서식이다. 마디의 원문 이름 글자(`displayName`)는 남는다: 묶음 찾기(경로 조각 비교)·persistId·편집 Transaction 제목("Edit {이름}" — Transaction 제목은 문자열이다, 제목 Text화는 편집 기록이 Text를 받을 때의 후속)이 원문을 쓴다. 마디의 원문 툴팁 뷰는 없앤다. Text를 만들지 못하면(메타데이터 Text 오류·할당 실패) 짓기가 그 오류로 실패하고 테이블을 비운다(지금 원문 이름 실패와 같다). 객체 구획만 있는 범주(레이아웃이 정한 맨 위 범주 이름 — 예 `Transform`)도 `CategoryText`라 리플렉션 범주와 같은 경로일 때만 수집된다(레이아웃 범주 이름의 수집은 LZ5a3d에서 허용 목록 사유와 함께 정리한다). 모든 마디는 만들 때 이름 Text를 받는다 — 빠진 마디는 짓기 코드 잘못이라 Error 로그와 짓기 실패다(원문으로 대신하지 않는다).
  - LZ5a3b2 구현 규칙(2026-12-16): enum 콤보 항목 표시 문구는 `EnumeratorDisplayName(schema, 색인)`이다(선택지 목록 `InspectorEnumOptions`가 열거자마다 Text를 쥐고 콤보 `labelFor`가 그 복제를 낸다 — 창 언어로 풀린다). 선택지 값 글자(콤보 options·검색 값 글자 `valueText`·EnableIf 대조)는 지금처럼 원문 표시 이름이다(값 글자는 식별 용도 — LZ5a3a `valueText` 규칙). 형 고르기 후보 `InspectorTypeChoice::displayName`은 `Text`(`TypeDisplayName`)이고 allocator 생성자를 없앤다(Text만 쥔다 — 이동만). 정렬은 보이는 이름의 화면 언어 순, 같으면 TypeId 순이다(5.11절 `SortByShownText` — LZ13c 전에는 원문 byte 순이었다). 형 콤보는 선택지 값으로 원문을, 표시 문구로 그 Text를 쓴다(0번 "None"은 지금처럼 `Loc`). 이름 칸의 대상 이름 `InspectorSource::TargetName`은 `Result<Text>`다: Actor label은 값(`FromValue`), 빈 label·Actor가 아닌 대상은 `TypeDisplayName`. 열거자 도움말 툴팁(`EnumeratorHelp`)은 LZ5a3b3이다 — `TextComboBox`에 항목 툴팁 콜백이 없다(UE `SEnumComboBox`는 항목마다 ToolTip 메타를 보인다, UiFramework는 UI 세션 모듈이라 요청한다). 허용 목록에서 `InspectorTypeChoice` `displayName` 항목을 지운다. 객체 참조 후보 `InspectorObjectChoice::displayName`(Actor label·`{Actor}.{Component 형}` 조합)은 값 글자라 문자열 그대로다(사유 정리는 LZ5a3d).
  - LZ5a3b3 구현 규칙(2026-12-16): UI 세션이 `TextComboBox::Args::toolTipFor`(UiToolkit 31.7절 개정 3 — 펼침 목록 행마다 그 Text 툴팁, 헤더에는 고른 선택지의 Text, 빈 Text는 툴팁 없음)를 더했다(e9a0e9a2a). enum 콤보는 `toolTipFor`로 열거자 도움말 `EnumeratorHelp(schema, 열거자 색인)`을 단다(UE `SEnumComboBox`가 항목 ToolTip 메타를 보이는 것과 같다). 선택지 목록 `InspectorEnumOptions`가 표시 문구 곁에 도움말 Text 배열(`helps` — 같은 색인, Hidden 열거자는 빠진다)을 쥔다. 도움말이 없는 열거자는 빈 Text라 툴팁이 없다. 도움말 Text를 만들지 못하면(메타데이터 Text 오류·할당 실패) 선택지 목록 짓기가 그 오류로 실패한다(표시 문구와 같다).
- **LZ5a3c**: 배치 목록 항목 이름·도움말은 `TypeDisplayName`·`TypeHelp`, 설정 화면 절 이름·설명도 같다. 배치 목록 검색은 PropertyGrid 검색과 같은 규칙(번역 글자와 도구 이름)이다.
  - LZ5a3c 구현 규칙(2026-12-16): 배치 목록 항목 `PlacementItem`의 `displayName`·`help`는 `Text`(`TypeDisplayName`·`TypeHelp` — 도움말이 없으면 빈 Text)다. `typeName`(도구 이름 — 배치 label 바탕·Recent 설정)은 문자열 그대로다. 정렬은 보이는 이름의 화면 언어 순, 같으면 TypeId 순이다(5.11절 `SortByShownText`). 메뉴 항목 글은 이름 Text 복제, 툴팁은 꺼진 이유(`Loc`)가 먼저이고 켜졌으면 도움말 Text, 도움말이 비면 이름 Text다(지금 규칙 그대로). 배치 목록 검색은 Place Actors 패널(RocksStrata 36장 PA5)이 만들 때 이 규칙을 따른다: 패널이 붙은 호스트의 `TextContext`로 이름 Text를 풀어 그 글자와 도구 이름(`typeName`)에서 찾는다(지금은 검색하는 화면이 없다). 설정 화면은 UE `UDeveloperSettings::GetSectionText`·`GetSectionDescription`(클래스 `GetDisplayNameText`·`GetToolTipText`)과 같다: 절 이름은 덮어쓰기가 없으면 `TypeDisplayName`, 설명은 `TypeHelp`다. 지금의 "표시 이름이 없으면 섹션 이름을 낱말로 나눈다"(RocksStrata 31장 세부 1)는 번역할 문구 id가 없으므로 없앤다 — 표시 이름이 없던 엔진 설정 struct 8개(`AiSettings`·`CollisionSettings`·`NavigationSettings`·`PhysicsSettings`·`CinematicCameraSettings`·`AvoidanceSettings`·`DeviceProfileSettings`·`TracePresetSettings`)에 지금 보이던 글자를 `DisplayName`으로 단다(UE도 설정 클래스에 meta `DisplayName`을 단다 — 예 `UPhysicsSettings` "Physics"). 형식 등록부에 없는 절(available 거짓 — 타입 schema가 없다)은 메타데이터 Text를 만들 수 없으므로 섹션 이름 낱말 나눔을 값(`FromValue`)으로 보인다(안내 글이 함께 뜨는 고장 상태다). 덮어쓰기 `SettingsSectionDesc`의 `displayName`·`description`은 `Text`다(UE `ISettingsModule::RegisterSettings`의 `FText` — 등록부가 `Clone`으로 쥔다, 등록하는 모듈이 `Loc`으로 준다). 범주(`category`)는 지금처럼 묶음 키 문자열이다(UE `FName CategoryName`) — 기본 범주 셋(Engine·Game·General)의 글은 지금처럼 `Loc`, 그 밖의 키(플러그인 branch·덮어쓴 범주)는 값(`FromValue`)이다(범주 표시 글 등록 — UE `ISettingsContainer::DescribeCategory` — 은 범주를 덮어쓰는 모듈이 생길 때의 후속). 같은 범주 안 절 순서는 보이는 이름의 화면 언어 순이다. 설정 화면은 절 이름·설명 Text의 복제를 쥐고(`FromValue` 다리를 없앤다), 창 언어로 풀린다. UE도 배치 목록(`PlacementModeModule.cpp` 965–966행)과 설정 절(`SSettingsEditorCategoryTree.cpp` 129–147행·`SSettingsEditor.cpp` 671–673행)을 현지화된 표시 Text의 `CompareTo`로 정렬한다. 순서는 목록을 만들 때의 언어로 정한다. 화면 언어를 바꾸면 다음에 만들 때 새 순서가 된다(UE와 같다).
- **LZ5a3d**: LZ2d6 기준선 허용 항목 가운데 LZ5a3a–c에서 Text가 된 자리를 지우고, 식별자인 자리는 사유를 바꾼다. pseudo 언어(`en-XA`)로 Inspector·배치 목록·설정 화면 스냅샷을 찍어 메타데이터 문구가 모두 pseudo로 보이는지 확인한다(번역 안 된 자리 찾기 — 8.5절).
  - LZ5a3d 구현 규칙(2026-12-16):
    - **레이아웃 범주 표시 이름.** `InspectorLayoutBuilder::EditCategory(name, priority, displayName = Text())`다(UE `IDetailLayoutBuilder::EditCategory(CategoryName, NewLocalizedDisplayName, CategoryType)`). 비지 않은 `displayName`이 그 맨 위 범주 행 이름이다(비지 않은 표시 이름을 준 마지막 기록이 이긴다 — 파생 배치가 부모 뒤에 불린다, 우선순위와 같다). 주지 않으면 지금 규칙(`CategoryText`·범주 없는 필드는 `TypeDisplayName`)이다. 리플렉션 필드가 없는 레이아웃 범주는 `CategoryText`가 수집되지 않아 번역할 수 없으므로 그 범주를 여는 배치는 표시 이름을 준다: Actor Transform 구획은 `Loc("Inspector.Category.Transform", "Transform")`(UE `FActorDetails`의 `LOCTEXT("TransformCommonCategory", "Transform")`과 같은 자리). `name`은 범주 경로 식별자 그대로다. UE와 다른 점: UE `FDetailCategoryImpl::SetDisplayName`은 부를 때마다 새로 정해 빈 이름으로 다시 부르면 `GetCategoryText`로 돌아가지만, Rocks는 빈 이름을 "이름 없음"으로 보고 앞 이름을 지우지 않는다(우선순위만 바꾸는 파생 배치가 부모 이름을 지우지 않게). 실패한 배치 함수의 표시 이름은 다른 기록과 함께 버린다.
    - **허용 목록.** 기준선(LZ2d6) 항목 가운데 Inspector·PropertyGrid·`FieldHandle` 자리의 사유를 바꾼다: 범주 경로·필드 도구 이름·멤버 이름 인자는 식별자, 배치·값 편집기 등록의 owner는 모듈 식별자, 자산·객체 후보 이름(`InspectorAssetChoice`·`InspectorObjectChoice::displayName`)은 값 글자(UE 자산·객체 고르기도 자산 이름·Actor label을 그대로 보인다). 다만 객체 후보의 빈 label 대신 이름과 Component 후보 `{label}.{Component 타입 표시 이름}`은 타입 표시 이름 원문(`TypeDisplayNameSource`)을 문자열에 굳힌 것이라 번역되지 않는다 — 이름 칸 `InspectorSource::TargetName`(LZ5a3b2, `TypeDisplayName` Text)과 어긋나며 후속 후보다(UE는 Component를 객체 이름 값으로 보인다). `FieldHandle::MakeName` 글자는 Name 값, 검색 글자(`PropertyGrid::SearchText`·`SetSearchText`)는 사용자 입력, `PropertyGridItem::valueText`는 값 글자(LZ5a3a 규칙), `filterText`는 사용자 정의 행 검색 낱말로 아직 채우는 쪽이 없다(UE `FDetailWidgetRow::FilterString`은 FText — 사용자 정의 행이 채울 때 다시 본다), `internalName`은 도구 이름 식별자다. 배치 목록·설정 화면 자리는 기준선 항목이 없다(공개 헤더가 아니거나 LZ5a3c에서 Text가 됐다).
    - **pseudo 확인은 시험으로 한다.** Strata `--snapshot`은 레벨 없는 셸 한 장만 찍어 Inspector·배치 목록·설정 화면이 나오지 않는다. 그래서 pseudo 문맥(`pseudo`)으로 Inspector 행(범주·묶음·필드·구획·struct 멤버·컨테이너 헤더 — 원소 행은 값이라 뺀다)의 이름 Text, 배치 목록 항목 이름·도움말, 설정 절 이름·설명을 풀어 모두 pseudo 꼴(`[`로 시작)인지 단언한다 — 원문 그대로 보이는 자리(값 다리 `FromValue`·문자열)를 찾는 확인이다. Inspector는 행 종류(범주·묶음·필드·컨테이너 헤더)와 도움말 툴팁을 실제로 거쳤는지 종류마다 센다. 한계: 수집되지 않은 키의 Localized Text(예: 레이아웃 전용 범주의 `CategoryText`)도 pseudo 꼴로 보이므로 그 회귀는 독일어 번역 시험이 막는다. 셸은 `--snapshot --culture=pseudo`로 한 장 찍어 직접 본다.
    - **범위 밖 후속 후보.** GraphView enum 핀 콤보(`GraphPinEnumEntry::name` — 표시 이름·도움말 Text, NodeGraph 세션 모듈).

### 6.3 Sparks 스크립트

```sparks
func UpdateHud(hp: int, maxHp: int, coins: int, killer: Text) {
    hpLabel.SetText(Loc("Hud.Hp", "HP {Current}/{Max}", Current: hp, Max: maxHp))
    coinLabel.SetText(Loc("Hud.Coins", "{Count, plural, one {# coin} other {# coins}}", Count: coins))
    deathLabel.SetText(Loc("Hud.KilledBy", "Killed by {Killer}", Killer: killer))
    okButton.SetText(Loc("Hud.Ok", "OK", Note: "Pause menu button.", MaxChars: 8))
}
```

- C++과 같은 규칙이다: 키 필수, 원문 리터럴, 서식 문법(5.2절). 인자는 Sparks의 이름 있는 인자(PascalCase 라벨 — SparksLanguage 3.1절)이고 원문의 `{Current}`와 글자 그대로 같아야 한다.
- 번역자용 정보는 예약 라벨 `Note:`·`MaxChars:`다. 이 둘은 서식 인자 이름으로 쓸 수 없다.
- 인자가 이름 있는 문법이므로 Sparks 컴파일러는 원문의 인자 이름·형식(숫자·Text)과 넘긴 인자를 **컴파일 때** 대조한다. 틀리면 컴파일 오류다(C++보다 한 단계 빠르다).
- 지금 문법([Sparks 언어](../SparksLanguage/03-Grammar/03.05-ValidatedLiterals.ko.md) 3.5절)의 `Loc("Hud.Hp", Current: hp)` — 키만 받고 원문은 catalog에서 찾는 꼴 — 을 이 꼴로 바꾼다(LD6). SE-G3의 "컴파일러용 catalog 사전 내보내기"는 필요 없어진다(원문이 코드에 있다).
- 컴파일러는 `Loc`의 키·원문을 상수로 내고, 스크립트 모듈을 읽을 때 런타임이 그 상수마다 보통 노드(코드 문구·패턴 마커, 참조 계수)를 만들어 모듈의 상수 테이블이 쥔다. intern하지 않는다(reload마다 쌓이지 않게 — 4.4절). Text는 상수 풀의 byte를 가리키지 않으므로, 스크립트를 다시 읽거나 내려도 다른 곳이 쥔 Text는 유효하고 마지막 참조가 사라질 때 노드가 해제된다.
- 수집은 SparksCompiler의 구문 수집 API `CollectLocCalls`로 한다(LZ6 — 7.3절 "LZ6 구현 규칙"). `Loc`은 예약 이름(S0307)이라 스크립트가 다시 선언할 수 없으므로 구문만 읽어도 문구를 빠뜨리지 않는다. 예외로 C++ 기반 클래스가 `Loc`이라는 멤버를 스크립트에 노출하면 파생 클래스 안의 `Loc(...)`은 그 멤버인데도 문구로 모인다(지금 그런 클래스는 없다. 막는 것은 binding schema 검사의 몫이다 — Sparks 세션 후속 후보). 전체 컴파일의 목록 `Compilation::LocTextAt`은 쓰지 않는다: 엔진·게임의 binding schema(빌드 출력)가 있어야 하고, 진단이 있는 `Loc`은 목록에서 빠져 그 번역이 없어진 키로 다뤄질 수 있다.
- 구현은 Sparks 세션이 ScriptRuntime 23절(EI5b)로 한다: 컴파일러 꼴·대조(EI5b1), VM Text 버퍼(EI5b2), 패턴 노드 `Text::ScriptCode`·키 조회 `Text::FindCodeText`(4.9절, EI5b3a), 공급자·엔진 경계(EI5b3b–). `text-sync`의 연결은 LZ6에서 현지화 세션이 한다.
- 별도 문구 테이블 에셋(UE StringTable — STR 109–137행)은 두지 않는다.

### 6.4 에셋의 Text 필드

```cpp
ROCKS_STRUCT()
struct ItemDefinition {
    ROCKS_PROPERTY(Edit, Category = "Display")
    Text displayName = Loc("Item.DefaultName", "Unnamed Item");

    ROCKS_PROPERTY(Edit, Category = "Display")
    Text description;
};
```

**값의 세 종류**

| 종류 | 어떻게 생기나 | 영속 형태 | 번역 |
|---|---|---|---|
| 코드 문구 | 필드 기본값이 `Loc`, 또는 에디터에서 "코드 문구 고르기"로 고름(목록은 원문 언어 JSON5 — 7.1절) | CodeLiteral(키 참조 — 4.9절) | 코드 문구의 원문·번역을 그대로. 에셋 수집·재발급 대상 아님 |
| 에셋 문구 | 에디터에서 입력 | Localized(무작위 Guid) | 에셋 문구 파일(7.1절) |
| 번역 안 함 | 에디터에서 "번역하지 않음" 선택 | Invariant | 없음 |

**에셋 문구의 id**

- **발급**: 인스펙터의 Text 편집기가 값을 처음 확정할 때 무작위 Guid를 발급한다. sourceRevision은 4.3절과 같은 원문 파생 값이다.
- **원문 편집**: 원문을 고쳐도 id는 그대로다(번역은 낡음 표시). 단 같은 에셋 안에 같은 id를 가진 다른 자리가 있으면(같은 에셋 안 복사로 생김) 고친 자리가 새 id를 받는다. 한 id에 원문 하나라는 규칙을 지키기 위해서다.
- **재발급**: 에셋 복제(Duplicate·Save As), 다른 에셋으로 붙여 넣기, 다른 에셋의 Text 값 복사에서 새 Guid를 받는다. 복제본 번역이 원본과 엮이지 않게 하려는 것이다(UE가 패키지 namespace가 어긋나면 키를 다시 받는 것 — 1.4절 — 과 같은 효과). 클립보드는 출처 에셋 id를 함께 적고, 붙여 넣는 곳의 에셋 id와 다르면 재발급한다.
- **재발급하지 않는 경우**: 같은 에셋 안 복사(같은 문구), Tryout을 위한 월드 복제, 실행 중 spawn·복제, undo·redo(값 그대로 되돌림). UE도 PIE 복제에서는 발급하지 않는다(`Runtime/Core/Private/Internationalization/TextHistory.cpp` 870행).
- **Prefab**: 인스턴스는 원형의 Text를 그대로 물려받는다(같은 id). 인스턴스에서 덮어쓰면 그 인스턴스 값이 새 id를 받는다.
- **외부 데이터에서 다시 임포트하는 에셋**(CSV·JSON에서 만드는 테이블 에셋의 행 등): 임포트마다 무작위 id를 받으면 번역을 잃는다. 이 경우 id = `DeriveGuid("Rocks.Text.Imported.v1", [에셋 id, 행 키, 필드 경로])`로 결정적으로 만든다. 어느 임포터가 이 규칙을 쓰는지는 그 임포터 설계가 정한다.
- **검사**: 서로 다른 에셋에 같은 id가 있으면 원문이 같아도 오류다(탐색기·git으로 파일을 복사한 경우). `text-check`가 보고한다. `RocksCommandlet text-fix-ids`는 결정적으로 고른다: 같은 id를 가진 에셋을 경로 순으로 늘어놓고 첫 에셋은 그대로, 나머지에 새 id를 준다. 기본은 미리보기(바꿀 목록만 출력)이고 `--apply`로 저장한다. 다른 쪽을 남겨야 하면 `--keep=<경로>`로 사람이 고른다. 새 id는 복제와 같은 파생 `DeriveDuplicatedTextId`(바뀌는 에셋 id, 옛 id)다(7.3절 "LZ5c3e2a 구현 규칙").
- **입력 검사**: 에셋 문구의 원문은 패턴이므로 인스펙터가 확정할 때 서식 문법을 검사한다(5.2절).
- **원문 편집 잠금**: 인스펙터의 Text 편집기는 언제나 원문을 편집한다. 에디터 UI 언어나 게임 미리보기 언어(8.4절)가 원문 언어가 아니어도 편집 칸은 원문이고, 현재 언어의 번역은 옆에 읽기 전용으로 보인다. 번역이 원문으로 저장되는 실수를 막는다(UE도 미리보기 중 편집을 잠근다 — TLM 296–298행 주석).
- 지금 [리플렉션 확장](../ReflectionExtensions.ko.md) 20절의 열린 문제(TextId 정체성: 복제 때 유지·재발급, 누가 발급하는가)를 이것으로 닫는다.
- UI 위젯 에셋(WidgetAsset)의 버튼·레이블 문구도 Text 속성이므로 같은 규칙이다.

**LZ5c1 구현 규칙** (2026-12-16 — 인스펙터 Text 편집기. 몫: 값 계산·id 발급은 편집 명령(EditorBackend — Strata 18장), 화면은 Inspector 값 칸(Strata 29장 STD112 테이블의 Text 행), 코드 문구 목록은 Localization. Strata 세션과 맞춘 뒤 구현한다)

- **UE 대응**: `STextPropertyEditableTextBox`(`Editor/EditorWidgets/Private/STextPropertyEditableTextBox.cpp`). 칸은 원문을 편집하고(707–790행), 옆 고급 단추 메뉴에 "Localize" 체크(799–800행 — 끄면 culture invariant), String Table 고르기(49–130행 — 테이블·키 콤보, Unlink 단추), 식별(Package·Namespace·Key)이 있다. 확정(1146–1231행)은 빈 글자면 빈 Text, invariant는 invariant로 두고(첫 편집이 기본값이면 예외), 나머지는 안정 키(`GetStableTextId` — 같은 패키지에서 다른 문구가 같은 식별을 쓰면 새 키, 1421행 메시지)로 `ChangeKey`한다. 외부 String Table 참조는 원문을 편집할 수 없다(963–990행). 툴팁에 식별·원문·지금 표시가 있다(1013–1083행).
- **값 세 종류와 칸의 모양**(6.4절 테이블):
  - 에셋 문구(Localized)·번역 안 함(Invariant): 칸이 원문을 편집한다.
  - 코드 문구(CodeLiteral): 칸은 원문을 읽기 전용으로 보인다(키가 원문의 주인 — UE 외부 String Table 참조와 같다). 메뉴의 "Unlink"가 같은 원문의 에셋 문구(새 id)로 바꾼다.
  - 다른 값(Format·숫자 이력 — 고칠 원문 하나가 없는 값)은 읽기 전용 칸이다(지금 읽기 전용 행과 같다).
  - 대상마다 원문이 다르면 빈 칸 + 힌트 "Multiple Values"(지금 글자 상자와 같다 — UE `GetTextValue` 1098–1125행은 원문 글자를 대소문자 구분으로 비교한다). 원문이 같고 값(id·형태)만 다르면 칸은 그 원문이고, 메뉴·툴팁의 식별·표시 줄이 "Multiple Values"다. 종류가 섞이면 칸은 편집할 수 있고(대상 가운데 코드 문구나 다른 값이 하나라도 있으면 읽기 전용 — UE 963–990행) 메뉴의 "Localize" 체크는 미정 상태다.
- **편집 명령**(EditorBackend `EditCommands::SetText(header, targets, path, Span<const TextEditRequest> requests, title = {})`, 요청 형식은 `CommandTypes.h`): `TextEditRequest{TextEditForm form; StringView source; StringView key;}` — `form`은 `Asset`·`Invariant`·`Code`다. `requests`는 하나(모든 대상)거나 대상마다 하나다(형태가 섞인 선택을 한 기록으로 고치려고). 그 밖의 수는 InvalidValue 거부(원인 InvalidArgument, 대상 번호 없음)다. 18.6절 1–8단계(필드 몫 — 값이 Text 필드·원소인지 포함)를 본 뒤 요청을 모두 검사하고(대상별 요청의 거부는 그 대상 번호, 공유 요청은 번호 없음), 한 범위(비면 "Set Text") 안에서 대상마다 값을 정해 쓴다. 지금 값과 같은 대상은 쓰지 않고, 모든 대상이 이미 그 값이면 기록 없이 Success다(SetProperty와 같다).
  - `Asset`: `source`가 비면 빈 Text(UE `FText::GetEmpty`). 아니면 서식 문법을 확정 전에 검사한다(`ValidateTextPattern` — 5.2절, 틀리면 InvalidValue 거부·아무것도 쓰지 않음, 원인 오류 InvalidArgument). 원문 한도는 에셋 문구 만들기 한도(`TextCreateLimits::maxSourceBytes` 1 MiB — 넘으면 CapacityExceeded)다. 대상마다 id: 지금 값이 에셋 문구이고 같은 패키지(대상의 outermost 객체와 `CollectInners`로 모은 그 안 객체 — 같은 에셋)에서 그 id를 쓰는 Text 자리가 모두 이번 명령이 고쳐 쓰는(`Keep`이 아닌) 대상 자리이며 같은 패키지의 앞 대상이 그 id를 두지 않았으면 그 id를 둔다(`Keep` 대상이 같은 id를 쥐면 그 자리는 남으므로 새 id). 패키지는 한 번씩만 훑어 필요한 id를 함께 센다(원문만 바뀌어 번역은 낡음이 된다 — 6.4절 "원문 편집"). 아니면 `TryNewGuid`로 새 id다(처음 확정·Invariant·코드 문구에서 바꿈·같은 에셋 안 복사본·여러 대상이 같은 id). sourceRevision은 `CodeTextSourceRevision(source)`(4.3절 — 원문 파생)이다. 다른 자리 찾기는 패키지 객체마다 `reflection_text::VisitValues`(Text 값의 id 비교)다.
  - `Invariant`: `Text::FromValue(source)`(서식 검사 없음 — UE `AsCultureInvariant`도 검사하지 않는다). 빈 `source`는 빈 Text다.
  - `Code`: `Text::FindCodeText(key)`(지금 원문 — 코드 문구 등록부). 없는 키는 InvalidValue 거부(원인 NotFound). `source`는 보지 않는다.
  - `Keep`: 그 대상을 쓰지 않는다(대상별 요청에서 형태가 맞는 대상만 바꾸는 동작 — Localize·Unlink). 지금 값이 Text인지는 다른 형태와 같이 본다.
  - 형태 유지(UE 1150–1186행): 칸의 확정은 원문이 이미 입력한 글자인 대상에는 `Keep`(UE 1175–1179행 — 같은 글자면 그 대상의 Text를 새로 만들지 않는다, 같은 id를 함께 쥔 복사본도 새 id를 받지 않는다), 지금 값이 Invariant인 대상에는 `Invariant`로, 나머지에는 `Asset`으로 보낸다(대상마다 형태가 다르면 대상별 요청으로 — 명령 하나). 기본값에서 처음 편집할 때 invariant를 푸는 UE 예외는 두지 않는다(Rocks 기본값 Invariant는 코드가 정한 것이다).
  - 코드 문구 대상의 칸 확정은 없다(읽기 전용 칸).
- **고급 메뉴**(값 칸 뒤 작은 아이콘 단추 — 화살표 없는 메뉴 단추 `InspectorTextOptions`, SimpleButton 모양, UE `SComboButton`): 위에서부터. 동작·상태는 `InspectorTextMenu`(위젯 없이 부를 수 있다 — 시험)이고, 대상마다 지금 형태를 보고 대상별 요청을 만든다(바꿀 것이 없는 대상은 `Keep`).
  - "Localize" 체크: 켜면 Invariant 대상을 `Asset`으로(같은 원문, 새 id), 끄면 에셋·코드 문구 대상을 `Invariant`로(지금 원문 — UE 1563–1611행). 코드 문구 대상을 끄는 것도 같다. 빈 값은 형태가 없는 빈 Text 하나라(빈 원문의 `Invariant`도 빈 Text다) 끄기가 그 대상을 두고 체크는 켜진 채다(UE는 빈 culture invariant Text가 따로 있다 — Rocks는 빈 값을 번역 대상으로만 본다).
  - "Code Text": 코드 문구 고르기 — 검색 콤보(`SearchableComboBox`, 키 byte 순, 항목은 키 — UE String Table 키 콤보처럼 원문은 고른 뒤 읽기 전용 줄에 보인다). 모든 대상이 같은 코드 문구면 그 키가 골라져 있다. 고르면 모든 대상을 `Code`로 하고 메뉴를 닫는다. 고름은 UE `SComboBox::OnSelectionChanged_Internal`과 같이 탐색(`SelectionCause::Navigation`)만 넘긴다 — 열린 목록의 누름·Enter, 검색 상자 Enter, 닫힌 콤보의 화살표(UE `SetSelectedItem`도 확정한다)는 고름이다. 읽기 전용 행·저장할 수 없는 값이 있으면 끈다. 목록은 코드 문구 등록부의 사본이다(아래). 비어 있으면 "No code texts available"(UE 171행).
  - "Unlink": 코드 문구 대상이 있을 때만 켠다. 그 대상을 같은 원문의 `Asset`(새 id)으로.
  - 읽기 전용 줄("Inline Text" 묶음 — UE 같은 이름): 식별(코드 문구는 `Key <키>`, 에셋 문구는 `Id <Guid 정규 글자>`, Invariant는 `Not localized`, 빈 값은 줄 없음), "Source" 원문, "Shown" 값 Text 자체(보이는 창의 언어로 풀린다 — 에디터 UI 언어, 8.4절 미리보기 언어가 켜져 있으면 그 언어. 번역이 없으면 원문이 보인다). 여러 대상이 다르면 "Multiple Values".
  - 모든 메뉴 동작은 명령 하나(한 undo)다. 칸 확정과 메뉴 동작은 대상 값을 먼저 다시 읽고(`Reload` — 확정 뒤 초점이 남은 칸은 원본의 다시 보이기 `SyncCells`가 넘기므로 낡은 값으로 정하지 않는다), 명령 뒤에도 다시 읽어 칸(상자 글자·오류·툴팁·단추 아이콘)을 곧바로 맞춘다(`InspectorTextMenu::SetOnChanged` — 칸은 약하게 묶는다). 메뉴를 열 때도 다시 읽는다. 명령 거부·실패·다시 읽기 실패는 칸 오류 문구다("The text could not be set ({Issue}, {Error})"·"The text could not be set ({Error})"·"The text could not be read ({Error})"). 다시 보이기는 행의 읽기 전용 여부도 다시 받고, 읽기 실패를 결과로 돌려준다(원본이 Warning). 단추 아이콘은 Invariant면 경고 아이콘(UE 1625–1636행 — "이 문구는 번역되지 않는다" 툴팁 1621행), 아니면 설정 아이콘이다(`Engine/Content/Editor/Icons`의 SVG).
- **툴팁**(칸): 메뉴의 읽기 전용 줄과 같은 내용의 세 줄 Text(`{Identity}` / `Source: {Source}` / `Shown: {Shown}` — UE 1013–1083행). 식별 줄이 없는 값(Format·숫자 이력)은 두 줄, 빈 값·읽지 못함은 툴팁이 없다. 다시 보일 때마다 다시 단다. 미리보기 잠금(UE 1081행)은 두지 않는다 — 칸은 언제나 원문이고 번역은 메뉴·툴팁에만 보인다(6.4절 "원문 편집 잠금").
- **서식 오류 표시**: 에셋 문구가 될 대상이 있는 확정은 서식 문법을 먼저 보고(`ValidateTextPattern`), 틀리면 명령 없이 칸이 오류 모양(`EditableTextBox::SetError` — UE `SetTextError`)과 문구 "The text has a format error ({Error} at byte {Offset})"(`TextPatternErrorName`과 byte 위치)를 보이고 칸 글자는 입력한 그대로 둔다(고칠 수 있게). 명령 거부·실패도 "The text could not be set ({Issue}, {Error})"로 같이 보인다. 다음 확정이 성공하거나 값이 다시 그려지면 지운다.
- **코드 문구 목록**(Localization `CodeTextRegistry.h`): `Result<void> CopyCodeTextRegistry(Array<CodeTextEntry>& out)` — 등록부 사본(키·원문 String, 키 byte 순). 오류: 할당 실패(out은 비운다). 등록부가 비었으면 빈 목록이다(에디터는 원문 언어 JSON5로 채운다 — LZ3h4).
- **시험**:
  - EditorBackend `EditCommandsText_*`: 처음 확정의 새 id, 원문 편집은 id 유지, 같은 패키지 안 같은 id의 다른 자리 → 새 id(다른 패키지의 같은 id는 이 단계 밖 — LZ5c3 text-check), 여러 대상의 같은 id → 앞 대상 유지·뒤 대상 새 id, 같은 id를 쥔 `Keep` 대상이 있으면 고친 대상이 새 id, 서식 오류 InvalidValue·쓰기 없음, Invariant 유지, Code 고르기·없는 키 거부, 같은 값 기록 없음, undo가 이전 Text(id 포함)로.
  - EditorBackend `EditCommandsText_PerTargetRequests`: 대상별 요청(섞인 형태 한 기록, Keep, 수 불일치 거부, 대상별 거부 번호).
  - Inspector `InspectorText_*`(헤드리스): 세 종류의 칸(편집·읽기 전용), Multiple Values, 확정 경로(형태 유지·같은 원문은 `Keep`), 메뉴 동작 셋, Refresh 없이 바뀐 값에서의 동작(다시 읽기), 동작 뒤 칸 맞춤(다시 보이기 없이 상자 글자·오류), 읽기 전용 줄·툴팁, 오류 문구와 지우기.
  - Localization `CodeTextRegistry_Copy`: 정렬·빈 등록부·할당 실패.
  - 화면: Sandbox·Strata 스냅샷으로 칸과 메뉴를 직접 확인한다(push 전 — 9장).

**LZ5c2 구현 규칙** (2026-12-17 — 에셋 문구 재발급. 위 "재발급"·"재발급하지 않는 경우"·"Prefab"을 경로마다 정한다)

- **나눔**: 경로마다 몫이 다르므로 셋으로 나눈다.
  - LZ5c2a 복제 쓰기(에셋 Duplicate·Advanced Copy·묶음 복제·ID 수정 — 지금 있는 경로). a1은 패키지 객체 그래프(아래 규칙 — 지금 구현), a2는 값 그래프 본문(레벨·Prefab — 본문은 bulk라 패키지 그래프 쓰기를 거치지 않는다, 아래 "LZ5c2a2")이다.
  - LZ5c2b Prefab 인스턴스 덮어쓰기. 편집 명령이 원형 값을 알아야 하므로 문서 hook이 필요하다(아래). Prefab 쪽 구조를 확인한 뒤 구현한다.
  - LZ5c2c 다른 에셋으로 붙여 넣기. 지금은 Text를 옮기는 클립보드 경로가 없다: Inspector 복사는 Text를 받지 않고(Strata 29장 세부 7), 레벨 actor 복사·붙여 넣기는 아직 없으며, Save As 명령도 없다(생기면 복제 쓰기라 LZ5c2a로 덮인다). 규칙만 정하고, 경로가 생길 때 그 단계가 따른다: 클립보드 기록에 출처 에셋 id를 적고, 붙여 넣는 곳의 에셋 id와 다르면 붙여 넣는 값의 에셋 문구가 새 id를 받는다(한 번 붙여 넣기 안에서는 같은 옛 id → 같은 새 id). 같은 에셋이면 그대로다.
- **LZ5c2a — 복제 쓰기의 재발급**(UE `FTextNamespaceUtil`이 패키지 namespace가 다른 패키지로 복제될 때 키를 다시 받는 것과 같은 효과 — 1.4절):
  - 자리: 저장 hook `FieldCodecHooks`(ObjectRuntime `FieldCodecHooks.h`)에 `virtual Result<Guid> SubstituteTextId(Guid id) noexcept`를 둔다(`TextId`는 Localization의 `Guid` 별칭이고 ObjectRuntime은 Localization에 의존하지 않는다). 기본은 받은 id 그대로다(저장은 객체를 바꾸지 않는다). `SubstituteSoftReference`와 같은 조건(저장 문맥, Required 검사 모드가 아님)에서, 에셋 문구(`Localized`) 값마다 부른다. 단일 값 필드·배열 원소·정적 배열 원소·Map 값·struct 멤버가 모두 해당한다. 빈 Text·Invariant·코드 문구(CodeLiteral)는 부르지 않는다(코드 문구는 키가 정체다 — 6.4절 테이블). null id를 돌려주면 InvalidArgument다.
  - Text 값 쓰기 `WriteTextValue(out, text)`는 문맥을 받는다(`WriteTextValue(out, text, context)` — `FieldValueWire.h`, 부르는 네 곳: 단일 값·생성 thunk·배열·Map codec). 바뀐 id로 쓰고 sourceRevision·원문은 그대로다(번역 상태는 새 id에 없으므로 사본은 번역이 없는 원문이다 — 의도한 결과다).
  - 클래스 소유 문구(리뷰 반영): 차이 쓰기(RuntimeClassMetadata A5b — 클래스 기본값·선언 subobject 기본값 레코드와 그 안 struct 기준)가 같은 자리에 같은 id의 에셋 문구를 가지면 그 id는 클래스 것이라 hook을 부르지 않는다(UE에서 클래스 기본값과 같은 FText는 패키지에 쓰이지 않고 클래스 쪽 키를 그대로 쓰는 것과 같다). 그래야 기본값과 같은 값은 복제 쓰기에서도 생략되고(사본이 기본값을 계속 따른다), 기본값과 다른 값의 같은 id도 클래스 키로 남는다. 같은 자리는 기준 비교가 일어나는 자리(필드·기준이 있는 struct 멤버)의 단일 Text 값과, 그 자리 Text 배열의 같은 번째 원소다. 판정은 문맥 `FieldEncodeContext::BaselineHoldsTextId`(기본은 거짓, 그래프 저장 문맥이 기준 레코드를 읽어 답한다)다. 기준 레코드를 읽다 난 오류는 쓰기 실패다. Map 값·struct 원소 배열 안 Text는 기준을 보지 않는다(기준 비교가 필드 전체 byte다 — Localized 기본값을 가진 Map·struct 배열이 스크립트 클래스에 생기면 그때 같은 규칙을 넓힌다).
  - 패키지 쓰기(AssetRuntime `PackageWriter.cpp` `WriterHooks`): `duplicateId`가 있는 쓰기(복제·ID 수정)이면 hook이 재발급한다. 새 id는 `DeriveDuplicatedTextId(사본 AssetId, 옛 id)`(AssetRuntime `DuplicatedTextId.h` — 결정적, LZ5c2a2에서 바꿈: 묶음 복제 기록 hook이 sink 없이 같은 계산을 다시 돌리므로 무작위 id면 사본 키가 갈라진다)라 같은 옛 id는 같은 새 id다(같은 에셋 안 복사본이 공유하던 id는 사본에서도 공유하고, 본문 a2와도 같은 값이다). 복제가 아닌 쓰기(보통 저장·쿠킹)는 그대로다.
  - hook을 감싸 넘기는 쪽(WorldBody 인코딩 hook·건너뛰기 hook)은 이 hook도 호출자 hook으로 넘긴다("모든 호출을 넘긴다" 규칙).
  - 덮이는 경로: `EditorPackageSet::Duplicate`(Duplicate·Advanced Copy·묶음 복제 — 사본마다 자기 사본 id로 파생)와 `FixDuplicateId`(탐색기·git으로 복사해 같은 에셋 id를 가진 파일 — 새 에셋 id를 받는 쪽의 패키지 그래프 Text가 새 id를 받는다). 알려진 한계: ID 수정은 복제 hook을 부르지 않아 레벨·Prefab 본문과 override payload의 Text는 옛 id로 남는다(두 파일이 그 id를 나눠 쓴다 — 6.4절 "검사"가 잡는다. [LevelPackage 4.2절 LZ5c2a2](../LevelPackage/04-CookDuplicateReferences.ko.md), Prefab NodeGuid 한계와 같은 AssetDatabase 후속).
  - 재발급하지 않는 경우는 위 그대로다. 같은 에셋 안 복사, Tryout 월드 복제, 실행 중 spawn·복제, undo·redo는 패키지 복제 쓰기를 거치지 않는다.
  - 오류: 새 id는 파생 값이라 발급 실패가 없다(LZ5c2a2). hook이 null id를 돌려주면 InvalidArgument다(위).
- **LZ5c2a2 — 값 그래프 본문(레벨·Prefab)**: actor·노드 값은 본문 bulk(WorldBody 인코딩)에 있고 복제 hook(LevelAssetsEditor·PrefabAssetHooks)이 임시 Registry에서 다시 인코딩한다. 규칙은 [LevelPackage 4.2절 "LZ5c2a2"](../LevelPackage/04-CookDuplicateReferences.ko.md)다: 본문 인코딩(`WorldBodyRewrite::textCopy`)과 Prefab 사본 revision 셈이 같은 결정적 id를 쓰고(클래스 소유 문구는 a1과 같이 그대로), 프리팹 override payload(자기 집합·중첩 배치·레벨 배치)의 Text는 `RewriteWireTextIds`·`RewritePrefabOverrideTextIds`로 바꾼다.
- **LZ5c2b — Prefab 인스턴스 덮어쓰기**(규칙): 인스턴스 값은 원형의 Text를 그대로 물려받는다(같은 id — 원형 패키지의 id다). 인스턴스에서 `SetText`의 `Asset`으로 고칠 때, 지금 id가 원형의 같은 자리 값의 id와 같으면 새 id를 받는다(원형 id를 레벨 패키지가 다른 원문으로 쓰면 6.4절 "검사"의 다른 에셋 같은 id가 된다). 판정은 문서 hook이다(EditorBackend `EditDocument`에 "이 대상 자리의 물려받은 Text id" 질의 — 기본은 없음, World 문서는 등록 hook으로 Prefab 원형을 묻는다). 덮어쓰기를 되돌리면(Revert) 원형 값으로 돌아간다(Prefab 쪽 규칙 그대로).
  - 구현(2026-12-17 — 나눔): 편집 쪽(EditorBackend)과 원형 질의(PrefabEditor — Prefab 담당 세션)로 나눈다.
    - `EditDocument::InheritedTextId(target, path) → Result<Guid>`: 그 대상 자리가 물려받은 에셋 문구 id다(물려받지 않으면 null Guid). 기본은 null이다.
    - `WorldDocument`는 등록 hook `WorldInheritedTextHook{query, context}`(`SetInheritedTextHook` — 빈 hook이면 뗀다)로 답한다. hook이 없으면 null이다. EditorBackend는 PrefabEditor에 의존하지 않으므로, 편집 World에 PrefabWorld를 두는 쪽(Strata의 레벨 편집 — Prefab 인스턴스 편집이 들어올 때)이 PrefabEditor `FindPrefabInheritedTextId(PrefabWorld&, ObjectHandle, PropertyPath)`([Prefab 13.8.3절](../Prefab/10-Pf4Override.ko.md) — LZ5c2b2, 원형 값은 되돌리기와 같은 값이고 Key 단계·중간 원소 단계 자리는 null)를 등록한다. 지금 Strata는 레벨 편집 World에 PrefabWorld를 두지 않으므로 등록은 그 단계가 한다.
    - `SetText`의 `Asset`: LZ5c1 판정으로 id를 둘 수 있는 대상만 묻는다(새 id를 받을 대상은 묻지 않는다). 지금 id가 물려받은 id와 같으면 새 id다. 질의 오류는 명령 실패(그 오류, 아무것도 쓰지 않음)다.
    - Prefab 에셋 문서(변형 Prefab의 원형 상속)는 에셋 문서가 Prefab 편집을 맡을 때 같은 질의를 답한다(후속).
  - 시험(EditorBackend): hook이 지금 id를 물려받은 id로 답하면 혼자 쥔 id라도 새 id, 다른 id로 답하면 id 유지, 오류면 명령 실패(그 오류)·값 그대로, hook을 떼면 LZ5c1 판정 그대로, 새 id를 받을 대상(처음 확정·여러 대상 중 같은 id의 뒤 대상·같은 패키지의 다른 자리가 같은 id를 쥔 대상)과 Invariant·Code 요청에는 hook을 부르지 않음.
- **시험**:
  - ObjectSerialization·AssetRuntime: 복제 쓰기에서 에셋 문구 id가 바뀌고(단일 값·배열·정적 배열 원소·Map 값·struct 멤버), 같은 옛 id 둘은 같은 새 id, 원문·sourceRevision 그대로, 빈 Text·Invariant·코드 문구 그대로, 보통 저장은 그대로, 원본 객체 값 그대로. hook이 null을 돌려주면 InvalidArgument, 실패를 돌려주면 그 오류. 클래스 기본값과 같은 에셋 문구(필드·배열 같은 번째 원소)는 hook을 부르지 않고 차이 쓰기에서 생략된다.
  - AssetDatabase: `Duplicate`의 사본을 다시 열면 새 id(같은 옛 id 둘은 같은 새 id, 클래스 소유 문구는 클래스 id), 원본은 옛 id(패키지 객체 그래프 값 — a1). `FixDuplicateId`는 같은 쓰기 옵션(`duplicateId`)이라 AssetRuntime 복제 쓰기 시험이 덮는다.

### 6.5 언어별 에셋 교체

문자열이 아닌 대상은 같은 에셋의 언어별 판으로 바꾼다. 참조하는 쪽(코드·레벨·위젯)은 원본 경로만 안다.

```text
Content/Audio/Dialogue/Intro_01                      원본(원문 언어 음성)
Content/Localized/ko/Audio/Dialogue/Intro_01         한국어 판
Content/Localized/ja/Audio/Dialogue/Intro_01         일본어 판
Content/Textures/Signs/ShopSign                      글자가 그려진 간판
Content/Localized/ko/Textures/Signs/ShopSign
```

| 대상 | 방식 |
|---|---|
| 대사 음성 | 언어별 판. 자막은 대사 에셋의 `Text` 필드. 길이가 언어마다 다르므로 자막·입 모양 타이밍은 음성 판을 따른다 |
| 글자가 그려진 텍스처(간판, 로고, 타이틀 이미지) | 언어별 판 |
| 글꼴 | 교체 대상은 아니다. 언어에 따라 대체 글꼴 우선순위가 바뀐다(`CompositeFont::SetCulture`). CJK 대체 글꼴은 UI 작업 끝에 한다(기존 결정) |

- 에셋 시스템이 경로를 풀 때 현재 언어의 판이 있으면 그것을 읽는다. 찾는 순서는 언어 사슬(8.2절)과 같다(`ko-KR` → `ko` → 원본).
- 언어별 판은 원본과 같은 에셋 형식이어야 한다. 다르면 쿠킹 오류다.
- 빠진 판은 `text-check --assets`가 언어별 목록으로 보고한다(오류 아님 — 원본을 쓰는 것이 정상일 수 있다).
- 쿠킹은 프로젝트에 지정한 언어의 판만 넣는다(7.6절).
- **언어를 바꿀 때**: UE와 같이 경로 해석 cache만 새 언어로 다시 만들고, 이미 로드한 에셋은 다시 로드하지 않는다(`Runtime/CoreUObject/Private/Internationalization/PackageLocalizationCache.cpp` 377–395행). 바꾼 뒤 새로 로드하는 에셋(다음에 재생하는 대사, 다음 레벨)부터 새 판이다. 재생 중인 소리와 GPU에 올라간 텍스처를 바꾸지 않는다. 게임은 보통 언어를 메뉴에서 바꾸고 레벨을 다시 읽으므로 충분하다.
- 폴더 이름 `Localized`는 UE `L10N`(1.4절)의 자리다. 마운트 지점(`/Game`·`/Engine`)마다 하나다. 에셋 시스템과의 연결(경로 해석기, 쿠킹)은 LZ5에서 [에셋 시스템](../AssetSystem/README.ko.md)과 맞춘다.

**LZ5d 나눔**(2026-12-18 — Rocks의 영속 참조는 경로가 아니라 AssetId다(AS 4.2절). 그래서 "원본 경로만 안다"는 "원본 AssetId만 안다"이고, 판은 제 AssetId를 가진 따로인 에셋이다. 짝은 논리 경로로 짓고(에디터·쿠킹), 실행 중에는 쿠킹한 짝 테이블로 AssetId를 바꾼다)

- LZ5d1 경로 규칙과 보고(아래 "LZ5d1 구현 규칙"): AssetDatabase `LocalizedAssetPath.h`(판 경로 가르기·원본 경로·언어 폴더 검사 — 에디터·쿠커·도구가 같이 쓴다)와 `text-check --assets`(빠진 판 목록, 판 경로 오류). 현지화 세션이 한다.
- LZ5d2 쿠킹(에셋·쿠킹 세션과 맞춤): 쿠킹 매니페스트에 짝 테이블(원본 AssetId, 언어, 판 AssetId — 원본·언어 byte 순)을 더하고 매니페스트 판을 올린다. 쿠커가 원본을 쿠킹하면 쿠킹 규칙 `cultures`(LZ5d2b — 처음 이름 `Localization.cultures`)의 판도 함께 넣는다(다른 언어의 판은 넣지 않는다). 판과 원본의 대표 타입이 다르면 쿠킹 오류, 판 경로 오류(LZ5d1과 같은 판정)도 쿠킹 오류다.
- LZ5d3 실행 중 해석(엔진 런타임 세션과 맞춤): AssetRuntime의 해석기가 짝 테이블과 요청 언어로 원본 → 판 표를 짓는다(원본마다 판 언어들에 `SelectCultureFolders`). `AssetManager`가 요청·의존 로드 들머리에서 AssetId를 바꾸고, 상주 단위와 lease는 판의 것이다. 언어를 바꾸면 표만 다시 짓는다(이미 로드한 것은 그대로). 나눔과 규칙은 아래 "LZ5d3 구현 규칙"이다.
- d2·d3 담당(엔진 런타임 세션과 맞춤, 2026-12-18): 현지화 세션이 구현한다(AssetRuntime·쿠커는 엔진 런타임 세션 영역이 아니다). 매니페스트 형식은 8 → 9로 한 번만 올리고(8은 렌더 RS9a2a — push 전에 렌더 세션에 알린다), 짝 테이블은 항목 테이블과 섞지 않고 따로 둔다(원본 AssetId·언어 byte 순, 중복은 CorruptData, 판이 없으면 빈 테이블). 형식을 올리면 TestContent·Sandbox 재쿠킹이 필요하므로 push 공지에 적는다(Sparks EI4c5a도 매니페스트를 대조한다).
- LZ5d2 나눔: LZ5d2a 매니페스트 형식 9(아래 "LZ5d2a 구현 규칙" — AssetRuntime만), LZ5d2b 쿠커가 판을 짝지어 테이블을 채우고 지정 언어 판만 쿠킹(아래 "LZ5d2b 구현 규칙" — 언어 목록은 `CookSettings::cultures`).
- LZ5d4 연결: TextService 언어가 바뀌면 그 언어를 AssetManager 해석기에 넘긴다(EngineAssets가 기본 텍스트 공급자를 본다 — 아래 "LZ5d4 구현 규칙").
- LZ5d5 에디터(2026-12-19 — UE 확인으로 바꿈): 에디터 Engine(Tryout)은 판으로 바꾸지 않는다. 에디터 안 Tryout은 미리보기 언어로 문구만 바꾸고 에셋은 원본이다. 판을 보려면 별도 프로세스 실행(Standalone)에 미리보기 언어를 언어 인자로 넘긴다(LZ5e). 규칙은 아래 "LZ5d5 구현 규칙"이다.

**LZ5d1 구현 규칙**(2026-12-18 — 판 경로 규칙과 `text-check --assets`)

- **판 경로**(AssetDatabase `AssetDatabase/LocalizedAssetPath.h`): 논리 경로 `/<마운트>/Localized/<언어>/<나머지>`가 판이고 원본은 `/<마운트>/<나머지>`다. 폴더 이름 `Localized`는 논리 경로처럼 비교 키로 맞춘다(대소문자 무시 — `localized`도 같다). 마운트마다 따로다(`/Engine` 판의 원본은 `/Engine` 에셋).
  - `SplitLocalizedAssetPath(const LogicalPath&) → LocalizedAssetPathParts`(`kind`·`culture`·`relative` — 뷰는 경로의 `Text()` 안). `kind`는 `Source`(마운트 바로 아래 첫 구성 요소가 `Localized`가 아님), `Variant`, `NoCultureFolder`(`/<마운트>/Localized` 자체나 `/<마운트>/Localized/<x>` — 나머지가 없음), `Nested`(나머지의 첫 구성 요소가 또 `Localized` — 판의 판)다.
  - `LocalizedAssetSourcePath(allocator, path) → Result<LogicalPath>`: 원본 경로(마운트 철자 + `/` + 나머지를 `ParseLogicalPath`). 오류: path가 `Variant`가 아님 InvalidArgument, 할당 실패(나머지는 이미 검증한 구성 요소라 규칙 위반은 없다 — 생기면 그 오류 그대로).
  - 아래 언어 폴더 검사 둘은 LZ5d2a에서 AssetRuntime `AssetRuntime/LocalizedAssetCulture.h`로 옮겼다(쿠킹 매니페스트 검증도 같은 판정을 쓴다 — `LocalizedAssetPath.h`가 그 헤더를 include해 쓰는 쪽은 그대로).
  - `LocalizedCultureFolderName(value)`: 검사 결과 이름(진단용, 모르는 값 "Unknown").
  - `CheckLocalizedAssetCulture(StringView folder) → LocalizedCultureFolder`: `Valid`, `NotNormalized`(`CultureTag::Parse`가 받지만 정규화 표기와 다름 — `ko_kr`·`KO`), `NotCulture`(`Parse` 실패, 또는 확장형이 태그 길이 상한을 넘음 — `CultureMatchForm`의 CapacityExceeded), `SourceCulture`(원문 언어 `en` — 원본이 그 판이다), `Pseudo`(`IsPseudoCulture` — pseudo 글은 만들어 쓰므로 판이 없다), `UnknownLanguage`(`CultureMatchForm`이 Unsupported — 언어 사슬로 고를 수 없다). 판정 차례(리뷰 반영): `Parse` → 정규화한 태그로 `Pseudo` → `SourceCulture` → `UnknownLanguage`·긴 태그 → 마지막에 `NotNormalized`(고치면 `Valid`가 될 폴더에만 — `EN`은 SourceCulture, `en_xa`는 Pseudo). 할당하지 않는다.
- **`text-check --assets`**(LocalizationTools): context의 `assets`가 있어야 한다. 없으면 사용법 오류 `text-check: --assets needs a host that lists assets` 뒤 종료 2. 옵션이 없으면 지금 그대로다(목록 줄 없음).
  - 차례: 에셋 행(LZ5c3e1)과 코드 문구 검사 뒤, 언어별 검사 앞. 코드 문구 lexer 오류로 에셋 행을 건너뛰어도 판 보고는 한다(열지 않고 열거만 한다).
  - 마운트마다(Engine → Game, 루트가 있는 것만) `ListAssets`로 다시 열거하고 정렬·계약 검사(LZ5c3d1과 같다)를 한 뒤 경로마다 `ParseLogicalPath`(실패는 공급 계약 위반 InvalidArgument). 원본 색인은 비교 키다. 한 마운트에 비교 키가 같은 경로 둘(대소문자만 다름)도 공급 계약 위반 InvalidArgument다(색인은 키마다 에셋 하나 — 그래서 한 원본에 같은 언어 판이 둘 붙지 않는다).
  - 판 오류(오류로 센다, 자리는 `entry.file`·행 0): `NoCultureFolder` "localized asset <경로> is not in a culture folder (Localized/<culture>/...)", `Nested` "localized asset <경로> is inside another Localized folder", 언어 폴더 `NotNormalized` "localized asset <경로> is in the culture folder '<폴더>'; use '<정규화 표기>'", `NotCulture` "… '<폴더>', which is not a culture tag", `SourceCulture` "… '<폴더>', the source culture (the original asset is that version)", `Pseudo` "… '<폴더>', a pseudo culture (pseudo text has no assets)", `UnknownLanguage` "… '<폴더>', an unknown language", 원본 없음 "localized asset <경로> has no original asset <원본 경로>".
  - 보고(표준 출력, 오류·경고가 아니다 — `--strict`에서도): 먼저 `text-check: <판 수> localized assets for <원본 수> assets`(오류 없는 판과 판이 하나라도 있는 원본의 수 — 0이어도 낸다). 다음 검사하는 언어(`--cultures`, 없으면 `ListCultures` — 언어별 검사와 같은 목록)마다 `text-check: <언어> localized assets: <있음>/<원본 수>`이고, 빠진 원본마다 `  missing <원본 경로>`(마운트 차례·경로 byte 순)다. 원본의 판 언어들에 `SelectCultureFolders(언어, 판 언어들)`이 하나라도 고르면 있음이다(`ko-KR` 검사에 `ko` 판이 있으면 있음). 고르기 실패(할당 제외)는 그 언어 줄 대신 오류 `text-check: error: the localized assets for <언어> could not be matched (<오류 이름>)`.
  - UE 대응: UE는 `L10N/<culture>` 패키지를 `PackageLocalizationCache`가 원본 이름과 짝짓고(`PackageLocalizationCache.cpp` `FindLocalizedPackages`), 빠진 판을 보고하는 commandlet은 없다(Rocks 추가). 판 경로 오류를 쿠킹 전에 text-check로 잡는다.

**LZ5d2a 구현 규칙**(2026-12-18 — 쿠킹 매니페스트 형식 9, AssetRuntime `CookedManifest.h`)

- **모델**: `CookedManifestLocalizedVariant { AssetId source; String culture; AssetId variant; }`(culture는 정규화한 번역 언어 태그 — LZ5d1 `Valid`와 같은 판정)와 `CookedManifest::localizedVariants`(배열 — 판이 없으면 빈 테이블). 정렬은 (source `GuidLess`, culture byte) 엄격 오름차순이다.
- **byte 배치**: artifact 테이블 뒤, CRC 앞에 `u32 개수` + 행마다 `Guid source`·`string culture`·`Guid variant`. 형식 판 `CookedManifestFormatVersion` 8 → 9(설명 줄 "9: 언어별 에셋 판 짝 테이블(Localization 6.5절 LZ5d2a)"), 다른 판은 지금처럼 UnsupportedVersion이다(이전 판 읽기 호환 없음 — 다시 쿠킹한다).
- **상한**: 행 수 ≤ `CookedManifestMaxLocalizedVariants`(= `CookedManifestMaxEntries`), 개수는 남은 byte(행 최소 byte)로도 먼저 묶는다. culture 길이는 reader가 따로 묶지 않는다 — 문자열 칸 상한(`PackageMaxStringBytes`)까지 읽고, `MaxCultureTagBytes`를 넘는 이름은 검증의 culture 판정(`CultureTag::Parse` 실패 → NotCulture)이 `LocalizedVariantCulture`로 잡는다.
- **검증**(`ValidateCookedManifest` — 쓰기·읽기 모두, 어기면 CorruptData와 새 진단 칸, detail은 행 번호): `LocalizedVariantCount`(개수 상한), `LocalizedVariantOrder`(정렬·중복 — 같은 (source, culture) 둘), `LocalizedVariantCulture`(정규화 표기가 아님·원문 언어·pseudo·모르는 언어·언어 아님), `LocalizedVariantSource`(source가 항목에 없음), `LocalizedVariantTarget`(variant가 항목에 없음, source와 같음, 또는 variant가 다른 행의 source — 판의 판은 늘 이쪽으로 잡힌다: 원본이 다른 행의 판이면 그 행의 판이 원본 행을 가리킨다), `LocalizedVariantType`(두 항목의 대표 타입이 다름 — 6.5절 "같은 에셋 형식"). 한 variant가 두 행에 나오는 것은 허용하지 않는다(`LocalizedVariantTarget` — 판 하나는 원본 하나·언어 하나). 판정 순서: artifact 표까지 끝난 뒤 개수 → 정렬(모든 행) → 행마다 culture → source → variant → 타입 → 마지막으로 두 행이 같은 variant(뒤 행 번호)다.
- **병합**(`CheckCookedManifestMerge`·증분 쿠킹): 판 테이블은 쿠커가 항목과 함께 다시 짓는다(LZ5d2b). 병합 판정 규칙은 바꾸지 않는다.
- **시험**(ManifestTests): 빈 테이블 왕복, 행 둘 왕복(byte 결정성), 형식 8 파일 UnsupportedVersion, 검증 음성(칸마다 하나 — source 역순·같은 source의 culture 역순·중복·culture 다섯·source 없음·판의 판 둘·variant 없음·자기 자신·두 번·타입 다름), 잘림(개수만 있음·행 중간), 개수 상한 초과, 형식 9로 바뀐 기존 구조 사례(artifact 개수가 실제보다 적음 → 판 짝 개수 칸).
- **알림**: push 전에 렌더 세션(형식 8의 RS9a2a 주인)에, push 공지에 TestContent·Sandbox 재쿠킹 필요(Sparks EI4c5a 매니페스트 대조)를 적는다.

**LZ5d2b 구현 규칙**(2026-12-18 — 쿠커가 판을 고르고 짝 테이블을 채운다. UE `UCookOnTheFlyServer::GenerateLocalizationReferences`·`InitializeAllCulturesToCook`·`FRequestCluster::GetLocalizationReferences`와 같은 흐름)

- **쿠킹할 언어**: `CookSettings::cultures`(Array<String>, `Config/CookSettings.json5` — UE `UProjectPackagingSettings::CulturesToStage` 자리). 처음 문서의 "프로젝트 `Localization.cultures`"가 이 칸이다(쿠킹 규칙 파일이 UE 패키징 설정 자리다). 원소는 `CheckLocalizedAssetCulture`가 `Valid`인 이름(정규화한 번역 언어 태그 — 원문 언어·pseudo·모르는 언어가 아님)이고 중복이 없다. 어기면 `ReadCookSettings`가 `InvalidSetting`(field `CookConfigField::Cultures`, index = 순번, item = 판정 값 `LocalizedCultureFolder` — 중복은 0 `Valid`)으로 거부한다. 비면 판을 쿠킹하지 않는다. 칸은 CookSettings SHA-256에 들어간다(언어를 바꾸면 부분 쿠킹 병합이 `IncompatibleCook`이라 전체 쿠킹 — 짝 테이블이 늘 그 목록의 것이다). LZ5b2c(쿠킹 루트 `.textcat`)도 같은 목록을 쓴다. 명령행 덮어쓰기(UE `-CookCultures=`)는 LZ5b2c와 함께 본다.
- **쿠킹하는 판 언어 폴더**(UE는 지정 언어마다 상위 언어까지 넓힌다): 판의 언어 폴더 F는 지정 언어 L 하나라도 `SelectCultureFolders(L, {F})`가 F를 고르면 쿠킹 대상이다(실행 중 해석 LZ5d3과 같은 판정 — `ko-KR`을 지정하면 `ko` 폴더도, `ko`만 지정해도 `ko-KR` 폴더를 고른다: `ko`의 확장형이 `ko-Kore-KR`이다. UE `GetPrioritizedCultureNames`는 상위 언어만 더하지만, 쿠킹한 판을 실행 중에 고르지 못하거나 고를 판이 빠지지 않게 실행 중 판정을 따른다).
- **대상 계산**(`ComputeCookTargets`, 게임 쿠킹만 — 에디터 원천은 판을 쓰지 않는다, LZ5d5): 시작 때 마운트마다 `/<마운트>/Localized` 아래 색인 항목을 본다(NeverCook·EditorOnly·에디터 콘텐츠는 건너뛴다 — 그 규칙이 먼저다). `/Localized` 아래 경로 오류는 언어 목록이 비어도 쿠킹(부분 쿠킹 포함)을 막는다(UE는 쿠킹할 언어 폴더만 훑는다 — Rocks는 잘못 둔 판을 빨리 알린다).
  - 경로 오류(`NoCultureFolder`·`Nested`)와 언어 폴더 오류(`Valid`가 아님)는 오류 진단 `InvalidPath`(asset = 그 판, setting 0)와 영어 Log Error 한 줄이고 그 판은 쿠킹하지 않는다.
  - 원본이 경로 규칙(neverCook·`/Engine/Editor/`)으로 빠지는 판은 진단 없이 제외 대상이다(판 경로는 그 규칙에 걸리지 않으므로 원본으로 가린다 — 고아 판이 쿠킹되지 않게). 원본의 EditorOnly 타입은 같은 타입인 판 자신이 이미 걸린다.
  - 같은 id 판(`duplicateId`)은 위 판정을 모두 거친 뒤 짝이 될 차례에 오류 `DuplicateAssetId`(asset = 판, related = 원본)와 Log Error 한 줄이다(조용히 빠지면 원문으로 보인다). 같은 id 판은 제외 집합에 넣지 않는다(id를 함께 쓰는 다른 항목을 가리지 않게 — 그 id로 닿으면 기존 같은 id 진단이 난다).
  - 쿠킹하는 언어 폴더가 아닌 판은 제외 대상이다(NeverCook처럼 — Hard·bundle로 닿으면 오류 `NeverCookReferenced`, Soft는 excluded, 에셋 경로로 직접 지정하면 경고 `NeverCookReferenced`, 디렉터리 지정이 품으면 진단 없이 뺀다).
  - 쿠킹하는 언어 폴더의 판: 원본 경로(`LocalizedAssetSourcePath`)가 색인에 없으면 오류 `InvalidPath`(원본 없음), 같은 경로 파일이 둘이면 오류 `DuplicatePath`(asset = 판), 원본과 대표 타입이 다르면 오류 `TypeMismatch`(asset = 판, related = 원본)이고 셋 다 Log Error 한 줄, 그 판은 쿠킹하지 않는다. 아니면 원본 → 판 목록에 넣는다.
  - 원본이 대상이 되면(폐포 처리 때) 그 판들도 대상으로 넣고 판의 의존도 따라간다(UE `GetLocalizationReferences`). 원본이 대상이 아니면 판도 넣지 않는다(판을 뿌리로 직접 지정하면 그대로 쿠킹하지만 짝은 없다).
- **판을 둘 수 없는 형식**(LZ5d2c, 2026-12-18 — 엔진 런타임 세션과 맞춤): 쿠킹 처리기가 `AcceptsLocalizedVariants()` 거짓이라고 답하는 대표 타입(Prefab `PrefabCookProcessor`, 레벨 `LevelCookProcessor`, 레벨 조명 자료 `LevelLightingDataCookProcessor` — 레벨이 태그로 붙잡고 내용이 배치에 묶인다)의 판은 쿠킹 오류 `LocalizedVariantTypeNotSupported`(asset = 판, related = 원본)와 Log Error 한 줄이고 쿠킹하지 않는다(타입 다름 판정 다음, 같은 id 판정 앞). 레벨 배치가 원본 prefab id·쿠킹 revision으로 원형을 맞추고 원형 데이터 안의 base·nested AssetId가 원본이라 판 id로 바꾸면 펼치기가 깨진다. UE도 `L10N` 판은 사실상 텍스처·사운드 같은 말단 에셋이다. prefab·레벨 안의 메시·텍스처는 import 해석(LZ5d3)이 판을 따라간다. 처리기 표가 없는 대상 계산(대상 규칙만 보는 시험)은 판정하지 않는다. 기본은 참이다. 검토한 나머지 처리기(텍스처·메시·스킨 메시·physics asset·애니메이션·사운드·wavetable·커브 테이블·머티리얼·머티리얼 인스턴스)는 참이다(말단 자료 — 판이 원본 자리를 대신해도 다른 자료와 id로 맞물리지 않는다). 스켈레톤처럼 id로 호환을 판정하는 타입은 처리기가 없어(기본 처리기) 지금은 허용이다 — 그런 판이 필요해지거나 문제가 되면 처리기를 두고 거짓으로 답한다.
- **짝 테이블**(`FillCookedLocalizedVariants(allocator, manifest)` — AssetCooker `CookLocalizedVariants.h`, `CookPublisher::Finish`가 병합까지 끝낸 항목으로 부른다): 테이블을 비우고 항목마다 경로 힌트를 `ParseLogicalPath`로 읽어 판(`Variant`·언어 폴더 `Valid`)이면 같은 마운트의 원본 경로 비교 키를 가진 항목을 찾아 (원본, 언어 폴더 철자, 판) 행을 넣는다. 원본 항목이 없거나 경로 힌트가 논리 경로가 아니거나 판이 아니면 행이 없다(쿠킹 오류는 대상 계산이 이미 냈다). 같은 경로 키 항목이 둘이면 짝짓지 않는다. 행은 (원본 GuidLess, 언어 byte) 순이다. 대표 타입이 다른 짝은 행을 넣고 writer 검증(`LocalizedVariantType`)이 거부하게 둔다(대상 계산과 어긋난 입력 — 조용히 빼지 않는다). 오류: 할당 실패.
- **시험**: 설정(언어 읽기·위반 여섯 — 정규화 안 됨·원문 언어·pseudo·모르는 언어·언어 아님·중복, SHA가 언어에 따라 바뀜), 대상 계산(지정 언어 판이 원본과 함께·판의 의존 폐포, 상위 언어 폴더, 지정 밖 언어 판 디렉터리 조용히·직접 지정 경고·Hard 오류, 경로 오류 다섯, 원본 없음, 같은 경로 원본, 타입 다름, NeverCook 판, 원본이 대상이 아니면 판 없음, `/Engine` 판은 `/Engine` 원본, 에디터 원천 모드는 판을 넣지 않음, 빈 언어 목록), 짝 테이블(행·순서·대소문자 다른 경로 키·원본 없는 판·같은 경로 키 둘·판이 아닌 항목·할당 실패), 쿠킹 흐름(판이 든 프로젝트를 쿠킹한 매니페스트의 짝 테이블, 부분 쿠킹 병합 뒤에도 같은 테이블).

**LZ5d3 구현 규칙**(2026-12-18 — 실행 중 판 해석. UE도 두 자리에서 바꾼다: 요청 들머리와 import 해석(`AsyncLoading2.cpp`가 두 곳에서 `FFilePackageStoreBackend::GetPackageRedirectInfo`를 부르고, 그것이 `LocalizedPackages`와 현재 언어로 판 패키지 id를 준다). UE는 불러온 패키지 이름을 원본 이름으로 두지만 Rocks의 판은 제 AssetId를 가진 에셋이라(LZ5d 나눔) 상주 단위와 lease가 판의 것이다)

- **나눔**: LZ5d3a 해석 표(AssetRuntime `LocalizedAssetRedirects.h` — 순수 자료와 시험), LZ5d3b 로더·AssetManager가 AssetId를 바꿈(`AssetManager::SetAssetCulture`), LZ5d3c AssetId를 키로 쥐는 쓰는 쪽 점검(엔진 런타임 세션과 맞춤 — Discard 관찰자·프리팹 원형 캐시처럼 원본 id로 찾던 쪽이 판 id를 받는다).
- **해석 표**(`LocalizedAssetRedirects` — 원본 → 판 한 벌, 원본 GuidLess 순 `LocalizedAssetRedirect { AssetId source; AssetId variant; }`):
  - `Build(pairs, requested) → Result<void>`: pairs는 검증한 매니페스트의 짝 테이블이다(원본·언어 순 — LZ5d2a). requested가 pseudo(`IsPseudoCulture`)면 빈 표다(pseudo 언어는 원본 에셋을 보인다 — 판이 없다). 아니면 먼저 `BuildCultureChain(requested)`로 요청을 확인하고(짝이 없어도 같은 오류 — 결과가 pairs에 따라 달라지지 않게), 원본마다 그 행들의 언어(`CultureTag::Parse`)를 폴더로 `SelectCultureFolders(requested, folders)`를 불러 첫 폴더의 판을 고른다. 맞는 폴더가 없으면 행이 없다(원본을 쓴다). 판 언어에 원문 언어 `en`은 없으므로(LZ5d1) `en` 요청은 `en-US` 같은 `en` 계열 지역 판만 고른다(텍스트 catalog의 `en-US.textcat`과 같은 규칙). 행 언어는 매니페스트 검증과 같은 `CheckLocalizedAssetCulture` Valid 판정이다. 성공하면 내용을 바꾸고, 실패하면 앞 내용 그대로다. 스레드: 한 스레드(외부 동기화) — AssetManager 소유 스레드가 짓고 로더가 같은 스레드에서 읽는다.
  - 오류: 요청이 표에 없는 언어 Unsupported(사슬 오류 그대로 — 빈 태그 InvalidArgument), 행 언어가 Valid가 아니거나 (원본, 언어) 순이 아님 CorruptData(검증한 매니페스트면 생기지 않는다 — 조용히 건너뛰지 않는다), 한 원본에서 사슬에 맞는 폴더가 `MaxTextCultureChain`(8)보다 많음 CapacityExceeded, 할당 실패. CapacityExceeded는 비교형이 같은 폴더를 한 원본에 여럿 둔 판(`ko`·`ko-ZZ`·`ko-Zzzz`·`ko-Kore`… — 쿠커는 폴더 하나씩 판정해 모두 쿠킹한다)에서 난다. 첫 판 하나만 필요해도 표 전체가 실패한다(조용히 버리지 않는다 — 판 폴더를 정리하라는 뜻). 쿠킹·매니페스트 검증에서 같은 비교형 판을 거부하는 것은 필요해지면 따로 한다.
  - `Resolve(AssetId source) → AssetId`: 판이 있으면 판, 없으면 source 그대로(이분 탐색, 할당 없음). `Clear()`는 빈 표, `Entries()`는 행(시험·상태 표용)이다.
- **AssetManager**(LZ5d3b):
  - `SetAssetCulture(const CultureTag& culture) → Result<void>`: 로더 매니페스트의 짝 테이블로 표를 다시 짓는다. 처음은 빈 표(원본)다. 이미 상주한 에셋과 진행 중 요청은 그대로이고 다음 요청부터 새 표다(UE와 같다 — 6.5절 언어를 바꿀 때). 오류: 시작 전 InvalidArgument, WrongThread, callback 안 WrongContext, Shutdown 뒤 ShuttingDown, 준비자가 있음(에디터 원천 — LZ5d5)·`AddEntries`가 성공한 적이 있음(짝 테이블은 처음 매니페스트 항목의 것이라 바뀐 표와 어긋난다 — 지운 판을 가리킬 수 있다) Unsupported, `Build`의 오류(표 그대로).
  - 바꾸는 자리(요청 들머리): `RequestAsset`·`LoadBlocking`·`RunWhenReady`(티켓을 여는 자리 — 티켓·lease의 `Asset()`은 판), `AcquireResidentLease`(바꾼 id가 상주가 아니면 NotReady — 언어를 바꾼 뒤 옛 판으로 읽은 레벨의 의존을 찾으면 NotReady다. 언어를 바꾸면 레벨을 다시 읽는다 — 6.5절), `LoadPrimaryAsset`·`EstimatePrimaryAsset`(PrimaryAsset 판정과 bundle 목록은 원본 항목으로 보고, 요청하는 id와 폐포의 Hard 대상마다 바꾼다 — 판의 bundle은 쓰지 않는다).
  - 바꾸지 않는 자리: `FindByPath`·`AssetType`(이름 붙인 에셋 그대로의 조회), lease를 받는 API(`DuplicateLease`·`OpenStreamedBulk`·`With` — lease가 이미 판), `AddEntries`. 판 표가 비어 있지 않으면 `AddEntries`는 Unsupported다(판 짝이 매니페스트 항목에 묶여 있어 항목을 바꾸면 표가 어긋난다 — 원천 모드는 준비자가 있어 처음부터 표가 없다).
  - 상주 단위 간선은 객체 그래프 관찰(AssetSystem 11.7절 3)이라 따로 바꾸지 않는다 — import가 판 객체를 잇으면 간선도 판 패키지 사이다.
- **로더**(LZ5d3b — AssetManager만 거는 내부 계약): `AssetLoader::SetLocalizedRedirects(const LocalizedAssetRedirects* table)`(빌림, null이면 바꾸지 않음 — AssetManager가 Initialize에서 건다). `Request`는 뿌리 id를 바꾸지 않는다(AssetManager가 이미 바꿨다). 요청 해석(SCC 탐색)이 Hard 의존 대상을 표로 바꾼다. 단위를 만들 때 구성 항목의 의존(종류 무관) 중 바뀌는 것을 단위에 (원본, 판) 쌍으로 적고, 공개 때 import 해석은 그 쌍으로 바꾼다 — 요청 뒤 언어가 바뀌어도 그 단위의 의존 그래프와 import가 같은 판을 가리킨다.
  - `PackageImportResolver::RedirectImport(AssetId) → AssetId`(기본은 그대로 — 에디터 패키지 집합은 바꾸지 않는다): `InstantiatePackages`가 import 대상을 찾기 전에 부른다. 같은 패키지 묶음(InstantiatePackages 인자) 비교, `FindPackage`, 받은 Package의 id 검사를 모두 바꾼 id로 하고(이어진 import를 에셋 하나로 묶는 판정은 import 표 id 그대로 — 묶음마다 한 번 바꾼다), 미해결 기록·진단의 대상도 바꾼 id다(실제로 찾은 에셋). 판은 다른 에셋이 import하는 하위 객체 이름을 원본과 같이 가져야 한다(UE 판 패키지도 같은 객체 경로다 — 다르면 MissingDependency).
  - 공개 단위의 resolver는 로더 안 작은 객체(`UnitImportResolver` — 찾기는 로더 `FindPackage`, 바꾸기는 단위 쌍 이분 탐색)다. 로더 자신의 `RedirectImport`는 기본(그대로)이다.
- **LZ5d3c 점검**(2026-12-18 — 엔진 런타임 세션과 맞춤, origin da8c1f5b7 기준): AssetId를 키로 쥐는 쓰는 쪽을 봤다.
  - 엔진 런타임 영역(Prefab·LevelAssets·LevelScript·World·Gameplay·CVar): 원본 id로 판 객체를 찾던 곳은 Prefab 원형 캐시(Discard 관찰자) 셋뿐이고 LZ5d2c가 Prefab·레벨 판을 막아 해결됐다.
  - lease를 쥔 캐시(WorldIntegration `MaterialRenderCache`·`TextureRenderCache`·`RenderSceneConnection`, UiWorld `UiAssetBrushes`, ScriptAssets `ScriptAssetBridge`): Discard 통지가 아니라 제 lease로 수명을 정하고 Acquire·Find·Release를 같은 키로 하므로 판을 놓치거나 항목이 남지 않는다. 키는 부른 쪽이 준 id다 — 컴포넌트 데이터의 원본 id이거나, 로드된 객체에서 얻은 id(`MaterialRenderCache`의 텍스처 표는 import가 이은 객체의 패키지 id라 판 id)다.
  - 남는 점(정확성 문제 아님): 같은 판을 원본 키와 판 키로 따로 Acquire하면 항목이 둘이다(같은 lease 대상의 GPU 자원 두 벌). 언어를 바꾸면 원본 키의 기존 항목은 놓일 때까지 옛 판이다(상주한 것 그대로 — 레벨을 다시 읽으면 풀린다). 키를 판 id로 맞추는 공개 조회는 렌더 세션 요청으로 `AssetManager::ResolveLocalizedAsset(AssetId) → Result<AssetId>`(지금 표로 판 또는 그대로, 로드 없음, 모르는 id 그대로 — 오류: 시작 전 InvalidArgument, WrongThread)를 LZ5d4 묶음에 더했다. 각 소유 세션(렌더·UI·Sparks)에 알렸다 — UI는 기록 둘이 해가 없어 쓰지 않는다.
- **시험**: 해석 표(빈 pairs, pseudo 빈 표, `en` 요청에 `en-US` 판, `ko-KR` 요청에 `ko`·`ko-KR` 판이 다 있으면 `ko-KR`·`ko`만 있으면 `ko`, `ko` 요청에 `ko-KR` 판, `ja` 요청은 행 없음, `zh-TW` 요청에 `zh-Hant` 판·`zh` 판은 고르지 않음, 원본 여럿의 순서와 `Resolve`, 모르는 언어·빈 태그 오류에 앞 내용 그대로(짝이 없어도), 행 언어 위반(정규화 안 됨·모르는 언어·원문 언어·pseudo)·순서 위반 CorruptData, 사슬에 맞는 폴더 아홉 CapacityExceeded, 할당 실패 sweep). 로더·AssetManager(판으로 바뀐 요청·Hard 의존·import가 판 객체를 가리킴, 진행 중 단위는 요청 때 판, 언어 바꾼 뒤 상주한 것 그대로·새 요청은 새 판, 원문 언어로 돌리면 원본, `AcquireResidentLease` NotReady, PrimaryAsset 묶음, 오류 — 준비자 Unsupported·callback 안 WrongContext·Shutdown 뒤 ShuttingDown·모르는 언어 표 그대로).

**LZ5d4 구현 규칙**(2026-12-18 — 에셋 언어가 텍스트 언어를 따른다. UE는 `FInternationalization::SetCurrentLanguage`가 바꾼 현재 언어를 패키지 store의 `LocalizedPackages` 조회가 그때그때 읽는다 — Rocks는 그 언어를 AssetManager 해석 표에 건다)

- **자리**: `EngineAssetsSubsystem`(AssetManager를 가진 엔진 쪽 — 호스트마다 따로 잇지 않는다). TextService(TextCatalog)를 직접 알지 않고 기본 텍스트 공급자(`DefaultTextContextProvider()` — 호스트가 `TextContextProviderScope`로 설치, Localization 9.2a절)를 본다. EngineAssets는 Localization에 private으로 기댄다.
- **때**: `Initialize` 끝(첫 프레임 전 `LoadBlocking`·레벨 로드도 그 언어의 판)과 `OnFrameBegin`의 Pump 앞(World Tick 전 — 그 프레임의 요청부터 새 판). 공급자는 쥐지 않고 부를 때마다 묻는다(설치 범위가 닫히면 무효 — Application과 같다). revision 알림(`OnTextRevisionChanged`)에 등록하지 않는다 — 공급자 수명이 엔진과 따로라 등록 해제 순서를 맞출 수 없고, 프레임 경계가 바꾸는 때로 알맞다(요청 사이).
- **판정**: 문맥 `Revision()`이 지난번과 같으면 아무것도 하지 않는다. 다르면 `Culture()`가 지금 건 언어와 같은지 본다(같은 언어의 catalog 재게시는 표를 다시 짓지 않는다). 다르면 `CultureTag::Parse` → `AssetManager::SetAssetCulture`. 원문 언어 `en`과 pseudo 문맥도 그대로 넘긴다(표가 원본·en 계열 판을 정한다 — LZ5d3).
- **실패**: 언어 이름 복사·Parse·`SetAssetCulture` 오류는 Warning 한 번(`Localized asset versions for culture … could not be selected`)과 `EngineAssetsStats::assetCultureFailures` + 1, 앞 언어 그대로다. 같은 문맥 revision에서는 다시 하지 않고, 걸지 못한 언어는 기억해 같은 언어의 재게시(개발 중 catalog 다시 읽기)에서도 다시 하지 않는다 — 다른 언어가 오면 다시 한다(일시적 실패도 그때까지 원본이나 앞 판 — 기본 문구 allocator는 실패하면 Fatal이라 실해는 작다). 성공은 Info 한 번과 `assetCultureChanges` + 1이다 — 처음 건 언어도 든다(원문 공급자의 `en`이면 표는 원본 그대로여도 1).
- **안 하는 경우**: 공급자 없음(처음부터 없으면 원본 그대로 — 처음 표가 비어 있다. 중간에 없어지면 마지막 언어를 둔다 — 돌아온 문맥이 같으면 그대로, 다르면 다시 맞춘다), 에디터 Engine(`EngineConfig::editor` — Tryout)과 원천 모드(준비자가 있어 판 짝이 없다), 아래 "LZ5d5 구현 규칙".
- **시험**(EngineAssets `EngineAssetsCultureTests.cpp`): ko 공급자로 시작하면 Initialize가 걸어 원본 요청이 판(Info 한 번), 같은 언어 재게시는 다시 걸지 않음, 고를 수 없는 언어(qaa)는 Warning·실패 한 번(같은 문맥·같은 언어 재게시에서 되풀이 없음)·앞 판 그대로, 공급자가 중간에 없어지면 마지막 언어, pseudo `en-XA`와 `en`은 원본, 공급자 없음은 원본·횟수 0, 원천 모드는 횟수 0(`EngineAssetsEditorSourceTests.cpp`).
- **원본 id 조회**(Sparks 요청 — LZ5d3c): `AssetManager::SourceAssetOf(AssetId) → Result<AssetId>`는 판 id면 그 원본, 아니면 그대로다(매니페스트 짝 테이블 전체 — 지금 언어와 무관. Initialize가 판 순 색인을 짓는다 — 할당 실패는 Initialize 실패). 스크립트 에셋 값이 원본(논리) id로 같은 값 규칙과 저장 값을 지킨다. 오류: 시작 전 InvalidArgument, WrongThread.


**LZ5d5 구현 규칙**(2026-12-19 — 에디터 Engine은 판으로 바꾸지 않는다)

- **UE 확인**(5.8.4 `f45729c0b`): `Linker.cpp` 693행 "The editor must not redirect packages for localization" — `GIsEditor`면 `GetLocalizedPackagePath`를 부르지 않는다. 느슨한 파일 로드(`AsyncLoading2.cpp` 712–715행 `ApplyLooseFileLocalizationPackageNameRedirects` — "when running as -game or using loose cooked files in a runtime process")도 `!GIsEditor`이고 느슨한 파일 로드가 켜졌을 때만 바꾼다. 게임 미리보기(`FTextLocalizationManager::EnableGameLocalizationPreview`)는 문구 자원만 다시 읽고 현재 언어(`FInternationalization`)를 바꾸지 않는다 — 판 cache(`FPackageLocalizationCache`)는 현재 언어를 따르므로 PIE에서 판이 바뀌지 않는다. Standalone 실행(`PlayLevelNewProcess.cpp` 130–136행)은 미리보기 언어를 `-culture=`로 넘겨 그 프로세스가 판을 쓴다. `-game`(GIsEditor 거짓)은 비쿠킹 콘텐츠여도 판으로 바꾼다.
- **에디터 표시**: `EngineConfig::editor`(Engine — UE `GIsEditor` 자리, 기본 거짓)와 `Engine::IsEditor()`. Rocks Strata Tryout 세션 Engine(`TryoutSession`)이 참으로 둔다. 준비자 서비스 유무로 가르지 않는다 — Sandbox도 `--editor-source`로 서비스를 올리는 게임 호스트(UE `-game`)다.
- **규칙**: `EngineAssetsSubsystem::SyncAssetCulture`는 에디터 Engine이면 아무것도 하지 않는다(횟수 0, 원본). 원천 모드(준비자가 있음 — Tryout·Sandbox `--editor-source`)도 판 짝 테이블이 없어 걸지 않는다(`SetAssetCulture` Unsupported 그대로). 매니페스트 모드의 게임 호스트(서비스가 있어도 `asset.editor_source` 끔인 Sandbox 포함)는 LZ5d4대로 따른다.
- **처음 계획과 다른 점**: 에디터 원천 매니페스트의 짝 테이블로 Tryout이 미리보기 언어의 판을 고르는 것(처음 LZ5d5)은 하지 않는다 — UE에 없는 동작이고, 에디터 안 Tryout이 판을 바꾸면 같은 프로세스의 편집 viewport와 상주 에셋이 엇갈린다.
- **후속**: Sandbox 원천 모드(게임 호스트 — UE `-game` 비쿠킹은 판으로 바꾼다)의 짝 테이블은 준비자가 색인에서 짝을 지어 주는 단계로 남긴다(LZ5d6 — 쓰는 곳이 생기면). Standalone 실행에 미리보기 언어를 언어 인자(`--culture=` — 8.3절 처음 언어 고르기)로 넘기는 것은 LZ5e다(그 프로세스는 게임 호스트라 LZ5d4대로 판을 쓴다).
- **시험**: `EngineAssets_AssetCultureEditorEngine`(에디터 Engine은 ko 공급자에도 횟수 0·원본 2·Info 없음), `EngineAssets_EditorSourceDisabledOrAbsent`(원문 공급자 — 매니페스트 모드는 서비스가 있어도 Initialize 뒤와 프레임 뒤 횟수 1), 원천 모드 0은 `EngineAssetsEditorSourceTests.cpp` 앞 시험(LZ5d4).

**LZ11 구현 규칙**(2026-12-26 — 에셋 그룹별 언어. 자막은 한국어, 음성은 영어로 두는 게임의 음성 언어 옵션이다)

```json5
// 프로젝트의 Config/Engine.json5
{ "AssetCultureGroups": { "groups": [ { "name": "Voice", "types": ["SoundWave"] } ] } }
```

```cpp
assets->SetAssetGroupCulture("Voice", "en");   // 다음 로드부터 음성은 영어 판(원본), 글과 텍스처는 화면 언어
assets->SetAssetGroupCulture("Voice", "");     // 다시 화면 언어를 따른다
```

- **UE 대응**(5.8): 그룹은 `[Internationalization.AssetGroupClasses]`(그룹=클래스), 언어는 `[Internationalization.AssetGroupCultures]`(그룹=언어)와 `SetCurrentAssetGroupCulture`·`ClearCurrentAssetGroupCulture`다. 클래스는 정확히 같은 것만 맞는다(`EnginePackageLocalizationCache.cpp` `FindAssetGroupPackages` — `bRecursiveClasses = false`).
- **자리**: EngineAssets다. 언어별 판을 고르는 곳이 여기뿐이고(LZ5d4) 문구 해석은 그룹을 모른다. UE는 `FInternationalization`에 두지만 읽는 곳은 패키지 cache뿐이다.
- **LZ11a 해석 표**: `LocalizedAssetRedirects::Build(pairs, requested, typeCultures, entries)`를 더한다. `typeCultures`는 `AssetTypeCulture { TypeId type; CultureTag culture; }` 목록이고, 원본 항목(`entries` — 매니페스트의 `AssetId` 순 항목)의 대표 타입이 목록에 있으면 그 언어로 사슬을 고른다. 나머지는 `requested`다. 지금의 `Build(pairs, requested)`는 빈 목록으로 이것을 부른다. 고른 언어의 판이 없으면 원본이고 화면 언어의 판으로 가지 않는다(UE와 같다. 영어 음성을 골랐는데 한국어 음성이 나오면 안 된다).
  - pseudo 언어는 그 타입만 원본이다. 화면 언어가 pseudo여도 그룹 언어는 그대로 쓴다.
  - 오류: 그룹 언어도 `requested`와 같은 검사를 받는다(표에 없는 언어 Unsupported 등). 같은 타입이 두 번이면 InvalidArgument, 짝의 원본이 `entries`에 없으면 CorruptData다. 실패하면 앞 표 그대로다.
  - `AssetManager::SetAssetCulture(culture, typeCultures)`가 이것을 쓴다. 규칙과 오류는 한 인자 판과 같다.
- **LZ11b 설정과 API**(EngineAssets):
  - 프로젝트 설정 `AssetCultureGroupSettings`(Branch `Engine`, Section `AssetCultureGroups`, Project Settings 화면에 나온다): `groups`(`name`, `types` — 타입 도구 이름이나 TypeId 텍스트. `ParseClassReferenceText`로 엔진 시작 때 한 번 푼다, ERD133과 같다)와 `cultures`(`UserConfig` — 그룹 이름 → 언어 태그, `{ "Voice": "en" }`. 플레이어가 고른 값이 사용자 층에 저장된다). struct는 EngineAssets에 있고 그래서 이 모듈이 리플렉션 모듈이 된다(`HostSettings`는 `RegisterSettings`와 타입 등록이 모두 있는 모듈의 타입만 미리 올린다). `groups`는 시작 때만 읽는다(`RestartRequired`).
  - 그룹 이름은 ASCII 대소문자를 가리지 않는다(UE `FName`). 빈 이름, 같은 이름 둘, 풀 수 없는 타입, 두 그룹에 든 타입은 프로젝트 설정의 잘못이라 Error를 남기고 엔진 시작이 실패한다(ERD134와 같다. UE도 모르는 클래스는 Fatal이다. 두 그룹에 든 클래스는 UE가 경고 뒤 앞 것을 쓰지만 어느 쪽인지 조용히 고르지 않는다).
  - `cultures`의 모르는 그룹이나 쓸 수 없는 언어, 대소문자만 다른 같은 그룹의 둘째 줄은 플레이어 환경이라 Warning 뒤 그 줄만 뺀다(화면 언어를 따른다). 설정이 실행 중 바뀌면 다음 프레임 시작에 다시 맞춘다. 표를 짓지 못하면 앞 언어를 두고, 그 설정 값은 다음에 설정이 바뀔 때 다시 읽는다.
  - `--culture=`가 있으면 시작 때의 `cultures`를 쓰지 않는다(UE — 언어를 덮은 단계보다 낮은 설정은 보지 않는다. `--culture=ja`로 확인할 때 음성도 `ja`다). 그 뒤 설정을 바꾸면 따른다.
  - `SetAssetGroupCulture(group, culture)`: 설정보다 먼저인 실행 중 값이다. 그 그룹의 설정 값이 바뀌면 설정 값이 된다(다른 그룹의 변경에는 남는다). 빈 값이면 화면 언어를 따른다. 다음 프레임이 아니라 바로 표를 다시 짓는다. 설정에는 저장하지 않는다(저장하려면 설정을 바꾼다). 오류: 모르는 그룹 NotFound, 태그 문법 InvalidArgument, 표에 없는 언어 Unsupported, 다른 스레드 WrongThread, 에디터 Engine·원천 모드 Unsupported. 실패하면 그대로다.
  - `AssetGroupCulture(group)`: 그 그룹이 쓰는 언어다(따로 고르지 않았으면 화면 언어, 텍스트 언어를 아직 보지 못했으면 원문 언어).
  - 화면 언어가 바뀌어도 그룹 언어는 지킨다. 이미 로드한 에셋은 그대로다(6.5절 언어를 바꿀 때). 한 프레임에 여럿이 바뀌어도 표는 한 번 짓는다.
- **LZ11c 도구**: 쿠킹은 바꾸지 않는다(판은 `CookSettings::cultures`대로 모두 들어간다). `text-check --assets`의 빠진 판 목록도 그대로다.
- **에디터**: 에디터 Engine과 원천 모드는 판을 쓰지 않으므로 그룹 언어도 걸지 않는다(LZ5d5).

### 6.6 앱 묶음의 문구(LZ16)

OS가 앱을 실행하기 전에 보여 주는 문구다: 아이콘 아래의 앱 이름, 권한 창의 이유. 실행 파일의 catalog로는 바꿀 수 없으므로 패키저가 플랫폼 형식으로 넣는다. UE는 앱 이름을 설정(`ApplicationDisplayName`·`BundleDisplayName`) 하나로 받고 언어마다 다른 이름은 프로젝트가 플랫폼 파일을 손으로 둔다. Rocks는 다른 문구와 같은 번역 파일을 쓴다.

**LZ16 구현 규칙**(2026-12-26)

- **선언**: 빌드 규칙에 `Loc(키, 원문, note: "...", maxChars: N)`으로 적는다(`using static Rocks.Build.PackageText;`). 자리는 `AndroidPackage.DisplayName`, `IosPackage.DisplayName`·`MicrophoneUsageDescription`이다. `DisplayName`이 없으면 모듈 이름이다.

  ```csharp
  AndroidPackage = new AndroidPackage("com.studio.game", DisplayName: Loc("Game.AppName", "My Game", note: "Name under the app icon."))
  ```

- **모으기**: text-sync가 모듈 폴더의 `.Build.cs`도 읽는다(7.3절 — C++과 같은 lexer). 그 모듈의 문구가 되고 번역·검사·내보내기가 코드 문구와 같다. 이름 붙은 인자 `note:`·`maxChars:`는 빌드 규칙의 꼴이다. `PackageText.Loc(`처럼 한정한 호출과 `=>` 뒤도 읽는다. 원문 인자가 리터럴이 아니면 오류다.
- **원문**: 서식 인자(`{`·`}`)와 제어 문자는 빌드 입력 검증 오류다. `''`는 따옴표 하나다(5.2절).
- **번역 고르기**: 패키저(`PackageTextTranslations`)가 `Engine/Content/Localization/<언어>/*.json5`를 읽는다. catalog(7.6절)와 같이 확정했고(`accepted`) 지금 원문을 번역한(`translatedFrom`) 것만 넣는다. 나머지 언어는 원문이 보인다. catalog가 진단하고 버리는 것은 묶기를 멈춘다: 깨진 파일, 폴더·파일 이름과 다른 머리(`format`·`culture`·`domain`), `"tools"`가 아니거나 원문 언어 파일이 아닌 곳의 `use`(7.6절 "파일 머리"), 정규화하지 않은 언어 폴더 이름(세 글자 언어와 지역의 옛 코드는 별칭 표가 커서 여기서 보지 않는다 — text-check가 알린다), 한 언어의 두 파일에 있는 키(상태와 무관), 모르는 필드(머리 포함), 모르는 `state`, `text`가 있는 `state: new`, `translatedFrom` 없는 `text`, 서식 인자가 든 번역, `maxChars`를 넘는 번역. 문구가 `en` 파일에 같은 원문으로 없어도 멈춘다 — text-sync를 돌리지 않았거나 모으지 못하는 꼴(생성자 직접 호출)로 적은 것이다.
- **Android**: `res/values/strings.xml`(원문)과 언어마다 `res/values-b+<태그>/strings.xml`의 `app_name`을 aapt2로 묶고 manifest `android:label`이 가리킨다. `he`·`id`·`yi`는 옛 코드(`iw`·`in`·`ji`) 폴더도 쓴다(Android는 지금 버전도 자원을 옛 코드로 바꿔 찾는다). `no`는 자기 번역이 없는 `nb`·`nn` 폴더도 쓴다. 글자는 `formatted="false"`다(`%`를 서식으로 보지 않게).
- **iOS**: `Info.plist`에 원문을, 언어마다 `<태그>.lproj/InfoPlist.strings`에 `CFBundleDisplayName`·`NSMicrophoneUsageDescription`을 쓴다. `no`는 Android처럼 자기 번역이 없는 `nb`·`nn`에도 쓴다. `CFBundleName`은 모듈 이름 그대로다.
- **원문 언어 판**: 번역이 하나라도 있으면 `en` 판도 함께 쓴다. 없으면 OS가 영어를 첫째로 고른 사용자에게 다음 선호 언어의 번역을 보인다. 번역이 하나도 없으면(지금) 언어 폴더를 만들지 않는다.
- **범위 밖**: 게임 프로젝트의 묶음(엔진 빌드만 묶는다 — 생기면 프로젝트의 번역 폴더를 넘긴다), Windows 실행 파일의 버전 자원(제품 이름 자원이 아직 없다), 스토어 등록 문구(스토어가 자기 화면·형식으로 받는다 — 엔진 산출물이 아니다).
