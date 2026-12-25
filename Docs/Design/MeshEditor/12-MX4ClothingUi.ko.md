# 메시 편집기(MeshEditor) 설계

## 12. MX4 — 천 화면(Details Clothing 콤보, Clothing 탭)

상태: MX4b·MX4c 구현(개정 38), MX4a 구현(개정 106). 3장 MXC4·MXC6 가운데 viewport 없이 되는 부분의 세부다. 데이터 함수는 MX3(`ClothingEditing.h`)이 이미 갖췄다. UE 근거의 줄임말은 P = `PersonaMeshDetails.cpp`, CS = `SClothAssetSelector.cpp`, CT = `SClothPaintTab.cpp`, TM = `TabManager.cpp`, DD = `FDockingDragOperation.cpp`(모두 UE 5.8)다.

### 12.1 UE 동작

1. **섹션 행의 Clothing 콤보**(P 6746행 뒤). 항목은 "None"과 천마다·천 LOD마다 "{이름} - LOD{번호}"이고, 콤보를 열 때마다 다시 만든다. 보이는 글은 섹션에 묶인 천과 `LodMap[메시 LOD]`다. 고르면 "Persona editor: Section cloth changed" 하나로 지금 천을 끊고 새 천을 묶는다. 묶지 못하면 끊은 상태로 남고 글은 "None"이다.
2. **Details의 Clothing 범주**(P 6697–6790행). 천마다 묶음 하나다. 머리는 이름 칸 "Index [ {번호} ]"와 값 칸 천 이름이고, 처음부터 펼쳐져 있다. 그 아래 한 행에 천 LOD마다 "LOD {n}"·"Simul Verts"·"Fixed Verts"·"Sim Triangles"·"Bone Weights" 표가 있다.
3. **Clothing 탭**(CT). 여백 4의 스크롤 상자에 천 선택기, 고른 천의 Details가 차례로 있다. 천을 고르지 않았으면 Details는 기본값을 흐리게 보인다. 칠하기 설정은 칠하기 모드일 때만 끝에 붙는다(MX6).
4. **천 선택기**(CS). 펼침 영역 셋이다.
   - "Clothing Data": 머리에 "Add Clothing" 단추와 LOD 콤보("LOD{n}", 천을 골랐을 때만 보임)가 있다. 목록은 최소 높이 100, 하나만 고르고, 비면 "No Assets Available"이다. 이름은 칸 안에서 고친다. 문맥 메뉴 "Actions"는 Rename, Delete, "Delete LOD{n}"(LOD가 둘 이상일 때), Rebuild Asset Parameter Masks, 내보내기다.
   - "Masks": 천을 골랐을 때만 보인다. 머리에 더하기 단추(도움말 "Add a Mask")가 있다. 열은 켜기(폭 40)·Name(0.5)·Target(0.3)이고, 비면 "No masks available"이다. 대상이 None이면 켜기 체크가 꺼져 있다. 문맥 메뉴 "Actions"는 Set Target, Delete, Copy From Mask, Copy From Vertex Color다.
   - "Mesh Proxy Deformer": Use Multiple Influences, Search Radius(0 이상, 슬라이더 0–1000, 여러 영향을 켰을 때만), Smooth Transition이다.
5. **고르기.** 천을 고르면 LOD 0과 마스크 0, LOD를 고르면 마스크 0을 고른다. 목록을 다시 만들면 고른 천을 지키고 LOD는 남은 수로 줄인다.
6. **탭이 열리는 자리.** 배치에 자리가 없는 탭은 새 떠 있는 창에 열린다(TM 1705–1880행). 그 창의 부모는 편집기 창이다(TM 767–783·1838행). 패널 탭은 자기 편집기의 독 영역에만 붙는다(DD 242–245행).

### 12.2 결정

- **MXD26 에셋 창의 탭도 창 밖에 띄운다.** 지금은 주 창의 패널만 뜬다. 에셋 창 독 영역은 독 창 제어(`DockWindowController`)에 붙어 있지 않고, 떠 있던 탭은 늘 주 창으로 돌아간다. 2장 MXD4가 정한 대로 하려면 이 기반이 먼저다(12.3절). 모든 에셋 편집기가 함께 쓴다.
- **MXD27 천 고치기는 모두 `EditFields` 한 번이다.** 고칠 필드는 `clothing`이고, 바인딩을 바꾸는 명령은 `sourceLods`(LOD의 `clothBindings`)도 함께 밝힌다. 데이터 함수는 쓰기 함수 안에서 부르고, Transaction 제목은 MXC3 테이블이다. 실패하면 메시는 그대로이고 Warning 로그와 알림을 낸다. 콤보의 묶기 실패만 끊은 상태로 남긴다(MXC4).
- **MXD28 고른 천·LOD·마스크는 창의 상태 객체가 쥔다.** `ClothingState`는 고른 것, 문서에서 읽은 천의 사본(`ClothSnapshot`), 바뀜 알림, 편집 명령(`ClothEditing`)을 갖는다. Clothing 탭·천 Details가 읽고, 뒤 단계(칠하기 — MX6, 미리보기 — MX7)도 같은 것을 읽는다. 실행 취소 대상이 아니다. 탭을 닫아도 창이 살아 있는 동안 남는다.
- **MXD29 천 Details는 세부 공장을 한 번 더 쓴다.** 대상은 같은 메시 객체이고, 인스턴스 배치가 메시의 모든 필드를 숨긴 뒤 고른 천의 칸을 필드 경로 행(`clothing[i].config.…`)으로 넣는다. 값 칸·편집 조건·실행 취소·공유 설정 퍼뜨리기(MXC13)를 새로 만들지 않는다.
- **MXD30 뒤 단계 항목은 넣지 않는다.** Add Clothing(15.4절 — 더함), Rebuild Asset Parameter Masks(15.2절 — 더함), Copy From Vertex Color(15.3절 — 더함)는 MX7에서 기능과 함께 더한다. 눌러도 아무 일도 없는 단추를 두지 않는다.

### 12.3 MX4a — 에셋 창의 떠 있는 탭

ToolElements `DockWindowController`와 EditorFramework `ShellAssetEditors`가 한다. 독 쪽 계약은 UiToolkit 33.24절이다.

1. **독 묶음.** `Attach(window, area)`로 붙인 영역마다 집(home)이 된다. 거기서 떠난 창은 같은 집을 갖는다.
   - 떠 있는 창이 닫히면 탭은 닫힌 채 집 영역의 등록으로 돌아간다. 주 창에서 띄운 패널의 동작은 그대로다.
   - 탭은 같은 집의 영역에만 놓인다(UE DD 244행). 다른 편집기 창 위에 놓으면 새 떠 있는 창이 된다.
   - OS owner는 집의 창이다. 주 창의 탭이면 지금과 같다.
   - 탭 id는 집 안에서만 하나다. 메시 창이 둘이면 "Details" 탭도 둘이다. `RevealTab`·`IsTabOpen`·`CloseTab`은 집 창을 받는다. 접는 사이드바에 든 탭도 그 대상이다.
2. **집 창이 닫히면** 배치 저장, 내용 release, 떠난 창 닫기와 탭 돌려놓기 차례다. 탭을 닫으면 치던 칸이 초점을 잃으며 값을 확정하는데, 내용이 놓인 뒤라 닫히는 문서를 고치지 않는다. 떠 있는 창만 닫을 때는 문서가 살아 있으므로 치던 값이 확정된다. 한 번에 하므로 release 뒤에 탭 내용이 다른 창에 남지 않는다. 창을 닫기 전의 확정은 떠 있는 창의 칸까지 함께 한다. 닫기 물음이 창을 살려 두면(적용하지 않은 값 — 33.15절) 떠 있는 창도 그대로다. 에디터 끝내기를 거둔 때도 같다.
3. **명령.** 떠 있는 창에서도 Ctrl+Z·Ctrl+S와 편집기 명령이 그 에셋에 듣는다. `Attach`가 창 열림 알림을 받고, `ShellAssetEditors`가 새 창의 Application에 그 에셋의 명령 목록(Generic·AssetEditor·편집기 목록)을 단다. 내용을 놓을 때 같은 창에서 뗀다. 편집기 코드는 `DockManager::InvokeTab`·`IsOpenInGroup` 등으로 띄운 탭까지 본다. 그래서 `AssetEditorContent::docks`는 공유 참조다.
4. **Window 메뉴.** `OpenEditorTab`이 셸 패널(STD167)과 같은 순서로 연다: 열려 있으면 그 탭과 창을 앞으로, 닫힌 자리가 있으면 되살리기, 없으면 새 떠 있는 창이다. 크기는 1000×600(UE `FallbackWindowSize`)이다. 탭 항목은 띄운 탭도 처음 등록된 순서로 보인다(순서는 창을 열 때 적는다).
5. **창 자리.** 떠 있는 창의 자리·크기·배치는 편집기 배치 파일에 남는다(셸 패널과 같음 — UiToolkit 33.25절). 닫은 창의 탭을 다시 열면 그 자리에 열리고, 띄운 채 닫은 편집기를 다시 열면 떠 있던 창도 열린다. 그래서 배치는 떠 있는 창을 닫기 전에 저장하고, 편집기 창을 독 창 제어에 붙인 뒤에 되살린다. 사용자가 편집기 창에 붙인 자리는 탭을 닫은 뒤에도 배치 파일에 남는다(UiToolkit 33.19절 1). 배치 파일에 없는 탭은 기본 배치에 있던 탭이라도 새 창에 열린다(UE와 같다).

### 12.4 MX4b — Details

1. **콤보.** 스킨 메시 섹션 행의 Material Slot 아래에 "Clothing" 줄을 둔다(P 5626행 순서). 줄 모양과 여백은 다른 줄과 같다.
   - 항목과 글은 12.1절 1이다. 메뉴를 열 때 만든다. 한 항목은 천 번호와 천 LOD 번호를 갖고, 고를 때 이름이 아니라 번호로 묶는다. 메뉴가 열린 동안 문서가 바뀌었으면 Warning 뒤 아무 일도 하지 않는다.
   - `SetSectionCloth(lod, section, cloth, clothLod)`: 지금 바인딩과 같으면 기록이 없다. 다르면 쓰기 함수 안에서 `UnbindCloth` 뒤 `BindCloth`다. "None"이면 끊기만 한다.
   - 묶기 실패 알림은 MXC3의 두 글이다. 그 밖의 실패(메시 LOD가 이미 그 천의 다른 LOD를 쓰는 경우 등)는 UE처럼 알림 없이 Warning 로그만 남긴다(MXD27의 예외). 끊을 것도 없고 묶지도 못했으면 메시가 바뀌지 않았으므로 기록을 남기지 않는다.
   - 원본을 읽지 못한 LOD, 꺼진 섹션, 읽기 전용 문서면 콤보가 꺼진다.
   - `SectionState::cloth`(bool)를 천 번호와 천 LOD 번호로 바꾼다. 묶임이 바뀌면 행을 다시 짓지 않고 글과 Material Slot 콤보의 켜짐만 맞춘다.
2. **Clothing 범주.** 12.1절 2의 묶음을 천마다 넣는다. 지금 숨긴 `clothing` 필드 행은 계속 숨긴다. 통계는 시뮬레이션 메시에서 읽는다. Fixed Verts는 `ClothSimMesh::fixedVertexCount`(켜진 Max Distance 마스크의 값이 `ClothFixedVertexThreshold`보다 작은 정점 수)이고, Simul Verts는 나머지다. 천 편집 함수가 마스크를 바꿀 때마다 쿠킹과 같은 함수로 이 수를 다시 세므로 원본에서도 맞다. 마스크 값을 쓰는 뒤 단계(칠하기 — MX6)도 이 규칙을 지킨다.
   - 창이 좁아 통계 칸이 글보다 좁으면 칸 안에서 말줄임하고 전체 글을 툴팁으로 보인다. UE는 옆 칸과 겹친다.
   - 천이 없으면 범주가 없다.
   - 묶음 머리에는 값 칸이 없어, 머리 한 행 안에서 번호와 천 이름을 처음 열 비율(0.4:0.6)로 놓는다. 열 막대를 끌어도 따라가지 않는다.
   - 천이 32개를 넘거나 행 자리가 모자라면 넘친 천 대신 알림 행 하나와 Warning이다(보기의 묶음 수 상한이 64다).
   - 천 수·이름·LOD 수·통계가 바뀌면 다시 짓는다.

### 12.5 MX4c — Clothing 탭

파일은 `EditorMesh/Private/Clothing/`에 둔다.

| 파일 | 맡는 일 |
|---|---|
| `ClothingTab` | 탭의 수명. 처음 열 때 상태·Details·패널을 만들고 창이 닫힐 때 놓는다 |
| `ClothingState`, `ClothSnapshot` | 고른 천·LOD·마스크와 문서에서 읽은 값 |
| `ClothEditing`, `ClothNotice` | 편집 명령 부르기와 실패 알림 |
| `ClothingPanel` | 탭 내용의 배치, LOD 콤보, 마스크 더하기 단추 |
| `ClothList`, `ClothListRow` | 두 목록이 함께 쓰는 목록과 행(고르기, 칸 안 이름 바꾸기, 문맥 메뉴, F2·Delete) |
| `ClothDataList`, `ClothMaskList` | 천 목록과 마스크 목록 |
| `ClothDeformerSettings` | Mesh Proxy Deformer 세 칸 |
| `ClothDetailsLayout` | 천 Details의 경로 행 |
| `ClothingSelfCheck` | 셸 self-test |

1. **탭.** id `ClothPainting`, 글 "Clothing"이다(UE 도움말 "Tab for Painting Cloth properties"는 독 탭 등록에 도움말 자리가 없어 넣지 않는다). 스킨 메시 창만 등록하고 기본 배치에는 없다. UE처럼 새 창에 열린다(12.1절 6). 사용자가 편집기 창에 붙이면 그 자리를 기억한다. 처음 열 때 내용을 만들고, 닫아도 창이 쥔다.
2. **천 목록.** 행은 이름 하나다(`InlineEditableText`). F2, 고른 행을 다시 누르기, 메뉴 Rename으로 고친다. 확정하면 `RenameCloth`이고, 실제 이름(정리·고유화 뒤)이 보인다. 빈 이름과 "None"은 확정 전에 칸에 오류를 보인다.
   - Delete 키와 메뉴 Delete는 `DeleteCloth`, "Delete LOD{n}"은 `DeleteLastClothLod`다. UE처럼 묻지 않는다(실행 취소로 돌아온다).
   - LOD 콤보는 글 "LOD{n}", 항목 도움말 "Select LOD{n}"이다. 천을 고르지 않았으면 보이지 않는다.
3. **마스크 목록.** 열과 빈 글은 12.1절 4다. 켜기는 `SetClothMaskEnabled`, 이름은 `RenameClothMask`(빈 이름과 "None"은 칸에 오류)다. 대상 글과 Set Target 항목은 `ClothWeightTarget`의 표시 이름이다.
   - 더하기는 `AddClothMask` 뒤 새 마스크를 고르고 이름 편집을 시작한다. UE는 고르지 않는다. 바로 이름과 대상을 정하는 것이 보통이라 이렇게 한다.
   - Copy From Mask 하위 메뉴(묶음 "Masks")는 같은 천 LOD의 다른 마스크다. 다른 마스크가 없으면 항목이 꺼진다.
4. **Mesh Proxy Deformer.** 세 칸은 천 LOD의 필드라 `EditFields`로 쓴다. 숫자를 끄는 동안은 칸만 바뀌고 놓을 때 한 번 쓴다. 천을 고르지 않았으면 마스크 영역과 함께 보이지 않는다.
5. **천 Details.** `ClothDetailsLayout`이 범주마다 경로 행을 넣는다. 순서와 범주 이름은 필드 선언을 따른다: Physics Asset, 천 설정(`config`), 공유 설정(`sharedConfig`). 행은 리플렉션에서 뽑으므로 설정 칸이 늘어도 화면을 고치지 않는다.
   - 천을 바꿔 고르면 보기를 다시 짓는다. 고른 천이 사라지면 고르기부터 비운다. 옛 경로가 다른 천을 가리킨 채 남지 않는다.
   - 천을 고르지 않았으면 흐린 글 한 줄 "Select clothing data to edit its settings."다.
6. **문서가 바뀔 때**(실행 취소·재임포트·다른 화면의 편집). 상태는 천을 번호가 아니라 이름으로 다시 찾는다. 이름은 메시 안에서 하나다(`ValidateClothingSet`). 이름이 바뀐 편집은 상태가 새 이름을 함께 받는다. 실행 취소로 이름이 바뀌어 찾지 못하면, 천 수가 그대로일 때 같은 번호를 쓰고 아니면 비운다. LOD와 마스크 번호는 남은 수로 줄인다.
   - 이름을 고치던 칸은 항목 수와 목록의 주인(마스크 목록이면 천과 LOD)이 그대로면 남기고, 바뀌었으면 확정 없이 끝낸다. 행은 번호로 항목을 가리키므로 수가 바뀐 뒤 확정하면 다른 항목의 이름을 고칠 수 있다.
   - 열어 둔 문맥 메뉴와 LOD 메뉴의 항목은 메뉴를 연 뒤 천이 바뀌었으면 Warning 뒤 아무 일도 하지 않는다. 메뉴에 보인 번호가 다른 항목일 수 있다.
7. **고치던 칸이 있을 때 다른 항목을 누르면** 목록이 초점을 먼저 가져간 뒤 고르기를 바꾼다. 그래서 고치던 이름과 숫자는 옛 천에 확정되고, 이어지는 Delete·F2는 누른 목록에 듣는다. Application은 누름을 다 전달한 뒤에야 초점을 옮기므로, 이 순서를 지키지 않으면 값이 새로 고른 천에 쓰인다. 이름을 고치기 시작할 때도 목록이 먼저 초점을 가진다. 더하기 단추로 만든 마스크의 이름을 정한 뒤에도 Delete·F2가 그 마스크에 듣는다. 코드가 고르기를 바꿔 Search Radius의 대상이 달라졌으면 값을 버리고 Warning이다.
8. **읽기 전용 문서**면 고치는 단추·메뉴·칸이 모두 꺼진다. 고르기와 LOD 콤보는 된다.

### 12.6 UE와 다른 점

1. 마스크 더하기·켜기·이름 바꾸기와 Mesh Proxy Deformer도 실행 취소된다(3.2절 4).
2. 천을 고르지 않았을 때 Details는 기본값 대신 글 한 줄이다. Rocks의 천은 객체가 아니라 메시의 값이라 보일 기본 객체가 없다.
3. 마스크를 더하면 그 마스크를 고르고 이름 편집을 시작한다.
4. 천 Details의 행에는 기본값으로 되돌리는 화살표가 없다. 배열 원소를 지나는 경로 행의 규칙이다(Strata 29장 ST6d7).
5. 떠 있는 창의 자리는 12.3절 5를 따른다(개정 109부터 저장한다).
6. UE는 탭 전체가 스크롤 상자 하나다. Rocks는 위아래로 나누고 목록 영역과 Details가 저마다 스크롤한다. Details 격자가 보이는 행만 만들기 때문이다. 나눈 자리는 막대로 옮긴다.
7. 마스크 문맥 메뉴에 Rename이 있다. UE는 다시 누르기로만 이름을 고친다.

### 12.7 단계와 시험

| 단계 | 내용 |
|---|---|
| MX4a | 12.3절. 독 묶음, 에셋 창 연결, Window 메뉴로 새 창 열기 |
| MX4b | 12.4절. Clothing 콤보와 Clothing 범주 |
| MX4c | 12.5절. Clothing 탭 |

구현 순서는 MX4b → MX4c → MX4a였다. 셋 다 구현했다.

- **MX4a(EngineTests `ToolElements_DockWindow*`, EditorTests `AssetEditorHost_FloatingTab*`, 가짜 창):** 띄운 탭이 집으로 돌아감, 같은 id의 탭이 있는 에셋 창 둘이 섞이지 않음, 다른 집에는 놓이지 않음, 집 창을 닫으면 release와 함께 떠 있는 창도 닫힘, 닫기 물음에서 취소하면 떠 있는 창이 남음, 떠 있는 창에서 저장과 편집기 명령, 띄운 탭이 든 Window 메뉴의 순서, 띄운 창에서 치던 칸의 확정, 창 만들기 실패면 탭이 원래 자리에 남음. 주 창 패널 시험은 그대로 통과한다.
- **MX4b:** 항목 글, 묶기·바꾸기·끊기와 실행 취소·다시 실행, 이미 다른 LOD에 매핑된 천 LOD(알림과 "None"), 끊을 것이 없는 실패는 기록 없음, 열린 메뉴가 옛 문서를 가리킬 때, 읽기 전용, 천에 묶이면 슬롯 콤보 꺼짐, 통계 값.
- **MX4c:** 천·마스크 명령마다 값과 Transaction 제목과 실행 취소, 고르기 규칙(12.1절 5), 문서가 바뀐 뒤 고르기(12.5절 6의 갈래마다), 이름 오류 글, 같은 대상 마스크 끄기, 경로 행이 고른 천을 가리킴, 공유 설정이 모든 천에 퍼짐, 할당 실패마다 메시 그대로, 저장 뒤 다시 열어도 같음.
- **self-test:** 버려도 되는 프로젝트의 스킨 메시에 천 둘을 만들고 Clothing 탭을 열어, 천을 고르기 전과 마스크를 더한 뒤를 캡처한다. 탭은 새 창에 열리므로 그 창을 찍고, 칠하기는 편집기 창도 따로 찍는다. 빈 메시에는 섹션이 없어 섹션 콤보는 EditorTests가 본다. 그림은 직접 본다.
