# 메시 편집기(MeshEditor) 설계

## 2. 편집기 틀

결정은 모두 권장안이다. UE와 다른 점은 2.2절에 모은다. 단계 번호(MX)는 4장이다.

### 2.1 결정

- **MXD1 모듈.** `Engine/Source/Editor/EditorMesh`다(Strata 9장 묶음 F 이름).
  - 의존: ModuleLoader·EditorShellApi·EditorFramework·EditorBackend·Inspector·ToolElements·UiFramework·UiCore·Localization·ObjectRuntime·AssetDatabase·Mesh·MeshTools·Animation·World·WorldIntegration(EditorMaterial의 의존 목록과 같은 틀). 미리보기(MX5)부터 EditorViewport, 천 미리보기(MX7)부터 Physics·Cloth를 더한다.
  - `StaticMesh`·`SkeletalMesh` 종류를 이 모듈이 등록한다(Strata 33장 STD148 — 셸 기본 종류 표 `ShellAssetKinds`에서 빼고 `AssetKindDesc`로 `Register`). 아이콘·범주는 셸 표 값 그대로 옮긴다(메시 Basic·Animation).
  - `Skeleton`·`AnimationClip` 종류는 `EditorAnimation`이 생길 때까지 셸 표에 남는다.
- **MXD2 편집기 둘.** 공개 에셋 편집기 host(MaterialEditor 5.7절 `RegisterAssetEditor`)에 등록한다.

  | 대표 타입 | `name` | `displayName` | 첫 창 크기 |
  |---|---|---|---|
  | `StaticMesh` | `StaticMeshEditor` | StaticMesh Editor | 1000×600 |
  | `SkeletalMesh` | `SkeletalMeshEditor` | SkeletalMeshEditor | 1000×600 |

  - `name`은 UE `GetToolkitFName`, `displayName`은 UE `GetBaseToolkitName` 글 그대로다(1.1절 1·1.2절 1 — MaterialEditor "Material Editor"와 같은 선례, 띄어쓰기도 UE대로). 창 크기는 UE `FTabManager::FallbackWindowSize`다(MaterialEditor MED2와 같음).
  - 창 틀·제목·dirty 표시·메뉴 막대(File·Edit·Asset·Window·Tools·Help)·상태 표시줄·창마다 서랍·배치 파일(`AssetEditor-<name>`)은 host 몫이다. 편집기는 내용·명령·툴바 묶음·Asset 메뉴 항목만 만든다.
  - `layoutVersion`은 1에서 시작하고 기본 배치를 바꾸는 단계마다 올린다(탭이 더해지는 MX 단계).
- **MXD3 정적 메시 배치**(UE v6 — 1.1절 1). 가로 둘이다.
  - 왼쪽(0.7): Viewport(탭 줄 숨김).
  - 오른쪽(0.25, 세로): 위(0.7) Details(앞)·Socket Manager, 아래(0.3) Collision(닫힘). UE는 Socket Manager를 두 묶음에 모두 넣지만 탭은 하나만 생기므로 위 묶음에 둔다.
  - Preview Scene Settings는 배치에 없고 Window 메뉴로 연다(UE와 같음).
  - 탭은 그 기능 단계에서 더한다: Details(MX1), Viewport(MX5 — 그 전에는 막힌 사유 글), Preview Scene Settings(MX5), Socket Manager·Collision(MX8).
- **MXD4 스킨 메시 배치**(UE v5 — 1.2절 1). 가로 셋이다.
  - 왼쪽(0.2): Toolbox(탭 줄 숨김). 도구가 생기는 MX9에서 더한다. 그 전에는 가운데가 나머지를 다 쓴다.
  - 가운데: Viewport(0.65, 탭 줄 숨김), 아래 Find/Replace(닫힘 — MX9).
  - 오른쪽(정적 메시와 같은 몫 0.25 / 0.95 — UE v5 0.2는 기본 창 폭에서 슬롯·LOD 줄이 잘려 2026-12-24에 바꿈, 세로 둘): 위 Skeleton(앞)·Morph Target Previewer·Anim Curves(MX9), 아래 Asset Details(앞 — MX1)·Details(고른 본·소켓 — MX9)·Preview Scene Settings(MX5). 위 묶음이 생기기 전에는 아래 묶음이 오른쪽을 다 쓴다.
  - Clothing 탭(MX4)은 기본 배치에 없다. Window 메뉴나 천 칠하기 토글(MX6 — 3장 MXC7)로 연다. 배치에 자리가 없으므로 처음 열면 새 떠 있는 패널 창(EditorFramework `PanelWindowHost`)에 열린다(UE `TabManager` 규칙과 같음). 사용자가 붙인 자리는 배치 파일이 기억한다.
  - Mesh Controller Mapping 탭은 배치에 없고 Window 메뉴로 연다(MX9).
- **MXD5 툴바.** host 공통 `CommonActions`(Save·Browse) 뒤에 묶음을 더한다.
  - 정적 메시 `Mesh` 묶음: Reimport Mesh·Reimport Mesh With Dialog(각각 펼침 — 1.1절 2). `Command` 묶음: Collision 콤보·UV 콤보(MX8).
  - 스킨 메시 `Mesh` 묶음(1.2절 3): Reimport Mesh·Reimport Mesh With Dialog(펼침 — 하위 메뉴 "Reimport Content"의 Geometry·Skinning And Weights, 원본이 여럿이면 원본별 하위 메뉴). `SkeletalMesh` 묶음: 천 칠하기 토글(MX6 — 글 "Activate Cloth Paint"/"Deactivate Cloth Paint"가 상태로 바뀜, 3장 MXC7). `Persona` 묶음: 에셋 가족 줄(MX9).
  - Reimport 명령은 Strata 23장 임포트 서비스의 재임포트를 부른다(MX2). 지금 재임포트(STD51)는 열린 출력을 먼저 닫고(dirty면 Busy) 진입점도 AssetBrowser 안쪽뿐이라, 편집기 창이 자기 문서를 둔 채 부를 수 없다. 열린 문서를 둔 채 제자리 재임포트하고 문서를 새 값으로 바꾸는 공개 진입점을 요청한다(MXR5 — 4.3절). "With New File"은 파일 고르기 대화상자, "+ LODs"는 LOD 원본 재임포트, "Reimport Content" 하위 항목은 그 부분만 다시 읽기다(MeshAnimationAssets 재임포트 보존 규칙).
  - 아이콘은 `Engine/Content/Editor/Icons/MeshEditor/`에 SVG로 그린다(사용자 규칙 — 작은 그림은 SVG).
- **MXD6 명령 셋.** `Strata.StaticMeshEditor`·`Strata.SkeletalMeshEditor`(MaterialEditor `Strata.MaterialEditor`와 같은 모양)다. 명령 이름·글·도움말은 UE `UI_COMMAND` 그대로다(1.1절·1.2절 3). 단축키도 UE와 같다(Apply gradient = Enter 등).
- **MXD7 미리보기 장면.** 창마다 미리보기 World 하나다(UE `FAdvancedPreviewScene`).
  - 내용: 바닥 정적 메시, directional light, sky light, 하늘(UE 기본 프로필 "Default" — 값은 MX5 세부에서 UE `UAssetViewerSettings` 기본값으로 옮긴다)과 미리보기 컴포넌트 하나(`StaticMeshComponent` 또는 `SkeletalMeshComponent`)다.
  - 미리보기 컴포넌트는 문서의 편집 중 에셋 객체를 가리킨다(UE는 편집 중 메시를 그대로 쓴다). 저장 전 고친 값이 곧 보인다.
  - 그리기는 Strata `EditorViewport`(37장 STD189 — ST9b2: 재사용 viewport 요소·편집 카메라·조작·view 채우기)다. 미리보기 World는 World 원천 추상(`EditorViewportWorldSource`)으로 넘기고, 장면 렌더는 셸 서비스 `ShellSceneRendering`(STD191 — 연결 하나에 World 여럿)이 맡는다. viewport가 `AddView(world, provider)` 토큰으로 view를 붙이고 창을 닫으면 토큰을 놓는다(STD192). 종료 순서는 STD201(패널 → World 파괴)이다.
  - 2026-12-22: 바탕은 Strata [48장](../RocksStrata/48-AssetPreview.ko.md)이 정했다. 장면은 `EditorPreviewScene`, viewport는 `EditorPreviewViewport`다. 저장 전 값을 보이는 길은 48.5절 AP3b의 편집본 쿠킹이다(MXR3의 답 — 아래 두 줄의 "에디터 쪽에서 다시 빌드"를 대신한다). 그때까지 정적 메시 창은 저장된 판을 보인다.
  - 편집 중 객체의 렌더 데이터: 에셋 쿠킹 데이터(`renderData`)는 쿠킹이 채우므로, 미리보기는 편집 중 객체를 에디터 쪽에서 다시 빌드해 쓴다(MXR3 — 4.3절). 빌드는 비동기이고, 끝나면 미리보기 컴포넌트가 렌더 상태를 다시 만든다(UE `FScopedSkeletalMeshPostEditChange`). 기다림은 완료 이벤트로만 한다(시간 대기 없음).
  - World는 창이 보이고 viewport가 Realtime일 때만 Tick한다(UE 미리보기와 같음). 창을 닫으면 World를 없앤다.
- **MXD8 Details.** Asset Details 탭(스킨 메시)·Details 탭(정적 메시)은 문서 대표 객체를 Inspector로 보인다.
  - UE `FPersonaMeshDetails`·`FStaticMeshDetails`의 LOD 범주와 섹션 행(머티리얼 슬롯·그림자·Clothing 콤보 등)은 Inspector 클래스 배치(`InspectorClassLayouts` — Strata 29장 ST6d)로 짓는다.
  - 섹션 행은 필드가 아닌 위젯 행이다. Inspector에 사용자 정의 행(UE `IDetailCategoryBuilder::AddCustomRow` — 이름 칸·값 칸 위젯을 주는 행)이 없으므로 MX2가 먼저 더한다(MXR1 — Strata 29장 개정).
  - Clothing 범주(천 목록 — UE "Index [ {0} ]")는 기본 필드 행이다(`clothing` 배열, CX9a 메타데이터).
  - 섹션 행 목록의 출처는 원본 LOD 기록이다: LOD n의 섹션 = 그 LOD 원본(source·baked 고르기는 쿠킹과 같음)의 다각형 묶음이고, 행 값은 `sectionInfo`의 (lod, section) 항목(없으면 기본값)이다. 빌드 없이 행을 만든다(MXD9 번호와 같음).
  - LOD 설정(LOD 수·축소 설정)은 UE처럼 Apply Changes 버튼으로 모아 적용한다(1.2절 5 — MX2 세부에서 UE `IsApplyNeeded` 조건을 옮긴다). 그 밖의 칸은 고치는 즉시 적용이다.
- **MXD9 LOD·섹션 고르기.** 창 상태로 "미리보기 LOD"(UE viewport LOD 메뉴 — Auto·LOD n)와 "고른 섹션"(LOD, 섹션)을 둔다.
  - 고른 섹션은 Details 섹션 행 강조, viewport 섹션 강조(MX5), viewport 섹션 메뉴(3장 MXC5)가 같이 쓴다.
  - 섹션 번호는 Rocks 섹션 = 그 LOD 기록의 다각형 묶음 번호다(천 시뮬레이션 7.7절, MeshAnimationAssets 개정 32).
- **MXD10 고치기·undo.** 모든 에셋 고치기는 에셋 문서의 편집 명령(EditorBackend — Strata 15장 Transaction)이고, 사용자 동작 하나가 Transaction 하나다. UE에 Transaction 글이 있으면 영어 그대로 쓰고, UE가 Transaction 없이 고치는 동작은 Rocks 제목을 정해 undo되게 한다(3장 MXC3 표, 3.2절).
  - `SkeletalMesh::BeforeEdit`·`AfterEdit`(천 CX9b 공유 설정 퍼뜨리기)는 이 편집 명령에서 그대로 돈다.
  - 고친 뒤 미리보기는 MXD7의 다시 빌드로 맞춘다.
- **MXD11 저장.** host Save(`AssetEditing::Save`)를 그대로 쓴다. 메시 전용 저장 전 hook은 없다.
- **MXD12 공용 부품의 자리.** UE Persona가 스킨 메시·스켈레톤·애니메이션 편집기에 함께 주는 부품(Skeleton 트리, Morph Target Previewer, Anim Curves, Preview Scene Settings, 에셋 가족 바로가기 줄, Toolbox)은 처음 쓰는 `EditorMesh`가 공개 헤더로 둔다(`EditorMesh/Preview*.h`·`EditorMesh/SkeletonTree*.h`). `EditorAnimation`은 `EditorMesh`에 의존해 다시 쓴다.
  - 미리보기 장면 만들기(바닥·빛·하늘 — MXD7)는 머티리얼 미리보기(MaterialEditor ME6)와 같으므로 `EditorViewport`에 둔다(MXR4 — Strata가 37장 STD189로 정함).

### 2.2 UE와 다른 점

1. **Toolbox·Find/Replace·에셋 가족 줄은 MX9다.** 그 전에는 배치에서 빠지고 가운데·오른쪽이 넓어진다. 기능 단계를 나눈 것이고 축소가 아니다.
2. **편집 중 객체의 미리보기는 에디터 빌드 결과다.** UE는 메시 Build가 에디터 렌더 데이터를 곧바로 만든다. Rocks는 렌더 데이터가 쿠킹 산출물이라 미리보기 쪽 빌드가 따로 있다(MXD7). 보이는 결과는 같다.
3. **Preview Scene Settings 프로필은 기본 하나부터다.** UE는 프로필 여럿(`UAssetViewerSettings`)을 엔진 기본값으로 준다. 프로필 추가·복제·삭제와 저장은 [13.7절](13-MX5SkeletalPreview.ko.md)이다.
