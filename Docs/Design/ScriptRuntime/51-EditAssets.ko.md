## 38. 편집·쿠킹의 에셋 값 — EI6f3b3·EI6f3b4(개정 414)

[목차](README.ko.md) · 편집 session 소유자: [38장 32.128절](38-EI6f3b.ko.md) · 쿠킹 재료: [38장 32.129절](38-EI6f3b.ko.md) · 에셋 값: [25장 29.7·29.32절](25-EI4-Plan.ko.md) · 셸 AssetManager: RocksStrata [37장 37.13절](../RocksStrata/37-LevelViewport.ko.md)

Strata ST9b4가 셸 viewport AssetManager(`ShellSceneConnection::Manager()`)를 세워 EI6f3b3이 풀렸다. 32.128절 b-D2는 "코드 변경은 인자 하나와 시험"이라고 적었지만, 그것으로는 되지 않는다. 쿠킹 쪽 EI6f3b4도 원인이 같아 함께 한다.

### 38.1 지금 코드(2026-12-22 확인)

- **경로 조회가 로더 표만 본다.** bridge의 `Asset(...)` 묶기와 `Assets.Find`는 `AssetManager::Loader().FindByPath`·`AssetType`을 부른다. 에디터 원천 모드의 매니페스트는 머리만 있고 항목은 준비한 에셋만 들어온다(AssetSystem 22.4절). 그래서 아직 준비하지 않은 에셋은 NotFound이고 링크가 거부된다. 셸 AssetManager를 넘겨도 같고, **Tryout도 지금 이 상태다.** `AssetManager::FindByPath`·`AssetType`은 준비자(색인)를 먼저 본다.
- **엔진 쓰기는 상주 에셋만 받는다(29.7절 a2-D4).** 게임에서는 담는 패키지의 Hard 의존이 먼저 상주하므로 맞다. 편집 World는 저작 패키지를 편집 세션이 읽고 AssetManager를 거치지 않는다. 그래서 값이 든 `var Icon: Texture?` 필드는 레벨을 열 때 거부되고(InvalidArgument), Details에서 고른 에셋도 거부된다. 쿠킹의 임시 Registry도 같다.
- **쿠킹에는 AssetManager가 없다.** 에셋 리터럴·`Soft.Load`를 쓰는 모듈은 anchor 링크가 거부되고, 그 프로그램의 Sparks 클래스가 든 레벨은 모두 쿠킹에 실패한다.
- **쿠킹 키가 리터럴의 답을 모른다.** 클래스 키는 모듈의 `contentHash`다. 경로 글자는 들어가지만 그 경로가 가리키는 AssetId는 들어가지 않는다. 같은 경로에 다른 에셋을 두면 클래스 기본값이 바뀌는데 키는 그대로다.

### 38.2 결정

- **ea-D1 조회는 AssetManager에 묻는다.** bridge는 `Loader()` 대신 `AssetManager::FindByPath`·`AssetType`을 부른다. 매니페스트 모드의 답은 같다. 원천 모드(Tryout·셸)는 색인 답이다. `AlreadyExists`(같은 경로 둘)는 "could not be looked up" 사유다.
- **ea-D2 편집 조회 `ScriptAssetLookup`(ScriptAssets 공개 interface).** `FindByPath(path)`·`AssetType(asset)` 둘이다. AssetManager 없이 저작 색인으로 답한다.
  - `ScriptAssetBridge(AssetManager* assets, const ScriptAssetLookup* editing = nullptr)`와 `ScriptProgramBridges::editAssets`로 받는다. null이 아니면 그 bridge는 **편집 모드**다. 따로 켜는 값은 두지 않는다(모드와 조회가 어긋나는 조합이 없다).
  - 합류 host(`OpenJoined`)는 parent의 `bridges_`를 그대로 쓰므로 레벨 사본·쿠킹 레벨도 편집 모드다.
- **ea-D3 편집 모드의 규칙.**
  - 리터럴·`Assets.Find`의 조회는 편집 조회가 답한다(AssetManager가 있어도 — 원천을 켜지 못한 셸에서도 같은 답이다).
  - `Soft.Load`·`Assets.LoadAll`은 AssetManager가 없어도 링크된다. AssetManager 없이 부르면 요청은 바로 실패로 끝난다(`Error.LoadFailed`와 Warning). 편집 World는 수명 hook을 돌리지 않으므로 보통 불리지 않는다(`on Validate`는 돈다).
  - **엔진 쓰기는 상주를 요구하지 않는다.** 에셋 표의 미해석 칸(29.32절 c4-D3)을 만든다. 로드도 lease도 없다. 객체가 필요한 자리는 지금처럼 `ResolveAsset`이 상주를 요구한다.
  - 타입은 편집 조회로 대조한다. 대상의 파생이 아니면 지금과 같은 Warning과 거부다.
  - 색인에 없는 에셋(지워짐, 같은 id 둘)은 Warning 한 줄 뒤 **받는다**. 거부하면 Actor를 읽지 못하고, 비우면 저장할 때 참조를 잃는다. 게임에서는 지금처럼 거부된다. 조회의 그 밖의 오류(할당·스레드)는 거부다.
  - 칸 키는 받은 id 그대로다. 저작 데이터는 원본 id를 담는다(29.38절 c6-D1의 판 id는 로드 결과에만 나온다).
- **ea-D4 색인 구현 `ScriptAssetIndexLookup`(ScriptLevelHooks).** `AssetIndex`를 빌려 답한다. 경로는 `ParseLogicalPath`로 읽는다(실패는 InvalidArgument, 할당 실패는 그대로). 셸과 asset-cook이 함께 쓴다. 색인은 살아 있는 객체라 새로 만든·옮긴 에셋이 다음 링크에 바로 보인다.
- **ea-D5 셸 연결.**
  - `ShellSparksEditScripts::Start`·`StartProgram`의 `AssetManager*` 인자를 `ShellSparksEditAssets{manager, lookup}`로 바꾼다. 셸은 `sceneConnection.Manager()`(없으면 null)와 셸 에셋 색인의 `ScriptAssetIndexLookup`을 준다.
  - `Start`를 `sceneConnection.Start` 바로 뒤로 옮긴다. AssetManager가 그때 생기고, 셸 알림 서비스도 이미 붙어 있어 프로그램 읽기 실패 알림이 보인다(지금은 붙기 전이라 버려졌다). 첫 레벨은 프레임 루프에서 열리므로 순서는 여전히 레벨보다 먼저다. Tryout은 binder를 Play 때 찾는다.
  - 파괴 순서는 그대로 맞다: 레벨 재료 → `ShellSparksEditScripts`(bridge가 lease를 놓음) → `ShellSceneConnection`(AssetManager).
  - "셸 AssetManager가 아직 없다" 알림(`Shell.Sparks.EditAssetsUnavailable`)과 32.128절 S1·N1의 판정, `MissingManagerRefusals`·`RefusedAssetsWithoutManager`를 걷는다. 이제 에셋 리터럴 거부는 고칠 수 있는 원인(없는 경로·타입 다름)이라 다른 묶기 실패와 같다: b-D7 알림과 다시 세움 표지.
- **ea-D6 쿠킹 연결(EI6f3b4).**
  - `ScriptCookScripts::Start`가 `const AssetIndex&`를 받는다. asset-cook은 세션 서비스의 색인을 준다. host는 편집 모드이고 AssetManager는 없다.
  - 쿠킹 링크 거부 문구의 "(asset literals are not supported when cooking yet — EI6f3b4)"를 걷는다. 없는 경로를 쓰는 리터럴은 원인 사유가 든 Error다.
- **ea-D7 클래스 키.** `ScriptClassKeys::Build(program, lookup)`가 모듈마다 에셋 리터럴 참조(`BytecodeRefKind::Literal`이고 id가 0이 아닌 것 — 29.16절 a3c2-D1)의 경로를 조회해 AssetId를 적어 둔다. 키는 모듈마다 `(경로, contentHash)` 뒤에 `U32(리터럴 수)`와 참조 순서대로 AssetId 16 byte다. 못 찾은 경로는 빈 id다. lookup이 null이면 모두 빈 id다. 조회는 `Build`에서 끝나므로 `WriteClassKey`는 지금처럼 아무 스레드에서나 된다.
  - 키 모양이 바뀌어 Sparks 클래스가 든 레벨은 한 번 다시 쿠킹된다.
- **ea-D8 문구.** 링크 거부 사유 "no cooked asset has the path"를 "no asset has the path"로 바꾼다. 편집·쿠킹에서는 쿠킹한 에셋을 찾는 것이 아니다.

### 38.3 하지 않는 것

- 편집 World에서 에셋 값의 객체를 미리 로드하지 않는다. 화면에 보이는 것은 엔진 컴포넌트가 자기 소프트 참조로 로드한다(`ComponentAssetLoader`).
- 에디터 안 쿠킹(`EditorAssetSourceHost`)의 Sparks 레벨은 32.129절 후속 그대로다.

### 38.4 시험

- **ScriptAssets:**
  - `ScriptAssets_EditWritesKeepUnloadedAssets`: 편집 모드·AssetManager 없음. 상주가 아닌 에셋을 필드·struct 멤버·배열 원소에 쓰면 엔진 읽기가 그 id다. 타입이 다르면 거부하고 값이 그대로다. 색인에 없는 id는 Warning 뒤 유지된다. 빈 참조는 `T?`에서 없음이고 배열 원소에서는 거부다.
  - `ScriptAssets_EditLiteralsUseLookup`: AssetManager 없이 Soft·하드 리터럴이 편집 조회로 링크된다. 없는 경로·타입 다름·경로 규칙 위반은 사유와 함께 거부다. AssetManager가 있어도 편집 조회의 답을 쓴다.
  - `ScriptAssets_EditLoadsFailWithoutManager`: `Soft.Load`가 링크되고 부르면 `LoadFailed`로 끝난다(fault 없음).
  - `ScriptAssets_SourceModeFindsUnpreparedAssets`: 준비자가 있는 AssetManager에서 로더 표에 없는 에셋의 리터럴이 링크된다(ea-D1 — Tryout 회귀).
- **ScriptLevelHooks:** `ScriptAssetIndexLookup_Answers`(경로·대소문자·없음·규칙 위반·타입), `ScriptCookScripts_AssetLiterals`(색인에 있는 에셋은 링크, 없으면 Error 하나와 host 없음), `ScriptClassKeys_FollowsLiteralAssets`(같은 프로그램에서 경로의 AssetId가 바뀌면 그 모듈을 닫힘에 둔 클래스만 키가 바뀐다).
  - `ScriptLevelAssets_HardFieldLoadsInGame`: 저작한 하드 필드(`ScriptPack?`)가 쿠킹 레벨의 Hard 의존이 되어, 게임 World가 레벨을 읽을 때 에셋이 상주하고 필드 값이 그 id다(`T?` 칸에는 `LazyLoad`가 없다 — 25장 c-D2).
- **EditorFramework:**
  - `ShellSparksEditScripts_AssetFieldsSurviveReopen`: 프로젝트에 ScriptPack 에셋을 두고, 하드 필드(`ScriptPack?`)와 Soft 리터럴 기본값이 있는 Actor를 편집 World에 만든다. 필드에 에셋을 쓰고 저장·닫기·다시 열기 뒤에도 같은 id이며 레벨이 읽기 전용이 아니다.
  - `ShellSparksEditScripts_BindFailureNotifiesOnce`의 에셋 경우를 "없는 경로"로 바꾼다(묶기 실패 글과 표지). 그 경로에 에셋을 만들고 다시 세우면 묶인다.
