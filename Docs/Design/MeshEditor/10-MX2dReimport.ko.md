## 10. MX2d — Reimport와 LOD Import

상태: 설계(2026-12-22 — 리뷰 반영). Strata 확인 전이다. 2장 MXD5(툴바 `Mesh` 묶음)와 요청 MXR5(제자리 재임포트)의 세부다. UE 근거의 줄임말은 SE = `StaticMeshEditor.cpp`, S = `StaticMeshEditorTools.cpp`, K = `SkeletalMeshEditor.cpp`, P = `PersonaMeshDetails.cpp`, F = `FbxMeshUtils.cpp`(모두 UE 5.8)다.

### 10.1 지금 상태

1. **세션 `Reimport`는 열린 출력을 먼저 닫는다**(RocksStrata 23장 STD51). 저장하지 않은 편집이 있으면 버릴지 묻는다. 메시 창에서 부르면 자기 창이 닫힌다.
2. **서비스 `AssetService::Reimport`는 결과를 바로 저장한다.** 임포터는 기록된 출력 객체를 연 채로 고치므로 제자리 고치기 자체는 이미 된다. 막는 것은 넷이다: `PrepareReimport`의 Busy 판정(전부터 열려 있던 주 출력·출력), `EditAsset`과 전파의 dirty Busy 판정, 디스크 색인과 임포트 기록의 비교, 끝의 저장.
3. **재임포트는 되돌릴 수 없다.** 임포터는 `ResolveForWrite`로 쓰므로 실행 취소 기록기가 보지 못한다.
4. **에디터에는 메시 임포터가 없다.** `ProductImporterSet`은 텍스처·소리·커브·머티리얼·Plume·기본 도형만 등록한다. glTF·USD 임포터는 엔진 플러그인이고 Commandlet만 등록한다. 그래서 지금 에디터에서 재임포트할 수 있는 메시는 기본 도형뿐이다.
5. **재임포트가 사용자 것을 지우는 곳이 있다**(MXD19가 고친다).
   - `StaticMeshImport`·`SkeletalMeshImport`는 LOD 목록을 통째로 바꾼다. 따로 넣은 LOD와 생성 LOD가 사라진다.
   - `StaticMeshImport`는 원본에 충돌이 없어도 `simpleCollision`을 비운다.
   - `ImportSurfaceMaterial`은 `traits`와 그래프를, `ImportSurfaceTexture`는 색 공간·압축·주소·필터를 늘 덮어쓴다.
6. **LOD마다의 원본 파일 기록이 없다.** UE `FStaticMeshSourceModel::SourceImportFilename`·`FSkeletalMeshLODInfo::SourceImportFilename`과 `bImportWithBaseMesh`에 해당하는 값이 메시에 없다.

### 10.2 UE 동작

1. **명령 글**(`StaticMeshEditorActions.cpp` 29–36행). 단축키는 없다. 스킨 메시는 두 도움말이 다르다(`SkeletalMeshEditorCommands.cpp` 12–18행): 넷째는 "… (No new source file for LODs).", 다섯째는 "Reimport the base mesh with dialog."이다.

   | 글 | 도움말 |
   |---|---|
   | Reimport Mesh | Reimport the base mesh. |
   | Reimport Mesh With New File | Reimport the base mesh using a new source file. |
   | Reimport Mesh + LODs | Reimport the base mesh and all the custom LODs. |
   | Reimport Mesh + LODs With New File | Reimport the base mesh using a new source file and all the custom LODs (No new source file for the custom LODs). |
   | Reimport Mesh With Dialog | Reimport the base mesh and show the re-import dialog. |

2. **툴바**(SE 955–1003행). `Mesh` 묶음은 Asset 묶음 바로 뒤다. "Reimport Mesh" 단추와 펼침, "Reimport Mesh With Dialog" 단추와 펼침이 나란히 있다. 첫 펼침 항목은 위 표의 앞 네 줄이다. 둘째 펼침은 첫 항목이 "Reimport Mesh With Dialog"이고 나머지 세 줄은 같으며, 모두 대화상자와 함께 한다. 스킨 메시의 펼침에는 하위 메뉴 "Reimport Content"(Geometry·Skinning And Weights)가 더 있다(K 536–620행). 이 항목은 늘 새 파일을 묻고, 원본이 여럿이면 원본별 하위 메뉴가 된다.
3. **결과는 메모리에만 있다.** 열린 객체를 고치고 패키지를 dirty로 두며 저장하지 않는다. 창과 카메라는 그대로다(SE 2683행 `OnObjectReimported`).
4. **원본이 없으면 새 파일을 묻는다**(`bAskForNewFileIfMissing` 참). 끝나면 알림을 띄운다.
5. **"+ LODs"**(SE 1909행). 기본 메시가 성공하면 LOD 1부터 차례로 `ImportMeshLODDialog`를 부른다. 기본 메시와 같은 파일에서 온 LOD(`bImportWithBaseMesh`)와 생성 LOD는 건너뛴다. 자기 메시가 있어도 축소가 켜진 LOD는 생성 LOD로 본다(`IsReductionActive`). 스킨 메시의 "+ LODs With New File"은 도움말과 달리 LOD마다 새 파일을 묻는다(K 1406행 `ReimportLodInChain`). 스킨 메시는 다시 읽은 LOD를 기준으로 삼는 생성 LOD를 다시 만든다(K 1468행).
6. **LOD Import 행**(S 3628행, P 3492행). LOD Settings 범주의 콤보다. 첫 항목은 정적 메시가 "LOD 0"(S 4397행), 스킨 메시가 "Base LOD"(P 4599행)이고, 이어 LOD마다 "Reimport LOD Level {0}", 끝에 "Import LOD Level {0}"이다. 첫 항목을 고르면 아무 일도 없다. 새로 넣은 정적 메시 LOD는 `BaseLODModel`이 자기 번호가 된다(S 4544행).
7. **Source Import Filename 행**(S 4084행). LOD 1부터, 원본이 있는 LOD에만 있다. 파일 고르기 칸이다.
8. **재임포트가 지키는 것.** 기본 메시와 함께 오지 않은 LOD는 남는다(`bImportWithBaseMesh`). 머티리얼(`UMaterial`)은 노드를 모두 지우고 다시 만든다(`InterchangeMaterialFactory.cpp` 217행).
9. **스킨 메시 LOD 단추**(P 495–530행). "Reimport"는 원본 파일이 있을 때만 켜지고 "Reimport (New File)"은 늘 켜진다.

### 10.3 결정

- **MXD13 제자리 재임포트는 메모리에서 한다.** 열린 출력은 닫지 않고 그 객체를 고친 뒤 dirty로 둔다. 저장은 사용자가 한다. 임포터가 지키는 사용자 편집은 열린 객체의 지금 값에서 읽으므로, 저장하지 않은 편집도 남는다. 무엇이 남는지는 MXD19가 정하고, 그래서 버릴지 묻지 않는다.
  - 닫혀 있던 출력과 새 출력도 열린 채 dirty로 남는다. Save All과 종료 전 저장 창에 나온다.
  - 임포트 기록(`SetImportRecord`)도 메모리에만 바꾸고 저장이 쓴다.
  - **판정은 열린 패키지로 한다.** 저장 전에 두 번째로 재임포트할 수 있어야 하므로, 열린 패키지의 임포트 기록과 저장하지 않은 패키지를 디스크 색인보다 먼저 본다. 파일이 밖에서 바뀌었는지는 연 때의 파일 지문으로 따로 본다.
  - **쓰기 전에 거부한다.** 이미 있는 출력은 읽기 전용 형식, OS 읽기 전용, 미해결 참조를 모두 먼저 본다. 스켈레톤처럼 도중에 정해지는 대상은 `EditAsset`이 보고, 거부되면 전체를 되돌린다.
- **MXD14 재임포트를 실행 취소할 수 있게 한다.** UE는 되돌릴 수 없다. Rocks에서 필요한 까닭은 둘이다. 임포터가 중간에 실패하면 열린 객체를 원래 값으로 돌려야 하고(지금은 연 패키지를 버리면 됐다), 열린 문서의 앞선 실행 취소 기록이 재임포트 뒤에도 맞아야 한다.
  - Transaction 하나에 고친 객체마다 저장되는 모든 필드의 값 기록과, 임포트 기록을 바꾸는 구조 단계(`StructuralStep`)를 담는다. 제목은 "Reimport {Name}"이다. 편집 메타가 없는 필드(`StaticMeshSourceLod::source` 등)도 기록한다.
  - **순서.** 대상마다 값 기록 → 임포터 쓰기 → `SetImportRecord` → 구조 단계 기록이다. `SetImportRecord`가 dirty를 켜므로, 먼저 부르면 실행 취소 뒤에도 dirty로 남는다.
  - **기록하지 못하면 쓰지 않는다.** 값 기록이 받지 않는 필드가 하나라도 있으면 그 대상을 쓰기 전에 Unsupported로 거부한다. 지금 기록기는 Warning만 내고 진행하므로 실패를 돌려주는 함수를 따로 둔다.
  - **새 출력 패키지는 실행 취소해도 남는다**(UE도 에셋 만들기를 되돌리지 않는다). 주 출력의 임포트 기록에서는 빠진다. 다시 재임포트할 때 새 출력 자리에 이 주 출력을 owner로 적은 같은 타입의 패키지가 있으면 새로 만들지 않고 그것을 쓴다. 그래서 같은 경로가 막히지 않는다.
  - **실패하면** Cancel로 값을 돌린 뒤, 이번 호출이 연 패키지와 만든 패키지를 닫는다. 닫기는 `CloseTemporary`를 쓴다. `CloseOpened`는 닫힘 알림이 앞선 실행 취소 기록을 모두 지운다. 이 함수의 계약에 "같은 호출이 고치다 실패해 되돌린 패키지"를 더한다.
  - 원본 메시의 bulk는 AssetSystem 23장(UB1·UB2)이 지킨다. 기록 하나가 예산 1 GiB를 넘으면 실행 취소 기록이 버려질 수 있다.
- **MXD15 원본이 없으면 새 파일을 고르게 한다.** 취소하면 아무 일도 없다. 실패는 메시지 창으로 원인을 알린다.
- **MXD16 Asset Browser의 재임포트는 STD51 그대로 둔다.** 열린 에셋을 브라우저에서 재임포트할 때도 제자리로 바꾸면 UE와 같아지지만, 브라우저 쪽 물음과 진행 창이 함께 바뀌므로 Strata가 정한다. MXD19의 보존 규칙은 임포터에 있으므로 브라우저 재임포트에도 똑같이 적용된다.
- **MXD17 LOD 원본 기록.** 정적 메시와 스킨 메시의 LOD에 에디터 전용 필드 둘을 더한다: 원본 파일(원본 루트 이름과 상대 경로 — 임포트 기록과 같은 형식)과 기본 메시와 함께 임포트했는지(`importedWithBase`)다. 쿠킹 키에는 넣지 않는다(결과 메시가 같다).
  - 외부 버퍼·그림이 있는 `.gltf`도 주 파일 하나만 적는다. 나머지는 읽을 때 주 파일에서 다시 찾는다.
  - 이 필드가 없는 기존 에셋은 `importedWithBase`가 거짓이다. LOD 0은 값과 관계없이 기본 메시다.
- **MXD18 LOD 임포트는 메시 읽기 인터페이스로 한다.** `AssetImporter`에는 읽기와 출력 쓰기가 한 함수(`Import`)뿐이다. 그래서 파일을 `MeshSource`로 읽기만 하는 `MeshFileReader`를 MeshTools에 두고, glTF·USD 플러그인이 임포터와 함께 등록한다. 읽은 값만 대상 LOD에 넣는다.
  - 파일이 LOD를 여럿 가지면 첫 LOD를 쓴다(10.6절 2). 새 LOD의 `reduction.baseLod`는 자기 번호다.
  - 머티리얼 슬롯은 임포트한 슬롯 이름으로 맞춘다. 메시에 없는 이름이면 머티리얼이 빈 슬롯을 끝에 더한다.
  - 스킨 메시는 본 이름으로 맞추고, 메시에 없는 본에 묶인 정점이 있으면 실패한다.
- **MXD19 재임포트가 바꾸는 것과 지키는 것.** 정적·스킨 임포터와 공용 출력 함수에 둔다.

  | 대상 | 새 값 | 지킴 |
  |---|---|---|
  | LOD | 파일이 준 LOD의 원본 데이터 | LOD마다의 빌드·축소·화면 크기. 파일 LOD 수보다 뒤에 있고 `importedWithBase`가 거짓인 LOD(따로 넣은 LOD·생성 LOD) |
  | 단순 충돌 | 파일이 충돌을 줄 때만 | 파일에 충돌이 없으면 지금 값 |
  | 슬롯·섹션 정보·소켓·천 | 지금 규칙 그대로 | 지금 규칙 그대로 |
  | 이미 있는 머티리얼 | 없음 | 그래프와 traits 모두 |
  | 이미 있는 텍스처 | 그림 원본 | 색 공간·압축·주소·필터 등 설정 |

  - 파일이 준 LOD와 번호가 겹치는, 따로 넣은 LOD는 파일 것으로 바뀐다. 번호가 겹쳐 둘 다 둘 수 없기 때문이며 Warning을 낸다.
  - 예전에 파일이 준 LOD(`importedWithBase` 참)를 이번 파일이 주지 않으면 지운다.
  - 남은 생성 LOD의 `reduction.baseLod`가 없어진 LOD를 가리키면 LOD 0으로 고친다.
- **MXD20 일부만 저장했을 때.** 새 원본 해시가 든 주 출력만 저장되면 다음 판정이 최신이라고 잘못 답한다. 그래서 주 출력을 저장할 때 같은 재임포트가 고친 나머지 출력을 먼저 저장한다. 하나라도 실패하면 주 출력은 저장하지 않는다. 순서는 서비스의 지금 저장 순서와 같다. 실행 취소로 임포트 기록이 옛 값이 되었으면 이 규칙은 적용되지 않는다.

### 10.4 공개 API

1. **서비스**: `AssetService::ReimportOpen(lock, path, overrides, observer, …)`. `Reimport`와 본문을 같이 쓰고 다음만 다르다.
   - 전부터 열려 있던 출력, dirty인 `EditAsset` 대상과 전파 대상이 Busy가 아니다.
   - 저장 단계 대신 `SetImportRecord`와 `MarkDirty`만 한다.
   - 대상 하나를 처음 쓰기 직전마다 `AssetReimportObserver::OnBeforeWrite(object)`를 부른다. 출력·`EditAsset`·전파 대상은 실행 도중에 정해지므로 한 번에 모아 알릴 수 없다. 실패를 돌려주면 그 대상을 쓰지 않고 전체가 실패한다.
   - 스스로 닫지 않는다. 실패하면 이번에 연 것을 결과에 적고 호출자가 Cancel 뒤에 닫는다.
2. **기록부**: `TransactionHistory::RecordObject(object)`가 저장되는 모든 필드의 지금 값을 열린 Transaction에 기록한다. 기록하지 못하는 필드가 있으면 아무것도 남기지 않고 Unsupported다.
3. **세션**: `EditorAssetSession::ReimportOpen(path, newSource, report)`가 진입점이다. 서비스와 쓰기 잠금을 세션이 갖기 때문이다. 앞검사(열린 Transaction·끌기 없음)와 Transaction 열기·끝내기·Cancel·통지는 `AssetEditing`의 함수를 부른다. 고친 패키지는 모두 Transaction의 패키지 목록에 들어, 문서 구독자와 미리보기가 다시 읽는다.
4. **메시 도구**: `ImportMeshLod(mesh, lod, source)`(정적·스킨)는 값을 만들기만 하고, 쓰기는 지금처럼 `EditFields` 한 번이다.
5. **임포터 등록**: BD39 때문에 `Engine/Source` 모듈은 플러그인에 의존할 수 없다. 그래서 셸 시작 인자에 "임포터를 더 등록하는 함수"를 두고, `RocksStrata` 타깃의 실행 모듈이 glTF·USD 임포터와 `MeshFileReader`를 넣는다. 두 플러그인은 이미 이 타깃에서 기본으로 켜져 있다.

### 10.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX2d1 | 임포터 등록 확장점과 glTF·USD 등록. Asset Browser의 Import에도 나타나므로, 스킨이 든 파일은 스킨 메시 임포터를 고르는 규칙과 외부 버퍼·그림을 함께 모으는 규칙을 넣는다. UnrealExchange는 등록하지 않는다(서비스로만 쓴다) | Strata 확인 |
| MX2d2a | 임포터 보존 규칙(MXD19)과 LOD 원본 기록 필드(MXD17) | 없음 |
| MX2d2b | `RecordObject`, 값 기록이 받는 모양 넓히기(10.7절 1), `CloseTemporary` 계약 | Strata 확인 |
| MX2d2c | 서비스 `ReimportOpen`(MXD13·MXD14), 남은 새 출력 다시 쓰기, 저장 순서(MXD20) | MX2d2a·MX2d2b |
| MX2d2d | 세션 진입점과 통지, 원본이 없을 때 물음(MXD15) | MX2d2c |
| MX2d3 | 툴바 `Mesh` 묶음과 명령(정적·스킨). "With Dialog" 단추는 임포터에 옵션 struct가 있을 때만 보인다. glTF·USD에는 아직 없다 | MX2d1·MX2d2d |
| MX2d4 | LOD 임포트(MXD18): `MeshFileReader`, LOD Import 행, Source Import Filename 행, 스킨 메시 LOD 단추, "+ LODs" | MX2d1·MX2d3 |
| MX2d5 | 스킨 메시 "Reimport Content"(Geometry·Skinning And Weights). 임포터가 형상과 스킨을 나눠 쓰고 원본을 내용마다 기록하는 설계를 먼저 쓴다 | MX2d3 |

"Reimport Mesh + LODs" 두 항목은 MX2d4에서 더한다. 그 전에는 메뉴에 두지 않는다. 스킨 메시의 "+ LODs With New File"은 도움말대로 LOD에는 새 파일을 묻지 않는다.

### 10.6 UE와 다른 점

1. **재임포트를 실행 취소할 수 있다**(MXD14).
2. **LOD 임포트는 파일의 첫 LOD를 쓴다.** UE의 FBX 경로는 LODGroup 노드의 같은 번호 자식을 쓰고(F 150–166행), 없으면 정적 메시는 첫 LOD, 스킨 메시는 마지막 단계를 쓴다. glTF에는 LOD 표준이 없다. FBX 임포터가 생기면 맞춘다.
3. **LOD Group 물음 없음.** 메시 LOD 그룹 테이블이 아직 없다(9.10절).
4. **비동기가 아니다.** UE Interchange는 비동기로 읽는다. Rocks 임포트 worker process는 AssetSystem의 후속이고, 그때까지 셸 진행 창을 띄운다(RocksStrata 23.9절).
5. **재임포트가 이미 있는 머티리얼의 그래프를 다시 만들지 않는다**(MXD19). UE는 `UMaterial`의 노드를 지우고 다시 만든다. 열린 머티리얼 창의 저장하지 않은 편집이 메시 재임포트로 사라지지 않게 한 것이다. 원본의 머티리얼을 다시 받으려면 그 머티리얼을 지우고 재임포트한다.
6. **스킨 메시 "+ LODs With New File"은 LOD에 새 파일을 묻지 않는다**(UE는 도움말과 다르게 묻는다).

### 10.7 코드로 확인한 것

1. **값 기록이 받지 않는 모양이 있다.** 강한 참조는 단일·배열·Map·struct 배열만 받는다(`EditUndoReferences.cpp` `ShapeOf`). 강한 참조를 담은 단일 struct 필드인 `AnimationClip::additive`가 걸린다. 스킨 glTF는 애니메이션도 만들므로, 이 모양을 받게 넓히지 않으면 애니메이션이 있는 스킨 메시는 늘 거부된다.
2. **임포터는 하위 객체를 만들지 않는다.** 메시·애니메이션·머티리얼·텍스처 도구에는 `ResolveForWrite`만 있다. 대신 새 패키지를 만든다(MXD14).
3. **전파는 메시에도 해당한다.** 주 출력을 `complexCollisionMesh`나 `distanceFieldReplacementMesh`로 참조하는 메시가 전파 대상이다. 지금은 그 메시가 열려 있고 dirty면 전체가 Busy다.

남은 확인: 저장하지 않은 새 패키지를 Hard로 참조하는 에셋을 저장할 때의 동작(MX2d2c에서 시험으로 고정), 두 플러그인 등록으로 늘어나는 실행 파일 크기.

### 10.8 시험

- **임포터 보존**(EngineTests): 따로 넣은 LOD·생성 LOD·사용자 단순 충돌, 머티리얼 그래프와 텍스처 설정, 파일이 LOD를 더 주거나 덜 줄 때, `importedWithBase`가 없는 기존 에셋.
- **서비스**(EngineTests): 열린 출력을 그대로 두고 갱신, 저장하지 않은 편집 보존, 파일이 바뀌지 않음, 닫힌 출력·새 출력이 dirty로 남음, 저장하지 않고 두 번 재임포트, 임포터가 첫 쓰기 뒤 실패, OS 읽기 전용인 비주 출력과 스켈레톤은 쓰기 전에 거부, 열린 dirty 메시가 전파 대상일 때, 저장 순서와 일부 저장 실패 뒤의 최신 판정, 기존 `Reimport` 동작 그대로.
- **실행 취소**(EditorTests): 실행 취소·다시 하기(원본 bulk와 임포트 기록 포함), dirty 표시가 원래대로, 저장 뒤 실행 취소, 새 출력이 남고 다시 재임포트하면 그것을 씀, 기록할 수 없는 필드가 있으면 쓰기 전에 거부, 애니메이션이 있는 스킨 메시, 새로 연 패키지가 있는 실패 뒤 값과 앞선 실행 취소 기록이 그대로, 열린 Transaction이나 끌기 중이면 Busy.
- **창**(EditorTests·self-test): 재임포트 뒤 창이 열린 채 새 값, 고른 LOD 유지, 모아 둔 빌드 설정은 9장 규칙대로, 스킨 메시의 스켈레톤 트리 갱신, 머티리얼 창이 열려 있고 dirty일 때 그 편집이 남음, 원본이 없을 때 물음과 취소, 읽기 전용이면 명령이 꺼짐.
- **LOD**: 새 LOD와 있는 LOD, 원본 파일 기록, 외부 버퍼가 있는 `.gltf`, 메시에 없는 슬롯 이름, 없는 본, 기본 메시와 함께 온 LOD 건너뛰기, 화면 글.
