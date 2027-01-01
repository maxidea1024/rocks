# Sparks 출시 — 쿠킹·서명·eval 정책 (EI9)

> 상태: 설계 초안(2026-12-23). 구현 전이다. 언어 쪽 규칙은 [Sparks 언어](SparksLanguage/README.ko.md) 12.3·12.6–12.8절, 매니페스트는 [에셋 시스템](AssetSystem/README.ko.md) 10절, 서명은 [콘텐츠 서명](ContentSigning.ko.md)이 정본이다. 연동 요구 SE-A4·SE-B6·SE-B9를 닫는다.

## 1. 지금 상태와 문제

- 게임 타깃을 빌드하면 `sparks build`가 `<out>/Sparks/Program.sparkprogram.json`과 `.sparkc`를 만들고, `ScriptGameSubsystem`이 실행 파일 기준 상대 경로에서 그 낱개 파일을 읽는다.
- 낱개 파일은 쿠킹 매니페스트에 없다. Release는 매니페스트 항목이거나 실행 파일 안에 있는 콘텐츠만 읽어야 하므로(콘텐츠 서명 1절) 지금 배치는 규칙 위반이다. `.sparkc`를 바꿔 넣어도 서명 검증에 걸리지 않는다.
- 프로그램 목록의 `fileHash`는 섞인 읽기를 찾는 값이다. 목록도 함께 바꿀 수 있으므로 변조 방어가 아니다.
- `ScriptEval`·`ExternalModules` 정책 상수와 외부 모듈 서명 봉투가 없다.

## 2. 결정

| 코드 | 질문 | 결정 | 버린 안 |
|---|---|---|---|
| SR-D1 | 출시 스크립트를 어디에 두나 | 쿠킹 매니페스트의 비에셋 산출물 하나다(`CookArtifactKind::ScriptProgram` = 2). 콘텐츠 서명이 그대로 덮고, 스크립트만 고친 패치도 새 봉투로 배포한다 | 실행 파일에 목록 해시를 넣기(스크립트 패치마다 실행 파일 배포), 모듈마다 에셋 패키지(에셋이 아닌데 AssetId·의존을 지어내야 한다) |
| SR-D2 | 파일 단위 | 프로그램 전체를 묶음 파일 하나(`.sparkpack`)로 쓴다. 적재는 언제나 전체 묶음 단위다 | 모듈마다 파일(열기 횟수와 매니페스트 행이 모듈 수만큼 늘고, 부분 적재를 쓰는 곳이 없다) |
| SR-D3 | 서버·클라이언트 코드 제거 | 산출물의 형식 칸(formatId)에 제거 구분을 둔다: `ALL`·`NO_SERVER`·`NO_CLIENT`. 쿠킹 결과 하나가 여러 타깃의 프로그램을 담고 실행 파일이 자기 것을 고른다 | 타깃마다 따로 쿠킹(에셋 쿠킹이 같은데 두 번 한다) |
| SR-D4 | 어느 것을 읽나 | Release는 매니페스트의 묶음만 읽는다. Debug·Development는 `script.program_file`(또는 기본 경로)에 목록이 있으면 그것을 읽고(핫 리로드), 없으면 매니페스트 묶음을 읽는다. 읽은 곳을 로그 한 줄로 남긴다 | 두 곳을 합치기 |
| SR-D5 | Release에서 낱개 목록을 만나면 | 매니페스트에 묶음이 없는데 실행 파일 옆에 목록이 있으면 시작에 실패한다(`--sparks-program` 없이 쿠킹한 것이다). 둘 다 없으면 스크립트 없는 게임이다 | 낱개 파일을 읽기(서명 우회), 조용히 빈 프로그램으로 시작 |
| SR-D6 | 정책 상수의 자리 | `TargetRules.ScriptEval`·`ExternalModules`다. 기본은 Release `Off`, 그 밖 `DevOnly`(SD4). 빌드가 링크할 모듈을 정하고, 값은 빌드 정보 TU(`build::CurrentScriptPolicy()`)로 실행 파일에 넣는다 | CVar만(출시 실행 파일에 컴파일러가 남는다), 매크로(엔진 라이브러리가 정책마다 달라져 설치 SDK로 빌드하는 게임이 정책을 고를 수 없다) |
| SR-D7 | 외부 모듈 봉투 | RSIG와 같은 배치·검증 순서를 쓰고 magic(`RSMD`)과 서명 label(`rocks.sparks-module.v1\0`), 신뢰 키 목록이 다르다. 봉투 처리 코드는 하나이고 이 셋을 인자로 받는다 | 봉투 코드 복제 |
| SR-D8 | 모듈 키와 콘텐츠 키 | 신뢰 키 목록이 따로다. 콘텐츠 키로 서명한 모듈도, 모듈 키로 서명한 매니페스트도 거부한다 | 공용 키 |
| SR-D9 | source eval의 컴파일러 | 정책이 `Off`가 아닌 타깃만 `SparksCompiler`를 링크한다. eval은 게임의 선언을 읽어 모듈 하나를 컴파일한다(8.2절). 디버거의 probe 컴파일과 같은 bytecode 경로다 | 별도 해석기 |
| SR-D10 | 함수 본문의 `Asset("...")`는 누가 쿠킹 대상과 상주로 만드나 | 하드 리터럴은 그 클래스가 든 레벨·셀의 Hard 의존이다. 쿠커가 처리기에 묻고(`AppendCookDependencies`), 레벨 처리기는 스크립트 공급(`LevelScriptClassKeySource::AppendClassAssets`)에 묻는다. 묶음에 실린 모든 에셋 리터럴(Soft 포함)은 쿠킹 뿌리다 | 저장할 때 레벨에 적기(스크립트만 고치면 낡는다), 모듈 단위 수집(쓰지 않는 클래스의 에셋까지 상주한다), 프로그램 전체를 상주시키기 |
| SR-D11 | 하드 의존 예산의 대상 | 언어 7.2절 그대로 prefab과 PrimaryAsset이다. 스크립트만의 규칙이 아니라 쿠킹 결과 전체의 검사다 | 스크립트 클래스마다의 예산(에셋을 쥐는 것은 클래스가 아니라 패키지다) |
| SR-D12 | 외부 모듈의 단위와 이름 | Sparks 패키지 하나다. 모듈 이름은 그 패키지 이름이다. 봉투의 scope, 신뢰 목록의 하한, 적재 요청이 모두 이 이름을 쓴다 | 패키지 여러 개를 한 꾸러미에(권한과 unload 단위가 흐려진다) |
| SR-D13 | 꾸러미에 ID manifest를 넣나 | 넣지 않는다. 타입 ID는 이미 bytecode 안에 있고, manifest는 모듈 작성자의 소스에 남는다 | 함께 넣기(같은 사실이 두 곳에 있어 어긋날 수 있다) |
| SR-D14 | 무엇의 interface hash를 대조하나 | 꾸러미를 만들 때 목록에 있던 다른 패키지의 모든 모듈이다. bytecode에는 import 목록이 없고, 기반 클래스를 거친 간접 의존도 배치를 바꾸므로 직접 쓴 것만 적으면 틀린다 | 참조 표에서 찾은 직접 의존만 |
| SR-D15 | 권한 판정에 쓸 정보를 어디에 두나 | 기능을 노출하는 자리에 분류를 적고, 적지 않은 것은 외부 모듈에 열지 않는다. 엔진 함수는 이미 있는 `ScriptEffects`의 `io`를 실행 시점까지 싣는다 | 금지 이름 목록(새 기능을 더할 때 빠뜨리면 조용히 열린다), 허용 이름 목록(다른 모듈의 이름을 한곳에 모으고 이름이 바뀌면 어긋난다) |
| SR-D16 | 적재한 모듈을 session에 어떻게 넣나 | 게임과 합친 프로그램의 reload다. 거부하면 앞 상태로 되돌리는 규칙과 프레임 끝 적용을 이미 갖고 있다 | 모듈마다 session(같은 World 객체를 두 VM이 나눠 가질 수 없다), `AddModules`(World가 묶인 동안 빼는 길이 없다) |
| SR-D17 | 외부 모듈은 어디서 시작하나 | manifest `services`다. World 도중에 더한 서비스는 다음 프레임 첫 단계에 만든다 | 진입 함수 규약(언어에 없는 새 규칙), 다음 World까지 기다리기(적재하고도 아무 일이 없다) |
| SR-D18 | 내리지 못한 모듈 | 한도 뒤 `Stuck`으로 두고 새 instance를 막는다. World가 바뀔 때 다시 시도한다 | 객체를 강제로 지우기(그 객체를 쥔 쪽이 해제된 타입을 본다) |
| SR-D19 | eval 컴파일이 게임의 선언을 어디서 얻나 | 빌드가 쓰는 선언 묶음이다(8.1절). 본문과 주석은 뺀다 | bytecode에서 되살리기(정보가 없다), 소스를 그대로 싣기(구현이 배포된다), 엔진 리플렉션만(게임의 클래스를 쓸 수 없다) |
| SR-D20 | eval의 예산 단위 | 명령어 수다 | 시간(기계와 부하에 따라 결과가 달라진다) |

확인이 필요한 정책 하나: 출시 구성에서 `ScriptEval=On`이나 `ExternalModules=On`을 허용하는 플랫폼은 마켓 규정 검토 뒤 정한다(SD4). 그때까지 빌드 규칙은 값을 받되 기본은 `Off`다.

## 3. 묶음 파일 `.sparkpack` v1

little-endian이고 문자열은 `u32 길이 | UTF-8`이다.

```
magic "SPPK" | formatVersion u32 = 1 | bytecodeVersion u32 | strip u32
| moduleCount u32 | module × moduleCount | dataBytes u64 | data | crc32 u32
module = path string | joins u32 | offset u64 | bytes u64 | hash (32)
```

- 모듈 순서는 적재 순서(프로그램 목록 순)다. `joins`가 1이면 앞 모듈과 같은 순환 묶음이고 0이면 새 묶음의 시작이다(첫 모듈은 0). 목록의 `cycle` 번호와 달리 떨어진 묶음을 적을 수 없다.
- `offset`은 data 시작 기준이고 앞 모듈의 끝을 8로 올림한 값과 같아야 한다. 빈틈 byte는 0이다. 그래서 같은 프로그램이면 byte가 같다.
- `hash`는 모듈 byte의 BLAKE3-256이다. 서명된 매니페스트가 파일 전체를 이미 묶으므로 방어가 아니라 진단용이다(어느 모듈이 깨졌는지).
- 상한: 모듈 65,536개, 경로 4,096 byte, 모듈 하나 64 MiB(지금 상한과 같다), 파일 1 GiB. 넘으면 쓰기는 `CapacityExceeded`, 읽기는 `CorruptData`다.
- 판정 순서: 길이와 magic → 형식·bytecode 버전(다르면 `Unsupported`) → crc32 → 칸(strip 값, 개수, 문자열, `joins` 값, 같은 `path` 둘, offset·bytes, data 길이, 빈틈 0) → 모듈마다 hash → 기존 `.sparkc` 읽기와 verifier(SD7 — 출시 빌드도 항상 한다).
- `bytecodeVersion`이 실행 파일과 다르면 모듈을 열기 전에 `Unsupported`이고, 메시지는 다시 쿠킹하라고 말한다.

## 4. 쿠킹

- `asset-cook --sparks-program=<목록>`을 세 번까지 받는다. 제거 구분이 서로 달라야 하며 같은 구분이 둘이면 사용법 오류다. 레벨의 Sparks 클래스 등록에는 `ALL`, `NO_SERVER`, `NO_CLIENT` 순으로 먼저 있는 것을 쓴다. 본문 제거는 클래스 schema를 바꾸지 않으므로(언어 14.7절) 어느 것을 써도 레벨 byte가 같다. 시험이 이것을 확인한다.
- 쿠커에 넣는 길은 문구(`.textcat`)와 같다: 명령의 Sparks 준비(`ScriptCookScripts`)가 목록마다 `ScriptProgram::Load` → `WritePack`으로 byte를 만들어 `CookProjectRequest::scriptPrograms`로 넘기고, 게시기 `PutScriptProgram`이 매니페스트 교체 전에 쓴다. 산출물 단계 표(`CookArtifactStage`)는 쓰지 않는다. 그 표는 모듈 시작 때 등록하는데 프로그램은 명령 인자이기 때문이다.
- 목록이나 모듈 파일을 읽지 못하면 명령이 실패한다. 지금은 경고를 남기고 Sparks 클래스가 든 레벨만 실패시키는데(ScriptRuntime 38장 R1·R3), 프로그램을 싣는 쿠킹에서는 스크립트 없는 결과가 조용히 게시되기 때문이다. 링크 거부(없는 태그·에셋 리터럴)는 지금 규칙을 그대로 둔다.
- 부분 쿠킹에 목록을 하나라도 주면 이전 매니페스트의 프로그램 행을 모두 버린다(다른 소스에서 만든 것과 섞이지 않게). 하나도 주지 않으면 이전 행을 이어받는다. 다만 그사이 사라진 에셋이 있거나, 대상에 Sparks 클래스를 고른 에셋이 있으면 이어받지 않고 실패한다(`IncompatibleCook`). 뒤의 것은 ScriptRuntime 54.8절에 있다. 이전 묶음이 그 에셋을 쓰는지 쿠커가 알 수 없고, 쓴다면 게임이 시작하지 못하기 때문이다. 목록을 주어 다시 쿠킹한다. 전체 쿠킹에 목록이 없으면 프로그램 없는 매니페스트다.
- 여러 목록의 모듈 경로·순서·묶음·원문 hash·interface hash가 서로 다르면 쿠킹 실패다(서로 다른 소스에서 만든 서버와 클라이언트를 한 쿠킹에 섞지 않는다). 보고는 처음 다른 모듈의 경로를 적는다.
- cookKey는 묶음 byte의 해시다. 파일 이름이 내용 주소라 같은 내용이면 다시 쓰지 않는다.
- 경로는 `Scripts/Project-<구분>-<hash 앞 16 hex>.sparkpack`이다. `AppendCookedArtifactPath`가 종류로 폴더와 확장자를 고른다. 지금 `Shaders/`만 정리하는 코드는 종류마다의 폴더를 정리한다.
- 매니페스트 형식 버전은 그대로다. 배치가 같고 종류 값만 늘기 때문이다(실행 파일과 쿠킹 결과는 함께 만든다). `ScriptProgram` 행의 형식 칸은 backend 표가 아니라 위 세 이름과 대조하고, 이름은 `Project`만 받는다. 그래픽 형식이 없는 전용 서버 프로필에서도 쓸 수 있다.

### 4.1 본문 리터럴의 의존

지금은 함수 본문의 `Asset("...")`가 어디에도 의존으로 적히지 않는다(ScriptRuntime 25장 c-D5가 쿠킹에 남긴 일). 쿠킹한 게임에서는 그 에셋이 쿠킹되지도 상주하지도 않아 쓰는 자리에서 실패한다.

- **클래스가 쓰는 하드 리터럴:** 클래스와 Sparks 기반 클래스의 모든 함수(초기화·hook·handler·메서드)에서 시작해 최상위 함수와 struct 메서드 호출을 따라가며 닿는 하드 리터럴이다. 함수가 만드는 소유 컴포넌트(`let Arm = Weapon()`)의 클래스와 그 기반 클래스도 넣는다. 소유 컴포넌트는 주인과 함께 생기고 레벨에는 주인만 적힐 수 있기 때문이다. 그 밖의 다른 클래스의 메서드로는 넘어가지 않는다. 그 인스턴스를 담는 패키지가 자기 의존으로 쥔다. 다른 모듈의 함수는 따라간다.
- 초기화 함수의 리터럴도 넣는다. 인스턴스가 값을 모두 바꿔도 기본값 에셋이 함께 상주한다(UE의 클래스 기본 객체와 같다).
- **레벨:** 본문에 든 클래스마다 위 에셋을 그 본문의 상주 의존에 더한다. 스트리밍 레벨은 셀마다 그 셀의 클래스 것만 더한다.
- **쿠커:** `CookProcessor::AppendCookDependencies(entry, out)`가 저장한 의존에 없는 Hard 의존을 준다. 대상 계산이 Hard로 따라가고 `CookTarget::added`에 두며, cookKey의 Hard 전파와 쿠킹 순서가 이 간선을 저장한 Hard와 같게 본다. 에디터 원천의 준비 폐포도 같다. 그래서 스크립트만 고쳐도 레벨을 다시 저장할 필요가 없다.
- **여러 목록:** 뺀 코드가 다른 묶음은 본문이 다르므로 묶음마다 모아 합친다. 레벨의 클래스 키에도 합친 목록이 든다. 그래서 묶음을 더하거나 빼도 셀마다의 몫이 옛것으로 남지 않는다.
- **뿌리:** 묶음에 든 에셋 리터럴 전부(Soft 포함)가 쿠킹 뿌리다(`CookTargetRequest::programAssets`). 부분 쿠킹도 같다. 색인에 없는 경로는 명령 실패이고 모듈과 경로를 적는다. 쿠킹에서 뺀 에셋(NeverCook·에디터 전용)을 가리키면 쿠킹 오류다. 실행 중에 만든 경로(`Assets.Find`)는 알 수 없으므로 `alwaysCook`에 넣는다.
- 위 규칙은 레벨 본문에 저장된 클래스만 본다. 실행 중에 생기는 클래스와 prefab은 4.1.1절이 맡는다.

#### 4.1.1 실행 중에 생기는 클래스의 상주(EI9a6)

묶음의 하드 리터럴은 모두 쿠킹 뿌리이므로 에셋이 빠지지는 않는다. 남는 문제는 쓰는 순간에 상주하는지다. 레벨 본문의 클래스 표에 나타나지 않고 생기는 Sparks 클래스는 셋이다.

- **필드로 고른 클래스:** `World.SpawnActor(type)`·`actor.AddComponent(type)`의 `Class<T>` 값이다. 스크립트에는 이 값을 만드는 식이 없다. 값은 저장한 필드에서만 온다.
  - 본문 인코딩이 null이 아닌 ClassRef 값을 모은다(Core `FieldCodecHooks::NoteClassReference` → `WorldBodyEncodeResult::classUses` — 정렬·중복 없음, EditorOnly 필드 제외). 배치 override의 payload 값도 같다.
  - 레벨은 이것을 저장해 `Level.BodyType` 태그에 더한다(배치가 더하는 노드 타입과 같은 길 — `placementTypes`). 그래서 cookKey와 `AppendCookDependencies`가 이 클래스를 이미 본다.
  - 쿠킹은 본문·셀마다 자기 `classUses`의 클래스가 쓰는 에셋을 상주 의존에 더한다.
- **`WorldService`:** World마다 레벨보다 먼저 만들어지므로 레벨 의존으로는 늦다. `ScriptGameSubsystem`이 초기화하며 모든 service 클래스(기반 포함)의 하드 에셋을 동기로 올려, 엔진이 끝날 때까지 쥔다. 목록은 실행 중에 bytecode에서 구한다(`ScriptAssetUses::AppendServiceAssets` — 쿠킹한 묶음과 개발용 목록이 같은 규칙이고, 묶음 형식에 칸을 더하지 않는다). 하나라도 올리지 못하면 시작 실패이고, 에셋마다 원인을 Error 로그로 남긴다. reload가 프로그램을 바꾸면 그 프레임 끝에 새 목록으로 바꿔 쥔다. 이때 올리지 못한 것은 로그만 남기고 돈다.
- **Tryout의 레벨 사본:** Tryout은 편집 World를 복사해 열므로 패키지 의존이 없다. `EncodeLevelForTryout`이 본문 타입, 본문·배치의 값이 고른 클래스를 `TryoutLevelBody::classTypes`에 담는다. 배치한 prefab이 만드는 클래스는 세션이 prefab을 해석해 더한다(Prefab [38장](Prefab/38-Pf10Stages.ko.md) 16.45.16절). 세션은 레벨을 준비하기 전에 `ScriptGameSubsystem::HoldClassAssets`로 그 에셋을 쥔다. 올리지 못한 에셋은 로그로 남기고 레벨을 연다.

위 규칙이 생기기 전에 저장한 레벨은 고른 클래스가 태그에 없으므로 한 번 다시 저장한다. 레벨과 prefab이 아닌 에셋이 저장한 Sparks 클래스(행동 트리의 스크립트 task 노드 등)도 같은 규칙을 따르며, 역시 한 번 다시 저장해야 태그가 생긴다. 설정이나 맵 열기 인자가 고른 director의 에셋은 director를 만들기 직전에 올린다(ScriptRuntime 54.8절).

prefab 안의 Sparks 클래스도 같은 규칙을 따른다. 임시 Registry에 runtime을 묶는 방법과 prefab의 쿠킹 키·상주 의존·고른 클래스는 ScriptRuntime [54장](ScriptRuntime/54-EI11.ko.md)(EI11)이 정한다. 에디터 에셋 원천은 준비 스레드에서 쿠킹하므로 자기 TypeRegistry와 자기 스크립트 host를 둔다(EI11b). 이것이 있어야 Tryout이 Sparks 클래스가 든 하위 레벨과 prefab을 연다.

### 4.2 하드 의존 예산

- 프로필 `hardDependencyBudgetKb`(0이면 검사하지 않음 — 기본)다. PrimaryAsset과 prefab마다 자신과 Hard 의존 폐포의 쿠킹 패키지 크기를 합하고, 넘으면 쿠킹 오류 `HardDependencyBudgetExceeded`다. 폐포에서 여러 번 닿는 에셋은 한 번만 센다. sidecar는 필요할 때 읽으므로 세지 않는다.
- 최종 매니페스트를 보므로 부분 쿠킹에서 재사용한 항목도 검사한다. 넘으면 게시하지 않는다.
- 오류 로그에는 에셋, 합계, 한도와 큰 순서로 에셋 다섯을 적는다.
- 어느 타입을 보는지는 처리기(`CookProcessor::BudgetsHardDependencies`)가 답한다. prefab 처리기가 참이다. PrimaryAsset은 타입과 무관하게 본다.
- prefab에는 닫힘의 에셋 수를 보는 쿠킹 경고 `PrefabDependencyBudget`(prefab 29장 C7)이 이미 있다. 그 경고는 그대로 둔다. 수는 참조 구조의 신호이고, 이 예산은 실제 메모리의 한도다.
- 프로필 칸은 출력 설정 hash에 든다. 그래서 한도를 바꾸면 다시 쿠킹한다(머티리얼 셰이더 job 상한과 같다).
- 소프트 대상의 chunk 배정은 쿠커에 chunk가 생긴 뒤에 한다(지금은 없다).

## 5. 실행

- `ScriptProgram::LoadPack(Span<const uint8>, StringView name, reason)`을 더한다. 읽은 결과는 `Load`와 같은 객체이고 `ModuleFile`은 `<묶음 이름>:<모듈 경로>`다.
- `EngineAssetsSubsystem`이 연 매니페스트에서 `FindArtifact(ScriptProgram, "Project", 구분)`을 찾는다. 구분은 Client 타깃이 `NO_SERVER`, Server 타깃이 `NO_CLIENT`이고, 그 행이 없으면 `ALL`을 쓴다(뺀 코드가 없는 프로그램은 어디서나 돈다). 파일 byte는 크기와 해시를 매니페스트와 대조한 바로 그 버퍼를 읽는다.
- 개발 구성에서 `script.program_file`로 정한 목록이 없으면 묶음으로 넘어가지 않고 실패한다. 기본 경로에 목록이 없을 때만 묶음을 읽는다. 둘 다 없으면 스크립트 없는 게임이고, 나중에 목록이 생기면 `ReloadProgram`이 읽는다.
- 읽을 곳을 정하는 규칙은 `ChooseScriptProgram` 함수 하나다. 구성과 타깃이 인자여서 전 조합을 한 실행 파일로 시험한다.
- 매니페스트에 스크립트 행은 있는데 이 실행 파일이 돌릴 수 있는 구분이 없으면 `Unsupported`로 시작에 실패하고, 있는 구분과 필요한 구분을 적는다.
- Release 빌드에는 낱개 목록을 읽는 길이 없다. `script.program_file`이 설정돼 있으면 무시하지 않고 시작에 실패한다.
- 묶음으로 시작한 게임은 구성과 상관없이 `ReloadProgram`을 `Unsupported`로 거부한다. Release 빌드는 언제나 그렇다. 콘텐츠 패치는 다음 시작 때 적용한다.
- ScriptGame은 EngineAssets를 선택 의존으로 이미 본다. 에셋 Subsystem이 없는 실행 파일의 Release는 스크립트 없는 게임이고, 옆에 목록이 있으면 SR-D5로 실패한다.

## 6. 정책 상수

| `TargetRules` | 값 | 기본 |
|---|---|---|
| `ScriptEval` | `Off`·`DevOnly`·`On` | `DevOnly` |
| `ExternalModules` | `Off`·`DevOnly`·`Signed`·`On` | `DevOnly` |

- 구성과 합친 결과가 `build::CurrentScriptPolicy()`다(Core `Core/Build/BuildInfo.h`): `eval`(bool)과 `externalModules`(`None`·`Signed`·`Unsigned`). `DevOnly`는 Release에서 없음이고 그 밖에서는 `On`과 같다. `Signed`는 개발 구성에서도 서명한 모듈만 받는다(출시할 규칙 그대로 시험한다).
- 정책이 뺀 기능의 모듈(`ScriptEval`·`ScriptModules`)과 `SparksCompiler`에 Game·Client·Server 타깃이 닿으면 빌드 오류다. 오류는 닿은 경로를 적는다. Editor와 Program(도구·시험)은 스크립트를 컴파일하는 것이 일이라 검사하지 않는다.
- 정책이 넣은 기능의 모듈은 빌드가 주 실행 파일에 링크한다(`ScriptPolicies.LinkFeatures`). 켠 플러그인 모듈과 같은 칸(`NativeModuleInput.PluginModules`)을 쓰므로 실행 파일이 의존을 적지 않아도 링크되고 모듈 표에 실린다. ScriptGame에 닿는 Game·Client·Server 실행 파일만 바꾼다. 이미 닿는 모듈은 그대로 둔다. ScriptGame은 있는데 기능의 모듈이 없으면(그 모듈 없이 만든 설치 SDK) 빌드 오류다.
- 실제로 켜는 것은 부팅 CVar `sparks.eval.enabled`·`sparks.modules.enabled`(기본 거짓)다. CVar와 콘솔 명령은 기능의 모듈이 등록하므로 그 모듈이 없는 실행 파일에는 없다. 모듈은 링크됐지만 정책이 없음인 실행 파일(직접 의존한 Program 등)에서 참이면 시작 때 Error 한 줄이다.
- Release Game·Client·Server가 매니페스트 밖 입력을 받는 정책이면 빌드가 경고 한 줄을 낸다(타깃 결정 기록을 요구한다).
- 도구 빌드 ID의 원문에 `script-policy` 줄을 더한다(정책만 다른 두 실행 파일의 ID가 갈린다).
- 게임 Editor 타깃은 정책을 바꿀 수 없다. 빌드 정보가 SDK Editor 변형의 Core 공유 라이브러리에 있어 바꿔도 효과가 없으므로 거부한다.

## 7. 외부 모듈

### 7.1 꾸러미 `.sparkmod` v1

```
magic "SPMD" | formatVersion u32 = 1 | name string | gameModuleCount u32 | gameModule × gameModuleCount
| packBytes u64 | pack | crc32 u32
gameModule = path string | interfaceHash (32)
```

- `pack`은 3절의 묶음 그대로다. 고른 패키지의 모듈만 담고, 적재 순서와 순환 묶음은 프로그램 목록과 같다.
- 게임 모듈 표는 경로 byte 순이고 같은 경로는 하나다(SR-D14). 그래서 게임 쪽 적재 순서가 바뀌어도 꾸러미 byte는 같다. 묶음과 표에 같은 경로가 있으면 거부한다.
- 상한: 파일 256 MiB, 이름 128 byte(영문 대문자로 시작하는 ASCII 식별자), 게임 모듈 65,536개.
- 판정 순서: 크기 → magic → 형식 버전(다르면 `Unsupported`) → crc32 → 이름 → 표 → 묶음(3절의 순서) → 모듈이 하나 이상 → 겹치는 경로.
- 만들기: `RocksCommandlet script-module pack <프로그램 목록> <out.sparkmod> --module <패키지>`. 목록은 모듈 패키지와 그것이 쓰는 게임 패키지만으로 `sparks build --program`이 쓴 것이다. `script-module info`는 꾸러미를 확인하고 모듈과 게임 모듈 표를 적는다.
- 코드는 Runtime 모듈 `ScriptModules`의 `ScriptModulePackage`다. `ScriptProgram`은 목록의 패키지 이름을 기억하고(`ModulePackage`) 한 패키지만 고른다(`SelectPackage`).

### 7.2 봉투 `.rsmd`

- `Signed`에서는 꾸러미를 봉투로 싸야 한다. 배치와 검증 순서는 콘텐츠 서명 3·4절 그대로이고 magic `RSMD`, label `rocks.sparks-module.v1\0`, 뒤가 꾸러미 byte다.
- 배치와 검증 코드는 AssetRuntime `SignedEnvelope` 하나다. 종류(`SignedEnvelopeFormat`)가 magic·label·상한을 정하고, 콘텐츠 봉투와 모듈 봉투는 자기 종류로 부르는 얇은 함수다.
- scope = SHA-256(productId ‖ 0 ‖ channel ‖ 0 ‖ 모듈 이름). `contentVersion` 하한은 모듈 이름마다 신뢰 목록에 둔다.
- 검증한 꾸러미 안의 이름이 요청한 이름과 같아야 한다.
- 서명 도구는 `content-sign sign-module`·`verify-module`이다. 키 처리와 비밀번호 파일 규칙은 `content-sign sign`과 같다. `sign-module`은 꾸러미를 실행 쪽과 같은 코드로 읽어 본 뒤에만 서명하고, 이름은 꾸러미에서 가져온다. `verify-module`은 `--module`을 받아 엔진과 같은 순서로 본다.

### 7.3 적재 순서와 권한

- 신뢰 목록은 실행 파일 안에 있다(`ScriptModulesSubsystem::SetModuleTrust`). 콘텐츠 키와 다른 목록이고, 등록 방식과 실패 규칙은 `SetContentTrust`와 같다. 키마다 권한을, 모듈 이름마다 `contentVersion` 하한을 적는다. 하한이 없는 이름의 하한은 0이다.
- 적재 순서: 정책과 CVar → 봉투(서명한 파일) → 꾸러미 칸(verifier와 의존 표 포함) → 이름 → 이미 있는 이름 → 게임 모듈의 interface hash와 의존하는 외부 모듈의 권한 → 권한 → reload 요청. 앞 단계가 실패하면 뒤를 하지 않고, 실패는 아무것도 남기지 않는다.
- 파일 앞 4 byte가 `RSMD`면 봉투, `SPMD`면 서명 없는 꾸러미다. 서명 없는 꾸러미는 `externalModules`가 `Unsigned`일 때만 받는다. 봉투는 언제나 검증하고, 검증에 실패한 봉투를 서명 없는 꾸러미로 낮춰 받지 않는다.
- 오류 코드: CVar가 꺼졌거나 정책이 거부하면 `PermissionDenied`, 봉투인데 신뢰 목록이 없으면 `InvalidArgument`, 이름이 이미 있으면 `AlreadyExists`다. 나머지는 봉투·꾸러미 읽기의 코드 그대로다.
- 권한 판정에는 ScriptHost가 필요하다. 엔진 함수의 타입 등록도 있어야 하므로 World가 묶여 있을 때만 판정한다. 첫 World 전이나 World 사이에 넣은 모듈은 `Loading`에 머물고, World가 묶인 뒤 첫 프레임 끝에 판정하고 요청한다.
- interface hash가 다르거나 그 모듈이 게임에 없으면 `Unsupported`이고 모듈 경로를 적는다. 다른 외부 모듈이 선언한 것도 같은 규칙으로 맞춰 본다. 그러면 그 외부 모듈에 의존한다고 기록한다.
- bytecode가 쓰는 다른 모듈의 경로(참조·기반 클래스·타입 표·필드 타입의 `<경로>:`)는 꾸러미 안이나 의존 표에 있어야 한다. 없으면 `CorruptData`다. 표를 믿고 건너뛰면 옛 interface의 bytecode가 견주지 않은 채 묶인다.
- 외부 모듈은 자기보다 권한이 많은 외부 모듈에 의존할 수 없다(`PermissionDenied`). 권한 없는 모듈이 그 모듈의 함수를 거쳐 저장 같은 기능을 쓰는 것을 막는다.
- 권한은 `ScriptPermissions` 비트 셋이다. `None`이 언어 12.8절의 `ModSafe`다. 서명 없는 모듈은 언제나 `None`이다.

| 분류(`ScriptAccess`) | 필요한 권한 | 대상 |
|---|---|---|
| `World` | 없음 | World 안의 상태, 입력 읽기, 시간, 에셋 읽기, CVar 읽기 |
| `Storage` | `Storage` | `Saves` 함수, 효과 `io`를 적은 엔진 함수, `@save` 필드 |
| `Configuration` | `Configuration` | `Settings.Get`, `@cvar` 필드 |
| `Network` | `Network` | `@net` 필드, `@rpc` 송신 |
| `Unspecified` | 어떤 권한으로도 안 됨 | 분류를 적지 않은 기능, 치트·편집기 함수 |

- 분류는 노출하는 자리에 적는다. host 언어 함수·언어 이벤트·host 정의 함수는 등록 서술자의 `access` 칸이고, 엔진 함수는 `ScriptEffects`의 `io`가 `FunctionFlags::ScriptIo`로 실행 시점까지 간다. 등록하는 기능은 분류를 적지 않으면 외부 모듈에 열리지 않는다(SR-D15). 엔진 함수와 엔진 이벤트는 노출 자체(`ScriptCallable`·`ScriptAssignable`)가 World 안의 기능이라는 선언이고, 파일이나 장치에 닿는 함수만 `io`를 적는다. 클래스의 override가 적은 효과도 interface 함수의 효과와 합쳐 본다.
- 판정은 `ScriptHost::CheckModuleAccess`가 bytecode의 참조 표와 선언 표로 한다. 표에 없는 기능은 bytecode가 부를 방법이 없으므로(verifier가 참조 번호를 본다) 실행 중에 다시 보지 않는다.
- 모듈이 게임의 Sparks 함수를 부르는 것은 막지 않는다. 그 함수가 저장을 한다면 게임이 연 기능이다.
- `@cheat`는 아직 bytecode에 표가 없고 실행 중에 부를 길도 없어 판정하지 않는다. 치트 표를 만드는 단계가 이 판정에 `@cheat`를 더한다. `@rpc` 수신 표(EI7b)도 같다.

### 7.4 프로그램 합치기

- 외부 모듈을 넣고 빼는 것은 reload다. 게임 프로그램과 적재한 꾸러미들을 합친 프로그램 하나를 만들고(`ScriptProgram::Merge`), session에 전체 목록으로 reload를 요청한다. 적용은 프레임 끝이다. 합친 프로그램은 모듈 객체를 함께 쥐므로 바뀌지 않은 모듈은 reload가 건드리지 않는다.
- 순서는 게임, 그다음 적재한 순서의 꾸러미다. 모듈 경로가 겹치면 `AlreadyExists`이고 두 쪽의 이름을 적는다(경로에는 패키지 접두어가 없다). 뺀 코드(`strip`)가 게임과 다르면 `Unsupported`다.
- `ScriptProgramHost`는 게임 쪽과 외부 쪽을 따로 쥔다. 대기 요청이 거부되면 둘 다 요청 전으로 남는다. 맵을 옮기는 사이에 남은 요청은 다음 World를 묶은 직후에 적용한다. 그래서 등록할 수 없는 모듈은 그 reload만 거부되고 World는 이전 프로그램으로 열린다. 게임 쪽 reload(`ReloadProgram`)는 외부 쪽을 다시 합쳐 요청한다.
- 게임 쪽 reload가 적재한 외부 모듈이 쓰는 interface를 바꾸면 그 reload를 거부하고, 먼저 내릴 외부 모듈을 적는다. 옛 interface로 만든 bytecode를 새 게임에 묶지 않는다.
- 외부 모듈의 변경은 한 번에 하나만 적용한다. 앞의 것이 적용되거나 거부된 뒤에 다음 것을 요청 순서대로 처리한다.
- session은 빈 모듈 목록의 reload를 받는다. 스크립트가 없는 게임에서 마지막 외부 모듈을 내릴 때 쓴다. 게임 쪽 목록이 비면 거부하는 지금 규칙은 그대로다.

### 7.5 World 서비스

- 외부 모듈의 시작점은 패키지 manifest의 `services`다. World가 도는 중에 더한 서비스 클래스는 reload를 적용한 다음 프레임의 첫 스크립트 단계에 만들고, 이어서 `Start`를 부른다. 그 프레임에 시작하는 Actor가 서비스를 볼 수 있다. 프레임 끝에는 수명 hook을 돌리지 않으므로 그 자리에서 만들지 않는다. World가 아직 Play 전이면 `Start`는 `BeginPlay`가 부른다. 게임 쪽 hot reload가 더한 서비스도 같다.
- World 도중에 만든 서비스의 `Awake`·`Enable`이 실패하면 그 서비스만 끝내고 Error 한 줄을 남긴다. World는 계속 돈다. World를 시작할 때의 실패는 지금처럼 World 시작 실패다.

### 7.6 내리기

- 상태는 `Loading → Loaded → Unloading → 없음`이다. 한도 안에 내리지 못하면 `Stuck`이다.
- `Load`가 받아들인 뒤에 거부된 모듈(권한, 게임이 그사이 바뀐 interface, reload 거부)은 `Failed`로 남고 사유를 쥔다. 프로그램에는 없다. 같은 이름의 다음 `Load`가 대신하거나 `Unload`가 지운다. `Load`가 바로 돌려준 실패는 목록에 남지 않는다.
- 아직 reload를 요청하지 않은 `Loading`과 `Failed`는 `Unload`가 바로 지운다. reload를 요청해 적용을 기다리는 `Loading`의 `Unload`는 `Busy`다.
- 다른 외부 모듈이 의존하는 모듈은 내리지 않는다(`Busy`, 의존하는 모듈 이름을 적는다).
- 내리는 순서는 World가 끝날 때와 같다(`ScriptWorldSubsystem::EndModuleInstances` — 꾸러미의 모듈 경로를 한 번에 받는다). 먼저 그 모듈 클래스의 Actor와 다른 Actor에 붙은 컴포넌트의 파괴를 요청한다. 그 정리가 끝난 뒤에 host가 만든 스크립트 객체와 서비스를 끝낸다(`Disable`·`Destroy`). Actor의 정리 hook이 서비스를 쓸 수 있기 때문이다. 프레임마다 남은 instance를 다시 센다.
- instance가 0이 되면 World에 전체 수집을 한 번 요청하고, 끝낸 객체의 회수를 기다린다(`World::IsFullCollectionSettled`). 파괴한 객체도 회수할 때까지 클래스 등록을 쥔다. 회수 전에 모듈을 빼면 옛 클래스와 프로그램 세대가 남고, 같은 모듈의 다음 `Load`가 이름 충돌로 실패한다. 회수를 기다리는 프레임도 아래 한도에 센다.
- 회수가 끝나면 그 모듈을 뺀 reload를 요청한다. 적용되면 끝이다. reload가 거부되면 30프레임마다 다시 요청하고 그사이 다른 모듈을 처리한다. 120프레임 안에 끝나지 않으면 `Stuck`이고, 남은 객체의 클래스 이름과 수를 Error로 적는다. `Stuck`인 모듈은 새 instance를 만들 수 없고, World가 바뀔 때 다시 시도한다. 새 World는 내리는 중인 모듈의 서비스를 만들지 않는다.
- `Unloading`·`Stuck`인 모듈의 클래스로 만들기는 `ShuttingDown`으로 실패한다. Sparks에서는 `Error.ModuleUnloading`이다.
- World가 없으면 instance도 없으므로 바로 reload를 요청한다. 다음 World를 묶은 직후에 적용된다.
- 외부 모듈 클래스의 Actor는 `savesWithWorld`를 켜도 World 상태에 담지 않는다(`World::SavesActor`). 저장 파일은 모듈이 없는 게임에서도 읽혀야 한다. 실행 중에 붙인 컴포넌트는 원래 담지 않으므로 따로 막지 않는다.

### 7.7 켜기와 조작

- CVar `sparks.modules.enabled`(부팅, 기본 거짓)가 참이어야 적재한다. 정책이 `None`인 실행 파일에는 이 모듈이 링크되지 않는다.
- C++ API: `ScriptModulesSubsystem::Load`(byte)·`LoadFile`(경로)·`Unload`(이름)·`ModuleCount`·`Module`(번호)·`FindModule`(이름). 결과는 비동기이므로 상태와 마지막 사유를 목록에서 읽는다.
- 콘솔 명령: `sparks.modules.list`, `sparks.modules.load <경로>`, `sparks.modules.unload <이름>`. 같은 API를 부른다.
- `ScriptModulesSubsystem`은 게임 코드가 등록하지 않아도 생긴다. 모듈이 엔진 Subsystem 목록(`EngineSubsystemCatalog`)에 형식을 올리고, 게임 실행 파일·전용 서버·Tryout이 `EngineConfig::moduleSubsystems`로 그 목록을 쓴다. 시험과 도구의 엔진은 켜지 않는 한 쓰지 않는다.
- 폴더를 훑어 스스로 적재하지 않는다. 어떤 모듈을 언제 켤지는 게임(모드 메뉴)이 정한다.

### 7.8 bytecode fuzz Gate

- 언어 12.8절의 조건이다. 외부 bytecode는 verifier를 통과하면 host를 무너뜨리지 못해야 한다.
- 시험 `SparksFuzz_MutatedBytecodeNeverBreaksTheHost`(SparksTestHost)는 conformance의 `.run` 사례를 컴파일한 `.sparkc` byte를 바꾼 뒤 읽는다. 바꾸는 것은 명령의 opcode·operand, 상수, 문자열, 형식·함수·필드 표의 번호다. `.sparkc`에는 checksum이 없으므로 바꾼 파일은 곧바로 형식 검사와 verifier에 간다.
- verifier가 받은 모듈은 그 사례의 대본대로 돌린다: 객체 만들기, 함수·hook 부르기, 이벤트, 대기, reload. 명령 수와 메모리 예산은 작게 둔다.
- 허용되는 결과는 정상 반환과 `ScriptFault`, 거부 오류다. 다음은 실패다.
  - assert, 메모리 접근 오류, 64 MiB를 넘는 할당 요청
  - 끝난 뒤 남은 버퍼
  - 거부되거나 실패한 reload가 바꾼 session 상태
- 씨앗은 고정이고, 실패 메시지가 사례 이름과 회를 적는다. 기본 횟수는 몇 초 안에 끝나는 수다.
- 환경 변수는 넷이다.

| 이름 | 뜻 |
|---|---|
| `ROCKS_SPARKS_FUZZ` | 사례마다 돌리는 횟수 |
| `ROCKS_SPARKS_FUZZ_SEED` | 씨앗 |
| `ROCKS_SPARKS_FUZZ_ONLY` | `"<사례> <회>"` 하나만 돌린다 |
| `ROCKS_SPARKS_FUZZ_TRACE` | 1이면 돌리는 사례와 회를 출력한다(무너진 자리를 찾는다) |

- fuzz가 찾은 틈은 규칙마다 단위 시험 `SparksVmHostile_*`(SparksVm)로 남긴다. 규칙은 [Sparks bytecode](SparksBytecode.ko.md) 5절, [Sparks VM](SparksVm.ko.md) 2.2절, [Sparks 핫 리로드](SparksReload.ko.md) 5절에 있다.
- 실제 엔진 host의 시험은 `ScriptHostFuzz_MutatedModulesNeverBreakTheEngine`(ScriptWorld)이다. 엔진 클래스를 잇고 Spawn·컴포넌트 추가·물리 질의·엔진 이벤트·대기를 쓰는 모듈 하나를 같은 방법으로 바꿔 World를 열고, 몇 프레임 돌린 뒤 다시 바꾼 모듈로 reload하고 닫는다. 어떤 모듈이든 World와 session을 닫을 수 있어야 하고, 타입 등록과 버퍼가 남지 않아야 한다. 환경 변수는 같고 사례 이름은 `Host`다.

## 8. source eval

실행 중인 게임에 문장을 보내 돌린다. 개발용 콘솔과 도구가 쓴다. 출시 게임에 넣을지는 정책(6절)이 정한다.

### 8.1 컴파일에 필요한 것: 선언 묶음 `.sparkdecl`

- 실행 중인 게임에는 bytecode만 있다. bytecode에는 매개변수 이름·`readonly`·효과 같은 선언 정보가 없으므로 이것으로는 새 소스를 검사할 수 없다.
- `sparks build --declarations`가 프로그램 목록 옆에 선언 묶음을 쓴다. 내용은 그 컴파일의 입력이다: binding schema, 사전, 패키지 manifest, ID manifest, 모듈 소스.
- 모듈 소스에서 함수·handler의 본문을 비우고 주석을 뺀다. 선언, 필드 초기값, 상수는 남는다. 본문이 없으면 검사가 빠르고, eval을 켠 출시본에도 구현이 실리지 않는다.
- 형식은 little-endian이고 문자열은 `u32 길이 | UTF-8`이다.

```
magic "SPDL" | formatVersion u32 = 1 | compiler string | programHash (32) | fileCount u32 | file × fileCount | crc32 u32
file = kind u32 | package u32 | path string | text string
```

- `kind`는 0 schema, 1 사전, 2 패키지 manifest, 3 ID manifest, 4 모듈이다. 이 순서로 놓고 같은 종류는 컴파일에 넣은 순서다. `package`는 manifest 번호이고 0·1 종류는 0이다.
- `programHash`는 프로그램 목록의 모듈 경로와 interface hash를 순서대로 넣은 BLAKE3-256이다. 읽을 때 지금 프로그램에서 다시 구해 다르면 `Unsupported`다. 섞인 배포를 여기서 찾는다. 외부 모듈(7절)은 넣지 않는다.
- 상한은 파일 65,536개, 글 하나 64 MiB, 전체 256 MiB다. 넘으면 쓰기는 `CapacityExceeded`, 읽기는 `CorruptData`다.
- 묶음은 `--out`의 모듈 폴더에 `Declarations.<파일 hash 앞 32자리>.sparkdecl`로 쓴다. 이름이 내용에서 나오므로 쓰는 중에 게임이 앞의 것을 읽어도 안전하다. 모듈 파일처럼 두 세대를 남기고 지운다.
- 묶음에 적는 경로는 소스 뿌리에서의 상대 경로다. 빌드한 기계의 폴더는 들어가지 않는다.
- 프로그램 목록의 `modules` 앞에 `"declarations": {"file", "fileHash"}` 칸을 더한다. 칸이 없는 목록도 유효하다. 게임은 프로그램을 읽을 때 묶음도 읽는다. 늦게 읽으면 그 사이에 파일이 지워지거나 다음 판으로 바뀔 수 있기 때문이다.
- 패키지 하나만 고른 프로그램(`SelectPackage`)과 둘 이상을 합친 프로그램에는 묶음이 없다. 프로그램 하나만 합치면 그 묶음을 그대로 옮긴다.
- 에디터가 저장할 때 도는 컴파일은 앞 목록에 칸이 있으면 묶음을 쓰고, 앞 목록이 없으면 기본 정책을 따른다.
- 묶음(`.sparkpack`)은 data 뒤에 `declarationBytes u64 | declarations`를 둔다. 없으면 0이다.
- 게임 타깃 빌드는 정책과 구성이 eval을 허용할 때만 `--declarations`를 준다. 그래서 eval이 없는 출시본에는 선언 묶음도 없다. reload로 프로그램이 바뀌면 묶음도 함께 바뀐다.

### 8.2 컴파일

- `Compilation::SetSnippet(module)`을 더한다. 그 모듈만 본문을 검사하고 코드로 내린다. 다른 모듈에서는 선언만 읽고 진단을 내지 않는다(본문을 비웠으므로 그 진단은 뜻이 없다. 원래 소스는 묶음을 만들 때 진단 없이 컴파일됐다).
- eval 소스는 임시 패키지의 모듈 하나가 된다. 모듈에는 함수 하나만 있고 받은 글이 그 본문이다. 이 패키지는 게임의 모든 패키지에 의존한다.
- **받는 것:** 문장과 식이다. 받은 글이 본문을 닫고 새 선언을 여는 것도 막아야 하므로, 구문 분석 뒤 모듈의 선언이 그 함수 하나이고 본문의 끝이 우리가 넣은 `}`인지 본다. 아니면 `Send statements and expressions only.` 진단이다. 마지막 `;`는 없어도 된다.
- **이름:** 받은 글에 나온 낱말 가운데 게임 모듈이 공개한 이름을 자동으로 import한다. 쓰지 않은 자동 import의 S0714는 내지 않는다. 두 모듈이 같은 이름을 공개하면 `ScriptEvalOptions::module`이 정한 모듈의 것을 쓴다. 정하지 않았으면 두 모듈을 적은 진단이다. 인자 이름(`Hit(Amount: 2)`의 `Amount`)은 import할 이름으로 세지 않는다. 글이 쓰지 않은 이름은 두 import에 겹쳐도 진단하지 않는다(import 충돌 S0311은 도구가 넣은 import의 것이라 보낸 사람이 고칠 수 없다).
- `ScriptEvalOptions::module`은 import 문에 쓰는 모듈 경로다(`Combat.Score`). 패키지 이름은 붙이지 않는다.
- **컴파일하는 모듈:** 자동 import에서 닿는 모듈과 manifest의 `services`가 적은 모듈만 읽는다.
- **값:** 마지막 문장이 식이고 글에 `return`이 없으면 그 값이 결과다. `return`이 있으면 마지막 식도 버린 결과다(S0713). 글자 표시는 디버거와 같다(SparksDebugger 6.4절). 다른 문장에는 언어 규칙이 그대로 적용된다(버린 결과는 S0713).
- **문맥:** `@test` 함수처럼 World를 바꾸는 진입점이다. 도는 World에서 돌므로 문맥 이름 `World`·`Session`·`Input`·`Time`을 `Actor`의 메서드처럼 쓴다(`this`와 `Owner`는 없다). 기다릴 수 없다(`await`는 S0601). `Launch`는 클래스 메서드에서만 쓰므로 보낸 글에는 쓸 수 없다. 기다리는 일은 그것을 `Launch`로 시작하는 메서드를 불러서 한다. 그래서 `LoadRequest`를 돌려주는 함수(`Saves.Exists`, `Assets.LoadAll` 등)도 직접 쓸 수 없다(받지 않은 요청은 S0901).
- 진단의 줄과 열은 받은 글 기준이다.

### 8.3 실행

```cpp
struct ScriptEvalOptions {
    ScriptPermissions permissions = ScriptPermissions::None; // ModSafe
    StringView module;                                       // 겹친 이름을 고를 모듈
};
struct ScriptEvalOutcome { /* status, value(글자), diagnostics, reason, steps */ };
Result<void> ScriptEvalSubsystem::Run(World&, StringView source, const ScriptEvalOptions&,
                                      ScriptEvalOutcome&, StringBuilderBase& reason);
```

`Run`이 오류를 돌려주면 돌지 않은 것이고, `reason`에 까닭이 있다.

| 오류 | 까닭 |
| --- | --- |
| `Unsupported` | 정책에 eval이 없는 빌드이거나, 묶음이 지금 프로그램의 것이 아니다 |
| `PermissionDenied` | `sparks.eval.enabled`가 꺼져 있다 |
| `NotFound` | 프로그램에 선언 묶음이 없다 |
| `InvalidArgument` | 이 게임의 스크립트가 도는 World가 아니다(프로그램이 없는 게임도 그렇다) |
| `Busy` | 스크립트가 도는 중이다 |
| `CapacityExceeded` | 소스가 64 KiB를 넘거나, 남겨 둔 코드가 16개다 |

- `ScriptEvalSubsystem`(모듈 `ScriptEval`)은 엔진 Subsystem이다. 게임 스레드에서 스크립트가 돌지 않을 때만 부를 수 있다. 스크립트가 부른 엔진 함수 안에서 부르면 `Busy`다. 결과는 돌아올 때 정해져 있다.
- 순서: 정책과 `sparks.eval.enabled` → 선언 묶음 → 컴파일 → 권한(7.3절과 같은 판정, 기본 `ModSafe`) → 링크 → 실행. 앞 단계에서 멈추면 게임에 남는 것이 없다.
- 상태는 `Done`·`CompileError`·`Denied`·`Faulted`다. 준비가 안 됐거나 할당에 실패한 것은 `Result`의 오류다.
- 예산은 명령어 수다: `sparks.eval.budget_instructions`(기본 1,000,000 — 언어 9.3절). 시간이 아니라 수로 재야 같은 소스의 결과가 기계마다 같다. 넘으면 `BudgetExceeded` fault다. 바깥까지 온 `try`의 실패도 `Faulted`다.
- fault는 World를 되돌리지 않는다. 이미 한 쓰기는 남고, 결과의 `reason`이 그렇다고 말한다.
- 실행한 코드는 발행 큐나 정지한 실행이 가리키는 동안 남기고, 돌릴 때와 프레임 끝에 놓을 수 있는 것을 놓는다. 보낸 글은 기다릴 수 없으므로 대개 바로 놓는다. 그래도 남은 코드가 16개면(`ScriptRuntime::MaxHeldSnippets` — 언어 9.3절의 eval scope) 새 eval은 `CapacityExceeded`다.
- 놓은 코드의 fault 기록, 디버거의 정지 자리 표, host 묶음도 함께 버린다(`VmSession::ForgetCode`, `ScriptHost::ReleaseBindings`). 게임 코드에서 난 fault의 기록은 남는다.
- 콘솔 명령 `sparks.eval [--module <모듈>] <소스>`를 더한다. `@cheat` 명령과 같은 조건에서만 돈다(CVar의 `Cheat()`: 출시 빌드에는 없고, `cheat.enabled`가 꺼지면 거부한다). 대상은 활성 World다.
- 디버거의 watch와 다르다: probe는 정지한 프레임을 읽고 쓰기를 금지한다. eval은 도는 게임에서 쓰기를 허용한다.

## 9. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| EI9a1 | `.sparkpack` 쓰기·읽기, `ScriptProgram::LoadPack` | golden byte, 모든 칸 1 bit 변조·자르기·늘리기, 상한, 할당 실패, 낱개 읽기와 같은 모듈·묶음 |
| EI9a2 | 산출물 종류·게시·여러 목록 | 구분 셋 왕복, 소스가 다른 목록 거부, 부분 쿠킹의 이어받기와 교체, 정리, 그래픽 없는 프로필, 레벨 byte 동일 |
| EI9a3 | 실행 쪽 선택(SR-D4·D5), Release 규칙 | 구성 × 행 있음·없음 × 낱개 있음·없음 전 조합, 변조한 묶음은 시작 실패 |
| EI9a4 | 본문 리터럴의 의존(4.1절) | 호출 그래프 표(기반·다른 모듈·struct·재귀·다른 클래스 제외), 저장하지 않은 레벨의 상주, 셀마다의 몫, 뿌리와 거부, cookKey, 쿠킹한 게임에서 본문 리터럴로 쓰기 |
| EI9a5 | 하드 의존 예산(4.2절) | 경계값, 폐포 공유, 순환, 부분 쿠킹, 메시지 |
| EI9a6 | 실행 중에 생기는 클래스의 상주(4.1.1절) | 필드·배열·struct 멤버·배치 override의 클래스 값, EditorOnly 제외, 셀마다의 몫, service가 만들어지며 쓰기, 올리기 실패, reload, Tryout 레벨 사본 |
| EI9b | 정책 상수·빌드 정보·도달 거부·출시 경고 | 구성 × 값 표, 타깃 종류 × 구성의 도달 거부와 경로 문구, 생성 TU 문자열, 정책에 따른 도구 빌드 ID |
| EI9c1 | 꾸러미, 봉투 코드 공용화, 모듈 봉투, 도구 | 꾸러미의 모든 bit 변조·자르기·칸마다의 거부, 콘텐츠 봉투 golden 불변, 키·label 교차 거부, 독립 구현과 서명 byte 일치, 컴파일 → 꾸러미 → 서명 → 검증 왕복 |
| EI9c2a | 권한 분류와 판정 | 종류마다 허용·거부와 사유, 분류 없는 기능은 모든 권한에서 거부, `io` 효과의 flag 왕복 |
| EI9c2b | 프로그램 합치기, 외부 쪽을 가진 `ScriptProgramHost`, 빈 reload | 합친 순서와 묶음, 겹친 경로·다른 strip 거부, 거부된 요청의 되돌림, 게임 쪽 reload와 함께, 마지막 모듈 빼기 |
| EI9c2c | World 도중의 서비스 만들기·끝내기, 모듈 객체 파괴와 만들기 거부, 저장 제외 | 서비스 실패가 World를 멈추지 않음, 다른 Actor에 붙은 컴포넌트, 내리는 중의 만들기 거부, World 상태 저장에 없음 |
| EI9c2d | `ScriptModulesSubsystem`, 신뢰 목록, CVar·명령, 정책에 따른 링크 | 거부 표 전체, 등록 전 실패의 흔적 없음, 재시도 한도와 `Stuck`, 의존하는 모듈 거부, 외부 bytecode fuzz Gate |
| EI9d1 | 선언 묶음과 snippet 컴파일(8.1·8.2절) | 모든 칸의 변조·자르기, 본문 없는 선언으로 conformance 폴더 사례의 식 컴파일, 선언 거부 표, 겹친 이름, 마지막 식의 값, 줄·열 |
| EI9d2 | `sparks build --declarations`, 목록·묶음의 칸, 빌드 정책 | 정책 × 구성에서 묶음의 유무, golden byte, 다른 프로그램의 묶음 거부 |
| EI9d3 | `ScriptEvalSubsystem`, CVar·명령, 링크 | 권한 거부 표, 예산, 남은 쓰기, 남은 코드의 상한, reload 뒤, `sparks.eval.enabled`, 출시 실행 파일에 컴파일러 심볼 없음 |

순서는 a1 → a2 → a3 → b → a4 → a5 → a6 → c1 → c2a → c2b → c2c → c2d → d1 → d2 → d3이다. a3까지가 1절의 규칙 위반을 닫는다. AOT의 `ScriptingBackend`·`AotOptimization`은 EI8(LC9 뒤)이다.

## 10. 다른 문서에 반영할 것

- 언어 3.9절: 실행 중에 보낸 문장(8.2절)의 함수에서는 문맥 이름 `World`·`Session`·`Input`·`Time`을 쓴다. 3.11절은 그대로다(호출 결과의 객체를 지나는 대입도 S0703·S0704이고, 컴파일러가 이제 그렇게 검사한다).
- 콘텐츠 서명 1절: 외부 모듈 봉투 예외와 `ScriptEval=On`의 매니페스트 밖 입력.
- 에셋 시스템 10.1·10.2·10.3·13절: 산출물 종류, `--sparks-program` 여러 번, 처리기가 더하는 Hard 의존, 프로그램 뿌리, 하드 의존 예산.
- 레벨 패키지 3.7·4.1절: 본문 클래스의 에셋. 월드 스트리밍 3.6절: 셀의 몫. ScriptRuntime 25장 c-D5: 남긴 일을 닫음.
- Sparks 언어 14.7절: "쿠킹이 아니라 게임 타깃을 빌드할 때 만든다"에 쿠킹이 그 결과를 묶는다는 것을 더한다.
- ScriptRuntime 34장: e-D5 목록 위치에 Release 규칙.
- 리플렉션 기반 8.1절: 도구 빌드 ID 형식 3, 생성 TU 형식 5. Sparks 언어 12.6절: 기본값 표(개발 구성은 `DevOnly`)와 값이 실리는 곳.
- BuildTargets: 정책 상수 둘, 패키징 순서(게임 타깃 빌드 → 쿠킹에 목록 전달 → 서명).
- 연동 요구 목록: SE-A4·B6·B9 상태.
- SparksBinding B12: `ScriptEffects`의 `io`가 `FunctionFlags::ScriptIo`로 간다. 리플렉션 기반: 서술자 schema 24.
- ScriptRuntime: 등록 서술자의 `access` 칸, 빈 reload, World 도중의 서비스, 모듈의 상태(standing).
- 콘텐츠 서명 3·4절: 배치와 검증 코드가 `SignedEnvelope`로 옮겨졌다(byte는 같다).
- 엔진 런타임 40장 ERD135: 모듈이 올리는 Subsystem 목록 `EngineSubsystemCatalog`와 `EngineConfig::moduleSubsystems`. 목록에 같은 형식이 두 번 있으면 `InvalidArgument`이고, 필수 의존이 없는 형식은 Info 한 줄로 건너뛴다.
