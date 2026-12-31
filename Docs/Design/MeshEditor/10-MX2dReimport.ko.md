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
  - **새 출력 패키지는 실행 취소해도 남는다**(UE도 에셋 만들기를 되돌리지 않는다). 주 출력의 임포트 기록에서는 빠진다. 되돌린 동안에는 저장할 것에서도 빠진다([AssetSystem 7.1절 32의 3.2](../AssetSystem/07.32-FirstImport.ko.md)). 다시 재임포트할 때 새 출력 자리에 이 주 출력을 owner로 적은 같은 타입의 패키지가 있으면 새로 만들지 않고 그것을 쓴다. 그래서 같은 경로가 막히지 않는다.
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
| MX2d1 | 임포터 등록 확장점과 glTF·USD 등록. Asset Browser의 Import에도 나타나므로, 스킨이 든 파일은 스킨 메시 임포터를 고르는 규칙과 외부 버퍼·그림을 함께 모으는 규칙을 넣는다. UnrealExchange는 [빌드 타깃](../BuildTargets/03-Design/03.15-MissingPluginTypes.ko.md) BS15b에서 자기 묶음을 올린다(기본 확장자가 없어 Import에는 나타나지 않는다) | 없음(Strata 동의 2026-12-23) |
| MX2d2a | 임포터 보존 규칙(MXD19)과 LOD 원본 기록 필드(MXD17) | 없음 |
| MX2d2b | `RecordObject`, 값 기록이 받는 모양 넓히기(10.7절 1), `CloseTemporary` 계약 | 없음(Strata 동의 2026-12-23) |
| MX2d2c | 서비스 `ReimportOpen`(MXD13·MXD14), 남은 새 출력 다시 쓰기, 저장 순서(MXD20) | MX2d2a·MX2d2b |
| MX2d2d | 세션 진입점과 실행 취소 단계, 원본이 없는지 판정(MXD15), 함께 저장 알림, 저장 물음 창의 함께 켜기 | MX2d2c |
| MX2d3 | 툴바 `Mesh` 묶음과 명령(정적·스킨), 진행 창, 원본이 없을 때 파일 물음(MXD15). "With Dialog" 단추는 임포터에 옵션 struct가 있을 때만 보인다. glTF·USD에는 아직 없다 | MX2d1·MX2d2d |
| MX2d4 | LOD 임포트(MXD18): `MeshFileReader`, LOD Import 행, Source Import Filename 행, 스킨 메시 LOD 단추, "+ LODs" | MX2d1·MX2d3 |
| MX2d5 | 스킨 메시 "Reimport Content"(Geometry·Skinning And Weights). 세부는 11장 | MX2d3 |

"Reimport Mesh + LODs" 두 항목은 MX2d4에서 더한다. 그 전에는 메뉴에 두지 않는다. 스킨 메시의 "+ LODs With New File"은 도움말대로 LOD에는 새 파일을 묻지 않는다.

### 10.6 UE와 다른 점

1. **재임포트를 실행 취소할 수 있다**(MXD14).
2. **LOD 임포트는 파일의 첫 LOD를 쓴다.** UE의 FBX 경로는 LODGroup 노드의 같은 번호 자식을 쓰고(F 150–166행), 없으면 정적 메시는 첫 LOD, 스킨 메시는 마지막 단계를 쓴다. glTF에는 LOD 표준이 없다. FBX 임포터가 생기면 맞춘다.
3. **LOD Group 물음**은 MA10b에서 더했다([MeshAnimationAssets 5.8.4절](../MeshAnimationAssets/05-StaticMesh.ko.md)).
4. **비동기가 아니다.** UE Interchange는 비동기로 읽는다. Rocks 임포트 worker process는 AssetSystem의 후속이고, 그때까지 셸 진행 창을 띄운다(RocksStrata 23.9절).
5. **재임포트가 이미 있는 머티리얼의 그래프를 다시 만들지 않는다**(MXD19). UE는 `UMaterial`의 노드를 지우고 다시 만든다. 열린 머티리얼 창의 저장하지 않은 편집이 메시 재임포트로 사라지지 않게 한 것이다. 원본의 머티리얼을 다시 받으려면 그 머티리얼을 지우고 재임포트한다. 같은 까닭으로, 파일에 새로 생긴 텍스처는 임포트되지만 이미 있는 머티리얼이 저절로 쓰지는 않는다. 사용자가 지운 텍스처도 새 id로 다시 생기므로 머티리얼에서 다시 골라야 한다.
6. **스킨 메시 "+ LODs With New File"은 LOD에 새 파일을 묻지 않는다**(UE는 도움말과 다르게 묻는다).
7. **LOD 임포트가 스킨 LOD의 빌드 설정을 지킨다.** UE는 임포트 옵션에서 온 값으로 덮어 사용자가 고친 값이 사라진다. 정적 메시는 UE도 지킨다.
8. **LOD 임포트가 안 쓰게 된 머티리얼 슬롯을 지우지 않는다.** UE 정적 메시는 `RemoveUnusedMaterialSlots`를 부르는데, 사용자가 손으로 더한 슬롯과 컴포넌트가 번호로 덮어쓴 머티리얼까지 어긋난다. 안 쓰는 슬롯은 Details에서 지운다(8.5절).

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
   - `StructRefArray`를 담은 struct는 받지 않는다. `RecordObject`가 Unsupported로 거부하고 필드 이름을 로그에 남긴다. 그런 배열은 최상위 필드로 둔다. `MaterialInstance`의 레이어 배열이 그렇다(MaterialSystem 개정 188). 그래서 인스턴스도 기록한다.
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
   - 닫을 패키지 가운데 연 뒤에 바뀌어 dirty인 것이 있으면 아무것도 닫지 않고 Busy를 돌려준다. 여는 동안의 원본 재구성(AssetSystem 12.14절)만으로 dirty인 패키지는 다시 열면 같은 값이 되므로 닫는다(`EditorPackageInfo::openGeneration`이 가른다). 파일이 아직 없는 새 패키지는 늘 dirty이므로 이 검사에서 뺀다. 그런 패키지는 같은 호출이 방금 만든 것이다.
   - Ignis의 두 호출(굽기 장면 추출, 유효성 검사)은 읽기만 하므로 결과가 바뀌지 않는다.
4. **시험.**
   - 실제 에셋 형(정적·스킨 메시, Skeleton, 애니메이션, 머티리얼, 2D 텍스처)은 EditorMesh의 `MeshRecordObjectTests.cpp`가 모든 필드의 기록을 확인한다. 기록할 수 없는 필드를 더하면 그 시험이 먼저 깨진다.
   - ObjectRuntime: struct 모양의 왕복과 간선 장부, 죽은 대상(그대로 남는 것과 새로 들어오는 것), 형이 다른 대상, weak를 담은 struct의 거부, 스키마에 없는 멤버와 ReadOnly 필드, 다른 Registry의 기록, 참조자 찾기·교체, 형을 다시 등록한 뒤 다시 묶기.
   - EditorMesh: 정적 메시·애니메이션·머티리얼·텍스처의 `RecordObject` 왕복, 앞선 기록이 있는 단계.
   - EditorBackend: struct 멤버의 참조 끊기, 받지 않는 필드가 있을 때와 할당 실패마다 아무것도 바뀌지 않음, Transaction 밖·편집 중 거부, Cancel 뒤 값과 dirty.
   - AssetDatabase: dirty 패키지 거부, 새 패키지는 닫힘.

### 10.10 MX2d2c 세부

서비스의 열린 채 재임포트와 저장 순서다. 화면은 바뀌지 않는다. 세션 진입점·실행 취소 단계·통지는 MX2d2d다.

1. **`AssetService::ReimportOpen(lock, path, overrides, assignments, observer, diagnostics, result, warnings, failure, replaceSources)`.** `Reimport`와 본문(`RunImportGroup`)을 같이 쓴다. 구성원은 늘 하나다.
   - `assignments`는 임포트 옵션만 받는다. 출력의 설정 이름이면 `UnknownProperty` / InvalidArgument다. 설정은 Details가 실행 취소되는 편집으로 고친다.
   - 부르는 쪽은 `EditorPackageSet::CollectOpen(before)`로 지금 열린 id를 먼저 적는다. 서비스는 아무것도 닫지 않으므로, 실패하면 부르는 쪽이 값을 되돌린 뒤 `CloseTemporary(before)`를 부른다. 결과에 적지 않는 까닭은, 그 목록을 만들다 할당이 실패하면 빈 목록으로 모두 닫을 수 있기 때문이다.
2. **판정.** 주 출력은 색인에서 경로로 찾아 연다. 그 뒤로는 연 패키지를 본다.
   - 임포트 기록·임포터·기록 버전은 연 패키지의 기록에서 읽는다. 색인 요약과 견주지 않는다.
   - 기록 출력은 열린 패키지 → 색인 차례로 찾는다. 저장하지 않은 새 출력도 여기서 나온다. 열린 비주 출력은 `ImportOwner`가 이 주 출력이어야 하고, 대표 에셋의 타입이 기록과 같아야 한다.
   - 고아 입양은 색인의 후보에 더해, 저장하지 않은 열린 패키지 가운데 `ImportOwner`가 이 주 출력이고 경로가 `<주 경로>_<key>`인 것도 본다. 실행 취소로 기록에서 빠진 새 출력이 이 길로 다시 쓰인다.
   - 쓸 수 있는지는 `EditorPackageSet::CheckWritable(id)`로 본다: 더 새 형식 `NewerVersion` / Unsupported, 쓰기 보호 PermissionDenied, 미해결 참조 `MissingDependency` / InvalidArgument, 파일이 밖에서 바뀜·사라짐 `ExternalModification` / StaleHandle, OS 읽기 전용 파일 PermissionDenied. 저장하지 않은 새 패키지는 파일을 보지 않는다. 사라졌다고 이미 표시한 패키지(`missing`)는 파일이 없는 것이 맞다.
   - 기존 출력은 임포터를 부르기 전에 모두 본다. `EditAsset` 대상과 전파 대상은 처음 쓰기 직전에 본다.
3. **쓰기 직전 알림.** `AssetReimportObserver::OnBeforeWrite(package, object)`는 객체마다 한 번이다.
   - 기존 출력은 임포터가 `Output`으로 받을 때, 다른 에셋은 `EditAsset`이 처음 줄 때다. 이번에 만든 출력은 알리지 않는다(되돌릴 옛 값이 없다).
   - 전파 대상은 hook이 실제로 다시 쓸 때만 알린다. 그래서 `AssetSourceRebuildSink::BeforeWrite()`를 두고, hook이 대상 객체를 처음 쓰기 직전에 부른다. 부르지 않고 `MarkRebuilt`만 하면 Error를 남기고 재임포트가 실패한다(기록하지 않은 쓰기를 막는다).
   - `EditAsset`·`OpenAsset`도 열린 패키지를 색인보다 먼저 본다. 앞선 재임포트가 만든, 아직 저장하지 않은 스켈레톤 등을 쓰기 위해서다. 파일이 있는 열린 패키지는 `EditAsset`이 색인도 본다. 같은 id의 파일이 둘이면 쓰기 전에 거부한다.
   - 거부는 재임포트 전체의 실패다. 임포터나 hook이 거부를 무시하고 성공을 돌려줘도 서비스가 처음 거부의 진단으로 실패시킨다.
   - 전파 대상 후보는 디스크 색인의 참조자와 열린 패키지의 참조자를 합친 것이다.
4. **임포트 상태.** 기록 byte·`ImportOwner`·`saveFirst`(아래 5)를 묶어 `EditorImportState`라 한다. `EditorPackageSet`에 `CopyImportState`와 `SetImportState`를 둔다. `SetImportState`는 할당하지 않고 dirty도 바꾸지 않는다. 실행 취소 단계(MX2d2d)가 이것으로 되돌린다.
   - 서비스는 새 상태와 옛 상태를 모두 만든 뒤 한꺼번에 넣고 `MarkDirty`한다. 이 뒤로는 실패하지 않는다. 결과의 `states`에 옛것과 새것을 담아 준다. 이번에 만든 출력의 상태는 담지 않는다(실행 취소해도 남는 패키지다).
   - 두 상태를 모두 주는 까닭: 되돌리기와 다시 하기 사이에 저장하면 집합의 `saveFirst`가 비므로, 맞바꾸기만 하면 다시 한 뒤 저장 순서를 잃는다.
5. **저장 순서(MXD20).** `saveFirst`는 이 패키지보다 먼저 저장해야 하는 패키지의 id 목록이다. 재임포트가 주 출력에 넣고, 주 출력의 저장이 성공하면 비운다.
   - 순서는 새 비주 출력 → 고친 다른 에셋 → 기존 비주 출력 → 전파한 에셋이다. 전파한 에셋도 넣는다. 주 출력만 저장되면 묶음 텍스처가 낡은 채 다시 갱신될 계기가 없다.
   - 앞선 재임포트의 목록이 아직 남아 있으면 그 뒤에 잇는다. 그런 다음 아직 파일이 없는 패키지를 모두 앞으로 모은다. 앞선 재임포트가 만들고 저장하지 않은 출력은 이번에는 기존 출력이지만, 기존 파일이 디스크에 없는 에셋을 가리킨 채 먼저 바뀌면 안 되기 때문이다.
   - `EditorPackageSet::PendingSaves(id, out)`가 지금 실제로 먼저 저장할 것을 순서대로 준다. 열려 있고 dirty인 것만이며, 목록의 패키지가 또 자기 목록을 가지면 그것이 앞선다. 서로 가리키면 한 번씩만 넣고, 그 묶음이 함께 기다리는 바깥 패키지가 묶음보다 앞선다. `id`와 서로 가리키는 것이 끝의 몇 개인지도 준다.
   - `EditorPackageSet::Save`는 먼저 저장할 패키지가 남아 있으면 Busy로 거부한다(`related` = 첫 패키지). 서로 가리키는 것끼리는 막지 않는다. 막으면 어느 것도 저장할 수 없다. 어느 저장 경로든 주 출력만 먼저 저장하지 못한다.
   - `AssetEditing::Save`가 그 순서로 저장한다. 앞검사(열린 Transaction, 문서의 끌기)는 모든 대상에 먼저 하고, 하나라도 실패하면 거기서 멈춘다. 이미 저장한 것은 저장된 채다. 함께 저장한 id는 `alsoSaved`로 준다(알림은 MX2d2d).
   - 자동 저장은 `WriteCopy`라 이 규칙과 관계없다.
   - 한계: 목록의 패키지를 편집을 버리고 닫으면 순서에서 빠진다. 그 뒤 주 출력을 저장하면 버린 출력은 옛 내용인 채 최신으로 보인다. 다시 재임포트하면 맞는다.
6. **실패.** 이번 호출이 만들거나 연 패키지, 이미 쓴 객체는 그대로 두고 돌아온다. 임포트 상태는 끝에 한꺼번에 넣으므로 실패했을 때는 바뀐 것이 없다. 기존 출력에 더한 bulk는 값을 되돌리면 참조가 없어져 다음 저장이 버린다.
   - 성공했을 때도 고치지 않은 채 열린 패키지(의존, 다시 쓰지 않은 참조자, 고아 출력)는 닫지 않는다. 실행 취소 기록이 그 객체를 가리킬 수 있어서, 닫으면 되돌릴 때 참조가 끊긴다.
7. **시험.** 10.8절 "서비스" 줄에 더해: 색인에 없는 새 출력의 재사용(기록에 있을 때와 입양), `EditAsset` 대상이 저장하지 않은 패키지, 알림 순서와 횟수, 알림이 거부하면 그 객체가 그대로임, 상태를 되돌렸다가 다시 넣은 뒤의 저장 순서, 서로 가리키는 `saveFirst`, 할당 실패마다 임포트 상태가 그대로.

### 10.11 MX2d2d 세부

세션 진입점, 실행 취소 단계, 저장 화면 두 곳이다. 재임포트 단추와 파일 물음 창은 MX2d3이다.

1. **`EditorAssetSession::ReimportOpen(path, newSource, editing, report)`.** `editing`은 이 세션 집합의 `AssetEditing`이다(다른 집합이거나 시작 전이면 InvalidArgument). 세션은 `AssetEditing`을 모르므로 인자로 받는다.
   - 앞검사: 임포트할 수 있는 세션(`CanImport`), 논리 경로, 기록부가 쉼(`CheckIdle`), 이 기반의 어느 문서에도 끝나지 않은 끌기가 없음. 걸리면 아무것도 열지 않는다.
   - 차례: 쓰기 잠금 → `CollectOpen(before)` → `Begin("Reimport <이름>")` → 구조 단계 객체를 만들고 자리를 확보 → 서비스 `ReimportOpen`(알림마다 `RecordObject`) → 단계에 임포트 상태를 넣고 기록 → `End`. 서비스가 성공한 뒤로는 할당하지 않는다. 그래서 고친 객체가 기록 없이 남는 길이 없다.
   - 구조 단계를 마지막에 기록하므로 `StepRecorded` 통지 한 번에 고친 패키지가 모두 실린다. 문서 revision이 오르고 Details와 미리보기가 다시 읽는다.
   - 실패하면 `Cancel` → `CloseTemporary(before)`다. `Cancel`이 객체를 다 되돌리지 못했으면 닫지 않고 Error를 남긴다. 닫지 못하면 Error를 남기고 그 패키지는 열린 채다. 돌려주는 오류는 어느 쪽이든 처음 실패다.
   - 재임포트는 파일을 바꾸지 않으므로 에셋 조작 되돌리기 기록부(`AssetOperationHistory`)에는 넣지 않는다.
   - `report`는 `Reimport`와 같은 칸을 채운다(주 출력 id, 고친 경로, 경고, 진단). 닫은 패키지·버린 편집은 늘 거짓이다.
2. **실행 취소 단계 `ImportStateStep`**(EditorBackend 비공개). 서비스 결과의 `states`(이전·이후)를 쥔다.
   - `Prepare`가 이전·이후 사본을 모두 만들어 두고, `Apply`는 방향에 맞는 사본을 `SetImportState`에 옮겨 넣는다. `Apply`는 할당하지 않는다. 같은 방향을 다시 불러도 결과가 같다.
   - 객체를 건드리지 않는 단계다(`TouchesObjects` 거짓, `Covers` 거짓). 패키지는 id로 쥐므로 형 다시 읽기(reload)에도 고칠 것이 없다.
   - 기준 객체로 각 패키지의 대표 객체를 준다. 패키지는 값 기록 때 이미 적혔으므로 dirty 기준은 재임포트 전 상태다.
   - 패키지가 닫혀 있으면 NotFound다. 닫기가 기록부를 비우므로 보통은 생기지 않는다.
3. **원본이 없는지 판정**(MXD15). `EditorAssetSession::ReimportStatus(path, status, report)`가 원본 파일이 있는지만 본다. 내용 해시는 비교하지 않는다. 결과는 `ImportStatus`와 같은 형식이고, 원본마다 상태(`None`, `MissingSource`, `InvalidSource`)와 기록된 위치가 있다. 원본 루트를 모르는 것도 없는 것이다.
   - 에셋이 열려 있으면 메모리의 임포트 기록을 본다(`AssetService::OpenImportStatus`). 저장하지 않은 재임포트가 원본을 바꿨을 수 있다. 닫혀 있으면 파일의 기록을 본다.
4. **함께 저장 알림**(MXD20). `ShellAssetEditing::Save`가 `alsoSaved`를 받는다.
   - 함께 저장한 패키지의 자동 저장 사본도 지운다.
   - 창의 Ctrl+S가 함께 저장했으면 경로를 Info 로그에 남기고 알림 하나를 띄운다: "Saved {Name} and {Count} other assets"(하나면 "Saved {Name} and {Other}"). 보통 저장에는 지금처럼 알림이 없다.
   - 앞선 패키지만 저장되고 주 출력이 실패했으면 실패 창에 앞의 경로는 적지 않고, Info 로그에만 남긴다.
5. **저장 물음 창**(Save Content — MXD20). 행마다 먼저 저장할 패키지(`PendingSaves`)를 안다.
   - 행을 켜면 그 행이 먼저 저장해야 하는 행도 켜진다. 행을 끄면 그 행을 먼저 저장해야 하는 행도 꺼진다. 처음에는 모두 켜져 있다.
   - 고른 것은 화면의 차례대로 저장한다. 주 출력이 나머지를 먼저 저장했으면, 뒤에 나오는 그 패키지는 이미 깨끗하므로 건너뛴다.
   - 폴더 Save All은 폴더 밖의 패키지도 함께 저장할 수 있다. 그때는 4의 로그와 알림을 쓴다.
6. **한계.** 새로 생긴 출력은 저장하기 전에는 색인에 없으므로 Asset Browser에 보이지 않는다. 저장하면 나타난다. 저장하지 않은 새 에셋을 브라우저에 보이는 일은 Strata의 몫이다.
7. **시험.** 10.8절 "실행 취소" 줄과 "창" 줄의 저장 물음 창·함께 저장 알림. 여기에 더해: 다른 집합의 `AssetEditing` 거부, 실패 뒤 다시 하기 목록이 그대로인지, 되돌린 뒤 저장하고 다시 하기, 다시 읽기(reload) 뒤의 되돌리기, 할당 실패마다 값·상태·열린 패키지가 처음과 같음.

**알려진 한계.** 열면서 다시 만드는 패키지(지금은 `ColorCurveAtlas`뿐)를 재임포트가 기록까지 한 뒤 실패하면, 그 패키지가 연 뒤 바뀐 것으로 보여 `CloseTemporary`가 Busy로 거부하고 이번에 연 패키지가 모두 열린 채 남는다. 메시·텍스처·머티리얼 임포트는 이런 패키지를 열지 않으므로 지금은 닿는 길이 없고, 편집을 잃지 않는 쪽이라 그대로 둔다.

### 10.12 MX2d1 세부 — 메시 임포터 등록과 원본 미리 보기

에디터가 glTF·USD 파일을 임포트·재임포트하게 한다. 규칙은 서비스에 두므로 Commandlet·Asset Browser·열린 채 재임포트가 똑같이 따른다.

1. **등록 함수.** `GltfImporter`·`UsdImporter` 플러그인이 임포터 둘(정적·스킨)을 묶은 struct와 등록 함수를 하나씩 낸다: `GltfImporterSet`·`RegisterGltfImporters`, `UsdImporterSet`·`RegisterUsdImporters`(모양은 `RegisterTextureImporters`와 같다). Commandlet은 플러그인을 링크하므로 이것을 바로 쓴다.
2. **플러그인이 스스로 올리기.** 에디터는 Modular라 켠 플러그인을 링크할 수 없다([모듈 로더](../ModuleLoader/03-Design/03.15-ML5aEnginePlugins.ko.md) 3.15절 — 링크하면 플러그인을 켜고 끄는 단위가 깨진다). 그래서 `AssetDatabase` 모듈이 시작할 때 임포터 묶음 목록 `AssetImporterSetRegistry`를 호스트 서비스로 올리고, 플러그인 모듈이 `Startup`에서 자기 묶음을 더하고 `Shutdown`에서 뺀다. UE Interchange 모듈이 시작 때 번역기를 관리자에 올리는 것과 같다. 셸은 제품 임포터를 등록한 뒤 `RegisterAll`로 목록의 묶음을 세션 표에 등록한다. 한 묶음이 실패하면 그 묶음의 임포터는 하나도 남기지 않고 이름을 Error로 남긴 뒤 나머지를 등록한다. 셸은 이 실패를 받아도 세션을 연다(제품 임포터 등록 실패는 지금처럼 열기 실패다). 버린 안: 셸 시작 인자로 호스트의 등록 함수를 받기 — `RocksStrata`가 플러그인을 링크해야 한다.
3. **원본 미리 보기.** 임포터가 `AssetImporterInfo::inspectsSource`를 켜면 서비스가 판정 단계에서 고정 역할 원본을 읽고 `AssetImporter::Inspect(source, inspection)`을 부른다. 읽은 byte는 임포트가 그대로 쓴다(두 번 읽지 않는다). 고정 역할이 하나인 임포터만 켤 수 있다. 답은 둘이다.
   - **맡을 임포터**(`inspection.importer`): 확장자로 고른 임포터 대신 쓸 이름이다. 사용자가 이름으로 고른 임포터와 재임포트의 기록 임포터는 바꾸지 않는다. 이름이 표에 없으면 Unsupported다. 이름 없이 원본을 여럿 주면 고정 역할 원본의 확장자로 고른다. 접두 역할의 파일(`.png`·`.bin`)은 다른 임포터의 확장자여도 된다.
   - **함께 읽을 원본**(`inspection.sources`): 역할, 주 원본 폴더 기준 경로, 꼭 있어야 하는지(`required`)다.
4. **스킨 파일.** glTF는 메시를 단 노드 가운데 하나라도 skin이 있으면 스킨 메시 임포터다. USD는 `Skeleton` prim이나 `skel:skeleton` 관계가 있으면 스킨 메시 임포터다. UE Interchange도 파일 내용으로 정한다. 지금 읽기 코드는 정적 메시와 스킨 메시가 섞인 파일을 받지 않으므로 그런 파일은 Unsupported로 실패한다.
5. **외부 파일.** glTF는 `buffers`(꼭 있어야 함)와 `images`(없어도 됨), USD는 `UsdUVTexture`의 `inputs:file`(없어도 됨)이다. glTF 경로는 JSON escape(UTF-16 짝 포함)와 percent-encoding을 풀고, `data:` URI는 뺀다. 플랫폼이 받지 않는 이름(`http://…` 등)과 있는지 확인할 수 없는 파일(꺼진 서버, 권한 없음)은 없는 파일로 본다. 꼭 있어야 하는 원본이 후자면 InvalidSource와 그 오류로 실패한다. 원본을 정하는 순서는 이렇다.
   1. 부르는 쪽이 그 역할을 직접 준 경로.
   2. 문서가 가리키는 파일이 있으면 그 파일. 재임포트에서 문서가 다른 그림을 가리키게 바뀌었으면 새 그림을 읽는다.
   3. 재임포트면 기록에 있는 같은 역할의 파일. 처음에 `--source.image:0=`처럼 다른 자리의 파일을 준 임포트가 여기에 든다. 문서가 적은 파일과 이름이 다르면 새 파일을 빠뜨린 것일 수도 있으므로 `RecordedSourceUsed` Warning(detail은 아래와 같다)과 두 경로의 로그를 남긴다.
   4. 어디에도 없으면: 꼭 있어야 하는 원본은 MissingSource로 실패하고, 아니면 그 역할 없이 진행하며 `MissingSourceIgnored` Warning(detail = 임포터가 답한 목록의 순서)을 남긴다.
   문서가 더는 가리키지 않는 기록 역할은 버린다. 부르는 쪽이 준 역할을 문서가 가리키지 않으면 서비스가 InvalidImportOption으로 거부한다. 재임포트에서도 기록에 없는 역할을 줄 수 있고, 역할 없는 원본 하나(`--source=`)는 고정 역할만 바꾼다. 에디터가 창을 닫기 전에 하는 원본 확인은 고정 역할만 본다(나머지는 지금 문서로 다시 찾는다).
6. **그림이 없을 때.** 읽기 코드는 그 텍스처 없이 머티리얼을 만든다(상수 값만 쓴다 — UE는 텍스처를 만들지 못하면 경고하고 진행한다). glTF의 법선·발광 계수는 곱할 그림이 있어야 뜻이 있으므로 그림이 없으면 그 입력을 빼고 기본값에 맡긴다. USD는 셰이더의 `inputs:fallback`이 있으면 그 값, 없으면 연결하지 않은 입력과 같은 값이다. 재임포트에서는 MXD19 때문에 이미 있는 머티리얼과 텍스처가 그대로 남는다. 기록에 있던 그림이 잠시 없는 것이면 그 원본 항목을 기록에 남기고, 이번에 만들지 않은 기록 출력도 남긴다(고아로 만들지 않는다). 어느 출력이 어느 그림의 것인지는 임포터만 알기 때문에 하나라도 없으면 모두 남기고, 그림이 다 있는 다음 재임포트가 정리한다.
7. **세션.** `EditorAssetSession::Import`는 확장자로 고를 때 임포터 이름을 서비스에 주지 않는다. 그래야 서비스가 내용으로 고른다. `FindImporter`는 `AssetService::FindImporter(file)`로 같은 답을 얻는다. 미리 보기가 실패하면 확장자 기본 임포터를 답하고, 실제 원인은 임포트가 알린다. "Reimport with New File"은 원본 전체를 바꾸므로(`replaceSources`) 새 파일 옆의 외부 파일을 찾는다. 기록의 옛 외부 파일은 쓰지 않는다.
8. **Import 필터.** Asset Browser의 파일 필터는 임포터 표에서 만든다. 등록하면 `gltf`·`glb`·`usda`·`usd`가 나타나고 코드를 고칠 것은 없다. 스킨 임포터는 확장자가 없어 필터에 따로 나오지 않는다.
9. **시험.** 서비스: 내용으로 고르기(이름을 주면 바꾸지 않음, 표에 없는 이름), 외부 파일 순서 1–4, 확인할 수 없는 파일, 이름이 다른 기록 파일의 경고, 없는 그림의 기록 유지, 새 참조·없어진 참조의 재임포트, 새 파일로 바꾸기, 미리 보기 실패, 등록 규칙 위반, 할당 실패마다 아무것도 남지 않음. 플러그인: glTF·USD의 고르기와 외부 파일 목록(percent-encoding, UTF-16 짝, `data:`, GLB). 세션: 내용으로 고르기, 기록의 옛 그림이 없는 재임포트, 주 원본이 없으면 닫지 않고 거부. 임포터 묶음 목록: 더하기·빼기, 순서대로 등록, 실패한 묶음만 빠짐, 할당 실패. self-test: 세션 표에 네 확장자가 있음(플러그인 모듈이 시작해 올렸다는 확인). Commandlet: `Extras/MeshImport`의 두 스크립트가 스킨 자동 선택, 외부 파일 찾기, 없는 그림(법선·발광 입력 제외, USD fallback, 기록 유지)을 실제 파일로 본다.

### 10.13 MX2d3 세부 — 툴바 재임포트와 공용 흐름

메시 창의 툴바에 재임포트 단추를 넣는다. 흐름(원본 확인 → 파일 물음 → 진행 창 → 임포트 → 알림)은 메시에만 해당하지 않으므로 셸에 한 번 두고, 텍스처 편집기 등 다른 에셋 창도 같은 것을 쓴다. UE도 `FReimportManager` 하나가 모든 편집기의 재임포트를 맡는다.

1. **`AssetWindowReimport`**(EditorFramework 공개, `EditorFramework/Shell/AssetWindowReimport.h`). 에셋 창 하나의 재임포트 흐름이다. host가 창마다 하나 만들고 `AssetEditorArgs::reimport`로 넘긴다. 창 내용의 release까지 산다.
   - `CanReimport()`: 임포트할 수 있는 세션이고, 이 에셋이 소유 임포트 기록을 가졌고, 패키지가 읽기 전용이 아니고, 이 흐름이 이미 돌고 있지 않다. 툴바가 자주 묻기 때문에 기록은 패키지 세대가 바뀔 때만 다시 읽는다.
   - `IsBusy()`: 재임포트가 돌거나 파일을 묻는 중인지다. 같은 창의 다른 임포트가 그동안 꺼진다(11.4절 3).
   - `Request(AssetReimportMode)`: `Recorded`(기록된 원본)나 `NewFile`(새 파일)로 시작한다. 이미 돌고 있으면 Busy다.
   - 끌기나 열린 Transaction이 있으면 `ReimportOpen`이 Busy로 거부한다. 이것은 아래 5의 실패 창으로 알린다.
2. **차례.**
   1. `Recorded`면 `ReimportStatus`로 고정 역할 원본이 있는지 본다. 있으면 바로 4로 간다. 없으면 2로 간다(MXD15). UE처럼 먼저 묻는 창 없이 파일 고르기 창을 띄운다. 제목이 까닭을 알린다.
   2. 파일 고르기 창은 창 호스트의 시스템 모달 작업으로 연다(Asset Browser와 같다 — RocksStrata STD59). 이 에셋의 주 출력 타입을 만드는 임포터의 확장자만 보인다. 처음 폴더는 기록된 원본의 폴더이고, 그 폴더가 없거나 원본 루트를 풀지 못하면 마지막에 고른 폴더다.
   3. 취소하면 아무 일도 없다. 고르는 동안 창이 닫혔으면 결과를 버린다.
   4. 진행 창(최상위 Blocking 작업, 취소 불가)을 띄우고 `EditorAssetSession::ReimportOpen`을 부른다. 글은 Asset Browser와 같다: "Reimporting..."과 "Reimporting \"{Name}\"...".
3. **파일 고르기 창 글.** 새 파일을 고르는 명령이면 "Reimport '{Name}'", 원본이 없어 묻는 것이면 "Reimport '{Name}': '{File}' was not found"다.
4. **성공 알림**(UE `ReimportSuccessfulFrom`, 3초): "Successfully Reimported: {ObjectName} ({ObjectType}) from file ({SourceFile})". 원본이 여럿이면 "… from file ({SourceFile}) and {Number} more"다. UE의 "Successfuly" 오타는 고친다. 경고가 있으면 개수를 덧붙이고 Show Log 링크를 단다. 경고의 본문은 로그에 있다.
5. **실패 창.** 원인을 알리는 메시지 창이다(MXD15). UE는 "Failed to Reimport: …" 알림만 띄우고 까닭은 메시지 로그에 둔다. 진단 글은 Asset Browser의 재임포트 실패와 같은 함수를 쓴다.
6. **공용으로 옮기는 것.** Asset Browser 비공개에 있던 셋을 `EditorFramework`로 옮기고 Asset Browser도 그것을 쓴다. 같은 일을 하는 코드를 둘 두지 않는다.
   - 파일 고르기 창(`AssetBrowserImportDialog`)의 필터 만들기와 여는 부분. 출력 타입으로 좁히는 인자를 더한다.
   - 진행 작업(`AssetBrowserImportProgress`).
   - 임포트 실패 진단의 글.
7. **툴바와 명령**(EditorMesh). 명령 셋 둘(정적·스킨)에 명령 둘씩을 넣는다. 글과 도움말은 10.2절 1의 표다. 단축키는 없다.

   | 자리 | 항목 |
   |---|---|
   | 툴바 `Mesh` 묶음(CommonActions 바로 뒤) | "Reimport Mesh" 단추, 옆의 펼침 |
   | 펼침 메뉴 `AssetEditor.<편집기>.ToolBar.Reimport`의 `Reimport` 묶음 | Reimport Mesh, Reimport Mesh With New File |

   - 펼침은 앞 단추에 맞닿은 세로 말줄임이다(UE `bSimpleComboBox`). 메뉴 등록부의 `MenuEntryDesc::settingsCombo`로 만든다(RocksStrata 44.4.1 1). 메뉴 등록부의 SubMenu 항목은 글이 있어야 하므로, 화면에 보이지 않는 접근 이름 "Reimport Options"를 준다. 이 이름은 넘침 메뉴에서만 보인다.
   - 아이콘은 `Common/Import`가 아니라 재임포트 전용 SVG(`MeshEditor/Reimport`)다. UE `ContentBrowser.AssetActions.ReimportAsset`에 대응한다.
   - "+ LODs" 두 항목은 MX2d4에서, 스킨 메시 "Reimport Content"는 MX2d5에서 더한다. "With Dialog" 단추와 펼침은 임포터에 옵션 struct가 있을 때만 보이는데 glTF·USD에는 없으므로 아직 만들지 않는다.
8. **창의 다시 읽기.** 재임포트는 `StepRecorded` 통지 한 번으로 끝나므로 Details는 지금의 통지 경로로 다시 읽는다. 고른 LOD는 LOD 수 안에 있으면 유지하고, 넘으면 LOD Auto로 돌아간다(지금의 `MeshDetailsLayout::DropMissingLod`와 같다). 적용하지 않은 빌드 설정은 9장의 규칙(LOD 수가 바뀌면 버림)을 따른다.
9. **UE와 다른 점.**
   - 임포트 기록이 없는 메시는 단추가 꺼진다. UE는 켜 두고 파일을 물어 새로 임포트한다. 기록이 없는 에셋은 어느 임포터의 것인지, 어떤 출력을 가졌는지 모르므로 제자리로 고칠 근거가 없다. 도움말에는 까닭을 적지 않고 문서의 한계로 둔다.
   - 비동기가 아니다(10.6절 4).
10. **시험.**
    - EditorFramework: 원본이 있을 때 바로 임포트, 없을 때 파일 물음, 취소하면 그대로, 고르는 동안 창이 닫힘, 새 파일, 끌기 중 실패 창, 돌고 있을 때 Busy, 켜짐 조건(기록 없음·읽기 전용·`/Engine`·임포터 없는 세션), 알림 글(원본 하나·여럿·경고 있음), 할당 실패. 파일 고르기 창과 진행 작업은 시험용 대역을 끼운다.
    - 셸 host: 등록 편집기가 재임포트를 받고, 내용의 release까지 산다.
    - EditorMesh: 명령과 툴바 항목이 정적·스킨 모두에 있음. 재임포트 뒤 Details의 새 값, 고른 LOD, 실행 취소는 바깥 변경과 같은 통지 경로이므로 `MeshDetailsApply_OutsideChanges`·`MeshDetailsLods_SelectedLodRemoved`와 세션 재임포트 시험이 맡는다.
    - Asset Browser: 옮긴 뒤에도 지금 시험이 그대로 통과.
    - self-test: 정적 메시 창의 툴바와 펼친 메뉴를 `StaticMeshReimport.ppm`에 쓴다. 캡처는 직접 본다.

### 10.14 MX2d4 세부 — LOD 임포트

MXD17·MXD18의 구현 규칙이다. 나누어 만든다: a) 메시 파일 읽기와 LOD 쓰기(화면 없음), b) Details 행과 단추, c) "+ LODs".

1. **파일 읽기.** 메시 파일을 임포트 문맥 없이 읽는다.
   - `MeshFileReaderRegistry`(MeshTools의 호스트 서비스)에 플러그인이 `{이름, 확장자, 읽는 함수}`를 올린다. 읽는 함수는 지금의 `mesh_import::MeshReader`(`ReadGltf`·`ReadUsd`)다. 두 함수는 문맥이 없으면 머티리얼과 텍스처를 만들지 않으므로 그대로 쓴다. 올리고 내리는 때는 `AssetImporterSetRegistry`와 같다(10.12절 2).
   - 10.4절 6의 "셸 시작 인자"는 쓰지 않는다. 등록 방식은 10.12절에서 이미 플러그인 등록부로 바뀌었다.
   - 외부 버퍼는 임포트와 같은 규칙으로 찾는다. `AssetService::ReadImportFile(path, out)`이 주 파일을 `Inspect`하고 문서 옆 파일을 읽어 `AssetImportSource` 목록과 원본 루트 기준 위치(`AssetSourceLocation`)를 준다. 없어도 되는 파일(`required`가 거짓 — 그림)은 읽지 않는다. LOD 임포트는 머티리얼을 만들지 않기 때문이다. 없는 버퍼는 실패다.
   - 확장자를 읽는 등록이 없으면 Unsupported다. UnrealExchange는 등록하지 않는다.
2. **정적 메시에 쓰기.** `ImportStaticMeshLod(mesh, lod, read, …)`. UE `UStaticMesh::SetCustomLOD`와 같다.
   - `lod`는 1 이상, LOD 수 이하다. 같으면 끝에 새로 더한다. 최대 수를 넘으면 CapacityExceeded다.
   - 새 LOD: 빌드 설정은 없는 법선·접선만 다시 계산하고, 라이트맵 UV는 메시의 `lightMapCoordinateIndex` 채널에 만든다(모든 LOD가 그 번호를 함께 쓴다). 축소 설정은 기본값(줄이지 않음)이고 `baseLod`는 자기 번호다. 화면 크기를 손으로 정하는 메시면 앞 LOD의 절반이다. UE는 0으로 두어 값을 넣기 전까지 그 LOD가 골라지지 않는다.
   - 있는 LOD: 빌드 설정과 화면 크기를 지킨다. 원본이 없던 생성 LOD였으면 축소 설정을 기본값으로 되돌리고 `baseLod`를 자기 번호로 한다. 되돌리지 않으면 임포트한 원본이 다시 축소된다. 원본이 있던 LOD의 축소 설정은 그대로 둔다.
   - `hasSource`를 켜고 `bakedSource`를 비운다. `importedWithBase`는 거짓, `importFile`은 고른 파일이다.
   - **슬롯**은 가져온 슬롯 이름(`importedSlotName`)으로 맞춘다. 없는 이름은 끝에 빈 머티리얼 슬롯으로 더한다. UE는 기본 머티리얼을 넣지만, Rocks의 빈 슬롯은 그릴 때 기본 머티리얼을 쓴다.
   - **섹션 정보**는 이름이 같은 묶음의 옛 항목(슬롯·충돌·그림자 등)을 새 섹션 번호로 옮긴다. 새 이름의 묶음에는 그 이름의 슬롯을 가리키는 기본 항목을 만든다. 남은 옛 항목은 지운다. 이 LOD가 아닌 항목은 바꾸지 않는다.
3. **스킨 메시에 쓰기.** `ImportSkeletalMeshLod(mesh, lod, read, …)`. UE `FLODUtilities::SetCustomLOD`와 같다. 정적 메시 규칙에 다음을 더한다.
   - 쓰기 전에 모두 검사하고, 어긋나면 본 이름을 로그에 적고 실패한다: 뿌리 본의 이름이 다름, 파일의 본이 메시에 없음, 부모가 다름, 메시 소켓이 쓰는 본이 파일에 없음(메시의 본이 아닌 부모 — 스켈레톤의 가상 본 — 는 묻지 않는다, 17.7절 9). MXD18의 "묶인 정점이 있으면 실패"보다 넓다(UE와 같게 고친다).
   - 정점 영향의 본 번호를 이름으로 메시 번호로 바꾼다(`SkeletalMeshKeptLods`의 본 맞추기를 함께 쓴다). 파일의 기준 자세는 쓰지 않는다. UE는 뿌리 본의 자세 차이를 빌드된 정점에만 곱하는데, 뒤이은 다시 빌드가 원본에서 정점을 새로 만들어 결과에 남지 않는다.
   - **축소 설정**은 새 LOD든 있는 LOD든 늘 "줄이지 않음"(비율 1, 상한 없음, 편차 0)으로 쓴다(UE와 같다). 스킨 메시의 축소 기본값은 절반이라 기본값으로 되돌리면 임포트한 원본이 생성 LOD로 판정된다.
   - LOD마다의 화면 크기·hysteresis·뺄 본 목록은 지킨다. `lodMaterialMap`은 섹션과 같은 규칙으로 옮긴다.
   - **천**은 떼었다가 섹션 이름이 같으면 다시 붙인다. UE는 옛 섹션 번호에 붙이는데, 파일에서 섹션 차례가 바뀌면 다른 섹션에 붙는다. 다시 붙일 수 없으면 그 바인딩을 빼고 Warning을 낸다. 천 에셋은 지우지 않는다.
   - **가중치 프로필**(`skinWeightProfiles`에 있는 이름)은 그 LOD의 정점 수가 옛 원본과 같을 때만 옮긴다. 이때는 파일에 같은 이름이 있어도 옛 것이 남는다(UE와 같다). 정점 수가 다르면 파일의 것을 쓰고, 파일에도 없으면 빠졌다고 Warning을 낸다.
   - **모프**는 파일의 것을 쓰고, 파일로 따로 넣은 모프는 새 원본으로 옮긴다(17.10절 MX9f3 4). 원본의 토폴로지가 달라 옮기지 못하면 빼고 Warning을 낸다.
   - 새 스킨 LOD의 기본 화면 크기는 앞 LOD의 절반이다. 메시의 LOD 설정 에셋이 그 LOD를 정하면 에셋의 값이다([MeshAnimationAssets 6.9.3절](../MeshAnimationAssets/06-SkeletonSkinned.ko.md)). 에셋이 없는 메시에 UE는 엔진 기본 설정을 쓴다.
4. **편집 하나로 쓴다.** 창은 `EditFields` 한 번으로 `sourceLods`·`materialSlots`·`sectionInfo`(스킨은 `clothing`의 `lodMap`까지)를 쓴다. 실행 취소 기록은 "Import LOD {번호}" 하나다. 원본 bulk는 패키지 집합의 메모리 저장소에 먼저 넣는다(AssetSystem 23장). 읽기와 검사는 편집을 열기 전에 끝내므로, 실패하면 메시도 실행 취소 기록도 그대로다.
5. **흐름.** 창 하나의 `MeshLodImport`가 맡는다. 파일 물음·진행 창·실패 글은 10.13절의 공용 부품이다.
   1. 있는 LOD이고 기록된 파일이 있으면 묻지 않고 읽는다. 기록이 없거나 파일이 없거나 새 파일을 청했으면 묻는다. 제목은 "Choose a file to import a custom LOD for LOD{번호}"(UE)다.
   2. 묻는 동안 메시가 바뀌었으면(문서 revision) 번호가 아직 맞는지 다시 본다. LOD 수가 달라졌으면 하지 않고 까닭을 알린다.
   3. 성공하면 "Mesh for LOD {번호} imported successfully!"를 5초 알린다(UE). 실패하면 "Failed to import LOD{번호}: {까닭}." 창이다. 기록할 파일을 고르다 실패하면 "Failed to set the source file of LOD{번호}: {까닭}." 창이다. UE는 까닭을 로그에만 둔다.
   4. 고르지 않으면 아무 일도 없다.
   5. 쓰기가 도중에 실패하면 연 Transaction을 취소해 메시를 처음으로 돌리고, 넣어 둔 bulk를 뗀다. `EditFields`는 실패해도 고친 일부를 기록에 남기므로(MXR7) 창이 바깥 Transaction을 열어 취소한다.
   6. 메시에 묶인 천이나 옛 가중치 프로필이 빠지면 이름을 Warning으로 남기고, 성공 알림에 경고 수를 적는다.
   7. 다른 편집이나 Transaction이 열려 있으면 하지 않고 창으로 알린다. 그 안에서 쓰면 기록이 바깥 것에 섞이고, 실패했을 때 바깥 편집까지 취소된다.
   - `SkeletalMesh::clothing`은 UE처럼 편집 필드(`Edit`, `FixedSize`)로 바꾼다. 편집 필드가 아니면 `EditFields`가 거절한다. Details에는 천 화면(MX4)이 올 때까지 숨긴다.
   - 창 host의 `AssetEditorWindow`에 `ShowError(제목, 글)`과 `Notify(알림, showLog)`를 더한다. 창은 대화상자와 알림 목록을 직접 알지 않는다.
   - 적용하지 않은 빌드 설정은 9장의 규칙을 따른다: 새 LOD가 생겨 LOD 수가 바뀌면 버리고, 있는 LOD를 바꾸면 그 LOD의 것은 남긴다(빌드 설정을 지키므로 뜻이 같다). `DropStaleSettings`가 이대로인지 시험으로 고정한다.
6. **Details.**

   | 자리 | 글 | 켜짐 |
   |---|---|---|
   | LOD Settings 범주, LOD Group 바로 아래 | "LOD Import" 콤보: "LOD 0"(스킨 "Base LOD"), "Reimport LOD Level {n}"…, "Import LOD Level {n}" | 쓸 수 있는 메시. 메시 읽기 등록이 하나도 없으면 꺼진다 |
   | 정적 메시 LOD 1부터, 원본이 있는 LOD | "Source Import Filename" 칸과 "…" 단추(도움말 "Choose a source import file") | 쓸 수 있는 메시 |
   | 스킨 메시 LOD 범주의 단추 줄 | "Reimport" | 기록된 파일이 있을 때. 도움말 "Re-import LOD {0} using the current source file ({1})", 없으면 "No source file available for reimport" |
   | 〃 | "Reimport (New File)"(도움말 "Choose a new file to reimport over LOD {0}") | 쓸 수 있는 메시 |

   - "쓸 수 있는 메시"는 임포트를 시작할 수 있는 때다: 문서가 읽기 전용이 아니고, 메시 읽기 등록이 있고, 앞 임포트가 끝났다. 파일 이름 칸도 같은 조건을 쓴다. 읽을 형식이 없으면 기록을 바꿔도 쓸 곳이 없기 때문이다.
   - 콤보는 고른 뒤 늘 첫 항목으로 돌아간다. 첫 항목을 고르면 아무 일도 없다.
   - "Source Import Filename"은 기록만 바꾼다. 다시 읽지 않는다. 비우면 기록을 지운다. 원본 루트 밖이면 절대 경로로 적고 Info 로그를 남긴다. 실행 취소할 수 있다. 칸을 고친 채 바로 "…"를 누르면 먼저 칸이 확정되며 행을 다시 짓기 때문에, 단추를 한 번 더 눌러야 할 수 있다.
   - 스킨 메시 "Reimport"는 디스크를 보지 않는다. 기록이 있으면 켜지고, 누를 때 파일이 없으면 툴바의 재임포트처럼 새 파일을 묻는다. UE는 1초마다 디스크를 보고 파일이 없으면 단추를 끈다.
   - LOD가 하나도 없는 메시와 LOD 수가 상한인 메시에는 "Import LOD Level {n}"이 없다. LOD Group이 만드는 LOD를 파일로 바꾸려 하면 그룹을 뗄지 먼저 묻는다(MeshAnimationAssets 5.8.4절).
   - 파일 이름 칸의 "…"은 LOD 임포트와 같은 파일 물음을 쓴다(제목 "Source import file picker...").
   - 파일 물음은 읽을 수 있는 확장자만 "All model files" 하나로 보인다. 임포터 표의 필터는 LOD로 읽지 못하는 형식(UnrealExchange)까지 보이므로 쓰지 않는다.
   - 스킨 LOD 0의 두 단추는 두지 않는다. 기본 메시는 툴바의 재임포트가 맡는다. UE는 LOD 0에도 단추를 두지만 기본 메시의 본과 머티리얼은 갱신하지 않아 결과가 재임포트와 다르다.
7. **"+ LODs".** 툴바 펼침에 10.2절 1의 두 항목을 더한다.
   - 기본 메시를 재임포트하고, 성공하면 LOD 1부터 차례로 다시 읽는다. 건너뛰는 것: `importedWithBase`가 참, 생성 LOD(`IsStaticMeshLodGenerated`·`IsSkeletalMeshLodGenerated`).
   - 두 항목은 재임포트할 수 있고(10.13절) LOD 임포트도 시작할 수 있을 때 켜진다. 따로 넣은 LOD가 없어도 켜진다. 이때는 기본 메시만 재임포트한다(UE와 같다).
   - 기록된 파일이 없는 LOD는 하나씩 묻는다. 취소한 LOD만 건너뛰고 계속한다. 묻는 동안 LOD 수가 바뀌었거나 메시를 쓸 수 없게 되었으면 멈추고 까닭을 한 번 알린다(취소했을 때도 같다). 남은 번호가 다른 LOD를 가리킬 수 있기 때문이다. LOD 단계를 시작하지 못했을 때도 창으로 알린다. 기본 메시는 이미 바뀐 뒤이기 때문이다. "With New File"의 새 파일은 기본 메시에만 쓴다(10.6절 6).
   - 기본 메시 재임포트로 LOD 번호가 당겨질 수 있으므로, 대상은 기본 메시 뒤에 다시 센다.
   - 실행 취소 기록은 재임포트 하나와 LOD마다 하나다. LOD의 알림은 끝에 하나로 모은다. 하나만 성공했으면 5항의 글이고, 여럿이면 "Meshes for {수} LODs imported successfully!"다. 실패한 LOD는 창 하나에 한 줄씩 적는다. UE는 LOD마다 알림을 띄운다.
   - host의 `AssetWindowReimport`에 끝났음을 알리는 연결점(`Request(mode, done)`)을 더한다. 파일을 물으면 끝나는 때가 늦기 때문이다. `done(reimported)`는 알림이나 실패 창 다음에 한 번 부르고, 실패하거나 파일을 고르지 않았으면 거짓이다. 끝나기 전에 창 내용을 놓으면 부르지 않는다.
   - LOD 쪽은 `MeshLodImport::ImportCustomLods()`다. 도는 동안(파일을 묻는 동안 포함) 다른 LOD 임포트는 Busy다.
   - 스킨 메시의 생성 LOD는 쿠킹 때 기준 LOD에서 다시 만들어지므로 따로 할 일이 없다(UE는 에디터에서 다시 축소한다).
8. **시험.**
   - MeshTools(EngineTests): 새 LOD와 있는 LOD, 생성 LOD를 원본으로 바꿈, 슬롯 이름 맞추기와 새 슬롯, 섹션 정보 옮기기, 다른 LOD가 그대로임, 본 검사 넷, 본 번호 바꾸기, 천 다시 붙이기와 빼기, 프로필 옮기기와 빼기, LOD 수 상한, 스킨 LOD가 생성 LOD로 판정되지 않음.
   - AssetDatabase: `.gltf`와 외부 버퍼, 없는 버퍼, 등록 없는 확장자, 루트 밖 파일.
   - EditorMesh: 원본 bulk 두기와 떼기, 할당 실패마다 메시와 실행 취소 기록이 그대로(되돌리기는 창이 연 Transaction의 취소가 맡는다), 콤보 글(정적·스킨)과 첫 항목, 기록이 있을 때 묻지 않음, 파일이 없을 때 물음, 취소, 묻는 동안 LOD가 지워짐, 실행 취소와 다시 하기, 파일 이름 칸, 스킨 단추의 켜짐과 도움말, "+ LODs"의 건너뛰기·일부 실패·취소.
   - self-test: LOD Import 콤보를 펼친 캡처(`StaticMeshLodImportMenu.ppm`)와, 만든 glTF로 LOD를 하나 넣은 뒤의 LOD 1 범주 캡처(`StaticMeshLodImported.ppm`), 그 범주의 섹션 묶음을 펼친 캡처(`StaticMeshLodSections.ppm` — 머티리얼 칸, Material Slot, 섹션 체크 상자가 겹치지 않는지 본다).

### 10.15 명령 `asset-import-lod`

에디터를 열지 않고 LOD를 파일에서 넣는다. 10.14절의 정적 메시 규칙과 함수를 그대로 쓴다. 생성 스크립트로 만드는 콘텐츠(식생·돌처럼 LOD마다 파일이 따로 있는 메시)가 LOD를 한 에셋에 담을 수 있게 하려는 것이다.

```
asset-import-lod <path|AssetId> <lod> <source> [--project=<dir>] [--wait=<초>]
```

1. **인자.** `<lod>`는 1부터 7까지의 십진수다(`StaticMeshMaxLods` − 1). LOD 0은 `asset-reimport`가 맡는다. 지금 LOD 수와 같으면 끝에 더하고, 작으면 그 LOD를 바꾼다. 크면 InvalidArgument이고 메시의 LOD 수를 적는다. `<source>`는 메시 파일 하나다. 상대 경로는 작업 디렉터리 기준이다(`asset-import`와 같다). 글롭이나 여러 LOD를 한 번에 받는 형식은 두지 않는다.
2. **결과.** 메시 패키지를 저장하고 표준 출력에 `asset-import-lod: <path> <AssetId>` 한 줄을 쓴다. 경고는 표준 오류이고 종료 코드는 0이다: 지원하지 않는 정점 속성을 뺐음, 파일이 원본 루트 밖이라 절대 경로로 기록했음, 옛 원본을 읽지 못해 섹션 값을 잇지 못했음, 메시에 LOD 그룹이 있는데 있던 LOD를 바꿨음(그룹이 그 LOD를 다시 만들 수 있다. 편집기는 그룹을 뗄지 묻지만 명령은 묻지 않는다).
3. **다시 넣기.** 같은 인자로 다시 부르면 그 LOD를 파일로 바꾼다. 빌드 설정·화면 크기·이름이 같은 섹션의 값은 지켜진다(10.14절 2). 기본 메시의 `asset-reimport`는 따로 넣은 LOD를 그대로 둔다(10.3절). 그래서 생성 스크립트는 기본 메시와 LOD를 매번 차례로 다시 넣어도 된다.
4. **설정.** 화면 크기·빌드 설정·섹션 값은 받지 않는다. `asset-set`이 이미 한다(`autoComputeLodScreenSize`, `sourceLods[1].screenSize`, `sectionInfo[…]`).
5. **실패**(종료 1, 메시와 파일은 그대로): 에셋 없음, 정적 메시가 아님, LOD 번호, 읽을 수 없는 확장자(UnsupportedSourceFormat), 파일 없음(MissingSource), 파일 손상(InvalidSource), 삼각형 없음, 읽기 전용이거나 밖에서 바뀐 패키지, 쓰기 잠금. 사용법 오류는 2다. 쓰는 중에 실패하면 저장하지 않으므로 디스크의 메시는 처음 그대로다.
6. **스킨 메시는 받지 않는다**(Unsupported). 스킨 LOD는 본 검사, 천 다시 붙이기, 가중치 프로필과 모프 옮기기의 결과를 사람이 보고 정해야 하고, 그 흐름의 일부(모프 옮기기)가 편집기 모듈에 있다. 필요해지면 그 부분을 MeshTools로 옮긴 뒤 같은 명령이 받게 한다.
7. **모듈.** `Engine/Source/Developer/MeshCommandlets`(Developer). MeshTools는 명령을 모르고 AssetCommandlets는 메시를 모르게 두려고 나눴다(`PoseRetargetCommandlets`와 같은 자리). 메시 파일 읽기는 `MeshFileReaderRegistry`에서 찾는다. 에셋 세션은 임포터 플러그인 모듈을 시작하지 않으므로, 호스트가 문맥(`MeshLodCommandContext::readerModules`)에 읽기를 올리는 모듈 이름을 주고 명령이 시작한다.
8. **편집.** `EditObjects` 한 번(출처 Tool)으로 `sourceLods`·`materialSlots`·`sectionInfo`를 쓰고 세 경로를 override로 기록한다(편집기와 같다). 파일에 법선·접선이 없을 때 새 LOD가 다시 계산하는 규칙은 편집기와 함께 쓰도록 MeshTools의 `DescribeImportedNormals`로 옮긴다.
9. **시험**(EngineTests `MeshLodCommand_*`): 사용법과 도움말, LOD 더하기와 다시 부르기(화면 크기·섹션 값이 남음), 새 슬롯, 접선 없는 파일, 기록된 파일 자리, 저장 뒤 다시 열기, 5항의 실패마다 파일이 그대로임, 잠금, 기본 메시 재임포트 뒤에도 LOD가 남음. 읽기 전용이거나 밖에서 바뀐 패키지의 판정은 `EditorPackageSet`의 시험이 본다(명령은 그 결과를 그대로 쓴다). 여는 동안의 경고는 뒤에서 실패해도 쓴다. `DescribeImportedNormals`는 MeshTools의 시험(`MeshLodImport_DescribesMissingNormals`)이 본다.
