# 23. 미리 보기 세부(AG9c)

[목차](README.ko.md)

21.5절의 미리 보기를 구현하는 방법이다. 무엇을 보이고 어떻게 조작하는지는 21.5절이 정하고, 이 장은 나누는 단계와 클래스, 순서의 규칙을 정한다. `AnimationPreview`는 블렌드 편집기(AB8f)와 컴포지션 편집기(ACM10d)도 쓰므로, 그래프만의 것과 나눠 둔다.

상태: 확정(2026-12-28). 독립 설계, 반례, 사실 확인을 거쳤다.

## 23.1 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| AG9c1 | 런타임과 공용 부분: 에셋의 `previewMesh`, 컴포넌트의 편집기용 함수 둘, 메시 고르기, `AnimationPreview` | 창 없이 만든 미리 보기 World에서 캐릭터가 재생되고, 멈추고, 한 프레임씩 가고, 바닥 안에서 돈다 |
| AG9c2 | Viewport 탭, 재생 줄(Playback 메뉴 포함), 창 툴바의 Preview Mesh, viewport의 LOD와 Animation 메뉴, 안내 글, Preview Scene Settings 탭 | 21.5.2절의 조작마다 시험 하나. 메시가 없는 스켈레톤, 오류가 있는 그래프 |
| AG9c3 | Preview Parameters 탭 | 타입마다 값 넣기, 되돌리기, 편집한 뒤 남는 값, 부르는 그래프의 파라미터, 전이 요청 |
| AG9c4 | 뼈대와 소켓 표시. 메시 편집기의 그리기를 공용 모듈로 옮긴다(23.8절) | 두 편집기가 같은 코드로 그린다. 메시 편집기의 시험이 그대로 통과한다 |

AG9c4는 메시 편집기의 파일을 옮기므로 그 세션의 묶음이 트렁크에 들어온 뒤에 한다. AB8f와 ACM10d는 AG9c2까지만 있으면 시작할 수 있다.

## 23.2 클래스

| 클래스 | 자리 | 맡는 일 | 단계 |
|---|---|---|---|
| `AnimationPreview` | `EditorAnimation/Private/Preview` | 장면, viewport, 캐릭터 하나, 프레임의 순서, root motion과 바닥. 무엇을 재생할지, 얼마나 진행할지는 모른다 | AG9c1 |
| `AnimationPreviewClock` | 같음 | 재생, 멈춤, 한 프레임, 빠르기를 이번 프레임의 진행 시간으로 바꾼다. World를 모른다. 그래프 창이 쓴다 | AG9c1 |
| `AnimationPreviewFloor` | 같음 | 바닥을 벗어난 자리를 반대쪽 가장자리로 옮기는 계산. World를 모른다 | AG9c1 |
| `AnimationPreviewMeshes` | 같음 | 스켈레톤의 메시 목록과 고르는 순서 | AG9c1 |
| `AnimationPreviewSpeed` | 같음 | 고른 빠르기(여덟 가지와 Custom)와 그 글 | AG9c2 |
| `AnimationPreviewControl` | 같음 | 재생 줄과 메뉴가 부르는 조작의 인터페이스. 편집기마다 구현한다 | AG9c2 |
| `AnimationPreviewCommands` | 같음 | 재생 명령의 정의와 연결. 편집기의 명령 셋에 넣는다 | AG9c2 |
| `AnimationPreviewMenus` | 같음 | Playback 메뉴, Show 메뉴의 Animation 하위 메뉴, viewport 툴바의 LOD 묶음 | AG9c2 |
| `AnimationPreviewTransport` | 같음 | viewport 아래의 재생 줄 | AG9c2 |
| `AnimationPreviewEvents` | 같음 | 화면에 보일 이벤트의 이름과 남은 시간. World를 모른다 | AG9c2 |
| `AnimationPreviewMeshPicker` | 같음 | 스켈레톤과 색인을 따라 보일 메시를 정하고, 사용자가 고른 것을 기억한다 | AG9c2 |
| `AnimationPreviewMeshBar` | 같음 | 창 툴바의 Preview Mesh와 Apply to Asset | AG9c2 |
| `AnimationPreviewPanel` | 같음 | 장면과 메시 고르기, 끌어 놓기, 이벤트와 안내 글을 묶은 화면. 블렌드 창도 쓴다([애니메이션 블렌드 10.11.1절](../AnimationBlend/10-EditorDetail/10.11-PreviewWindow.ko.md)) | AB8f1 |
| `AnimationGraphPreviewValues` | `EditorAnimation/Private/Graph/Preview` | 사용자가 준 파라미터 값의 주인. 이름 바꾸기를 따라가고 컴포넌트에 줄 목록을 만든다 | AG9c2 |
| `AnimationGraphPreviewMessage` | 같음 | 지금 상태에서 보일 안내 글 하나를 정한다 | AG9c2 |
| `AnimationGraphPreview` | 같음 | 그래프 창의 것: 재생할 에셋, 후처리로 볼지, 진행, 안내 글의 내용 | AG9c2 |
| `AnimationGraphPreviewTree` | 같음 | 보일 파라미터와 부르는 그래프의 묶음을 문서에서 읽는다. 화면을 모른다 | AG9c3 |
| `AnimationGraphPreviewRows` | 같음 | 줄과 칸을 `PropertyGrid`에 공급한다 | AG9c3 |
| `AnimationGraphPreviewParameters` | 같음 | Preview Parameters 탭. 요청할 이름과 유지 시간을 갖는다 | AG9c3 |

## 23.3 런타임에 더하는 것

**`AnimationGraph::previewMesh`.** `AnimationBlend::previewMesh`와 같은 이름, 같은 타입이다: `ROCKS_PROPERTY(EditorOnly) SoftObjectRef<Object>`. 세 에셋을 같은 코드로 읽게 타입을 맞춘다. 쓰는 쪽이 `SkeletalMesh`인지 확인한다. 고치는 화면은 툴바뿐이다. 컴파일러는 읽지 않으므로 바꿔도 프로그램의 바이트와 해시가 같다. 쿠킹한 에셋에는 없다.

**`SkeletalMeshComponent::DebugRestartAnimation(role)`.** 지금은 그래프를 다시 시작하려면 다른 그래프를 넣어야 하는데, 그러면 준 파라미터와 레이어가 사라진다. 편집기용 함수를 더한다(`ROCKS_WITH_EDITOR_DATA`).

- `role`의 그래프를 처음부터 시작한다. 준 파라미터 값과 고른 레이어는 남고, 기다리던 전이 요청과 관성 블렌드의 기억은 버린다. 새 판을 받을 때와 같은 길을 쓴다. 관성 블렌드는 주 그래프만 다룬다. 후처리에는 그 기억이 없다.
- 도는 구간 이벤트는 끝을 낸다. 도는 컴포지션은 그대로다.
- 오류: 그 그래프가 돌지 않거나 컴포넌트의 애니메이션을 껐음 `NotReady`, 이벤트의 처리기나 `AdvanceInEditor`가 낸 알림의 처리기 안 `Busy`, 할당 실패(재생이 멈춘다. 새 판을 받을 때와 같다).

**`SkeletalMeshComponent::DebugReplaceAnimationParameters(values)`.** 준 값의 목록을 통째로 바꾼다(`ROCKS_WITH_EDITOR_DATA`). `SetAnimationParameter`만으로는 준 값 하나를 거둘 수 없다. 기본값을 주는 것으로 대신하면 그 값이 남아, 나중에 기본값을 바꿔도 캐릭터가 따라가지 않는다.

- 목록에 없는 파라미터는 컴포넌트에 적은 시작 값이나 도는 그래프의 기본값으로 돌아간다. 값은 다음 갱신부터 쓴다. 하위 그래프의 값을 되돌리는 데 `AnimationGraphInstance::ResetParameter`를 더해 쓴다.
- 앞서 `SetAnimationParameter`로 준 값은 버린다. 뒤에 준 값은 목록의 값을 덮는다.
- 도는 그래프에 없거나 타입이 다른 값은 경고 없이 기억만 한다. 새 판이 시작할 때 맞는 것이 있으면 첫 갱신 전에 넣는다. 새 판이 기본값으로 한 번 갱신한 뒤 값을 받으면 상태 기계가 다른 상태로 들어간다.
- 이름은 경로다. `PostProcess/`로 시작하는 것은 후처리의 것이다. 목록은 둘을 함께 바꾼다.
- 다른 그래프를 넣으면 다른 값처럼 사라진다. `SetPostProcessGraph`로 후처리를 새로 넣어도 그렇다. 쓰는 쪽은 그래프를 넣은 뒤에 목록을 다시 준다.
- 오류: 빈 이름, 유한하지 않은 수, 같은 이름과 타입이 둘 `InvalidArgument`, World도 메시도 없어 경로를 읽을 수 없음 `NotReady`, 할당 실패. 실패하면 앞의 것이 그대로다.

**바닥.** `EditorPreviewScene`에 `FloorTop()`과 `FloorRadius()`를 더한다. 바닥은 원판이다. 숨겨도 값은 같다.

**모듈.** `EditorAnimation`이 `EditorViewport`, `Mesh`, `World`, `WorldIntegration`을 새로 의존한다.

## 23.4 메시 고르기

`AnimationPreviewMeshes::Find(packages, skeleton, own, allocator)`는 21.5.1절의 순서로 메시를 고르고, 적어 둔 메시를 쓰지 못한 까닭을 함께 준다. `Collect`는 목록에 보일 것을 모두 준다.

- 색인에서 스켈레톤을 참조하는 에셋 가운데 종류가 `SkeletalMesh`인 것을 고른다. 닫힌 메시는 열지 않는다. 열린 메시는 저장하지 않은 스켈레톤을 본다. `UsesAnimationSkeleton`에 `SkeletalMesh`를 읽는 것을 더해 쓴다. 스켈레톤이 없는 그래프는 그 함수를 부르지 않는다. 빈 스켈레톤에는 무엇이든 맞다고 답하기 때문이다.
- 경로 순서는 대소문자를 무시한 이름 순서다. 같은 스켈레톤이면 창을 다시 열어도 같은 메시가 나온다.
- 색인에 없는 메시(저장하기 전의 새 에셋)는 고르지 않는다. 색인이 아직 없으면 `NotReady`이고, 생기면 다시 고른다.
- 적어 둔 메시를 쓸 수 없으면 다음 순서로 넘어가고, 까닭을 창 알림(toast)으로 한 번 보인다. 조용히 바꾸지 않는다. 없어졌으면 "The preview mesh of this asset no longer exists", 스켈레탈 메시가 아니면 "The preview mesh of this asset is not a skeletal mesh", 스켈레톤이 다르면 "The preview mesh of this asset uses another skeleton"이다.
- 스켈레톤이 없는 그래프는 메시도 없다. "Choose a skeleton in the Details panel"을 가운데에 보인다.
- 에셋의 스켈레톤을 바꾸면 다시 고른다. 색인이 바뀌면(메시를 새로 들여옴) 메시가 없을 때만 다시 고른다. 보고 있던 메시가 저절로 바뀌지 않는다.
- 고른 메시를 지우거나 그 메시의 스켈레톤을 바꾸면 다시 고른다.
- UE는 둘째로 스켈레톤에 적어 둔 미리 보기 메시를 본다. Rocks의 스켈레톤에는 그 필드가 없다.

**툴바의 Preview Mesh.** 지금 메시의 이름이 있는 콤보다. 열면 에셋 고르기가 있고 스켈레톤이 같은 메시만 나온다. 고르면 이 창에서만 쓴다. 옆의 "Apply to Asset"은 지금 메시가 `previewMesh`와 다를 때만 켜지고, 실행 취소 한 단계로 적는다. 다른 편집처럼 적용하지 않은 변경이 된다. 프로그램이 같으므로 재생은 이어진다. 읽기 전용 에셋이면 단추가 꺼진다.

Asset Browser에서 메시를 viewport에 끌어 놓아도 바뀐다. 스켈레톤이 다르면 받지 않는다.

## 23.5 진행

`AnimationPreview`는 `PreviewWorldFrameClient`다. 장면보다 나중에 등록하므로, 한 프레임은 이 순서다.

1. 장면이 `World::UpdateEditorFrame`을 부른다. World의 프레임 번호가 하나 는다. 렌더 장면은 번호가 달라져야 새 자세를 받으므로, 진행은 늘 이 뒤에 한다.
2. 컴포넌트에 LOD를 정한다(`SetForcedLodModel`). LOD를 고르고 skinning하는 것은 `AdvanceInEditor`가 한다.
3. 쓰는 쪽의 `Drive(component, 실제 시간)`. 캐릭터를 움직이는 것은 모두 여기서 한다.
4. root motion이 켜져 있으면 바닥 안으로 되돌린다.
5. 쓰는 쪽의 `AfterDrive`. 실행 표시(AG9e)와 이벤트의 이름이 여기서 읽는다. 진행이 실패한 프레임에도 부른다. 실패한 것도 화면에 보여야 하기 때문이다.

**얼마나 진행할지는 쓰는 쪽이 정한다.** 편집기마다 멈춤의 뜻이 다르다. 그래프는 시간 0으로 진행한다. 블렌드는 재생을 멈추고 실제 시간으로 진행한다(완화가 이어져야 한다). 컴포지션은 한 프레임을 사슬을 따라 옮긴다. Tryout의 캐릭터를 따라 볼 때는 진행하지 않고 자세를 복사한다(21.7.1절).

`EditorPreviewMesh`는 메시를 놓고 상태를 읽는 데만 쓴다. 기준 자세를 만드는 `Update`는 부르지 않는다. 그래서 21.8절의 ER4는 하지 않는다.

**그래프의 시간.** `AnimationPreviewClock::Take(realSeconds, isRealtime)`이 이번에 진행할 시간을 준다.

| 상태 | 시간 |
|---|---|
| 재생 | min(실제 시간, 0.1) × 빠르기 |
| 멈춤 | 0 |
| 멈춤 + 한 프레임 | 누른 수 × 1/30 × 빠르기. 0.1초로 자르지 않는다 |

- 멈춘 동안에도 프레임마다 0으로 부른다. 값, 레이어, 디버그 함수, 새 판, 늦게 로드한 메시, 자동 LOD가 모두 저절로 보인다. 바뀐 것이 없을 때 건너뛰는 일은 하지 않는다. 견줄 것이 많아 하나를 빠뜨리면 화면이 옛 자세로 남는다. 멈춘 창 여럿의 비용은 AG9c2에서 재고, 문제가 되면 그때 정한다.
- viewport가 화면에 없으면 진행하지 않는다. 그동안의 시간은 버린다.
- Realtime을 끄면 멈춘 것과 같다. 진행은 0으로 계속하고, 화면은 바뀐 때에만 다시 그린다. 바뀌었는지는 마지막으로 그린 자세, morph, 자리, LOD, 메시의 세대와 견줘 안다. 바꾼 까닭을 하나씩 알리게 하면 늦게 로드한 자료 같은 것을 빠뜨린다. 재생 단추는 지금 상태를 그대로 보인다.
- 쓰는 쪽이 진행을 정하지 않은 동안에는 0으로 진행한다. 메시와 LOD는 보인다.
- 진행이 실패하면 처음 한 번 Error 로그를 남기고, 같은 오류가 이어지는 동안은 다시 남기지 않는다. 창에는 "The preview could not be updated"를 알림 글로 보인다.

**Root Motion.** `Ignore`는 컴포넌트를 `Discard`로, `Loop`는 `Everything`으로 둔다. `Everything`이면 컴포넌트가 스스로 액터를 옮긴다. `AnimationPreview`는 옮긴 뒤의 자리만 본다.

- 바닥의 중심에서 XY 거리가 반지름을 넘으면 반대쪽 가장자리로 옮긴다. 나가던 방향 그대로 안으로 들어온다. 한 걸음이 지름보다 크면 나머지만큼 옮긴다. 회전과 높이는 그대로다. UE의 바닥은 사각형이라 X와 Y를 따로 감는다. 원판에서 그러면 모서리에서 허공을 걷는다.
- 옮긴 프레임에는 `MeshComponent::ResetSceneVelocity`를 부른다. 화면을 가로지르는 잔상이 생기지 않게 한다.
- 그래프에는 `Loop and Reset`이 없다(21.5.2절). 블렌드와 컴포지션은 쓰는 쪽이 `ResetCharacter()`를 불러 시작 자리로 돌린다.
- `Ignore`로 바꾸거나 다시 시작하면 캐릭터가 원점으로 돌아간다.
- 카메라는 캐릭터를 따라가지 않는다. F는 지금 자리의 캐릭터를 맞춘다. 바닥과 하늘은 원점의 기준 자세로 맞추고(`SetStageBounds`), 움직여도 다시 맞추지 않는다. 그러지 않으면 걷는 동안 바닥이 함께 커진다. 메시를 바꾸면 바닥만 새 메시에 맞추고 카메라는 둔다. UE도 처음 보인 메시에만 카메라를 맞춘다.

**이벤트.** `clipEvent`의 이름을 화면 아래쪽에 2초 동안 보인다. 최근 다섯 줄까지고, 같은 이름이 이어지면 "Footstep x3"으로 묶는다. 구간 이벤트는 시작만 보인다. 2초는 재생하는 동안 흐른 실제 시간이다. 멈추면 글도 머물고, 빠르기를 올려도 읽을 수 있다.

## 23.6 그래프 창의 미리 보기

`AnimationGraphPreview`는 `AnimationGraphApplying::ShownAsset()`을 재생한다.

- 미리 보기 에셋의 id는 창을 여는 동안 같다. 내용이 바뀌면 에셋 관리자가 새 판을 알리고 컴포넌트가 스스로 받는다(19.8절). 창이 다시 넣지 않는다.
- `HasPreview`가 거짓이면 원래 에셋을 재생한다. 뒤에 미리 보기 에셋이 생기면 id가 바뀌므로 `SetAnimationGraph`를 부르고 값의 목록을 다시 준다.
- **값의 주인은 창이다.** 이름과 타입으로 값을 기억하고, 바뀔 때마다 목록 전체를 `DebugReplaceAnimationParameters`로 준다. 컴포넌트의 것을 읽어 목록을 만들지 않는다. 메시를 바꾸거나 에셋 id가 바뀌어도 값이 남는다.
- 문서에서 사라진 파라미터의 값도 창을 닫을 때까지 기억한다. 지웠다가 실행 취소하면 값이 돌아온다. 타입을 바꾸면 새 타입의 값은 없으므로 기본값이다.
- **이름 바꾸기.** 값은 이름이 아니라 파라미터의 것이다. 이름을 바꾸면 값이 따라가고, 새 이름으로 앞서 지운 같은 타입의 파라미터의 값은 버린다. 다른 타입으로 준 값은 실행 취소로 돌아올 수 있어 둔다. 이름을 바꾼 곳이 따로 알리지 않는다. 문서가 바뀔 때마다 앞뒤의 목록을 견준다. 한 번의 편집은 파라미터 하나의 이름만 바꾸므로 Members와 Details의 편집, 실행 취소와 다시 실행을 모두 이것으로 안다. 이름이 같은 것끼리 먼저 잇고, 남은 것이 사라진 하나와 생긴 하나이고 자리, 타입, 전체 수가 같을 때만 이름을 바꾼 것으로 본다. 지우기와 순서 바꾸기를 이름 바꾸기로 잘못 보지 않는다. viewport가 가려져 있어도 견준다. 견주는 것은 창의 프레임마다 한 번이다. 한 프레임 안에 실행 취소가 두 번 일어나 이름 둘이 함께 바뀌면 이름을 바꾼 것인지 알 수 없으므로 값을 옮기지 않는다. 실행을 되돌리면 값도 돌아온다.
- **도는 판의 이름.** 캐릭터가 재생하는 판은 지금 문서보다 늦다. 오류가 있으면 고칠 때까지 앞의 판이 돈다. 그래서 파라미터마다 지금 문서의 이름과 도는 판의 이름을 함께 기억한다. 목록에는 도는 판의 이름으로 값을 넣고, 그 판에 없는 이름만 지금 이름으로 더한다. 새 판의 첫 갱신이 그것을 쓴다. 두 이름을 맞바꾸거나 비운 이름을 새 파라미터에 주어도 도는 캐릭터의 값이 섞이지 않는다. 도는 판의 이름은 검사를 통과한 문서의 것을 프로그램의 해시와 함께 적어 두었다가, 컴포넌트가 재생하는 프로그램의 해시가 그것과 같아진 때 바꾼다. 값을 주기 직전에 본다.

**후처리로 보기.** 그래프가 지금 메시의 후처리 그래프면 메시의 것 대신 미리 보기 에셋을 `SetPostProcessGraph`로 넣고 주 재생은 비운다. 값의 이름 앞에 `PostProcess/`를 붙인다.

- 메시의 후처리 그래프는 메시를 로드해야 안다. 메시가 로드된 뒤에 방식을 정하고 재생을 시작한다.
- 지금 메시의 후처리가 이 에셋인지는 원래 에셋의 id로 견준다. 로드된 메시의 세대가 바뀌면 다시 정한다. 메시 편집기에서 후처리 그래프만 바꿔도 세대가 바뀐다. 다시 정하지 않으면 사본과 원래 그래프가 함께 돈다.
- 방식이 바뀌면 목록을 새 경로로 다시 준다.
- 그래프를 처음 넣는 것은 쓸 만한 판이 생긴 뒤다. 오류가 있거나, 저장한 적이 없거나, 미리 보기 에셋을 쓰는 중이면 기다린다. 빈 프로그램을 로드하다 실패한 로그가 남지 않는다. 한 번 넣은 뒤에는 오류가 생겨도 거두지 않는다.
- 입력 pose의 수가 하나가 아니면 "This graph needs exactly one input pose to run as the post-process graph of the mesh"를 경고 띠로 보인다.
- 메시의 후처리를 끄는 것은 viewport의 Show 메뉴에 "Post Process Graph"로 둔다. Show 메뉴의 "Animation" 하위 메뉴에 있다. 이 창에서만 듣는다. 후처리로 보는 동안에는 항목이 꺼지고 후처리는 늘 돈다.

**경고 띠와 안내 글.** 겹치면 위의 것을 보인다.

| 차례 | 때 | 자리 | 글 |
|---|---|---|---|
| 1 | 스켈레톤이 없음 | 가운데 | Choose a skeleton in the Details panel |
| 2 | 맞는 메시가 없음 | 가운데 | No skeletal mesh uses this skeleton |
| 3 | 메시를 로드하지 못함 | 가운데 | The preview mesh could not be loaded; see the log |
| 4 | 오류가 있고 앞의 판이 돈다 | 띠 | Preview is showing the last valid graph |
| 5 | 오류가 있고 도는 것이 없다 | 띠 | The graph has errors. Fix them to see the preview |
| 6 | 미리 보기 에셋을 만들 수 없음(`WhyNoPreview`) | 띠 | 저장한 적 없음: Save the graph to see the preview. 가리키는 에셋이 없음: The graph uses an asset that no longer exists. 읽기 전용은 원래 에셋을 보이므로 글이 없다 |
| 7 | 후처리로 쓸 수 없음 | 띠 | 위의 글. 이 그래프는 재생도 시작하지 않으므로 8보다 먼저다 |
| 8 | 그래프를 로드하거나 재생하지 못함 | 띠 | The graph could not be played; see the log |

5는 창을 열 때부터 오류가 있던 그래프다. 캐릭터는 기준 자세로 보인다. 새로 만든 빈 그래프도 여기에 든다. 로드를 기다리는 동안에는 7을 보이지 않는다.

**재생 줄.** viewport 아래에 있고, 그래프 창에는 다시 시작, 재생과 일시정지, 한 프레임이 있다. UE의 눈금 줄은 그래프에서 디버그 기록을 긁는 데 쓴다. 여기에는 그 기록이 없으므로 눈금을 두지 않는다. 단추는 가운데에 있다. 오른쪽에는 지금 빠르기를 "x1.0"처럼 보이는 콤보가 있고, 누르면 Playback 메뉴가 열린다. UE의 자리와 같다. 메뉴에는 빠르기 여덟(0.1, 0.25, 0.5, 0.75, 1, 2, 5, 10)과 Custom이 라디오로 있고, 그 아래의 "Custom Speed" 칸에 수를 넣으면 Custom으로 바뀐다. 0.25와 0.75만 소수 둘째 자리까지 보인다.

**viewport의 메뉴.** 툴바에는 LOD만 더한다. 메시 편집기의 것과 같은 모양이다. Show 메뉴에는 "Animation" 하위 메뉴를 더하고, 그 안에 "Root Motion" 묶음(Ignore, Loop)과 "Animation" 묶음(Post Process Graph)을 둔다. UE의 Scene Elements 메뉴와 같은 묶음이고, Rocks의 미리 보기 viewport는 이런 항목을 Show 메뉴에 둔다.

| 명령 | 키 | UE |
|---|---|---|
| Play/Pause | `Space`(창 전체) | 같다 |
| Step Forward | 없음 | 없음 |
| Restart | 없음 | 없음 |
| 빠르기 여덟, Custom | 없음 | 같다 |
| Root Motion: Ignore, Loop | 없음 | 같다 |

`Space`는 창의 명령 목록에 건다. UE와 같이 그래프 캔버스에 초점이 있어도 듣는다. 글 칸과 열린 메뉴는 키를 먼저 쓴다. viewport의 `Space`는 gizmo 모드 넘기기인데, 모드가 있는 도구가 없으면 꺼져 있어 창으로 올라온다. 재생 줄의 단추는 초점을 받지 않는다. 단추를 `Slim` 툴바로 만들면 그렇게 된다. 받으면 한 프레임 단추를 누른 뒤의 `Space`가 다시 그 단추를 누른다.

**배치.** 21.3절의 두 탭을 더하고 `layoutVersion`을 올린다. Viewport는 왼쪽 위이고 탭 줄을 숨긴다. Members는 왼쪽 아래, Preview Parameters는 오른쪽 아래다. 폭은 왼쪽 0.25, 가운데 0.55, 오른쪽 0.2다. Preview Scene Settings는 Details와 같은 묶음의 뒤쪽 탭이다. 오른쪽 아래의 Asset Browser 탭은 AG9f에서 더한다. 끌어 놓을 것이 그때 생긴다.

## 23.7 Preview Parameters

**보이는 것.**

- 줄의 차례는 에셋의 `parameters`와 같다. `Bool`은 확인란, `Int`와 `Float`는 끌 수 있는 수, `Vec2`와 `Vec3`은 축마다 한 칸, `Name`은 글 칸이다. 이름의 툴팁은 파라미터의 `tooltip`이다.
- 끄는 동안의 값도 바로 준다. 이것은 에셋의 편집이 아니므로 실행 취소에 남지 않는다. 끌기를 취소하면 끌기 전으로 돌아간다. 값을 준 적이 없던 줄이면 준 값도 남지 않는다. 벡터의 축도 `Float`처럼 소수로 움직인다.
- 되돌리기 단추는 값을 준 줄에만 있다. 누르면 목록에서 뺀다. 그 뒤 Members에서 기본값을 바꾸면 이 줄도 따라 바뀐다. 값을 준 줄은 따라가지 않는다.
- **부르는 그래프의 파라미터**는 부르는 노드(`Call Graph`와 `Layer`)마다 접어 둔 묶음이다. 묶음은 노드의 이름순이고, 묶음 안의 묶음도 같은 규칙이다. 넣을 값도 안쪽 묶음도 없으면 보이지 않는다. 이름을 짓지 않았거나 그래프를 고르지 않은 노드도 보이지 않는다. 컴파일이 이미 진단한다.
- 결과에 이어지지 않은 노드의 묶음은 보이지 않는다. 프로그램에 없어 줄 값이 없다. 붙여넣은 노드는 앞의 것과 이름이 같을 수 있는데, 이어지지 않은 동안에는 오류가 아니다. 이으면 묶음이 나타나고 앞서 준 값도 돌아온다.
- 핀이 정하는 파라미터는 읽기 전용이고 불린 그래프가 마지막으로 받은 값을 보인다. 부르는 노드의 차례가 아직 오지 않았으면 불린 그래프의 기본값이다. 그래프가 돌지 않으면 칸이 빈다. `Name`은 갱신한 값에서 글을 되찾을 수 없으므로 "Set by pin"이라고 보인다. 핀으로 내었으면 선이 없어도 핀이 정하는 것이다. 컴포넌트가 그 파라미터를 받지 않는다.
- 불린 그래프를 읽을 수 없으면 묶음 안의 줄에 "This graph could not be read; see Messages"를 보인다. 창을 연 뒤 첫 검사가 끝나기 전에는 묶음을 짓지 않는다. 검사가 불린 패키지를 연다.
- **Request Transition**은 맨 아래의 묶음이다. 이름 칸과 그 옆의 "Request" 단추, 유지 시간(ms)이다. 유지 시간의 처음 값은 `AnimationTransitionRequestOptions`의 것이고 1 ms부터 받는다. 런타임에는 초로 바꿔 준다. 이름 칸은 `Transition Requested` 노드의 이름을 목록으로 보인다. 요청은 부르는 그래프의 상태 기계에도 가므로 읽은 그래프 모두에서 모은다. 목록에 없는 이름도 쓸 수 있다. 목록에서 고르면 바로 쓰고, 위아래로 고르는 동안에도 칸에 보이는 이름을 쓴다. 단추는 이름이 비었거나 그래프가 돌지 않으면 꺼진다.
- 요청은 다음 갱신에 쓰인다. 멈춘 동안의 시간 0 갱신도 같으므로, 멈춘 채 눌러도 조건이 맞으면 전이가 시작된다. 섞는 것은 시간이 흘러야 보인다. 메시의 후처리로 보는 중이면 `PostProcess/`를 붙여 부탁한다. 부탁이 거절되면(`PostProcess`처럼 쓸 수 없는 이름) 창 알림에 까닭을 보인다.
- 읽기 전용 에셋에서도 값을 넣을 수 있다. 에셋을 바꾸지 않는다. 장면이 없으면 값을 기억만 하고, 요청 단추는 꺼진다.
- Tryout의 캐릭터를 볼 때 읽기 전용이 되는 것은 대상 고르기와 함께 AG9e에서 만든다.

**값의 자리.** `AnimationGraphPreviewValues`에 묶음(scope)을 더한다. 묶음 하나는 부르는 노드 하나이고, 바깥 묶음, 노드의 id, 부르는 그래프로 알아본다. 0번은 이 그래프다. 노드가 다른 그래프를 부르게 바꾸면 다른 묶음이다. 같은 묶음으로 두면 두 그래프의 파라미터를 이름 바꾸기로 잘못 본다. 앞의 그래프로 되돌리면 값과 접은 상태가 돌아온다.

- 값은 묶음의 파라미터마다 기억한다. 컴포넌트에 줄 때 묶음의 경로를 붙인다("Upper/Recoil"). 노드의 이름을 바꿔도 묶음은 같으므로 값이 남는다. 지운 노드의 묶음도 창을 닫을 때까지 기억한다.
- 묶음의 경로도 지금 문서의 것과 도는 판의 것을 함께 기억한다. 23.6절의 규칙과 같다. 도는 판의 경로로 값을 주고, 도는 판에 없는 이름만 지금 경로로 더한다.
- 23.6절의 이름 바꾸기 규칙은 묶음마다 따로 쓴다. 다른 창에서 불린 그래프의 파라미터 이름을 바꾸고 적용하면 여기의 값도 따라간다. 적용하는 사이에 둘 넘게 바꿨으면 따라가지 못한다.
- 불린 그래프의 새 판은 이 그래프의 해시를 바꾸지 않는다. 안쪽 묶음의 도는 판의 이름은 이 그래프의 것을 견줄 때 함께 바꾼다. 불린 그래프를 적용한 뒤 새 판을 받기까지 몇 프레임은 바뀐 이름의 값이 기본값일 수 있다.
- 줄에 보이는 값은 준 값이고, 없으면 그 그래프의 문서에 적힌 기본값이다. 이 그래프는 아직 적용하지 않은 기본값도 보인다.

**읽기.** `AnimationGraphPreviewTree`가 줄의 재료를 만든다. 문서와 부르는 그래프를 읽어 묶음의 목록으로 둔다. 화면을 모른다.

- 불린 그래프는 적용한 판을 읽는다(`AppliedAssetReader`). 캐릭터가 재생하는 것이 그것이다. 이름, 타입, 기본값, 핀, 안쪽의 부르는 노드를 모두 같은 판에서 읽으므로 서로 어긋나지 않는다. 다른 창에서 고치는 중인 것은 적용한 뒤에 보인다. 패키지를 열지 않는다.
- 부르는 노드는 `AnimationGraphTools`에 더하는 `CollectAnimationCallNodes`로 모은다. 노드의 자리, 이름, 불린 그래프, 핀으로 낸 파라미터, 결과에 이어졌는지를 준다. 이어졌는지는 컴파일러와 같은 규칙으로 문서에서 센다: 결과에서 선을 거슬러 올라가고, 저장한 자세와 하위 그래프를 따라간다. 끈 전이와 쓰지 않는 전이 그래프는 넣지 않는다. 분기점으로 가는 전이는 섞지 않으므로 그 전이 그래프도 쓰지 않는 것이다. 옛 버전의 노드는 옮겨 읽는다.
- `AnimationGraphNameKind`에 `TransitionRequest`를 더한다.
- 자기를 다시 부르는 곳에서 멈추고, 깊이는 `AnimationMaxCallDepth`, 묶음의 수는 `AnimationMaxGraphUnits`까지다. 컴파일러의 상한과 같다.
- 읽은 그래프마다 적용한 판의 상태(`StampApplied`)를 적어 둔다. 하나라도 바뀌거나, 읽지 못한 그래프의 패키지가 열리면 다시 읽는다. 탭이 가려져 있어도 읽는다. 이름 바꾸기를 놓치지 않으려는 것이다.
- 한 묶음을 읽지 못해도 나머지는 보인다. 읽지 못한 묶음은 앞서 본 파라미터를 잊지 않는다.

**화면.** `AnimationGraphPreviewParameters`가 탭의 내용이고, 줄은 `PropertyGrid`로 보인다. UE의 Anim Preview Editor처럼 위에 검색 상자가 있다. 줄의 공급은 `AnimationGraphPreviewRows`(`PropertyGridSource`)가 한다. 이 그래프의 파라미터는 "Parameters" 범주다. 부르는 노드는 저마다 범주이고, 그 안의 것은 묶음이다.

- 묶음, 이름, 타입, 핀 여부, 툴팁이 모두 앞과 같으면 줄을 다시 짓지 않고 칸의 값만 맞춘다. 값을 끄는 동안 칸이 사라지지 않는다. 줄이 사라지며 늦게 확정된 칸은 그 파라미터가 문서에 아직 있을 때만 쓴다. 다시 지어도 접고 편 것은 남는다. 키가 묶음의 번호이기 때문이다. 구조가 바뀌었어도 값을 끄는 동안에는 놓을 때까지 미룬다.
- 칸은 `AnimationCells`의 것을 쓴다. 더하는 것은 셋이다: 끄는 동안에도 쓰는 수 칸(`isLive`)과 그 하한, 고칠 수 있는 글 칸, `VectorInputBox`를 쓰는 벡터 칸. 바로 쓰는 칸은 끌기의 시작, 끝, 취소를 알린다(`AnimationCellDrag`). 취소는 끌기 전의 값을 다시 쓴 뒤에 온다.
- 핀이 정하는 값은 캐릭터가 진행할 때마다 바뀐다. 탭이 보이고 그런 줄이 있을 때만 진행한 횟수를 보고 칸을 맞춘다. 메시의 후처리로 보는 중이면 읽는 경로에도 `PostProcess/`를 붙인다.
- 자리는 오른쪽 아래이고 높이는 기둥의 절반이다. UE의 Anim Preview Editor 자리다. 탭을 더하므로 `layoutVersion`을 올린다.

## 23.8 뼈대와 소켓(AG9c4)

| 단계 | 내용 |
|---|---|
| AG9c4a | 새 편집기 모듈 `SkeletonView`. 메시 편집기의 파일을 옮긴다. 동작은 그대로다 |
| AG9c4b | 그래프, 블렌드, 컴포지션 창의 viewport에 뼈대, 소켓, 이름을 그린다. Show 메뉴의 Bones(23.8.1절) |
| AG9c4c | Skeleton Tree 탭과 본 고르기(23.8.2절) |

**옮기는 것.** `SkeletonDraw`, `SkeletonPose`, `SkeletonPoseSource`, `SkeletonWire`, `SkeletonModel`, `SkeletonSelection`, `SkeletonItemRef`, `SkeletonTreeFilter`, `SkeletonBlendProfiles`, `SkinnedBoneNames`, `PoolNames`, `ViewportNameLabels`, `ViewportDigits`. 정적 메시도 쓰는 `MeshWire`는 선, 원, 호, 상자, 소켓의 마름모만 옮기고, 단순 충돌의 도형은 `CollisionWire`로 나누어 메시 편집기에 남긴다. 충돌까지 옮기면 뼈대 모듈이 메시 도구와 물리 에셋에 의존한다. 그래서 `MeshDrawGeometry`도 남는다. gizmo와 천 칠하기도 메시 편집기의 것이다.

사용자 설정 `SkeletonViewSettings`도 `BoneDrawMode`, `LocalAxesMode`와 함께 옮기고 새 모듈이 등록한다. 두 편집기가 같은 값을 쓴다. 안정 id의 목록과 문구 테이블도 따라간다. 컴포넌트의 자세를 읽는 부분은 `ReadSkeletonPose`로 나누어 옮긴다. 메시 창에 묶인 `PreviewSkeletonReader`는 그것을 부른다. 시험은 메시 편집기에 남아 옮긴 것을 그대로 확인한다.

AG9c4b와 AG9c4c는 같은 묶음에 넣는다. 처음 값인 "Selected Only"는 고른 본이 있어야 보이므로, 본을 고르는 탭 없이 b만 넣으면 기본 설정에서 아무것도 보이지 않는다.

옮기지 않고 그래프 창에서 `EditorMesh`를 의존하는 길은 쓰지 않는다. 메시 편집기를 빼면 애니메이션 편집기가 서지 않게 된다.

### 23.8.1 세 창의 뼈대 그리기(AG9c4b)

UE는 Persona의 viewport 하나를 여러 애니메이션 편집기가 함께 쓴다. 그래서 Show 메뉴의 Bones도 모든 창에 있다(`AnimationEditorMenus.cpp`의 `BonesSubMenu`). 여기서도 세 창이 함께 쓰는 `AnimationPreviewPanel`에 넣는다.

**함께 쓰는 것.** 메시 편집기와 겹치는 부분을 `SkeletonView`로 더 옮긴다. 메시 편집기의 동작과 명령 id는 그대로다.

| 클래스 | 맡는 일 |
|---|---|
| `SkeletonViewPainter` | 자세, 모델, 고른 것, 설정을 받아 소켓과 관절을 그리고 화면에 쓸 이름을 모은다. 선과 이름의 상한을 지키고, 그리지 않은 것을 `SkeletonViewLayer`로 돌려준다 |
| `SkeletonViewOverlay` | viewport 위의 이름, "Too many elements to draw: ..." 줄, 맨 윗줄의 글 하나. 메시 편집기는 윗줄에 천 값을 쓴다 |
| `SkeletonViewControl` | Bones 메뉴가 부르는 조작의 인터페이스. 메시 편집기의 도구와 `AnimationPreviewSkeleton`이 구현한다 |
| `SkeletonViewCommands` | 명령의 정의와 연결, "Bones" 하위 메뉴 |

상한은 이 모듈의 상수다: 선 400,000개, 이름 2,000개. 전에는 `SkeletalMeshViewTool.h`에 있었다.

**자리.** 메시 창의 캐릭터는 원점에 있지만 여기서는 root motion으로 움직인다. `SkeletonPose::Place(component)`가 메시 공간의 자세를 World로 옮기고 그 원점을 기억한다. root에서 원점까지의 선과 부모가 없는 소켓은 World의 원점이 아니라 캐릭터의 원점에서 잰다(UE `DrawBones`의 `ComponentOrigin`).

**`AnimationPreviewSkeleton`**(`EditorAnimation/Private/Preview`). viewport의 도구다. 패널이 하나를 갖는다. 누름과 키는 받지 않는다. 그릴 때마다 화면에 보이는 캐릭터(`ShownCharacter`)의 자세를 읽으므로, 다른 캐릭터를 따라 하는 동안에는 그 캐릭터의 뼈대다. 메시를 로드하기 전이거나 캐릭터를 감춘 동안에는 아무것도 그리지 않는다.

- **모델.** 소켓은 메시와 스켈레톤 에셋에서 읽는다. 저장하지 않은 편집도 보여야 하므로 로드한 사본이 아니라 `EditorPackageSet`으로 연 에셋을 읽는다. 보이는 메시의 id나 메시와 스켈레톤 객체의 변경 표지(`AssetSources`)가 바뀌면 다시 읽는다. 읽지 못하면 Warning을 한 번 남기고 소켓 없이 뼈대만 그리며, 에셋 색인이 바뀌면 다시 읽어 본다. 뼈대는 도는 메시의 것이라 에셋이 없어도 그릴 수 있다. 스켈레톤만 읽지 못해도 전체를 읽지 못한 것으로 본다. 절반만 보이면 소켓이 없는 메시와 가릴 수 없다. 에셋이 바쁘면 아무것도 바꾸지 않고 다음 프레임에 다시 읽는다.
- **고른 것.** 새로 읽은 모델에 없는 본과 소켓만 뺀다(종류와 이름으로 견준다). 메시가 잠시 없거나 읽지 못한 동안에는 그대로 둔다. 따라 할 캐릭터를 바꾸면 한 프레임 동안 메시가 없기 때문이다.
- **설정.** Bone Drawing, Hierarchy Local Axes, Multi-Color Bones는 사용자 설정 `SkeletonViewSettings`다. `AnimationSkeletonPreferences`가 읽고 쓴다. 모듈이 하나를 쥐고 세 편집기가 나눠 쓴다. Sockets와 Bone Names는 창마다의 값이고 처음에는 꺼져 있다. 메시 편집기와 같다.
- **Bone Draw Size.** 값은 메시 에셋의 `boneDrawSize`다. 끄는 동안에는 이 화면에만 보이고, 확정하면 메시에 창의 실행 취소 한 단계로 쓴다. 저장은 메시의 것이라 창의 Save가 아니라 고친 에셋을 모두 저장할 때 함께 한다. 끌기를 그만두거나 고치는 동안 보이는 메시가 바뀌면 쓰지 않는다. 고칠 수 없는 메시면 칸이 꺼진다. 따라 하는 동안에도 그 메시의 값을 보이지만 고치지는 못한다. 툴바의 메시 고르기와 같은 규칙이다.
- **다시 그리기.** 자세가 바뀌면 `AnimationPreview`가 이미 부탁한다. 도구는 모델, 고른 것, 값이 바뀔 때만 부탁한다.
- **명령.** `AnimationSkeletonCommands`가 창마다의 번호를 정하고, 명령과 메뉴는 패널을 약하게 잡아 도구를 찾는다.
- **더 그릴 것.** `SetExtra`로 받은 함수를 뼈대와 소켓 다음에 부르고 남은 선의 수를 준다. 그래프 창의 pose 지켜보기가 쓴다(28.6절).

**Show 메뉴.** "Animation" 다음에 "Bones"를 둔다(UE의 차례). 묶음은 셋이다: Show(Sockets, Bone Names, Multi-Color Bones), Bone Drawing(Bone Draw Size와 여섯 방식), Hierarchy Local Axes(셋). UE의 Attributes는 두지 않는다. 우리 애니메이션에는 본에 붙는 속성이 없다. `Shift+B`는 메시 편집기처럼 본 보이기를 켜고 끈다. 명령 번호는 창마다 자기 영역의 200번부터다.

**안내 글과의 자리.** viewport의 겹친 글(`SetOverlay`)은 비어 있어 도구가 쓴다. 이벤트의 이름은 왼쪽 아래(`SetNotice`)라 부딪치지 않는다. 경고 띠(`SetAlert`)는 겹친 글보다 위에 있어, 띠가 있는 동안 위쪽 가장자리의 이름과 "Too many elements" 줄을 가린다. 띠의 글이 먼저 볼 것이므로 그대로 둔다.

**시험.** 옮긴 것은 메시 편집기의 시험이 그대로 확인한다. 새로 볼 것: 움직인 캐릭터의 뼈대 자리와 root의 선, 회전과 배율, 메시를 바꿈, 메시가 없음, 따라 하는 캐릭터, 소켓을 더한 뒤 저장하지 않은 스켈레톤, 지운 스켈레톤, 이름과 상한, 설정이 다른 창에도 보임, 설정 문맥이 없는 실행, 본 크기 끌기와 확정과 실행 취소, 끌기 취소, 고치는 동안 바뀐 메시, 고칠 수 없는 메시, 대상을 바꾼 뒤 남는 고른 것, 읽기에 실패했다가 다시 읽은 뒤의 고른 것, 놓은 뒤의 명령, 세 창의 메뉴.

### 23.8.2 Skeleton Tree 탭과 본 고르기(AG9c4c)

UE는 메시, 애니메이션, Animation Blueprint 편집기가 `SSkeletonTree` 하나를 함께 쓴다. 여기서도 메시 편집기의 트리를 나누어 함께 쓰는 부분을 `SkeletonView`로 옮긴다. 트리를 하나 더 만들면 거르기, 펼침, 고르기의 규칙이 두 벌이 된다.

| 단계 | 내용 |
|---|---|
| AG9c4c1 | 함께 쓰는 부분을 나눈다. 메시 편집기의 동작, 문구, 명령 id는 그대로다 |
| AG9c4c2 | 세 애니메이션 창의 탭, viewport에서 고르기, F |

**함께 쓰는 것(`SkeletonView`).**

| 클래스 | 맡는 일 |
|---|---|
| `SkeletonTreeSource` | 트리가 읽고 고치는 것의 인터페이스: 모델과 목록 번호(`ItemsRevision`), 고른 것, 소켓 거르기, 보기 옵션, 모델이 바뀐 알림. 메시 편집기의 `SkeletonState`와 `SkeletonViewOptions`를 묶은 것, 그리고 `AnimationPreviewSkeleton`이 구현한다. 알림을 받는 쪽은 고른 것도 다시 읽는다. 모델에 맞춰 빠진 것은 따로 알리지 않는다 |
| `SkeletonTreeView` | 머리글 줄, 거르기, 찾기, 펼침, 고르기, 오른쪽 단추, 본 이름 복사. 이어받는 쪽의 자리는 다섯이다: 열 더하기(`AddColumns`), 행 만들기(`MakeRow`), 문맥 메뉴(`HasContextMenu`와 `FillContextMenu`), 행을 다시 묶기 전(`PrepareRows` — 고치던 이름과 값을 버린다), 블렌드 프로필만 바뀌었을 때(`HandleProfilesChanged`). 문맥 메뉴는 본이나 가상 본을 골랐을 때만 연다. 메시 편집기는 언제나 연다. F를 누르면 고른 행을 보이고 `onFrame`을 부른다. 넣지 않으면 F를 받지 않는다. 이어받은 쪽은 자기 소멸자에서 `Disconnect`를 먼저 부른다 |
| `SkeletonTreeRowView` | 펼침 화살표, 아이콘, 레이블로 보이는 이름, 꼬리글, 도움말. 이름 칸을 바꾸고 다른 열의 칸을 놓는 자리는 가상 함수다. 소켓의 도움말에 끌기 안내는 없다. 메시 편집기의 행이 붙인다 |
| `SkeletonTreeBar` | 찾기 칸과 거르기 단추, 거르기 메뉴(Options, Bones, Sockets). 메뉴의 맨 앞과 Options 묶음의 맨 앞에 항목을 더할 수 있다(메시 편집기의 Blend Profiles와 "Show Retargeting Options") |
| `SkeletonTreeKeys`, `HighlightSkeletonName`, `SkeletonViewFlag` | 행의 키, 찾은 글의 강조, 뒤집는 옵션의 이름과 그 값(`IsSkeletonViewFlagSet`) |
| `SkeletonViewPicker` | viewport의 클릭과 사각형으로 고르기. 클릭한 순간의 자세를 기억하고(`Remember`), 답을 읽어(`Answer`) 고른다(`Apply`). 답을 버렸는지, 빈 곳인지, 항목인지를 나누어 돌려주므로 메시 편집기는 그 사이에 섹션의 강조를 지운다. F의 상자는 `SkeletonViewPainter.h`의 `SelectedSkeletonBounds`다. 누른 자리에서 가장 가까운 요소를 찾는 `NearestPickedElement`는 뼈대와 상관없으므로 `EditorViewport`로 옮긴다 |
| `ReadSkeletonLodBones` | 로드한 메시에서 그 LOD가 평가하는 본과 가중치가 있는 본의 이름 |

메시 편집기의 `SkeletonTree`는 `SkeletonTreeView`를, `SkeletonTreeRow`는 `SkeletonTreeRowView`를 이어받는다. 이름 바꾸기, 소켓 끌기, retargeting 열, 블렌드 프로필 열, 더하기 단추, 편집 메뉴는 메시 편집기에 남는다. 문구의 키는 `SkeletonTree.*` 그대로다.

**탭.** 이름은 "Skeleton Tree", 아이콘은 `Tabs/SkeletonTree`다.

| 창 | 처음 자리 |
|---|---|
| 그래프 | 닫혀 있다. 열면 왼쪽 아래 Members의 묶음에 온다(UE `AnimationBlueprintEditorMode`의 `ClosedTab`) |
| 블렌드, 컴포지션 | 왼쪽 묶음의 첫 탭이고 그 뒤가 에셋의 Details다. 앞에 보이는 것은 Details다(UE `AnimationEditorMode`. 앞 탭을 정하지 않은 묶음은 마지막에 넣은 것을 보인다). 트리를 왼쪽에 먼저 놓고 Details를 그 묶음에 붙인 뒤 Details를 앞에 띄운다 |

세 창의 배치 판 번호를 하나씩 올린다. 미리 보기를 만들지 못하는 실행(셸 밖)에서도 탭은 열리고 안내 글이 있다.

**읽고 고르는 탭이다.** UE는 이 탭에서도 소켓과 가상 본, 블렌드 프로필, retargeting을 고치고, 본에 미리 보기 에셋을 붙인다. 여기서는 메시 편집기에서만 고친다. 그래프 창에서 뼈대를 고치면 그 창의 실행 취소와 저장에 그래프가 아닌 에셋이 섞인다. 본 크기만 예외다(23.8.1절). 보기에 쓰는 값 하나이고 Bones 메뉴에 있기 때문이다. 본에 에셋을 붙여 보는 것은 메시 편집기에도 아직 없다. 그래서 더하기 단추, 두 번 눌러 이름 바꾸기, 끌기가 없고, 메뉴에는 "Copy Bone Names"만 있다. 고른 본의 Details도 보이지 않는다. 노드의 Details를 그대로 둔다.

- 목록은 화면에 보이는 캐릭터의 메시다. 따라 하는 동안에는 그 캐릭터의 것이고, 돌아오면 다시 자기 것이다. 종류와 이름이 같은 것은 고른 채로 남고 없는 것은 빠진다. 빠진 것은 돌아와도 되살아나지 않는다.
- 대상을 막 바꾼 프레임과 Viewport 탭이 가려진 동안에는 새 대상의 메시를 아직 모른다(가려진 미리 보기는 돌지 않는다). 그동안에는 앞의 목록을 두고, 메시를 알게 되면 맞춘다.
- 지금 그리는 LOD가 바뀌면 필요한 본과 가중치가 있는 본을 다시 읽는다. 메시를 로드하기 전에는 모든 본이 필요하고 가중치가 있는 것으로 본다. 메시가 바뀌면 앞 메시의 것은 잊는다. 에셋을 다시 읽었을 때는 새 모델에도 넣은 뒤에 앞의 모델과 견준다. 그래야 보이는 것이 그대로일 때 트리를 다시 짓지 않는다. 펼침과 고른 것은 그대로다.
- 소켓 거르기는 viewport도 따른다. 그리기, 이름, 클릭, F가 모두 같은 거르기를 쓴다. 본 거르기는 트리에만 쓴다. 둘 다 창마다의 값이고 저장하지 않는다.
- Options 셋은 사용자 설정이다. 다른 애니메이션 창이나 Editor Preferences에서 바꾸면 다음 프레임에 트리가 따라온다. 열려 있는 메시 편집기의 트리는 전과 같이 다음에 맞출 때 따라온다.
- 메시가 없으면 "No preview mesh.", 에셋을 읽지 못했으면 "The preview mesh could not be read."를 가운데에 보인다. 거르기에 걸려 빈 목록에는 글이 없다(메시 편집기와 같다).

**viewport에서 고르기.** 메시 편집기의 규칙과 같다.

- 클릭하면 그 본이나 소켓만 고른다. Ctrl+왼쪽 클릭은 더하거나 뺀다. 빈 곳을 클릭하면 푼다(Ctrl이면 그대로다).
- 사각형으로 끌면(원근은 Ctrl+Alt+왼쪽 끌기, 직교는 왼쪽 끌기) 닿은 본을 고른다. 닿은 것이 없으면 그대로다. 본을 그리지 않는 방식(None)에서는 고르지 않는다.
- 고르면 트리에서 부모를 펼치고 행이 보이게 스크롤한다. 닫힌 탭을 열지는 않는다.
- 답이 오기 전에 보이는 메시나 LOD가 바뀌었거나 모델을 다시 읽었으면 버린다. 관절의 번호는 LOD의 자세에, 소켓의 번호는 모델에 딸린다.
- 모델을 읽지 못한 동안에도 본은 고를 수 있다. 다음에 읽은 모델에 없으면 빠진다.
- F는 고른 본과 소켓을 맞춘다. 30cm의 여유를 둔다(UE). viewport와 트리에서 모두 듣고, 트리에서 누르면 고른 행도 보이게 한다(UE `SSkeletonTree`). 고른 것이 없거나 자세에 없으면 전과 같이 캐릭터를 맞춘다. 캐릭터를 따라 움직이지는 않는다.
- 옮기는 gizmo는 없다. UE도 Animation Blueprint가 도는 동안에는 보이지 않는다(`ShouldDrawWidget`). 블렌드 스페이스와 애니메이션 편집기에서는 보이지만, 옮긴 본은 저장되지 않는 보기용이고 재생하는 자세와 섞여 헷갈리므로 두지 않는다. 도구는 누름과 끌기를 받지 않으므로 카메라 조작은 그대로다.

고르기는 실행 취소 대상이 아니다. 창을 닫으면 잊는다.

**키.** 화살표, Shift, Ctrl은 목록의 기본이다. 트리나 viewport에 초점이 있는 동안 `Delete`, `Ctrl+C` 같은 키가 캔버스에서 고른 노드나 격자의 샘플에 닿으면 안 된다. 노드와 샘플의 키는 창의 명령이 아니라 초점이 있는 캔버스와 격자가 받으므로, 초점이 옮겨 가면 닿지 않는다. 다만 초점을 받는 요소가 없는 곳을 누르면 앞의 초점이 남는다. 그래서 탭의 뿌리가 초점을 받는다. 안내 글이나 빈 곳을 눌러도 캔버스는 초점을 잃는다. Curves와 Pose Watch 탭도 같다.

**수명.** 탭의 내용은 처음 열 때 만들고 닫아도 남긴다. 창을 놓을 때는 트리가 먼저 듣기를 그치고, 그다음 도구를 놓는다. 놓은 뒤에도 요소가 남아 있을 수 있다. 트리는 패널과 소유를 나누는 포인터로 `AnimationPreviewSkeleton`을 쥐고, 놓은 `AnimationPreviewSkeleton`은 빈 모델을 답한다. 내용을 처음 열 때 만드는 모양은 메시 편집기의 `SkeletonTreeTab`과 같다.

**시험.** AG9c4c1은 메시 편집기의 시험이 그대로 통과하는 것으로 본다. AG9c4c2에서 새로 볼 것: 세 창의 탭 자리와 처음 상태, 트리에서 고른 본이 "Selected Only"에서 그려짐, viewport 클릭과 Ctrl과 사각형, 빈 곳, 다른 메시로 바꾼 뒤 늦게 온 답, 메시를 바꾼 뒤 남는 것, 따라 하는 캐릭터의 본, LOD를 바꾼 뒤의 아이콘과 거르기, 소켓 거르기가 viewport에도 보임, 다른 창에서 바꾼 Options, F, 본 이름 복사, 메시 없음과 읽기 실패의 글, 노드를 고른 뒤 탭의 행과 안내 글과 빈 곳을 누르고 `Delete`, 소켓을 더한 직후에 온 클릭의 답, Viewport 탭이 가려진 동안의 목록, 트리에서 F, 멈춘 동안 트리에서 고르면 다시 그림, 창을 닫은 뒤.

## 23.9 수명

창은 viewport를 독보다 먼저 짓고, 재생할 에셋은 `AnimationGraphApplying`이 적용한 상태를 붙잡은 뒤에 넣는다. `Release`는 이 순서다: Preview Parameters의 칸 → 재생 줄과 명령 → `AnimationGraphPreview` → `AnimationPreview`(프레임 갱신에서 빠지고, viewport에서 장면을 떼고, 메시를 잊고, World를 부순다) → `AnimationGraphApplying`. 미리 보기 에셋을 놓기 전에 그것을 재생하는 컴포넌트가 없어야 한다.

장면을 만들 수 없으면(셸 밖, 렌더러 없음) viewport에 까닭을 보이고 창은 그대로 열린다. 재생 줄은 꺼지고 Preview Parameters는 값을 기억하기만 한다.

Debug Target이 이 창의 미리 보기가 아니면 `AnimationPreview`가 다른 캐릭터를 따라 한다(`SetFollowing`, 26.6절). 자기 캐릭터는 감춘 채 남아 있고, 돌아오면 멈춘 데서 이어진다.

## 23.10 시험

**EngineTests(AG9c1).** `DebugRestartAnimation`: 파라미터와 레이어가 남음, 요청을 버림, 상태 기계가 입구로 돌아감, 후처리만 다시 시작, 돌지 않는 그래프, 처리기 안에서 부름, 구간 이벤트의 끝. `DebugReplaceAnimationParameters`: 뺀 값이 기본값으로, 새 기본값을 따라감, 없는 이름을 기억했다가 새 판의 첫 갱신에 씀, 타입이 다른 값, 후처리 경로, 할당 실패. `previewMesh`를 바꿔도 프로그램의 바이트가 같고 쿠킹한 에셋에 없음.

**EditorTests(AG9c1).**

- 시계: 재생, 멈춤, 한 프레임을 두 번 누름, 빠르기, 0.1초 자르기, 화면에 없던 시간.
- 메시 고르기: 적어 둔 것, 경로 순서, 다른 스켈레톤, 지운 메시, 메시 없음, 저장하지 않은 스켈레톤.
- 진행: 한 프레임의 순서, 늦게 로드한 메시와 자동 LOD가 보임, Realtime을 끈 채 다시 그리는 때, 바닥의 네 방향과 대각선, 지름보다 큰 한 걸음, `Ignore`로 바꾸면 원점.

**EditorTests(AG9c2, AG9c3).**

- 창: 표의 안내 글마다 하나, 오류가 생기고 없어짐, 메시 바꾸기와 "Apply to Asset"의 실행 취소, 다른 스켈레톤의 메시를 끌어 놓음, 닫은 뒤 World와 에셋이 남지 않음.
- 값: 멈춘 채 바꾼 값이 자세에 보임, 타입마다 넣고 되돌리기, 되돌린 뒤 기본값을 바꿈, 이름 바꾸기와 실행 취소, 두 이름을 맞바꿈, 셋 가운데 처음 것을 지움, 순서 바꾸기, 지웠다가 실행 취소, 타입 바꾸기, 새 판 뒤에 남음, `HasPreview`가 바뀔 때 남음, 부르는 그래프의 값과 핀이 정하는 값, 읽기 전용 에셋. 오류가 있는 동안 두 이름을 맞바꾸거나 비운 이름을 새 노드에 주어도 도는 값이 그대로임, 이름이 같은 이어지지 않은 노드, 부르는 그래프를 바꿨다가 되돌림, 다른 창에서 적용하지 않은 편집, 값을 준 적 없는 줄의 끌기 취소.
- 후처리: 메시가 로드된 뒤 정함, 메시 편집기에서 후처리 그래프를 바꿈, 방식이 바뀐 뒤의 값.
- 빠르기 콤보: 값이 같은 고정 빠르기와 Custom 사이를 오가도 글이 바뀜.
- 짓다가 실패: 화면 부품을 만들지 못하면 오류를 내고 남기는 것이 없음.
- 키: viewport, 캔버스, 글 칸, 재생 줄의 단추를 누른 뒤의 `Space`.

**화면 확인.** 클립 하나, 상태 기계, 메시 없음, 오류 띠, 걷는 캐릭터가 바닥 끝에서 돌아옴, 좁은 viewport, 125%와 150% 배율.

## 23.11 UE와 다른 점

| 항목 | UE 5.8 | Rocks | 까닭 |
|---|---|---|---|
| 그래프의 눈금 줄 | 디버그 기록을 긁는다 | 없다 | 기록이 없다. 상태는 앞으로만 간다 |
| 다시 시작 | 따로 없다 | 단추 | 컴파일이 저절로 일어나고 재생이 이어지므로 따로 필요하다 |
| Preview Parameters | "Edit Selected Instance"와 "Edit Defaults"를 바꾸고, 바꾼 값을 기본값에 적는 "Apply"가 있다 | 미리 보기 값만 | 기본값을 바꾸는 곳은 Members와 Details 하나로 둔다 |
| 바닥의 끝 | 사각형으로 감는다 | 원의 반대쪽으로 옮긴다 | 바닥이 원판이다 |
| 스켈레톤이 다른 메시 | 고르면 스켈레톤을 함께 바꾸고 창을 다시 연다 | 고를 수 없다 | 스켈레톤은 에셋의 Details에서 바꾼다 |
| Custom 빠르기의 최소 | 0 | 0.01 | 0은 재생 중으로 보이는데 멈춰 있다. 멈추는 것은 일시정지가 한다 |
| 메시를 고른 뒤 | 10초 알림에 "Apply To Asset" | 툴바에 늘 있는 "Apply to Asset" | 알림이 사라진 뒤에도 적을 수 있다 |
| Camera Follow, Turn Table | 있다 | 없다 | viewport 공용 기능이다. 이 단계의 범위가 아니다 |
| Hierarchy Local Axes의 메뉴 | Advanced | Bones | 뼈대를 그리는 값을 한 메뉴에 둔다 |
| Skeleton Tree에서 고치기 | 소켓, 가상 본, 블렌드 프로필, retargeting, 미리 보기 에셋 붙이기 | 읽고 고르기만 | 메시 편집기에서 고친다. 다른 에셋의 편집이 이 창의 실행 취소와 저장에 섞이지 않는다 |
| 고른 본의 Details | 보인다 | 없다 | 고칠 것이 없다. 노드의 Details를 그대로 둔다 |
| viewport의 Ctrl+클릭 | 언제나 하나만 고른다 | 더하고 뺀다 | 메시 편집기와 같다 |
| F로 맞추는 것 | 고른 본 하나, 없으면 소켓 | 고른 것 모두 | 메시 편집기와 같다 |
| 메시를 바꾼 뒤 고른 것 | 모두 푼다 | 종류와 이름이 같은 것은 남는다 | 캐릭터를 바꿔 가며 같은 본을 견준다 |
| 본을 옮기는 gizmo | 블렌드 스페이스와 애니메이션 편집기에 있다 | 없다 | 재생하는 자세와 섞인다 |
