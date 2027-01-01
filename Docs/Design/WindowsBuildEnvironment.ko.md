# Windows 빌드 환경을 직접 만들기

기준일: 2027-01-01, 개정 3(실제 빌드에서 잰 값 추가). 개정 2(방향 승인, WE1·WE2 구현). 빌드의 첫 단계 `prepare.toolchain`이 바쁜 PC에서 몇 분씩 걸리고, 제한 시간 5분을 넘겨 빌드를 실패하게 한 문제를 다룬다. 환경 위생 규칙은 [리플렉션 기반](ReflectionFoundations.ko.md) 8.1절, 도구 모음 버전은 [Clang 버전 지원](ClangVersionSupport.ko.md) 6절이 정하고, 이 문서는 바꾸지 않는다.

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
| 렌더 묶음 빌드의 `prepare.toolchain` 전체, EngineTests와 RocksStrata | 144초, 267초 |
| 같은 묶음의 Sandbox | `VsDevCmd.bat`이 5분 제한을 넘어 `Process/pipe deadline expired: cmd.exe`로 실패(07:12:36–07:17:51). 다시 돌렸을 때도 이 단계가 4분 20초쯤 걸렸다(CPU 87% 안팎) |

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

구현은 `Rocks.Tooling.Common/WindowsBuildEnvironment.cs`다. Visual Studio 설치 폴더는 지금처럼 `vswhere`로 찾는다(조건도 같다). 아래에서 VS는 그 폴더다.

### 4.1 레지스트리에서 찾는 폴더

| 폴더 | 키와 값 | 보는 순서 |
|---|---|---|
| Windows SDK | `Microsoft\Microsoft SDKs\Windows\v10.0`의 `InstallationFolder` | 가 |
| UCRT | `Microsoft\Windows Kits\Installed Roots`의 `KitsRoot10` | 가 |
| .NET Framework SDK | `Microsoft\Microsoft SDKs\NETFXSDK\<버전>`의 `KitsInstallationFolder`. 버전은 4.8.1, 4.8, 4.7.2, 4.7.1, 4.7, 4.6.2, 4.6.1, 4.6 순서 | 가 |
| .NET Framework | `Microsoft\VisualStudio\SxS\VC7`의 `FrameworkDir64`와 `FrameworkVer64`. 없으면 `C:\Windows\Microsoft.NET\Framework64\`와 `v4.0.30319` | 나 |

- 순서 가: `HKLM\SOFTWARE\Wow6432Node`, `HKCU\SOFTWARE\Wow6432Node`, `HKLM\SOFTWARE`, `HKCU\SOFTWARE`.
- 순서 나: `HKLM\SOFTWARE`, `HKCU\SOFTWARE`, `HKLM\SOFTWARE\Wow6432Node`, `HKCU\SOFTWARE\Wow6432Node`.

### 4.2 버전

| 버전 | 고르는 방법 |
|---|---|
| 도구 모음, 고정하지 않음 | `VS\VC\Auxiliary\Build`의 `Microsoft.VCToolsVersion.v<번호>.default.txt` 가운데 번호가 가장 높은 것, 없으면 `Microsoft.VCToolsVersion.default.txt`의 한 줄 |
| 도구 모음, `ROCKS_MSVC_TOOLSET`으로 고정 | `VS\VC\Tools\MSVC`에서 그 버전의 폴더. `14.44`처럼 두 자리만 적으면 `14.44.*` 가운데 가장 높은 것 |
| SDK | SDK 폴더의 `include\10.*` 가운데 `um\winsdkver.h`가 있는 가장 높은 것 |
| UCRT | UCRT 폴더의 `Lib\10.*` 가운데 `ucrt\x64\ucrt.lib`가 있는 가장 높은 것. SDK 버전과 다를 수 있다 |

`VsDevCmd.bat`은 판마다 자기 번호의 파일을 먼저 본다(Visual Studio 18은 `v145`). 한 설치에서 자기 번호가 가장 높으므로 같은 파일을 고른다. Visual Studio 2022의 스크립트는 이 PC에 없어 확인하지 못했다.

버전은 숫자로 비교한다. `VsDevCmd.bat`은 이름 순서로 비교하지만, 지금까지 나온 버전은 자릿수가 같아 결과가 같다.

### 4.3 변수

| 값 | 만드는 방법 |
|---|---|
| `INCLUDE`, `EXTERNAL_INCLUDE` | 도구 모음의 `include`, `ATLMFC\include`, `VS\VC\Auxiliary\VS\include`, UCRT의 `ucrt`, SDK의 `um`·`shared`·`winrt`·`cppwinrt`, .NET Framework SDK의 `include\um` 순서 |
| `LIB` | 도구 모음의 `ATLMFC\lib\x64`, `lib\x64`, .NET Framework SDK의 `lib\um\x64`, UCRT의 `ucrt\x64`, SDK의 `um\x64` 순서 |
| `LIBPATH` | 도구 모음의 `ATLMFC\lib\x64`, `lib\x64`, `lib\x86\store\references`, SDK의 `UnionMetadata`·`References`(버전 폴더가 있으면 그 아래), .NET Framework 폴더 순서 |
| 나머지 Keyed 변수 | 위에서 정한 폴더와 버전 |
| `PATH` | 도구 모음의 `bin\HostX64\x64`, SDK의 `bin\<버전>\x64`와 `bin\x64`를 앞에 더한다. `VsDevCmd.bat`이 더하는 나머지(MSBuild, CMake, Ninja 등)는 Rocks 도구가 이름으로 찾지 않으므로 더하지 않는다 |

- 도구 모음과 .NET 쪽 폴더는 있을 때만 넣는다. SDK와 UCRT 폴더는 늘 넣고, 꼭 있어야 하는 것은 5절에서 확인한다.
- **글자까지 같게:** `VsDevCmd.bat`은 SDK 경로에 `\\`를 겹쳐 쓴다(예: `10\\include\10.0.26100.0\\um`). 같은 폴더지만 `INCLUDE`가 증분 key에 들어가므로 철자를 그대로 따른다. 다르게 쓰면 모든 worktree가 한 번 전부 다시 컴파일한다.
- **물려받은 `INCLUDE`·`EXTERNAL_INCLUDE`·`LIB`·`LIBPATH`:** `VsDevCmd.bat`은 이미 있던 값 앞에 덧붙였다. 이제 새 값으로 바꾸고, 버린 변수의 이름을 기존 알림 줄(`Build environment: removed ...`)에 적는다. 셸에 남은 값이 빌드 결과를 바꾸지 않는다. UE도 `INCLUDE`를 비운다.
- **`VCVARS_USER_VERSION`과 `VCToolsVersion`:** `vcvars.bat`은 이 두 변수로도 도구 모음을 골랐다. 이제는 보지 않는다. 도구 모음은 `ROCKS_MSVC_TOOLSET`으로만 고른다.
- 이미 Developer 셸에서 시작했으면(`VCToolsInstallDir`가 있으면) 지금처럼 그 환경을 쓴다.
- 만든 뒤의 확인(`CheckActiveMsvcToolset`, `CheckMinimumMsvcToolset`)과 허용 목록은 그대로다.

### 4.4 `PATH`에서 빠지는 LLVM

`VsDevCmd.bat`은 Visual Studio에 함께 설치된 LLVM(`VC\Tools\Llvm\x64\bin`)을 `PATH`의 맨 뒤에 붙였다. 그래서 LLVM을 `PATH`에 두지 않은 PC도 이 `clang-cl`로 조용히 빌드했다. 검증한 버전이 아닐 수 있다. 이제는 더하지 않으므로 그런 PC는 컴파일러를 찾지 못한다는 오류를 받는다.

지원하는 설치는 영향이 없다.

- **CI:** `foundation.yml`의 Windows 작업은 모두 먼저 `Build/InstallLlvm.ps1`을 돌려 고정한 LLVM을 `PATH` 맨 앞에 둔다.
- **`Setup.bat`:** `Build/Setup.ps1`이 LLVM을 따로 설치해 사용자 `PATH` 맨 앞에 두고, 새 셸의 `PATH`에서 `clang-cl`을 찾아 버전을 확인한다. Visual Studio의 LLVM은 보지 않는다.

## 5. 실패

- 필요한 폴더나 파일이 없으면 무엇을 어디서 찾았는지 밝히고 바로 실패한다. `VsDevCmd.bat`으로 조용히 돌아가지 않는다. Windows 8.1 SDK로도 넘어가지 않는다.
- 꼭 있어야 하는 것: 도구 모음의 `include`와 `lib\x64`, SDK의 `include`에 `um`·`shared`, `lib`에 `um\x64`, UCRT의 `include`와 `lib\x64`. ATLMFC와 .NET Framework SDK는 없어도 된다.
- 고정한 도구 모음이 없으면 설치된 버전 목록을 함께 적는다.
- 컴파일러를 찾지 못하면 무엇을 설치하는지(고정한 LLVM 버전과 `Setup.bat`)와 찾아본 `PATH` 폴더를 적는다. 전에는 "Executable not found on PATH."뿐이었다.

## 6. 시험

- 가짜 설치 폴더와 가짜 레지스트리로(`Rocks.ToolTests self`): 기본 버전, 고정 버전, 숫자로 비교한 가장 높은 버전, SDK와 다른 UCRT 버전, 레지스트리 순서, 선택 폴더 없음, 필수 폴더 없음, 깨진 기본 버전 파일.
- 실제 설치로(`Rocks.Build.Tests`의 `windows-environment` 묶음): 만든 Keyed 변수가 `VsDevCmd.bat`의 값과 글자까지 같은지 견준다. Visual Studio가 배치를 바꾸면 이 시험이 알린다. 이 스크립트는 바쁜 PC에서 몇 분이 걸리므로, 10분 제한이 있는 `self`에 넣지 않는다.
- 빌드 도구와 시험 가운데 `VsDevCmd.bat`을 실행하는 곳은 이 시험 하나만 남는다. 외부 라이브러리를 다시 만드는 스크립트(`Build/ThirdPartyTools/ToolBuild.ps1`)는 빌드에 들지 않으며 계속 `vcvarsall.bat`을 쓴다.

## 7. 단계

1. **WE1 구간 기록:** `prepare.toolchain`을 `prepare.toolchain.visual-studio`, `.compiler`, `.digests`, `.other`로 나눠 빌드 기록과 끝의 요약 줄에 남긴다. 제한 시간을 넘긴 명령은 이름과 함께 하던 일과 제한을 적는다(전에는 `cmd.exe`만 나왔다).
2. **WE2 직접 만들기:** 4–6절.
3. **WE3 확인:** 바쁜 때의 구간 기록을 다시 본다. `vswhere`가 여전히 몇 초를 넘으면 UE처럼 `SetupConfiguration` COM으로 프로세스 없이 찾는다(UE 5.8 `MicrosoftPlatformSDK.cs`). 컴파일러 묻기가 길면 그 부분을 따로 다룬다.

## 8. UE와 다른 점

UE도 `VsDevCmd.bat`을 쓰지 않고 `VCEnvironment.SetupEnvironment`에서 폴더를 조합한다. UE는 include 순서가 `ucrt`, `shared`, `um`, `winrt`이고 ATLMFC와 .NET Framework SDK를 이 목록에 넣지 않는다. 우리는 증분 key를 지키려고 지금 쓰는 `VsDevCmd.bat`의 순서를 따른다.

## 9. 개정

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2027-01-01 | 처음 씀(제안) |
| 2 | 2027-01-01 | 방향 승인. `VsDevCmd.bat`을 끝까지 읽어 4절을 바로잡음: SDK 폴더의 레지스트리 키, 레지스트리를 보는 순서, 번호가 붙은 기본 버전 파일, UCRT 버전을 따로 고르는 것. 물려받은 `INCLUDE` 등을 버리는 규칙, CI와 `Setup.bat`의 LLVM 확인 결과, 컴파일러를 못 찾는 오류를 더함 |
| 3 | 2027-01-01 | 2절에 렌더 묶음 빌드 셋의 값을 더함(고치기 전 도구로 잰 것) |
