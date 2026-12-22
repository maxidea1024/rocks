## 10. MX2d — Reimport와 LOD Import

상태: 설계 초안(2026-12-22). 리뷰와 Strata 확인 전이다. 2장 MXD5(툴바 `Mesh` 묶음)와 요청 MXR5(제자리 재임포트)의 세부다. UE 근거의 줄임말은 SE = `StaticMeshEditor.cpp`, S = `StaticMeshEditorTools.cpp`, K = `SkeletalMeshEditor.cpp`, P = `PersonaMeshDetails.cpp`, F = `FbxMeshUtils.cpp`(모두 UE 5.8)다.

### 10.1 지금 상태

1. **세션 `Reimport`는 열린 출력을 먼저 닫는다**(RocksStrata 23장 STD51). 저장하지 않은 편집이 있으면 버릴지 묻는다. 메시 창에서 부르면 자기 창이 닫힌다.
2. **서비스 `AssetService::Reimport`는 결과를 바로 저장한다.** 임포터는 기록된 출력 객체를 연 채로 고치므로 제자리 고치기 자체는 이미 된다. 막는 것은 `PrepareReimport`의 Busy 판정(전부터 열려 있던 주 출력·출력)과 끝의 저장이다.
3. **재임포트는 되돌릴 수 없다.** 임포터는 `ResolveForWrite`로 쓰므로 실행 취소 기록기가 보지 못한다.
4. **에디터에는 메시 임포터가 없다.** `ProductImporterSet`은 텍스처·소리·커브·머티리얼·Plume·기본 도형만 등록한다. glTF·USD 임포터는 엔진 플러그인이고 Commandlet만 등록한다. 그래서 지금 에디터에서 재임포트할 수 있는 메시는 기본 도형뿐이다.
5. **LOD마다의 원본 파일 기록이 없다.** UE `FStaticMeshSourceModel::SourceImportFilename`·`FSkeletalMeshLODInfo::SourceImportFilename`과 `bImportWithBaseMesh`에 해당하는 값이 메시에 없다.

### 10.2 UE 동작

1. **명령 글**(`StaticMeshEditorActions.cpp` 29–36행). 단축키는 없다.

   | 글 | 도움말 |
   |---|---|
   | Reimport Mesh | Reimport the base mesh. |
   | Reimport Mesh With New File | Reimport the base mesh using a new source file. |
   | Reimport Mesh + LODs | Reimport the base mesh and all the custom LODs. |
   | Reimport Mesh + LODs With New File | Reimport the base mesh using a new source file and all the custom LODs (No new source file for the custom LODs). |
   | Reimport Mesh With Dialog | Reimport the base mesh and show the re-import dialog. |

2. **툴바**(SE 955–1003행). `Mesh` 묶음은 Asset 묶음 바로 뒤다. "Reimport Mesh" 단추와 펼침, "Reimport Mesh With Dialog" 단추와 펼침이 나란히 있다. 펼침 항목은 위 표의 앞 네 줄이고, 둘째 펼침은 같은 네 줄을 대화상자와 함께 한다. 스킨 메시의 펼침에는 하위 메뉴 "Reimport Content"(Geometry·Skinning And Weights)가 더 있다(K 536–620행).
3. **결과는 메모리에만 있다.** 열린 객체를 고치고 패키지를 dirty로 두며 저장하지 않는다. 창과 카메라는 그대로다(SE 2683행 `OnObjectReimported`).
4. **원본이 없으면 새 파일을 묻는다**(`bAskForNewFileIfMissing` 참). 끝나면 알림을 띄운다.
5. **"+ LODs"**(SE 1909행). 기본 메시가 성공하면 LOD 1부터 차례로 `ImportMeshLODDialog`를 부른다. 기본 메시와 같은 파일에서 온 LOD(`bImportWithBaseMesh`)와 생성 LOD는 건너뛴다. 스킨 메시는 다시 읽은 LOD를 기준으로 삼는 생성 LOD를 다시 만든다(K 1468행).
6. **LOD Import 행**(S 3628행, P 3492행). LOD Settings 범주의 콤보다. 항목은 "Base LOD", LOD마다 "Reimport LOD Level {0}", 끝에 "Import LOD Level {0}"이다. "Base LOD"를 고르면 아무 일도 없다. 새로 넣은 정적 메시 LOD는 `BaseLODModel`이 자기 번호가 된다(S 4549행).
7. **Source Import Filename 행**(S 4084행). LOD 1부터, 원본이 있는 LOD에만 있다. 파일 고르기 칸이다.
8. **스킨 메시 LOD 단추**(P 495–530행). "Reimport"는 원본 파일이 있을 때만 켜지고 "Reimport (New File)"은 늘 켜진다.

### 10.3 결정

- **MXD13 제자리 재임포트는 메모리에서 한다.** 열린 출력은 닫지 않고 그 객체를 고친 뒤 dirty로 둔다. 저장은 사용자가 한다. 저장하지 않은 편집은 버리지 않으므로 묻지 않는다. 임포터가 지키는 사용자 편집(슬롯 머티리얼·섹션 정보·천)은 열린 객체의 지금 값에서 읽는다.
  - 닫혀 있던 출력과 새 출력도 열린 채 dirty로 남는다. 한 재임포트의 결과가 일부만 디스크에 있으면 서로 맞지 않기 때문이다. Save All과 종료 전 저장 창에 나온다.
  - 임포트 기록(`SetImportRecord`)도 메모리에만 바꾸고 저장이 쓴다.
- **MXD14 재임포트를 실행 취소할 수 있게 한다.** UE는 되돌릴 수 없다. Rocks에서 필요한 까닭은 둘이다. 임포터가 중간에 실패하면 열린 객체를 원래 값으로 돌려야 하고(지금은 연 패키지를 버리면 됐다), 열린 문서의 앞선 실행 취소 기록이 재임포트 뒤에도 맞아야 한다.
  - Transaction 하나에 출력 객체마다 모든 편집 필드의 값 기록과, 임포트 기록을 바꾸는 구조 단계(`StructuralStep`) 하나를 담는다. 제목은 "Reimport {Name}"이다.
  - 실패하면 Cancel이 값을 돌린다. 이번에 새로 연 패키지는 닫는다.
  - 원본 메시의 bulk는 AssetSystem 23장(UB1·UB2)이 지킨다.
- **MXD15 원본이 없으면 새 파일을 고르게 한다.** 취소하면 아무 일도 없다. 실패는 메시지 창으로 원인을 알린다.
- **MXD16 Asset Browser의 재임포트는 STD51 그대로 둔다.** 열린 에셋을 브라우저에서 재임포트할 때도 제자리로 바꾸면 UE와 같아지지만, 브라우저 쪽 물음과 진행 창이 함께 바뀌므로 Strata가 정한다.
- **MXD17 LOD 원본 기록.** 정적 메시와 스킨 메시의 LOD에 에디터 전용 필드 둘을 더한다: 원본 파일(원본 루트 기준 경로 — 임포트 기록과 같은 형식)과 기본 메시와 함께 임포트했는지다. 쿠킹 키에는 넣지 않는다(결과 메시가 같다).
- **MXD18 LOD 임포트는 같은 임포터로 한다.** 임포터에 고른 파일을 읽혀 LOD 하나의 `MeshSource`를 얻고, 그 값만 대상 LOD에 넣는다. 파일이 LOD를 여럿 가지면 첫 LOD를 쓴다(UE F 189행은 이름이 맞는 LOD를 찾는다 — 10.6절 2). 새 LOD의 `reduction.baseLod`는 자기 번호다. 스킨 메시는 본 이름으로 맞추고, 메시에 없는 본에 묶인 정점이 있으면 실패한다.

### 10.4 공개 API

1. **서비스**: `AssetService::ReimportOpen(lock, path, overrides, …)`. `Reimport`와 본문을 같이 쓰고 다음만 다르다.
   - 전부터 열려 있던 출력이 Busy가 아니다.
   - 저장 단계 대신 `SetImportRecord`와 `MarkDirty`만 한다.
   - 임포터가 쓰기 전에 출력 객체를 호출자에게 알린다(`AssetReimportObserver::OnBeforeWrite(objects)`). EditorBackend가 여기서 값을 기록한다.
   - 다른 에셋 고치기(`EditAsset` — 스켈레톤에 본 더하기)의 대상도 dirty여도 되고, 같은 방식으로 기록한다.
2. **편집 기반**: `AssetEditing::Reimport(id, newSource, report)`가 앞검사(열린 Transaction·끌기 없음), Transaction 열기, 서비스 호출, 끝내기나 Cancel을 한다. 문서는 그대로이고 끝에 문서 구독자에게 내용이 통째로 바뀌었다고 알린다.
3. **메시 도구**: `ImportMeshLod(mesh, lod, source)`(정적·스킨)는 값을 만들기만 하고, 쓰기는 지금처럼 `EditFields` 한 번이다.

### 10.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX2d1 | 에디터에 glTF·USD 임포터 등록(`RocksStrata` 타깃의 플러그인과 호스트 등록 — Commandlet과 같은 방식) | Strata 확인 |
| MX2d2 | 제자리 재임포트(MXD13–MXD15): 서비스 `ReimportOpen`, 임포트 기록 구조 단계, `AssetEditing::Reimport` | Strata 확인 |
| MX2d3 | 툴바 `Mesh` 묶음과 명령(정적·스킨). 대화상자 갈래는 임포터 옵션 struct를 Inspector로 보인다 | MX2d2 |
| MX2d4 | LOD 원본 기록(MXD17)과 LOD 임포트(MXD18): LOD Import 행, Source Import Filename 행, 스킨 메시 LOD 단추, "+ LODs" | MX2d2 |
| MX2d5 | 스킨 메시 "Reimport Content"(Geometry·Skinning And Weights) | MX2d3 |

"Reimport Mesh + LODs" 두 항목은 MX2d4에서 더한다. 그 전에는 메뉴에 두지 않는다.

### 10.6 UE와 다른 점

1. **재임포트를 실행 취소할 수 있다**(MXD14).
2. **LOD 임포트는 파일의 첫 LOD를 쓴다.** UE는 FBX 노드 이름의 `LOD{n}`을 찾는다. glTF에는 LOD 표준이 없다. FBX 임포터가 생기면 맞춘다.
3. **LOD Group 물음 없음.** 메시 LOD 그룹 테이블이 아직 없다(9.10절).
4. **비동기가 아니다.** UE Interchange는 비동기로 읽는다. Rocks 임포트 worker process는 AssetSystem의 후속이고, 그때까지 셸 진행 창을 띄운다(RocksStrata 23.9절).

### 10.7 구현 전에 확인할 것

1. 값 기록이 받지 않는 필드 모양이 메시·스켈레톤·머티리얼에 있는지. 있으면 실행 취소가 불완전해지고 실패 되돌리기도 깨지므로 먼저 보강한다.
2. 임포터가 하위 객체를 새로 만드는지. 만들면 값 기록만으로는 부족하고 생성 구조 단계가 필요하다.
3. 원소 재임포트 전파(텍스처 묶음)가 열린 대상에서도 저장하지 않게 되는지. 메시에는 해당이 없지만 서비스 본문을 같이 쓴다.
4. glTF·USD 임포터가 에디터 타깃에서 켜질 때 모듈 의존과 실행 파일 크기.

### 10.8 시험

- **서비스**(EngineTests): 열린 출력 그대로 두고 갱신, 저장하지 않은 편집 보존, 파일이 바뀌지 않음, 닫힌 출력·새 출력이 dirty로 남음, 임포터가 첫 쓰기 뒤 실패, 기존 `Reimport` 동작 그대로.
- **편집 기반**(EditorTests): 실행 취소·다시 하기(원본 bulk와 임포트 기록 포함), 저장 뒤 실행 취소, 실패하면 값과 앞선 실행 취소 기록이 그대로, 열린 Transaction이나 끌기 중이면 Busy.
- **창**(EditorTests·self-test): 재임포트 뒤 창이 열린 채 새 값, 고른 LOD 유지, 모아 둔 빌드 설정은 9장 규칙대로, 원본이 없을 때 물음과 취소, 읽기 전용이면 명령이 꺼짐.
- **LOD**: 새 LOD와 있는 LOD, 원본 파일 기록, 없는 본, 기본 메시와 함께 온 LOD 건너뛰기, 화면 글.
