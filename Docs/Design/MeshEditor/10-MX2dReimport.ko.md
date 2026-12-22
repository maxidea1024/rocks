## 10. MX2d — Reimport와 LOD Import

상태: 설계(2026-12-23 — 리뷰와 Strata 확인 반영). 2장 MXD5(툴바 `Mesh` 묶음)와 요청 MXR5(제자리 재임포트)의 세부다. UE 근거의 줄임말은 SE = `StaticMeshEditor.cpp`, S = `StaticMeshEditorTools.cpp`, K = `SkeletalMeshEditor.cpp`, P = `PersonaMeshDetails.cpp`, F = `FbxMeshUtils.cpp`(모두 UE 5.8)다.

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
  - **실패하면** Cancel로 값을 돌린 뒤, 이번 호출이 연 패키지와 만든 패키지를 닫는다. 닫기는 `CloseTemporary`를 쓴다. `CloseOpened`는 닫힘 알림이 앞선 실행 취소 기록을 모두 지운다. 이 함수의 계약에 "같은 호출이 고치다 실패해 되돌린 패키지"를 더한다. 닫기 전에 dirty가 풀렸는지 보고, 아직 dirty면 닫지 않고 실패를 돌려준다(저장하지 않은 편집을 조용히 버리지 않는다).
  - 원본 메시의 bulk는 AssetSystem 23장(UB1·UB2)이 지킨다. 기록 하나가 예산 1 GiB를 넘으면 실행 취소 기록이 버려질 수 있다.
- **MXD15 원본이 없으면 새 파일을 고르게 한다.** 취소하면 아무 일도 없다. 실패는 메시지 창으로 원인을 알린다.
- **MXD16 Asset Browser의 재임포트는 STD51 그대로 둔다.** 열린 에셋을 브라우저에서 재임포트할 때도 제자리로 바꾸면 UE와 같아지지만, 브라우저 쪽 물음과 진행 창이 함께 바뀌므로 Strata가 맡는다. Strata는 `ReimportOpen`이 들어온 뒤(MX2d2d) 열린 에셋을 제자리로 바꾸기로 했다. 열려 있지 않은 에셋은 지금처럼 임포트하고 저장한다. MXD19의 보존 규칙은 임포터에 있으므로 브라우저 재임포트에도 똑같이 적용된다.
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
  | 슬롯 | 목록·순서. 비어 있던 머티리얼 | 이름이 같은 옛 슬롯의 이름·머티리얼·overlay·UV 밀도. 남는 LOD나 섹션 정보가 쓰는, 파일에 없는 옛 슬롯(뒤에 붙인다) |
  | 섹션 정보 | 명세가 준 LOD의 항목 | 명세에 없을 때의 옛 항목과 남는 LOD의 항목. 머티리얼 번호는 새 슬롯 번호로 고친다 |
  | 소켓·천 | 지금 규칙 그대로 | 지금 규칙 그대로. 천의 `lodMap`은 남는 LOD를 따라 옮긴다 |
  | 이미 있는 머티리얼 | 없음 | 그래프와 traits 모두 |
  | 이미 있는 텍스처 | 그림 원본 | 색 공간·압축·주소·필터 등 설정 |

  - 파일이 준 LOD와 번호가 겹치는, 따로 넣은 LOD는 파일 것으로 바뀐다. 번호가 겹쳐 둘 다 둘 수 없기 때문이며 Warning을 낸다. 그 자리가 원본 없는 생성 LOD였으면 축소 설정은 이어받지 않는다. 이어받으면 파일이 준 원본을 두고 다시 축소로 만들기 때문이다.
  - 예전에 파일이 준 LOD(`importedWithBase` 참)를 이번 파일이 주지 않으면 지운다.
  - 남는 LOD는 차례를 지키며 파일 LOD 바로 뒤로 당긴다. 그 LOD의 `reduction.baseLod`도 새 번호로 고치고, 없어진 LOD를 가리키면 LOD 0으로 고친다. 정적 메시의 `lodForCollision`도 같다.
  - LOD 하나가 아니라 "몇 번부터·몇 번까지"를 뜻하는 값(`minLod`, `generateUpToLodIndex`, 가중치 프로필의 `defaultProfileFromLod`)은 옮기지 않는다.
  - 파일에 없는 옛 슬롯은 원본을 가진 LOD가 남을 때만 모두 남긴다. 원본은 슬롯을 이름으로 찾으므로, 어느 것을 쓰는지는 원본을 읽어야 안다. 생성 LOD만 남으면 섹션 정보와 `lodMaterialMap`이 쓰는 슬롯만 남긴다.
  - 명세에 섹션 정보가 하나라도 있으면 파일이 준 LOD 전체의 옛 항목을 명세 것으로 바꾼다(LOD마다 따로 보지 않는다).
  - 텍스처 설정의 예외 하나는 UE와 같다. 2의 거듭제곱 크기가 된 `NoMipmaps` 텍스처는 재임포트 때 기본 mip 설정으로 돌아간다(UE `ApplyDefaultsForNewlyImportedTextures`).
  - **사용자가 슬롯에 넣은 머티리얼은 파일 것보다 앞선다.** UE도 재임포트 때 빈 슬롯만 채운다(`InterchangeMeshHelper.cpp` `UpdateOrAddMaterial`). 지금까지는 파일이 머티리얼을 주면 덮어썼다(MeshAnimationAssets 5.5.3절 6을 함께 고친다).
  - **스킨 메시에서 남는 LOD의 본.** 원본 영향은 메시 본 번호이므로, 본 순서가 바뀌면 이름으로 새 번호를 찾아 원본을 다시 쓴다. 그 LOD의 영향이 쓰는 본이 새 메시에 없으면 LOD를 빼고 Warning을 낸다(UE `RestoreExistingSkelMeshData`의 "New mesh is missing bone"과 같다).
  - 이 규칙은 `replaceSettingsOnReimport`가 거짓일 때만 쓴다. 교환 경로(UnrealExchange)는 원본 쪽이 LOD·슬롯·충돌의 정본이라 지금처럼 모두 바꾼다.
  - **재임포트에서 처음 생긴 출력은 새 임포트로 다룬다.** 지금은 `IsReimport()`만 보아, 재임포트 때 새로 생긴 텍스처·애니메이션이 새 임포트 기본값을 받지 못한다. 문맥에 `IsExistingOutput(output)`을 두어 출력마다 판정한다.
- **MXD20 일부만 저장했을 때.** 새 원본 해시가 든 주 출력만 저장되면 다음 판정이 최신이라고 잘못 답한다. 그래서 주 출력을 저장할 때 같은 재임포트가 고친 나머지 출력을 먼저 저장한다. 하나라도 실패하면 주 출력은 저장하지 않는다. 순서는 서비스의 지금 저장 순서와 같다. 실행 취소로 임포트 기록이 옛 값이 되었으면 이 규칙은 적용되지 않는다.
  - **자동 저장에는 이 규칙이 없다.** 자동 저장은 사용자 파일을 건드리지 않는다(Strata 확인 2026-12-23).
  - **저장 물음 창**(Save Content·종료 전)에서는 주 출력을 켜면 나머지도 함께 켜지고, 나머지를 하나라도 끄면 주 출력도 꺼진다. 사용자가 끈 패키지를 조용히 저장하지 않기 위해서다.
  - Ctrl+S가 나머지까지 저장했으면 함께 저장한 패키지를 Info 로그와 저장 알림에 적는다.

### 10.4 공개 API

1. **서비스**: `AssetService::ReimportOpen(lock, path, overrides, observer, …)`. `Reimport`와 본문을 같이 쓰고 다음만 다르다.
   - 전부터 열려 있던 출력, dirty인 `EditAsset` 대상과 전파 대상이 Busy가 아니다.
   - 저장 단계 대신 `SetImportRecord`와 `MarkDirty`만 한다.
   - 대상 하나를 처음 쓰기 직전마다 `AssetReimportObserver::OnBeforeWrite(object)`를 부른다. 출력·`EditAsset`·전파 대상은 실행 도중에 정해지므로 한 번에 모아 알릴 수 없다. 실패를 돌려주면 그 대상을 쓰지 않고 전체가 실패한다.
   - 스스로 닫지 않는다. 실패하면 이번에 연 것을 결과에 적고 호출자가 Cancel 뒤에 닫는다.
2. **기록부**: `TransactionHistory::RecordObject(object)`가 저장되는 모든 필드의 지금 값을 열린 Transaction에 기록한다. 기록하지 못하는 필드가 있으면 아무것도 남기지 않고 Unsupported다.
3. **세션**: `EditorAssetSession::ReimportOpen(path, newSource, report)`가 진입점이다. 서비스와 쓰기 잠금을 세션이 갖기 때문이다. 앞검사(열린 Transaction·끌기 없음)와 Transaction 열기·끝내기·Cancel·통지는 `AssetEditing`의 함수를 부른다. 고친 패키지는 모두 Transaction의 패키지 목록에 들어, 문서 구독자와 미리보기가 다시 읽는다.
4. **임포트 문맥**(MX2d2a): `AssetImportContext::IsExistingOutput(output)`은 이번 임포트 전부터 있던 출력인지, `OutputBulk(output)`은 그 출력의 지금 bulk를 읽는 곳이다(남는 스킨 LOD의 본 번호를 고칠 때 쓴다).
5. **메시 도구**: `ImportMeshLod(mesh, lod, source)`(정적·스킨)는 값을 만들기만 하고, 쓰기는 지금처럼 `EditFields` 한 번이다.
6. **임포터 등록**: BD39 때문에 `Engine/Source` 모듈은 플러그인에 의존할 수 없다. 그래서 셸 시작 인자에 "임포터를 더 등록하는 함수"를 두고, `RocksStrata` 타깃의 실행 모듈이 glTF·USD 임포터와 `MeshFileReader`를 넣는다. 두 플러그인은 이미 이 타깃에서 기본으로 켜져 있다. 등록이 실패하면 임포터 이름을 넣어 Error를 남기고 에디터는 계속 연다.

### 10.5 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| MX2d1 | 임포터 등록 확장점과 glTF·USD 등록. Asset Browser의 Import에도 나타나므로, 스킨이 든 파일은 스킨 메시 임포터를 고르는 규칙과 외부 버퍼·그림을 함께 모으는 규칙을 넣는다. UnrealExchange는 등록하지 않는다(서비스로만 쓴다) | 없음(Strata 동의 2026-12-23) |
| MX2d2a | 임포터 보존 규칙(MXD19)과 LOD 원본 기록 필드(MXD17) | 없음 |
| MX2d2b | `RecordObject`, 값 기록이 받는 모양 넓히기(10.7절 1), `CloseTemporary` 계약 | 없음(Strata 동의 2026-12-23) |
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
5. **재임포트가 이미 있는 머티리얼의 그래프를 다시 만들지 않는다**(MXD19). UE는 `UMaterial`의 노드를 지우고 다시 만든다. 열린 머티리얼 창의 저장하지 않은 편집이 메시 재임포트로 사라지지 않게 한 것이다. 원본의 머티리얼을 다시 받으려면 그 머티리얼을 지우고 재임포트한다. 같은 까닭으로, 파일에 새로 생긴 텍스처는 임포트되지만 이미 있는 머티리얼이 저절로 쓰지는 않는다. 사용자가 지운 텍스처도 새 id로 다시 생기므로 머티리얼에서 다시 골라야 한다.
6. **스킨 메시 "+ LODs With New File"은 LOD에 새 파일을 묻지 않는다**(UE는 도움말과 다르게 묻는다).

### 10.7 코드로 확인한 것

1. **값 기록이 받지 않는 모양이 있다.** 강한 참조는 단일·배열·Map·struct 배열만 받는다(`EditUndoReferences.cpp` `ShapeOf`). 강한 참조를 담은 단일 struct 필드인 `AnimationClip::additive`가 걸린다. 스킨 glTF는 애니메이션도 만들므로, 이 모양을 받게 넓히지 않으면 애니메이션이 있는 스킨 메시는 늘 거부된다.
2. **임포터는 하위 객체를 만들지 않는다.** 메시·애니메이션·머티리얼·텍스처 도구에는 `ResolveForWrite`만 있다. 대신 새 패키지를 만든다(MXD14).
3. **전파는 메시에도 해당한다.** 주 출력을 `complexCollisionMesh`나 `distanceFieldReplacementMesh`로 참조하는 메시가 전파 대상이다. 지금은 그 메시가 열려 있고 dirty면 전체가 Busy다.

남은 확인: 저장하지 않은 새 패키지를 Hard로 참조하는 에셋을 저장할 때의 동작(MX2d2c에서 시험으로 고정), 두 플러그인 등록으로 늘어나는 실행 파일 크기.

### 10.8 시험

- **임포터 보존**(EngineTests): 따로 넣은 LOD·생성 LOD·사용자 단순 충돌, 사용자가 바꾼 슬롯 머티리얼, 남는 LOD의 섹션 정보·슬롯·기준 LOD·천 `lodMap` 번호, 본 순서가 바뀌거나 본이 없어진 스킨 LOD, 재임포트에서 새로 생긴 출력, 머티리얼 그래프와 텍스처 설정, 파일이 LOD를 더 주거나 덜 줄 때, `importedWithBase`가 없는 기존 에셋.
- **서비스**(EngineTests): 열린 출력을 그대로 두고 갱신, 저장하지 않은 편집 보존, 파일이 바뀌지 않음, 닫힌 출력·새 출력이 dirty로 남음, 저장하지 않고 두 번 재임포트, 임포터가 첫 쓰기 뒤 실패, OS 읽기 전용인 비주 출력과 스켈레톤은 쓰기 전에 거부, 열린 dirty 메시가 전파 대상일 때, 저장 순서와 일부 저장 실패 뒤의 최신 판정, 기존 `Reimport` 동작 그대로.
- **실행 취소**(EditorTests): 실행 취소·다시 하기(원본 bulk와 임포트 기록 포함), dirty 표시가 원래대로, 저장 뒤 실행 취소, 새 출력이 남고 다시 재임포트하면 그것을 씀, 기록할 수 없는 필드가 있으면 쓰기 전에 거부, 애니메이션이 있는 스킨 메시, 새로 연 패키지가 있는 실패 뒤 값과 앞선 실행 취소 기록이 그대로, 열린 Transaction이나 끌기 중이면 Busy.
- **창**(EditorTests·self-test): 재임포트 뒤 창이 열린 채 새 값, 고른 LOD 유지, 모아 둔 빌드 설정은 9장 규칙대로, 스킨 메시의 스켈레톤 트리 갱신, 머티리얼 창이 열려 있고 dirty일 때 그 편집이 남음, 원본이 없을 때 물음과 취소, 읽기 전용이면 명령이 꺼짐, 저장 물음 창에서 주 출력과 나머지가 함께 켜지고 꺼짐, 자동 저장이 사용자 파일을 건드리지 않음, 함께 저장한 패키지 알림, Asset Browser Import 필터에 glTF·USD가 나옴.
- **LOD**: 새 LOD와 있는 LOD, 원본 파일 기록, 외부 버퍼가 있는 `.gltf`, 메시에 없는 슬롯 이름, 없는 본, 기본 메시와 함께 온 LOD 건너뛰기, 화면 글.

### 10.9 MX2d2b 세부

Strata가 동의한 세 가지(10.4절 2, MXD14)의 구현 규칙이다. 화면은 바뀌지 않는다.

1. **단일 struct 안의 강한 참조 기록**(ObjectRuntime — RocksStrata 17.11절 ST4c3a의 넓히기).
   - `UndoReferenceShape::Struct`를 더한다. 최상위 필드가 강한 참조를 담은 struct 값 하나이고 멤버를 모두 복사할 수 있으면(`CanRecordStructElement`) 이 모양이다. weak 참조나 Registry 컨테이너를 담은 struct는 지금처럼 받지 않는다. 세부 규칙은 RocksStrata 17.11절 ST4c3a3이다.
   - 기록은 struct 사본 하나다. 만들기·복사·handle 방문은 원소 struct 배열(ST4c3a2)의 함수를 같이 쓴다.
   - 적용은 멤버마다 한다. 값 멤버는 `RuntimeValueOps::swap`으로, bit 멤버는 읽고 써서 맞바꾼다. 강한 참조 멤버는 같은 게시 묶음의 간선 교체로 바꾸고 옛 handle을 기록에 넣는다. 같은 자리에 그대로 남는 대상은 죽어 있어도 받고, 새로 들어오는 대상만 생존과 형을 본다.
   - 참조자 찾기(`CollectStrongReferrers`)와 참조 교체·끊기도 이 모양을 받는다. 그래서 지금은 "끊을 수 없다"로 거부되던 삭제와 교체가 된다.
   - 이 넓히기는 재임포트만을 위한 것이 아니다. `AnimationClip::additive`를 Details에서 고친 편집도 지금은 Warning만 남고 실행 취소되지 않는다.
2. **`TransactionHistory::RecordObject(object)`**(EditorBackend).
   - 열린 Transaction에서만 부른다. 열려 있지 않으면 NotFound, 적용 중·열린 편집·준비 구간이면 Busy다.
   - 저장되는 최상위 필드(Transient와 이벤트를 뺀 모두)를 먼저 임시 목록에 기록한다. 하나라도 받지 않으면 목록을 버리고 그 오류를 돌려주며, 필드 이름을 Error 로그에 남긴다. Transaction과 dirty는 그대로다.
   - 모두 되면 열린 값 단계에 한꺼번에 넣고 확정으로 표시한다. 이 단계에 이미 있는 (객체, 필드)는 첫 기록을 지킨다. 패키지를 적고 dirty로 두는 것은 보통 편집과 같다.
   - 코어 편집 진입점을 거치지 않으므로 관찰자(Details·창)는 부르지 않는다. 다시 읽게 하는 통지는 세션이 끝에 한 번 낸다(10.4절 3).
   - 하위 객체는 따라가지 않는다. 임포터가 고치는 객체는 하위 객체를 만들지 않는다(10.7절 2).
3. **`EditorPackageSet::CloseTemporary`**(AssetDatabase).
   - 닫을 패키지 가운데 dirty인 것이 있으면 아무것도 닫지 않고 Busy를 돌려준다. 파일이 아직 없는 새 패키지는 늘 dirty이므로 이 검사에서 뺀다. 그런 패키지는 같은 호출이 방금 만든 것이다.
   - Ignis의 두 호출(굽기 장면 추출, 유효성 검사)은 읽기만 하므로 결과가 바뀌지 않는다.
4. **시험.**
   - 실제 에셋 형(정적·스킨 메시, Skeleton, 애니메이션, 머티리얼과 인스턴스, 2D 텍스처)은 EditorMesh의 `MeshRecordObjectTests.cpp`가 모든 필드의 기록을 확인한다. 기록할 수 없는 필드를 더하면 그 시험이 먼저 깨진다.
   - ObjectRuntime: struct 모양의 왕복과 간선 장부, 죽은 대상(그대로 남는 것과 새로 들어오는 것), 형이 다른 대상, weak를 담은 struct의 거부, 참조자 찾기·교체·끊기, 형을 다시 등록한 뒤 다시 묶기.
   - EditorBackend: 정적·스킨 메시·애니메이션·머티리얼·텍스처의 `RecordObject` 왕복, 받지 않는 필드가 있을 때 아무것도 바뀌지 않음, 앞선 기록이 있는 단계, Transaction 밖·편집 중 거부, Cancel 뒤 값과 dirty.
   - AssetDatabase: dirty 패키지 거부, 새 패키지는 닫힘.
