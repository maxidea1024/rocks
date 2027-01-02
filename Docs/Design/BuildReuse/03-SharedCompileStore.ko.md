## 3. 공유 compile 결과 저장소(2순위)

### 3.1 목표와 범위

목표:
- 새 작업 사본의 첫 빌드와, 같은 작업 사본의 다른 타깃 빌드가 이미 다른 곳에서 만든 같은 입력의 compile 출력을 받는다.
- **틀린 출력을 내지 않는다.** 지역 증분과 같은 판정(선언 입력 + 의존 기록 검증)을 거친 출력만 쓴다. 받은 출력은 byte 해시로 검증한다.
- 저장소가 없거나, 깨졌거나, 바쁘거나, 꺼져 있어도 빌드는 지금처럼 컴파일한다. 저장소 때문에 빌드가 실패하거나 기다리지 않는다.
- 여러 세션의 여러 프로세스가 동시에 읽고 써도 안전하다. 전역 잠금으로 빌드를 줄 세우지 않는다.

범위:
- 대상 action: compile(단독·묶음·공개 헤더 검사·생성 소스)과 메타 action(3.7절, SCS5). PCH·archive·link·BuildInfo 생성 TU·`--timing` 실행은 넣지 않는다(BR17·BR18). ISPC는 수가 적고 결정성을 아직 확인하지 않아 넣지 않는다.
- 대상 플랫폼: Windows clang-cl 먼저. macOS·Android·Asan·Coverage·Release(ThinLTO)는 결정성 시험(5.1절 T2)을 통과할 때까지 경로 결속 action이다(BR15).
- 범위 밖: 원격·분산 실행, 기계 사이 공유.

### 3.2 저장소 배치

- 위치(`CompileStoreSettings.DefaultDirectory`): git worktree가 모두 함께 쓰는 **메인 작업 사본의 `out/CompileStore/`**다. 작업 사본과 같은 드라이브이고 git이 무시하는 폴더다(처음 설계는 `%LOCALAPPDATA%`였다 — 저장소가 다른 드라이브에 있으면 C:가 찬다). 메인 작업 사본을 `.git`에서 찾지 못하면 `%LOCALAPPDATA%\Rocks\out\CompileStore`다. `ROCKS_COMPILE_STORE_DIR`로 바꾼다. 지워도 다시 컴파일하면 된다.
- 네트워크로 보내거나 받지 않는다.
- 사용자 단위다. 같은 사용자의 프로세스만 쓰므로 신뢰 경계는 작업 사본과 같다.
- 구조(`v1`은 저장소 형식 판이다):

```
CompileStore/v1/
  entries/<p0p1>/<1차 key 64자>/<후보 key 64자>.entry
  blobs/<b0b1>/<SHA-256 64자>.blob
  tmp/<Guid>.tmp
  collect.lock        (정리 전용 try-lock, 지우지 않는다)
  collect.stamp       (마지막 정리 시각)
```

- 후보 key = SHA-256(정규화 의존 목록과 내용 해시, include 검증 기록). 같은 입력으로 같은 결과를 낸 두 프로세스는 같은 파일 이름을 만든다.
- 항목 파일(`StoreEntry`)은 본문 SHA-256을 담은 첫 줄과 압축한 JSON이다: 1차 key(echo), 정규화 의존 목록(경로, 내용 해시), include 상태(10.5절과 같은 값), 출력 목록(출력 순번, blob 해시, 크기), 컴파일러 stdout·stderr(재생용 — 경로는 `<R>`·`<O>`로 정규화해 두고 복원 때 지금 경로로 되돌린다). 사용자 이름·작업 사본 경로 같은 개인 정보는 넣지 않는다.
- PCH 소비 단위는 PCH가 연 파일을 의존 목록에서 뺀다(`WithPch`). 1차 key가 그 목록과 내용을 이미 담으므로, 받는 쪽이 자기 PCH의 의존 기록을 더한다.

### 3.3 key

#### 3.3.1 1차 key

지역 선언 입력 key(`NativeAction.Key`)와 같은 항목을 같은 순서로 담되 경로를 정규화한다.

- 머리: 저장소 형식 판, **compile 의미 판**(ActionGraph의 인자 의미가 바뀌면 올리는 상수), action 종류, 도구 경로와 툴체인 key(`Fingerprints.Toolchain` — 컴파일러·archiver·linker·`FingerprintPaths`·런타임 파일 내용, keyed 환경).
- 인자 전체: FP 인자(`-ffp-contract=off` 등), 정의(`/D`), 언어·최적화·CRT·sanitizer·coverage·ThinLTO 인자를 하나도 빼지 않는다. 빼는 것은 실행 때 바뀌는 자리 표시(`{OUTPUTn}`·`{DEPFILE}`)뿐이고, 자리 표시는 그대로 key에 든다.
- identity(`ContextFingerprint`·구성·최적화·구성원 목록), 입력 파일 내용(소스·묶음 파일·정의 헤더·리플렉션 생성 소스), 선언 추가 입력 내용(ISPC 생성 헤더 등).
- 소비 PCH: `.pch` 내용은 작업 사본의 절대 경로를 담아 서로 다르다. 대신 **PCH의 정체**를 넣는다: PCH action의 1차 key, PCH가 연 파일의 정규화 경로와 내용 해시, `__has_include`의 답(이름 목록 방식이면 그 해시). PCH는 소비 단위보다 먼저 끝나므로 조회 때 지금 작업 사본의 값이 있다. 작업 사본마다 PCH 안에서 다른 헤더가 열리면 key가 달라진다. 처음 설계(BR29 — 탐색 목록이 다르면 저장소를 쓰지 않음)는 공유 PCH를 쓰는 단위를 거의 모두 빼므로 이 방식으로 바꿨다.
- 헤더 이름 목록은 1차 key에 넣지 않는다. 3.3.3절이 대신한다.
- 경로 결속 구성(`ActionGraph.MakesWorkspaceIndependentObjects`가 거짓)은 저장소를 쓰지 않는다.

#### 3.3.2 정규화

- 경로 토큰에서 접두 둘만 바꾼다: 출력 폴더(`<out>`) → `<O>`, 작업 사본 루트 → `<R>`. 긴 접두를 먼저 본다(출력 폴더는 루트 아래다). 비교는 디스크 철자(`PathSpelling.OnDisk` — UnityBuildPch 4.4절) 기준이다.
- 그 밖의 절대 경로(툴체인, `%LOCALAPPDATA%\Rocks\ThirdParty`, Windows SDK)는 그대로 둔다. 기계 공용 경로라 그대로 같다.
- 인자 안에 섞인 경로(`/I<경로>`·`/FI<경로>`·`-fmacro-prefix-map=<경로>=`·`-I` 다음 인자)도 같은 규칙이다. 접두 다음 글자가 구분자일 때만 바꾼다(`C:\work\rocks2`가 `C:\work\rocks`로 바뀌지 않게).
- 정규화한 1차 key가 다른 두 action은 절대 같은 항목을 보지 않는다. 정규화가 실수로 두 다른 입력을 같게 만들 수 있는 유일한 길은 `<O>`다: 출력 폴더 경로가 결과 byte에 의미로 들어가면 안 된다. 그래서 출력 폴더 경로가 코드에 남는 길을 막는다(3.4.1절 `-fmacro-prefix-map=<out>\=` 추가). 디버그 정보에만 남는 것은 허용한다(3.4.2절 한계).
- `<R>`이 같은 일을 하지 않게 두 겹으로 막는다. 정의와 모듈이 준 인자에 든 절대 경로는 `InputValidation`이 빌드를 시작할 때 거부한다. 게시할 때는 object에 작업 사본의 경로(구분자 세 철자, UTF-8과 UTF-16)가 있는지 훑고, 있으면 넣지 않는다(BR49).

#### 3.3.3 후보 검증(2단)

조회는 `entries/<p0p1>/<1차 key>/` 아래 후보를 이름 순으로 본다. 후보 하나가 맞으려면 다음이 모두 참이다(`CompileStoreSession.Find`).

1. **의존 내용**: 후보의 의존 목록을 지금 작업 사본의 경로로 되돌려, 파일마다 내용 해시가 같다.
2. **include 해석이 같다**: 후보의 include 상태를 지금 경로로 되돌려 지역 증분과 같은 판정(`IncludeCheck.Difference` — [10장](10-IncludeCheck.ko.md))을 한다. 먼저 찾아질 수 있는 파일 가운데 컴파일할 때 없던 것이 있거나 `__has_include`의 답이 다르면 맞지 않는다.

- 정밀 include 검증을 켠 빌드(`ROCKS_INCLUDE_CHECK=on`)만 저장소를 쓴다.
- 이름 목록 방식의 번역 단위는 디렉터리의 철자를 정규화한 이름 목록 해시를 견준다.
- include 상태를 알 수 없는 것(도는 중에 바뀐 폴더 등)은 넣지 않는다.

#### 3.3.4 의존 기록

저장소는 지역 `.deps`를 넣지 않는다(절대 경로를 담는다). 복원할 때 항목의 의존 목록으로 지금 경로의 `.deps`를 만든다.

### 3.4 경로 독립 object(결정성)

#### 3.4.1 인자 변경

Windows clang-cl compile에 다음을 더한다(`ActionGraph.TargetCompileArguments`·`PhysicalUnit`, SCS2에서 구현했다). Debug·Development·Release·Asan에서 두 루트의 object byte가 같다(단독·PCH 소비·묶음 번역 단위 — `WorkspaceIndependenceTests`).

| 인자 | 없애는 것 | UE 근거 |
|---|---|---|
| 소스를 루트 기준 상대 경로로 넘김 | 익명 namespace 이름의 해시(`?A0x…`), ThinLTO 모듈 이름, ASan 모듈 이름 | (UE는 VFS로 경로를 맞춘다) |
| `/clang:-fdiagnostics-absolute-paths` | (없앰이 아니라 유지) 상대 경로로 넘겨도 진단은 지금처럼 절대 경로다 | (없음) |
| `/Brepro` | COFF timestamp | `VCToolChain.cs:797–800`(clang은 늘 `/Brepro`) |
| `-Xclang -gno-codeview-command-line` | `LF_BUILDINFO`의 컴파일러 경로·명령줄 | `VCToolChain.cs:564`(VFS 모드) |
| `/clang:-fdebug-prefix-map=<루트>\=.\` | 줄 표·타입의 소스 절대 경로 | VFS 모드의 경로 일관화 |
| `/clang:-fdebug-compilation-dir=.` | 작업 디렉터리 기록 | `VCToolChain.cs:560` |
| `-Xclang -object-file-name=<object 파일 이름>` | `S_OBJNAME`의 stage 경로 | (UE는 stage 경로가 없다) |
| `/clang:-fmacro-prefix-map=<out>\=out\` | 생성 파일 `__FILE__`의 프리셋 이름 | (없음) |

- `-fmacro-prefix-map=<루트>\=`는 그대로 둔다(로그·assert 위치가 지금과 같다). `-ffile-prefix-map`으로 합치지 않는다 — 그러면 `__FILE__`이 `.\Core\…`로 바뀐다.
- 매핑이 여럿 맞으면 clang 22는 **마지막에 준 것**을 고른다(실측). 그래서 출력 폴더의 매크로 매핑을 루트 매핑 뒤에 둔다. 생성 헤더의 `__FILE__`은 `out\Generated\…`다. 디버그 정보에는 출력 폴더 매핑을 두지 않는다 — 두면 디버거가 없는 폴더를 찾는다.
- 소스를 절대 경로로 넘기면 접두 매핑을 모두 주어도 익명 namespace가 있는 번역 단위의 object가 다르다(실측 — 7.3절의 첫 탐침에는 익명 namespace가 없어 드러나지 않았다). 논리 명령(compile DB·BuildInfo)은 절대 경로 그대로다.
- 묶음 번역 단위의 소스 경로는 `out\<프리셋>\Unity\…`다. 프리셋이 같으면 byte가 같고, 다르면 익명 namespace 이름의 해시만 다르다. 내부 연결 이름이라 다른 프리셋의 object를 받아 링크해도 뜻은 같다.
- object 파일 이름은 `WorkspacePaths.Key`(루트 `<R>`, 출력 폴더 `<O>`)의 해시다. 전에는 절대 소스 경로의 해시였다. action Id도 작업 사본 사이에 같다. **PCH 변형 이름**도 접두 매핑 인자에 든 루트를 같은 규칙으로 바꾼 뒤 해시한다(전에는 작업 사본마다 달랐다).
- 이름 변경과 위 인자는 모든 action을 한 번 다시 컴파일하게 하므로 한 병합으로 묶는다(하위 호환은 두지 않는다).
- link: `/pdbsourcepath:<루트>`를 더한다. lld-link가 PDB의 상대 소스 경로를 링크한 작업 사본의 절대 경로로 바꾼다. link는 저장하지 않으므로 작업 사본마다 다르다.
- 도구 빌드 ID(UnityBuildPch 8.7절)는 새 매핑 인자와 `/pdbsourcepath`의 경로를 경로 키로 바꾼다. IntelliSense 인자 변환(`IntelliSenseArguments`)은 새 인자를 버린다.
- 설치 SDK로 지은 게임: SDK 라이브러리의 디버그 경로도 상대 경로라 게임의 PDB는 게임 루트 아래를 가리킨다. 엔진 소스 안으로 들어가려면 디버거의 소스 검색 폴더에 엔진 작업 사본을 더한다. 전에는 SDK를 만든 작업 사본의 절대 경로였다.
- macOS·Android(clang++)는 아직 바꾸지 않았다. SCS6에서 같은 인자를 넣고 그 기계에서 T2를 통과하면 경로 독립 목록(`ActionGraph.MakesWorkspaceIndependentObjects`)에 더한다.
- Coverage: 커버리지 기록이 소스의 절대 경로를 담아 object가 다르다(실측). `-fcoverage-compilation-dir=.`와 `-fcoverage-prefix-map`을 더하면 같아지지만, llvm-cov가 작업 사본 루트에서 상대 경로를 푸는지 확인하기 전에는 경로 결속이다(SCS6).

#### 3.4.2 디버깅 영향과 한계

- 실행 파일의 PDB 줄 표는 `/pdbsourcepath`로 링크한 작업 사본의 절대 경로가 된다. 다른 작업 사본에서 받은 object도 지금 작업 사본의 소스로 중단점·단계 실행이 된다. 내용이 같은 것은 의존 검증이 보장한다.
- 타입 레코드의 소스 줄(`LF_UDT_SRC_LINE`)은 상대 경로(`.\…`)로 남는다(탐침). 디버거의 정의로 이동은 소스 검색 경로가 필요할 수 있다.
- 출력 폴더 아래 생성 파일(리플렉션 생성 헤더·소스, 묶음 파일)의 디버그 경로는 object를 만든 프리셋의 출력 폴더(`out\<프리셋>\…`)를 가리킨다. 다른 프리셋에서 받은 object면 그 폴더가 없을 수 있다. 내용은 같다(의존 검증).
- `LF_BUILDINFO`가 없어지면 PDB에서 컴파일 명령을 읽는 도구(hot patch 류)가 동작하지 않는다. Rocks는 hot patch가 범위 밖이다(UnityBuildPch 3절).
- 크래시 덤프 심볼화는 PDB 줄 표를 쓰므로 영향이 없다.

### 3.5 실행 흐름과 IncrementalStore의 관계

action 하나의 판정 순서(`NativeBuildEngine`·`Executor`):

1. **지역 판정**: 지금과 같다(`IncrementalStore.IsCurrent` — 선언 입력 key, 출력, 의존 기록). hit면 끝.
2. **저장소 조회**(대상 action, 저장소 켬): 1차 key를 계산하고 후보를 검증한다. 맞으면 blob을 action stage(`<out>/.native-tmp/<guid>/`)로 **복사**하며 SHA-256을 잰다. 해시가 다르거나 blob이 없으면 그 항목을 지우고 miss다. stdout·stderr를 재생한다. 그다음은 실행 성공과 같은 경로다: 출력을 게시하고 `IncrementalStore.Publish`가 지역 기록을 남긴다. 다음 빌드는 1에서 hit다.
3. **실행**: miss면 지금처럼 컴파일한다. 성공하면 **게시 대기 목록**에 넣는다. 저장소 게시는 빌드 끝의 안정 검사(시작·끝 InputSnapshot, 툴체인 key, 의존 기록 밖 파일)를 통과한 빌드에서만 한다. 불안정한 빌드는 아무것도 넣지 않는다. 출력은 넣으면서 다시 해시해 지역 기록과 같은 것만 넣는다. 의존 파일을 게시 직전에 한 번 더 해시하지는 않는다(BR27에서 고침) — 안정 검사가 방금 확인했고, 그 뒤의 변경은 이미 적은 해시와 object의 짝을 틀리게 하지 않는다.

- PCH action은 저장소를 쓰지 않으므로 계획대로 지역에서 만든다. 소비 TU가 모두 저장소에서 왔으면 PCH를 만들 필요가 없지만, 지금은 PCH가 소비 TU보다 먼저 돈다. "소비자가 실행될 때만 PCH를 만든다"는 후속 개선이다(BR18).
- 빌드 증거(`build-evidence.json`)의 원본 안정 검사(빌드 전후 원본 digest가 다르면 종료 1)는 그대로다. 저장소는 원본 트리에 쓰지 않고, 받은 출력도 지역 의존 검증을 거친다.
- 방식(`ROCKS_COMPILE_STORE` 또는 `--compile-store`): `off`(기본), `read`(받기만), `on`, `verify`(받을 것이 있어도 컴파일하고 출력 해시를 견준다. 다르면 표준 오류로 알린다. 저장소에 결과가 있는데 컴파일이 실패한 것도 다르다고 센다. 도는 중에도 기록을 저장할 때마다, 그리고 멈췄을 때 그때까지 견준 수를 적는다). 라이브러리(`NativeBuildRequest.CompileStore`)의 기본은 늘 쓰지 않음이고 환경 변수는 빌드 CLI만 읽는다 — 시험이 사용자의 저장소를 건드리지 않는다.
- 요약: `Native build: PASS; executed=…; cached=…; restored=…`와 `Compile store (on): restored=… (… MiB, … s over all slots); missed=… (no entry …, changed file …, changed include …); published=… (… s over all threads)`. 앞의 시간은 도는 중에 찾고 받고 견준 것, 뒤의 시간은 빌드 끝에 넣은 것이다. 둘 다 나란히 한 일을 더한 값이라 벽시계 시간보다 길다. 액션 보고에는 받은 액션에 `Restored`가 있다.
- 저장소에서 받은 출력은 지역 기록의 `Key`(10.5절)에 어느 key와도 같지 않은 값을 적는다. 그래서 `ROCKS_INCLUDE_CHECK`를 `shadow`나 `off`로 한 번 지으면 받은 것을 모두 다시 컴파일한다. 저장소가 잘못 준 것이 의심될 때의 되돌리기다.
- 빌드마다 `<출력>/compile-store.log`에 요약 한 줄과 받은 액션, 다른 액션의 이름을 쌓는다. 어느 object가 저장소에서 왔는지 여기서 찾는다.

### 3.6 동시성·손상·정리

#### 3.6.1 게시

- blob 먼저, 항목 나중이다. 항목이 가리키는 blob은 게시 시점에 늘 있다.
- blob: `tmp/<Guid>.tmp`에 쓰고 닫은 뒤 해시를 다시 확인하고 `File.Move(…, overwrite: false)`로 `blobs/<b0b1>/<해시>.blob`에 옮긴다. 대상이 이미 있으면 같은 내용이므로(이름이 내용 해시) tmp를 지우고 성공이다. 이동이 AccessDenied(삭제 대기 중인 같은 이름)면 이번 게시를 건너뛴다.
- 항목: 같은 방식으로 `<후보 key>.entry`에 옮긴다. 이미 있으면 같은 후보다 — tmp를 지우고, 기존 항목과 blob의 사용 시각을 갱신한 뒤 성공이다(정리가 방금 다시 만든 결과를 지우지 않게). 두 세션이 같은 TU를 동시에 컴파일하면 둘 다 컴파일하고 하나만 남는다. **서로 기다리게 하는 "진행 중" 표지는 두지 않는다**(BR21 — UI 세션 요구: 잠금·다른 프로세스 대기로 "Process/pipe deadline expired"가 나면 안 된다).
- 저장소에서 받은 action은 다시 게시하지 않는다(사용 시각만 갱신한다, 3.6.3절).

#### 3.6.2 읽기와 손상

- 항목·blob은 이동으로만 나타나므로 반쯤 쓴 파일을 읽지 않는다. 읽기는 `FileShare.Read | FileShare.Delete`로 열어 정리가 동시에 지워도 읽기가 끝까지 간다(Windows delete-pending).
- 항목: 크기 상한(1 MiB), 압축과 JSON 해석, 본문 SHA-256, echo된 1차 key가 모두 맞아야 쓴다. 하나라도 틀리면 그 항목을 지우고 다음 후보로 간다.
- blob: 복사하며 잰 해시가 이름과 다르면 지우고 miss다. 크기가 항목과 다르면 열지 않고 miss다.
- 저장소 IO 오류(디스크 가득, 권한, 공유 위반)는 모두 miss·게시 생략이다. 빌드 실패로 올리지 않는다. 같은 빌드에서 IO 오류가 연달아 나면(기본 32회) 그 빌드의 남은 action은 저장소를 끈다(진단 한 줄).
- 중간에 프로세스가 죽으면 `tmp`의 파일만 남는다. 정리가 24시간 지난 `.tmp`를 지운다.

#### 3.6.3 사용 시각과 정리

- 사용 시각은 파일 수정 시각이다. 받은 항목과 blob의 시각을 갱신한다(1시간보다 오래된 것만).
- 정리(`StoreCollector`)는 빌드 끝마다 `collect.lock`을 기다리지 않고 잡을 수 있으면 shard(`<p0p1>`) 하나의 항목과 blob을 함께 본다. 못 잡으면 건너뛴다. 전체 크기(shard마다 마지막으로 잰 크기의 합)가 한도를 넘었거나 아직 재지 않은 shard가 있으면 2초 안에서 다음 shard도 본다. 한 번에 하나만 보면 큰 빌드가 이어질 때 한도를 크게 넘는다.
- 지우는 것: 14일 넘게 쓰지 않은 파일, 1차 key 하나의 후보 가운데 최근 8개 밖의 것, shard의 몫(한도/256)을 넘으면 몫의 90%까지 오래된 것부터. 항목이 가리키는 blob인지는 조사하지 않는다 — 항목이 남고 blob이 지워지면 조회가 miss로 보고 그 항목을 지운다.
- 다시 재지 않은 shard의 크기는 마지막 측정에 이 빌드가 넣은 양을 더해 어림한다. 14일 넘게 쓰지 않은 옛 형식 판의 폴더(`v<번호>`)도 지운다.
- 한도는 기본 100 GiB이고 `ROCKS_COMPILE_STORE_MAX_GB`로 바꾼다. 드라이브의 빈 공간이 200 GiB(작은 드라이브는 크기의 5분의 1)보다 적으면 새 결과를 넣지 않고 한 줄로 알린다. 있는 것은 계속 받는다(`ROCKS_COMPILE_STORE_MIN_FREE_GB`, BR50). 24시간 지난 임시 파일을 지운다. 시각은 주입한 시계로 판단한다.
- **비우기**: `Rocks.Build.Cli clear-compile-store --root .`가 지금 형식 판의 항목과 blob을 모두 지운다. 항목부터 지우므로 도는 빌드는 miss로 보고 컴파일한다. 다른 프로세스가 정리 중이거나 읽는 중이라 남은 파일이 있으면 알리고 1로 끝난다. 이미 받은 출력은 그대로이므로, 그것까지 되돌리려면 `ROCKS_INCLUDE_CHECK=shadow`로 한 번 짓는다(3.5절).
- 규모(실측): Commandlet Debug 한 번의 object가 2,872개·491 MiB다. 100 GiB면 서로 다른 입력의 전체 빌드 200번쯤을 담는다. EngineTests Debug는 한 벌이 5.5 GiB라 18벌쯤이다. C: 여유 공간은 523 GB다.

### 3.7 메타 결과 공유(SCS5)

- 대상은 리플렉션 모듈의 생성 결과다(`MetadataResultStore`): 생성 헤더·소스, descriptor, binding schema, identity inventory를 묶은 blob 하나와 도구가 남긴 글. `ROCKS_META_INCREMENTAL=on`이고 새 앞단(header)일 때만 쓴다.
- key는 2.3절의 key와 같은 값을 3.3.2절 규칙으로 정규화한 것이다. 새 앞단은 key가 담은 파일(모듈의 헤더, import descriptor, 정의 헤더, 명세)만 읽는다(기록 117개 모듈에서 key 밖의 의존 0개 — 2027-01-02 실측). key 밖의 파일을 읽었거나 폴더를 열거한 실행은 넣지 않는다(`MetadataRunner.SharingOf`).
- **identity inventory만 소스의 절대 경로를 담는다**(같은 실측). `<R>`로 바꿔 두고 받을 때 지금 루트로 되돌린다. 다른 생성물이 작업 사본의 경로나 출력 폴더 이름을 담으면 넣지 않고 그 이유를 알린다.
- 출력 폴더가 `<O>`로 정규화되므로 같은 작업 사본의 다른 타깃과도 나눠 쓴다.
- 받은 결과는 stage에 풀고 생성한 것과 같은 길로 게시한다. 지역 기록도 남아 다음 빌드부터는 지역 hit다. 넣는 것은 메타 단계의 안정 검사(2.6절)를 통과한 실행이 게시본을 다시 해시하며 한다.
- **도구가 작업 사본과 commit에 기대지 않아야 한다.** 도구 ID는 도구 디렉터리의 내용이다(2.3절). .NET SDK는 기본으로 commit 번호를 어셈블리의 `InformationalVersion`에, 소스의 절대 경로를 PDB에 넣는다. 그래서 commit한 뒤 도구를 다시 지으면 소스가 그대로여도 메타데이터를 모두 다시 만들었다 — 공유와 상관없이 모든 작업 사본이 내던 비용이다(EngineTests 2–21분). `Programs/Directory.Build.props`가 둘을 끈다(`IncludeSourceRevisionInInformationalVersion`, `PathMap`). Visual Studio 안의 빌드는 중단점 때문에 실제 경로를 둔다. 도구가 최신인지 보는 검사(`SourceFreshness`)는 `/_/`를 저장소 루트로 읽는다.
- 셰이더 파라미터(모듈 셋)는 clang으로 읽어 key 밖의 헤더에 기댄다. 먼저 찾아지는 새 헤더를 지역 판정이 보지 않으므로 아직 나눠 쓰지 않는다.
- `verify`는 모듈마다 새로 만든 결과를 같은 key의 저장된 결과와 견주고, 견준 수와 다른 수를 `Rocks metadata: compile store:` 줄에 적는다. key가 같은 결과가 없던 모듈은 견준 수에 넣지 않는다.
- `meta-ids-set`은 출력이 없어 저장소에 넣지 않는다(검사 자체가 수 초다).

### 3.8 시험 환경

- 시험 하네스(Rocks.Build.Tests·IntegrationTests·ToolTests·CI)의 기본은 저장소 **off** 또는 시험마다 만든 임시 `ROCKS_COMPILE_STORE_DIR`다. 사용자의 실제 저장소(기본 작업 사본의 `out/CompileStore`)를 시험이 읽거나 쓰지 않는다.
- CI 작업 흐름(`.github/workflows/foundation.yml` 등 빌드를 부르는 모든 작업 흐름)에 `ROCKS_COMPILE_STORE=off`와 `ROCKS_META_INCREMENTAL`의 값을 명시한다(8.1절). 저장소의 `off`는 기본값이 `on`일 때만 뜻이 있다(BR48).
