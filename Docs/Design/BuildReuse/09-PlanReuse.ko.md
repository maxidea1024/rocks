# 9. 빌드 계획 재사용(no-op 빌드 고정 비용)

[목차로](README.ko.md)

기준일: 2026-12-04. 개정 5에서 더한 장이다. 사용자 지시(2026-12-04): "매번 반복되는 빌드시간을 단축해야 다른 작업을 진행할수 있음", "도대체 뭐가 3.9기가나 차지하는거야".

## 9.1 측정(EngineModular Debug, 바뀐 것 없는 재빌드, wt-ut5)

측정은 빌드 증거의 `native.*` 단계 시간, dotnet-trace CPU 표본(`Rocks.Build.Cli` 프로세스에 붙임), GC AllocationTick 집계, `GC.GetTotalAllocatedBytes`로 했다. 다른 세션의 clang이 돌면 벽시계가 두 배까지 흔들리므로, 비교는 할당량·CPU 표본·clang 0개일 때의 벽시계로 한다.

| 항목 | 9.2 전 | 9.2 뒤 |
|---|---|---|
| Cli 벽시계(clang 0개) | 32초(ReflectionHeaderParser HP7c 마지막 줄) | 24.0초 |
| 누적 할당 | 6.9GB | 3.4GB |
| `native.actions` | 10.4초 | 4.5초 |
| `native.build-info` | 7.5초 | 3.5초 |

9.2 뒤에 남은 것(clang 0개, 24.0초)은 다음과 같다.

- 빌드 증거의 저장소 전체 소스 스냅샷과 git 조회(시작·끝, 선행 타깃에서 한 번 더): 약 5초.
- 선행 타깃 빌드: 3.1초.
- 메타 단계 판정: 2.3초.
- native 13.6초: action 판정 4.5, BuildInfo 3.5, 안정 검사 2.5, action 그래프 1.1, include 소유 1.0.

남은 3.4GB는 거의 모두 계획을 다시 만드는 비용이다.

- action 그래프 650MB: 컴파일 1882개, 하나에 인자 약 30KB.
- 의존 기록 읽기 410MB.
- BuildInfo 인자 정규화 300MB.
- IDE 지문 295MB.
- compile DB 240MB: 파일 하나가 56MB다.
- 리플렉션 헤더 탐색 225MB.

## 9.2 끝난 것(2026-12-04): OS 호출·중복 판정 줄이기

- **경로 정규화(`DirectoryPath.Full`)**: `Path.GetFullPath`와 같은 값을 돌려준다. 이미 정규화된 전체 경로는 OS를 부르지 않는다.
  - Windows `GetFullPathNameW`는 프로세스 전역 잠금을 잡아 병렬 호출이 줄을 섰다(CPU 표본 7.0초).
  - 빌드 계획(BuildInfo·BuildInputs·IncrementalStore·IncludeOwnership·ActionGraph·SourceGroups·MetadataLayout)이 이것을 쓴다.
- **포함 판정(`DirectoryPath.IsAtOrUnder`)**: 비교용 문자열을 만들지 않는다(1.7GB였다).
- **의존 기록 검증**: 항목마다 부르던 `File.Exists`(3.7초)를 `BuildInputs.Exists`로 바꿨다. 산출물이 아닌 파일은 빌드 시작 때 상태로 파일마다 한 번만 본다.
  - 기록은 byte에서 바로 읽는다.
  - 경로와 해시 철자는 공유 문자열로 둔다.
- **BuildInfo 매니페스트**: action마다 같은 header 디렉터리와 파일을 다시 판정하지 않는다. 디렉터리와 철자를 한 번씩만 본다.
- **남은 호스트 경로 검사(`ContainsHostPath`)**: 할당 없이 비교한다. Windows는 두 구분자를 같은 글자로 보므로, 섞인 철자 `C:/R\x`도 찾는다.
- **리플렉션 헤더 탐색**: 파일 byte에 표지 낱말(`ROCKS_` + 꼬리)이 없으면 문자열로 바꾸지 않는다(헤더 1885개 중 1317개). 전처리 줄 지우기는 한 번의 패스로 한다.
- **생성 헤더 가림 검사(`CheckShadowing`)**: (디렉터리, 철자) 조합마다 `File.Exists`를 부르지 않는다(2.5초). 부모 디렉터리의 파일 이름 목록을 한 번 읽어 찾는다. 이름 비교는 파일 시스템 기본 규칙을 따른다(Windows·macOS는 대소문자 무시).

## 9.3 계획 기록(UE `TargetMakefile` 대응)

UE 5.8 UBT는 타깃 계획 전체(action·소스 디렉터리별 파일 정보·외부·내부 의존·설정 추적)를 Makefile로 직렬화한다. 다음 빌드는 아래 조건이 모두 같을 때 계획을 다시 만들지 않고 읽는다. 그 뒤에는 action별 최신 판정만 한다.

- 근거: `UBT/System/TargetMakefile.cs`의 `Load`(`ReasonNotLoaded` 목록)와 `IsValidForSourceFiles`.
- 무효화 조건은 다음과 같다.
  - UBT·UHT 어셈블리가 Makefile보다 새로움
  - `Build.version`·`.uproject`·`BuildConfiguration.xml`이 새로움
  - Makefile 판이 다름
  - 명령줄 인자가 바뀜
  - config 값이 바뀜
  - 플랫폼 빌드 메타데이터가 바뀜
  - 소스 디렉터리의 수정 시각이 Makefile 생성 시각보다 새로움 → 그 디렉터리 파일 목록이 실제로 바뀌었는지 비교
  - 외부 의존(규칙 파일 등)이 새로움
  - 내부 의존(바뀐 헤더의 리플렉션 표지 여부)

Rocks도 같은 구조로 **계획 기록**(`plan-record`, 출력 디렉터리 안)을 둔다.

1. **기록 내용**: 계획 단계의 결과 전부다.
   - 규칙 배치(EngineLayout)
   - 메타 배치(모듈별 리플렉션 헤더 목록 — 메타 단계의 증분 판정은 그대로 따로 한다)
   - `NativeBuildRequest`
   - action 그래프(`NativePlan`)
   - BuildInfo 매니페스트의 계획 부분. action 블록이며, 입력 파일의 내용 digest 부분은 아니다.
   - compile DB·IDE 지문을 게시했다는 표시(내용 해시)
2. **유효 조건**: 하나라도 다르면 기록을 버리고 지금처럼 처음부터 만든다. 버린 이유는 한 줄로 알린다(UE `ReasonNotLoaded`와 같은 역할 — 조용히 버리지 않는다).
   - 기록 판(형식 상수)
   - 도구 ID: Cli·Rocks.Build·MetaCompiler 빌드 ID. 지금의 tool build ID다.
   - 명령줄 인자와 계획에 들어가는 환경 변수(정규화한 목록)
   - 툴체인 정체: 컴파일러 경로·stamp·버전 문자열
   - 규칙·설정 파일(`*.Build.cs`·`*.Target.cs`·config·CVar 파일)의 stamp 목록
   - **디렉터리 목록**: 계획이 열거한 모든 디렉터리(모듈 소스·include·리플렉션 탐색)의 이름 목록 digest. 디렉터리 수정 시각이 같으면 다시 열거하지 않는다. 다르면 열거해 digest를 비교한다(UE와 같다). 파일 추가·삭제·이름 바꿈을 잡는다.
   - **표지 상태**: 모듈 include 디렉터리의 헤더 중 stamp가 바뀐 것만 다시 읽는다. 리플렉션·셰이더 파라미터 표지 여부가 기록과 다르면 무효다. 내용만 바뀌고 표지 여부가 같으면 계획은 유효하다(메타 단계가 그 헤더를 다시 생성한다).
3. **기록으로도 매번 하는 것**: 유효 판정 뒤에도 빌드마다 하는 것은 다음이다.
   - 메타 단계 판정(BuildReuse 2장)
   - action별 최신 판정(UnityBuildPch 4.1절 2단 key)
   - 입력 안정 검사
   - BuildInfo 입력 digest(파일 stamp 기억)
   - 실행한 action의 include 소유 판정
4. **쓰기**: 계획을 새로 만든 빌드가 성공하면 원자적으로 쓴다. 실패한 빌드는 기록을 지운다. 다음 빌드가 처음부터 만든다.
5. **형식**: 이진 형식(길이 접두 UTF-8 문자열, 같은 문자열은 표 번호)을 쓴다. JSON이 아니다. 56MB 인자 문자열을 다시 조립하지 않고 읽는다(UE `BinaryArchive`와 같은 역할).

## 9.4 빌드 증거 스냅샷과 메타 배치의 경로 해소

`BuildEvidence`는 빌드 시작과 끝에 저장소 전체 소스 스냅샷과 git 상태를 찍어 "빌드 중 소스가 그대로였다"(`sourceStableDuringRun`)를 적는다. 선행 타깃 빌드에서도 한 번 더 찍는다. 판정은 그대로 두고 비용만 줄인다(BR32).

- **소스 스냅샷**: 파일 약 1.6만 개, 디렉터리 약 2.2천 개를 훑는다.
  - 예전에는 항목마다 `File.GetAttributes`를 부르고 파일마다 `FileInfo`로 다시 stat했다. 이 일을 두 번(소스 폴더 훑기, 저장소 전체의 identity 명세 훑기) 했다.
  - 지금은 디렉터리 열거(`FileSystemEnumerable`의 `FileSystemEntry`)가 주는 속성·크기·UTC 수정 시각을 그대로 쓴다. 그 stamp는 `FileInfo` 값과 같다. 열거 범위·제외 규칙·링크 거부는 같다.
  - CPU 표본 4.5–6.9초가 1.1초로 줄었다.
  - **나란히 읽기**(2027-01-01, BR38): 폴더 훑기와 파일 해시를 8개씩 나란히 한다. 비용은 CPU가 아니라 기다림이다. 파일 약 4.4만 개, 폴더 약 5천 개에서 폴더 하나를 여는 데 2–10 ms, 새로 체크아웃한 파일을 처음 읽는 데 15–17 ms가 들었고(디스크 필터 때문으로 짐작하며 확인하지는 못했다), 한 줄로 하면 새 worktree의 첫 빌드가 시작하는 데만 343–538초, 끝내는 데 58–63초가 걸렸다.
  - digest는 읽은 순서가 아니라 정렬한 경로 순서로 만든다. 값은 전과 같다. 오류도 원래 종류로 던진다.
  - identity 명세 훑기는 앞에서 모두 센 최상위 폴더(`Core`, `Engine` 등)에 다시 들어가지 않는다.
  - 루트 아래에 있어도 `.git`이 든 폴더는 다른 작업 사본이라 세지 않는다. 전에는 메인 작업 사본의 빌드가 `.claude/worktrees` 아래까지 훑었고, 거기서 명세가 바뀌면 빌드 중 소스 변경으로 보았다.
  - 같은 트리를 번갈아 잰 결과(다른 빌드가 도는 중): 해시를 기억하지 않을 때 199·220초 → 79·28초, 기억할 때 50·56초 → 2.7·3.0초. digest는 모두 같았다.
- **메타 배치의 헤더 읽기**(2027-01-01): 리플렉션 표지를 찾으려고 닿는 모듈의 헤더를 모두 여는데, 모듈마다 차례로 열었다. 배치를 계산하기 전에 8개씩 나란히 읽어 둔다(`ReflectionHeaderScan.ReadAhead`). 찾은 헤더와 오류는 전과 같다. EngineTests 계획에서 `prepare.layout`이 4–10초에서 2–4초가 됐다.
- **도구의 최적화**(2027-01-01, BR39): 빌드 도구는 늘 Debug 출력에서 도는데, 그 출력이 JIT 최적화를 끈 채 지어졌다. 계획 단계는 대부분 CPU 시간이라 그대로 손해였다. `Programs/Directory.Build.props`에서 켠다. 도구를 디버거로 한 줄씩 볼 때는 `-p:Optimize=false`로 짓는다.
- **BuildInfo의 인자 정규화**(2027-01-01): 같은 인자(include 디렉터리, 정의, 경고)를 compile마다 다시 바꾸고 검사했다. 철자마다 한 번만 한다.
- 위 셋을 함께 넣고 EngineTests를 계획만 한 결과(바뀐 것 없음, 다른 빌드가 도는 중이라 어림): 70–106초 → 39–46초. `compile_commands.json`, BuildInfo 명세, 메타 생성 파일 6,050개는 전과 같았다.
- **첫 액션의 시각**(2027-01-01): 파일 시각은 시스템 시계보다 성기므로, 액션 시작 50 ms 전까지 쓰인 파일은 도는 동안 바뀐 것으로 본다. 도구가 빨라지자 저장하자마자 시작한 작은 빌드가 이 틈에 들어 실패했다. 엔진은 부른 때부터 그만큼 지난 뒤에 첫 액션을 시작한다. 실제 타깃은 계획에만 몇 초가 들어 기다리지 않는다.
- **git 조회**(`rev-parse`·`status --porcelain`): 시작과 끝을 합쳐 약 0.2초라 그대로 둔다. 프로파일의 async 프레임에 잡힌 큰 값은 그 뒤의 일이 함께 잡힌 것이다.
- **메타 배치의 `Canonical`**(symlink 해소): 헤더마다 경로 구성 요소마다 `Directory.Exists`·`ResolveLinkTarget`를 불렀다(1.8초). 이제 배치 계산 한 번 안에서 해소한 앞부분(해소된 디렉터리 + 구성 요소 철자 → 결과)을 기억한다. 키는 철자 그대로(Ordinal)다 — 결과가 입력 철자의 대소문자를 지킨다.

native 밖 시간(빌드 증거 시작·끝, 규칙·메타 배치)은 4–5초에서 약 3초가 됐다.

## 9.5 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| BT-A1 | 9.2 — **끝(2026-12-04)**, 리뷰 반영(빌드 중 지워진 의존 파일은 다시 실행, UTF-32 BE BOM, 읽을 수 없는 디렉터리, `CONIN$`·`CONOUT$`·NUL 문자, 버퍼 크기) | Rocks.Build.Tests 123 묶음(Full 동치·리플렉션 헤더 탐색 시험 추가), 통합 시험, 형식 검사 통과 |
| BT-P1 | 계획 기록 형식·읽기·쓰기·유효 조건(9.3 1·2·4·5), 무효 이유 한 줄 | 시험: 조건마다 하나씩 바꿔 무효 이유가 나오는가, 바꾸지 않으면 기록을 쓰는가, 기록으로 만든 계획이 처음부터 만든 계획과 같은가(직렬화 왕복 동일) |
| BT-P2 | Cli가 기록으로 규칙·메타 배치·native 계획을 건너뜀(9.3 3) | no-op 벽시계·할당 측정, 새 `.cpp`·새 헤더·표지 추가·규칙 수정 각각에서 처음부터 만든 빌드와 같은 결과 |
| BT-P3 | 9.4 — **끝(2026-12-04)** | ToolTests `SourceSnapshot`·`Evidence.`·`IdentityInventory` 11개, 통합 시험, no-op 메타 action 42개 모두 건너뜀(배치 결과 같음) |
| BT-A3 | **끝(2026-12-04)**: `DirectoryPath.Full`이 Windows의 `/` 철자(규칙 경로)와 `Full(path, base)`의 뿌리 없는 상대 경로도 OS 호출 없이 정규화한다(바꾼 철자가 정규화된 전체 경로일 때만 — 값은 GetFullPath와 같다). BuildInfo `PortablePaths.Relative`는 root 아래 경로면 GetRelativePath(두 인자를 다시 정규화) 대신 뒷부분을 쓴다 | Rocks.Build.Tests 123 묶음(상대·`/` 철자 동치 추가), EngineModular 동기화 빌드 뒤 no-op executed=0(BuildInfo 키 그대로) |
| BT-A2 | 파일 정체(크기·수정 시각·파일 ID)를 디렉터리 단위로 받는다. 디렉터리 핸들 하나로 `GetFileInformationByHandleEx(FileIdBothDirectoryInfo)`를 부르고, 볼륨 일련번호는 그 핸들의 `GetFileInformationByHandle`에서 얻는다. 지금은 파일마다 핸들을 열어 `GetFileInformationByHandle`을 부른다(no-op CPU 표본 `OpenHandle` 1.75초). 핸들 없이 이름으로 묻는 `GetFileInformationByName`(Windows 11 24H2)은 이 기계(26300)에서 `VolumeSerialNumber`·`FileId128` 칸을 0으로 준다(바이트 덤프로 확인). 그래서 지금 기록된 정체 문자열(`볼륨:파일색인`)과 같은 값을 만들 수 없어 쓰지 않는다 | 정체 문자열이 파일마다 여는 방식과 같음(시험), no-op CPU |
| BT-D | 조용한 때 측정을 스펙 표에 적음 | clang 0개 측정 3회 |

## 9.6 결정

| ID | 결정 | 버린 대안 |
|---|---|---|
| BR31 | 계획 기록의 유효 판정은 UE `TargetMakefile`처럼 stamp·디렉터리 목록·표지 상태로 한다. 헤더 내용 해시는 보지 않는다 | 모든 입력의 내용 해시로 key를 만듦: 그 해시를 내는 비용이 지금 다시 만드는 비용과 비슷하다 |
| BR32 | 빌드 증거의 저장소 전체 소스 스냅샷은 모든 명령에서 그대로 찍되, 디렉터리 열거 정보로 찍는다(9.4절) | `build`에서 생략: 판정이 바뀐다(빌드 중 소스 변경을 빌드 증거가 더는 잡지 못한다). 비용만의 문제라 열거로 충분하다 |
| BR38 | 소스 스냅샷은 8개씩 나란히 읽는다. CPU 수에 맞추지 않는다(9.4절) | 한 줄로 읽음: 파일마다의 기다림이 그대로 쌓인다. 16개: 재 보니 8개보다 28%만 빨랐고, 여러 빌드가 함께 돌 때 서로 더 막는다 |
| BR39 | 빌드 도구의 Debug 출력을 최적화해서 짓는다(9.4절) | 도구를 Release로 옮김: 출력 경로를 적은 스크립트·문서·CI가 모두 바뀌고 얻는 것은 같다 |
| BR33 | 기록은 이진 형식이다 | JSON: 56MB 인자를 다시 조립하고 파싱하는 비용이 남는다 |
