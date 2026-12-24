## 11. MX2d5 — 스킨 메시 Reimport Content

상태: 설계(2026-12-23), MX2d5a 구현(개정 34), MX2d5b 구현(개정 35), 리뷰 반영(개정 36). 10.5절 MX2d5의 세부다. 스킨 메시의 형상만, 또는 스킨 가중치만 다른 파일에서 다시 읽는다. UE 근거의 줄임말은 K = `SkeletalMeshEditor.cpp`, IF = `InterchangeSkeletalMeshFactory.cpp`, SO = `SkeletalMeshOperations.cpp`(모두 UE 5.8)다.

### 11.1 UE 동작

1. **메뉴**(K 536–630행). 메시의 원본 기록이 하나면 펼침 끝에 하위 메뉴 "Reimport Content"가 있다. 도움말은 "Reimport Geometry or Skinning Weights content, this will create multi import source file."이다.

   | 글 | 도움말 | 하는 일 |
   |---|---|---|
   | Geometry | Reimport Geometry Only | 늘 새 파일을 묻고 형상만 바꾼다 |
   | Skinning And Weights | Reimport Skinning And Weights Only | 늘 새 파일을 묻고 본과 가중치만 바꾼다 |

2. **원본이 셋이 된다**(IF 2087–2135행). 내용을 하나라도 따로 읽으면 기록이 셋이 된다: "Geometry and Skinning Weights", "Geometry", "Skinning Weights". 따로 읽지 않은 것은 기본 원본의 파일로 채운다. 전체를 다시 읽어도 나머지 두 기록은 남는다.
3. **원본이 셋이면 펼침이 바뀐다**(K 598–629행). 네 명령("Reimport Mesh"부터 "Reimport Mesh + LODs With New File"까지)이 모두 하위 메뉴가 되고, 그 안에 위의 세 원본이 나온다. 항목 글은 원본 이름, 도움말은 "Reimport {이름} File: {경로}"다. "Reimport Content"는 없어진다.
4. **툴바 단추는 마지막 내용을 다시 읽는다**(`InterchangeGenericMeshPipeline.cpp` 523행 `LastSkeletalMeshImportContentType`).
5. **형상만**(IF 1568행). 새 형상에 옛 메시의 가중치를 옮긴다. 메시의 본과 스켈레톤은 그대로다(IF 1257·1798행). 스킨이 없는 파일도 받는다.
6. **스킨만**(IF 1577행). 옛 형상에 새 파일의 가중치를 옮긴다. 정점 색·소켓은 읽지 않는다(IF 1360·1908행). 메시의 본은 파일의 것이 되고, 모자란 본은 스켈레톤에 더한다.
7. **가중치 옮기기**(SO `ApplyRigToGeo`). 정점마다 자리가 같은(0.00002 cm) 정점을 찾고, 없으면 가까운 정점들을 찾는다. 가까운 정점은 전체 상자 반대각선의 0.5%에서 시작해 5%씩 20%까지 넓히며 상자로 찾는다. 후보가 여럿이면 그 정점을 쓰는 삼각형의 세 꼭짓점 거리 합이 가장 작은 것을 쓴다. 끝내 없으면 본 0에 가중치 1이다. 기본 가중치만 옮긴다.

### 11.2 결정

- **MXD21 에디터에서 LOD 임포트와 같은 길로 한다.** 에셋 임포트 서비스와 임포트 기록 형식은 바꾸지 않는다. 임포트 기록은 늘 기본 원본 하나를 뜻하고, 재임포트 판정과 Asset Browser도 그대로다. 파일은 `MeshFileReader`로 메시만 읽는다(10.14절 1). 머티리얼·텍스처·애니메이션은 만들지 않는다.
- **MXD22 내용 원본은 메시가 갖는다.** `SkeletalMesh`에 에디터 전용 필드 `contentSources`를 더한다.

  ```cpp
  // 마지막으로 읽은 내용이다(UE LastSkeletalMeshImportContentType).
  enum class SkeletalMeshContent : uint8 { All, Geometry, SkinWeights };

  struct SkeletalMeshContentSources {
      // 둘 다 비면 내용을 따로 읽은 적이 없다(기본 원본 하나).
      MeshLodImportFile geometry;
      MeshLodImportFile skinWeights;
      SkeletalMeshContent last = SkeletalMeshContent::All;
  };
  ```

  - 경로 형식은 LOD 원본(MXD17)과 같다. 빈 칸은 기본 원본을 쓴다는 뜻이다. UE처럼 경로를 베끼지 않으므로 기본 원본을 새 파일로 바꾸면 함께 따라간다.
  - 쿠킹 키에 넣지 않는다. 기본 메시 임포트(`ImportSkeletalMesh`)는 두 파일을 두고 `last`만 `All`로 한다.
- **MXD23 LOD 0만 바꾼다.** 메시 파일은 LOD 하나만 준다(10.6절 2). 다른 LOD의 원본과 설정은 그대로다. 메시가 기본 파일에서 LOD를 여럿 받은 경우(교환 경로)도 같다.
- **MXD24 가중치 프로필도 함께 옮긴다.** 정점 대응은 한 번 구하고 기본 가중치와 모든 프로필에 쓴다. UE는 기본 가중치만 옮겨 프로필이 사라지거나 형상과 어긋난다.
- **MXD25 잃는 것이 있으면 쓰지 않는다.** 스킨을 바꿀 때 남는 LOD나 소켓·천이 쓰는 본이 새 파일에 없으면 본 이름을 알리고 실패한다. 재임포트(MXD19)는 그런 LOD를 빼지만, 이 명령은 가중치만 바꾸려는 것이라 LOD가 없어지면 안 된다. 사용자가 그 LOD나 소켓을 먼저 지우면 된다.

### 11.3 데이터 함수

MeshTools에 둔다. 화면과 파일은 모른다.

1. **`TransferSkinWeights(rig, geometry)`**(`Import/SkinWeightTransfer.h`): `rig`의 `SkinWeights`와 `SkinWeights-*`를 `geometry`에 옮긴다. `geometry`에 있던 같은 이름의 가중치는 바뀌고, `rig`에 없는 이름은 그대로 남는다. 모두 버리려면 먼저 `RemoveSkinWeights`를 부른다. `MeshSource`에 `RemoveAttribute`를 더한다.
   - 규칙은 11.1절 7이다. 가까운 정점은 `SpatialIndex`의 `LooseOctree`로 찾는다. 후보의 거리 합이 같으면 번호가 작은 정점이다(결과가 늘 같게).
   - 삼각형이 쓰는 `rig` 정점만 후보다. UE는 쓰지 않는 정점도 찾은 것으로 세어, 그 상자에서 멈추고 본 0에 붙인다.
   - 옥트리에는 전체 상자의 중심을 원점, 반대각선을 1로 바꾼 자리를 넣는다. 메시 크기와 관계없이 설정이 하나다. 찾은 후보는 원래 자리로 다시 거른다.
   - 후보가 많은 큰 메시를 위해, 정점마다 그 정점을 쓰는 삼각형들의 중심을 감싼 공을 미리 구한다. 그 공으로 얻은 거리 합의 아래 끝이 지금까지의 가장 작은 값보다 크면 삼각형을 보지 않는다. 결과는 모두 보았을 때와 같다.
   - 정점 수와 정점 자리가 모두 같으면 번호대로 옮긴다. 같은 자리에 겹친 정점도 자기 값을 지킨다.
   - 삼각형이 쓰지 않는 `geometry` 정점은 본 0에 가중치 1이다. 두 메시는 `ValidateMeshSource`를 통과한 것이라 비유한 자리는 없다.
   - 가까운 정점을 찾지 못해 본 0에 붙인 정점 수를 돌려준다. 삼각형이 쓰지 않는 정점은 세지 않는다. 0이 아니면 부르는 쪽이 Warning을 낸다. UE는 알리지 않는다.
   - `rig`에 삼각형이나 가중치가 없으면 InvalidArgument다.
2. **`PrepareSkeletalGeometry(previous, source)` → `ImportSkeletalGeometry(mesh, context, input, unbound)`**(`Import/SkeletalContentImport.h`): 앞 함수는 새 형상의 가중치를 지우고 옛 LOD 0의 것을 옮긴다. 뒤 함수는 LOD 0의 원본을 바꾼다. 슬롯·섹션 정보·천 바인딩·`lodMaterialMap` 규칙은 `ImportSkeletalMeshLod`와 같고, 그 몸통을 함께 쓴다. 다른 점은 셋이다.
   - 축소 설정·빌드 설정·화면 크기를 지킨다.
   - `importedWithBase`는 참으로 두고 `importFile`은 비워 둔다. `contentSources.geometry`에 파일을, `last`에 `Geometry`를 적는다.
   - 본·소켓·스켈레톤·프로필 목록은 그대로다. 파일의 소켓은 읽지 않는다(리더가 소켓을 주지 않는다).
   - 자기 원본이 있는 다른 LOD는 섹션 값을 지킨다. 섹션 정보가 없는 (LOD, 섹션)은 LOD 0의 값을 물려받는데, LOD 0의 섹션 차례가 바뀌면 물려받는 값도 바뀐다. 그래서 LOD 0의 원본을 바꿀 때 달라지는 값은 그 LOD의 항목으로 적어 둔다. 원본이 없는 LOD는 LOD 0에서 만들므로 새 값을 물려받는다. LOD 임포트의 기본 메시 바꾸기도 같다.
3. **`PlanSkeletalSkin` → `StageSkeletalSkin` → `ApplySkeletalSkin`**(`Import/SkeletalSkinImport.h`): 본 계층을 파일의 것으로 바꾸고 LOD 0 원본의 가중치를 바꾼다. 첫 함수는 메시를 바꾸지 않고 검사와 새 값 만들기를 끝낸다. 둘째는 바뀐 원본을 열린 패키지에 두고, 셋째가 편집 안에서 쓴다. 편집이 실패하면 `UnstageSkeletalSkin`으로 뗀다.
   - 부르는 쪽이 원본이 있는 모든 LOD를 `SkeletalSkinPlan::lods`에 읽어 둔다. 함수는 바뀌지 않은 LOD를 뺀다. 구운 원본도 같은 규칙으로 고친다.
   - 다른 LOD의 영향·소켓·천이 쓰는 본·기준 본을 이름으로 새 번호에 맞춘다. 없으면 MXD25로 실패하고 `SkeletalSkinDiagnostic`에 까닭·본·주인(소켓이나 천)·LOD를 준다. 옛 메시에도 없던 본은 이번에 잃는 것이 아니므로 보지 않는다.
   - `lods`가 메시에서 원본이 있는 LOD와 맞지 않으면(빠진 LOD, 다른 차례, 원본 여부가 다름) InvalidArgument다. 빠진 LOD의 본 번호가 조용히 어긋나는 것을 막는다.
   - 파일에 본·스킨 가중치·삼각형이 없으면 실패한다.
   - 스켈레톤에 모자란 본은 `MergeBonesIntoSkeleton`으로 더한다. 부모가 어긋나거나 더할 본의 이름이 스켈레톤의 가상 본과 같으면 실패한다. 스켈레톤이 없는 메시는 이 일을 건너뛴다.
   - 파일의 프로필 가운데 메시가 아는 것은 파일 것으로 바꾼다. 파일에 없는 프로필은 옛 것을 두고 본 번호만 맞춘다. 메시가 모르는 프로필은 지금의 임포트처럼 읽지 않는다.
   - 형상·모프·정점 색·UV는 그대로다. 메시의 기준 자세는 파일의 것이 된다(UE와 같다).

### 11.4 에디터 흐름

1. **쓰기.** 본과 소켓은 편집 필드가 아니라서 `EditFields`로 쓸 수 없다. EditorBackend에 자유 함수 `EditRecorded(history, packages, title, objects, write, reverted)`를 더한다(`EditorBackend/AssetEditing/RecordedEdit.h`).
   - Transaction 하나를 열고, `objects`마다 `RecordObject`를 부르고, `write`가 필드를 직접 고친다. 끝에 구조 단계 하나로 고친 패키지를 알려 문서와 미리보기가 다시 읽게 한다. `ReimportOpen`이 쓰는 방식과 같다.
   - `write`나 기록이 실패하면 취소해 값을 모두 되돌린다(`CancelFailedEdit` — `ReimportOpen`과 함께 쓴다). 되돌리지 못하면 Error를 남기고 `reverted`가 거짓이다. 그때는 메시가 새 원본을 가리킬 수 있으므로 넣어 둔 bulk를 떼지 않는다. `write`를 부르기 전에 실패했으면 객체는 그대로이므로 `reverted`는 늘 참이다.
   - 다른 편집이 열려 있으면 Busy다. 바깥 기록에 섞이거나 바깥 편집까지 취소하지 않게 한다.
   - 고칠 수 없는 패키지(읽기 전용 등)는 쓰기 전에 거부한다. 스켈레톤이 더해질 본이 있는데 고칠 수 없으면 전체가 실패한다.
   - 실행 취소 이름은 "Reimport Geometry"·"Reimport Skinning Weights"다.
2. **흐름을 맡는 것.** `MeshLodImport`에서 "파일 읽기와 원본 두기·떼기"를 `MeshFileImport`로 뽑아 LOD와 내용이 함께 쓴다. 내용 임포트는 새 `SkeletalContentImport`다. 파일 물음·진행 창·실패 글은 LOD 임포트와 같은 부품이다.
   - 파일 물음의 제목은 "Choose a file to import geometry"·"Choose a file to import skinning weights"다.
   - 기록된 파일이 없으면 새 파일을 묻는다(MXD15). 고르지 않으면 아무 일도 없다.
   - 기본 원본의 파일은 `AssetWindowReimport::SourceFile(out, exists)`로 안다(임포트 기록의 주 원본).
   - 형상만 읽을 때는 스킨이 없는 파일도 받는다. 리더는 스킨이 있는 파일과 없는 파일을 다르게 읽으므로, `MeshFileReader::inspect`로 파일에 스킨이 있는지 먼저 묻는다.
   - 성공하면 5초 알린다: "Geometry imported successfully!"·"Skinning weights imported successfully!". 본 0에 붙은 정점이 있으면 경고 수를 함께 적는다.
   - 실패는 창으로 까닭을 알린다. 까닭이 본이면 본 이름을 적고, 본 하나의 잘못이 아니면(본이 너무 많음 등) 이름 없는 글을 쓴다. 같은 까닭을 Error 로그에도 남긴다.
   - 형상만 읽을 때 LOD 0의 옛 원본(구운 원본 포함)을 읽지 못하면 그 오류로 실패한다. LOD 임포트는 Warning을 남기고 이어 간다. LOD는 옛 값 없이도 되지만, 형상 임포트는 옛 가중치와 섹션 이름이 꼭 필요하다.
   - 소스 폴더 밖 파일의 절대 경로를 적었다는 로그는 실제로 기록했을 때만 남긴다.
3. **펼침 메뉴.** 스킨 메시의 `Reimport` 묶음을 동적 묶음으로 바꾼다. 열 때마다 메시의 `contentSources`를 본다.
   - 두 파일이 모두 비면 네 명령과 하위 메뉴 "Reimport Content"다(11.1절 1).
   - 하나라도 있으면 네 하위 메뉴와 원본 셋이다(11.1절 3). 빈 원본의 도움말에는 기본 원본의 경로를 적는다.
   - 창은 문맥 객체 `AssetEditorMenuContext::docks`로 찾는다(`MeshEditorRegistration::FindWindow`). 창 문서가 읽기 전용이거나 이 창의 임포트 셋(기본 재임포트·내용·LOD) 가운데 하나라도 돌거나 파일을 묻는 동안은 모든 항목이 꺼진다(`AssetWindowReimport::IsBusy` 등).
4. **어느 파일을 읽나.**

   | 고른 것 | 원본 "Geometry and Skinning Weights" | "Geometry"·"Skinning Weights" |
   |---|---|---|
   | Reimport Mesh | 기본 재임포트(10.13절) | 그 기록의 파일, 비었으면 기본 원본의 파일 |
   | Reimport Mesh With New File | 새 파일로 기본 재임포트 | 새 파일을 묻고 그 기록에 적는다 |
   | + LODs 둘 | 위와 같고, 성공하면 따로 넣은 LOD | 위와 같고, 성공하면 따로 넣은 LOD |

   - 기록이 빈 내용을 기본 원본의 파일에서 읽으면 기록은 빈 채로 두고 `last`만 바꾼다.
   - 툴바 단추와 네 명령은 모두 `last`의 내용을 읽는다(UE와 같다). 펼침이 하위 메뉴로 바뀐 뒤에도 단축키와 툴바는 명령을 부른다. 명령 도움말은 바꾸지 않는다.
   - Asset Browser의 재임포트는 늘 기본 원본 전체다(MXD16).
5. **Details.** `contentSources`는 편집 행으로 보이지 않는다. 파일 경로는 메뉴 도움말에서 본다. UE의 Import Settings 범주는 에셋 공통 화면이 생길 때 함께 만든다(Strata 몫).

### 11.5 UE와 다른 점

1. 실행 취소할 수 있다(MXD14와 같은 까닭).
2. 새 머티리얼을 만들지 않는다. 형상 파일에 새 슬롯이 있으면 빈 슬롯으로 더한다. UE는 머티리얼도 임포트한다. LOD 임포트(MXD18)와 같은 규칙이다.
3. 가중치 프로필도 옮긴다(MXD24).
4. 남는 LOD·소켓·천이 쓰는 본이 없으면 실패한다(MXD25). UE는 LOD를 빼고, 소켓은 없는 본을 가리킨 채 남긴다.
5. 가까운 정점을 찾지 못한 정점을 Warning으로 알린다.
6. 가까운 정점의 후보는 삼각형이 쓰는 정점뿐이다. UE는 삼각형이 쓰지 않는 정점도 찾은 것으로 세어 그 상자에서 멈춘다(11.3절 1).
7. 정점 수와 자리가 모두 같으면 번호대로 옮긴다. UE에는 이 길이 없다(11.3절 1).
8. LOD 0의 가중치만 바꾼다. UE는 파일이 준 LOD마다 옮긴다(MXD23).
9. 따로 읽은 적이 없는 내용은 기본 원본의 파일을 따라간다. UE는 경로를 베껴 둔다(MXD22).

### 11.6 단계

| 단계 | 내용 |
|---|---|
| MX2d5a | `contentSources` 필드, `TransferSkinWeights`, 형상·스킨 쓰기 함수(화면 없음) |
| MX2d5b | `EditRecorded`, `MeshFileImport` 뽑기, `SkeletalContentImport`, 펼침 메뉴와 명령 |

### 11.7 시험

- MeshTools: 같은 자리·가까운 자리·먼 자리, 겹친 정점을 삼각형으로 가르기, 거리 합이 같을 때, 쓰지 않는 정점, 모든 정점이 한 자리, 원점에서 먼 메시, 가중치 없는 `rig`, 프로필, 형상 쓰기의 슬롯·섹션·천·보존 값, 스킨 쓰기의 본 순서 바뀜·본 더하기·부모 어긋남, 남는 LOD·소켓·천의 없는 본, 다른 LOD의 섹션 값, 맞지 않는 LOD 목록, 가상 본 이름, 모든 후보를 보는 느린 찾기와 같은 결과, 할당 실패(계획 단계는 메시와 스켈레톤을 읽기만 한다).
- MeshTools 임포트: 재임포트가 두 파일의 기록을 지키고 `last`를 `All`로 되돌림.
- EditorBackend: `EditRecorded`의 성공·쓰기 실패·취소 실패·읽기 전용·실행 취소와 다시 하기, 문서 다시 읽기.
- EditorMesh: 두 가지 펼침, 원본별 파일 고르기, 빈 기록, 새 파일, 취소, 마지막 내용, "+ LODs", 실패 글, 스켈레톤을 함께 고치기, 읽지 못하는 옛 원본, 한 번에 임포트 하나, 쓰기 실패·할당 실패(세션과 Registry의 할당 포함) 때 메시와 스켈레톤이 그대로이고 둔 bulk를 모두 뗌(`StageSkeletalSkin` 포함).
- self-test: 원본이 하나일 때와 셋일 때의 펼침 캡처.
