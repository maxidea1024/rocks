# 메시 편집기(MeshEditor) 설계

## 9. MX2c 세부 — LOD 설정과 Apply Changes

줄 번호는 UE 5.8이다. S는 `StaticMeshEditorTools.cpp`, P는 `PersonaMeshDetails.cpp`, SM은 `StaticMesh.cpp`다.

### 9.1 UE 사실

1. **정적 메시는 값을 모은다.** LOD마다 빌드·축소 설정 사본을 배치가 쥔다(`FMeshBuildSettingsLayout`·`FMeshReductionSettingsLayout`). LOD 수도 배치가 쥔다(`LODCount`).
   - `IsApplyNeeded`(S 4554행)는 LOD 수나 어느 LOD의 사본이 메시와 다르면 참이다.
   - `ApplyChanges`(S 4588행)는 LOD 수, 빌드·축소 설정, 화면 크기를 메시에 쓴다. `Modify`만 부르고 Transaction은 열지 않는다.
   - 모은 값은 실행 취소 대상이 아니다. Details를 다시 지으면(`RefreshTool`) 사라진다.
2. **Apply Changes 단추**는 LOD Settings 범주 끝(S 3801행), 빌드 묶음 끝(S 927행), 축소 묶음 끝(S 1691행)에 있다. 모두 같은 일을 한다.
3. **스킨 메시는 LOD 수만 모은다**(P 4612행). 빌드·축소 설정은 바로 메시에 쓴다. 단추 글은 적용할 것이 없으면 "Regenerate"다(P 4504행).
4. **축소기가 없을 때**(`IsAutoMeshReductionAvailable` 거짓):

   | 칸 | 정적 메시 | 스킨 메시 |
   |---|---|---|
   | Number of LODs | 보이고 꺼짐, 툴팁이 이유를 말함(S 3782·4666행) | 숨김(P 3514행) |
   | Apply Changes(LOD Settings) | 보임 | 숨김(P 3536행) |
   | 축소 묶음 | 없음(S 3955행) | 없음(P 3151행) |

5. **창 닫기**(`StaticMeshEditor.cpp` 2721행): 정적 메시 창은 적용하지 않은 값이 있으면 Yes·No·Cancel로 묻는다. 스킨 메시 창은 묻지 않는다.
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
| 1 | `LODGroup` | 경로 행 `lodGroup` | 늘 |
| 2 | `MinLOD` | 경로 행 `minLod` | LOD가 둘 이상 |
| 3 | `NumStreamedLODs` | 경로 행 `numStreamedLods` | LOD가 둘 이상 |
| 4 | `NumberOfLODs` | "Number of LODs" 숫자 칸(1–`StaticMeshMaxLods`) | 축소기가 있을 때 |
| 5 | `AutoComputeLOD` | "Auto Compute LOD Distances" 체크 | 늘 |
| 6 | `ApplyChanges` | "Apply Changes" 단추(왼쪽 정렬) | 적용할 것이 있을 때 |

- "LOD Import"는 MX2d다. LOD Group을 고를 때 그룹 기본값으로 덮어쓰는 동작(S 4423행)은 메시 LOD 그룹 테이블이 생길 때다.
- **Number of LODs 툴팁**(축소기 없음 — S 4666행): "Auto mesh reduction is unavailable! Please provide a mesh reduction interface such as Simplygon to use this feature or manually import LOD levels." Rocks에는 Simplygon 연결이 없으므로 "Automatic mesh reduction is not available. Import LOD levels instead."로 쓴다.
- **Auto Compute**(S 4473행): 끄면 계산하던 화면 크기를 각 LOD 기본값에 옮겨 쓴다. LOD 0은 1.0, 나머지는 `StaticMeshAutoScreenSizes` 값이다. 켤 때는 체크만 바꾼다.
  - 8.7절 7은 빌드 결과가 필요하다고 적었지만 아니다. 이 함수는 LOD 번호만으로 값을 정한다.
  - 체크와 화면 크기는 `EditFields` 한 번이다. 필드는 `autoComputeLodScreenSize`·`sourceLods`, 제목은 "Set Auto Compute LOD Distances"다.
  - 되돌리기 화살표는 값이 기본값(참)과 다를 때 보이고, 누르면 켠다.
- `sourceLods` 기본 필드 행은 이제 정적 메시에서도 숨긴다(8.7절 6의 임시 상태 끝).

### 9.5 빌드 묶음(정적 메시)

1. **자리와 조건.** Screen Size 뒤다(S 4110행). 원본이 있는 LOD에만 있다(`hasSource` — UE `IsMeshDescriptionValid`). 이름은 "Build Settings", tag는 `BuildSettings`, 처음에는 접혀 있다.
2. **행 차례**(S 584–943행): `recomputeNormals`, `recomputeTangents`, `useMikkTSpace`, `computeWeightedNormals`, `removeDegenerates`, `buildReversedIndexBuffer`, `useHighPrecisionTangentBasis`, `useFullPrecisionUVs`, `generateLightmapUVs`, `minLightmapResolution`, `srcLightmapIndex`, `dstLightmapIndex`, `buildScale`, `distanceFieldResolutionScale`, `generateDistanceFieldAsIfTwoSided`, `maxLumenMeshCards`, 그리고 "Apply Changes" 단추다. tag는 필드 도구 이름이다.
3. **칸.** bool은 체크, 정수와 실수는 숫자 칸(필드의 `Min`·`Max`), `buildScale`은 벡터 칸이다.
   - 숫자 칸은 끄는 동안의 값도 모은 값에 바로 쓴다(UE `OnValueChanged`).
   - `buildScale` 성분이 0에 가까우면(1e-8 이하) 받지 않고 칸을 앞 값으로 되돌린다(S 1238행).
   - `removeDegenerates`는 Polyte가 켜진 메시에서 꺼진다(S 1013행). 그 값은 저장된 메시 값(`virtualGeometry.enabled`)에서 읽는다.
4. **읽기 전용 문서**에서는 이 묶음의 칸과 Apply Changes가 모두 꺼진다.

### 9.6 모으기와 적용

1. **상태.** LOD마다 `{base, value}`를 쥔다. `base`는 모으기 시작할 때의 메시 값, `value`는 고친 값이다. 고치지 않은 LOD는 항목이 없고 메시 값을 보인다. 고친 값이 `base`와 다시 같아지면 항목을 지운다.
2. **적용할 것이 있나**(`IsApplyNeeded`): 항목이 하나라도 있으면 참이다.
3. **단추 켜짐**은 모은 값이 바뀔 때마다 살아 있는 단추 모두에 바로 맞춘다. 격자가 값 칸 맨 위 요소의 켜짐을 행의 켜짐으로 덮으므로, 단추는 정렬 상자 안에 넣고 단추 자체를 켜고 끈다.
4. **적용**(`ApplyChanges`): `EditFields` 한 번이다. 필드는 `sourceLods`, 제목은 "Apply Changes"다. UE와 달리 실행 취소가 된다.
   - MeshTools `ApplyStaticMeshLodSettings(mesh, changes) → Result<bool>`가 쓴다. `changes`는 LOD 번호와 빌드 설정의 목록이고, LOD 번호가 범위 밖이면 InvalidArgument이고 아무것도 쓰지 않는다.
   - 화면 크기도 UE처럼 맞춘다(S 4614–4634행): LOD 0 기본값은 1.0이다. 뒤 LOD의 기본값이 앞 LOD보다 작지 않으면 `1 − 0.01 × LOD 번호`다. 플랫폼 덮어쓰기는 그대로 둔다.
   - 성공하면 항목을 모두 지운다. 실패하면 Warning을 남기고 모은 값은 그대로다.
5. **메시가 밖에서 바뀌면**(실행 취소·다시 하기·다른 창): 그 LOD의 메시 값이 `base`와 다르면 그 LOD의 항목을 지운다. LOD 수가 바뀌면 모두 지운다. UE도 이때 다시 지으며 모은 값을 버린다. 버린 항목이 있으면 Warning을 남긴다("The unapplied build settings of LOD {n} were dropped because the mesh changed"). UE에는 이 로그가 없다.
6. **실행 취소와의 관계.** 모으는 동안의 값은 Ctrl+Z로 되돌아가지 않는다(UE와 같다). 적용은 되돌아간다. 적용을 되돌리면 칸도 옛 값을 보인다.
7. **저장.** 적용하지 않은 값은 저장되지 않는다. 저장할 때 묻지 않는다(UE와 같다).

### 9.7 닫기 전에 묻기(MX2c2)

1. **글**(`StaticMeshEditor.cpp` 2731행): "Would you like to apply level of detail changes to {Name}?\n\n(No will lose all changes!)", 단추는 Yes·No·Cancel이다.
   - Yes: 적용하고 닫는다. 적용이 실패하면 닫지 않는다(UE는 실패를 모른다).
   - No: 버리고 닫는다. Cancel: 닫지 않는다.
2. **요청 MXR13 — 셸의 닫기 물음.** `AssetEditorContent`에 `Delegate<bool()> canClose`를 더한다. 비어 있으면 늘 닫는다.
   - 사용자가 창을 닫으면 host가 `OnWindowClosing(window, closeRequested = true)`에서 부른다. 거짓이면 닫기를 취소한다(창 집합이 이미 취소를 지원한다).
   - 거짓을 돌려준 내용은 스스로 대화상자를 연다. 닫기로 정해지면 `AssetEditorWindow::RequestClose()`를 부른다. 이 길은 다시 묻지 않는다.
   - 패키지가 닫히거나 편집기 등록이 빠지거나 셸이 끝나는 길에서는 묻지 않는다(UE `AssetForceDeleted`와 같은 까닭 — 이미 막을 수 없다).
3. **에디터 끝내기.** `ShellExitPrompts` 사슬의 맨 앞에 에셋 창 물음을 더한다(9.1절 6의 순서). 창을 하나씩 앞으로 가져와 묻고, 하나라도 Cancel이면 끝내기를 멈춘다. Yes로 적용한 값은 바로 뒤 저장 물음에 나온다. 사람 없는 실행은 묻지 않는다.
   - 이 사슬은 답을 기다려야 하므로 `canClose`의 답을 돌려받는 길이 필요하다. 세부 API는 구현 전에 Strata 문서(33장)에 적고 확인받는다.
4. 스킨 메시 창은 묻지 않는다(MX2c1에는 모으는 값이 없다).

### 9.8 Remove LOD(MX2c3)

1. **자리**(S 4120행): LOD 1부터 범주 맨 끝이다. 글 "Remove LOD", 툴팁 "Removes this LOD from the Static Mesh"다. LOD 0에는 없다.
2. **물음**(S 3847행): "Are you sure you want to remove LOD {Lod} from {Name}?" Yes·No다. 답하기 전에 문서가 바뀌었으면 Warning 뒤 지우지 않는다(슬롯 지우기와 같은 규칙).
3. **쓰기**: `EditFields(fields = {sourceLods, sectionInfo})`, 제목 "Staticmesh editor: Remove LOD {Lod}"다. MeshTools `RemoveStaticMeshLod(mesh, lod) → Result<void>`가 한다.
   - 그 LOD의 섹션 정보를 지우고, 뒤 LOD의 섹션 정보 번호를 하나 당긴다(SM 6005행).
   - 뒤 LOD의 `reduction.baseLod`가 지운 번호보다 크면 하나 줄인다. 지운 번호와 같으면 지운 LOD의 `baseLod`를 쓰고, 그것도 자기 자신이었으면 지운 번호 − 1이다. UE 정적 메시는 고치지 않아 없는 LOD나 자기보다 뒤 LOD를 가리킬 수 있다(스킨 메시는 고친다).
   - `minLod`·`numStreamedLods`·`lodForCollision`은 고치지 않는다(UE와 같다).
   - LOD 0이거나 없는 번호면 InvalidArgument다.
4. LOD 수가 바뀌므로 모은 값은 버린다(9.6절 5). UE도 버린다.
5. **요청 MXR14 — 실행 취소가 bulk를 되찾기.** 지금은 LOD를 지우고 **저장한 뒤** 실행 취소하면 원본 메시를 되찾지 못한다.
   - 저장은 참조가 끊긴 bulk를 새 파일에 넣지 않는다. 그리고 저장소 테이블에서도 뺀다(`FilePackageBulkStore::PrepareRebind` — 재매핑에 없는 id는 NotFound). 그 뒤 실행 취소가 `MeshSourceData`를 돌려놓아도 bulk를 읽지 못하고, 다음 저장도 실패한다.
   - 방향: 그 패키지의 실행 취소 기록이 남아 있으면, 저장은 빠지는 bulk를 파일을 바꾸기 전에 메모리로 읽어 저장하지 않은 bulk로 남긴다. id는 그대로다. 기록이 비워지면(패키지 닫기 등) 놓는다. 읽지 못하면 저장을 멈추지 않고 Warning을 남긴다.
   - 기록이 없는 저장(도구·커맨드릿)은 지금과 같다.
   - AssetSystem 7장에 먼저 적고 구현한다. 이것이 끝나기 전에는 Remove LOD를 넣지 않는다.

### 9.9 축소기 뒤에 할 일(MX2c4)

축소기를 만드는 단계는 이 문서가 아니라 MeshAnimationAssets가 정한다. 담당은 아직 없다.

1. **정적 축소 묶음**(S 1385–1740행): Termination, Percent Triangles, Max Triangles Count, Percent Vertices, Max Vertices Count, Welding Threshold, Base LOD, Apply Changes. 비율은 0–100으로 보인다. Base LOD 상한은 원본이 있으면 그 LOD 번호, 없으면 하나 앞이다.
2. **LOD 더하기**(SM 5946행 `SetNumSourceModels`): 새 LOD의 `baseLod`는 바로 앞의 직접 만든 LOD이고, 삼각형 비율은 `0.5^(번호 − baseLod)`다. 줄이면 9.8절 3처럼 섹션 정보를 지운다.
3. **스킨 메시**: LOD 수를 모아 Apply Changes로 쓴다. 적용할 것이 없으면 단추 글이 "Regenerate"이고 LOD를 다시 만든다. LOD가 하나이고 적용할 것이 없으면 꺼진다.

### 9.10 UE와 다른 점

1. Apply Changes가 실행 취소된다(UE는 기록하지 않는다).
2. LOD를 바꿔 보거나 섹션을 고쳐도 모은 값이 남는다. UE는 Details를 다시 짓는 편집이면 버린다.
3. **Polyte 설정**은 UE에서 모았다가 적용하지만(`NaniteSettings->IsApplyNeeded`) Rocks는 바로 쓴다. 지금은 보존 값이라 빌드하지 않기 때문이다. Polyte 빌드가 생길 때 함께 옮긴다.
4. `distanceFieldReplacementMesh`는 UE에서 LOD마다 있는 빌드 설정이지만 Rocks는 메시 필드다(MeshAnimationAssets 4.1절). 그래서 "Build Settings" 범주의 필드 행으로 남고 바로 쓴다.
5. "UE4 Compatible UVs" 행이 없다(그 설정이 없다 — MeshAnimationAssets 4.1절).

### 9.11 시험

- **MeshTools**(`StaticMeshLodEditingTests.cpp`):
  - `ApplyStaticMeshLodSettings`: 고른 LOD만 바뀜, 화면 크기 맞춤(LOD 0, 겹침, 플랫폼 덮어쓰기 유지), 같은 값이면 거짓, 범위 밖 번호면 그대로.
  - `RemoveStaticMeshLod`(MX2c3): 가운데와 끝, 섹션 정보 번호, LOD 0 대체 값 유지, `baseLod` 세 경우, LOD 0 거부.
- **EditorMesh**(`MeshDetailsApplyTests.cpp`):
  - LOD Settings 행 차례와 켜짐, 축소기 유무에 따른 Number of LODs와 축소 묶음(정적·스킨).
  - Auto Compute 끄기가 화면 크기를 옮김, 실행 취소 한 번에 둘 다 돌아옴.
  - 빌드 행 차례·이름·범위가 필드 메타데이터와 같음, 원본 없는 LOD에는 묶음이 없음.
  - 고쳐도 메시·revision·dirty가 그대로, 모든 단추가 켜짐, 값을 되돌리면 꺼짐.
  - LOD를 바꿔 보고 돌아와도 모은 값이 남음.
  - 적용 뒤 메시 값, 실행 취소, 다시 하기, 칸 값.
  - 밖에서 바뀌면 그 LOD만 버림, 관련 없는 편집(슬롯 이름)이면 그대로.
  - `buildScale` 0 거부, Polyte 켜면 `removeDegenerates` 꺼짐, 읽기 전용이면 모두 꺼짐, 창을 닫은 뒤 부르면 아무 일 없음.
- **셸**(MX2c2 — `ShellAssetEditorsTests`): `canClose`가 거짓이면 창이 남음, `RequestClose`는 다시 묻지 않음, 패키지 닫기는 묻지 않음, 끝내기 사슬의 순서와 Cancel.
- **bulk**(MX2c3): 지우기 → 저장 → 실행 취소 → 원본 읽기 → 저장 → 다시 열기. 실행 취소 기록이 없으면 지금처럼 빠짐.
- **self-test**: 정적 메시 창 스냅샷에서 LOD Settings 범주와 펼친 Build Settings를 직접 본다.
