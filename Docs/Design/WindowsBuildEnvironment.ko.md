# Windows 빌드 환경을 직접 만들기

기준일: 2027-01-01, 개정 1(제안 — 구현 전). 빌드의 첫 단계 `prepare.toolchain`이 바쁜 PC에서 몇 분씩 걸리고, 제한 시간 5분을 넘겨 빌드를 실패하게 한 문제를 다룬다. 환경 위생 규칙은 [리플렉션 기반](ReflectionFoundations.ko.md) 8.1절, 도구 모음 버전은 [Clang 버전 지원](ClangVersionSupport.ko.md) 6절이 정하고, 이 문서는 바꾸지 않는다.

## 1. 결정 요약

- `VsDevCmd.bat`을 실행하지 않는다. UE 5.8의 UnrealBuildTool처럼 설치 폴더와 레지스트리를 읽어 필요한 변수를 직접 만든다.
- 결과를 파일에 저장하지 않는다. 매번 읽으므로 낡은 값을 쓸 수 없다.
- 만든 값은 지금 `VsDevCmd.bat`이 주는 값과 글자까지 같다. 그래서 증분 key가 그대로이고 다시 컴파일하지 않는다.

## 2. 원인

`prepare.toolchain`은 순서대로 `vswhere`, `VsDevCmd.bat`, 컴파일러 정보 묻기(버전, resource 폴더, 대상 triple), 컴파일러와 링커의 해시를 한다.

`VsDevCmd.bat`은 `cmd`, `reg`, `vswhere`, `powershell` 같은 작은 프로세스를 차례로 띄운다. 프로세스마다 CPU 차례를 새로 기다린다.

| 잰 것(2027-01-01, 같은 PC) | 걸린 시간 |
|---|---|
| `VsDevCmd.bat`, 한가할 때 | 1.2–1.5초 |
| `VsDevCmd.bat`, 다른 빌드 여럿이 도는 동안 두 번 | 186초, 275초 |
| 느린 실행 하나를 161초째에 들여다본 값 | 그때까지 `cmd`가 쓴 CPU는 0.44초. 스레드는 실행 대기(Ready) 상태 |

- 멈춘 것이 아니라 CPU를 얻지 못한 것이다. 측정한 셸과 자식 프로세스는 낮은 우선순위(BelowNormal)였고 PC 사용률은 100%였다.
- **아니었던 것:** 이 스크립트는 끝에 사용 통계를 보내는 PowerShell을 백그라운드로 띄운다. 이것이 출력 파이프를 물려받아 빌드가 기다린다고 짐작했지만, `VSCMD_SKIP_SENDTELEMETRY`로 꺼도 275초가 걸렸다.
- **재지 못한 것:** 바쁠 때의 `vswhere`, 컴파일러 묻기, 해시의 시간. 측정이 다른 빌드에 부담이 되어 중간에 멈췄다. 7절의 1단계가 빌드 기록에 남겨 잰다.

## 3. 다른 방법과 고르지 않은 까닭

| 방법 | 판단 |
|---|---|
| 직접 만들기(고름) | 저장본이 없어 낡을 수 없다. 프로세스는 `vswhere` 하나만 남는다. UE와 같은 방식이다 |
| `VsDevCmd.bat`의 결과를 저장해 두고 다시 쓰기 | 키에 Visual Studio 인스턴스, 도구 모음 폴더, SDK 폴더, 스크립트 내용이 모두 들어가야 한다. 하나를 빠뜨리면 낡은 환경을 조용히 쓴다. 키를 만들려면 어차피 직접 만들 때와 같은 폴더를 읽는다. 저장본이 없을 때는 지금처럼 느리다 |
| 제한 시간만 늘리기 | 실패는 줄지만 몇 분씩 기다리는 것은 그대로다 |
| 이 단계만 우선순위를 높이기 | 다른 빌드와 사용자 작업을 밀어낸다. 우선순위는 바꾸지 않는 것이 방침이다 |

## 4. 값을 만드는 방법

Visual Studio 설치 폴더는 지금처럼 `vswhere`로 찾는다(조건도 같다). 아래에서 VS는 그 폴더, KIT은 레지스트리 `HKLM\SOFTWARE\Microsoft\Windows Kits\Installed Roots`의 `KitsRoot10`이다. 레지스트리는 32비트 보기를 먼저, 없으면 64비트 보기를 읽는다.

| 값 | 만드는 방법 |
|---|---|
| 도구 모음 버전 | `ROCKS_MSVC_TOOLSET`이 있으면 `VS\VC\Tools\MSVC`에서 그 버전으로 시작하는 가장 높은 폴더, 없으면 `VS\VC\Auxiliary\Build\Microsoft.VCToolsVersion.default.txt`의 한 줄 |
| SDK 버전 | `KIT\include`에서 `um\winsdkver.h`가 있는 가장 높은 버전 폴더 |
| `INCLUDE`, `EXTERNAL_INCLUDE` | 도구 모음의 `include`, `ATLMFC\include`, `VS\VC\Auxiliary\VS\include`, SDK의 `ucrt`·`um`·`shared`·`winrt`·`cppwinrt`, .NET Framework SDK의 `include\um` 순서. 없는 폴더는 뺀다 |
| `LIB` | 도구 모음의 `ATLMFC\lib\x64`, `lib\x64`, .NET Framework SDK의 `lib\um\x64`, SDK의 `ucrt\x64`·`um\x64` 순서. 없는 폴더는 뺀다 |
| `LIBPATH` | 도구 모음의 `ATLMFC\lib\x64`, `lib\x64`, `lib\x86\store\references`, SDK의 `UnionMetadata`·`References`, .NET Framework 폴더 순서 |
| 나머지 Keyed 변수 | 위에서 정한 폴더와 버전 |
| `PATH` | 도구 모음의 `bin\HostX64\x64`와 SDK의 `bin\<버전>\x64`를 앞에 더한다. `VsDevCmd.bat`이 더하는 나머지(MSBuild, CMake, Ninja 등)는 Rocks 도구가 이름으로 찾지 않으므로 더하지 않는다 |

- **글자까지 같게:** `VsDevCmd.bat`은 SDK 경로에 `\\`를 겹쳐 쓴다(예: `10\\include\10.0.26100.0\\um`). 같은 폴더지만 `INCLUDE`가 증분 key에 들어가므로 철자를 그대로 따른다. 다르게 쓰면 모든 worktree가 한 번 전부 다시 컴파일한다.
- **`PATH`에서 빠지는 것:** Visual Studio가 함께 설치하는 LLVM 폴더도 빠진다. `clang-cl`을 PATH의 이 폴더에서만 찾던 PC는 컴파일러를 찾지 못한다. 지금 지원하는 설치(`Setup.bat`, CI)는 LLVM을 따로 둔다. 구현할 때 CI 이미지와 `Setup.bat`의 경로를 확인한다.
- 이미 Developer 셸에서 시작했으면(`VCToolsInstallDir`가 있으면) 지금처럼 그 환경을 쓴다.
- 만든 뒤의 확인(`CheckActiveMsvcToolset`, `CheckMinimumMsvcToolset`)과 허용 목록은 그대로다.

확인해 둔 것: 이 PC(Visual Studio 18, SDK 10.0.26100)에서 위 방법으로 계산한 `INCLUDE`·`LIB`의 폴더와 순서, 버전·폴더 변수 9개가 `VsDevCmd.bat`과 같았다. 기본 도구 모음 14.52와 `14.44` 고정 둘 다 보았다. `LIBPATH`와 겹친 `\\`의 철자는 아직 만들어 비교하지 않았다. SDK 버전이 여럿이거나 .NET Framework SDK가 없는 PC도 보지 못했다.

## 5. 실패

- 필요한 폴더나 파일이 없으면 무엇을 어디서 찾았는지 밝히고 바로 실패한다. `VsDevCmd.bat`으로 조용히 돌아가지 않는다.
- 꼭 있어야 하는 것: 도구 모음의 `include`와 `lib\x64`, SDK의 `ucrt`·`um`·`shared`와 두 `lib` 폴더. ATLMFC와 .NET Framework SDK는 없어도 된다.
- 고정한 도구 모음이 없으면 설치된 버전 목록을 함께 적는다.

## 6. 시험

- 가짜 설치 폴더로: 기본 버전, 고정 버전, 숫자로 비교한 가장 높은 버전(14.9와 14.10), 선택 폴더 없음, 필수 폴더 없음, 깨진 기본 버전 파일.
- 실제 설치로: 만든 Keyed 변수가 `VsDevCmd.bat`의 값과 글자까지 같은지 견준다. Visual Studio가 배치를 바꾸면 이 시험이 알린다. `VsDevCmd.bat`을 실행하는 곳은 이 시험 하나만 남는다.
- 자식 프로세스 수: 환경을 만들 때 `vswhere` 말고 띄우는 프로세스가 없다.

## 7. 단계

1. **WE1 구간 기록:** `prepare.toolchain`을 `visual-studio`, `compiler`, `digests`로 나눠 빌드 기록과 끝의 요약 줄에 남긴다. 실패하면 어느 명령이 제한을 넘겼는지도 적는다(지금은 `cmd.exe`만 나온다).
2. **WE2 직접 만들기:** 4–6절.
3. **WE3 확인:** 바쁜 때의 구간 기록을 다시 본다. `vswhere`나 컴파일러 묻기가 여전히 몇 초를 넘으면 그 부분을 따로 다룬다.

## 8. UE와 다른 점

UE도 `VsDevCmd.bat`을 쓰지 않고 `VCEnvironment.SetupEnvironment`에서 폴더를 조합한다. UE는 include 순서가 `ucrt`, `shared`, `um`, `winrt`이고 ATLMFC와 .NET Framework SDK를 이 목록에 넣지 않는다. 우리는 증분 key를 지키려고 지금 쓰는 `VsDevCmd.bat`의 순서를 따른다.

## 9. 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2027-01-01 | 처음 씀(제안) |
