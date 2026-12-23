# 메시 편집기(MeshEditor) 설계

## 6. MX1 세부 — 모듈·종류·편집기 창

MX1은 2장 MXD1–MXD4·MXD6의 첫 구현이다. 미리보기(MX5)·Details 배치(MX2)·명령(MX2 Reimport부터) 없이 창 틀만 연다. 본보기는 `EditorMaterial`(MaterialEditor 5.8절 ME1c1)이다. 같은 host·같은 등록 순서·같은 self-test 모양을 쓴다.

### 6.1 UE 근거(5.8)

| 항목 | 정적 메시 | 스킨 메시 |
|---|---|---|
| 편집기 이름(`GetToolkitFName`) | `StaticMeshEditor` | `SkeletalMeshEditor` |
| 표시 이름(`GetBaseToolkitName`) | "StaticMesh Editor"(`StaticMeshEditor.cpp` 1095행) | "SkeletalMeshEditor"(`SkeletalMeshEditor.cpp` 368행) |
| 명령 문맥 | `StaticMeshEditor`, "StaticMesh Editor", 부모 `EditorViewport`(`StaticMeshEditorActions.h` 23–28행) | `SkeletalMeshEditor`, "Skeletal Mesh Editor", 부모 없음(`SkeletalMeshEditorCommands.h` 19행) |
| viewport 탭 | `StaticMeshEditor_Viewport`, 글 "Viewport", 탭 줄 숨김 | Persona `Viewport`, 글 "Viewport {0}" → 첫 viewport "Viewport 1"(`TabSpawners.cpp` 302행), 탭 줄 숨김 |
| 속성 탭 | `StaticMeshEditor_Properties`, 글 "Details" | Persona Asset Details, 글 "Asset Details"(`TabSpawners.cpp` 824행) |
| 배치 계수 | viewport 0.7, 오른쪽 0.25(그 안 위 0.7·아래 0.3) | 1장 1.2절 1(MXD4) |

Slate는 형제 계수를 합으로 나눈다. 정적 메시 오른쪽 기둥의 몫은 0.25 / (0.7 + 0.25) ≈ 0.263이다.

### 6.2 모듈

1. 자리는 `Engine/Source/Editor/EditorMesh`다. 그룹 Editor, 적재 단계 `PostEngineInit`(셸 뒤 — `EditorMaterial`과 같다), 공개 의존 Core다.
2. 비공개 의존은 MX1이 쓰는 것만 둔다: ObjectRuntime·ModuleLoader·EditorShellApi·EditorFramework·ToolElements·UiFramework·UiCore·TextLayout·Localization·Mesh. MXD1의 나머지(EditorBackend·Inspector·AssetDatabase·MeshTools·Animation·World·WorldIntegration·EditorViewport·Physics·Cloth)는 그것을 쓰는 단계가 더한다(빌드는 안 쓰는 공개 의존만 알리므로 비공개 의존은 단계마다 직접 맞춘다).
3. 적재: RocksStrata `StrataFeatureModules` 끝과 `DynamicModules`에 더한다(셸 뒤·Freeze 앞). EditorTests 목록(`FoundationTests.Build.cs` `EditorTestModules`)에 더한다.
4. 에디터 데이터가 없는 빌드(`ROCKS_WITH_EDITOR_DATA` 0)는 기본 모듈 진입점이다(`EditorMaterial`과 같다).
5. 로그 범주 `LogEditorMesh`, 메뉴 소유자 이름 `EditorMesh`다(다른 편집기 모듈과 같은 관례 — MX1에는 메뉴 항목이 없어 소유자를 만들지 않는다).

### 6.3 공개 헤더 `EditorMesh/MeshEditorIds.h`

사용자 배치 파일(`AssetEditor-<name>`)과 단축키 파일이 가리키므로 바꾸지 않는 이름이다.

- `StaticMeshEditorName = "StaticMeshEditor"`, `StaticMeshEditorViewportTab = "StaticMeshEditor.Viewport"`, `StaticMeshEditorDetailsTab = "StaticMeshEditor.Details"`.
- `SkeletalMeshEditorName = "SkeletalMeshEditor"`, `SkeletalMeshEditorViewportTab = "SkeletalMeshEditor.Viewport"`, `SkeletalMeshEditorAssetDetailsTab = "SkeletalMeshEditor.AssetDetails"`.
- `StaticMeshEditorCommandSetName = "Strata.StaticMeshEditor"`, `SkeletalMeshEditorCommandSetName = "Strata.SkeletalMeshEditor"`.
- 명령 id 영역 `StaticMeshEditorCommandDomain`("STRASMED")·`SkeletalMeshEditorCommandDomain`("STRASKED")을 둔다. 명령 id는 MX2부터 이 영역에 더한다.

탭 id는 Rocks 관례(`<편집기>.<탭>` — MaterialEditor와 같음)다. UE id(`StaticMeshEditor_Viewport`)는 대응표에만 둔다.

### 6.4 종류 등록(MXD1)

1. 셸 종류 테이블 `ShellAssetKinds`에서 "StaticMesh"·"SkeletalMesh" 줄을 뺀다(Strata 33장 STD148). 남겨 두면 이 모듈의 등록이 AlreadyExists다.
2. `EditorMesh`가 같은 Loc 키·아이콘·색·분류로 `AssetKinds().Register`한다.

   | 타입 | Loc 키·글 | 아이콘 | 색 | 분류 |
   |---|---|---|---|---|
   | `StaticMesh` | `AssetKind.StaticMesh` "Static Mesh" | `AssetBrowser/StaticMesh` | `AccentBlue` | Basic |
   | `SkeletalMesh` | `AssetKind.SkeletalMesh` "Skeletal Mesh" | `AssetBrowser/SkeletalMesh` | `AccentPink` | Animation |

3. `open`은 비운다(host가 등록된 편집기로 연다). `create`도 비운다. UE에도 빈 메시를 새로 만드는 Content Browser 항목이 없다(메시는 임포트로 생긴다).
4. 종류 Loc 키가 `EditorFramework` 도메인에서 `EditorMesh` 도메인으로 옮겨 간다(text-sync가 두 번역 파일을 다시 쓴다).

### 6.5 편집기 등록(MXD2)

1. `ShellExtensions::RegisterAssetEditor`로 둘을 올린다. 이름·표시 이름은 6.1절, 첫 창 크기 1000×600, `layoutVersion` 1이다.
2. `selfCheck`는 창 내용 검사(6.8절)다.
3. 등록 순서는 명령 셋 둘 → 종류 둘 → 편집기 둘이다. 하나라도 실패하면 올린 것을 모두 놓고 그 오류를 돌려준다(Error 로그). 두 번 Register는 AlreadyExists다. Release는 편집기 → 종류 → 명령 셋 순서로 놓는다(host가 열린 창 내용을 먼저 놓는다).

### 6.6 명령 셋 뼈대(MXD6)

1. `Strata.StaticMeshEditor`·`Strata.SkeletalMeshEditor` 셋을 만들어 `EditorCommands::RegisterSet`한다. MX1에는 명령이 없다(빈 셋). Reimport(MX2)·천 칠하기 토글(MX6)부터 더한다. 명령 범주 글은 UE 문맥 표시 이름("StaticMesh Editor"·"Skeletal Mesh Editor")이고 Loc 키 `StaticMeshEditor.Commands.Category`·`SkeletalMeshEditor.Commands.Category`다. 명령을 더하는 단계에서 쓴다.
2. 부모: 스킨 메시는 없음(UE와 같다). 정적 메시는 UE 부모 `EditorViewport` 셋이 생기는 MX5(ST9b2)에서 잇는다. 그 전에는 없음이다.
3. 셋은 첫 Register가 만들고 다시 Register하면 같은 셋을 다시 올린다(모듈 재시작 — `EditorMaterial`과 같다).
4. 창 명령 목록(`AssetEditorContent::commands`)은 명령이 생기는 MX2부터 만든다. MX1 창은 비운다(host 계약상 없어도 된다).

### 6.7 창 내용 `MeshEditorWindow`

정적·스킨 둘이 같은 클래스를 쓰고, 만들 때 종류(`MeshEditorKind::Static`·`Skeletal`)를 받는다.

1. **Details.** 셸 세부 공장 `ShellExtensions::MakeAssetDetails(editor.details)`(Inspector)가 문서 대표 객체를 보인다. 메시 필드가 기본 필드 행으로 보인다. UE 섹션 행·LOD 범주 배치는 MX2(MXD8)다.
2. **Viewport 자리 글.** 정적 메시 창은 Strata 48장 AP4가 이 글을 실제 미리보기로 바꿨다(개정 12). 스킨 메시 창은 MX5까지 이 글이다. "The preview viewport will appear here."(Loc `MeshEditor.Viewport.Hint`)이다. 머티리얼 편집기 자리 글과 같은 모양이다: 흐린 글(`White25`), 가운데 정렬·칸 폭 줄바꿈, 칸 가장자리와 테마 `spacing.xLarge`만큼 띄움, 투명 brush Frame.
3. **탭 등록.** 독 영역(`DockManager`) 하나에 탭 둘을 `Panel` 역할·Window 메뉴에 보임·닫기 가능으로 등록한다.

   | 종류 | 탭 id | 글(Loc 키) |
   |---|---|---|
   | 정적 | `StaticMeshEditor.Viewport` | "Viewport"(`StaticMeshEditor.Tab.Viewport`) |
   | 정적 | `StaticMeshEditor.Details` | "Details"(`StaticMeshEditor.Tab.Details`) |
   | 스킨 | `SkeletalMeshEditor.Viewport` | "Viewport 1"(`SkeletalMeshEditor.Tab.Viewport`) |
   | 스킨 | `SkeletalMeshEditor.AssetDetails` | "Asset Details"(`SkeletalMeshEditor.Tab.AssetDetails`) |

4. **기본 배치.**
   - 정적(MXD3): Viewport를 열고, Details를 오른쪽 가장자리에 몫 0.25 / 0.95로 붙인다. Viewport 탭 줄을 숨긴다. Socket Manager·Collision은 MX8이다.
   - 스킨(MXD4 — Toolbox·위 묶음 전): Viewport를 열고, Asset Details를 오른쪽 가장자리에 몫 0.2로 붙인다. Viewport 탭 줄을 숨긴다.
5. **Release.** 세부 내용을 놓는다(한 번 — 두 번째는 아무것도 하지 않는다). 그 뒤 문서·객체를 쓰지 않는다(`AssetEditorContent` 계약). 탭 내용은 탭 생성기가 쥐므로 창 객체보다 오래 살 수 있다.
6. **재료 검사.** `editor.details`의 문서·편집 명령·대표 객체·셰이퍼가 없으면 InvalidArgument다. 대표 객체의 타입은 보지 않는다(host가 등록 타입으로 편집기를 고른다 — `EditorMaterial`과 같다).

### 6.8 self-check

`selfCheck`는 content가 이 등록이 만든 그 종류의 창 내용인지 찾아(약한 참조 목록 — 놓인 창은 다음 Make가 치운다) 그 창을 검사한다. 모르는 content나 다른 종류 창은 Error와 거짓이다. 검사 항목은 다음과 같다.

- 탭 둘이 열려 있다.
- Viewport 탭 줄이 숨겨져 있다.
- Details 탭 내용이 세부 요소다.
- Viewport 내용이 자리 글이다.

실패는 항목마다 Error 로그와 거짓이다.

### 6.9 셸 self-test

`RocksStrata --self-test`(STD58 프로젝트)에 메시 창 검사를 더한다. 머티리얼 창 검사 다음이다.

1. 셸 타입 세션에서 도구 이름 "StaticMesh"·"SkeletalMesh"의 타입을 찾는다(`TypeRegistry::AcquireByToolName` — EditorFramework는 Mesh 모듈에 의존하지 않는다).
2. 에셋 세션 `CreateAsset`으로 `/Game/SelfTest/SM_SelfTestMesh`·`/Game/SelfTest/SK_SelfTestMesh`를 만든다. 초기화는 비우고 타입 기본값을 쓴다.
3. 종류 등록부로 연다. 편집기 이름이 6.1절과 같고 내용이 독 영역이며 창이 그려지는지 본다. 캡처는 `StaticMeshWindow.ppm`·`SkeletalMeshWindow.ppm`이다.
4. 편집기 모듈 검사(`RunAssetEditorSelfCheck`)를 돌린다.
5. 같은 에셋을 다시 열면 새 창이 생기지 않고 같은 창이다(UE `FAssetEditorManager` — 열린 편집기를 앞으로).
6. 창을 닫는다. 패키지는 열린 채다.

### 6.10 시험(EditorTests — `EditorMesh/Tests`)

- **등록:** 종류 둘의 표시 이름·아이콘·색·분류, `open`·`create` 비움. 편집기 이름·표시 이름·창 크기·배치 판. 명령 셋 둘이 등록되고 비어 있으며 부모가 없음.
- **되감기:** 두 번 Register는 AlreadyExists다. 다른 등록도 올리지 못한다. 셸 테이블처럼 `StaticMesh` 종류가 먼저 있으면 AlreadyExists이고 명령 셋·다른 종류·편집기가 남지 않는다. 그 종류가 빠지면 다시 올릴 수 있다. 둘째 명령 셋 이름이 이미 있을 때, 스킨 메시 편집기가 이미 있을 때도 올린 것이 모두 빠진다.
- **놓기:** Release 뒤 종류·편집기·셋이 모두 빠진다. 다시 Register하면 같은 셋 객체다.
- **셸 테이블:** `ShellAssetKindRows`에 "StaticMesh"·"SkeletalMesh"가 없다(EditorFramework `AssetKindRegistryTests`).

### 6.11 UE와 다른 점

1. **MX1 창은 Details 하나와 자리 글이다.** 미리보기·섹션 행·툴바 묶음은 그 단계(MX2·MX5)에서 더한다. 기능 단계를 나눈 것이고 축소가 아니다.
2. **정적 메시 명령 셋의 부모는 MX5까지 없다.** Rocks에 `EditorViewport` 명령 셋이 아직 없다(ST9b2).
