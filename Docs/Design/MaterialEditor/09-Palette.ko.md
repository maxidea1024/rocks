# 머티리얼 에디터(MaterialEditor) 설계

## 9. Palette와 노드 만들기(ME3)

노드를 만드는 길을 UE 5.8과 같게 갖춘다: Palette 탭에서 끌어 놓기, 키를 누른 채 누르기, 선을 끌다가 키 누르기, 여기에 붙이기. 새 노드의 첫 값도 UE와 같게 한다. 여러 그래프 편집기가 함께 쓰는 부분은 [NodeGraph 11.4.13절](../NodeGraph/11-ModulesAndView/11.4.13-NG6ePalette.ko.md)이 정한다.

### 9.1 UE 근거

| 항목 | UE 코드 | 동작 |
|---|---|---|
| Palette 구성 | `SMaterialPalette::Construct` | 위에 "Category: " 글과 콤보(All·Expressions·Functions), 아래에 검색이 있는 분류 나무. 처음부터 모두 펼친다 |
| 목록 | `UMaterialGraphSchema::GetPaletteActions` | Functions가 아니면 노드와 New Comment, Expressions가 아니면 머티리얼 함수 |
| 함수 항목 | `UMaterialGraphSchema::GetMaterialFunctionActions`, `HasCompatibleConnection` | 라이브러리에 드러낸(`bExposeToLibrary`) 함수만, 라이브러리 분류마다 항목 하나씩. 노드 메뉴에도 나온다. 핀에서 끌었으면 그 핀과 이을 수 있는 함수만 |
| 함수 항목으로 만들기 | `FMaterialGraphSchemaAction_NewFunctionCall::PerformAction` | 호출 노드를 만들고 그 함수를 넣은 뒤 잇는다. 함수를 넣지 못하면 노드를 지운다 |
| 행 | `SMaterialPaletteItem` | 이름, 오른쪽 끝에 그 노드를 만드는 키. 아이콘 자리는 빈 그림(`NoBrush`)이다 |
| 다시 모으기 | `SMaterialPalette::RefreshAssetInRegistry` | 머티리얼 함수 에셋이 생기거나 지워지거나 이름이 바뀔 때 |
| 키로 만들기 | `FMaterialEditor::OnSpawnGraphNodeByShortcut`, `FMaterialEditorSpawnNodeCommands` | 키를 누른 채 그래프를 왼쪽 버튼으로 누르면 그 자리에 노드가 생긴다. 키 표는 `[MaterialEditorSpawnNodes]`다 |
| 선을 끌다가 키 | `SGraphPanel::OnKeyDown` | 핀 하나에서 선을 끄는 동안 키를 누르면 커서 자리에 노드가 생기고 그 핀과 이어진다. 재경유 노드면 이어서 끌기가 계속된다 |
| 첫 값 | `UMaterialEditingLibrary::CreateMaterialExpressionEx`, 식 생성자 | 9.2절 MEN5–MEN7 |

### 9.2 결정

- **MEN1 자리.** Palette는 오른쪽 옆줄 탭이고 접힌 채 시작한다(1.1절). Window 메뉴로 여닫는다. 서랍의 처음 폭은 창의 0.2다. UE는 0.14지만 우리 기본 창 폭에서는 노드 이름이 많이 잘린다.
  - 결과 노드(Material Output)는 문서에 늘 하나 있으므로 목록에 없다(`MaterialNodeFlags::HiddenFromPalette`). 함수 전용 노드는 머티리얼 등록부에 없어 나오지 않는다.
- **MEN2 분류 콤보.** All·Expressions·Functions다. 고른 분류는 창을 닫으면 잊는다(UE와 같다).
- **MEN2a 함수 항목.** Palette와 노드 메뉴(빈 곳, 끈 핀)에 머티리얼 함수가 나온다. 끌어 놓거나 고르면 그 함수를 부르는 노드가 생긴다.
  - 보이는 함수: `exposeToLibrary`가 켜지고 `usage`가 General인 함수다. 레이어와 혼합 함수는 UE에서 다른 클래스라 목록에 없다. 함수 인스턴스도 없다(UE와 같다).
  - 분류: `libraryCategories`마다 항목 하나다. 비었으면 "Uncategorized"다.
  - 이름: `userExposedCaption`이고, 비었으면 에셋 이름이다.
  - 툴팁: "Location: {폴더}" 다음 줄에 설명이다. 설명이 없으면 첫 줄만 보인다.
  - 핀에서 끈 메뉴: 그 핀과 이을 수 있는 함수만 나온다. 판정은 노드 메뉴의 다른 종류와 같은 연결 규칙(MaterialSystem 5.4절)이다. 함수의 출력 타입은 번역 때 정해지므로 입력 핀에서 끌면 출력이 있는 함수가 모두 나온다.
  - 고른 에셋(MEN7)은 넣지 않는다. 항목의 함수를 넣고, 함수를 읽지 못하면 노드를 만들지 않는다.
- **MEN2b 함수의 색인 태그.** 목록은 함수를 열지 않고 에셋 색인의 태그로 만든다. 드러낸 General 함수를 저장할 때 `MaterialFunction.Library`(값 "1"), `MaterialFunction.Category`(분류마다), `MaterialFunction.Caption`, `MaterialFunction.Description`, `MaterialFunction.Input`(입력의 핀 타입 이름마다), `MaterialFunction.Output`(출력이 있으면 "Any")을 남긴다. 레이어와 혼합은 드러내지 않아도 쓰임 `MaterialFunction.Usage`를 남긴다(15.8절). 값은 4 KiB까지이고 넘으면 글자 경계에서 자른다. 저장하지 않은 변경은 목록에 나오지 않는다. 이 태그가 생기기 전에 저장한 함수도 다시 저장해야 나온다.
- **MEN2c 다시 모으기.** 셸 에셋 알림(색인 revision — `AssetEditorArgs::assetEvents`)마다 함수 목록을 다시 모으고, 달라졌을 때만 Palette를 바꾼다. 그때 열려 있던 노드 메뉴는 닫는다.
- **MEN3 New Comment.** 이름은 선택과 상관없이 늘 "New Comment"다. 끌어 놓으면 노드 메뉴의 주석 항목과 같다: 고른 것이 있으면 그것을 감싸고, 없으면 그 자리에 빈 주석을 만든 뒤 이름 칸을 연다(UE `CreateNewMaterialExpressionComment`와 같다).
- **MEN4 키 표.** UE 기본값 그대로다. 조합 키까지 똑같아야 만든다. 만들기 동작은 NodeGraph GD-V106이 정한다.
  - 명령 셋은 `Strata.MaterialEditor.Nodes`이고 단축키 표에서의 범주는 "Material Editor - Spawn Nodes"다. 부모 셋이 없다. 누른 채 클릭하는 키라 편집 단축키와 겹쳐도 충돌로 보지 않는다(UE `FMaterialEditorSpawnNodeCommands`도 부모가 없다).
  - 키는 Editor Preferences의 단축키에서 바꿀 수 있다. 바꾸면 열린 창의 Palette 글자도 바로 바뀐다.
  - UE와 다른 것: 명령 이름은 노드 메뉴에 보이는 이름이다. UE는 클래스 이름("MaterialExpressionAdd")을 그대로 보인다.
  - 주석 키 C는 그래프 편집 셋의 명령이라 이 표에 없다. Palette의 New Comment 행에는 키 글자가 없다(UE와 같다).

  | 키 | 노드 | 키 | 노드 |
  |---|---|---|---|
  | A | Add | P | Panner |
  | B | BumpOffset | R | ReflectionVectorWS |
  | D | Divide | S | ScalarParameter |
  | E | Power | T | TextureSample |
  | F | MaterialFunctionCall | U | TextureCoordinate |
  | I | If | V | VectorParameter |
  | L | LinearInterpolate | 1 | Constant |
  | M | Multiply | 2·3·4 | Constant2Vector·3·4 |
  | N | Normalize | Shift+R | Reroute |
  | O | OneMinus | C | 주석(NG6b) |

- **MEN5 첫 배열 원소(MaterialSystem E15).** Custom은 이름 없는 입력 하나, Switch도 이름 없는 입력 하나, Operator는 연산의 항 수만큼이다.
  - Material Attribute Layers와 Layer Stack은 배경 레이어 하나다(`MaterialBackgroundLayer.h` — UE `AddDefaultBackgroundLayer`).
- **MEN6 그 밖의 첫 값.** TransformPosition은 Local에서 World로 만든다. DynamicParameter의 이름은 Param1–Param4다. 문서에 `parameterIndex`가 같은 노드가 있으면 그 노드의 이름 넷과 기본값을 가져온다. 이름을 덜 적은 노드면 나머지는 기본 이름이다.
  - UE와 다른 것: 그런 노드가 여럿이면 UE는 먼저 만든 노드, 우리는 id가 가장 앞선 노드를 본다(그래프가 노드를 id 순서로 둔다). 번호가 같은 노드는 값이 같아야 하므로 정상 문서에서는 결과가 같다.
- **MEN7 고른 에셋 넣기.** Asset Browser에서 고른 에셋이 새 노드에 맞으면 넣는다: 텍스처 노드에 텍스처, 함수 호출에 머티리얼 함수, 파라미터 컬렉션 노드에 컬렉션. 텍스처 노드는 샘플러 종류도 그 텍스처에 맞춘다(UE `AutoSetSampleType`). 맞지 않으면 빈 채로 만든다. Details에서 텍스처를 바꿀 때도 샘플러 종류를 맞춘다(UE `PostEditChangeProperty`). 이때 undo는 하나다.
  - 맞는지는 노드 종류의 에셋 역할(MaterialSystem의 에셋 참조 테이블)과 에셋의 타입으로 정한다. 텍스처 노드는 모양도 본다: Cube 노드에는 큐브 텍스처만 넣는다. TextureSample과 TextureObject는 모든 모양을 받는다.
  - 고른 에셋이 여럿이면 맞는 것 가운데 처음 것을 쓴다. UE는 고른 것의 첫 에셋만 보므로, 그것이 맞지 않으면 빈 채로 만든다.
  - UE와 다른 것: UE는 모양이 달라도 텍스처면 넣고 컴파일 오류를 낸다.
  - 에셋을 읽지 못하면 노드는 빈 채로 만들고 이유를 로그에 남긴다. 노드 만들기는 실패하지 않는다.
  - UE와 다른 것: 함수 호출은 함수 인스턴스도 받는다. UE는 새 노드에 함수만 넣지만, Details에서는 두 쪽 모두 인스턴스를 고를 수 있다.
  - 남은 것: UE의 텍스처 파라미터 노드는 고른 텍스처가 없으면 엔진 기본 텍스처(`DefaultTexture`)로 시작한다. 우리는 `/Engine`에 텍스처 에셋이 없어 빈 채로 만들고, 노드에 텍스처가 없다는 진단이 보인다. 엔진 기본 텍스처가 생기면 첫 값으로 넣는다.
- **MEN7a 함수 호출의 핀.** 함수를 고르면 호출 노드의 입출력 목록을 그 함수에서 읽어 채운다. 새 노드와 Details 모두 같다.
  - 목록은 번역기가 함수를 읽는 코드와 같은 함수로 만든다. 편집기에서 보이는 핀과 컴파일 결과가 어긋나지 않는다.
  - 함수 인스턴스를 고르면 부모를 따라가 바탕 함수에서 읽는다. 부모가 없거나 사라졌으면 읽지 못한 것이다.
  - 함수를 바꾸면 이름이 같은 핀의 연결은 새 핀으로 옮기고, 나머지 연결은 끊는다(UE `SetMaterialFunctionEx`). 이름은 UE처럼 대소문자를 가리지 않는다. 함수를 비우면 핀과 연결이 모두 없어진다. undo는 하나다.
  - 함수를 읽지 못하거나 핀 id가 겹치는 등 핀을 만들 수 없으면 Details의 편집을 거절하고 전 함수로 되돌린 뒤 알린다. 핀을 모르는 호출 노드를 남기지 않는다.
  - 자기 자신을 부르거나 돌아서 자기를 부르는 함수의 거절은 ME9에서 넣는다. UE도 함수를 편집할 때만 검사하고, 지금은 머티리얼만 편집한다.
  - 함수 에셋 자체가 바뀌었을 때 핀을 다시 읽는 것은 ME9다.
- **MEN8 읽기 전용 머티리얼.** 엔진 머티리얼 창에서도 Palette를 볼 수 있다. 끌어 놓으면 금지 커서가 뜨고, 키는 듣지 않는다.
- **MEN9 여기에 붙이기.** 빈 곳 오른쪽 클릭 메뉴에 "Paste Here"가 있다. 메뉴를 연 자리에 붙인다. 클립보드에 그래프 조각이 있을 때만 나온다(NodeGraph GD-V111).

### 9.3 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME3a | 새 노드의 첫 값. ME3a1은 노드 스키마가 정하는 값(MEN5·MEN6), ME3a2a는 새 노드에 고른 에셋 넣기(MEN7·MEN7a), ME3a2b는 Details에서 바꿀 때 | 메뉴로 만든 노드의 속성이 UE와 같음 |
| ME3b | 공용 팔레트와 Palette 탭(MEN1–MEN3, MEN8) | 분류·검색·끌어 놓기로 노드가 생기고 undo 하나 |
| ME3c | 키로 만들기(MEN4)와 팔레트 행의 키 글자, 여기에 붙이기(MEN9) | 누르기와 선 끌기 두 길 모두에서 노드가 생기고 undo 하나 |

### 9.4 시험

- MaterialSchema: 노드 종류마다 첫 값, 같은 `parameterIndex`가 없을 때와 여럿일 때, 맞는 에셋과 맞지 않는 에셋.
- 함수 핀: 정렬 순서, 이름으로 연결 옮기기, 비우기, 읽지 못하는 함수의 거절, 함수 인스턴스, undo 하나.
- 샘플러 종류: 노멀 맵·마스크·선형 색·큐브 등 텍스처 종류마다 번역기가 기대하는 값과 같다.
- Material: 함수의 색인 태그(드러낸 함수와 아닌 함수, 레이어 함수, 긴 설명, 입력 타입).
- EditorMaterial: 키 표의 키마다 만들어지는 종류, 조합 키가 눌렸을 때, 키를 바꾸면 만들기와 Palette 글자가 따라오는지, 분류마다 보이는 항목, 함수 에셋이 생기고 지워질 때, 핀 타입에 따른 함수 거르기, 함수 항목으로 만든 노드.
- self-test: Palette를 열고 검색해 끌어 놓은 노드가 생기고 undo로 사라지는지 본다. 펼친 모습과 검색한 모습을 `MaterialPalette`·`MaterialPaletteSearch`로 캡처해 직접 본다. 좁은 폭에서 이름과 키 글자가 겹치지 않는지도 본다.
