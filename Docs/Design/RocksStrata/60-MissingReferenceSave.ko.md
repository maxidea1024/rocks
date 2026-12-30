# Rocks Strata — 60. 끊긴 참조가 있는 에셋의 저장(상세 설계)

개정 3(2026-12-30 — 60.3절의 자리를 디테일 패널의 표시 이름으로 보이게 구현을 맞춤). 개정 2(2026-12-30 — 창이 다른 에셋을 저장하는 길). 개정 1(2026-12-29 — 교차 검증 반영). 대상을 찾지 못한 참조가 남은 에셋을 저장할 때 무엇을 잃는지 보이고 한 번 묻는다. 판정은 [에셋 시스템 7.1절 33](../AssetSystem/07.33-UnresolvedSave.ko.md)이 한다.

## 60. 끊긴 참조가 있는 에셋의 저장

### 60.1 UE와 다른 점

UE 5.8은 hard 참조의 import를 찾지 못하면 Load Errors 로그에 알린다(`LinkerLoad.cpp`). 그 에셋을 저장하면 기본으로 묻지 않고 null로 쓴다(`FileHelpers.cpp`와 `SavePackage2.cpp`에 검사가 없다). 브랜치를 바꿔 잠시 없던 에셋의 참조도 그렇게 사라진다. Rocks는 묻는다. 지금은 묻는 길이 없어 저장이 오류로 끝난다.

### 60.2 결정

| 번호 | 결정 |
|---|---|
| STD430 | 저장을 먼저 시도하고, 끊긴 참조 때문에 거부된 에셋만 모아 묻는다. 저장 직전 hook이 참조 목록을 다시 만들 수 있어(머티리얼, SoundGraph) 미리 검사하면 묻지 않아도 될 것을 묻는다. 거부된 에셋은 파일이 그대로다. 먼저 저장하는 에셋(`PendingSaves`)은 이미 저장됐을 수 있다 |
| STD431 | 여럿을 저장할 때는 거부된 것을 두고 나머지를 먼저 저장한 뒤 한 번에 묻는다. 다른 오류는 지금처럼 그 자리에서 멈추고 오류를 보인다(그때는 묻지 않는다) |
| STD432 | 취소하면 그 에셋은 저장하지 않고 dirty로 남는다. 저장에 이어질 일(창 닫기, 끝내기, 프로젝트 바꾸기)도 하지 않는다 |
| STD433 | 자동 저장은 묻지 않는다. 에셋은 전처럼 건너뛰고 레벨은 저장한다 |
| STD434 | 레벨과 프리팹은 묻지 않는다. id를 잃지 않기 때문이다. 레벨 저장 뒤 없는 대상이 있으면 알림을 띄운다(하나일 때와 여럿일 때의 문구가 따로 있다): `Level saved. {Count} referenced assets could not be found; save the level again after they return.` |

### 60.3 물음

제목은 `Missing References`다.

- 본문: `These assets refer to other assets that could not be found. Saving now removes those references.`
- 목록: 에셋 경로를 머리 행으로 두고, 그 아래에 자리(`Slots[2].Default Bus`), 대상 타입, 대상 id를 적는다. 자리의 이름은 디테일 패널의 표시 이름이고, 순번과 map의 키는 그대로다. 표시 이름으로 풀 수 없으면 코드 경로를 그대로 적는다. 자리가 없는 기록이나 객체가 사라진 자리는 자리를 비운다. 길면 스크롤한다.
- `Remove and Save`: 보인 대상을 `approvedDrops`로 넘겨 다시 저장한다.
- `Cancel`: 기본 단추다. Esc와 창 닫기도 같다.

비운 채로 저장할 수 없는 칸(Required)이 든 에셋은 그 줄의 대상 id 자리에 `Must be assigned before saving`을 적고 저장 대상에서 뺀다. 모든 에셋이 그러면 `Remove and Save`를 끈다. 일부만 그러면 나머지를 저장하고, 이어질 일은 하지 않는다.

- 목록은 거부된 에셋과 그 `PendingSaves` 모두의 남은 참조다.
- 다시 저장할 때 보이지 않은 손실이 생겼으면 저장이 다시 거부되고, 새 목록으로 다시 묻는다.
- 묻는 동안 다시 저장을 부르면 새 물음을 열지 않는다. 답이 오기 전에 닫힌 에셋은 건너뛴다.

### 60.4 자리

| 길 | 동작 |
|---|---|
| 에셋 창의 Save | 거부되면 묻는다. 답 뒤에는 `SaveNow`로 이어 간다(`confirmSave`를 다시 거치지 않는다) |
| 창이 다른 에셋을 저장(`AssetEditorWindow::SaveAsset`) | 거부되면 그 창 위에서 묻고 거짓을 돌려준다. 부른 쪽이 이어 할 일은 멈춘다. 답 뒤의 저장이 다시 거부되거나 실패해도 그 창 위에 보인다. 그 사이 창이 닫혔으면 에셋 창의 Save와 같다 |
| Save Content(끝내기, 프로젝트 바꾸기) | 고른 것을 저장한 뒤 묻는다. 답 뒤에 이어질 일을 한다 |
| Asset Browser의 폴더 저장 | 에셋과 레벨을 모두 저장한 뒤 묻는다. 레벨 저장이 실패하면 그 오류만 보이고, 막힌 에셋은 로그에 남긴다. 이어질 일이 없어 `SaveUnder`의 동기 반환은 그대로다 |

- 물어도 되는 거부인지는 `IsRefusal`이 정한다. 진단이 `MissingDependency`이고, 오류가 `InvalidArgument`이고, `failure.asset`에 `FirstUnresolved`가 있을 때다. 진단 코드만 보지 않는 까닭은 Required 대상이 없는 프리팹도 같은 코드로 실패하기 때문이다.
- `ShellSaveContent::IsPrompting`에 이 창을 넣는다. `ShellExitPrompts`가 그것을 본다. 넣지 않으면 묻는 동안 다시 닫기를 눌렀을 때 물음 사슬이 하나 더 시작된다.
- `ShellSaveContent`는 창이 닫힐 때 `rows_`를 비운다. 이어 갈 id와 이름은 따로 복사해 둔다.

### 60.5 구현

- `ShellMissingReferences`(새 클래스): `Ask(from, refused, save, cancel)`이 목록을 모아 `from`이 붙은 창 위에 묻는다. `save`는 `MissingReferencesAnswer`를 받는다: 다시 저장할 에셋(`assets`), 버릴 대상(`drops`), Required 때문에 빠진 에셋이 없는지(`isComplete`). `isComplete`가 거짓이면 이어질 일을 하지 않는다. 창은 하나다.
- `ReferenceLocationText`(`ShellReferenceLocation.h`): 코드 경로를 표시 이름의 `Text`로 바꾼다. 상속한 필드는 선언한 타입의 이름을 쓴다.
- `ShellAssetEditing::Save`가 저장 옵션을 받는다. `AssetEditing::Save`는 `approvedDrops`를 먼저 저장하는 패키지에도 넘긴다. 승인은 패키지마다라 다른 패키지에 영향이 없다.
- `ShellSaveContent::SaveSelected`는 거부된 에셋을 따로 돌려준다.
- 다시 저장하면 저장 직전 hook이 한 번 더 돈다. SoundGraphPatch의 낡은 그래프 알림이 두 번 뜨지 않게, hook은 `AssetPreSaveArgs::approvedDrops`로 이 저장이 거부될지를 미리 보고 거부될 때는 알리지 않는다.

### 60.6 시험

- 하나 저장: 거부 → 물음 → `Remove and Save`로 저장되고 dirty가 지워진다. 취소하면 파일이 그대로이고 dirty다.
- 참조를 고친 뒤 저장하면 묻지 않는다. 저장한 것을 undo하고 다시 저장하면 묻는다.
- 셋 가운데 하나가 막힘: 둘은 저장되고 한 번 묻는다. 둘이 막혀도 물음은 하나이고 목록에 둘 다 있다.
- 다른 오류가 섞이면 오류만 보인다. 없는 base 프리팹은 묻지 않고 오류를 보인다.
- 끝내기에서 취소하면 창이 닫히지 않는다. 묻는 동안 다시 닫기를 눌러도 물음이 하나다.
- 먼저 저장할 에셋이 막은 경우의 목록과 다시 저장. 묻는 동안 새 손실이 생기면 다시 묻는다.
- Required 칸만 있는 에셋, 섞인 경우.
- 폴더 저장: 레벨이 저장되고 막힌 에셋을 묻는다.
- 레벨 저장 뒤 알림.
- 화면: 긴 경로와 긴 목록이 잘리지 않는지 self-test 캡처 `MissingReferences.ppm`으로 본다.
