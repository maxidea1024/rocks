# Rocks Strata — 58. 레벨 메시 묶기 메뉴(ST14 상세 설계)

개정 3(2026-12-28 — ST14 구현과 리뷰 반영). 레벨 메시 묶기([prefab 설계 16.43절](../Prefab/35-Pf9cMeshBatch.ko.md))는 명령 `level-mesh-batch`로만 쓸 수 있다. 이 장은 에디터에서 묶음을 만들고, 낡은 묶음을 갱신하고, 손으로 고친 묶음을 되돌리는 메뉴를 정한다. [목차](README.ko.md)

## 58. 레벨 메시 묶기 메뉴

### 58.1 UE 동작(5.8 확인)

경로는 `Engine/Source/Editor/LevelInstanceEditor/Private/` 기준이다.

| 자리 | 항목 | 동작 | 근거 |
|---|---|---|---|
| Content Browser의 레벨 메뉴 | `Create Packed Level Blueprint`류 | 새 에셋의 경로를 대화상자로 묻는다. 처음 폴더는 레벨과 같고 이름은 `BP_<레벨>`이다. 만든 뒤 바로 묶고 브라우저에 보인다 | `LevelInstanceEditorModule.cpp` 684–736행 `CreateBlueprintFromWorld` |
| 같은 메뉴 | `Update Packed Blueprints` | 이 레벨을 쓰는 묶음을 모두 갱신한다. 묶음 안의 묶음도 따라간다 | 같은 파일 807행, `PackedLevelActorUtils.cpp` `UpdateAllPackedBlueprintsForWorldAssetBlueprint` |
| Actor 메뉴 | `Update Packed Blueprint` | 고른 묶음 Actor의 Blueprint를 갱신한다 | `LevelInstanceEditorModule.cpp` 540–585행 |
| Build 메뉴 | `Pack Level Actors` | 열린 레벨의 묶음 Actor를 모두 갱신한다. Blueprint가 있으면 Blueprint를, 없으면 Actor를 갱신한다. 진행 창을 보인다 | 같은 파일 1119–1137행, `PackAllLoadedActors` |

Play 중에는 문맥 메뉴에 항목이 없고 Build 메뉴의 항목은 꺼진다(`CanPack`). 레벨 메뉴의 항목은 레벨 하나를 골랐을 때만 있다.

### 58.2 결정

| ID | 결정 | 근거 |
|---|---|---|
| STD398 | 기능 모듈 `LevelMeshBatchingEditor`(`Engine/Source/Editor/LevelMeshBatchingEditor`)를 새로 둔다. 셸 뒤에 싣고 `StrataFeatureModules`에 넣는다. | UE도 `LevelInstanceEditor` 모듈이 따로 있다. `LevelEditor`가 묶기 도구와 그 의존을 알 필요가 없다. |
| STD399 | 메뉴 자리는 UE와 같은 셋(레벨 에셋 메뉴, Actor 메뉴, Build 메뉴)에 prefab 에셋 메뉴를 더한다. prefab 메뉴에는 손으로 고친 묶음을 되돌리는 `Rebuild Mesh Batch`를 둔다. | UE는 묶음을 갱신할 때 해시가 같으면 쓰지 않으므로 손으로 고친 것을 되돌릴 길이 에디터에 없다. Rocks의 묶기는 `force`가 그 길이다(16.43.2절 MB13). |
| STD411 | 새 prefab은 에셋 세션의 조작 묶음 하나로 만든다: `CreateAsset`으로 빈 prefab을 만들고 묶어 저장한다. 묶기에 실패하면 만든 prefab을 되돌린다. | 만들기를 되돌리면(Ctrl+Z) prefab이 휴지통으로 간다. 실패한 묶기가 빈 prefab을 남기지 않는다. |
| STD412 | 묶음에 들어가는 레벨이나 prefab에 저장하지 않은 편집이 있으면 먼저 저장을 묻는다(`ShellContentSaving::ConfirmSaveDirty`). 원본 레벨뿐 아니라 그 안에 놓인 레벨과 prefab까지 끝까지 본다(`CollectMeshBatchInputs`). Don't Save면 열린 레벨은 저장된 내용으로 묶고, Cancel이면 아무것도 하지 않는다. | 묶기는 패키지 집합의 레벨을 읽고, 편집 World의 변경은 저장할 때 그 패키지에 들어간다. 말없이 옛 내용으로 묶으면 사용자가 틀린 결과를 믿는다. |
| STD413 | 결과는 알림 하나로 보인다. 묶지 못한 컴포넌트가 있거나 실패하면 `Show Log` 링크를 단다. 이유는 묶기 도구가 로그에 남긴다. | 묶기는 일부를 못 묶어도 성공한다. 목록이 길 수 있어 알림에는 수만 쓴다. |

### 58.3 메뉴

| 메뉴 | 묶음 머리글 | 항목 | 보이는 때 | 동작 |
|---|---|---|---|---|
| 레벨 에셋 메뉴 | Level | `Create Mesh Batch...` | 레벨 하나를 고름, Tryout 중이 아님 | 경로를 묻고 새 prefab으로 묶는다. 다 되면 브라우저에 보인다 |
| | | `Update Mesh Batches` | 위와 같음 | 이 레벨을 쓰는 묶음 prefab을 모두 갱신한다(`CollectMeshBatchesOf`). 없으면 꺼진다 |
| prefab 에셋 메뉴 | Mesh Batch | `Rebuild Mesh Batch` | 묶음 prefab 하나를 고름, 엔진 콘텐츠가 아님, Tryout 중이 아님 | 원본에서 다시 묶는다(`force`) |
| Outliner의 Actor 메뉴 | Mesh Batch | `Rebuild Mesh Batch` | 고른 Actor가 모두 `LevelMeshBatchActor`이고 편집 World를 봄 | 그 자리에서 다시 묶는다(`MeshBatchActions::Rebuild`, `force`). Actor마다 되돌리기 하나다. 레벨이 읽기 전용이면 꺼진다 |
| Build 메뉴 | Mesh Batches | `Update Mesh Batches` | 늘 보임. 레벨이 없거나 읽기 전용이거나 Tryout 중이면 꺼지고, 툴팁이 그 까닭을 말한다 | 열린 레벨에 놓인 묶음 Actor와, 레벨이 직접 쓰는 묶음 prefab을 갱신한다 |

- 경로 대화상자의 처음 폴더는 레벨의 폴더이고, 이름은 `<레벨>_Batch`에서 비어 있는 첫 이름이다. 엔진 콘텐츠의 레벨이면 폴더는 `/Game`이다.
- 갱신은 내용이 같으면 쓰지 않는다. 다시 만들기는 늘 쓴다.
- 일하는 동안 진행 창(`ItemProgress`)을 연다. 대상이 둘 이상이면 Cancel을 받는다. 하나가 실패해도 나머지를 계속한다.
- 저장 물음은 다섯 항목이 모두 같은 기준으로 띄운다: 고칠 묶음 prefab, 그 원본 레벨, 원본 안에 놓인 레벨과 prefab(묶음의 원본까지) 가운데 하나라도 저장하지 않은 편집이 있을 때다. 놓인 묶음 Actor는 그 원본 레벨부터 본다. 무엇이 놓였는지는 저장된 색인으로 찾는다.
- 고칠 묶음 prefab 자체를 저장하지 않고 Don't Save를 고르면 `Busy`로 실패하고, 그 prefab은 실패로 알린다.
- 엔진 콘텐츠의 묶음 prefab은 고치지 않는다. 메뉴에 다시 만들기가 없고, 갱신 대상에서 뺀다.
- 고른 이름을 이미 쓰고 있으면 다른 이름으로 만들지 않고 실패를 알린다(`AssetNameChoice::Exact`).
- 물음이 열린 동안 Tryout이 시작되거나 셸이 닫히면 아무것도 하지 않고 Warning을 남긴다.
- Build 메뉴가 찾는 prefab은 저장된 레벨 기준이다(색인을 읽는다). 놓인 묶음 Actor는 편집 World에서 찾는다.
- 묶으려고 연 패키지는 끝나면 닫는다. 처음부터 열려 있던 것은 그대로 둔다. 저장에 실패해 새 내용을 쥔 채 남은 prefab은 버리고 닫는다. 볼 수 있는 화면이 없는 dirty 패키지를 남기지 않는다.
- Strata의 편집 World는 놓인 prefab을 펼치지 않는다. 그래서 놓인 인스턴스를 갱신할 일이 없다. 펼치게 되면 그때 `RebasePrefabWorldInstances`를 부른다.

### 58.4 알림 글

첫 줄이 결과이고 둘째 줄이 까닭이나 덧붙일 것이다.

| 경우 | 첫 줄 | 둘째 줄 | 모양 |
|---|---|---|---|
| 새로 만듦 | `Created the mesh batch {Name}` | 묶지 못한 컴포넌트가 있으면 `{Count} mesh components were left out` | 성공 |
| 고침 | `{Count} mesh batches updated` | 위와 같음 | 성공 |
| 모두 이미 같음 | `The mesh batches are already up to date` | 위와 같음 | 성공 |
| 대상이 없음 | `There are no mesh batches to update` | | 성공 |
| 하나 실패 | `{Name} could not be batched` | 까닭 | 실패 |
| 여럿 실패 | `{Count} mesh batches could not be made` | `{Name}: {Reason}`(첫 실패) | 실패 |
| 취소 | `The mesh batch update was cancelled` | 그때까지 고친 수 | 모양 없음 |

- 하나일 때는 단수로 쓴다.
- 까닭은 사용자가 바로 고칠 수 있는 것만 풀어 쓴다: 묶을 메시가 없음(`MeshBatchReport::hasNothingToBatch`), 저장하지 않은 편집이 있음(`Busy`), 이름을 이미 씀(`AlreadyExists`). 그 밖은 오류와 진단의 이름이다.
- 실패했거나 묶지 못한 컴포넌트가 있으면 `Show Log`를 단다. 실패가 취소보다 먼저다.

### 58.5 구조

- `MeshBatchJobs`: 화면 없는 일이다. 만들기, prefab 목록 갱신, 놓인 Actor 갱신, 대상 모으기를 하고 `MeshBatchSummary`(고침·같음·실패·빠진 수, 만든 이름, 첫 실패의 이름과 까닭)를 채운다. `OpenedPackages`가 그동안 열린 패키지를 닫고, 진행은 `MeshBatchProgress`로 알린다.
- `MeshBatchNotice`: 요약을 알림으로 바꾼다.
- `MeshBatchCommands`: 셸 재료(`ShellExtensions::Services`)로 할 수 있는지 보고, 저장 물음과 경로 대화상자(`MeshBatchPrompts`)를 거쳐 일을 부른다. 물음 뒤에는 상태를 다시 본다. 물음과 대화상자에는 자신을 약하게 넘기므로, 명령 객체가 사라진 뒤의 답은 아무것도 하지 않는다(33.12절 10 STD451). 물음은 모듈의 allocator와 코드를 붙들므로 모듈보다 먼저 닫혀야 한다. 셸은 모듈을 내리기 전에 창과 대화상자를 닫는다.
- `MeshBatchMenus`: 네 메뉴에 묶음을 단다. 꺼진 까닭은 `MenuAction::describe`로 말하며, 메뉴 등록부가 이를 전달한다.
- 바꾼 기존 코드: `EditorAssetSession::Types`·`Names`(묶기 World가 쓸 표), `AssetNameChoice`(고른 이름 그대로 만들기 — New Level도 쓴다), `AssetContextMenuContext::owner`(메뉴를 연 보기 — 경로 대화상자를 그 창 위에 연다), `MeshBatchReport::hasNothingToBatch`.

### 58.6 시험

`LevelMeshBatchingEditor/Tests`(EditorTests):

- 만들기: 새 prefab이 생기고 원본을 가리킨다. 되돌리면 사라진다. 묶을 메시가 없는 레벨이면 아무 에셋도 남지 않는다. 이미 쓰는 경로는 거부한다. 끝나면 열린 패키지가 처음과 같다.
- 갱신: 원본이 그대로면 같음, 바뀌면 고침이다. 하나가 실패해도 나머지를 고친다. `force`는 같아도 쓴다.
- 놓인 Actor: 다시 묶고 되돌리면 처음과 같다. 묶음 Actor가 아닌 것이 섞이면 메뉴에 없다.
- 대상 모으기: 레벨에 놓인 묶음 Actor와 직접 쓰는 묶음 prefab만 고른다. 묶음이 아닌 prefab은 뺀다.
- 메뉴: 항목이 있는 때와 꺼지는 때를 표대로 본다. 저장하지 않은 열린 레벨이면 저장을 먼저 묻고, Cancel이면 묶지 않는다. 안에 놓인 레벨과 묶음 Actor의 원본을 고친 때도 같다. 엔진 콘텐츠의 묶음은 그대로 둔다.
- 알림 글: 표의 경우마다 하나씩.

Strata self-test: Build 메뉴(`MainMenuBuild.ppm`)와 레벨 에셋 메뉴(`AssetBrowserLevelMenu.ppm`)를 캡처한다. prefab과 Outliner 메뉴의 줄은 EditorTests가 본다.

### 58.7 단계

| 단계 | 내용 | 선행 | 상태 |
|---|---|---|---|
| ST14a | 모듈, 화면 없는 일, 시험 | PF9c3 | 구현함(빌드 대기) |
| ST14b | 메뉴, 대화상자, 알림, self-test | ST14a | 구현함(빌드 대기) |

하지 않는 것: 고른 Actor로 새 레벨을 만들어 묶기(UE `Create Packed Level Blueprint...`의 Actor 메뉴). 레벨 인스턴스를 에디터에서 만들고 고치는 기능이 먼저 있어야 한다.
