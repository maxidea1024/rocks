# 머티리얼 에디터(MaterialEditor) 설계

## 9. Palette와 노드 만들기(ME3)

노드를 만드는 길을 UE 5.8과 같게 갖춘다: Palette 탭에서 끌어 놓기, 키를 누른 채 누르기, 선을 끌다가 키 누르기, 여기에 붙이기. 새 노드의 첫 값도 UE와 같게 한다. 여러 그래프 편집기가 함께 쓰는 부분은 [NodeGraph 11.4.13절](../NodeGraph/11-ModulesAndView/11.4.13-NG6ePalette.ko.md)이 정한다.

### 9.1 UE 근거

| 항목 | UE 코드 | 동작 |
|---|---|---|
| Palette 구성 | `SMaterialPalette::Construct` | 위에 "Category: " 글과 콤보(All·Expressions·Functions), 아래에 검색이 있는 분류 나무. 처음부터 모두 펼친다 |
| 목록 | `UMaterialGraphSchema::GetPaletteActions` | Functions가 아니면 노드와 New Comment, Expressions가 아니면 머티리얼 함수 |
| 행 | `SMaterialPaletteItem` | 아이콘, 이름, 오른쪽 끝에 그 노드를 만드는 키 |
| 다시 모으기 | `SMaterialPalette::RefreshAssetInRegistry` | 머티리얼 함수 에셋이 생기거나 지워지거나 이름이 바뀔 때 |
| 키로 만들기 | `FMaterialEditor::OnSpawnGraphNodeByShortcut`, `FMaterialEditorSpawnNodeCommands` | 키를 누른 채 그래프를 왼쪽 버튼으로 누르면 그 자리에 노드가 생긴다. 키 표는 `[MaterialEditorSpawnNodes]`다 |
| 선을 끌다가 키 | `SGraphPanel::OnKeyDown` | 핀 하나에서 선을 끄는 동안 키를 누르면 커서 자리에 노드가 생기고 그 핀과 이어진다. 재경유 노드면 이어서 끌기가 계속된다 |
| 첫 값 | `UMaterialEditingLibrary::CreateMaterialExpressionEx`, 식 생성자 | 9.2절 MEN5–MEN7 |

### 9.2 결정

- **MEN1 자리.** Palette는 오른쪽 옆줄 탭이고 접힌 채 시작한다(1.1절). Window 메뉴로 여닫는다.
- **MEN2 분류 콤보.** All·Expressions·Functions다. Functions에는 머티리얼 함수 에셋이 하나씩 들어가고, 끌어 놓으면 그 함수를 부르는 노드가 생긴다. 고른 분류는 창을 닫으면 잊는다(UE와 같다).
- **MEN3 New Comment.** 이름은 선택과 상관없이 늘 "New Comment"다. 끌어 놓으면 그 자리에 빈 주석을 만들고 이름 칸을 연다.
- **MEN4 키 표.** UE 기본값 그대로다. 조합 키가 함께 눌려 있으면 만들지 않는다. 키는 Editor Preferences의 단축키에서 바꿀 수 있다.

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
  - Layer Stack의 배경 층은 Layer Parameters 탭(ME9)과 함께 넣는다.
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
- **MEN9 여기에 붙이기.** 빈 곳 오른쪽 클릭 메뉴에 "Paste Here"가 있다. 메뉴를 연 자리에 붙인다. 클립보드에 그래프 조각이 없으면 흐리다.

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
- EditorMaterial: 키 표의 키마다 만들어지는 종류, 조합 키가 눌렸을 때, 분류마다 보이는 항목, 함수 에셋이 생기고 지워질 때.
- self-test: Palette를 열고 검색해 끌어 놓은 노드가 생기고 undo로 사라지는지 본다. 펼친 모습과 검색한 모습을 `MaterialPalette`·`MaterialPaletteSearch`로 캡처해 직접 본다. 좁은 폭에서 이름과 키 글자가 겹치지 않는지도 본다.
