# 입력 액션 계층 — 9. 편집기(IA6c)

[목차](README.ko.md)

## 9. 편집기

입력 액션·입력 컨텍스트·진동 효과 에셋을 Strata에서 만들고 고치는 화면이다. UE 5.8.4의 `InputEditor` 모듈(`Engine/Plugins/EnhancedInput/Source/InputEditor`), 키 고르기 칸(`Engine/Source/Editor/UnrealEd/Private/SKeySelector.cpp`), 진동 효과의 에셋 정의(`AssetDefinition_ForceFeedbackEffect.cpp`)에 해당한다.

상태: 설계(2026-12-27). IA6c1은 끝났다(2026-12-27). IA6c2–IA6c6과 매핑 목록 복사·붙여넣기는 코드가 끝났다(2026-12-28). 창 확인(IA6c7)이 남았다(9.10절).

### 9.1 범위

| UE 기능 | Rocks | 절 |
|---|---|---|
| 에셋 종류 셋(Input Action, Input Mapping Context, Force Feedback Effect)과 만들기 | 종류 등록과 만들기 함수 | 9.3 |
| 고른 액션으로 Input Mapping Context 만들기 | 같은 메뉴 항목 | 9.3 |
| 매핑을 액션마다 묶어 보이기, 더하기·지우기·비우기·액션 바꾸기·끌어서 순서 바꾸기 | 매핑 배치 | 9.4 |
| 매핑 목록 복사·붙여넣기 | 같다. 커브 에셋 번호까지 옮긴다 | 9.4 |
| 키 고르기 칸(분류 트리, 검색, 눌러서 고르기) | `InputKeyBox` | 9.5 |
| 매핑 아래에 액션의 트리거·모디파이어를 읽기 전용으로 보이기 | 같다 | 9.4 |
| 매핑 이름(리바인딩 저장 키) 검사 | 같다 | 9.7 |
| 진동 효과 재생·멈춤 | 에셋 미리 보기(`AssetPreview`) | 9.8 |
| 에셋의 파생 클래스 고르기 창 | 없음 — 세 클래스는 `final`이다 | |
| 트리거·모디파이어 기본값 설정 화면 | 없음 — 종류가 내장 enum이라 설정할 클래스 기본값이 없다(IAD2) | |
| 옛 입력 자동 전환 | 없음 — 옛 입력이 없다 | |
| Combo 트리거의 키 칸 잠금 | 없음 — Combo 트리거가 없다(UE도 폐기 예정으로 표시했다) | |
| 에디터에서 입력 액션을 평가하는 서브시스템 | 없음 — 쓰는 도구가 없다. 필요한 도구가 생기면 따로 정한다 | |

### 9.2 모듈과 창

- 모듈은 `Engine/Source/Editor/EditorInputActions`다(RocksStrata 9.3절). 셸 뒤에 싣는 에디터 기능 모듈이고 `StrataFeatureModules` 목록에 더한다.
- UE는 이 에셋들을 전용 창 없이 Details 창 하나로 연다. Rocks도 창 내용은 공용 Details 하나다. 다만 셸의 일반 에셋 창에 맡기지 않고 창을 등록한다(`ShellExtensions::RegisterAssetEditor`). 행 단추가 창의 문서와 편집 명령(`AssetDetailsArgs::document`·`commands`)을 써야 하는데, 클래스 배치 등록부의 함수는 상태가 없어 닿지 못한다(IAD21).
- 입력 컨텍스트 창에는 배치 객체 `InputContextLayout`이 산다. `AssetDetailsArgs::instanceLayouts`로 건다. 액션과 진동 효과의 창에는 따로 배치가 없다. 다르게 보일 것이 필드의 값 칸뿐이라 모듈이 그 칸을 Inspector에 등록한다(`RegisterInputFieldCells` — 9.6·9.7절). 그래서 어느 창에서나 같은 칸이다.
- 창 셋 모두 커브 정리(`InputCurveCleanup` — 9.6절)를 문서에 건다. 창 내용의 `release`가 보기, 배치, 정리의 차례로 놓는다.
- 값 쓰기는 두 길이다.
  - 필드 하나를 고치는 일은 Inspector의 보통 행이 한다(되돌리기·복사·편집 조건·Transaction 제목이 그대로다).
  - 여러 필드를 함께 고치는 일(9.4절 액션 바꾸기, 9.6절 커브 에셋)은 `EditCommands::EditFields` 하나로 한다. undo 하나로 묶인다.

**숨은 필드.** `InputContext::actions`·`curveAssets`, `InputAction::curveAssets`, `HapticEffectAsset::curveAssets`에는 `Edit`를 주지 않는다. `EditFields`는 여러 필드를 함께 고치는 명령이면 노출하지 않은 필드도 받으므로 편집 계층은 이 목록을 `data`와 한 명령으로 고친다. 일반 Details에는 나오지 않으므로 slot 번호나 하위 객체 액션이 어긋날 길이 없고, 배치가 따로 숨길 것도 없다.

### 9.3 에셋 종류와 만들기

| 타입 | 표시 이름 | 만들기 메뉴 | 색 |
|---|---|---|---|
| `InputAction` | Input Action | Input | 노랑 |
| `InputContext` | Input Context | Input | 노랑 |
| `HapticEffectAsset` | Haptic Effect | Input > Haptics | 노랑 |

- `InputAction`과 `InputContext` 줄은 셸 테이블(`ShellAssetKinds.cpp`)에서 이 모듈로 옮긴다(Loc 키는 그대로). `HapticEffectAsset`은 새 줄이다. 지금은 종류가 없어 Asset Browser에 형식 이름이 나오지 않는다.
- 아이콘은 SVG 세 장이다: `AssetBrowser/InputAction.svg`, `InputContext.svg`, `HapticEffect.svg`. 그림은 넣었고(2026-12-28), 종류 등록에서 잇는다.
- 만들기는 `EditorAssetSession::CreateAsset`이다. `InputAction`과 `InputContext`는 기본값이고, `HapticEffectAsset`은 채널 없이 시작한다(UE와 같다).
- **Create an Input Context**: 액션 하나 이상을 고른 문맥 메뉴의 항목이다. 첫 액션의 폴더에 `{첫 액션 이름}Context`로 만들고(이미 있으면 숫자를 붙인다. 액션이 엔진 콘텐츠면 `/Game`이다), 고른 액션마다 빈 키 매핑 하나를 넣는다. 에셋 브라우저에서 이름을 지어 만든다. 계산과 만들기는 `InputContextCreation`이다. 고른 것에 다른 형식이 섞이면 항목이 없다(UE도 형식별 메뉴다). UE는 `IA_`·`IMC_` 접두어를 바꾸지만 Rocks에는 접두어 관례가 없다.

### 9.4 매핑 배치(`InputContextLayout`)

`data.bindings`와 `data.profileOverrides[i].bindings`를 같은 모양으로 보인다. 필드 행 대신 사용자 정의 묶음을 만든다.

```
Mappings                                       [+] [비우기]
  ▾ [Jump            ▾ ⟲ 🔍]                   [+] [x]
      ▸ [⌨][Space Bar            ▾]            [x]
      ▸ [🎮][Gamepad Face Button Bottom ▾]     [x]
  ▾ [Move            ▾ ⟲ 🔍]                   [+] [x]
      ...
Mapping Profile Overrides
```

규칙(괄호는 UE `ActionMappingDetails.cpp`의 함수다):

1. **묶기**: 바인딩을 액션 id로 묶는다. 묶음 순서는 그 액션이 처음 나온 차례다. 묶음 안은 배열 순서다(`RebuildGroupedMappings`). 액션이 비어 있는 바인딩(id 0)도 묶음 하나다("None").
2. **더하기(머리)**: 액션과 키가 빈 바인딩 하나를 끝에 더한다. 마지막 바인딩의 액션이 비어 있으면 꺼지고 툴팁이 까닭을 말한다(`CanAddNewActionMapping`).
3. **비우기(머리)**: 바인딩을 모두 지운다.
4. **묶음의 더하기**: 그 액션의 바인딩 하나를 배열 끝에 더하고 묶음을 펼친다.
5. **묶음의 지우기**: 그 액션의 바인딩을 모두 지운다.
6. **행의 지우기**: 바인딩 하나를 지운다.
7. **액션 바꾸기**: 묶음의 바인딩을 모두 고른 액션으로 바꾼다. 그 액션의 묶음이 이미 있으면 합쳐지고 알림을 띄운다("'{Action}' already has mappings in this context. They were combined."). UE는 이 알림을 묶음 자신 안에서만 찾아서 실제로는 뜨지 않는다. Rocks는 배열 전체에서 찾는다.
8. **순서 바꾸기**: 행은 같은 묶음 안에서만 끌어 옮긴다. 그 액션이 차지한 배열 자리들 안에서만 돌리므로 다른 액션의 바인딩과 묶음 순서는 그대로다. 묶음은 묶음끼리 옮긴다. 위나 아래에만 놓는다. 묶음을 옮기면 배열을 묶음 순서로 안정 정렬한다. UE는 행을 옮길 때 두 원소를 맞바꾸는데(`SwapItems`), 두 칸 넘게 옮기면 사이의 순서가 뒤집힌다. Rocks는 뽑아서 넣는다. 끄는 사이에 화면이 다시 지어지면 놓지 못한다(적어 둔 번호가 다른 매핑일 수 있다).
9. **펼친 행**: 트리거, 모디파이어, 액션의 트리거·모디파이어(읽기 전용, 비면 보이지 않는다), `settingBehavior`, `mappingSettings` 차례다. 앞의 둘과 뒤의 둘은 필드 경로 행(`InspectorCustomRow::field`)이라 배열 편집이 그대로 된다. 액션의 행은 다른 패키지의 객체라 필드 경로 행을 쓸 수 없다. 배치가 요약 글을 만든다(`InputRuleText` — 예: "Hold (0.5 s), Released"). 여덟 개를 넘으면 나머지는 수만 적는다("…, and 3 more"). 행 이름은 "Action Triggers", "Action Modifiers"다.
10. **순서와 뜻**: 바인딩 순서는 같은 키를 나누는 규칙(4.2절)에 쓰이므로 순서 바꾸기는 보이는 것만 바꾸는 일이 아니다. UE와 같다.

**`actions` 맞추기**: 바인딩은 액션을 실효 id로 적고 액션 객체는 `actions`가 붙잡는다(2.7절). 모든 매핑 편집(`InputContextEditing`)은 `data`와 `actions`를 한 명령으로 고치고 끝에 같은 함수를 부른다(`SyncContextActions`). 더할 액션은 편집을 시작하기 전에 연다.
- 바인딩(기본·프로필)이 가리키는 액션이 `actions`에 없으면 더하고, 아무 바인딩도 가리키지 않는 원소와 중복은 뺀다. 남는 원소의 순서는 그대로다.
- 하위 객체 액션(대표 에셋이 아닌 것)은 가리키는 바인딩이 없어도 빼지 않는다. 빼면 객체를 잃는다.
- 이 함수는 객체를 만지지 않는 순수 계산(`ContextActionPlan` — 남길 원소 번호와 더할 액션 id)과 쓰기로 나눈다. 계산을 따로 시험한다. 같은 객체의 되풀이와 null 원소도 뺀다. chord 대상만으로는 남기지 않는다(바인딩이 없는 액션은 평가되지 않아 결과가 같다).
- 더할 id의 에셋이 없으면(목록에서 이미 빠진 하위 객체 액션 등) 그 id만 건너뛰고 편집은 이어 간다. 바인딩은 지우지 않는다. 묶음 머리는 id와 경고를 보이고, 모으기 검증도 그 바인딩을 거부한다(2.7절).

**액션 고르기 칸**은 공용 에셋 칸(`InspectorObjectEntryBox`, `InputAction`만)이다. 고른 에셋은 편집 집합에서 열린다. 지우면 그 묶음은 "None"이 된다.

색인에 없는 액션은 칸 아래에 까닭과 id를 보인다. 컨텍스트 안에 저장된 액션과 찾을 수 없는 액션을 가른다.

**다시 짓기**: 문서의 revision, 다른 객체의 편집과 undo·redo, 에셋 색인의 변경(이름 바꾸기)마다 줄의 구성을 글로 적어 앞의 것과 견준다. 적는 것은 읽기 전용 여부, 바인딩의 액션과 수, 액션의 이름과 요약이다. 달라졌을 때만 `RefreshRequest`를 부른다. 이 컨텍스트나 그 `actions`의 액션이 들지 않은 편집은 견주지도 않는다. 트리거 같은 필드 경로 행의 값은 Inspector가 스스로 갱신한다. 다시 짓기 전에 만든 줄의 동작은 버린다.
- 키와 프로필 이름은 구성이 아니다. 줄을 둔 채 키 칸과 이름만 고치고, 검색에 쓰는 이름은 Inspector가 다시 묻는다(`InspectorCustomGroup::currentName`). 다시 지으면 입력을 잃기 때문이다. 이름을 치고 바로 단추를 누르면 글상자가 초점을 잃으며 이름을 확정하는데, 그때 줄이 바뀌면 누르던 단추가 사라진다. 키를 고른 직후에 칸이 없어지면 눌린 키의 되풀이와 뗌이 다른 요소로 간다.
- 접힌 묶음에 매핑을 더하거나 묶음의 액션을 바꾸면 그 묶음을 한 번 펼친다(`InspectorCustomGroup::expandOnBuild`). 매핑의 펼침은 묶음 안의 차례를 따른다. 앞의 매핑을 지우거나 순서를 바꾸면 펼침은 그 자리에 남는다.

**상한**: Inspector의 묶음 320개(`InspectorMaxCustomGroups`), 행 2560개(`InspectorMaxCustomRows`)를 넘는 것은 보이지 않고 그 수를 경고 줄로 알린다("{Count} more entries are not shown because the list is too long."). 액션이 몇 개면 매핑 약 310개까지 보인다. 짓기에 실패하면 까닭을 줄로 보인다. 배치 함수가 실패를 돌려주면 Inspector가 필드 숨김까지 되돌리므로, 숨긴 뒤의 실패는 성공으로 끝낸다. 원래의 필드 행은 어느 때도 나오지 않는다(`actions`와 어긋나게 고칠 수 있다).

**프로필**: "Mapping Profile Overrides" 묶음에 프로필마다 묶음 하나가 있다. 안에는 프로필 이름 행과, 기본 목록과 같은 모양의 매핑 목록이 있다. 더하기, 지우기, 모두 지우기가 있고 순서는 바꾸지 않는다.

**복사·붙여넣기**: 매핑 목록의 머리(기본 목록과 프로필마다의 목록)를 오른쪽 클릭하면 Copy와 Paste가 있다. 목록 통째로 오가며, 다른 컨텍스트에도 붙인다(`InputMappingClipboard`).
- 클립보드 글은 JSON이다: `{"inputMappings":[…],"curveAssets":["guid",…]}`. 매핑은 리플렉션 글 형식(`reflection_text`) 그대로다.
- 붙여넣기는 그 목록을 통째로 바꾼다. 다른 목록은 그대로다. undo 하나다.
- slot은 `curveAssets`의 번호라 컨텍스트가 바뀌면 뜻을 잃는다. 그래서 쓰는 커브의 id를 함께 적고, 붙일 때 대상의 목록에 넣거나 이미 있는 원소를 찾아 번호를 다시 적는다. 열 수 없는 커브는 slot을 비우고 경고를 남긴다.
- 액션은 실효 id로 적혀 있어 그대로 옮긴다. 대상에 없는 액션은 `actions`에 더한다. 에셋이 아닌 액션이나 찾을 수 없는 액션도 매핑은 남기고, 묶음 머리가 까닭을 보인다.
- Paste는 클립보드가 이 형식이고 문서를 고칠 수 있을 때만 켜진다. 글을 읽지 못하면 아무것도 바꾸지 않고 알린다. 하위 객체를 가리키는 Soft 참조가 메타데이터에 있으면 글로 옮길 수 없어 Copy가 실패하고 알린다.

### 9.5 키 고르기 칸(`InputKeyBox`)

매핑 행의 키 칸이다. 매핑 배치가 만든다. 배치가 `data`의 필드 행을 숨기므로 `InputBinding::key`를 필드의 값 칸으로 등록하지는 않는다.

- **모양**: 앞에 듣기 단추(지금 키의 종류 아이콘), 뒤에 콤보다. 콤보를 열면 검색 칸과 분류 트리가 나온다(트리 300×400, UE와 같다. 검색 칸과 여백은 그 밖이다).
  - 열면 검색 칸이 초점을 가진다. 지금 키의 분류만 펼쳐지고 그 키가 골라져 있다. 분류를 누르면 접거나 편다.
  - 아이콘은 직접 만든 SVG다(`Engine/Content/Editor/Icons/InputKey`의 `Gamepad`·`Keyboard`·`Mouse`·`Touch`·`Gesture`). 빈 키와 여러 값은 키보드 아이콘이다.
- **분류**: Gamepad, Keyboard, Mouse, Touch, Gesture 차례다. UE는 앞의 셋을 고정하고 나머지를 나온 차례로 둔다. 비우는 항목("None")은 맨 끝이다. 분류 안에서는 축이 버튼보다 앞이고(UE 등록 차례), 그다음은 엔진 enum의 차례다.
- **이름**: 키보드·마우스 버튼·패드 버튼은 UiCore의 `KeyDisplayName`·`MouseButtonDisplayName`·`GamepadButtonDisplayName`이다. 마우스 축·패드 축·터치·제스처 이름은 이 모듈이 `Loc`으로 가진다.
- **검색**: 공백으로 나눈 낱말이 모두 이름에 들어 있어야 한다. 큰따옴표로 묶은 것은 한 낱말이다. 대소문자는 가리지 않는다. 낱말의 가운데도 맞는다("space"는 Backspace에도 맞고, 목록에서 앞선 그것이 먼저다 — UE와 같다). 보이는 언어의 이름만 보고, 분류 이름은 보지 않는다. 검색 중에는 분류가 펼쳐진다. 처음 맞는 키가 골라져 있고 Enter가 그것을 고른다.
  - 검색 칸에서 위·아래는 초점을 둔 채 고른 줄을 옮긴다(Rocks가 더한 것). 찾는 동안에는 분류를 건너뛴다. 찾는 글이 없으면 분류도 지나고, 분류에서 Enter는 접거나 편다.
  - 맞은 구간을 강조한다. 속성 격자의 강조를 공용으로 옮겨 쓴다(ToolElements `Filtering/WordHighlight.h`).
- **듣기**: 단추를 누르면 다음 입력을 키로 받는다. 키보드 키, 마우스 버튼, 휠(`MouseWheel`), 패드 버튼, 절댓값 0.5를 넘은 패드 축을 받는다. 포커스를 잃으면 그만둔다. 듣는 동안 아이콘 색이 바뀐다.
  - Escape도 키로 받는다(UE와 같다). 그만두려면 단추를 다시 누르거나 초점을 옮긴다(다른 창으로 가거나, 다른 요소가 초점을 가져감). UE는 이때 왼쪽 버튼을 키로 받는다. Rocks는 듣기 단추 위의 왼쪽 버튼만 그만두기로 보고, 칸 밖에서 누른 버튼은 키로 받는다.
  - 받은 입력은 다른 요소로 가지 않는다(에디터 구간의 입력 전처리기). 받은 마우스 버튼은 뗌까지, 받은 키보드 키는 되풀이와 뗌까지 삼킨다. 예외 둘: 알림을 받은 쪽이 칸을 떼면 그 뒤는 삼키지 않는다(매핑 배치는 떼지 않는다). 글자 사건은 전처리기에 오지 않아 초점을 가진 요소(듣기 단추)로 간다. 단추를 누른 사용자의 입력만 받는다.
  - 칸이 읽기 전용이 되면 듣기를 그만둔다. 메뉴를 연 사이에 읽기 전용이 되었으면 골라도 알리지 않는다(UE `CanChangeKey`).
  - 터치는 키로 받지 않는다. 터치하면 그만두고, 그 터치는 닿은 요소로 간다. 듣기 단추를 터치해도 그만둔다. 터치 키는 목록에서 고른다.
  - 셸 창에는 패드를 읽는 `GamepadBackend`가 없다. 그래서 듣는 동안만 이 모듈이 만들어 프레임마다 읽는다(`InputGamepadLink`, 구현은 `PlatformGamepadLink`). 진동 재생(9.8절)도 같은 접점을 쓴다. 접점은 한 번에 한 곳만 연다(다른 곳이 열었으면 `Busy`이고, 듣기는 패드 없이 한다). 재생과 듣기는 접점을 따로 만든다. 패드가 없는 플랫폼에서는 로그를 남기고 키보드와 마우스만 듣는다.
  - 패드마다 처음 본 상태가 기준이다. 그때 눌려 있던 버튼은 받지 않고, 기울어 있던 축은 임계 아래로 내려온 뒤부터 받는다. 버튼이 축보다 먼저이고, 축이 여럿이면 가장 많이 기운 것이다.
- **모르는 이름**: Rocks 키 집합에 없는 이름(가져온 UE 키 등)은 글자 그대로 보이고 경고 아이콘과 툴팁("The engine does not know this key, so the mapping is ignored.")을 붙인다. 고르기 전에는 바꾸지 않는다. 경고 아이콘은 듣기 단추의 아이콘 자리에 놓는다(UE와 같다).
- **여러 대상**: 값이 다르면 "Multiple Values"다.
- **알림**: 보이던 키를 다시 고르면 알리지 않는다. 모르는 이름이거나 여러 값이면 늘 알린다. 칸은 값을 쥐지 않는다. 쓰는 쪽이 트랜잭션으로 쓰고 다시 보인다.

키 목록·분류·검색 판정(`InputKeyCatalog`)과 듣기 판정(`InputKeyListener`)은 UI 없는 계산으로 두고 시험한다. 화면은 `InputKeyBox`(칸), `InputKeyListenButton`(듣기 단추), `InputKeyPicker`(메뉴)다.

### 9.6 액션·커브를 가리키는 칸

- **Chord Action**(`InputTrigger::chordActionId`): Guid 글자 대신 에셋 칸(`InspectorAssetEntryBox`, `InputAction`만)이다. 고르면 실효 id를 적는다. 에셋이 아닌 id는 칸 아래에 까닭을 보인다. 컨텍스트가 하위 객체로 담은 액션이면 "This is an action stored inside the context ({Id}), not an asset."이고, 어디에도 없으면 "The action {Id} cannot be found. Choose another action."이다. 둘 다 바꾸거나 비울 수 있다. 대상마다 다르면 "Multiple Values"다(커브 에셋 칸도 같다).
- **ChordBlocker**: 종류 콤보에서 뺀다(UE도 편집기에서 숨긴다). enum 열거자에 `Hidden`을 준다. 데이터에 이미 있으면 콤보가 그 이름을 보인다(Inspector의 enum 칸 공통 규칙 — 숨김 값은 빈칸이 아니라 이름이고, 고를 수만 없다).
- **커브 에셋**: `ResponseCurveUser`의 X·Y·Z와 진동 채널에 에셋 칸(`FloatCurveAsset`)을 둔다. 고르면 `curveAssets`에 넣고(이미 있으면 그 번호) slot 번호를 적는다. 비우면 slot을 `NoCurveAssetSlot`으로 하고 인라인 커브가 다시 쓰인다. 칸은 커브 필드의 행에 있고 목록과 slot을 한 편집으로 쓴다(RocksStrata 29장 ST6d21).
  - 인라인 커브는 아직 화면에서 고칠 수 없다(`TangentCurve`의 멤버에 `Edit`가 없다 — 공용 커브 편집기가 생기면 이 행 아래에 붙인다). 그동안 에셋이 없는데 인라인 키가 있으면 칸 아래에 "Uses the curve stored in this asset ({Count} keys)."를 보인다. 칸이 비어 보여도 평가는 그 커브를 쓰기 때문이다.
  - slot이 목록 밖을 가리키면 칸은 "Missing Asset"이고, 오류 이름과 함께 다시 고르거나 비우라고 알린다. 컨텍스트 전체의 모으기가 거부되는 상태라 칸에서 풀 수 있어야 한다.
  - 목록에 원소를 더할 때(고르기·붙여넣기) 그 새 번호를 이미 가리키던 다른 slot은 비우고 경고를 남긴다(`TryAddInputCurve`). 그대로 두면 깨진 slot이 고르지 않은 커브를 가리킨다.
  - 칸으로 값을 쓴 뒤에는 이름과 알림을 바로 다시 맞춘다(`AssetNote::Update`). 단추가 초점을 쥔 칸은 Inspector가 다시 보이지 않는다.
- **적힌 slot은 모두 쓰는 것이다.** 모디파이어의 종류를 응답 커브가 아닌 것으로 바꿔도 slot은 남는다(다른 매개변수처럼 종류를 되돌리면 그대로 나온다).
- **`curveAssets` 정리**: 아무 slot도 쓰지 않는 원소는 빼고 남은 slot 번호를 당긴다(`CurveSlotPlan` — 순수 계산과 쓰기로 나눈다. 원소를 하나 뺄 때마다 번호를 당겨 중간에 실패해도 slot이 맞다). 남은 원소가 Hard 참조로 함께 쿠킹되는 것을 막는다. 커브를 놓는 편집은 커브 칸 말고도 많으므로(모디파이어·채널·매핑·프로필 지우기, 붙여넣기) 편집마다 부르지 않고, 창이 연 문서의 Transaction이 닫히기 직전에 한 번 한다(`TransactionClosingListener`). 그래서 정리도 그 편집의 undo에 든다. 기록부는 모든 에셋 문서가 나눠 쓰므로 이 에셋을 실제로 바꾼 Transaction에서만 한다(`TransactionHistory::HasOpenEdit`). 남의 편집, 바꾼 것 없는 Transaction, 취소, 읽기 전용 문서는 건드리지 않는다. 정리하지 못하면 경고만 남긴다. 데이터는 여전히 맞고 다음 편집이 다시 정리한다.
- slot 필드(`responseXAsset` 등)는 번호 그대로 화면에 내지 않는다.

### 9.7 매핑 이름 검사

`PlayerMappingSettings::name`은 리바인딩을 저장하는 키다. 겹치면 두 매핑의 저장이 섞인다.

- 이름 칸은 입력하는 동안 검사하고, 맞지 않으면 칸 아래에 까닭을 보이고 확정하지 않는다. Enter는 친 글과 까닭을 두어 고쳐 칠 수 있게 하고, 초점을 잃으면 앞 이름으로 돌아간다(RocksStrata 29장 ST6d22).
- 거부: 1023 byte를 넘는 이름(UE `NAME_SIZE`와 같다. Rocks 이름 풀에는 이름 하나의 상한이 없다), 다른 곳에서 쓰는 이름("Name is already in use by '{Asset}'").
- "다른 곳"은 편집 집합에 열린 `InputAction`·`InputContext` 객체다. UE도 메모리에 있는 설정 객체만 본다(`FindMappingByName`). 빈 이름은 검사하지 않는다. 저장 때 검증이 막는다(2.7절).
- 검사는 `InputMappingNames`(UI 없는 계산)가 한다. 글이 바뀔 때마다 편집 집합의 이름을 새로 모아 묻는다. 칸이 열려 있는 동안 다른 창이 이름을 바꿀 수 있기 때문이다.
  - 컨텍스트가 담은 하위 객체 액션의 이름도 센다. 알리는 에셋은 그 컨텍스트다.
  - 같은 컨텍스트의 다른 바인딩과 프로필 바인딩도 다른 곳이다. `Override`가 아니라서 지금 쓰지 않는 설정의 이름도 센다. 다시 켜면 겹친다(UE도 메모리의 설정 객체를 모두 본다).
  - 바꾸지 않은 이름은 이미 겹쳐 있어도 막지 않는다. 고른 매핑이 여럿이면 새 이름 하나를 나눠 가질 수 없으므로 거부한다("Several mappings cannot share one name"). 고르지 않은 곳이 그 이름을 쓰면 그 에셋을 알린다.
  - 대소문자를 가린다. 저장된 키를 찾는 비교(`InputUserSettings`)와 같다. UE의 이름은 가리지 않는다.
- UE의 끄기 CVar 둘은 `input.editor.validate_mapping_names`(기본 켬) 하나로 둔다.

### 9.8 진동 효과

- 창은 채널 목록 하나다. 채널의 `curve`는 공용 커브 행을 쓴다.
- **재생·멈춤**: 툴바와 에셋 문맥 메뉴에 Play·Stop을 두고 종류에 `AssetPreview`를 준다(Space 키와 타일의 재생 단추). 한 번에 하나만 재생한다. 창에서 열려 있으면 저장하지 않은 값으로 재생한다.
- 재생기는 `HapticPlayer`이고, 매 프레임 합친 모터 값을 첫 번째로 연결된 패드에 쓴다. 끝나거나 멈추거나 에디터가 포커스를 잃으면 0을 쓴다. 연결된 패드가 없으면 알림을 띄운다("Connect a gamepad to play the haptic effect."). UE는 조용히 아무 일도 하지 않는다.
- 재생기는 `HapticPreviewPlayer`다(UI 없음). 규칙:
  - 시작할 때 고른 패드를 끝까지 쓴다. 앞 번호의 패드가 나중에 연결되어도 옮기지 않는다. 그 패드가 끊기면 멈춘다.
  - 시작할 때 0을 한 번 쓴다. 진동이 없는 backend는 여기서 `Unsupported`로 드러난다. 재생하는 척하지 않는다.
  - 값은 시작할 때 복사한다. 재생 중에 고친 값은 다음 재생에 쓰인다.
  - 커브 에셋 slot은 시작하기 전에 평탄화한다. 남아 있으면 `InvalidArgument`다. 편집 집합에 연 값은 lease가 없으므로 객체에서 바로 읽는 `CopyHapticEffect(registry, access, object, out)`가 평탄화한다.
- 모터에 쓰는 길: 셸 창에는 `platform::GamepadBackend`가 없다. 재생하는 동안만 이 모듈이 직접 만든다(`InputGamepadLink::SetMotors`).
  - 재생을 시작할 때 `GamepadBackend::Create`로 만든다. 프레임마다 `Poll`을 먼저 부르고(이벤트는 버린다) `SetMotors`를 부른다. `Poll`을 거치지 않은 패드는 연결되지 않은 것으로 본다.
  - 멈춤, 끝남, 모듈 종료에서 0을 쓰고 지운다. 창을 닫아도 재생은 이어진다(UE와 같다). 에셋 브라우저에서 시작한 재생과 구별하지 않는다.
  - `Create`가 `Unsupported`나 `DependencyFailed`인 플랫폼에서도 단추는 켜져 있고, 누르면 알림이 까닭을 말한다. 만들어 보기 전에는 알 수 없고, 단추를 그리려고 패드를 열지 않는다.
  - Tryout이 도는 동안에는 재생을 막는다. 게임의 `GamepadBackend`와 같은 패드에 쓰면 서로 덮는다(각자 바뀐 값만 쓴다). 재생하던 것은 Tryout이 시작할 때 멈추고, 도는 동안 누르면 알림이 까닭을 말한다.
- 셸과 잇는 것은 `HapticPreview`다. 에셋을 편집 집합에서 열어 값을 읽고, 셸 프레임 확장이 단조 시계로 나아가게 한다. 첫 프레임은 시각만 정하고, 쉬는 동안 흐른 시간은 세지 않는다. 재생하는 동안만 셸에 프레임을 청한다. 실패는 모두 "{Name} could not be played" 알림이고 아랫글이 까닭이다.

### 9.9 실효 id(IAD20)

2.8절은 "`id`가 0이 아니면 그것, 0이면 AssetId"였다. `id`를 적은 에셋을 복제하면 두 에셋의 실효 id가 같아지고, 편집기가 복제할 때 `id`를 0으로 되돌리기로 했다. 그러나 복제는 명령(`asset-duplicate`)과 파일 도구에서도 일어난다.

**결정**: 대표 에셋의 실효 id는 늘 AssetId다. `id` 필드는 대표가 아닌 객체(코드로 만든 객체, 하위 객체 액션)만 쓴다.
- 복제가 겹치지 않는다. 되돌릴 필드가 없으므로 모든 복제 길에서 맞다.
- 고정된 id가 필요하면 에셋을 만들 때 AssetId를 정한다(`--asset-id`).
- 하위 객체 액션은 복제해도 `id`가 그대로라 사본의 바인딩이 이어진다. 원본과 같은 액션으로 취급된다.
- 대표 에셋에 0이 아닌 `id`가 적혀 있으면 모으기가 Warning을 낸다. 조용히 무시하지 않는다. 문구에 고치는 방법(0으로 두기)을 적는다. 모을 때마다 내며 한 번으로 줄이지 않는다(진동 큐는 재생마다 난다 — 편집기는 이 필드를 쓰지 않아 옛 데이터나 도구로 적은 값에서만 생긴다).
- 버린 대안: `id`에 `DuplicateTransient`를 주기. 하위 객체 액션의 `id`도 0이 되어 사본의 바인딩이 끊긴다.

### 9.10 단계와 시험

| 단계 | 내용 | 시험 |
|---|---|---|
| IA6c1 | 데이터: 실효 id 규칙(9.9절), `ChordBlocker` 숨김(숨김 값의 이름 표시 포함), 순수 계산(`InputBindingGroups`·`InputBindingOrder`·`ContextActionPlan`·`CurveSlotPlan` — 모듈 `EditorInputActions`) | 대표·하위 객체·코드 객체의 실효 id, 복제한 액션·컨텍스트·진동의 id가 다름, 하위 객체 액션이 든 컨텍스트 복제 뒤 모으기, 계산마다 빈 입력·중복·하위 객체·프로필만 가리키는 액션·두 칸 넘는 옮기기 |
| IA6c2 (코드 끝, 2026-12-28 — `InputEditorRegistration`, 창 확인은 IA6c7) | 모듈, 종류 셋과 만들기, 창 셋, 아이콘, 고른 액션으로 컨텍스트 만들기 | 등록·해제 순서와 실패 되돌리기, 만든 에셋의 내용, 이름 겹침, 섞인 선택, 셸 테이블과 겹치지 않음 |
| IA6c3 | `InputKeyCatalog`·`InputKeyBox` | 모든 `InputKeySlotCount` 키가 목록에 한 번씩, 이름이 비지 않고 겹치지 않음, 검색 낱말·따옴표, 듣기(키·버튼·휠·패드 버튼·축 임계·포커스 잃음·다시 누름·터치·읽기 전용·누르고 있는 키·이미 열린 접점), 모르는 이름, 여러 값 |
| IA6c4 | IA6c4a 매핑 편집 계층(`InputContextEditing` — 코드 끝, 2026-12-28), IA6c4b 매핑 배치(9.4절, `InputContextLayout` — 코드 끝, 2026-12-28, 창 확인과 실제 끌어 놓기는 IA6c7) | 규칙 1–10마다 양성·음성, undo·redo 뒤 화면과 `actions`, 프로필 매핑, 합쳐짐 알림, 액션 이름 변경 |
| IA6c5 (코드 끝, 2026-12-28 — `RegisterInputFieldCells`·`InputCurveCleanup`, 창 확인은 IA6c7) | Chord Action·커브 에셋 칸, 매핑 이름 검사 | 실효 id 쓰기, 하위 객체 id와 없는 id의 알림, slot 쓰기·비우기·번호 당기기, 모디파이어를 지운 뒤 정리, 이름 겹침·길이·자기 이름 |
| IA6c6 (코드 끝, 2026-12-28 — `HapticPreview`, 실제 패드와 창 확인은 IA6c7) | 진동 재생 | 재생·멈춤·바꿔 틀기·끝남·포커스 잃음의 모터 값 시간열(패드 대역), 패드 없음 알림, 저장하지 않은 값, Tryout 중 막기, 메뉴와 툴바 |
| IA6c7 (검사 코드 끝, 2026-12-28 — `InputWindowCheck`, 실제 창에서 돌려 화면을 보는 일이 남음) | 화면 확인 | 창 셋의 self-test와 스냅숏(밝은·어두운 테마), UE 화면과 견주기 |

- 창의 self-test(IA6c7)는 셸 self-test의 에셋 창 테이블(`EditorWindowSelfTestRows`)에 세 종류를 올리고, 내용은 `InputWindowCheck`가 본다. 액션과 진동은 규칙과 채널을 채우고 커브 칸을 줄마다 스크롤해 확인한 뒤 화면을 남긴다. 컨텍스트는 실제 포인터와 키로 매핑과 묶음 끌어 옮기기, 키 목록 열기, 듣기, 지우기와 undo를 보고, 끝에 줄을 모두 펼쳐 Chord Action의 액션 칸을 본다. 매핑 이름 칸은 플레이어 설정을 켜야 생겨 창 없는 시험이 맡는다. 진동은 재생하지 않는다(연결된 패드가 울린다). 같은 검사를 창 없이 앱에 올려 돌리는 시험도 둔다.
- 시험은 시계를 쓰지 않는다. 재생은 dt를 준다.
- 구현 기준은 Strata ME7–ME9 묶음 뒤의 트렁크다. 그 묶음이 `InspectorCustomRow`에 필드를 더하고(`nameWarning`, `acceptsAsset` 등), 묶음의 tag를 범주 안에서 유일하게 한다. 묶음 tag는 액션 id로 짓는다. IA6c1의 데이터와 순수 계산은 그 묶음과 겹치지 않아 먼저 할 수 있다.

### 9.11 결정

| ID | 항목 | 결정 | 근거·버린 대안 |
|---|---|---|---|
| IAD20 | 실효 id | 대표 에셋은 늘 AssetId, `id`는 대표가 아닌 객체만(9.9절) | 모든 복제 길에서 맞다. 버린 대안: 편집기에서 0으로 되돌리기(명령줄 복제를 놓친다), `DuplicateTransient`(하위 객체 액션이 끊긴다) |
| IAD21 | 창 | 창 셋을 등록하고 공용 Details에 상태 있는 배치를 건다 | 행 단추가 창의 문서와 명령을 쓴다. 버린 대안: 셸 일반 창 + 클래스 배치 등록부(상태가 없어 여러 필드 편집을 할 수 없다) |
| IAD22 | `actions` | 매핑 편집마다 바인딩에서 다시 맞춘다 | 사용자가 목록을 따로 관리하지 않는다(UE는 매핑이 객체를 바로 가리킨다). 버린 대안: 저장 때 맞추기(저장 전 Tryout이 어긋난다) |
| IAD23 | 행 옮기기 | 뽑아서 넣기 | UE의 맞바꾸기는 두 칸 넘게 옮기면 사이의 순서를 뒤집는다 |
