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
| BR33 | 기록은 이진 형식이다 | JSON: 56MB 인자를 다시 조립하고 파싱하는 비용이 남는다 |

## 9.7 다시 잰 값과 다음 후보(2027-01-01)

### 측정

Commandlet Debug에서 바뀐 것 없이 다시 빌드했다(executed 0, cached 2,974, J4). 한 번만 쟀고 다른 빌드가 함께 돌고 있었다. 그래서 절댓값이 아니라 어느 구간이 큰지만 본다. 조용할 때의 값은 BT-D에서 잰다.

`Build time`은 67초였고, 아래 구간의 합은 66초다.

| 묶음 | 초 | 구간(초) | 줄이는 방법 |
|---|---|---|---|
| 계획을 다시 만듦 | 22.9 | `native.build-info` 12.2, `prepare.layout` 3.4, `native.action-graph` 3.0, `native.plan-files` 1.5, `prepare.rules` 1.4, `native.validate` 1.4 | BT-P1·P2, 후보 가 |
| 입력과 출력이 그대로인지 확인 | 12.1 | `native.stability-check` 4.7, `native.compile-freshness` 3.6, `native.actions` 2.5, `native.input-snapshot` 1.4 | BT-A2 |
| 메타 단계 판정 | 11.9 | `metadata` | 후보 다 |
| 저장소 전체 소스 훑기 | 11.6 | `prepare.source-snapshot` 6.3, `finish.source-snapshot` 5.4 | 후보 라 |
| 작업 파일을 git에 물음 | 2.2 | `native.working-set` | 후보 나 |
| 나머지 | 5.2 | `prepare.file-hashes` 2.0, `prepare.toolchain.*` 1.8, `native.toolchain-key` 0.6, `native.store` 0.4, `native.stale-outputs` 0.4 | 없음 |

- `native`는 `native.*` 구간을 모두 감싸므로 함께 더하지 않는다.
- 빌드 증거의 `startedUnixNs`는 처음 소스 훑기가 끝난 뒤의 시각이다. 그래서 `finishedUnixNs`까지는 55.9초로, `Build time`보다 11초쯤 짧다. 빌드 시간은 `Build time` 줄로 본다.
- 9.1절과 바로 비교하지 않는다. 타깃이 다르고(액션 1,882개와 2,974개), 그때는 다른 컴파일이 없을 때 쟀다.

### 코드에서 확인한 것

- **액션 그래프를 두 번 만든다.** `BuildInfoGenerator.Prepare`가 한 번 만들어 입력 목록을 얻는다. 그다음 정의 TU 하나를 실행 파일 소스에 더하고 `NativeBuildEngine`이 처음부터 다시 만든다. 그래서 `native.build-info`에도 그래프 만들기가 한 번 들어 있다.
- **`git status`를 세 번 부른다.** 빌드 증거의 시작과 끝, 작업 파일 구하기다. 세 번 모두 추적하지 않는 파일까지 찾는다.

### 후보

위에서부터 할 것을 권한다. 줄어드는 시간은 위 측정에서 얻은 어림이다.

| 후보 | 내용 | 줄어드는 시간 | 조심할 것 |
|---|---|---|---|
| 가 | 정의 TU를 더할 때 그 모듈의 컴파일과 링크만 다시 계획한다 | 3초까지 | 처음부터 만든 계획과 같은지 시험으로 견준다. 유니티 묶음과 Modular 타깃을 포함한다 |
| 나 | 빌드 증거를 시작할 때의 `git status` 결과를 작업 파일 구하기에 쓴다 | 2초까지 | 그 사이에 파일이 바뀌면 묶음 구성이 옛 상태를 따른다. 빌드 증거의 "빌드 중 소스가 그대로였다" 판정은 그대로 둔다 |
| BT-P1·P2 | 9.3절의 계획 기록 | 20초쯤. 가를 먼저 하면 그만큼 줄어든다 | 가장 큰 일이다. 가와 나로 되는 만큼을 먼저 본다 |
| BT-A2 | 파일 정체를 디렉터리 단위로 받는다(9.5절) | 재야 안다 | 정체 문자열이 지금과 같아야 한다 |
| 다 | `metadata`를 모듈 확인과 파일 복사 같은 부분으로 나눠 기록한 뒤 정한다 | 재야 안다 | 90개 모듈이 모두 그대로였는데 11.9초다 |
| 라 | 소스 훑기를 열거, 해시 조회, git으로 나눠 기록한 뒤 정한다 | 재야 안다 | 훑기를 없애지 않는다(BR32) |
