# 22. 그래프 창 세부(AG9b)

[목차](README.ko.md)

21장의 AG9b를 구현하는 방법이다. 무엇을 보이고 어떻게 조작하는지는 21장이 정하고, 이 장은 나누는 단계와 클래스, 순서의 규칙을 정한다.

## 22.1 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| AG9b1 | 에셋 종류, 새로 만들기, 저장 전 hook, 창의 뼈대: 그래프, 이동 줄, Details, Find Results, 명령과 툴바 | 만들고, 노드를 놓아 잇고, 하위 그래프를 오가고, 저장하고 다시 연다 |
| AG9b2 | 자동 검사, Messages, Compile, 미리 보기 에셋, 적용한 서명, 닫기와 저장의 물음 | 21.12절의 "검사"와 "저장" 시험 |
| AG9b3 | Members | 묶음 넷의 만들기, 이름, 순서, 지우기, 끌어 놓기와 실행 취소 |
| AG9b4 | Details의 전용 화면(21.10절)과 노드 명령: Open Asset, Add·Remove Pose Pin, Refresh Pins, Add Missing Parameter Pins, Convert to | 명령마다 실행 취소와 다시 실행 뒤 문서가 처음과 같다 |
| AG9b5 | self-test, 화면 확인, 노드 2,000개의 컴파일 시간 | 21.4절에 잰 값을 적는다 |

상태 기계의 화면(GR3–GR6)은 AG9d다. 그때까지 상태와 전이는 보통 상자 노드로 보이고, 만들고 이을 수 있다. 전이와 별칭의 전용 Details는 그 화면과 함께 AG9d에서 만든다. AG9b4가 만드는 전용 화면은 에셋, 파라미터, 이름을 고르는 칸이다.

Viewport와 Preview Parameters 탭은 AG9c가 더한다. AG9b의 배치는 21.3절에서 두 탭을 뺀 것이고, 왼쪽 기둥은 Members가 모두 쓴다. 탭이 늘 때 `layoutVersion`을 올려 옛 배치를 버린다.

## 22.2 클래스

모두 `EditorAnimation/Private/Graph`에 둔다.

| 클래스 | 맡는 일 | 단계 |
|---|---|---|
| `AnimationGraphEditorRegistration` | 셸 등록: 종류, 만들기, 명령 셋, 툴바, 편집기, 저장 전 hook. 노드 등록부(`AnimationGraphEditorNodes`)와 연 창의 목록을 갖는다 | AG9b1 |
| `AnimationGraphEditorNodes` | `AnimationDocumentNodeRegistry`와 노드 색을 에셋 Registry의 `NamePool`로 만든다. 첫 창이나 첫 만들기나 첫 저장이 만든다 | AG9b1 |
| `AnimationGraphWindow` | 창 하나: 독 영역, 캔버스, 이동 줄, 찾기, Details를 짓고 잇는다 | AG9b1 |
| `AnimationGraphSaving` | 저장 전 hook의 일: 배열을 맞추고 컴파일한다 | AG9b1 |
| `AnimationGraphChecker` | 문서가 바뀌면 다음 프레임에 한 번 배열을 맞추고 컴파일해 진단과 대응표를 낸다 | AG9b2 |
| `AnimationGraphApplying` | `AppliedEditsHold`를 쥔다. Compile, 미리 보기 맞추기, 닫기와 저장의 물음 | AG9b2 |
| `AnimationGraphSignatures` | 열린 창마다 적용한 서명 하나. 등록이 갖고 창과 hook이 함께 쓴다 | AG9b2 |
| `AnimationGraphMessages` | Messages 탭의 목록 | AG9b2 |
| `AnimationGraphMembers…` | Members 탭 | AG9b3 |

## 22.3 새로 만들기와 저장 전 hook(AG9b1)

- **스켈레톤을 먼저 묻는 흐름**은 블렌드의 것과 같다. 고르는 창, 이름 짓기, 실패의 알림을 `SkeletonAssetCreate` 하나로 옮겨 블렌드와 그래프(그리고 ACM10의 컴포지션)가 함께 쓴다. 종류마다 다른 것은 이름, 타입, 객체를 채우는 함수, 실패의 글뿐이다.
- **채우기**는 `FillNewGraphDocument`로 결과 노드를 놓고 스켈레톤을 적는다. 컴파일하지 않는다. 결과에 아무것도 이어지지 않은 그래프는 오류라서(3.4절) `program`은 어차피 비어 있다. 창을 열면 결과 노드에 "The pose input is not connected"가 보인다.
- **hook**의 순서는 배열 맞춤, 컴파일이다. 문서의 오류는 진단으로 나온다. 진단에 오류가 있으면 `program`은 비어 있고, 경고 로그 하나를 남기고 성공을 돌려준다. 로그에는 에셋과 오류의 수, 첫 오류의 글이 있다. 진단에 오류가 없는데 실패하면(할당, registry) 그 실패를 돌려준다.
- hook이 여는 패키지는 열어 둔다. SoundGraph의 hook과 같다. 저장하는 동안 다시 여닫지 않는다.
- 노드 등록부는 문서의 `NamePool`이 바뀌면(다른 프로젝트를 열면) 다시 만든다. 열린 그래프 세션이 등록부를 가리키므로 먼저 `GraphEditing::CloseSessions`로 닫는다. 닫지 못하면 등록부를 부수지 않고 남긴다.

## 22.4 창(AG9b1)

- 가운데 탭은 이동 줄과 캔버스를 세로로 쌓은 것이다. 이동 줄은 `GraphTitleBar`이고 첫 조각은 에셋의 이름이다. 이름이 바뀌면 따라간다.
- 노드를 두 번 누르면 하위 그래프가 있으면 들어가고(`GraphNavigator::Enter`), 없으면 그 노드가 가리키는 에셋을 연다. 둘 다 없으면 아무것도 하지 않는다. UE도 같다. `Shift`를 누르고 새 탭으로 여는 것은 AG9d에서 더한다. 그때까지는 같은 탭에서 들어간다.
- Details는 `GraphDetails`가 고른 노드를 따라간다. 고른 것이 없으면 에셋이다.
- `Ctrl+F`는 Find Results 탭을 앞에 띄우고 검색 칸에 초점을 준다.
- 창을 놓는 순서: 선택 통지, Details, 검사기, 이동 줄, 찾기, 캔버스의 처리기와 모델. Details가 열린 끌기를 닫으며 문서에 쓸 수 있어 먼저 놓는다.

## 22.5 검사와 적용의 순서(AG9b2)

한 프레임에 이 순서로 한다.

1. 부르는 그래프의 상태를 견준다(`StampApplied`). 바뀌었으면 검사를 건다. 그 그래프가 열린 창에서 적용됐으면 `AnimationGraphSignatures`가 이미 새 서명을 갖고 있다.
2. 검사가 걸려 있고 끄는 중이 아니면 배열을 맞추고 컴파일한다. 진단, 대응표, 프로그램의 바이트가 나온다. 에셋의 `program`에 넣는다.
3. 진단이 앞과 다르면 캔버스와 Messages에 준다.
4. 오류가 없고 프로그램의 바이트나 참조 배열이 미리 보기에 있는 것과 다르면 미리 보기를 맞출 것으로 적는다. 오류가 있으면 적은 것을 지운다.
5. 맞출 것이 있으면 `UpdatePreview`를 부른다. 거짓이면 남겨 두고 다음 프레임에 다시 부른다. 2가 문서를 새로 검사했으면 4가 이미 다시 정했으므로, 검사하지 않은 상태가 미리 보기에 가지 않는다.

`program`과 배열은 문서에서 나오는 것이다. 넣어도 패키지의 세대가 바뀌지 않고, 저장하지 않은 표시도 켜지지 않는다.

Compile은 밀린 검사를 먼저 끝내고(`CheckNow`), 오류가 없으면 `Apply(ApplyPreview::Keep)`을 부른 뒤 서명을 다시 읽는다. 맞출 미리 보기가 있으면 5가 이어서 한다. 저장은 셸이 적용한 상태로 옮기므로(`ShellAppliedEdits::Tick`), 창은 저장된 때를 `StampApplied`로 알고 서명을 다시 읽는다.
