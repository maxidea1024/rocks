# 머티리얼 에디터(MaterialEditor) 설계

## 14. 조건별 보기와 플랫폼 통계 (ME8)

품질·기능 등급·정적 스위치에 따라 쓰이는 노드를 보는 Preview State, 번역한 셰이더 코드를 보는 HLSL Code 탭, 형식과 품질마다 셰이더의 크기를 견주는 Platform Stats 탭을 정한다.

### 14.1 하위 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ME8a | Preview State 콤보와 쓰이지 않는 노드의 그림 | 14.7절 ME8a 시험, 캡처 |
| ME8b | HLSL Code 탭 | 14.7절 ME8b 시험, 캡처 |
| ME8c | 셰이더 워커가 주는 통계, 고른 형식의 셰이더를 컴파일해 통계를 모으는 길 | 14.7절 ME8c 시험 |
| ME8d | Platform Stats 탭과 툴바 토글, 형식과 품질 고르기 | 14.7절 ME8d 시험, 표 값이 컴파일 결과와 같음, 캡처 |
| ME8e | HLSL Code 탭에서 형식과 품질을 골라 그 코드를 봄 | 14.7절 ME8e 시험, 캡처 |

ME8b부터는 그 단계를 시작할 때 이 장에 세부를 더한다.

### 14.2 UE 근거

- Preview State: `MaterialEditor.cpp` 1644–1673행, 2188–2240행(메뉴), 3298–3395행(노드 상태), 6921·7491행(다시 계산할 때), 이름과 툴팁은 `MaterialEditorActions.cpp` 98–107행
- 조건에 맞춰 걷기: `Material.cpp` 6676–6765행(`GetAllReferencedExpressions`), 6865–7155행(`RecursiveGetExpressionChain`)
- 그림: `SGraphNode.cpp` 638–680행, 1077행(띠), `MaterialGraphConnectionDrawingPolicy.cpp` 159–192행
- 플랫폼 통계: `MaterialStats.cpp`, `MaterialStatsCommon.cpp`, `MaterialStatsGrid.cpp`, `SMaterialEditorStatsWidget.cpp`

### 14.3 ME8a Preview State

툴바의 Clean Graph와 Hide Unrelated 사이에 서는 콤보다. 이름은 "Preview State", 툴팁은 "Preview the graph state for a given feature level, material quality, or static switch value."다.

| 묶음 | 항목 | 처음 값 |
|---|---|---|
| Quality Level | All, Epic, High, Medium, Low(하나만 고름) | All |
| Feature Level | All, Mobile, SM5, SM6(하나만 고름) | All |
| Switch Params | Hide Disabled(체크) | 꺼짐 |

고른 조건에서 결과에 쓰이지 않는 노드를 비활성 노드처럼 흐리게 그린다. 그래프와 미리보기의 셰이더는 바뀌지 않는다.

- **MED87 걷는 규칙은 Clean Up과 한 코드다.** `MaterialUsedNodes`가 MED62의 규칙대로 결과에서 입력 쪽으로 걷는다. Preview State는 여기에 조건(`MaterialGraphChoice`)을 준다. 조건은 스위치 노드에서 따라갈 입력만 줄인다.
  - Quality Switch는 고른 품질의 입력만 따라간다. 그 입력에 연결이 없으면 Default를 따라간다.
  - Capability Tier Switch(UE Feature Level Switch)도 같다. Mobile은 `ES3_1` 핀이다.
  - Hide Disabled를 켜면 Static Switch Parameter는 기본값이 고르는 쪽만 따라간다.
  - Static Switch는 Value에 이은 값이 정적으로 정해질 때만 한쪽을 따라간다. Static Bool과 Static Bool Parameter에 바로 잇거나 재경유를 거쳐 이은 것이다. Value에 연결이 없으면 노드의 `defaultValue`다. 그 밖에는(함수의 출력 등) 두 쪽을 모두 따라간다.
  - Value에 이은 노드는 쓰이는 노드다.
  - 조건을 고르지 않은 스위치와 다른 스위치(Render Path, Stage 등)는 입력을 모두 따라간다.
  - 접은 노드는 핀마다 가린다. 쓰이는 출력 핀의 안쪽만 걷고, 안에서 닿은 입력 핀의 바깥만 걷는다. Clean Up은 지금처럼 접은 노드를 통째로 본다. 조금 더 남기는 쪽이 안전하기 때문이다.
- **MED88 켜지는 때.** 품질이나 기능 등급을 골랐을 때, 또는 Hide Disabled를 켜고 문서에 위 정적 스위치 노드가 하나라도 있을 때다. 이때는 처음부터 결과에 이어지지 않은 노드도 흐려진다. 그 밖에는 모두 보통이다.
  - 결과 노드가 없으면 모두 보통이다.
  - 주석은 흐려지지 않는다.
- **MED89 그림은 비활성 노드와 같고 "Disabled" 띠만 없다.** 띠는 사용자가 노드를 껐다는 뜻이기 때문이다. `GraphCanvas::SetUnusedNodes(nodes)`가 받는다. 흐린 노드에 닿은 연결선은 쓰이지 않는 핀의 선과 같은 어두운 색이다(UE와 같다). 통과 핀의 선도 그렇다. 흐린 노드도 고르고 옮기고 이을 수 있다.
  - Hide Unrelated와 따로 기억한다. 둘을 함께 켜면 두 그림이 겹친다.
- **다시 계산할 때.** 고른 값이 바뀌거나 그래프가 바뀔 때다. 창의 프레임에서 한 번만 한다. 노드를 끄는 동안에는 미룬다. 계산하지 못하면 Warning을 남기고 모두 보통으로 그린다.
- **저장하지 않는다.** 창마다 처음 값으로 시작한다(UE와 같다).
- 라디오 항목은 누르면 메뉴가 닫힌다. Hide Disabled는 누르면 메뉴가 열린 채 바뀐다(UE 체크 상자와 같다).
- 명령 10개를 `Strata.MaterialEditor` 셋에 등록한다. 단축키는 없다.

### 14.4 ME8b HLSL Code 탭

- **MED90 탭.** 번역이 만든 머티리얼 셰이더 코드를 읽기 전용으로 보인다. Window 메뉴의 "HLSL Code" 탭이고 닫힌 채 시작한다. 열면 Stats와 같은 묶음에 선다. 품질과 형식은 Stats 탭과 같은 것이다(11장).
  - 위에 Copy 단추가 있다. 툴팁은 "Copies all HLSL code to the clipboard."다. 코드 전체를 복사한다.
  - 아래는 `ui::CodeEditor`다(UiToolkit 53.13절). 줄 번호와 구문 색이 있고, 고르기·복사·찾기(Ctrl+F)·줄 이동(Ctrl+G)을 쓸 수 있다.
  - 구문은 `ui::MakeHlslTokenizer`가 나눈다. 다른 HLSL 칸도 쓰도록 ToolElements에 둔다.
  - 번역 오류가 있으면 코드 대신 "Shader code is not available. See the Stats tab for the errors."를 보이고 Copy를 끈다. 오류를 고치면 보던 자리로 돌아온다.
  - 편집으로 코드가 바뀌어도 스크롤 위치와 선택을 지킨다. 편집기에 초점이 있어도 같다(`CodeView::SetTextInPlace`). 탭이 보일 때만 갱신한다.
  - 초점이 코드에 있을 때 Ctrl+Z와 Ctrl+Y는 머티리얼을 되돌린다. 읽기 전용 코드 편집기는 되돌리기 키를 받지 않는다(UE와 같다).
- **MED94 오류의 줄.** 셰이더 컴파일 오류는 생성 원문의 줄과 칸, 컴파일러의 글을 함께 갖는다(`MaterialErrorLine::marks`). 이 탭은 그 줄에 오류 표지를 두고 칸의 단어에 밑줄을 긋는다. 툴팁은 컴파일러의 글이다.
  - 같은 오류가 여러 줄에서 나면 Stats에는 한 줄이고 코드에는 모두 표시한다.
  - Stats 목록에서 노드가 없는 생성 원문의 오류를 열면 이 탭의 그 줄로 간다. 행의 위치 칸에 "Material.rsh"와 줄, 칸이 보이고 복사한 글에도 줄이 있다. 노드가 있는 오류는 지금처럼 노드로 간다.
  - 줄이 있는 오류의 행 메뉴에는 "Show in HLSL Code"가 있다. 노드가 있는 오류도 코드에서 볼 수 있다. 여럿을 골랐으면 줄이 있는 첫 오류다. 메뉴를 펼친 사이 코드가 바뀌었으면 탭만 연다.
  - 줄 번호는 오류가 같은지 가릴 때 보지 않는다(MES16). 다른 노드를 고쳐 줄이 밀려도 새 오류가 아니다.
  - 엔진 셰이더 안의 오류에는 줄이 없다. 글에 적힌 경로와 줄을 본다.

### 14.5 ME8c 셰이더 통계

- **MED91 통계는 컴파일 결과에 함께 온다.** 셰이더 작업의 `statistics` 표시를 켜면 워커가 명령 수, 텍스처 명령 수, 흐름 제어 명령 수를 돌려준다.
  - 표시는 `ShaderCompileOptions` 밖에 있고 켰을 때만 작업 키에 들어간다. 그래서 쿠킹한 셰이더의 캐시는 그대로 쓴다.
  - D3D는 reflection이 주는 값이다. Vulkan은 SPIR-V의 명령을 센다. OpenGL ES와 Metal은 중간 SPIR-V를 세고, 어림한 값임을 툴팁에 적는다. 세는 규칙은 ShaderSystem 16.3절 SSD103이다.
- **MED92 컴파일은 개발 셰이더 공급기가 한다.** 편집기는 번역한 재료와 대표 셰이더 이름을 요청으로 올리고, 공급기의 컴파일 관리자가 결과를 돌려준다. 컴파일 관리자를 프로세스에 둘 두지 않는다(작업 폴더를 함께 쓴다).
  - 요청 하나는 (형식, 품질)의 묶음 하나와 셰이더 칸 목록이다. 칸마다 셰이더 타입 이름을 차례로 적고, 공급기는 그 묶음이 컴파일하는 첫 타입의 첫 퍼뮤테이션을 쓴다. 맞는 타입이 없으면 그 칸은 "없음"이다.
  - 요청과 결과는 표 `DevelopmentShaderStatistics`(ShaderCompiler 모듈)로 오간다. 창마다 자기 목록을 올린다. 새 목록을 올리면 그 창의 목록에 없는 요청은 버리고, 같은 요청의 결과는 남긴다. 규칙은 ShaderSystem 16.3절 SSD104다.
  - 공급기는 머티리얼 셰이더를 다시 만드는 스레드에서, 만들 머티리얼이 없을 때 요청을 하나씩 처리한다. 미리보기와 레벨의 셰이더가 늘 먼저다.
  - 엔진 셰이더 원문이 바뀌면 결과를 모두 버리고 다시 컴파일한다.
  - 진행 알림은 띄우지 않는다. 탭이 컴파일 중임을 보인다.
- **MED95 번역도 (형식, 품질)마다 한다.** `BuildMaterialPlatformStatistics`(MaterialCook 모듈)가 번역하고 오류, 자원 수, 셰이더 묶음을 돌려준다. 쿠킹과 같은 대상(`MakeMaterialCookTarget`)을 쓴다.
  - 번역이 품질을 읽지 않았으면 셰이더의 품질은 None이다. 그래서 품질마다 같은 머티리얼은 같은 셰이더 집합이고 한 번만 컴파일한다.
  - 번역에서 값과 묶음을 만드는 부분은 노드 그림(12.5b절)과 같은 함수를 쓴다.
  - 정점 입력은 쿠킹과 같게 모은다(`CollectMaterialVertexInputs`): 사용 대상의 선언, 이 머티리얼을 쓰는 에셋의 태그, 스킨 입력이면 StaticMesh. 편집기는 UE처럼 대표 셰이더에 늘 StaticMesh를 쓰므로 여기에 StaticMesh를 더한다.
- **MED97 자원 수는 IR에서 센다.** `CountMaterialResourceUse`(MaterialCompiler 모듈)가 번역한 값에서 단계마다 센다. 컴파일을 기다리지 않고 바로 보이며, UE와 같이 어림한 값이다.
  - 텍스처 조회: 텍스처 표본, sparse volume texture의 page table과 tile, 장면 버퍼 읽기, 텍스처를 읽는 노이즈가 하나씩이다. 여러 곳에서 쓰는 같은 값은 한 번이다. 데칼을 받는 머티리얼은 그 DBuffer 수를 픽셀에 더한다(UE `HLSLMaterialTranslator.cpp` 1772–1786행).
  - 보간 값은 픽셀이 읽어도 정점에서 센다. 이전 프레임의 정점 값은 세지 않는다.
  - 큰 월드 좌표 연산은 종류(UE `ELWCFunctionKind`)마다 센다. 성분을 고르거나 값을 옮기기만 하면 세지 않는다.
  - 상수 식 프로그램이 CPU에서 계산하는 값은 셰이더의 수에서 뺀다. 그 프로그램의 출력, 파라미터, 명령 수가 Preshader Count다.

| 하위 단계 | 내용 |
|---|---|
| ME8c1 | 워커의 통계 값(ShaderSystem 16.3절 SSD103) |
| ME8c2 | 요청과 결과의 표, 공급기의 처리 |
| ME8c3 | (형식, 품질)의 번역과 자원 수 |

### 14.6 ME8d Platform Stats 탭

- **MED93 표.** 행과 이름은 UE와 같다. 열은 고른 형식과 품질의 짝이고, 형식의 차례 안에서 Low, Medium, High, Epic 차례다.
  - 앞의 세 열은 행의 이름이다: 묶음 150, 셰이더 200, 값의 종류 150(UI 단위). 값의 열은 가장 긴 글(여백과 아이콘 포함)의 폭에 맞추고 100–400으로 자른다. 글이 폭보다 길면 줄을 바꾼다. 폭은 끌지 않는다(UE와 같다).
  - 머리에는 형식의 이름을 가운데에 쓴다. 색은 갈래의 것이고 툴팁은 설명이다.
  - 머리는 세로로 넘겨도 남고, 가로로는 표와 함께 움직인다. 세로 막대는 표 밖 오른쪽에 있어 가로로 넘겨도 늘 보인다(UE와 같다). 답이 올 때마다 표를 다시 채워도 넘긴 자리와 끄는 중인 막대는 남는다.

| 행 | 값 | 툴팁 |
|---|---|---|
| Name | 머티리얼 이름. 오류가 있으면 오류 아이콘 | 이름과 오류 |
| Quality | 품질의 이름. 색은 Low 초록, Medium 노랑(Warning), High 주황, Epic 빨강(Error) | — |
| Pixel Shader / 셰이더 이름 / Instruction Count | 명령 수. 세지 못했으면 "n/a", 그 형식이나 품질에서 쓰지 않으면 흐린 "Not used" | 셰이더의 설명과 명령 수, 텍스처 명령 수, 흐름 제어 명령 수. "n/a"면 까닭 |
| Vertex Shader / 셰이더 이름 / Instruction Count | 〃 | 〃 |
| Compute Shader / 셰이더 이름 / Instruction Count | 〃(볼륨만) | 〃 |
| Samplers | 쓰는 수/상한 | "Texture samplers: 3/16" |
| Texture Lookups (Est.) | "VS(0), PS(4)" | 단계의 이름을 풀어 쓴 글 |
| Interpolators | 쓰는 scalar 수/4의 배수로 올린 수 | vector 수, 텍스처 좌표와 사용자 보간의 수 |
| Shader Count | 라이브러리에 들어가는 셰이더 수 | 풀어 쓴 글 |
| Preshader Count | 출력, 파라미터, 연산의 수(세 줄) | 풀어 쓴 글 |
| Large World Coordinate Usages (Est.) | 쓰는 종류마다 한 줄. 없으면 비었다 | 〃 |

  - 묶음의 이름은 그 묶음의 첫 행에만 쓴다. 픽셀 묶음, 정점 묶음 뒤에 빈 행을 둔다.
  - 번역에 오류가 있는 열은 Name과 Quality 밖의 칸이 비었다. 모든 열이 그러면 셰이더와 자원의 행을 두지 않는다.
  - 컴파일하는 동안 명령 수와 셰이더 수의 칸은 비었다. 번역에서 세는 값은 먼저 채운다.
- **MED98 대표 셰이더.** 행 하나가 요청의 칸 하나다(14.5절 MED92). 머티리얼 영역과 정점 입력이 행을 정한다. 고른 열 가운데 하나도 쓰지 않는 셰이더의 행은 두지 않는다.

| 영역 | 행 | 셰이더 타입(앞이 먼저) |
|---|---|---|
| Surface | 픽셀 "Dynamically lit object"(Unlit이면 "Stationary surface") | 층 G-buffer, G-buffer, 물 G-buffer, 물 forward, forward, translucent |
| Surface | 정점 "Static Mesh", "Skeletal Mesh", "Skinned Cloth", "Terrain" | 같은 차례의 정점 타입. 뒤의 셋은 그 정점 입력을 쓸 때만 |
| Deferred Decal | 픽셀과 정점 "Decal" | 데칼, DBuffer 데칼, 발광, ambient occlusion |
| Light Function | 픽셀 "Light Function" | 광원 함수 atlas |
| Volume | 픽셀 "Volumetric Fog", "Volumetric Cloud", 컴퓨트 "Heterogeneous Volume" | 안개 voxel화, 구름 추적, 단일 산란 |
| Post Process | 픽셀 "Post Process" | 후처리 머티리얼 |
| User Interface | 픽셀 "UI Pixel Shader", 정점 "UI Vertex Shader" | UI 머티리얼 |

  - D3D12의 DXIL 명령 수에는 UE처럼 119/307을 곱해 보인다. 같은 셰이더의 DXBC 명령 수와 견줄 수 있게 하는 어림이다(`D3DShaderCompilerDXC.cpp` 1213–1215행). 툴팁에 센 값을 함께 적는다.
  - OpenGL ES와 Metal은 중간 SPIR-V를 센 어림값이라고 툴팁에 적는다.
- **MED99 고르기.** 오른쪽 위에 Copy Stats 단추와 Settings 콤보가 있다. Settings에는 갈래(Desktop, Android, iOS, Console)마다 하위 메뉴가 있고 형식이 체크 항목이다. 그 아래 "Global Quality Settings" 하위 메뉴에 품질 넷이 있다. 체크를 바꿔도 메뉴는 열려 있다.
  - 이 컴퓨터에서 컴파일할 수 없는 형식(형식 정의의 `producers`, 자리만 둔 형식)은 끈다. 툴팁이 까닭을 말한다.
  - 처음 값은 에디터의 렌더러가 쓰는 형식, 데스크톱에서 만드는 모바일 형식(`GLES31_PC`), High다(UE는 에디터의 RHI와 ES3_1).
  - 사용자 설정 `Editor.MaterialPlatformStats`에 저장하고 열린 창이 모두 함께 따라간다. 형식은 처음 값과 다른 것만 저장한다(`shownFormats`, `hiddenFormats`). 엔진이 형식을 더하거나 렌더러를 바꿔도 고른 것이 남는다.
  - self-test는 저장하지 않는 처음 값으로 고른다(`BeginTrial`). 사용자의 설정을 읽지도 쓰지도 않는다.
  - Copy Stats는 표를 글로 복사한다. 형식마다 이름을 적고 셰이더마다 이름, 설명, 명령 수를 적는다.
- **MED100 언제 다시 하는가.** 탭이 보일 때만 번역하고 컴파일한다. 다시 하는 때는 Stats가 다시 진단한 때(Live Update를 끄면 하지 않는다), 의존 에셋이 바뀐 때, 오류에 쓰는 에셋의 이름이 바뀐 때, 고른 것이 바뀐 때다. 고른 것을 바꾸면 Live Update가 꺼져 있어도 지금 그래프를 읽는다. 번역하는 중에 문서가 바뀌면 처음부터 다시 한다.
  - 편집이 이어지면 1.5초에 한 번만 시작한다(UE와 같다). 고른 것을 바꾸면 바로 한다.
  - 프레임마다 열 하나를 번역한다. 모든 열을 번역하면 요청 목록을 한 번 올린다. 앞에서 받은 같은 셰이더의 답은 바로 쓴다.
  - 번역하는 중에 그래프가 바뀌면 처음부터 다시 한다. 한 표의 열이 서로 다른 그래프에서 나오면 안 되기 때문이다. 네 번 다시 한 뒤에는 끝까지 한다. 편집이 끊이지 않아도 표가 나온다.
  - 노드 보기를 켜고 끄는 것은 머티리얼을 바꾸지 않으므로 다시 하지 않는다.
  - 셰이더 스레드에 넘기는 요청과 묶음은 프로세스가 끝날 때까지 사는 allocator에 잡는다(`MaterialShaderAllocator`). 창과 모듈이 먼저 사라질 수 있다.
  - 탭이 가려지면 요청을 거둔다. 다시 보이면 올린다. 결과는 셰이더 캐시에 있어 빨리 돌아온다.
- **알림 줄.** 표 위에 아이콘과 함께 한 줄씩 보인다. 넘치는 글은 말줄임하고 툴팁이 모두 보인다. 네 줄이 넘으면 그 안에서 넘긴다.
  - 고른 품질이나 형식이 없음: "No material quality selected. …", "No platform selected. …"(UE의 글)
  - 번역이나 셰이더의 오류: "[머티리얼/형식:품질] 노드: 글"
  - 명령 수를 셀 수 없는 형식: 형식의 이름과 컴파일러가 남긴 글의 첫 줄
  - 셰이더를 컴파일하지 않는 실행(개발 셰이더 공급자가 없음): 명령 수가 비어 있는 까닭
  - 에디터의 대상 프로필을 읽지 못함: 표 대신 이 안내만 보이고 단추가 꺼진다
  - 컴파일하는 중: 남은 열의 수. UE에는 없다. 빈 칸이 기다리는 중인지 알 수 있게 한다.
- **명령.** Stats 옆에 토글 `TogglePlatformStats`를 둔다. 탭은 "Platform Stats"이고 닫힌 채 시작하며 Stats와 같은 묶음에 열린다.
- 파생 인스턴스의 열과 인스턴스 창의 이 탭은 15.5b절이다.

### 14.6a ME8e 형식마다의 코드

- **MED96** HLSL Code 탭의 Copy 옆에 형식과 품질을 고르는 콤보를 둔다. 처음 값은 지금처럼 Stats 탭과 같은 형식과 품질이고, 다른 것을 고르면 `BuildMaterialPlatformStatistics`가 번역한 코드를 보인다.
  - UE는 Window 메뉴의 Shader Code 묶음에 (플랫폼, 형식, 품질)마다 탭을 하나씩 둔다(`MaterialStats.cpp` 1302–1375행). 콤보 하나면 같은 코드를 볼 수 있고 메뉴가 길어지지 않는다.
  - 콤보의 글은 처음에 "Same as Stats"이고 고르면 "DirectX SM6, High Quality"처럼 둘을 적는다. 메뉴는 맨 위가 "Same as Stats"이고, 그 아래 갈래마다의 묶음에 형식이 하위 메뉴로 있다. 하위 메뉴에서 품질을 고르면 형식도 함께 정해진다. 모두 라디오다.
  - 이 컴퓨터에서 컴파일할 수 없는 형식도 고를 수 있다. 번역만 하기 때문이다.
  - 다시 번역하는 때는 Stats가 다시 진단한 때다. 탭이 보일 때만 번역한다. 새로 고르면 Live Update가 꺼져 있어도 지금 그래프를 읽는다. 그때 "Same as Stats"는 마지막으로 진단한 그래프의 코드다.
  - 번역할 수 없으면 코드 대신 "This material cannot be translated for …"와 첫 오류를 보인다. 형식마다 다른 오류는 Stats 탭에 없을 수 있기 때문이다.
  - Stats의 오류에서 코드의 줄로 가면 처음 값으로 돌아간다. 그 줄은 처음 값의 코드에 있다.
  - 고른 것은 저장하지 않는다. 창마다 다르고, 창을 다시 열면 처음 값이다.
  - 오류의 줄 표시는 처음 값에서만 한다. 다른 형식의 셰이더는 컴파일하지 않기 때문이다.

### 14.7 시험

- **ME8a:**
  - 걷기: 품질마다 고른 입력만, 연결 없는 품질은 Default, 등급도 같음, 정적 스위치 파라미터의 두 값, Static Switch의 Value를 바로·재경유로·이름 있는 재경유로 이었을 때와 정해지지 않을 때, 두 갈래가 함께 쓰는 노드, 접은 노드 안의 스위치, 조건이 없으면 Clean Up과 같은 결과
  - 켜지는 때: 모두 All이면 없음, 정적 스위치가 없는 문서의 Hide Disabled, 결과 노드 없음
  - 캔버스: 흐린 그림과 띠 없음, 연결선, 노드를 다시 만든 뒤, 비활성 노드와 겹칠 때, Hide Unrelated와 겹칠 때, 모델을 바꾸면 비움
  - 도구: 고른 값과 편집을 따라감, 기본값을 고치면 다시 계산, undo, 멈추면 되돌림
  - 툴바의 차례, 메뉴의 항목과 체크, 명령 수
  - 접은 노드: 안의 스위치에서 고르지 않은 쪽의 바깥 입력, 출력 핀 하나만 쓰일 때, Clean Up은 그대로
  - self-check: Quality Switch의 두 입력에 노드를 이어 Epic과 Low에서 흐려지는 노드가 바뀜, 메뉴와 그래프의 캡처
- **ME8c:**
  - ME8c1: SPIR-V 명령 세기(건너뛰는 명령, 텍스처·흐름 제어, 함수 밖, 망가진 모듈), 통계 배치의 왕복과 손상, 메시지 왕복, 표시를 끈 작업의 키가 그대로이고 켜면 다름, 실제 워커에서 형식마다 값이 있고 명령을 더 쓰는 셰이더의 수가 큼
  - ME8c2: 표(올리기, 같은 요청의 결과 유지, 버리기, 다시 만들기), 셰이더 칸 고르기(차례, 형식에 없는 타입, 정점 입력), 공급기를 거친 결과
  - ME8c3: 자원 수(단계, 보간 값, 이전 프레임, 장면 버퍼, 노이즈, 큰 좌표 연산의 종류), 품질을 읽는 머티리얼과 읽지 않는 머티리얼의 셰이더 집합, 데칼 응답, 오류 진단, 스킨 입력
- **ME8d:**
  - 형식: 이름과 갈래, 모르는 형식, 처음 값, 켜고 끈 것만 저장, 품질
  - 대표 셰이더: 영역마다의 행, 정점 입력이 더하는 행, 모든 타입의 이름이 셰이더 등록부에 있음
  - 모델: 보일 때만, 1.5초의 간격, 프레임마다 열 하나, 요청 목록과 답, 가려지면 거둠, 오류가 있는 열, 고른 것을 바꿈, 멈춘 뒤
  - 표: 행의 차례와 글, 오류 열, 기다리는 칸, DXIL의 비율, 알림 줄, 복사한 글
  - 화면: 칸의 폭과 줄바꿈, 머리가 남음, 메뉴의 항목과 체크, 꺼진 형식
  - self-check: 토글로 탭을 열고 명령 수가 올 때까지 기다림(캡처), Settings 메뉴(캡처)
- **ME8e:** 콤보의 항목, 고른 형식과 품질의 코드, 처음 값으로 돌아오면 오류 줄이 다시 보임, 번역할 수 없는 형식의 안내
- **ME8b:**
  - 토큰기: 키워드, 숫자가 붙은 타입, 리소스 타입, 전처리와 주석
  - 탭: 코드와 다시 번역한 뒤의 코드, 스크롤 유지, 번역 오류의 안내와 꺼진 Copy, 복사한 글, 가려진 동안 갱신하지 않음, 오류 줄의 표지, 줄로 가기, 멈춘 뒤
  - 코드 편집기: 글을 바꿔도 보던 자리, 읽기 전용의 되돌리기 키
  - 오류의 줄: 여러 줄의 같은 오류, 노드가 있는 것과 없는 것, 엔진 셰이더, 줄만 바뀌면 새 오류가 아님, Stats 행의 위치와 메뉴
  - self-check: 닫힌 채 시작한 탭을 열면 코드가 보임(캡처), Custom 노드의 틀린 HLSL이 코드에 표시되고 Stats 행 메뉴로 그 줄에 감(캡처)

### 14.8 UE와 다른 점

- UE의 Mobile은 모바일이 쓰는 결과 핀에서만 걷고 custom 출력 노드를 뺀다. Rocks의 번역은 형식마다 결과 핀을 가리지 않으므로 Mobile에서도 모든 결과 핀과 custom 출력 노드에서 걷는다.
- UE의 Hide Disabled는 Static Switch Parameter만 본다. Rocks는 값이 정해지는 Static Switch도 본다.
- UE는 접은 노드 자신과 그 경계 노드를 걷지 않아, 조건을 고르면 쓰이는 접은 노드도 흐려진다. Rocks는 쓰이는 접은 노드를 보통으로 둔다.
- UE는 결과 핀 하나에서 Make Material Attributes에 닿으면 그 속성의 입력만 걷는다. Rocks는 모든 입력을 걷는다.
- UE는 그래픽 장치가 지원하지 않는 Feature Level의 항목을 끈다. Rocks는 그래프만 걷는 일이라 늘 고를 수 있다.
- UE의 HLSL Code 탭은 새 번역기의 코드, 옛 번역기의 코드, 중간 표현을 나란히 둔다. Rocks의 번역기는 하나라 코드만 보인다. 찾기와 오류 줄은 UE에 없다. 형식과 품질마다의 코드는 탭 여럿이 아니라 콤보로 고른다(ME8e).
- UE의 표에는 Virtual Texture Lookups와 Virtual Texture Stacks 행이 있다. Rocks의 머티리얼은 아직 가상 텍스처를 읽지 않으므로 두 행은 그 기능과 함께 넣는다.
- UE의 표는 셰이더마다 "Platform Statistics" 행을 하나 더 둔다. 플랫폼 SDK의 오프라인 컴파일러가 낸 글이다. Rocks에는 그런 컴파일러가 없으므로 행을 두지 않고 텍스처와 흐름 제어 명령 수를 툴팁에 보인다.
- UE의 표는 Surface와 UI 밖의 영역에서 셰이더 행이 비었다. Rocks는 데칼, 광원 함수, 볼륨, 후처리의 셰이더도 보인다. UI의 픽셀 행은 UE가 둘(정적, 동적)이고 Rocks는 하나다. Rocks의 UI 셰이더는 두 경우가 같다.
- UE의 Settings는 셰이더 플랫폼마다의 묶음 안에 하위 메뉴가 더 있다. Rocks는 갈래 아래에 형식이 바로 있다.
- UE는 고른 품질로 미리보기 뷰포트의 "Shaders" 수를 센다. Rocks의 수는 늘 활성 형식의 것이다(12.5절 MED34). 품질마다의 수는 Platform Stats 탭에 있다.

### 14.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 6 | 2026-12-26 | ME8e 구현과 리뷰: 형식과 품질의 콤보(MED96), 번역하는 중의 편집, 막대의 자리 |
| 5 | 2026-12-26 | ME8d 세부: 표의 행(MED93), 대표 셰이더(MED98), 고르기와 저장(MED99), 다시 하는 때(MED100), 알림 줄 |
| 4 | 2026-12-26 | ME8c3 세부: 품질과 정점 입력, MED97 자원 수 세기 |
| 3 | 2026-12-26 | ME8c 세부: 요청과 결과의 표, 처리 차례, MED95, 하위 단계. ME8b 리뷰(보던 자리, 되돌리기 키, 오류의 모든 줄과 칸). ME8e 추가 |
| 2 | 2026-12-26 | ME8a 리뷰(접은 노드를 핀마다 가림, 흐린 노드의 연결선 색), ME8b 세부(MED90·MED94) |
| 1 | 2026-12-26 | ME8 하위 단계와 ME8a 세부(MED87–MED89), ME8b–ME8d의 방향(MED90–MED93) |
