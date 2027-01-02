## 19. 편집 문서: 수정 표시·저장·외부 변경·자동 저장(ST4e 상세 설계)

이 장은 07장 7.2 표의 "편집 문서" 중 18장(번호·revision·선택)이 남긴 것을 정한다.
- 수정 표시(dirty)와 undo·redo의 관계 — 15.5절 임시 규칙을 대신한다
- 에셋 문서와 World 문서의 열기·저장·닫기
- 외부 변경 감지와 다시 열기
- 자동 저장과 비정상 종료 뒤 복구

상태: 개정 21(2027-01-02 — 쓸 것이 없으면 자동 저장을 알리지 않음). 개정 15(2026-12-08 — ST4e5b 리뷰 반영). 개정 14(ST4e4c 리뷰 반영). 개정 13(ST4e5 구현 세부). 개정 12(ST4e4c 복구 구현 세부). 개정 11(ST4e4a 리뷰 반영, ST4e4b 구현 세부). 개정 10(ST4e4 a·b·c 분할).

UE 근거는 5.8 소스다(경로는 `Engine/Source/` 기준).
- `Runtime/CoreUObject/Private/UObject/Obj.cpp` 1655–1676행 `UObject::Modify` — `SaveToTransactionBuffer`가 Transaction 기록과 `MarkPackageDirty`를 함께 한다. 기록하지 못해도 `bAlwaysMarkDirty`면 dirty만 켠다.
- `Editor/UnrealEd/Private/EditorTransaction.cpp`
  - 25–80행 `FTransactionPackageDirtyFenceCounter`: 패키지마다 fence 수를 센다. 자동 저장·절차 저장이 아닌 저장(`PackageSavedWithContextEvent`)과 패키지 삭제가 올린다.
  - 685–697행 `FTransaction::SavePackage`: Transaction마다 패키지의 첫 기록에 `DirtyFenceCount`와 `bWasDirty`를 남긴다. `RF_Transactional`이고 Transient·스크립트가 아닌 패키지만이다.
  - 820–846행: 적용 방향을 뒤집을 때(`bFlip`) 객체 적용보다 먼저, 패키지마다 새 dirty = `bWasDirty || 기록한 fence != 지금 fence`로 두고 지금 값(fence·dirty)을 기록에 바꿔 넣는다(반대 방향용).
- `Editor/UnrealEd/Private/PackageTools.cpp` — 457행: 패키지를 내릴 때 `bResetTransBuffer`면 Transaction 버퍼를 비운다. 1233행: 다시 읽으면 늘 비운다(`ResetTransaction`).
- `Editor/UnrealEd/Private/PackageAutoSaver.cpp`
  - 107행: 복구 표 `PackageRestoreData.json`(패키지 이름 → 원래 파일·자동 저장 파일). 정상 종료면 복구 꺼짐으로 다시 쓴다.
  - 304행: 주기(`AutoSaveTimeMinutes`)가 차면 자동 저장한다. 1166–1237행 `CanAutoSave`: 마우스 capture·drag drop·조작 중·느린 작업·PIE·메뉴·셰이더·에셋 컴파일이면 미룬다. 최근 조작 지연(`AutoSaveInteractionDelayInSeconds`)은 알림이 뜨지 않았고 실패 뒤 지연이 아닐 때만 본다.
  - 자동 저장 파일은 `AutoSaveUtils::GetAutoSaveDir()` = `<프로젝트>/Saved/Autosaves`에 쓴다.
- `Editor/UnrealEd/Private/PackageRestore.cpp` 690–705행 — 복구는 패키지를 내린 뒤 자동 저장 파일을 원래 파일 위에 복사하고 다시 연다.
- `Config/BaseEditorPerProjectUserSettings.ini` 180–190행 — `bAutoSaveEnable=True`, `bAutoSaveMaps`·`bAutoSaveContent`, `AutoSaveTimeMinutes=10`, `AutoSaveInteractionDelayInSeconds=15`, `AutoSaveWarningInSeconds=10`.

### 19.1 범위와 이미 있는 기반

| 항목 | 있는 것 | ST4e가 더하는 것 |
|---|---|---|
| 에셋 패키지 | `EditorPackageSet`(AssetDatabase): Open·Create·`MarkDirty`(세대·dirty)·`MarkReadOnly`·Save(임시 파일 → 재검증 → 원자 교체, 지문 비교로 `ExternalModification`)·Close(다른 열린 패키지가 참조하면 `ReferencedBy`)·Find, override 집합(`RecordOverride`) | 저장 수(fence)·dirty 직접 지정·handle 찾기·닫기 guard·파일 대조·사본 쓰기·사본에서 열기(19.9절) |
| 레벨 패키지 | `LevelAssetsEditor` `OpenLevel`·`SaveLevel`(LevelPackage 3.2절 LP3) | World 문서의 열기·저장·dirty·사본 모드 |
| 기록부 | `TransactionHistory` Reset·장벽, 되쓴 객체마다 `RewriteHandler`(15.5절 임시 규칙) | 패키지 기록과 dirty 표시(19.3절) — 임시 규칙과 `RewriteHandler`를 지운다 |
| 문서 | `EditDocument`(18.3절), `WorldDocument` | `AssetEditing`·`AssetDocument`, 저장·닫기, 패키지별 revision 거르기 |

범위 밖: 저장·복구 대화상자와 알림(ST8 — SP-UI7·SP-UI8), 디렉터리 감시(STD30), 소스 관리(13장), 여러 패키지 묶음 저장의 원자성(UE도 패키지마다 따로 저장한다).

### 19.2 UE 방식과 Rocks의 차이

| 항목 | UE | Rocks |
|---|---|---|
| dirty 표시 주체 | `Modify`가 기록과 dirty를 함께 | 같다. 기록부가 패키지 기록을 남긴 직후 dirty를 켠다(STD26). 편집 관찰자는 dirty를 표시하지 않는다 |
| fence 소유 | 전역 정적 카운터가 저장 이벤트를 듣는다 | `EditorPackageSet`이 패키지 정보에 저장 수(`saves`)를 둔다. 기록부는 `PackageDirtyTracker`로 읽는다 |
| fence 키 | 패키지 약한 참조, GC 뒤 정리 | `AssetId`. 패키지를 닫으면 기록부를 비우므로(STD27) 정리가 필요 없다 |
| 적용 실패 | 다루지 않는다 | 되쓰지 못한 객체·패키지 기록이 없는 객체의 패키지는 적용 뒤 dirty다(보수적) |
| 빈 Transaction | 버린다 | 버리면서 패키지 기록의 dirty로 되돌린다(끌기 취소 뒤 깨끗) |
| 에셋 편집기 undo | 버퍼 하나를 공유한다 | 같다. 에셋 Registry 하나에 기록부 하나(`AssetEditing`)를 모든 에셋 문서가 공유한다(STD28) |
| 다시 읽기 | 참조를 제자리에서 고친다(`PackageReloadInternal`) | 참조하는 열린 패키지까지 닫고 다시 연다(STD27). 제자리 고치기는 handle·hold 재배선이 필요해 나중 |
| 외부 변경 | 저장 때 검사 | 저장 때 검사 + 명시 대조(STD30) |
| 복구 | 사본을 원래 파일 위에 복사하고 연다 | 원래 파일은 두고 사본 내용으로 열어 dirty로 둔다 — 버리면 원래 파일이 남는다(STD31) |

### 19.3 패키지 기록과 dirty

**인터페이스**(EditorBackend `Documents/PackageDirtyTracker.h`):
```cpp
struct PackageDirtyState {
    bool dirty = false;
    bool unsaved = false;   // 파일이 아직 없는 새 패키지 — 늘 dirty
    uint64 saves = 0;       // fence — 자동 저장이 아닌 저장이 성공할 때마다 오른다
    bool readOnly = false;  // 고치거나 저장할 수 없다 — 떠 두기(15.15절)가 본다
};

class PackageDirtyTracker {
public:
    // object가 속한 추적 패키지다(없으면 false — Transient·패키지 밖 객체).
    virtual bool PackageOf(ObjectHandle object, AssetId& package) const noexcept = 0;
    // 열린 패키지의 상태다(닫혔으면 false).
    virtual bool State(AssetId package, PackageDirtyState& state) const noexcept = 0;
    // dirty를 둔다(세대를 올린다 — 19.9절 SetDirty). unsaved면 거짓을 무시한다.
    virtual void SetDirty(AssetId package, bool dirty) noexcept = 0;
protected:
    ~PackageDirtyTracker() = default;
};
```
`TransactionHistory::SetPackageTracker(PackageDirtyTracker*)`로 건다. 추적기를 소유한 쪽(World 문서·`AssetEditing`)은 기록부를 소유하므로, 소멸자 첫 줄에서 `SetPackageTracker(nullptr)`를 부른다.

**기록과 표시**(기록부만 한다 — STD26)
- Transaction마다 패키지 기록 목록(`AssetId`, `wasDirty`, `saves`)을 둔다. 같은 패키지는 첫 기록만 남긴다(UE `PackageRecordMap`).
- 기록 지점과 패키지:
  - 값 기록 — `RecordBefore`의 객체별 첫 기록, 대상 객체의 패키지.
  - 끊기 기록 — `CutStrongReferences`가 참조를 끊은 owner의 패키지(지금 `RewriteHandler`를 부르는 자리 — TransactionHistory.cpp 838–840·1038–1040행).
  - 구조 단계 — `StructuralStep::VisitPackageAnchors(PackageAnchorVisitor&)`(새 가상 — 기본은 방문 없음, 할당 없음)가 넘기는 기준 객체. 기준 객체는 단계를 적용한 뒤에도 살아 있어야 한다. World 단계: `SubtreeRecord`는 항목마다 owner(Actor 루트는 Level, Component 루트는 소유 Actor)와 안의 부착 기록, `AttachRecord`는 항목마다 child와 전·뒤 부모(null은 건너뛴다)다. 선택 단계는 방문이 없다(패키지 기록 없음).
- 순서: 패키지 기록을 남기고(없을 때만) 곧바로 `SetDirty(true)`. 그래서 기록의 상태는 그 Transaction의 그 패키지 첫 표시 전 값이다.
  - 값 기록은 쓰기 전에 남긴다. 끊기 기록은 null 쓰기 뒤에 남긴다 — 구조 단계와 같은 불변 덕분에 맞다.
  - 구조 단계는 World를 바꾼 **뒤** `RecordStructural`에서 남긴다(StructuralStep.h 30–33행). 그래도 맞는 이유는 불변 하나다: **패키지 dirty는 기록부만 켠다.** 구조 진입점·World·편집 관찰자는 dirty를 켜지 않는다. 이 불변을 깨는 코드(관찰자의 `MarkDirty` 등)를 두지 않는다.
- 기록 없는 편집(열린 Transaction 없음)과 기록 실패(`Unrecorded` — 18.7절)는 기록 없이 `SetDirty(true)`만 한다(UE `bAlwaysMarkDirty`).
  - 값 편집은 `RecordBefore`가 열린 Transaction이 없어도 객체마다 표시한다.
  - 구조 진입점(StructuralEdits)은 기록하지 못한 경로에서 `TransactionHistory::MarkPackages(objects)`(Spawn한 Actor·지울 Actor·Component — 지우기 전에) 또는 `MarkStepPackages(step)`(기록하지 못한 단계의 기준 객체)를 부른 뒤 `NoteUnrecorded`한다. 모은 패키지는 `Unrecorded` 통지의 `packages`가 된다(모으지 못했으면 빈 목록 — 모름).
  - 계산한 값처럼 dirty를 켜지 않고 넣은 변경은, 넣은 쪽이 `TransactionHistory::FindPackageState(object, state)`의 `saves`를 적어 두고 그 뒤 저장됐는지를 스스로 견준다. 저장이 필요해지면 `MarkPackages` 뒤 `NoteUnrecorded`한다.
- 열린 Transaction 안의 기록 밖 변경(기록 실패 경로의 `MarkPackages`)은 그 Transaction에 표지(`outsideChange_`)를 남긴다. 표지나 `incomplete_`가 있는 Transaction은 버릴 때 dirty를 되돌리지 않고, 적용 fence는 dirty로 둔다(되돌리지 못한 변경이 남는다).
- 기록하지 않은 변경(`MarkPackages`, Transaction 밖 편집)은 그 패키지의 이미 있는 기록마다 `wasDirty`를 참으로 바꾼다. 앞의 기록을 되돌려도 그 변경은 남으므로 디스크와 다르다. 그대로 두면 되돌리기가 패키지를 깨끗하다고 표시해 변경을 저장하지 못한다. 그 뒤 저장하면 저장 수가 달라져 다시 fence를 따른다.
- 기록 밖 Actor 삭제는 지울 Actor와 그 부분 트리 노드의 부착 이웃(부모·자식 — 다른 Actor·Level일 수 있다)을, 기록 밖 Component 삭제는 승격 기록의 기준 객체를 표시한다.
- 추적기 콜백 안의 기록부 연산(Begin·End·Cancel·Undo·Redo·Reset·장벽·구조 진입·끊기 되돌리기)은 `Busy`다(호출 깊이를 센다 — 기록·적용 경로 모두).
- 할당: 패키지 기록은 `Array`에 더한다(미리 확보하지 않는다 — 패키지 수는 기준 객체 수보다 훨씬 적다). 할당이 실패하면 그 패키지는 기록 없이 `SetDirty(true)`하고 Warning을 남긴다. 아래 적용 3단계가 그 패키지를 dirty로 둔다(기록을 잃어도 dirty를 잃지 않는다). 값 기록의 패키지 할당 실패도 같다 — 대상 기록에서 빼지 않는다.
- 추적기가 없거나 `PackageOf`가 거짓이면 아무것도 하지 않는다.
- 철회된 편집(쓰기 없이 끝남)의 패키지 기록은 남는다(UE도 `Modify`에서 남긴다 — 결과상 해가 없다).

**적용**(undo·redo·`Cancel`)
1. `CheckApply`를 통과한 뒤, 단계·대상을 쓰기 전에 패키지 기록마다: 지금 상태를 읽고(닫힌 패키지는 건너뛴다), 새 dirty = `wasDirty || saves != 지금 saves || incomplete_ || outsideChange_`로 `SetDirty`, 기록에 지금 값(`dirty`·`saves`)을 넣는다. 이 단계부터 적용 중(`Busy`)이다 — 추적기 콜백이 기록부를 다시 부르면 `Busy`다. 첫 단계를 쓰기 전에 실패하면(적용 오류) 바꾼 기록과 dirty를 되돌린다.
2. 단계·대상을 적용한다. 적용 중의 편집 통지(origin Undo)로는 표시하지 않는다.
3. 적용 뒤: 되쓰지 못한 대상·실패한 단계의 패키지, 그리고 되쓴 객체·내용 구조 단계의 기준 객체 중 패키지 기록이 없는 것의 패키지는 `SetDirty(true)`(디스크와 다를 수 있다 — 보수적). 기록이 없던 경우는 Warning.
- 예: 연다(깨끗, saves 0) → 편집(기록: false, 0) → undo: false || 0 != 0 = 깨끗.
- 예: 편집 → 저장(saves 1, 깨끗) → undo: false || 0 != 1 = dirty(디스크와 다르다) → redo: 기록은 (false, 1)로 바뀌어 있어 false || 1 != 1 = 깨끗.
- `Cancel`은 첫 기록 전 상태로 돌아가므로 결과는 기록 때의 dirty다.

**빈 Transaction**
- 확정 기록 0건으로 버리는 `End`(끌기 Cancel 뒤, 철회된 편집만)와 적용하지 않는 `Cancel`(확정 기록 0건)은 패키지 기록마다 지금 `saves`가 같으면 `SetDirty(wasDirty)`로 되돌린다. `incomplete_`(기록 실패가 있었다)면 되돌리지 않는다.

**한계** — 기록 밖의 dirty 원인(열 때의 원본 재구성 hook, `SetImportRecord`, `WriteSaveFields`)은 fence 적용이 지울 수 있다(UE도 같다). 이런 dirty는 저장 산출물·재구성이라 다시 만들어진다.

**지우는 것** — 15.5절 임시 규칙과 `SetRewriteHandler`·`RewriteHandler`(하위호환 없음). 15장 15.5·15.6 (d)·15.12절을 이 절로 고친다.

**revision 거르기** — `TransactionEvent`에 그 기록·적용이 닿은 패키지 목록(`Span<const AssetId> packages`)을 더한다. `EditDocument::ConcernsPackages(packages)`(새 가상 — 기본 참)로 거른 문서만 revision을 올린다. `AssetDocument`는 자기 id가 있을 때만 참이다(한 기록부를 공유하는 에셋 문서 사이 revision 격리). 관찰자 경로(`OnAfterEdit` 등)는 이미 `Contains`로 거른다.

### 19.4 에셋 편집 `AssetEditing`·`AssetDocument`

**`AssetEditing`**(EditorBackend `AssetEditing/AssetEditing.h`) — `EditorPackageSet` 하나의 편집 기반이다.
- 생성: `AssetEditing(allocator, set, documents, limits)` — `documents`(`EditDocuments`)에 자기 문서를 등록·해제한다. 모듈 의존: EditorBackend → AssetDatabase(공개), LevelAssets(비공개 — 레벨 패키지 판별).
- `RegistryEditing`을 소유하고 `set.Registry()`에 건다. `Start()`가 자신을 기록부의 `PackageDirtyTracker`와 집합의 닫기 guard(19.5절)로 건다(이미 다른 guard가 있으면 `Busy`).
- 편집 관찰자 하나를 더한다: origin이 Undo가 아닌 `OnAfterEdit`의 쓴 경로 → `RecordOverride`(RuntimeClassMetadata A5b "편집기와 경로 쓰기가 기록한다"). dirty는 표시하지 않는다(19.3절 불변). override 단위는 undo로 지우지 않는다(한계 — 기본값과 같은 값이 명시 값으로 남는다. "기본값으로 되돌리기"가 지운다).
- `AssetDocument`들을 소유한다(`OpenDocument(id)`가 있으면 그것을 준다 — UE `FindEditorForAsset`). 문서 수명 통지는 `AssetEditingListener`(`OnDocumentClosing`)로 화면에 준다.
- 수명: `EditorPackageSet`보다 먼저 부순다. 소멸자는 guard·추적기를 떼고 문서를 닫는다(끌기가 남은 문서는 `Fatal` — 셸이 먼저 끌기를 끝낸다).

**`AssetDocument`**(`AssetEditing/AssetDocument.h`) — 열린 에셋 패키지 하나의 문서다(UE 에셋 편집기 하나).
- `Contains(object)`: 살아 있고 `GetOutermost`가 이 패키지다.
- `TargetScope`: `Archetype`이다(에셋 객체는 배치 인스턴스가 아니다 — EditorMetadata 7.3 (a)).
- 읽기 전용: `EditorPackageInfo::readOnly`를 문서 읽기 전용에 잇는다(명령 `ReadOnly` 거부 — 18.6절 1단계). `EditDocument::IsReadOnly`를 가상으로 두고 에셋 문서는 패키지 상태를 매번 본다(연 뒤 `MarkReadOnly` 포함). 쓸 수 없는 콘텐츠(`/Engine`)의 쓰기 보호(`EditorPackageInfo::writeProtected` — MaterialEditor 5.7절 ME1b4 세부 1, 저장만 거부)도 문서 읽기 전용이다. 편집기 집합은 `/Engine` 패키지를 어느 길로 열든 쓰기 보호로 연다(`protectEngineContent` — MaterialEditor 5.7절 ME1b4 세부 8).
- 레벨 패키지(대표 에셋이 `LevelAsset`)는 열지 않는다(`InvalidArgument` — World 문서로만 연다. 한 패키지의 dirty를 기록부 둘이 다루지 않게).
- 열린 패키지만 문서로 연다(집합에 없으면 `NotFound` — 패키지 열기는 집합·서비스의 일이다).
- undo 장벽은 걸지 않는다(STD28). 모달 편집기가 원하면 `History().PushUndoBarrier()`를 직접 쓴다.

### 19.5 저장·닫기

**저장**(`AssetEditing::Save(id, lock, options, warnings, failure)`, `WorldDocument::Save(lock, ...)`)
- 앞검사(`Busy` — 아무것도 쓰지 않는다): 그 Registry의 열린 Transaction, 그 문서의 끝나지 않은 명령 끌기(`EditDocument::OpenDrags`), 기록부 적용·통지 중. 기록부 조건은 `TransactionHistory::CheckIdle()`(열린 Transaction·기록부·Registry undo 적용·통지 발행·추적기 콜백 안이면 `Busy`) 하나로 본다. 끌기 중 중간 값이 디스크에 남지 않게 하기 위해서다.
- 에셋은 `EditorPackageSet::Save`, World는 `SaveLevel`(안전 지점 밖이면 `Busy`)이다.
- 성공하면 집합이 `saves`를 올리고 dirty를 지운다(시작한 세대 그대로일 때). 기록부는 그대로다(저장 뒤에도 undo한다).
- 외부 변경(`ExternalModification`)은 그대로 돌려준다. 덮어쓰기는 `EditorSaveOptions::overwriteExternal`(사용자가 고른 경우)이다.
- 열 때 끊긴 참조가 고쳐지지 않고 남았으면 거부한다. 셸이 [60장](60-MissingReferenceSave.ko.md)의 물음으로 승인을 받아 `EditorSaveOptions::approvedDrops`로 다시 저장한다. 레벨은 막히지 않는다.
- 저장 뒤 그 패키지의 자동 저장 사본과 복구 표 항목을 지운다(19.7절).

**문서 닫기**(`AssetEditing::CloseDocument(document)` — 패키지는 열린 채)
1. 그 문서의 끝나지 않은 명령 끌기가 있으면 `Busy`다. 셸이 각 `EditCommands`의 `CancelDocumentDrags(DocumentId) → Result<usize>`를 먼저 부른다. 문서 기반이 명령 계층을 부르지 않는다.
   - `CancelDocumentDrags`: 그 문서의 끌기를 시작 반대 순서로 모두 시작 값으로 되돌리고(`InteractiveEdit::Cancel`, 기록 없음) 범위를 `End`로 닫고 지운다. 낸 값은 취소한 수다(없으면 0).
   - 바꾸기 전에 모두 본다. 어느 끌기라도 자기 갱신·취소의 hook·관찰자 안이면 `Busy`, 그 문서 기록부의 명령 진입 검사(`CheckCommandEntry(true)` — 적용 중·추적기 콜백·기록 통지 중)가 거부하면 그 오류이고 아무것도 바꾸지 않는다. 토큰을 소모한 뒤 `End`가 거부되면 열린 Transaction이 영구히 남기 때문이다(`CancelInteractive`는 진입 검사가 같은 것을 본다).
   - 회차마다 그 문서의 마지막 끌기를 다시 찾고 포인터로 지운다. 취소의 hook·관찰자가 다른 끌기를 끝내 목록 칸이 당겨질 수 있다.
   - 되돌리기가 실패한 끌기도 지운다(Warning — 값은 끌기 중 값으로 남을 수 있다). 문서를 닫으려는 셸에 남은 끌기를 돌려주지 않기 위해서다.
2. 기록부의 그 문서 선택 단계를 뗀다: `TransactionHistory::DetachSteps(const void* owner, Span<const ObjectHandle> objects = {})` — 단계마다 가상 `StructuralStep::DetachFrom(owner)`(기본 거짓 — `SelectionStep`만 자기 집합이면 포인터를 null로 두고 참)과 `HasEffect()`(기본 참 — 뗀 선택 단계는 거짓)를 쓴다. `SelectionStep`의 `SelectionSet&`는 포인터로 바꾼다. 뗀 단계의 적용은 아무것도 하지 않는다. 닫힌 Transaction·redo 목록·열린 Transaction(열린 동안 떼어 둔 목록 포함) 모두에 적용한다. 열린 Transaction이 없으면 그 결과 효과 있는 단계·대상이 하나도 없는 닫힌 Transaction을 목록에서 뺀다(Ctrl+Z가 아무것도 하지 않는 기록이 남지 않게 — 적용된 것을 빼면 그 위치보다 위의 장벽을 하나 내린다, redo 목록의 것은 redo 수만 줄인다). 열려 있으면 떼기만 한다(열린 동안 떼어 둔 목록·되살릴 장벽과 섞이지 않게). 그 Transaction이 효과 없이 닫히면 `End`가 빈 것처럼 버린다(빈 End 규칙 — 패키지 dirty 되돌림·redo 되살림). End·Cancel이 깊이 0으로 돌아오는 모든 경로(버리기·확정·구조 되돌리기 실패 보존)에서 열린 동안 뗀 기록(앞의 닫힌 것, 되살린 redo·옛 기록)도 같은 규칙으로 뺀다(공용 `DropNoEffect`). 적용된 것을 뺄 때 그 패키지 기록(dirty fence)은 뒤의 적용된 Transaction 중 같은 패키지를 기록한 첫 것에 넘긴다(그 기록의 기록 때 dirty·저장 수를 앞 것으로, 앞 것의 되돌리지 못한 변경 표지도 — 둘을 차례로 undo한 것과 같게). 넘길 곳이 없으면 dirty를 그대로 둔다(사이의 기록 밖 변경을 모르므로 보수적으로). 적용·통지 중이면 `Busy`(아무것도 바꾸지 않는다).
3. `EditDocuments::Unregister` → 소멸.

**패키지 닫기**(`AssetEditing::ClosePackage(id, discard)`) — 앞검사를 모두 끝낸 뒤 바꾼다.
- 앞검사: dirty(unsaved 포함)인데 `discard`가 거짓이면 `InvalidArgument`, 다른 열린 패키지가 참조하면 `ReferencedBy / Busy`(집합 규칙), 그 Registry의 열린 Transaction이나 적용·통지 중이면 `Busy`, 그 패키지 문서의 끌기가 남았으면 `Busy`.
- 바꾸기: 기록부 `Reset`(STD27) → 그 패키지 문서 닫기(2–3) → `set.Close`.

**닫기 guard**(19.9절) — 집합을 직접 닫는 공개 경로(`Close`·`CloseOpened` — 서비스·명령이 부른다)도 `AssetEditing`을 거친다. 한 호출 안에서 연 패키지를 그 호출이 되돌려 닫는 내부 경로(열기 실패·원본 재구성 hook 실패, `FixDuplicateId`가 연 패키지)는 묻지 않는다 — 호출 전에 없던 패키지라 기록·문서가 없다. `Relocate`는 닫지 않는다.
- **잠깐 연 패키지는 묻지 않는 함수로 닫는다(개정 19).** 서비스와 세션도 한 호출 안에서 열고 닫는 것이 많다: 임포트·재임포트, 복제, 고급 복사, 새 에셋 만들기, 실패한 창·레벨 열기. 이것들이 `Close`·`CloseOpened`를 불러서, 에셋 하나를 임포트하거나 복제하기만 해도 열린 모든 창의 실행 취소 기록이 사라졌다. 읽기만 했으면 `EditorPackageSet::CloseTemporary`, 고쳤을 수 있으면 `EditorPackageSet::DiscardOpened`를 부른다. 둘은 바뀐 패키지를 만났을 때만 다르다. 앞의 것은 거부하고 뒤의 것은 편집을 버린다. 고치는 쪽은 `DiscardOpened`를 직접 부르지 않고 범위 객체 `OpenedPackages`(AssetDatabase)를 쓴다. 열기 전에 `Begin`을 부르면, 실패해 돌아가도 이번에 연 것이 모두 닫힌다. 창을 열었으면 `Keep`을 부른다. 메시 묶음 편집기 안에 있던 클래스를 옮겨 함께 쓴다.
- `OnContentReplaced(AssetId)`: 전부터 열려 있던 패키지의 값을 기록 없이 바꿨다는 알림이다(임포트의 `EditAsset`과 전파). 앞의 기록을 되돌리면 새 값을 옛 값으로 덮으므로 기록부를 비운다(`RequestReset`). 기록 중이면 끝난 뒤에 비운다. 열린 채 재임포트는 값을 기록하므로 부르지 않는다.
  - **내용이 바뀌었다고도 알린다(개정 21).** 비우기의 통지(`HistoryChanged`)는 내용이 바뀌었다는 뜻이 아니다. 그래서 바뀐 에셋의 문서는 revision이 그대로였고, 그 에셋의 창과 그것을 보이는 다른 창(Font 창이 보이는 FontFace), 레벨이 옛 값을 계속 보였다. 비운 뒤 `TransactionHistory::NoteReplaced(id)`를 불러 그 패키지를 실은 `Unrecorded`를 낸다. dirty는 바꾸지 않는다. 임포트가 저장까지 했기 때문이다(실패해 저장하지 못한 것은 임포트가 표시한다).
- `EditorPackageCloseGuard::CheckClose(Span<const AssetId>)`: 위 앞검사 중 기록부(열린 Transaction·적용·통지 중)·끌기 조건을 본다. 실패하면 집합이 아무것도 닫지 않고 그 오류를 돌려준다.
- `OnClosed(Span<const AssetId>)`: 기록부 `Reset`(닫힌 패키지와 관계없이 늘 — UE `PackageTools` `bResetTransBuffer`, 다른 패키지 기록이 닫힌 객체를 고정·참조할 수 있다), 그 패키지 문서 닫기. 실패하지 않는다(앞검사에서 걸렀다).

**다시 열기**(`AssetEditing::Reload(id, discard, warnings, failure)`) — 외부 변경 반영.
- 닫을 집합 = id와 그것을 (전이적으로) 참조하는 열린 패키지들(요청 9 `Referencers`로 넓혀 간다). 그중 dirty가 있으면 `discard`가 참일 때만 진행한다(아니면 `InvalidArgument`, 진단 asset = id, related = 첫 dirty — id 순).
- id가 저장하지 않은 새 패키지면 다시 읽을 파일이 없다(`InvalidArgument`). 닫을 집합의 다른 새 패키지는 `discard`로 버리고 다시 열지 않는다.
- 앞검사(위와 같다 — 기록부 `CheckIdle`, 닫을 집합 문서의 끌기) → `set.CloseOpened(닫을 집합 밖의 열린 id)`(guard가 기록부 `Reset`·문서 닫기를 한다 — 닫을 집합 안에서는 서로 참조해도 함께 닫으므로 참조 순서를 따지지 않는다) → 닫을 집합 중 파일이 있던 것을 id 순으로 다시 연다(이미 다른 것의 의존으로 열렸으면 건너뛴다).
- 다시 열기가 실패하면 그 오류를 돌려주고 멈춘다(닫힌 것은 닫힌 채 — 집합 열기 진단은 failure).
- 닫을 집합의 판별: dirty이거나 저장하지 않은 것(`dirty || unsaved` — `ClosePackage`와 같은 식)이면 `discard`가 필요하다.
- 한계: `CloseOpened`는 참조 순서가 아니라 id 역순으로 버린다. 버리기가 중간에 실패하면(지금은 `CheckIdle`이 거르는 Registry undo 적용 중 말고는 경로가 드물다) 먼저 버린 패키지를 참조하는 다른 멤버가 낡은 handle을 쥔 채 열려 남는다. 집합 안 순환 참조가 있어 참조자 먼저의 순서를 늘 정할 수 없으므로 순서를 바꾸지 않고, 그 상태에서는 Reload를 다시 부르거나 패키지를 닫아 정리한다. 오류는 그대로 돌려준다. 새 handle이 생기므로 화면은 문서를 다시 연다(UE의 제자리 고치기와 다르다 — 19.2절).
- 오류: 시작 전 `NotReady`, 열리지 않음 `NotFound`, 위 `InvalidArgument`, 앞검사 `Busy`, `Referencers`·닫기·열기의 오류.

**World 문서**(ST4e5)
- 추적 패키지는 편입한 Level의 `AssetId`(`World::GetLevelAsset`)다. `PackageOf`는 Actor의 Level(`GetActorLevel`, Component는 소유 Actor)에서 찾는다. dirty는 같은 `EditorPackageSet`에 둔다.
- World Registry 기록부의 추적기는 World 문서다(에셋 기록부와 따로 — Registry가 다르다).
- 닫기: 끌기가 남았으면 `Busy`(셸이 먼저 끝낸다), 열린 Transaction이 있으면 `Busy`, dirty면 `discard` 필요. 그 뒤 World 기록부 `Reset` → 문서 소멸. 레벨 패키지를 닫는 것은 집합의 일이다.

**ST4e5 구현 세부**(개정 13 — 세 묶음)
- ST4e5a 추적·저장:
  - `WorldDocument::TrackLevels(EditorPackageSet& set) → Result<void>`: `Start` 전 한 번(아니면 `InvalidArgument`). World 기록부의 추적기를 문서(private `PackageDirtyTracker`)로 건다. 레벨 패키지가 없는 World(시험·런타임 편집)는 부르지 않는다 — 그때는 dirty를 추적하지 않는다(지금과 같다).
  - `PackageOf(object)`: object부터 outer를 따라 올라가 처음 만나는 이 World의 Level(`HasLevel`)의 `GetLevelAsset`이다(Level 자신·Actor·Component·하위 객체 모두 — 기록부가 넘기는 구조 기준 객체도 Level·Actor다). 빈 AssetId(`CreateLevel`·패키지 없는 편입)·Level 밖 객체는 거짓.
  - `State`·`SetDirty`: 집합의 그 id(`AssetEditing`과 같다 — 닫힌 패키지는 거짓·무시).
  - `WorldDocument::SaveLevel(AssetId level, const AssetDatabaseLock& lock, AssetDiagnostic* failure) → Result<LevelSaveResult>`: 앞검사 `Busy`(World 기록부 `CheckIdle`, 이 문서의 끌기, `World::IsSettled` 거짓 — 안전 지점 밖), 그 id를 편입한 Level이 없으면 `NotFound`, `TrackLevels` 전 `NotReady`. 그 뒤 LevelAssetsEditor `SaveLevel`(그 Level·id) — 성공하면 집합이 dirty를 지우고 saves를 올린다(기록부는 그대로라 저장 뒤에도 undo하고, fence로 dirty가 정확하다). EditorBackend가 LevelAssetsEditor에 공개 의존한다(`WorldDocument::SaveLevel`이 `LevelSaveResult`를 돌려준다). `PackageOf`는 Actor면 `GetActorLevel`로, 그 밖은 `GetOuter`로 올라간다.
- ST4e5b 사본 모드·자동 저장:
  - LevelAssetsEditor `SaveLevelCopy(allocator, set, world, level, asset, absolutePath, failure) → Result<LevelSaveResult>`: `SaveLevel`과 같은 안전 지점·검증·인코딩·의존 표를 만들고(공용 내부 단계), 본문을 `StageBulk`로 두고 저장 필드를 `EditorCopyFields`(Write = 옛 값을 받아 두고 쓰기, Restore = 되돌리기)로 `WriteCopy`에 넘긴다. 끝나면(성공·실패 모두) `EditorPackageSet::UnstageBulk(id, ref)`로 본문 bulk를 뗀다(자동 저장마다 메모리가 쌓이지 않게). 집합 정보(세대·dirty·saves·지문)는 바뀌지 않는다.
  - `EditorPackageSet::UnstageBulk(id, ref) → Result<void>`(19.9절 10): 저장하지 않은 bulk(`StageBulk`·`AddBulk`가 둔 것)를 저장소에서 뗀다. 파일 entry·없는 ref `NotFound`. AssetRuntime `FilePackageBulkStore::RemoveUnsaved(ref)`가 받친다.
  - `WorldDocument`는 `AutosaveParticipant`다(`Autosave()`): `AutosaveBlocked` = 기록부가 쉬지 않음·끌기·`IsSettled` 거짓, `OwnsLevel(id)` = 그 id를 편입한 Level이 있음(`TrackLevels` 뒤), `WriteLevelCopy` = `SaveLevelCopy`.
- ST4e5c 18장이 미룬 시험(19.10절 끝 문단).

### 19.6 외부 변경

- **저장 때:** `EditorPackageSet::Save`가 지문으로 막는다(`ExternalModification`).
- **대조:** `EditorPackageSet::CheckFile(id) → {Same, Modified, Missing, NotSaved}`(19.9절). 헤더 + 섹션 표 지문만 읽는다(열 때와 같은 비교 — 5.5절 1). 저장의 외부 변경 판정과 같은 내부 함수를 쓴다.
  - 새 패키지(unsaved)는 `NotSaved`다(파일이 없다 — 디스크를 보지 않는다).
  - 파일이 없으면 `Missing`, 지문이 열 때(마지막 저장 때)와 같으면 `Same`, 다르거나 헤더·섹션 표가 깨졌으면 `Modified`(저장이 `ExternalModification`으로 보는 것과 같다). `missing` 표지(아래)가 있는 패키지는 파일이 있으면 `Modified`다(지운 뒤 다른 쪽이 다시 만들었다).
  - 오류: 열리지 않음 `NotFound`, 대상 열기·읽기의 IO 실패는 그 오류(사용 중 `Busy` 등 — 판정하지 않는다), 할당 실패 `OutOfMemory`. 집합·파일을 바꾸지 않는다.
- **`MarkMissing(id)`:** 파일이 사라진 패키지를 "다음 저장이 같은 파일 이름으로 새로 쓴다"로 둔다. `missing` 표지를 켜고 dirty로 둔다(세대를 올린다). unsaved로 바꾸지 않는다: 새 패키지 저장 경로(`PlanNewTarget`)는 색인에 남은 같은 경로 행을 `DuplicatePath`로 거부하고, 파일 이름이 같아야 색인·참조 표가 그대로 이어진다.
  - `missing` 패키지는 늘 dirty다(`SetDirty(id, false)`는 무시 — unsaved와 같다). 기록부가 undo로 저장 때 깨끗함을 되살려도 파일 없는 패키지가 깨끗해 보이지 않게 한다.
  - 저장: 대상이 없으면 그대로 쓴다(교체는 이름 바꾸기 — 부모 디렉터리째 지워졌으면 다시 만든다). 대상이 다시 생겼으면 `ExternalModification`이다(`overwriteExternal`이면 덮어쓴다). 성공하면 표지를 끈다.
  - 경로 점유: `missing` 패키지의 파일 이름(마운트 + `fileName`의 논리 경로)은 저장하지 않은 새 패키지의 경로처럼 점유다. 색인이 그 행을 다시 훑어 뺀 뒤에도 같은 경로의 `Create`·`Duplicate`·첫 저장은 `DuplicatePath`다(다른 id 파일을 덮어쓰기로 지우지 않게).
  - 폴더 이동·삭제 전 떼기(`DetachUnder`)는 `missing` 패키지를 건너뛴다(떼어 읽을 파일이 없다 — 읽지 않은 bulk는 아래 한계).
  - `Reload`: 다시 읽을 파일이 없으므로 id가 `missing`이면 `InvalidArgument`, 닫을 집합의 다른 `missing` 패키지는 `discard`로 버리고 다시 열지 않는다(새 패키지와 같다).
  - 한계: 지운 파일에서 아직 읽지 않은 bulk 내용은 되살릴 수 없다. 저장 판정이 대상 상태가 `Same`이 아니고(`missing`·덮어쓰기) 저장소에 읽지 않은 파일 bulk가 있으면 쓰기 전에 `LostBulk` / `StaleHandle`(칸 Bulk, detail = 읽지 않은 수)로 거부한다. 캐시에 옛 파일 핸들이 남았는지와 관계없이 같은 결과다(결정성 — 캐시 용량·열기 순서에 기대지 않는다). 쓰기가 실제로 읽을 bulk만 보지 않으므로, 교체돼 참조가 없는 읽지 않은 slot도 거부 사유다(다음 정상 저장이 표에서 뺀다). 되살리는 길은 파일을 되돌리거나 버리고 닫는 것이다.
  - 오류: 열리지 않음 `NotFound`, 새 패키지 `InvalidArgument`(파일이 원래 없다).
- **`EditorSaveOptions::overwriteExternal`:** 외부 변경 판정(`Modified`·`Missing`)을 건너뛰고 쓴다("내 것 덮어쓰기"). 대상 열기·읽기의 IO 실패는 덮어쓰기에서도 판정 전이라 그 오류다(사용 중인 파일을 덮지 않는다). 바뀐 파일의 읽지 않은 bulk도 옛 내용이 없으므로 위 `LostBulk`다.
- **부르는 때(STD30):** 셸이 주 창이 다시 활성화될 때와 저장 앞에 열린 패키지를 대조한다. 디렉터리 감시는 에셋 서비스의 감시가 생길 때 잇는다(13장 열린 항목).
- **결과 처리:** 깨끗한 패키지가 바뀌었으면 `Reload` 후보, dirty 패키지가 바뀌었으면 "디스크 것 다시 열기 / 내 것 덮어쓰기 / 둘 다 두기"를 화면이 묻는다(ST8). 사라졌으면 `MarkMissing(id)`(위 — `missing` 표지·dirty)로 다음 저장이 같은 이름으로 새로 만든다.

### 19.7 자동 저장과 복구

**쓰기**
- `AutosaveService`(EditorBackend `Documents/AutosaveService.h`)가 dirty이고 마지막 자동 저장 뒤 세대가 다른 패키지를 사본으로 쓴다. 읽기 전용·미해결 import 패키지는 미리 뺀다(주기마다 같은 Warning이 나지 않게 — 한 번 Info).
- 사본 위치: `<Saved>/Autosaves/<마운트>/<논리 경로>.rasset`(UE `Saved/Autosaves`). 같은 형식, 같은 id다. 색인 밖이라 열기·쿠킹에 섞이지 않는다.
- 사본 쓰기는 `EditorPackageSet::WriteCopy`(19.9절 — 같은 id, 세대·dirty·fence·정보·색인 불변)다. 자동 저장은 fence를 올리지 않는다(UE `IsFromAutoSave`).
- World 문서는 `SaveLevel`의 사본 모드다: 저장 필드(레벨 본문 ref·지문 표·의존 표)를 집합의 패키지에 쓰지 않고, `WriteCopy`의 필드 콜백으로 사본 직렬화에만 넣는다(19.9절). 안전 지점 밖이면 다음 기회로 미룬다.

**주기와 미룸**
- 설정(`AutosaveSettings` — 38장 STD205에서 `LoadingSavingSettings`의 Auto Save 범주로 이름이 바뀜): `enabled`(기본 참), `assets`·`levels`(UE `bAutoSaveContent`·`bAutoSaveMaps`, 기본 참), `intervalMinutes`(10 — 32장 STD140에서 분 단위로 바꿈), `interactionDelaySeconds`(15), `warningSeconds`(10 — 화면 알림용). 기본값은 이름 있는 상수다. Editor Preferences Loading & Saving 절의 설정 struct다(32장 STD140 — 셸이 config 값을 넘긴다).
- 판정은 `AutosaveService::Tick(now)` 명시 호출이고 시계를 주입한다(시험은 sleep 없이 시각을 넘긴다).
- 미루는 조건(UE `CanAutoSave`): 어느 Registry든 열린 Transaction·끝나지 않은 끌기, 기록부 적용 중, 셸이 알리는 느린 작업·모달, 최근 조작(`NoteInteraction(now)`) 뒤 `interactionDelaySeconds` 미만(경고 알림 뒤에는 보지 않는다 — UE와 같다). 미루면 다음 Tick에 다시 본다.
- 사본 실패는 Warning 로그와 `LastFailure`로 남기고 다음 주기에 다시 한다.

**복구 표**
- `<Saved>/Autosaves/PackageRestoreData.json`(도구가 쓰는 파일이라 `.json`). 내용: `restoreEnabled`, 항목마다 `asset`(id)·`logicalPath`·`autosaveFile`(Saved 기준 상대)·`originalFingerprint`(자동 저장 때의 원래 파일 지문, 새 패키지는 비움)·`savedAt`(UTC ISO 8601)·`pending`(고르지 않은 이어받은 항목 — 정상 종료 표에서도 다음 세션이 다시 묻는다).
- 사본을 쓰거나 지울 때마다 임시 파일 → 교체로 다시 쓴다. 정상 종료(`Shutdown(clean)`)는 `restoreEnabled: false`로 쓴다.
- 패키지를 저장하거나 버리고 닫으면 그 항목과 사본을 지운다.

**ST4e4b 구현 세부**
- 파일: `EditorBackend/Documents/LoadingSavingSettings.h`(설정·기본값 상수 — 옛 `AutosaveSettings.h`), `AutosaveParticipant.h`(참여자 인터페이스), `AutosaveService.h`. 시각은 `DateTime`(UTC)이고 셸이 `Tick(now)`·`NoteInteraction(now)`에 넘긴다(시계 주입 — 시험은 시각을 넘긴다).
- 생성: `AutosaveService(allocator, set, files, layout, settings)`. 사본 디렉터리는 `layout.SavedDirectory()/Autosaves`, 표는 그 안 `PackageRestoreData.json`이다. `Start(now)`가 첫 마감을 `now + intervalSeconds`로 둔다(표는 쓰지 않는다 — 시작 복구는 ST4e4c가 먼저 읽는다).
- 참여자 `AutosaveParticipant`: `AutosaveBlocked()`(열린 Transaction·끝나지 않은 끌기·기록부 적용·통지 중이면 참), `OwnsLevel(id)`·`WriteLevelCopy(id, path, failure)`(World 문서가 레벨 패키지를 `SaveLevel` 사본 모드로 쓴다 — ST4e5). `AssetEditing`이 참여자다(`AutosaveParticipant& Autosave()` — 기록부 `CheckIdle` 실패 또는 문서 끌기). `AddParticipant`·`RemoveParticipant`(중복 `InvalidArgument`, 없는 것 무시).
- 대상 고르기(Tick의 쓰기 단계): 집합의 열린 패키지 중 dirty이고 아래 '다시 쓰지 않는 조건'에 들지 않는 것. 읽기 전용·미해결 import 패키지, 이어받은 항목이 있는 패키지(복구 결정 전 — 덮지 않는다), 그것을 쓰는 참여자가 없는 레벨 패키지(대표 에셋이 `LevelAsset` — 저장 필드가 사본 모드에만 있어 `WriteCopy`로 쓰면 불완전하다)는 빼고 패키지마다 처음 한 번만 Info 로그(주기마다 같은 경고 없음). 어느 참여자가 `OwnsLevel`이면 레벨(`levels` 설정, 그 참여자가 쓴다), 아니면 에셋(`assets` 설정, `EditorPackageSet::WriteCopy`). 쓸 후보(dirty 패키지 id)를 먼저 떠 두고 항목마다 다시 찾는다 — 레벨 사본 쓰기는 의존 분류가 열리지 않은 Hard·EditorOnly 대상 패키지를 열 수 있다(SaveLevel과 같은 부수 효과, 이번 Tick에 연 패키지는 깨끗해 대상이 아니다). 사본 쓰기가 열린 패키지를 닫으면 계약 위반이라 Fatal이다(개정 15 — ST4e5b 리뷰 필수, 처음엔 열기도 Fatal이었다).
- 사본 경로: `<Saved>/Autosaves<논리 경로>.<id>.rasset`(저장된 패키지는 `layout.TryMakeLogicalPath(mount, fileName)`, 새 패키지는 `logicalPath` — `/Game/Hero` → `Autosaves/Game/Hero.<36자 id>.rasset`). 이름에 id를 넣어 Relocate 뒤 같은 경로에 생긴 다른 패키지의 사본과 겹치지 않는다(개정 12 — ST4e4b 리뷰 필수). 같은 패키지의 경로가 바뀌었으면 새 사본을 쓴 뒤 옛 사본을 지운다.
- 다시 쓰지 않는 조건: 항목의 패키지 handle·세대·사본 경로가 모두 지금과 같을 때다(Relocate는 세대를 올리지 않으므로 경로도 본다, 닫고 다시 연 패키지는 handle이 다르다).
- 항목(메모리 표, id 순): id, 사본의 패키지 handle·세대, 논리 경로, 사본 상대 경로(`Autosaves/...`), 원래 파일 지문(새 패키지·파일이 사라진(missing) 패키지는 없음 — `OpenFromCopy`의 original, missing 패키지는 새 패키지로 복구된다), `savedAt`(Tick의 now). 항목이 바뀌는 즉시 표를 다시 써야 한다고 표시한다(뒤에서 할당 실패로 돌아가도 다음 표 쓰기가 반영한다). 이어받은 항목(`carried` — ST4e4c가 지난 세션 표에서 남긴 것)은 열린 패키지와 묶지 않는다.
- `Tick(now) → Result<AutosaveTickResult>`(`state`·`written`·`failed`):
  1. 정리(늘 — 미룸과 관계없다): 이어받지 않은 항목 중 패키지가 닫혔거나 dirty가 아니면(저장·깨끗한 상태로 undo) 사본을 지우고 항목을 뺀다. 바뀌었으면 표를 다시 쓴다.
  2. `enabled` 거짓 `Disabled`, 마감 전 `NotDue`.
  3. 미룸(마감은 그대로 — 다음 Tick에 다시 본다): 셸 표시(`SetShellBusy(true)` — 느린 작업·모달) 또는 참여자 `AutosaveBlocked` `DeferredBusy`, 경고를 띄우지 않았고 `now - 마지막 조작 < interactionDelaySeconds`면 `DeferredInteraction`(`NoteWarningShown()` 뒤에는 조작을 보지 않는다 — UE).
  4. 쓰기: 대상마다 사본을 쓴다. 성공은 항목 갱신, 실패는 Warning 로그와 `LastFailure`(그 패키지는 다음 주기에 다시 — 항목 그대로). 하나라도 바뀌었으면 표를 다시 쓴다. 다음 마감 = now + interval, 경고 표시를 지운다. 결과 `Ran`.
- `IsWarningDue(now)`: 켜져 있고 마감 `warningSeconds` 안이며 쓸 것이 있다(화면 알림용, 개정 21). 쓸 것은 쓰기 단계가 고르는 dirty 패키지 중 사본이 없거나 세대가 다른 것이다. 없으면 마감은 알림 없이 다음 주기로 넘어간다(UE `DoPackagesNeedAutoSave`).
- `ForgetPackage(id)`: 셸이 저장·버리고 닫기 뒤 바로 부른다(정리 단계를 기다리지 않는다 — 그 항목·사본을 지우고 표를 쓴다, 없거나 이어받은 항목이면 아무것도 않는다 — 이어받은 항목은 `Discard`만 지운다). 사본을 지우지 못하면(정리 단계·`Discard`도 같다) 항목을 남겨 다음 Tick이 다시 지운다. 고아 사본(표에 없는 파일)이 남는 경우는 Warning 로그를 남기는 둘뿐이다: Relocate 뒤 옛 경로 사본 지우기 실패(항목은 새 경로), 정상 종료 표 정리 중 지우기 실패. 표 읽기가 IO 오류면 다음 표 쓰기가 덮어 지난 세션 사본이 표 밖에 남는다(한계 — 시작 때 표 밖 사본 정리는 ST8이 정한다).
- 표 쓰기: `JsonWriter`(들여쓰기 2칸) → `WriteFileAtomically`(임시 → 교체). 모양: `{"restoreEnabled": bool, "items": [{"asset": "<guid>", "logicalPath": "/Game/Hero", "autosaveFile": "Autosaves/Game/Hero.<guid>.rasset", "originalFingerprint": "<64자 hex>"|"", "savedAt": "<ISO 8601 UTC>", "pending": bool}]}`(항목 id 순). 항목이 하나도 없고 표 파일도 없으면 쓰지 않는다(표 파일이 있었는지는 `LoadRestoreTable`이, 부르지 않았으면 `Start`가 본다 — 지난 세션 표가 있으면 항목이 없어도 덮어 거절한 옛 항목을 다시 묻지 않는다). 쓰기 실패는 Warning 로그와 `LastFailure`이고 다음 변경 때 다시 쓴다(`tableDirty`).
- `Shutdown(clean)`: 정상 종료는 `restoreEnabled: false`로 쓴다(사본은 남긴다 — 다음 시작이 복구를 묻지 않는다, `pending` 항목만 다시 묻는다). 비정상(clean 거짓)은 지금 표를 그대로 다시 쓴다. 그 뒤 Tick은 `NotReady`다.
- 오류: 시작 전 `Tick`·`ForgetPackage`·`Shutdown` `NotReady`, 두 번째 `Start` `InvalidArgument`, 할당 실패 `OutOfMemory`(그때 그 Tick은 아무것도 바꾸지 않았거나 항목 갱신 전이다). 사본·표·지우기 IO 실패는 Tick의 오류가 아니라 `failed`·`LastFailure`·Warning 로그다(다음 주기에 다시).

**복구**(`AutosaveService::LoadRestoreTable` → `Restore(items)`)
- 시작할 때 표가 있고 `restoreEnabled`가 참이면 항목을 셸에 알린다(고르기는 화면 몫 — ST8).
- 고른 항목마다:
  1. 그 패키지가 열려 있으면 닫는다(패키지 닫기 규칙 — dirty면 화면이 확인한 `discard`).
  2. `EditorPackageSet::OpenFromCopy(id, autosaveFile, logicalPath, originalFingerprint)`(19.9절 7)로 연다. 원래 파일 상태가 자동 저장 때와 다르면(그 뒤 다른 경로로 저장됨·지워짐·새 패키지가 저장됨) 진단 `StaleAutosave`로 거부하고 항목을 남긴다(새 파일을 낡은 사본으로 덮지 않는다). 내용은 사본, 파일 이름·지문은 원래 파일(없으면 새 패키지 — 논리 경로로 unsaved), dirty다. 원래 파일은 바꾸지 않는다. 저장하면 원래 파일에 쓰고, 버리면 원래 파일이 그대로다.
- 성공한 항목은 표와 사본에서 지운다. 실패한 항목은 진단과 함께 돌려주고 표·사본에 남긴다. 사용자가 "버리기"를 고른 항목만 지운다.

**ST4e4c 구현 세부**(개정 12 — 위 복구 단계를 구체화하고 두 곳을 바꾼다)
- 흐름(셸): `AutosaveService` 생성 → `LoadRestoreTable()` → 참이면 화면이 항목(`EntryAt` 중 `carried`)을 보여 고르게 한다(ST8) → 고른 것 `Restore(ids, outcomes)`, 버린 것 `Discard(ids)`, 고르지 않은 것은 남는다 → `Start(now)`. 고르지 않은 항목은 정상 종료 뒤에도 `pending`으로 남아 다음 세션이 다시 묻는다(개정 14 — ST4e4c 리뷰 권장 2, 결정을 미룬 동안 그 패키지는 자동 저장하지 않으므로 ST8 화면은 그 패키지를 열 때 결정을 다시 권한다).
- `LoadRestoreTable() → Result<bool>`: `Start` 전 한 번만(아니면 `InvalidArgument`). 표 파일이 없으면 거짓. 있으면 읽고(상한 `AutosaveMaxRestoreTableBytes` 4 MiB — 넘으면 `CorruptData`) 검증한다: JSON 객체, `restoreEnabled` bool, `items` 배열, 항목마다 `asset` guid·`logicalPath` 논리 경로·`autosaveFile`(`Autosaves/`로 시작, `\`·빈 조각·`.`·`..` 조각 없음 — 지우기가 Autosaves 밖을 건드리지 않게)·`originalFingerprint`(빈 문자열 또는 64자 hex)·`savedAt` ISO 8601·`pending` bool, id 중복 없음, 같은 `autosaveFile`을 가리키는 두 항목 없음(한 항목의 버리기가 다른 항목의 사본을 지우지 않게), 경로에 제어 문자 없음. 하나라도 어긋나면 표 전체가 `CorruptData`(Warning 로그, 항목 없음, 파일은 그대로 — 다음 표 쓰기가 덮는다). `restoreEnabled` 참이면 항목을 이어받은 항목(`carried`)으로 두고 항목이 있으면 참을 돌려준다. 거짓(정상 종료)이면 `pending` 항목만 이어받고 나머지 사본을 지운 뒤 표를 다시 쓴다(이어받은 항목이 있으면 참).
- `Restore(ids, outcomes)`: id마다 결과(`AutosaveRestoreOutcome{asset, error, failure}`)를 하나씩 둔다. 이어받은 항목이 아니면 `NotFound`다. 그 패키지가 열려 있으면 `AlreadyExists`다(바뀐 곳 1 — 닫기는 서비스가 아니라 셸이 `AssetEditing::ClosePackage(id, discard)`로 먼저 한다, dirty 확인은 화면 몫이라). 열기 순서: 원래 파일이 있던 항목(`hasOriginal`) 먼저, 새 패키지 다음, 각각 id 순. 그다음 다시 열기 단계: 연 항목 중 미해결 import 대상이 이번에 연 다른 항목이면 그것을 닫고 같은 사본으로 다시 연다(이제 대상이 열려 있어 해석된다). 한 항목만 닫고 다시 열 수는 없다 — 다른 항목이 그 항목을 이미 해석해 참조하면(S → M → T, id M < S < T면 S가 M을 바로 해석한다) 닫기가 `ReferencedBy`로 막힌다. 그래서 기다리는 항목이 하나라도 있으면 연 항목 모두의 묶음 안 의존(미해결 import 대상 + `Referencers`)을 모으고, 참조하는 쪽부터 모두 닫은 뒤 대상 먼저 다시 연다(개정 14 — ST4e4c 리뷰 필수). 순서가 정해지지 않는 나머지(순환)는 처음 연 순서로 열고, 끝에 아직 기다리는 항목마다 Info 로그. 실패한 항목은 진단과 함께 남는다(`carried` 그대로).
- 성공한 항목(바뀐 곳 2): 지우지 않고 열린 패키지의 자동 저장 항목이 된다(`carried` 거짓, 세대 = 연 패키지의 세대, 사본·경로 그대로). 사본이 지금 내용과 같으므로 다음 Tick이 다시 쓰지 않고, 저장·버리고 닫으면 정리 단계가 사본을 지운다. 복구 직후 다시 비정상 종료해도 사본이 남는다(복구 즉시 지우면 그 사이 작업을 잃는다).
- `Discard(ids) → Result<uint32>`: 이어받은 항목의 사본을 지우고 항목을 뺀다(이어받지 않은 id는 무시). 표를 다시 쓴다. 값은 사본을 지우지 못해 남은 항목 수다(Warning·`LastFailure` — 다시 부를 수 있다).
- 이어받은 항목은 Tick 정리 단계가 보지 않는다. 같은 id 패키지를 복구하지 않고 열어 고쳐도 복구·버리기를 고를 때까지 그 패키지는 자동 저장하지 않는다(Info 한 번 — 지난 세션 충돌 사본을 덮지 않는다).
- 오류: `Shutdown` 뒤 `NotReady`, 할당 실패 `OutOfMemory`. 항목별 열기 실패는 `outcomes`다.

**한계와 전제**(ST4e4a 리뷰 반영)
- 원래 파일이 사라진(missing) 동안 쓴 사본은 원래 지문 없이(새 패키지처럼) 기록해 색인에 그 id가 없으면 논리 경로로 복구된다(개정 12 — 처음엔 늘 `StaleAutosave`였다). 색인에 아직 그 id가 있으면(다시 훑기 전) `StaleAutosave`다.
- 여러 항목 복구는 의존 순서(다른 항목을 import하는 패키지는 그 뒤)로 연다. import 대상이 색인에 있는 패키지면 순서와 관계없이 해석된다. 색인에 없는 새 패키지끼리 서로 import하는 순환은 먼저 여는 쪽이 상대를 미해결 import로 본다 — 순환의 동시 열기는 하지 않는다(한계, ST4e4c가 순서를 정한다).
- `WriteCopy`의 Content 밖 판정은 byte 비교다(정규화·대소문자·symlink를 풀지 않는다). 셸이 사본 경로를 `layout.SavedDirectory()`에서 만드는 것이 전제다.
- 새 패키지 사본을 열 때도 첫 저장이 만들 파일 경로의 OS 상한을 본다(`TryMakeFilePath` — 넘으면 `InvalidPath`, `Create`와 같다).
- `Duplicate`도 `WriteCopy`와 같이 원본에 읽지 않은 bulk가 있고 원본 파일이 열 때와 다르면 `LostBulk`다(19.6절 결정적 규칙 — 공용 `CheckUnloadedBulk`).
- 저장 byte 재사용의 CRC가 틀리면(캐시된 핸들이 제자리에서 다시 쓴 파일을 보는 경우 등) 그 byte를 옮기지 않고 Warning 로그 뒤 raw(SHA-256 검증)로 다시 부호화한다(AssetSystem 5.5절 3·12.12절 — 결과가 핸들 캐시 상태에 기대지 않는다).

### 19.8 결정

| 번호 | 결정(권장안) | 대안과 버린 이유 |
|---|---|---|
| STD26 | dirty는 기록부가 켠다(UE `Modify`). Transaction마다 패키지 (wasDirty, saves)를 남기고 적용 전에 fence 규칙으로 계산, 적용 뒤 실패·기록 없는 패키지는 dirty. 추적은 `PackageDirtyTracker`, fence는 `EditorPackageSet`의 저장 수 | 관찰자가 dirty를 켠다 — 끊기 기록(origin Undo 통지)·구조 단계(기준 객체 없는 통지)를 놓치고 관찰자 순서에 기댄다. 15.5절 임시 규칙 — 저장한 상태로 undo해도 dirty가 남는다 |
| STD27 | 패키지를 닫거나 다시 열면 그 Registry의 기록부 전체를 비운다. 다시 열기는 참조하는 열린 패키지까지 닫고 연다. 직접 닫기도 guard로 같은 규칙을 탄다 | 그 패키지를 건드린 Transaction만 지운다 — 구조 단계가 다른 패키지 객체의 hold·handle을 함께 쥔다. 제자리 다시 읽기 — handle·hold 재배선이 크다(나중) |
| STD28 | 에셋 문서는 기록부 하나를 공유하고 장벽을 자동으로 걸지 않는다. revision은 패키지 목록으로 거른다 | 문서마다 기록부 — Registry 하나에 관찰자 목록 하나다(15.2절). 열 때 장벽 — 다른 편집기 작업의 undo가 막힌다 |
| STD29 | 저장은 열린 Transaction·끌기 중이면 `Busy`. 닫기는 앞검사를 모두 끝낸 뒤 바꾸고, dirty면 `discard` 인자를 요구한다. 끌기 취소는 셸이 명령 계층에 시킨다 | 저장이 끌기를 Commit한다 — 놓지 않은 값이 확정된다. 문서 기반이 명령 계층을 부른다 — 계층이 거꾸로이고 명령 인스턴스가 여럿일 수 있다 |
| STD30 | 외부 변경은 저장 때 검사와 명시 대조(창 활성화·저장 앞)로 본다. 디렉터리 감시는 나중 | 지금 감시 — 에셋 서비스와 감시 소유가 겹친다 |
| STD31 | 자동 저장은 같은 id 사본을 `Saved/Autosaves`에 쓰고 복구 표 `.json`으로 복구한다. 주기 판정은 주입 시계의 명시 Tick이다. 복구는 원래 파일을 두고 사본 내용으로 dirty 상태로 연다 | UE처럼 사본을 원래 파일 위에 복사 — 확인 전에 원래 파일이 사라져 "버리기"가 뜻이 없다. journal(편집 재생) — 기록은 메모리 전용이다(STD20) |

### 19.9 다른 모듈에 요청

**AssetDatabase `EditorPackageSet`**
1. `EditorPackageInfo::saves` — `Save` 성공마다 1 오른다. `Relocate`는 파일을 옮길 뿐 내용을 다시 쓰지 않고, `FixDuplicateId`·`Duplicate`는 원래 패키지를 닫거나 바꾸지 않으므로 올리지 않는다. `WriteCopy`도 올리지 않는다.
2. `SetDirty(id, bool)` — 세대를 올린다. unsaved 패키지에 거짓은 무시한다(늘 dirty). 오류: 열리지 않음 `NotFound`.
3. `FindByPackage(ObjectHandle package) → const EditorPackageInfo*` — handle 표(HashMap).
4. 닫기 guard `EditorPackageCloseGuard`(`CheckClose`·`OnClosed`)와 `SetCloseGuard` — 공개 `Close`·`CloseOpened`가 닫기 전에 묻고 닫은 뒤 알린다(19.5절 — 한 호출 안의 되돌리기 닫기는 묻지 않는다).
5. `CheckFile(id) → Result<EditorFileCheck{Same, Modified, Missing, NotSaved}>`, `MarkMissing(id)`, `EditorPackageInfo::missing`(19.6절 — unsaved가 아니라 표지, `SetDirty` 거짓 무시).
6. `WriteCopy(id, absolutePath, EditorCopyFields* fields, warnings, failure)` — 같은 id 사본을 absolutePath에 쓴다(ST4e4a).
   - 쓰기는 저장과 같은 길이다: 임시 파일 `<사본>.<guid>.tmp` → `WritePackage`(같은 옵션 — bulk source는 패키지 저장소, override 집합, Tags·Build 의존 hook, ImportRecord) → 재검증(`VerifyPackageFile`·`ReadPackageForEdit`) → 교체. 부모 디렉터리는 만든다. 같은 디렉터리의 고아 임시 파일을 지운다(저장과 같은 경고).
   - 세대·dirty·saves·정보(지문·파일 이름)·저장소 연결·색인·캐시는 그대로다(교체 뒤 할 일이 없다 — 실패하지 않는다). 잠금을 받지 않는다(Content 밖이고 색인을 바꾸지 않는다).
   - `fields`(`EditorCopyFields` — `AssetDatabase/EditorCopyFields.h`)가 있으면 hook·직렬화 전에 `Write(registry, access, asset)`로 대표 에셋에 저장 필드를 쓰고, 직렬화 뒤(성공·실패, `Write` 실패 포함) `Restore`로 되돌린다. `Write`는 기록·통지·dirty를 만들지 않고(ResolveForWrite·Registry 참조 API — `WriteSaveFields`와 같은 규칙) `Restore`가 실패하지 않도록 이전 값을 쥐어 둔다. hook(Tags·Build 의존)은 쓴 필드를 본다.
   - 오류(failure 진단 — 앞에서 걸리면 아무것도 쓰지 않는다): Initialize 전·hook 표 없음·빈 경로·Content(어느 마운트든) 아래 경로 `InvalidPath` / `InvalidArgument`(색인·열기에 섞이지 않게 — byte 비교), Create 초기화 안 `Busy`, 열리지 않음 `NotFound`, 읽기 전용 `NewerVersion` / `Unsupported`, 미해결 import `MissingDependency` / `InvalidArgument`, 원래 파일이 열 때와 다른데(사라짐·바뀜·`missing`) 읽지 않은 bulk가 있음 `LostBulk` / `StaleHandle`(19.6절과 같은 결정적 규칙 — 읽지 않은 bulk가 있을 때만 대조한다), `fields`·hook·`WritePackage`·IO·재검증의 오류(저장과 같다 — 임시 파일을 지운다), 할당 실패.
7. `OpenFromCopy(id, copyPath, logicalPath, const PackageFingerprint* original, warnings, failure) → Result<ObjectHandle>` — 사본 파일 내용으로 id 패키지를 연다(ST4e4a).
   - 원래 파일 상태 대조(복구 1단계 — `StaleAutosave`): original은 자동 저장 때의 원래 파일 지문이다(null = 그때 새 패키지). 색인에 id가 있고 그 파일 지문이 *original과 같으면 그 파일에 이어 연다. original이 null이고 색인에 id가 없으면 새 패키지로 연다. 그 밖(지문 다름·원래 파일 없음·헤더 손상·새 패키지가 그 뒤 저장됨)은 `StaleAutosave` / `StaleHandle`다.
   - 열기는 `Open`과 같은 길이다(의존 닫힘·한 트랜잭션·경고·원본 재구성 hook). 루트만 색인 파일 대신 copyPath를 읽고, 공개 전에 루트 저장소의 bulk를 모두 메모리로 읽어 사본 파일에서 뗀다(`Detach` — 복구 뒤 사본을 지워도 된다). 사본 헤더 id가 id와 다르면 `ExternalModification` / `StaleHandle`(열기 규칙과 같다).
   - 정보: 파일 이름·마운트·지문은 원래 파일(새 패키지는 unsaved — logicalPath, 마운트는 그 경로의 것), 읽기 전용·미해결 import·ImportRecord는 사본에서, dirty(세대 1 오름)다. 원래 파일은 바꾸지 않는다.
   - 오류(failure 진단): Initialize 전 `InvalidArgument`, Create 초기화 안 `Busy`, 이미 열림 `AlreadyExists`(진단 None — 복구는 먼저 닫는다), 색인 같은 id 둘 `DuplicateAssetId` / `AlreadyExists`, 위 `StaleAutosave`, 새 패키지 경로를 색인·열린 패키지가 점유 `DuplicatePath` / `AlreadyExists`, 원래 파일 열기·지문 읽기의 IO 실패(진단 None — 판정하지 않는다), 사본 열기 실패(없음 `MissingFile` / `NotFound`), 열기·Prepare·인스턴스·hook의 오류(`Open`과 같다), `Detach`의 오류, 할당 실패. 실패하면 아무것도 열리지 않는다.
8. `EditorSaveOptions::overwriteExternal`.
9. `Referencers(id, Array<AssetId>& out)` — id 패키지로 강한 참조를 가진 다른 열린 패키지(직접 — id 순, 중복 없음, 저장하지 않은 편집 포함 — `SyncReferences` 뒤). 열리지 않은 id는 빈 목록이다. 오류: `SyncReferences`의 오류, 할당 실패(out은 비운다). Reload의 닫을 집합(19.5절).
10. `UnstageBulk(id, ref) → Result<void>` — 저장하지 않은 bulk를 저장소에서 뗀다(ST4e5b — 레벨 사본 모드가 본문을 사본에만 쓰고 뗀다). 오류: 열리지 않음·파일 entry·없는 ref `NotFound`. 받침: AssetRuntime `FilePackageBulkStore::RemoveUnsaved(ref)`(저장하지 않은 slot만 — 파일 entry `NotFound`).

**LevelAssetsEditor(이 세션)**: `SaveLevel`의 사본 모드는 별도 함수 `SaveLevelCopy`다(개정 13 — 옵션 구조체 대신: 공용 인코딩 단계 뒤 6의 필드 콜백, 본문 bulk는 10으로 뗀다 — 19.5절 ST4e5b).

**15장**: 15.5절 dirty 임시 규칙, 15.6 (d) 행, 15.12절 `SetRewriteHandler`를 19.3절로 고친다.

요청은 작은 API라 이 세션이 구현하고 에셋 세션에 알린다(AssetSystem 문서 7.1절 해당 항목을 먼저 고친다).

### 19.10 시험·단계

| 단계 | 내용 | 완료 기준(EditorTests·AssetDatabase 시험, 창·장치 없이) |
|---|---|---|
| ST4e1 | `PackageDirtyTracker`, 기록부 패키지 기록·dirty 표시·적용 3단계·빈 Transaction 되돌림, `VisitPackageAnchors`·`MarkPackages`, `TransactionEvent::packages`·`ConcernsPackages`, 임시 규칙 삭제, 요청 1–3 | 시험 추적기로: 편집 → undo 깨끗, 편집 → 저장 → undo dirty → redo 깨끗, 묶음의 여러 패키지, 지울 때 끊긴 참조 owner의 패키지 dirty·undo 깨끗, 여러 Level Actor 삭제의 패키지 여럿, 일부 되쓰기 실패 → dirty, 끌기 취소·빈 End 뒤 깨끗, 기록 없는 편집 dirty, 선택 단계는 기록 없음, 추적기 없음. `saves`·`SetDirty`(unsaved)·`FindByPackage` |
| ST4e2a | `AssetEditing`·`AssetDocument`, override 기록, 저장(앞검사·fence), 문서 닫기(`DetachSelection`·빈 Transaction 빼기), 패키지 닫기·guard(요청 4) | 실제 집합과 시험 에셋으로: 명령 편집 → dirty → 저장 → 깨끗 → undo → dirty, 끌기 중 저장·닫기 Busy, 닫기 뒤 undo 없음, 직접 `set.Close` 뒤 기록부·문서 정리, 열린 Transaction이면 아무것도 닫지 않음, 뗀 선택 단계, 에셋 문서 사이 revision 격리, 같은 패키지 문서 하나, 레벨 패키지 거부, 읽기 전용 거부, override 기록 |
| ST4e2b1 | Reload(참조자 함께), `CancelDocumentDrags`, `Referencers`(요청 9), ST4e2a 리뷰 반영 | 참조받는 패키지 Reload(참조자 함께 닫고 다시 엶 — 새 handle, 참조 다시 이음), dirty면 discard 필요(related = 첫 dirty), 새 패키지 Reload 거부, 끌기 취소 뒤 닫기, hook 안 끌기 취소 Busy, `Referencers` 양성·음성, 18장 미룬 시험 중 공유 Registry Busy·문서 닫기와 끌기 |
| ST4e2b2 | 18장이 미룬 나머지 ST4e2 시험, `SelectionSet::WouldChange`(18.4절) | 부분 실패 `Failed`(대상 하나의 String 필드만 실패 allocator — 쓰인 대상 1·실패 1, undo가 쓰인 것만 되돌림), 경로 모양(배열 원소, 범위 밖 원소는 코어 `PathCheckWrite`가 원소 존재를 쓸 때만 알므로 `Failed`(쓴 것 0·실패 1, 빈 범위라 기록 없음), 단일 값 Optional 넣기·비우기, InstancedStruct 멤버 쓰기·노출 없는 멤버 `NotEditable`), 파생 다중 대상(공통 필드 둘 다 쓰임, 파생 필드는 기반 대상 색인으로 `UnknownField`), WrongThread(다른 스레드의 `SetProperty`·`Select`·`Undo` — 아무것도 바뀌지 않음), 선택 무변경 통지(바뀌지 않는 `Select`는 Transaction 통지 없음). fixture `CommandProbeComponent`에 `label`·`values`·`maybe`·`payload`, 파생 `CommandProbeExtraComponent`(`extra`). staged external `ReadOnly` 음성은 미룬다: 객체 밖 필드는 host(Sparks 런타임)가 등록하므로 C++ fixture로 만들 수 없고, 스크립트 component 필드가 편집 명령에 닿는 EI 단계(스크립트 필드 편집)에서 실제 host로 시험한다 |
| ST4e3 | `CheckFile`·`MarkMissing`·`overwriteExternal`(요청 5·8) | 밖에서 바꾼 뒤 `Modified`, 지운 뒤 `Missing`, 새 패키지 `NotSaved`, Reload 뒤 새 값, 덮어쓰기 |
| ST4e4a | `EditorPackageSet::WriteCopy`·`OpenFromCopy`(요청 6·7), `EditorCopyFields`, 진단 `StaleAutosave` | 사본 뒤 세대·dirty·saves·지문·원래 파일 불변·사본 재검증, 필드 콜백이 사본에만 들어가고 집합 값은 되돌림(실패한 `Write`도 `Restore`), Content 아래 경로 거부, 읽기 전용·미해결·`LostBulk` 거부, 실패 시 사본·임시 파일 없음. 사본으로 열기: 내용 = 사본·dirty·파일 이름·지문 = 원래, 사본 지운 뒤 저장(bulk 뗌), 원래 파일 바뀜·지워짐 `StaleAutosave`, 새 패키지 복구(unsaved — 저장이 파일을 만든다), 새 패키지가 그 뒤 저장됨 `StaleAutosave`, 이미 열림·사본 없음·경로 점유 |
| ST4e4b | `AutosaveService` 쓰기·주기·미룸, 복구 표 쓰기·지우기 | 시각을 넘겨 사본 생성, 사본 뒤 다음 주기에 다시 쓰지 않음, 조작·끌기·Transaction 중 미룸, 저장·버리고 닫기 뒤 사본·항목 삭제, 표 왕복(임시 → 교체), 정상 종료 `restoreEnabled: false`, 실패 `LastFailure`·다음 주기 재시도 |
| ST4e4c | 복구(`LoadRestoreTable`·`Restore`) | 표 읽기(`restoreEnabled` 거짓이면 항목 없음), 고른 항목 복구 뒤 항목·사본 삭제, 낡은 사본 `StaleAutosave`·실패 항목 유지, 버리기 항목만 삭제, 열린 패키지 닫고 복구 |
| ST4e5 | World 문서 레벨 패키지 연결: `PackageOf`(Level), 저장·닫기, `SaveLevel` 사본 모드, 08장 SP-AS2 상태 갱신 | Spawn → 레벨 dirty → 저장 → 다시 열면 같다 → undo dirty, 안전 지점 밖 저장 Busy, 사본 모드가 집합 정보를 바꾸지 않음 |

18장이 미룬 시험도 넣는다: 부분 실패 `Failed`·경로 모양·파생 다중 대상·WrongThread·staged external ReadOnly 음성(ST4e2b2)·공유 Registry Busy(ST4e2b1)·문서 닫기와 끌기(ST4e2b1)·선택 무변경 통지(ST4e2b2), `Contains` 하위 객체 범위·`TouchesObjects` 계약(ST4e1), 구조 진입 hook 안 선택 거부·[Spawn, Select] undo 중 Spawn 실패·묶음 안 Actor 삭제 뒤 Component 실패(ST4e5).

### 19.11 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 21 | 2027-01-02 | 19.7절: 쓸 것이 없으면 자동 저장을 알리지 않는다 |
| 20 | 2027-01-01 | 19.4절: 문서 닫기 통지 안에서 구독을 풀 수 있다(더하기와 소멸은 그대로 `Fatal`). 닫히는 창의 내용이 다른 에셋의 문서도 보고 있으면(글꼴 창의 Page Details) 그 통지 안에서 구독을 풀어야 한다. 푼 구독자는 남은 통지도 받지 않는다 |
| 19 | 2026-12-31 | 19.5절: 임포트·복제·만들기가 잠깐 연 패키지를 닫으며 모든 창의 실행 취소 기록을 지우던 결함을 고침(`DiscardOpened`, 범위 객체 `OpenedPackages`), 임포트가 열린 에셋을 고치면 `OnContentReplaced`로 알림 |
| 18 | 2026-12-29 | 19.5절: 끊긴 참조 때문에 거부된 저장은 60장의 물음을 거쳐 승인한 대상만 버리고 저장한다 |
| 17 | 2026-12-25 | `TransactionHistory::FindPackageState`(19.3절): 객체가 든 패키지의 dirty·`unsaved`·`saves` 조회. 지형 grass map의 저장 여부가 쓴다(Terrain TND34) |
| 16 | 2026-12-14 | 38장 STD205: 설정 struct 이름 `LoadingSavingSettings`·파일 `LoadingSavingSettings.h`(19.7절) |
| 15 | 2026-12-08 | ST4e5b 리뷰 반영(19.7절): 자동 저장 쓰기 후보를 먼저 떠 두고 다시 찾음, 사본 쓰기의 의존 패키지 열기 허용·닫기만 Fatal. ST4e5c: 18장이 미룬 시험 셋 — 구조 진입 hook(편집 World는 Actor 게임 hook을 부르지 않아 Component `OnRegister`) 안 선택 거부, [Spawn, Select] undo의 쓴 뒤 실패(Borrow는 적용 전 검사가 막아 실패 allocator로 만든다 — 명령 `Undo`·`Redo`가 쓴 뒤 실패를 Success로 돌려주던 빈틈을 Failed로 고침), 묶음 안 Actor 삭제 뒤 Component 삭제 실패 |
| 14 | 2026-12-08 | ST4e4c 리뷰 반영(19.7절): 다시 열기는 연 항목을 모두 닫고 묶음 안 의존 순서로(사슬·이미 해석한 머리), `ForgetPackage`는 이어받은 항목을 지우지 않음, 표 항목 `pending`(고르지 않은 항목은 정상 종료 뒤에도 남음), 같은 사본 경로·제어 문자 거부, `Discard`가 남은 수를 돌려줌, 고아 사본이 남는 경우 명시, 표 모양 예의 사본 이름 |
| 13 | 2026-12-08 | ST4e5 구현 세부(19.5절): a 추적(`TrackLevels`·outer를 따른 `PackageOf`)·`WorldDocument::SaveLevel`, b `SaveLevelCopy`·`UnstageBulk`(요청 10)·World 문서 자동 저장 참여자, c 미룬 시험 |
| 12 | 2026-12-08 | ST4e4b 리뷰 반영(19.7절): 사본 이름에 id, 다시 쓰지 않는 조건에 handle·사본 경로, 참여자 없는 레벨 제외, 이어받은 항목은 결정 전 덮지 않음, `Start`의 표 파일 확인, 항목 변경 즉시 표 표시, 사본 지우기 실패 시 항목 유지, 순회 중 집합 변경 Fatal, missing 패키지는 새 패키지로 복구. ST4e4c 구현 세부(19.7절): `LoadRestoreTable` 검증 규칙·상한·정상 종료 표 정리, `Restore` 순서·다시 열기 단계, 열린 패키지는 셸이 먼저 닫음(`AlreadyExists`), 성공 항목은 지우지 않고 열린 패키지의 자동 저장 항목이 됨, `Discard`, 이어받은 항목과 새 사본의 관계 |
| 11 | 2026-12-08 | ST4e4a 리뷰 반영(19.7절 한계와 전제: missing 동안 사본은 늘 stale, 복구 의존 순서·순환 한계, Content 밖 byte 비교 전제, 새 패키지 사본 경로 상한, `Duplicate` LostBulk, 저장 byte CRC 틀림은 raw 재부호화). ST4e4b 구현 세부(19.7절): 파일·생성·참여자(`AutosaveParticipant` — `AssetEditing`·World 문서), 대상 고르기·사본 경로·항목, `Tick` 4단계(정리 → 꺼짐·마감 → 미룸 → 쓰기), `ForgetPackage`, 표 JSON 모양·원자 교체, `Shutdown`, 오류 규칙 |
| 10 | 2026-12-08 | ST4e4를 a(`WriteCopy`·`OpenFromCopy`)·b(`AutosaveService` 쓰기·복구 표)·c(복구)로 나눔. 19.9절 6·7 상세: 사본 쓰기는 저장과 같은 쓰기·재검증 길이고 교체 뒤 일이 없다, `EditorCopyFields`(`Write`·실패 없는 `Restore`), Content 아래 경로 거부, 읽지 않은 bulk의 `LostBulk` 규칙. 원래 파일 대조(`StaleAutosave`)는 `OpenFromCopy`가 한다(복구 1단계를 집합으로 — 대조와 열기 사이 경쟁 없음), 루트 저장소는 공개 전에 사본에서 뗀다 |
| 9 | 2026-12-08 | ST4e3 리뷰 반영(권장 3·참고 3, 19.6절): 대상이 `Same`이 아닌 저장의 읽지 않은 bulk는 캐시와 관계없이 `LostBulk`(새 진단 — AssetSystem 4.6절), `missing` 저장은 지워진 부모 디렉터리를 다시 만든다, `missing` 패키지 경로도 점유, `DetachUnder`는 `missing`을 건너뛴다 |
| 8 | 2026-12-08 | ST4e2b2 리뷰 반영: End 확정·Cancel 보존 경로에서도 `DropNoEffect`(19.5절), 18장 개정 11. ST4e3 설계(19.6절): `CheckFile`의 판정·오류(저장 판정과 같은 내부 함수, 깨진 헤더는 `Modified`, IO 실패는 오류), `MarkMissing`은 unsaved가 아니라 `missing` 표지(새 패키지 저장 경로가 색인의 같은 경로 행을 거부 — 같은 이름으로 다시 쓴다), `missing`은 늘 dirty·Reload 거부, `overwriteExternal`은 판정만 건너뛰고 IO 실패는 그대로 |
| 7 | 2026-12-08 | ST4e2b2 행: 미룬 시험의 장면(부분 실패는 실패 allocator를 쓰는 String 필드, 경로 모양·파생 다중 대상 fixture), 선택 무변경은 `SelectionSet::WouldChange`(18장 개정 10), staged external `ReadOnly` 음성은 host 등록이 필요해 EI 단계로 미룸 |
| 6 | 2026-12-08 | ST4e2b1 리뷰 반영(권장 2·참고 3): `CancelDocumentDrags`가 바꾸기 전에 모든 끌기의 stepping과 그 문서 기록부 명령 진입 검사를 보고, 회차마다 다시 찾아 포인터로 지운다. `End` 버리기·`Cancel`이 되살린 효과 없는 기록도 뺀다(`DropNoEffect`). Reload의 discard 판별은 `dirty || unsaved`. Reload 부분 닫기 실패는 한계로 적었다(순환 참조 때문에 참조자 먼저 순서를 늘 정할 수 없다) |
| 5 | 2026-12-08 | ST4e2b를 b1·b2로 나눔. ST4e2a 리뷰 반영: 효과 없는 기록을 뺄 때 패키지 기록 넘기기, 효과 없는 열린 Transaction은 End가 버림, 읽기 전용 동적 조회, 문서 닫기 통지 안 재진입(문서·패키지 연산 `Busy`, 구독 바꾸기·소멸 `Fatal`), 소멸자 떼기 실패 `Fatal`. ST4e2b 설계: `Reload`의 닫을 집합(요청 9 `Referencers`)·새 패키지 처리·`CloseOpened`로 함께 닫기·다시 열기 실패 규칙, `CancelDocumentDrags` 모양 |
| 4 | 2026-12-08 | ST4e2를 a(문서·저장·닫기·guard)·b(Reload·끌기 취소·미룬 시험)로 나눔. 닫기 guard는 공개 `Close`·`CloseOpened`만(한 호출 안 되돌리기 닫기 제외, `Relocate`는 닫지 않음), `OnClosed`는 늘 Reset(Registry `Discard`는 남은 RootRef와 관계없이 되므로 Reset은 닫은 뒤). `DetachSelection`은 `StructuralStep` 가상(`DetachSelection`·`HasEffect`), 열린 Transaction이 있으면 떼기만. `CheckIdle`·`OpenDrags`. `AssetEditing` 생성 인자와 모듈 의존. ST4e2a 시험 장면: 시험 에셋 `EditableAsset`(Edit 필드 `level` — AssetTestFixtures), EditorTests가 AssetTestFixtures와 `AssetTestSupport.cpp`(AssetRuntime 시험 묶음)를 쓴다 |
| 3 | 2026-12-08 | ST4e1 구현 반영: `AppendPackageAnchors` → 할당 없는 `VisitPackageAnchors`(구조 단계 확보 없음), 기록 없는 구조 경로의 `MarkPackages`·`MarkStepPackages`, fence 단계부터 `Busy`·쓰기 전 실패 되돌림, 확정 기록 없는 `Cancel`도 빈 Transaction 되돌림, `saves`는 Save만(요청 1). 구현 리뷰(권장 6·참고 6): 기록 밖 변경 표지·incomplete 적용 dirty, 구조 단계 성공 경로의 기록 없는 기준 객체, 기록 밖 삭제의 부착 이웃·승격 표시, 추적기 콜백 깊이 Busy, 끊기 기록 순서 문구 |
| 2 | 2026-12-08 | 교차 검증 반영(19.12절): dirty는 기록부가 켠다, 끊기 기록·구조 앵커 목록, 적용 3단계·빈 Transaction 되돌림, revision 패키지 거르기, 닫기 guard·참조자 Reload, 앞검사 뒤 바꾸기, 레벨 사본 모드 필드 콜백, 복구는 사본 내용으로 열기, 낡은 사본 대조·실패 항목 유지 |
| 1 | 2026-12-08 | 초안: STD26–STD31, 단계 ST4e1–ST4e5 |

### 19.12 교차 검증 반영(개정 2)

리뷰어 1명, 필수 5·권장 7·참고 8.

- **필수**
  1. 지울 때 참조를 끊은 owner의 패키지가 dirty도 기록도 남지 않았다(끊기는 origin Undo 통지, 지금은 `RewriteHandler`가 표시) → 끊기 기록도 패키지 기록·표시 지점(19.3절).
  2. 구조 단계는 World를 바꾼 뒤 기록하고, 패키지가 여럿일 수 있다 → 불변 "dirty는 기록부만 켠다", `AppendPackageAnchors` 목록, `ReserveStructural` 확보와 실패 시 보수적 dirty.
  3. `TransactionEvent`에 기준 객체가 없어 관찰자가 구조 변경 dirty를 표시할 수 없고, 공유 기록부의 모든 문서 revision이 오른다 → dirty는 기록부가(UE `Modify` — Obj.cpp 1655–1676행), 이벤트에 패키지 목록과 `ConcernsPackages`.
  4. 참조받는 패키지는 닫기·다시 열기·복구가 막히고, 집합을 직접 닫는 경로가 기록부를 우회한다 → 닫기 guard, 참조자까지 닫고 다시 여는 Reload.
  5. 레벨 사본 모드가 `WriteSaveFields`로 세대·저장 필드를 바꾼다 → `WriteCopy`의 필드 콜백(사본 직렬화에만).
- **권장**
  1. 닫기 순서가 원자적이지 않았다 → 앞검사를 모두 끝낸 뒤 Reset·문서 닫기·Close. World 문서 닫기도 같이 적었다.
  2. 끌기 취소·빈 End 뒤 dirty가 남았다 → 빈 Transaction을 버릴 때 `wasDirty`로 되돌린다.
  3. undo 일부 실패 → 적용 3단계(실패 패키지 dirty), `SetDirty`는 `CheckApply` 뒤.
  4. 복구한 패키지를 dirty로 두는 결정이 흐름과 맞지 않았다 → 원래 파일을 두고 사본 내용으로 연다(`OpenFromCopy`, STD31 대안 칸).
  5. 낡은 사본으로 새 파일을 덮거나 실패 항목을 버렸다 → `originalFingerprint` 대조(`StaleAutosave`), 실패 항목 유지.
  6. `MarkMissing`이 요청 목록에 없었고 새 패키지 규칙이 없었다 → 요청 5, `SetDirty`의 unsaved 규칙, `NotSaved`.
  7. 문서 기반이 명령 계층을 불렀다 → 끌기가 남으면 `CloseDocument`가 `Busy`, 셸이 각 `EditCommands`에 취소를 시킨다.
- **참고** — UE 인용 세부(`RF_Transactional`, `bFlip`, 457행 조건, `bAutoSaveMaps`·`bAutoSaveContent`, 조작 지연 조건)를 고쳤다. 패키지 기록 할당 실패는 대상 기록을 빼지 않고 보수적 dirty로. `DetachSelection`은 포인터로 바꾸고 효과 없는 Transaction을 뺀다. 추적기 수명은 소멸자 첫 줄에서 뗀다. 레벨 패키지는 `AssetDocument`로 열지 않는다. 기록 밖 dirty 원인은 한계로 적었다. 자동 저장은 읽기 전용·미해결 import를 미리 빼고 새 패키지 복구를 적었고, `Relocate`·`FixDuplicateId`는 `saves`를 올린다(개정 3에서 철회 — 요청 1).
