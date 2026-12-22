# 메시 편집기(MeshEditor) 설계

## 9. MX2c 세부 — LOD 설정과 Apply Changes

줄 번호는 UE 5.8이다. S는 `StaticMeshEditorTools.cpp`, P는 `PersonaMeshDetails.cpp`, SM은 `StaticMesh.cpp`다.

### 9.1 UE 사실

1. **정적 메시는 값을 모은다.** LOD마다 빌드·축소 설정 사본을 배치가 쥔다(`FMeshBuildSettingsLayout`·`FMeshReductionSettingsLayout`). LOD 수도 배치가 쥔다(`LODCount`).
   - `IsApplyNeeded`(S 4554행)는 LOD 수나 어느 LOD의 사본이 메시와 다르면 참이다.
   - `ApplyChanges`(S 4588행)는 LOD 수, 빌드·축소 설정, 화면 크기를 메시에 쓴다. `Modify`만 부르고 Transaction은 열지 않는다.
   - 모은 값은 실행 취소 대상이 아니다. Details를 다시 지으면(`RefreshTool`) 사라진다.
2. **Apply Changes 단추**는 LOD Settings 범주 끝(S 3801행), 빌드 묶음 끝(S 927행), 축소 묶음 끝(S 1691행)에 있다. 모두 같은 일을 한다.
3. **스킨 메시는 LOD 수와 Nanite 설정만 모은다**(P 4612·4622행). 빌드·축소 설정은 바로 메시에 쓴다. 단추 글은 적용할 것이 있거나 LOD를 다시 만들 수 없으면 "Apply Changes", 아니면 "Regenerate"다(P 4504행).
4. **축소기가 없을 때**(`IsAutoMeshReductionAvailable` 거짓):

   | 칸 | 정적 메시 | 스킨 메시 |
   |---|---|---|
   | Number of LODs | 보이고 꺼짐, 툴팁이 이유를 말함(S 3782·4666행) | 숨김(P 3514행) |
   | Apply Changes(LOD Settings) | 보임 | 숨김(P 3536행) |
   | 축소 묶음 | 없음(S 3955행) | 없음(P 3151행) |

5. **창 닫기**(`StaticMeshEditor.cpp` 2722행): 정적 메시 창은 적용하지 않은 값이 있으면 Yes·No·Cancel로 묻는다. 에셋을 강제로 지우는 중이거나 보기 전용(View)이면 묻지 않는다(2726행). 스킨 메시 창은 묻지 않는다.
6. **에디터 끝내기**(`MainFrameHandler.h` 137–165행): 탭마다 닫아도 되는지 먼저 묻고, 그다음 저장을 묻는다.

### 9.2 결정

1. **축소기가 없으면 UE의 "없음" 모양이다.** Rocks에는 메시 축소기가 없다(MeshAnimationAssets 4.2절 — 축소 설정은 보존만 한다). 축소 설정을 고쳐도 결과가 바뀌지 않거나 `UnsupportedSetting` 경고만 난다. 고칠 수 있게 두면 되는 일처럼 보이므로 UE처럼 숨긴다.
   - 판정은 MeshTools `IsMeshReductionAvailable()` 하나다. 축소기가 생길 때까지 거짓이다.
   - `MeshDetailsLayout::StartArgs::reductionAvailable`로 받는다. 창은 위 함수 값을 주고, 시험은 참도 준다.
   - 8.7절 4의 스킨 메시 축소 묶음에도 이 조건을 더한다.
2. **모으는 것은 정적 메시 빌드 설정이다.** 축소 설정과 LOD 수는 축소기 단계(MX2c4)에서 더한다. 모으는 틀은 그때 그대로 쓴다.
3. **모은 값의 자리는 `MeshDetailsLayout`이다.** 창이 살아 있는 동안 남고, LOD를 바꿔 보거나 다시 지어도 남는다. UE는 LOD 범주를 숨기기만 하지만 Rocks는 다시 짓기 때문이다(8.7절 2).
4. **행은 사용자 정의 행이다.** UE도 필드 행이 아니라 `AddCustomRow`다. 필드 경로 행(ST6d7)은 문서에 바로 쓰므로 맞지 않는다. 이름과 범위는 필드 메타데이터에서 읽는다(스킨 메시 행과 같은 출처 — 글을 두 번 적지 않는다).

### 9.3 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX2c1 | 정적 메시 LOD Settings 범주(순서·Number of LODs·Auto Compute·Apply Changes), 빌드 묶음 모으기와 적용(9.4–9.6절), 축소기 조건 | MX2b4 |
| MX2c2 | 창 닫기·에디터 끝내기 때 묻기(9.7절 — 요청 MXR13) | MX2c1 |
| MX2c3 | 정적 메시 Remove LOD 단추(9.8절 — 요청 MXR14) | MX2c1 |
| MX2c4 | 축소 묶음, Number of LODs 켜기, 스킨 메시 Apply Changes·Regenerate(9.9절) | 메시 축소기 |

### 9.4 LOD Settings 범주(정적 메시)

순서는 S 3600–3816행이다. 사용자 정의 행이 필드 행보다 앞에 오므로 필드도 경로 행으로 넣고 기본 필드 행은 숨긴다.

| 차례 | tag | 행 | 켜짐 |
|---|---|---|---|
| 1 | `LODGroup` | 경로 행 `lodGroup` | 문서가 읽기 전용이 아닐 때 |
| 2 | `MinLOD` | 경로 행 `minLod` | LOD가 둘 이상 |
| 3 | `NumStreamedLODs` | 경로 행 `numStreamedLods` | LOD가 둘 이상 |
| 4 | `NumberOfLODs` | "Number of LODs" 숫자 칸(1–`StaticMeshMaxLods`) | MX2c4 전에는 늘 꺼짐 |
| 5 | `AutoComputeLOD` | "Auto Compute LOD Distances" 체크 | 문서가 읽기 전용이 아닐 때 |
| 6 | `ApplyChanges` | "Apply Changes" 단추(왼쪽 정렬) | 적용할 것이 있을 때 |

- **읽기 전용 문서**에서는 이 범주의 모든 행이 꺼진다. 사용자 정의 행은 Inspector가 대신 꺼 주지 않으므로 행의 `enabled`가 문서 상태를 본다.

- "LOD Import"는 MX2d다. LOD Group을 고를 때 그룹 기본값으로 덮어쓰는 동작(S 4423행)은 메시 LOD 그룹 테이블이 생길 때다.
- **Number of LODs 툴팁**(축소기 없음 — S 4666행): "Auto mesh reduction is unavailable! Please provide a mesh reduction interface such as Simplygon to use this feature or manually import LOD levels." Rocks에는 Simplygon 연결이 없으므로 "Automatic mesh reduction is not available. Import LOD levels instead."로 쓴다.
- **Auto Compute**(S 4473행): 끄면 계산하던 화면 크기를 각 LOD 기본값에 옮겨 쓴다. LOD 0은 1.0, 나머지는 `StaticMeshAutoScreenSizes` 값이다. 켤 때는 체크만 바꾼다.
  - 빌드 결과는 필요 없다. 축소기가 없는 동안 이 함수는 LOD 번호만으로 값을 정한다(UE는 축소 오차도 본다 — SM 3105행, MX2c4에서 함께 본다).
  - 체크와 화면 크기는 `EditFields` 한 번이다. 필드는 `autoComputeLodScreenSize`·`sourceLods`, 제목은 "Set Auto Compute LOD Distances"다.
  - 되돌리기 화살표는 없다(UE `AddCustomRow`와 같다).
- `sourceLods` 기본 필드 행은 이제 정적 메시에서도 숨긴다(8.7절 6의 임시 상태 끝).

### 9.5 빌드 묶음(정적 메시)

1. **자리와 조건.** Screen Size 뒤다(S 4110행). 원본이 있는 LOD에만 있다(`hasSource` — UE `IsMeshDescriptionValid`). 이름은 "Build Settings", tag는 `BuildSettings`, 처음에는 접혀 있다.
2. **행 차례**(S 584–943행): `recomputeNormals`, `recomputeTangents`, `useMikkTSpace`, `computeWeightedNormals`, `removeDegenerates`, `buildReversedIndexBuffer`, `useHighPrecisionTangentBasis`, `useFullPrecisionUVs`, `generateLightmapUVs`, `minLightmapResolution`, `srcLightmapIndex`, `dstLightmapIndex`, `buildScale`, `distanceFieldResolutionScale`, `generateDistanceFieldAsIfTwoSided`, `maxLumenMeshCards`, 그리고 "Apply Changes" 단추다. tag는 필드 도구 이름이다.
3. **칸.** bool은 체크, 정수와 실수는 숫자 칸(필드의 `Min`·`Max`), `buildScale`은 벡터 칸이다.
   - 숫자 칸은 끄는 동안의 값도 모은 값에 바로 쓴다(UE `OnValueChanged`).
   - `buildScale` 성분이 0에 가깝거나(1e-8 이하 — S 1238행) 빌드가 거절할 값이면 받지 않고 칸을 앞 값으로 되돌린다. 빌드의 판정(float 범위, 유한한 역수)은 MeshTools `IsMeshBuildScaleAxisValid` 하나로 나눠 쓴다.
   - `buildScale` 칸은 끌기와 축 색이 없고 확정할 때만 모은다(S 820행).
   - `removeDegenerates`는 Polyte가 켜진 메시에서 꺼진다(S 1013행). 그 값은 저장된 메시 값(`virtualGeometry.enabled`)에서 읽는다.
   - 끄는 것은 행의 `enabled`로 한다. 격자가 값 칸 맨 위 요소의 켜짐을 덮기 때문이다. 그래서 이름 글도 흐려진다(UE는 값 칸만 흐리다).
   - **확정하는 칸은 살아 있는 칸만이다.** 다시 짓기 전의 칸이 초점을 잃으며 확정한 값은 버린다(Generate Up To와 같은 규칙 — 8.6절). 값이 밖에서 바뀌었는데 아직 고치지 않은 글이면 새 값의 글로 바꾼다. 그래야 버린 값이나 옛 값이 되살아나지 않는다.
4. **읽기 전용 문서**에서는 이 묶음의 칸과 Apply Changes가 모두 꺼진다.
5. **행 자리.** 정적 메시의 LOD마다 빌드 행 17개(단추 포함)와 Screen Size, LOD Settings 6행을 행 예산(8.6절 8)에 미리 뺀다.

### 9.6 모으기와 적용

1. **상태.** LOD마다 `{base, value}`를 쥔다. `base`는 모으기 시작할 때의 메시 값, `value`는 고친 값이다. 고치지 않은 LOD는 항목이 없고 메시 값을 보인다. 고친 값이 `base`와 다시 같아지면 항목을 지운다.
2. **적용할 것이 있나**(`IsApplyNeeded`): 항목이 하나라도 있으면 참이다. 단추는 여기에 더해 문서가 읽기 전용이 아니어야 켜진다.
3. **단추 켜짐**은 모은 값이 바뀔 때마다 살아 있는 단추 모두에 바로 맞춘다. 격자가 값 칸 맨 위 요소의 켜짐을 행의 켜짐으로 덮으므로, 단추는 정렬 상자 안에 넣고 단추 자체를 켜고 끈다.
4. **적용**(`ApplyChanges`): `EditFields` 한 번이다. 필드는 `sourceLods`, 제목은 "Apply Changes"다. UE와 달리 실행 취소가 된다.
   - MeshTools `ApplyStaticMeshLodSettings(mesh, changes) → Result<bool>`가 쓴다. `changes`는 LOD 번호와 빌드 설정의 목록이고, LOD 번호가 범위 밖이면 InvalidArgument이고 아무것도 쓰지 않는다.
   - Auto Compute가 꺼져 있으면 화면 크기도 UE처럼 맞춘다(S 4614–4634행): LOD 0 기본값은 1.0이다. 뒤 LOD의 기본값이 앞 LOD보다 작지 않으면 `1 − 0.01 × LOD 번호`다. 플랫폼 덮어쓰기는 그대로 둔다. 값이 겹친 LOD가 여럿이면 결과가 작아지는 순서가 아닐 수 있다(UE와 같다).
   - Auto Compute가 켜져 있으면 화면 크기를 건드리지 않는다. 쓰이지 않는 값이고, 끌 때 다시 정해진다(UE는 이때도 고친다).
   - 성공하면 항목을 모두 지운다. 실패하면 Warning을 남기고 모은 값은 그대로다.
   - `EditFields`는 돌아오기 전에 문서 알림을 낸다. 그래서 적용이 성공하면 5번이 먼저 항목을 조용히 지운다.
5. **메시 값이 바뀌면**(적용·실행 취소·다시 하기·다른 창) 항목마다 새 메시 값과 견준다.

   | 새 메시 값 | 항목 |
   |---|---|
   | `base`와 같음 | 그대로 |
   | `value`와 같음 | 조용히 지움(적용됐거나 밖에서 같은 값이 됨) |
   | 그 밖 | 지우고 Warning |
   | 그 LOD의 원본이 없어짐, 메시의 LOD 수가 바뀜 | 지우고 Warning(LOD 수면 모든 항목) |

   - UE도 이때 다시 지으며 모은 값을 버린다. Warning은 "The unapplied build settings of LOD {n} were dropped because the mesh changed"이고 UE에는 없다.
   - LOD 수는 새 모양으로 바꾸기 전에 견준다. 메시를 읽지 못하면 항목을 그대로 두고 다음 알림이나 다시 짓기 때 견준다.
6. **실행 취소와의 관계.** 모으는 동안의 값은 Ctrl+Z로 되돌아가지 않는다(UE와 같다). 적용은 되돌아간다. 적용을 되돌리면 칸도 옛 값을 보인다.
7. **저장.** 적용하지 않은 값은 저장되지 않는다. 저장할 때 묻지 않는다(UE와 같다).

### 9.7 닫기 전에 묻기(MX2c2)

1. **글**(`StaticMeshEditor.cpp` 2731행): "Would you like to apply level of detail changes to {Name}?\n\n(No will lose all changes!)", 단추는 Yes·No·Cancel이다.
   - Yes: 적용하고 닫는다. 적용이 실패하면 닫지 않는다(UE는 실패를 모른다).
   - No: 버리고 닫는다. Cancel: 닫지 않는다.
2. **묻지 않는 때:** 모은 값이 없거나 문서가 읽기 전용이다. 읽기 전용이면 적용할 수 없어 Yes가 늘 실패한다.
3. **요청 MXR13 — 셸의 닫기 물음.** `AssetEditorContent`에 `Delegate<bool()> canClose`를 더한다. 비어 있으면 늘 닫는다.
   - host는 `OnWindowClosing(window, closeRequested = true)`에서 부른다. 이미 닫기로 정한 창(`closing`)이면 부르지 않는다. 거짓이면 닫기를 취소한다(창 집합이 이미 취소를 지원한다). 취소는 정상 동작이라 오류 로그가 없다.
   - 부르기 전에 초점이 있는 칸을 먼저 확정한다. 치던 값도 물음에 들어가야 한다.
   - 거짓을 돌려준 내용은 스스로 대화상자를 연다. 대화상자가 열려 있는 동안 다시 불리면 새로 열지 않고 거짓이다. 닫기로 정해지면 `AssetEditorWindow::RequestClose()`를 부른다. 이 길은 다시 묻지 않는다.
   - 창이 다른 까닭으로 닫히면(`Release`) 열린 대화상자도 닫고 답을 버린다. 창 하나에 물음은 하나다: 슬롯 지우기·Remove LOD 물음이 열려 있으면 그 물음을 닫고 닫기를 묻는다.
   - 패키지가 닫히거나 편집기 등록이 빠지거나 셸이 끝나는 길에서는 묻지 않는다(이미 막을 수 없다).
4. **에디터 끝내기.** 끝내기 사슬의 맨 앞에 에셋 창 물음을 더한다(9.1절 6의 순서).
   - 지금 `ShellExitPrompts::RequestExit`는 저장할 것이 없으면 바로 끝낸다. 모은 값은 문서를 dirty로 만들지 않으므로, 이 검사에 "물을 에셋 창이 있나"를 더한다.
   - 창을 하나씩 앞으로 가져와 묻는다. 하나라도 Cancel이면 끝내기를 멈춘다. Yes인데 적용이 실패해도 멈춘다. Yes로 적용한 값은 바로 뒤 저장 물음에 나온다.
   - **No는 답만 기억하고 버리지 않는다.** 뒤의 저장 물음을 취소하면 창이 남기 때문이다. 값은 창이 정말 닫힐 때 사라진다. 끝내기가 멈추면 기억한 답도 지운다.
   - 프로젝트 바꾸기도 창을 모두 닫으므로 같은 물음을 거친다. 폴더 저장(`ShellFolderSaving`)은 창을 닫지 않으므로 묻지 않는다.
   - 물음이 열려 있는 동안 온 다른 요청은 지금처럼 무시한다. 사람 없는 실행은 묻지 않는다.
   - 답을 기다리는 사슬이라 `canClose`의 답을 돌려받는 길이 필요하다. 세부 API는 구현 전에 Strata 문서(33장)에 적고 확인받는다.
5. 스킨 메시 창은 묻지 않는다(모으는 값이 없다).

### 9.8 Remove LOD(MX2c3)

1. **자리**(S 4120행): LOD 1부터 범주 맨 끝이다. 글 "Remove LOD", 툴팁 "Removes this LOD from the Static Mesh"다. LOD 0에는 없다.
2. **물음**(S 3847행): "Are you sure you want to remove LOD {Lod} from {Name}?" Yes·No다. 답하기 전에 문서가 바뀌었으면 Warning 뒤 지우지 않는다(슬롯 지우기와 같은 규칙).
3. **쓰기**: `EditFields(fields = {sourceLods, sectionInfo})`, 제목 "Staticmesh editor: Remove LOD {Lod}"다. MeshTools `RemoveStaticMeshLod(mesh, lod) → Result<void>`가 한다.
   - 그 LOD의 섹션 정보를 지우고, 뒤 LOD의 섹션 정보 번호를 하나 당긴다(SM 6005행).
   - 뒤 LOD의 `reduction.baseLod`가 지운 번호보다 크면 하나 줄인다. 지운 번호와 같으면 남은 LOD 가운데 바로 앞의 직접 만든 LOD를 쓴다(9.9절 2와 같은 규칙 — 생성 LOD를 다시 줄이지 않는다). 없으면 LOD 0이다. UE 정적 메시는 고치지 않아 없는 LOD나 자기보다 뒤 LOD를 가리킬 수 있다.
   - 결과는 늘 0 이상, 그 LOD 번호 이하다. 원래 값이 범위 밖이어도 자른다.
   - 축소 비율은 고치지 않는다. UE 스킨 메시는 기준 LOD가 바뀌면 비율도 나누지만(`LODUtilities.cpp` 351행), 축소기가 없는 동안은 보존 값이다. MX2c4에서 다시 본다.
   - `minLod`·`numStreamedLods`·`lodForCollision`은 고치지 않는다(UE와 같다).
   - LOD 0이거나 없는 번호면 InvalidArgument다.
4. LOD 수가 바뀌므로 모은 값은 버린다(9.6절 5). UE도 버린다.
5. **요청 MXR14 — 실행 취소가 bulk를 되찾기.** 지금은 LOD를 지우고 **저장한 뒤** 실행 취소하면 원본 메시를 되찾지 못한다.
   - 저장은 참조가 끊긴 bulk를 새 파일에 넣지 않는다. 그리고 저장소 테이블에서도 뺀다(`FilePackageBulkStore::PrepareRebind` — 재매핑에 없는 id는 NotFound). 그 뒤 실행 취소가 `MeshSourceData`를 돌려놓아도 bulk를 읽지 못하고, 다음 저장도 실패한다.
   - 방향: 저장이 빠뜨릴 bulk를 저장소 테이블에 id 그대로 남긴다. 구현 전에 AssetSystem 7장에 아래를 정해 적는다. 그 장의 "실행 취소는 다루지 않는다"는 문장도 고친다.
     1. **대상**은 재매핑에 없는 모든 id다. 앞 저장이 남긴 id(두 번째 저장)와 한 번도 저장하지 않은 id(임포트 → 실행 취소 → 저장 → 다시 하기)도 든다.
     2. **읽는 때**는 `PrepareRebind`와 파일 바꾸기 앞이다. `CommitRebind`는 저장소 revision이 그대로인지 확인하므로 `AddUnsaved`를 부르지 않고 준비한 테이블에 넣는다.
     3. **기록이 있는지**는 저장 계층이 모른다(기록은 EditorBackend에 있고 모든 에셋 문서가 나눠 쓴다). `EditorPackageCloseGuard`처럼 위 계층이 다는 연결점으로 묻는다. 기록이 비거나 예산으로 밀려나면 알린다.
     4. **놓기**는 테이블 항목만 뺀다. 이미 내준 `BulkBytes`는 패키지가 사는 동안 유효하다는 약속을 지킨다.
     5. **메모리**는 압축된 저장 byte로 쥐고 읽을 때 푼다. 양을 세어 실행 취소 예산에 넣는다.
     6. 읽지 못하면 저장을 멈추지 않고 Warning을 남긴다.
   - 기록이 없는 저장(도구·커맨드릿)은 지금과 같다.
   - AssetSystem 7장에 먼저 적고 구현한다. 이것이 끝나기 전에는 Remove LOD를 넣지 않는다.

### 9.9 축소기 뒤에 할 일(MX2c4)

축소기를 만드는 단계는 이 문서가 아니라 MeshAnimationAssets가 정한다. 담당은 아직 없다.

1. **정적 축소 묶음**(S 1385–1740행): Termination, Percent Triangles, Max Triangles Count, Percent Vertices, Max Vertices Count, Welding Threshold, Base LOD, Apply Changes. 비율은 0–100으로 보인다. Base LOD 상한은 원본이 있으면 그 LOD 번호, 없으면 하나 앞이다.
2. **LOD 더하기**(SM 5946행 `SetNumSourceModels`): 새 LOD의 `baseLod`는 바로 앞의 직접 만든 LOD이고, 삼각형 비율은 `0.5^(번호 − baseLod)`다. 줄이면 9.8절 3처럼 섹션 정보를 지운다.
3. **스킨 메시**: LOD 수를 모아 Apply Changes로 쓴다. 적용할 것이 없으면 단추 글이 "Regenerate"이고 LOD를 다시 만든다. LOD가 하나이고 적용할 것이 없으면 글은 "Apply Changes"이고 꺼진다.

### 9.10 UE와 다른 점

1. Apply Changes가 실행 취소된다(UE는 기록하지 않는다).
2. LOD를 바꿔 보거나 섹션을 고쳐도 모은 값이 남는다. UE는 Details를 다시 짓는 편집이면 버린다.
3. **Polyte 설정**은 UE에서 모았다가 적용하지만(`NaniteSettings->IsApplyNeeded`) Rocks는 바로 쓴다. 지금은 보존 값이라 빌드하지 않기 때문이다. Polyte 빌드가 생길 때 함께 옮긴다.
4. `distanceFieldReplacementMesh`는 UE에서 LOD마다 있는 빌드 설정이지만 Rocks는 메시 필드다(MeshAnimationAssets 4.1절). 그래서 "Build Settings" 범주의 필드 행으로 남고 바로 쓴다.
5. "UE4 Compatible UVs" 행이 없다(그 설정이 없다 — MeshAnimationAssets 4.1절).
6. Auto Compute 바꾸기도 실행 취소된다(UE는 `Modify`만 부른다 — S 4477행).
7. 없는 행: "Quality Level Min LOD"(S 3673행), "NoRef Streaming LOD Bias"(S 3720행), "Source Import Filename"(S 4086행 — MX2d에서 본다). 앞의 둘은 품질 단계별 값이 메시에 없다.
8. UE는 메시 카드 디버그 모드이면 늘 적용할 수 있다(S 4580행). Rocks에는 그 모드가 없다.
9. 닫기 물음을 건너뛰는 때가 더 넓다. UE는 강제 지우기와 보기 전용뿐이고, Rocks는 패키지 닫기와 편집기 등록 해제도 든다.

### 9.11 시험

- **MeshTools**(`StaticMeshLodEditingTests.cpp`):
  - `ApplyStaticMeshLodSettings`: 고른 LOD만 바뀜, 화면 크기 맞춤(LOD 0, 겹침, 플랫폼 덮어쓰기 유지), Auto Compute가 켜져 있으면 화면 크기 그대로, 같은 값이면 거짓, 범위 밖 번호면 그대로.
  - `IsMeshBuildScaleAxisValid`: 0, float 범위 밖, 역수가 무한, 음수.
  - `RemoveStaticMeshLod`(MX2c3): 가운데와 끝, 섹션 정보 번호, LOD 0 대체 값 유지, `baseLod`(뒤·같음·앞, 바로 앞이 생성 LOD, 범위 밖), LOD 0 거부.
- **EditorMesh**(`MeshDetailsApplyTests.cpp`):
  - LOD Settings 행 차례와 켜짐, 축소기 유무에 따른 Number of LODs와 축소 묶음(정적·스킨).
  - Auto Compute 끄기가 화면 크기를 옮김, 실행 취소 한 번에 둘 다 돌아옴.
  - 빌드 행 차례·이름·범위가 필드 메타데이터와 같음, 원본 없는 LOD에는 묶음이 없음.
  - 고쳐도 메시·revision·dirty가 그대로, 모든 단추가 켜짐, 값을 되돌리면 꺼짐.
  - LOD를 바꿔 보고 돌아와도 모은 값이 남음.
  - 적용 뒤 메시 값, 실행 취소, 다시 하기, 칸 값. 적용이 성공하면 Warning이 없음.
  - 밖에서 바뀌면 그 LOD만 버림, 모은 값과 같아지면 조용히 지움, 원본이 없어지거나 LOD 수가 바뀌면 버림, 관련 없는 편집(슬롯 이름)이면 그대로.
  - 치던 칸: 실행 취소·다시 짓기·LOD 수 바뀜 뒤 초점을 잃어도 옛 값이 모이지 않음.
  - `buildScale` 0 거부, Polyte 켜면 `removeDegenerates` 꺼짐, 읽기 전용이면 모두 꺼짐, 창을 닫은 뒤 부르면 아무 일 없음.
- **셸**(MX2c2 — `ShellAssetEditorsTests`): `canClose`가 거짓이면 창이 남음, `RequestClose`는 다시 묻지 않음, 패키지 닫기는 묻지 않음, 읽기 전용이면 묻지 않음, X 두 번에 대화상자 하나, 물음 중 창이 닫힘, Yes인데 적용 실패. 끝내기: 저장할 것이 없어도 물음, 순서와 Cancel, No 뒤 저장 물음에서 Cancel이면 모은 값이 남음.
- **bulk**(MX2c3): 지우기 → 저장 → 실행 취소 → 원본 읽기 → 저장 → 다시 열기. 두 번 저장한 뒤 실행 취소, 저장 뒤 다시 하기, 임포트 → 실행 취소 → 저장 → 다시 하기, 다른 패키지 저장, 기록이 비거나 밀려나면 놓음. 실행 취소 기록이 없으면 지금처럼 빠짐. `sourceLods` 길이 실행 취소가 bulk 참조까지 되돌리는지도 본다.
- **self-test**: 정적 메시 창 스냅샷에서 LOD Settings 범주와 펼친 Build Settings를 직접 본다.
