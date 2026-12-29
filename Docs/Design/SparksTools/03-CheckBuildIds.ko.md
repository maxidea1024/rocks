# Sparks 도구 — LC8a·LC8b 명령줄 도구

[목차](README.ko.md)

## 6. LC8a 구현(개정 2)

- **표준 스트림:** PlatformBase `Platform/StandardStream.h`(PlatformLayer "표준 스트림" 절). 결과 형식은 PlatformBase 규약(`FileTransfer`)이다(PlatformBase는 Core의 `Result`·`StringView`를 쓰지 않는다).
- **SparksTools:** `RunCommand(allocator, files, arguments, CommandOutput&)` → 종료 코드(T4). 작업 공간(`Private/Workspace`)은 인자 경로(폴더·`.spark`)에서 그 자신이나 조상 폴더의 `SparksPackage.json5`를 찾아 그 뿌리부터, 없으면 그 폴더 아래 패키지들을 훑는다(숨은 폴더 `.*` 제외, 깊이 32, 패키지 뿌리 중복은 한 번). 패키지 밖 `.spark`, 패키지가 하나도 없음, ID manifest 둘은 배치 오류(1), 읽기 실패는 3. 원문은 상한 + 1 byte까지 읽어 컴파일러가 S0103을 낸다. 진단 경로는 인자 표기 기준(`\` → `/`)이다. `check`는 진단과 `N errors in M modules`, `dump`는 모듈마다 `== 경로` 머리 줄과 덤프(그 단계 전에 멈춘 모듈은 안내 한 줄), 파일 인자면 그 모듈만.
- **프로그램:** `Programs/SparksCli`(대상 `SparksCli` — Launch Tool 진입, 표준 스트림 출력). 수동 확인(2026-11-23 Windows): 콘솔·리디렉션 출력, 종료 코드 0·1·2.
- **시험:** `SparksTools_CheckReportsDiagnosticsAndExitCodes`(폴더·파일 인자, 숨은 폴더·낯선 파일 무시, 패키지 밖·없는 경로), `SparksTools_UsageErrors`(8가지), `SparksTools_DumpPrintsEachModule`(경로 순·파일 인자·진단 있는 IR), `SparksTools_CommandAllocationFailure`(check·dump 전수), `SparksTools_CheckMatchesConformanceCorpus`(stage 지시 없는 corpus 사례 63개 — 폴더 사례는 그 폴더, 파일 사례는 임시 패키지 — 진단 열과 종료 코드가 `.expect`와 같다), `StandardStream_*`.
- **한계:** `stage` 지시가 있는 corpus 사례(113개)는 CLI가 모든 단계를 컴파일해 비교하지 않는다. 표준 입력 읽기의 실제 사용(언어 서버)은 LC8e.

## 7. LC8b 설계(개정 3)

### 7.1 build

- **인자:** `sparks build [--schema <폴더>]... --out <폴더> <경로>...`. `--out`은 `build`에만, 한 번만 쓴다(사용법 오류: `'build' needs --out <folder>`, `'--out' is only for 'build'`, `'build' takes one --out`).
- **컴파일:** check와 같다(모든 단계). 진단이 있으면 진단과 요약 줄만 쓰고 파일은 하나도 쓰지 않는다(1).
- **쓰기:** 모듈(진단 경로 byte 순)마다 `<출력>/<패키지 이름>/<모듈 경로>`(끝 `.spark` → `.sparkc`, `/` 구분 — 폴더는 `MakeDirectoryTree`로 만든다). byte는 `WriteBytecodeFile`. 대상이 이미 있고 byte가 같으면 쓰지 않는다. 다르면 같은 폴더의 임시 파일(`<대상>.<GUID 32자>.tmp`, CreateNew)에 다 쓰고 Flush·Close한 뒤 `Replace`로 교체한다(실패하면 임시 파일을 지운다 — 대상은 그대로). 파일마다 원자적이고 여러 파일 사이는 원자적이지 않다(중간 실패면 앞 모듈은 새 것, 뒤 모듈은 옛 것 — 다시 돌리면 맞춰진다).
- **출력:** 요약 줄 `0 errors in M modules`과 `wrote K of M modules`(K는 내용이 바뀌어 쓴 수). 입출력 실패는 표준 오류에 `<대상 경로>: cannot write the file`(또는 `cannot create the folder`) 한 줄과 3.

### 7.2 ids

- **인자:** `sparks ids [--schema <폴더>]... <경로>...`.
- **컴파일:** 모든 단계. 진단이 있으면 진단과 요약만 쓰고 발급하지 않는다(1 — SparksBytecode 6.1절 "오류가 있는 컴파일에서 도구는 발급하지 않는다"). 대기가 없으면 요약과 `no pending IDs`(0, 아무것도 쓰지 않는다).
- **편집(패키지마다):** 대기 이름 키의 첫 `/` 앞이 패키지 이름이다. 기존 manifest(작업 공간의 `*.rocksids.json` — 컴파일러가 S1006 없이 읽은 것)를 Core JSON reader로 항목 목록(kind·name·id·aliases·retired)으로 읽고 대기를 세 차례로 적용한다. (1) 옛 이름이 있는 type 대기: 활성 `type` 항목 `옛 이름`을 `새 이름`으로 바꾸고 옛 이름을 aliases에 더한다. 주인이 `옛 이름`인 멤버 항목(field·subobject·function·rpc·enumCase — 은퇴 항목 포함, C# `Rename`과 같다)도 주인 부분을 바꾸고 옛 이름을 aliases에 더한다. (2) 옛 이름이 있는 멤버 대기: 같은 규칙으로 그 항목만(옛 이름과 새 이름의 주인이 다르면 실패 — C#의 "explicit migration"). (3) 옛 이름이 없는 대기: 새 항목(새 GUID, aliases 없음, 활성). 주인(owner)은 C# `StableIdManifest.Owner`와 같다(마지막 `/` 뒤 첫 `.`의 다음 `.` 앞까지). 옮길 항목이 없거나(활성 항목 없음) 겹치면 내부 불일치로 실패한다(1 — 컴파일러가 대기를 냈다면 일어나지 않는다).
- **직렬화:** `{"schema": 1, "entries": [...]}` — 항목은 kind, 같으면 name의 byte(ordinal) 순, 항목 안 키 순서는 `kind`·`name`·`id`·`aliases`·`retired`, aliases는 byte 순, 들여쓰기 2칸·LF·끝 LF 하나(Core `JsonWriter` 기본 형식 = C# `System.Text.Json` `WriteIndented` + `"\n"`). 이름은 ASCII 식별자·`/`·`.`·`(`·`)`뿐이라 두 writer의 escape가 같다(C# 기본 encoder가 escape하는 비 ASCII·`<>&'+`는 Sparks 키에 없다). 16 MiB(C# `MaximumIdentityBytes`)를 넘으면 실패.
- **확인:** 새 manifest 원문들로 작업 공간을 다시 컴파일해 진단 0·대기 0이어야 쓴다(아니면 쓰지 않고 1 — `issuing the IDs did not settle the packages`).
- **쓰기(C# `StableIdManifest.Update`와 같은 규약):** 대상은 기존 manifest 경로, 없으면 패키지 뿌리의 `<패키지 이름>.rocksids.json`. `<대상>.lock`을 CreateNew로 만든다(있으면 `<대상>.lock: the manifest is locked by another tool (delete the lock file if no tool is running)` — 1, 비정상 종료로 남은 잠금은 사람이 지운다). 잠금 아래에서 대상을 다시 읽어 적재 때 byte와 같은지(없던 파일은 여전히 없는지) 본다(다르면 `the manifest changed while the IDs were issued` — 1). 임시 파일 `<대상>.<GUID 32자>.tmp`(CreateNew)에 쓰고 Flush·Close·`Replace`, 끝에 잠금을 지운다(실패 경로 포함). 패키지 사이는 원자적이지 않다.
- **출력:** 쓴 manifest마다(manifest 진단 경로 byte 순 — 쓰기 순서도 같다) `<manifest 진단 경로>: N new, R renamed`(R은 type·멤버 rename 대기 수 — 멤버 승계로 함께 옮긴 항목은 세지 않는다), 종료 0.

### 7.3 시험(LC8b)

- `SparksTools_BuildWritesModules`: 출력 경로·byte가 `WriteBytecodeFile`과 같고 다시 읽혀 verifier를 통과, 두 번째 build는 `wrote 0 of M`이고 수정 시각이 그대로, 원문을 바꾸면 그 모듈만 다시 씀, 진단이 있으면 출력 폴더를 만들지 않음, 사용법 오류 3가지.
- `SparksTools_IdsIssuesAndRenames`: type rename(멤버 승계·은퇴 멤버 포함)·멤버 rename·새 enumCase·handler 발급을 한 번에 — 결과 byte가 golden `Tests/Data/IdsGolden.rocksids.json`(새 ID 두 자리만 실제 값으로 바꿔 대조)과 같고, 다시 `ids`는 `no pending IDs`, `check`는 0. manifest 없는 패키지는 `<패키지>.rocksids.json`을 새로 만든다. 진단이 있으면 발급하지 않는다.
- `SparksTools_IdsLockAndConcurrentChange`: 잠금 파일이 있으면 1(파일 그대로), 잠금을 잡은 뒤 manifest가 바뀌면 1(끼운 FileSystem이 잠금 생성 직후 manifest를 바꾼다 — 시각에 기대지 않는 gate), `Replace` 실패면 3이고 잠금·임시 파일이 남지 않으며 원본 그대로.
- C# 왕복(`Rocks.ToolTests` `StableIdManifestTests`): 같은 golden을 `StableIdManifest.Load`·직렬화하면 byte가 같다(두 도구의 정규형이 같음).
- 할당 실패 전수: build·ids(매 시도 전에 원본 manifest·출력 폴더를 되돌린다 — 실패해도 잠금·임시 파일이 남지 않는다).

### 7.4 구현과 리뷰 반영(개정 4)

- **파일:** `Private/Command.cpp`(인자·분기 — 명령 이름을 옵션보다 먼저 검사), `CommandInternal.h`(명령 문맥), `BuildCommand.cpp`, `IdsCommand.cpp`, `IdManifest`(항목 읽기·rename·추가·직렬화), `ToolFiles`(비교·임시 파일 교체·GUID 32자), `Workspace`(파일 시스템 경로·패키지 뿌리·ID manifest 덮어쓴 컴파일). C# `StableIdManifest.Serialize`는 시험이 부르도록 `internal`이다.
- **컴파일러 승계 판정(SparksBytecode 6.1절 개정):** `@formerly`와 주인 rename 승계를 차례 넷으로 맞춘다 — (a) type의 `@formerly`, (b) `@formerly` 없는 멤버의 승계, (c) 멤버의 `@formerly`, (d) `@formerly`로 잇지 못한 멤버의 승계. 승계 대상이 은퇴 항목이면 S1007, 이미 다른 선언이 이었으면 S1008이다. 전에는 선언 순서대로 한 번에 맞춰 (1) 은퇴 멤버와 같은 이름을 type rename 뒤 다시 선언하면 진단 없이 새 발급 대기가 되고, (2) `@formerly("Old") var Fresh`가 `var Old`보다 앞이면 `Old`가 새 발급 대기가 됐다 — 둘 다 도구의 type rename이 옮긴 항목과 이름이 겹쳐 manifest가 C# 검사를 통과하지 못한다(`ids`는 확인 단계에서 막혔다). 발급 대기 목록은 맞춤 뒤 선언 순으로 만든다.
- **S1006 보강:** 최상위의 `schema`·`entries` 밖 키, 항목의 다섯 키 밖 키를 거부한다(C# `Load`와 같다 — 도구가 다시 쓸 때 모르는 키가 사라지지 않게). 같은 키 둘은 JSON reader가 거부한다.
- **도구의 자체 검사:** rename·추가가 같은 kind의 이름·alias(은퇴 포함 — C# `Validate`의 이름 집합)와 겹치면 그 대기에서 멈추고 1(`cannot rename …`·`cannot add …: the name is taken`). 확인 컴파일이 실패하면 그 진단과 남은 대기를 표준 오류에 쓴다. 이 셋과 manifest 읽기 실패(`cannot read the ID manifest`)는 컴파일러가 S1006·S1007·S1008 없이 대기를 냈다면 일어나지 않는 방어 경로다(명령 시험으로는 닿지 않는다 — 컴파일러 판정은 `SparksStableIds_*`가 시험한다).
- **build 오류 문장:** `--out`을 경로로 쓸 수 없음(`cannot use the output folder`), 모듈이 `.sparkc` 표 상한을 넘음, 교체 뒤 폴더 기록 실패(NotDurable — `the file was replaced, but the folder could not be flushed to the storage`, 새 내용은 이미 보인다)를 한 줄로 알린다(3). 할당 실패만 문장 없이 3이다.
- **한계 — 잠금 공유 모드:** PlatformBase `File`은 Windows에서 언제나 읽기·쓰기·삭제 공유로 연다. 그래서 C#(`FileShare.None`)과 달리 `sparks ids`가 잡은 잠금은 다른 프로세스가 지울 수 있다. 사람이 쓰는 중인 잠금을 지우고 두 번째 실행이 잠금을 잡으면 첫 실행이 끝에서 그 잠금을 지울 수 있다(같은 원본에서 시작한 두 쓰기 중 하나의 발급을 잃는다 — 손상은 없다, 잠금 아래 비교가 원본 변경을 잡는다). POSIX에는 공유 모드가 없어 C#도 같은 한계다. 배타 열기 모드는 PlatformBase에 요구가 생기면 더한다.
- **시험(7.3절 + 리뷰):** `SparksTools_BuildWritesModules`(NotDurable 포함), `SparksTools_IdsIssuesAndRenames`, `SparksTools_IdsSeveralPackages`(기존·새 manifest 섞임, `Game`·`GameX`, 인자 순서와 무관한 결과 순서), `SparksTools_IdsLockAndConcurrentChange`, `SparksTools_BuildIdsAllocationFailure`, `SparksTools_UsageErrors`(build 인자 4가지·알 수 없는 명령 우선), `SparksStableIds_CarriedMemberRetiredOrClaimed`(두 선언 순서), `SparksStableIds_InvalidManifestsS1006`(모르는 키·같은 키), C# `StableIds.SerializationMatchesSparksIds`. 수동 확인(2026-11-23 Windows): `SparksCli`의 `ids`(발급·재실행 `no pending IDs`), `build`(재실행 `wrote 0 of 2`), `--out` 없음(2).

### 7.5 관리 출력 모드와 ID 발급(개정 22 — EI6d1)

Rocks.Build compile action(ScriptRuntime 33장 32.83절)이 쓰는 모드다. 세부 결정은 그 절이 정본이다.

- **발급 대기 거부:** `build`는 발급 대기가 있으면 아무것도 쓰지 않고 1이다(`sparks: N stable IDs are pending; run 'sparks build --issue-ids' or 'sparks ids' to issue them`). 7.1절의 "대기 선언은 ID 0으로 쓴다"를 바꾼다(실행 중 등록이 ID 0을 받지 않게).
- **`--issue-ids`:** `build`만, 한 번. 대기가 있으면 `ids`와 같은 편집·확인 컴파일·잠금 쓰기를 하고(manifest마다 `<경로>: N new, R renamed` 줄), 확인 컴파일의 결과로 모듈을 쓴다. 대기가 없으면 발급하지 않는다.
- **`--strip server|client`(개정 34):** `build`·`dump`만, 한 번. 대상 빌드가 돌리지 않는 코드의 본문을 뺀다(SL 14.7절). 진단과 발급은 이 값과 무관하다. `--issue-ids`의 확인 컴파일도 같은 값이다.
- **`--program <파일>`(관리 출력 모드):** `build`만, 한 번.
  - `--declarations`를 함께 주면 선언 묶음 `.sparkdecl`을 모듈 폴더에 쓰고 목록의 `declarations` 칸에 적는다. source eval이 읽는다([출시](../SparksRelease.ko.md) 8.1절). `--program` 없이는 쓸 수 없다.
  - 모듈 이름은 내용 주소 `<out>/<패키지>/<모듈 경로>.<h>.sparkc`(`h`는 파일 byte BLAKE3의 앞 32 hex)다.
  - 모듈을 모두 쓴 뒤 프로그램 목록(`{"format": 1, "modules": [...]}` — 적재 순서, `package`·`path`·`file`·`fileHash`·`contentHash`·`interfaceHash`, 순환 묶음 `cycle`)을 원자적으로 교체한다. `--strip`을 줬으면 `format` 다음에 `"strip": "server"|"client"`를 적는다(개정 34 — 없으면 뺀 코드가 없는 프로그램이다).
  - `file`은 목록 파일 폴더 기준 상대 경로(`/` 구분 — 예: 목록 `<출력>/Sparks/Program.sparkprogram.json`, `--out` `<출력>/Sparks/Modules`이면 `Modules/<패키지>/<모듈 경로>.<h>.sparkc`)다(개정 24). 그래서 `--out`은 목록 폴더이거나 그 아래여야 한다. 두 경로는 작업 폴더 기준으로 절대 경로로 만든 뒤 구간 단위로 비교한다(링크를 따라가지 않는다). Windows는 ASCII 대소문자를 가리지 않는다(호출자마다 표기가 다를 수 있다 — `file` 앞 폴더는 `--out` 표기를 따른다). 경로로 쓸 수 없는 값(형식 거부)은 사용법 오류가 아니라 실패 1과 "the '--out' and '--program' paths could not be compared (<오류>)"다(EI6e2 리뷰 반영).
  - 새 목록과 바로 앞 목록 어디에도 없는 `.sparkc`를 파일 이름으로 비교해 지운다.
  - `<out>/.lock`을 CreateNew로 잡고 끝에 지운다(있으면 1).
  - 출력 줄: `wrote K of M modules` 다음에 `program changed`·`program unchanged`, 지운 것이 있으면 `removed N files that are not in the program`(모듈과 선언 묶음을 함께 센다).
  - 목록의 수정 시각은 작업 공간을 읽기 전에 잡은 시각으로 찍는다(개정 26 — 새로 쓴 목록도, compile 도중 저장한 원천이 목록보다 늦게 남아 원천보다 오래됨으로 보이게). `program unchanged`여도 그렇다(개정 25 — 목록 시각은 마지막 성공한 compile 시각이다. 주석만 고친 저장도 원천보다 오래된 목록으로 보이지 않게). 바꾸지 못하면 "cannot update the file time"과 1이다.
  - 경로가 없으면(개정 23) 작업 공간을 읽지 않고 빈 프로그램(`"modules": []`)을 쓰고 정리한다(`0 errors in 0 modules`). 경로를 줬는데 패키지가 없으면 지금처럼 오류다(`no package found`). 관리 출력이 아닌 명령은 지금처럼 `no path given`이다.
- **사용법 오류:** `'--program' is only for 'build'`, `'build' takes one --program`, `'--program' needs a file`, `'--issue-ids' is only for 'build'`, `'--issue-ids' is given twice`, `'--strip' is only for 'build' and 'dump'`, `'--strip' is given twice`, `'--strip' needs 'server' or 'client'`, `'--out' must be the folder of the --program file or a folder below it`(개정 24 — 작업 공간을 읽기 전에 본다).

### 7.6 구조 출력·은퇴·링크 거부(개정 27 — EI6f4a)

편집기 저장 compile이 진단·진행을 구조로 받고 S1005를 편집기에서 고치기 위한 도구 쪽 계약이다. 결정과 근거는 ScriptRuntime 36장 32.112절(f4-D1–D3)이 정본이고, 여기에는 도구 계약만 적는다.

- **`--json`(`check`·`build`·`ids`만 — 다른 명령은 사용법 오류, 두 번도 사용법 오류):** 표준 출력이 JSON Lines다(compact 객체 한 줄씩). 글 줄은 쓰지 않고 표준 오류는 글 그대로다.
  - `{"kind":"progress","stage":"load|compile|issue|write","done":k,"total":n}`: 단계 경계(0/n·n/n)와 `write`의 모듈마다다. 그 자리에서 쓴다(`CommandOutput::WriteOutput`은 돌아오기 전에 대상에 넘긴다). `load`는 total 0(모름)이다.
  - `{"kind":"diagnostic","code","name","path","line","column","endLine","endColumn","message","explanation","fix","actions"}`: 글 출력과 같은 순서다. `path`는 작업 폴더 기준 절대 경로이고 구분자는 `/`다. 위치는 1부터, 열은 code point, 끝은 범위 뒤 위치다. span 없는 진단은 위치 넷이 없고, 빈 `explanation`·`fix`와 없는 `actions`도 키가 없다. S1005는 `actions:[{"kind":"retireId","entry":"<kind>:<manifest 키>"}]`를 단다(진단 범위 시작에 `name` 값이 있는 manifest 항목).
  - `{"kind":"result","command","diagnostics","modules","exit",...}`: 본문까지 간 실행의 마지막 줄이다(종료 0·진단·본문의 1). `exit`는 그 실행의 종료 코드다(출력 폴더 잠금처럼 진단 없이 본문에서 끝난 실패를 가른다). `build`는 `written`과, `--program`이면 `program`(`changed`·`unchanged`)·`removed`다. `ids`는 늘, `build --issue-ids`는 발급까지 갔을 때 `issued`·`renamed`·`retired`다. 사용법 오류(2), 본문 전 작업 공간 오류(1), 입출력·할당 오류(3)에는 result가 없다.
- **`ids --retire <kind>:<키>`(반복 — 같은 항목 두 번은 사용법 오류):** kind는 `type`·`field`·`subobject`·`enumCase`다. 항목마다 이 컴파일이 S1005로 알린 manifest 항목이어야 한다. 아니면 `<manifest>: cannot retire <kind> <키>: <사유>`(사유 `there is no such entry`·`it is already retired`·`it is not reported as lost (still declared, named by @formerly, or its module has errors)`·`a module of its package has errors (an @formerly there is not judged)`)로 종료 1이고, 아무것도 쓰지 않는다. 마지막 사유의 S1005에는 `--json`의 `retireId` action도 싣지 않는다(개정 30 — 누르면 늘 거부되는 빠른 수정이다). 마지막 사유는 개정 29다: 진단이 난 모듈의 `@formerly`는 판정되지 않아 그 모듈로 옮긴 선언의 옛 자리가 S1005로 보일 수 있다(`@formerly`는 패키지 안에서만 잇는다). 은퇴는 그 패키지 밖에 남은 진단과 무관하게 쓴다(개정 28). 남은 진단이 없으면 은퇴(`retired: true`)가 발급 대기 처리보다 먼저 같은 편집에 들어가고 확인 컴파일을 한다. 남은 진단이 있으면 은퇴만 쓰고 종료 1이다(발급·확인 컴파일 없음). 잠금·교체 규칙은 7.2절 그대로다. 은퇴한 항목의 S1005는 그 패키지 manifest를 썼을 때만 출력과 수에서 빠진다(앞 패키지를 쓴 뒤 실패하면 쓰지 못한 패키지의 것만 남는다 — 개정 29). 결과 줄은 `<manifest>: N new, R renamed, T retired`다(T가 0이면 `, T retired`가 없다 — 지금 줄 그대로).
- **링크:** `Workspace::Walk`는 숨은 이름(`.`로 시작)이 아닌 링크를 종류와 상관없이 따라가지 않는다. 패키지 안이면 `<경로>: the Sparks tools do not follow links inside a Sparks package`로 종료 1이고, 패키지를 찾는 폴더면 `sparks: note: <경로>: a link outside the Sparks packages is not followed`를 stderr에 쓰고 계속한다(개정 28). 인자로 받은 경로 자체는 보지 않는다.
- **시험:** `SparksToolsJsonRetireTests.cpp` — check JSON 줄(진행·진단 위치·빠른 수정·파일 전체 진단·result), build result(written·program 두 번째는 unchanged·진단 있는 build), 사용법 오류, 은퇴 양성(글·JSON)·음성(없는 항목·다른 kind·아직 선언·다른 패키지·모듈 오류 — 아무것도 쓰지 않음), 폴더·파일 링크 거부와 숨은 링크(링크를 만들 수 없는 호스트는 NOTE 줄).
