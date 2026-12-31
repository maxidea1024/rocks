# Rocks 컴파일러 경고 정책

기준일: 2026-11-10. 이 문서는 전체 엔진 구현 계획과 Core 상세 구현 계획의 필수 빌드 규약이다.

## 필수 규칙

**컴파일러 경고는 허용하지 않는다. 활성화된 경고가 한 건이라도 발생하면 오류로 처리하여 빌드를 실패시킨다.** 개발용 로컬 빌드와 CI에 같은 기준을 적용한다. Debug·Release·ASan·Core-only·헤드리스와 향후 Editor·Shipping 구성에서 이 규칙을 끌 수 있는 선택 옵션을 제공하지 않는다.

엔진 소유 Runtime, 공개 헤더 단독 컴파일, 플랫폼 backend, 테스트, C++ 호스트 도구 및 생성 코드를 적용 대상으로 한다. 테스트라서 경고를 허용하거나 생성 파일이라는 이유로 경고 검사를 생략하지 않는다. 생성 코드의 결함은 생성기와 fixture를 함께 수정한다.

| 컴파일러 계열 | 필수 기본 설정 | 현재 적용 |
|---|---|---|
| MSVC 호환 드라이버 / clang-cl | `/W4 /WX` | Windows 전체 Foundation target |
| Clang / Apple Clang, 향후 지원할 GCC 계열 | `-Wall -Wextra -Wpedantic -Werror` | macOS 전체 Foundation target. GCC 실행은 미검증 |

여기서 경고 0건은 **고정한 컴파일러와 명시한 진단 집합에서 경고 없이 빌드됨**을 뜻한다. 모든 컴파일러의 모든 선택적 진단을 무조건 켜거나 경고가 없다는 이유로 UB·race·메모리 누수 부재를 증명한다는 뜻이 아니다. 버전 변경은 진단 변화와 실제 Windows/macOS 빌드를 함께 검토한다.

## 금지하는 우회

- `/WX-`, 경고 수준 축소, `/wd...`, `-w`, `-Wno-...`, `-Wno-error...` 등으로 엔진 소유 코드의 문제를 숨기지 않는다.
- `#pragma warning(disable: ...)`, `diagnostic ignored`, `diagnostic warning` 및 동등한 매크로로 경고를 끄거나 오류를 경고로 강등하지 않는다.
- `_CRT_SECURE_NO_WARNINGS` 같은 전역 경고 억제 정의를 사용하지 않는다. 플랫폼 API 차이는 private adapter와 올바른 호출로 해결한다.
- 외부 SDK 헤더를 엔진 공개 헤더나 공용 구현에 무분별하게 포함하지 않는다. 현재 시스템 SDK 자체의 진단 기본 처리는 공급자 도구 체계를 따르되, 엔진 소유 코드를 `SYSTEM` 헤더로 표시하여 숨기지 않는다.

외부 라이브러리를 추가할 때는 고정 버전·별도 target·adapter 경계를 기록한다. 외부 라이브러리는 Core가 쓰면 `Core/Source/ThirdParty`, 엔진·도구 전용이면 `Engine/Source/ThirdParty`에 둔다(두 루트, [셰이더 시스템](ShaderSystem/08-ThirdPartyToolBuild.ko.md) 8절 1항). 외부 원본에서 빌드 경고가 발생하면 호환 버전 선택 또는 추적 가능한 수정으로 해결하고 엔진 전체에 억제 옵션을 전파하지 않는다. Rocks 빌드가 컴파일하는 외부 원본(manifest `kind: code`의 번역 단위, `kind: headers`·`kind: binary`의 공개 헤더를 include하는 엔진 번역 단위)은 엔진과 같은 경고 프로필(`/W4 /WX`, `-Wall -Wextra -Wpedantic -Werror`)로 컴파일한다. Rocks 빌드가 컴파일하지 않는 미리 빌드한 바이너리는 아래 승인 절을 따른다.

### 외부 원본 내부 진단 지시문 (2026-11-12 승인)

`<루트>/<Lib>/<upstreamDirectory>/`(루트는 `Core/Source/ThirdParty`·`Engine/Source/ThirdParty`)에 릴리스 원본을 byte 그대로 둔 경우에 한해, 원본에 이미 있는 진단 지시문은 다음을 모두 만족할 때 둔다. 이는 경고 억제 예외가 아니다(지시문이 실제로 가리는 경고가 없음을 매 실행 증명한다). 배경과 대상 라이브러리는 [압축 설계](Compression.ko.md) 3절을 따른다.

1. 파일·줄·원문을 `ThirdParty.json`의 `pragmaDirectives`에 빠짐없이 기록하고 정책 검사 `third-party`가 정확히 일치하는지 확인한다. 업그레이드로 새 지시문이 들어오면 실패한다(`Rocks.ToolTests third-party --write`로 다시 계산한 뒤 검토한다).
2. 지원 toolchain·구성마다 진단 지시문을 지운 원본 사본도 실제 compile DB 인자로 경고 0임을 `Rocks.ToolTests native`의 `Native.ThirdPartyDirectivesHideNoWarnings`가 매 실행 확인한다(양성·음성 대조 `Native.ThirdPartyDirectiveProbeControls`). 실제로 경고를 가리면 호환 버전 선택이나 추적 가능한 수정으로 해결한다. 실패한 라이브러리가 있어도 나머지를 끝까지 보고 한꺼번에 보고한다.
3. 엔진 소유 번역 단위가 include하는 외부 헤더(manifest `adapterHeaders`)의 진단 억제는 그 헤더 안에서 같은 계열의 push/pop으로 닫혀야 하며, 엔진 소스는 adapter 헤더 외의 원본을 include하지 않는다(`third-party` 검사).
4. 엔진·글루 소스·규칙·컴파일 인자로 억제를 추가하지 않는다. 단, upstream이 GNU 계열 컴파일러에서 기본으로 쓰는 속성을 그 라이브러리의 공식 가드 매크로로 다른 컴파일러에 재현하는 경우(zstd `MEM_STATIC=static __inline __attribute__((unused))`: clang-cl에는 `__GNUC__`가 없어 zstd가 `unused`를 빼므로 assert 전용 함수가 `-Wunused-function`이 된다)는 manifest `notes`에 사유를 기록하는 조건으로 허용한다. 현재 이 경우는 zstd `MEM_STATIC` 하나다.

### 가려진 경고의 검토 기록 (2027-01-01 제안, 승인 전 — 구현하지 않음)

위 2항의 검사를 끝까지 돌리자(EditorTests의 실제 인자, LLVM 22.1.8) 원본의 지시문이 가리는 경고가 다섯 라이브러리에서 나왔다. 범위 넘침이나 부호 변환 진단은 없다.

| 라이브러리 | 가려진 경고 | 자리 | 판단 |
|---|---|---|---|
| Icu | `-Wunused-function` | 1 (`unistr.cpp`) | 원본이 소멸자를 이 오브젝트에 넣으려고 일부러 둔 함수다 |
| OpenExr | CRT 폐기(`strncpy`) | 2 (`string.c`) | 길이를 정해 잡은 메모리에 그 길이만 복사한다 |
| Vhacd | CRT 폐기(`fopen`) | 4 (`VHACD.h`) | 디버그용 OBJ 저장 함수다. 엔진은 부르지 않는다 |
| Embree | `-Wunused-parameter` | 4 (`alloc.cpp`) | Windows 갈래에서 쓰지 않는 인자다 |
| HarfBuzz | `-Wunused-parameter` | 288 | 템플릿의 빈 구현이 쓰지 않는 인자다. 원본도 `TODO fix`로 남겼다 |
| HarfBuzz | `-Wmissing-field-initializers` | 48 | 적지 않은 필드는 언어 규칙대로 0으로 초기화된다 |

- **Icu·OpenExr·Vhacd·Embree는 지금 규칙대로 추적 가능한 수정으로 고친다.** 네 파일의 11자리이고 네 라이브러리 모두 이미 `Rocks.patch`가 있다.
- **HarfBuzz는 고치지 않고 검토 기록으로 두는 안이다.** 336자리를 고치면 버전을 올릴 때마다 큰 patch를 다시 만들어야 한다. 지금 규칙에는 이 길이 없어 아래 예외를 더해야 한다.
  1. manifest에 `reviewedHiddenWarnings`를 둔다. 항목은 경고 이름, 자리 수, 까닭이다. 줄 번호는 적지 않는다(버전마다 바뀐다).
  2. 적을 수 있는 경고는 `-Wunused-parameter`와 `-Wmissing-field-initializers` 둘뿐이다. 이 목록은 이 문서가 정하고, 늘리려면 다시 승인을 받는다. 변환, 초기화되지 않은 값, 범위, 형식 문자열, 폐기 경고는 적을 수 없다.
  3. 검사는 전처럼 지시문을 지운 사본을 컴파일하고, 나온 경고의 이름과 자리 수가 기록과 정확히 같은지 본다. 하나라도 늘거나 줄거나 다른 경고가 나오면 실패한다. 그래서 새 버전에서는 반드시 다시 검토한다.
  4. 엔진·글루 소스와 컴파일 인자에는 여전히 아무 억제도 더하지 않는다.
- **다른 방법:** HarfBuzz도 336자리를 고친다. 규칙은 그대로지만 patch가 크다.
- **아직 모르는 것:** OpenImageDenoise(EngineTests에만 있음)는 ISPC가 만든 헤더가 있는 빌드에서 다시 재야 한다. 자리 수는 타깃과 플랫폼마다 다를 수 있어, 기록을 구성마다 둘지는 EngineTests와 macOS의 값을 잰 뒤 정한다.

### Rocks 빌드가 컴파일하지 않는 미리 빌드한 바이너리 (2026-11-16 승인, 셰이더 시스템 결정 7)

DXC·SPIRV-Cross·SPIRV-Tools처럼 예외·RTTI가 필요하거나(LLVM 기반 DXC는 예외 없이·이 경고 프로필로 빌드할 수 없다) 엔진 빌드 밖에서 만드는 도구는 manifest `kind: binary`로 등록하고 업스트림 빌드 설정(예외·RTTI·업스트림 경고 설정)으로 엔진 빌드 밖에서 컴파일한다. UE가 ShaderConductor·DXC를 UBT 밖 스크립트로 빌드해 External 모듈로 쓰는 것과 같다. 이 바이너리는 다음을 모두 만족할 때 둔다. 이는 엔진 컴파일의 경고 억제 예외가 아니다(엔진 번역 단위의 프로필은 그대로다).

1. 원본 태그·커밋과 원본 archive SHA-256, Rocks patch 목록, 빌드 스크립트(`Engine/Source/ThirdParty/<Lib>/Build/`)를 manifest `build`에 고정하고, 정책 검사 `third-party`가 `Build/`의 파일 집합이 manifest와 같은지 확인한다. 게시한 archive와 그 안의 파일은 manifest의 SHA-256으로 bootstrap이 검사한다.
2. Rocks가 include하는 공개 헤더는 같은 원본에서 byte 그대로 저장소(`<Lib>/<upstreamDirectory>/`)에 커밋하고 manifest `adapterHeaders`로 등록한다. 이 헤더를 include하는 엔진 번역 단위는 위 경고 프로필로 경고 0이어야 하며, 헤더의 진단 지시문은 위 절(외부 원본 내부 진단 지시문)의 규칙을 그대로 따른다.
3. 엔진 컴파일 인자·규칙·소스에 억제를 더하지 않는다. 엔진은 바이너리를 링크하지 않고 실행 중에 절대 경로로 연다(셰이더 시스템 9절).
4. 설치 SDK에서 복사하는 파일(Windows SDK의 FXC)과 시스템 도구(Xcode Metal 도구)는 Rocks가 빌드하지 않으므로 1항 대신 SDK 버전·파일 SHA-256 또는 최소 버전을 manifest에 고정한다. 2·3항은 같다.

### 셰이더 컴파일 경고 (2026-11-16 승인, 셰이더 시스템 결정 7)

셰이더 컴파일도 경고를 오류로 한다. 작성자 원문(HLSL)과, SPIRV-Cross가 다시 쓴 중간 원문(D3D11용 HLSL 5.0 등을 FXC로 다시 컴파일하는 경로) 모두에 적용한다. UE는 작성자 원문에만 `-WX`를 건다. 중간 원문의 경고는 SPIRV-Cross 옵션이나 오프라인 도구 빌드의 추적 가능한 patch로 없애고 경고 수준을 낮추지 않는다. 검사는 셰이더 구현 단계(SH1·SH2)가 맡는다.

이 세 절 밖의 경고 억제 예외는 없다.

## 실제 강제와 수용 기준

1. `Rocks.Build`(`Programs/Rocks.Build`)가 모든 번역 단위에 공통 진단 설정을 붙인다. 모듈 규칙은 이 프로필을 바꾸지 않는다.
2. `PolicyChecks.CompilationDatabase`(`policy --compile-commands`)는 실제 `compile_commands.json`의 모든 번역 단위에서 필수 플래그와 금지된 억제·강등 옵션을 확인한다. `PolicyChecks.SourceWarnings`는 엔진·테스트·도구 소스의 직접적인 진단 억제 pragma/define도 검사한다.
3. 도구 harness(`Rocks.ToolTests native`)는 정상 fixture의 실제 컴파일 성공과, 같은 프로필의 미사용 지역 변수 fixture가 **warning-as-error 진단으로 실패함**을 함께 검증한다. 단순한 문법 오류·파일 누락으로 실패한 것은 통과로 인정하지 않는다. fixture는 기본 제품 빌드에서 제외하고 매 실행 재컴파일한다.
4. 필수 플래그 누락·경고 강등·소스 억제를 주입하는 음성 대조군으로 감사 자체도 검증한다. `dotnet msbuild Rocks.proj /t:Test`의 정상 검증 경로와 Windows/macOS CI가 이 검사를 실행한다. 빌드만 한 결과는 최종 수용 증거로 인정하지 않는다.
5. 빌드 성공, 경고 정책 검사 성공, 서식 검사 성공, 관련 단위·장애·수명 시험 성공을 모두 요구한다. warning-as-error 실패를 해결하려고 테스트를 삭제하거나 경고 수준을 낮추지 않는다.

소스 검사는 `.h`/`.c`/`.cpp`/`.mm` 대상 lexical guard이며 전처리 확장 전체의 형식 검증은 아니다. manifest가 선언한 외부 원본 디렉터리만 제외하며(이름이 비슷한 디렉터리는 계속 검사), 그 원본은 `third-party` 검사가 SHA-256·지시문 목록으로 대신 확인한다. 블록 주석에 쓴 pragma 예제도 탐지할 수 있으므로 긴 예시는 설계 문서에 둔다. 매크로 형태의 억제(`_Pragma("clang diagnostic ignored …")`, `__pragma(warning(disable …))`)도 검사하며, 그 밖의 우회와 새 build script·새 compiler driver를 통한 설정 변경은 코드 리뷰에서 금지한다. 신규 도구 체계 지원 시 실제 compiler invocation에 대한 감사와 음성 fixture를 확장해야 한다. 컴파일 경고 규약은 로깅의 Warning 등급이나 에셋 검증 경고를 자동으로 금지하는 규칙과는 구분한다.

## 진단 코드 등록부

Rocks 도구가 사용자에게 보이는 진단 코드의 대역이다(2026-11-20, Sparks 연동 요구 SE-R9). 위의 C++ 컴파일러 경고와는 별개로, Rocks가 직접 만든 컴파일러·검증기가 내는 오류 코드의 이름 공간이 겹치지 않게 한다. 코드는 한 번 발급하면 의미를 바꾸지 않고, 삭제한 코드의 번호는 다시 쓰지 않는다.

| 접두사·대역 | 도구 | 정본 |
|---|---|---|
| `RMC1000`–`RMC4999` | 메타 컴파일러(`Programs/Rocks.MetaCompiler`) | [리플렉션 메타데이터](../Implementation/ReflectionMetadata.ko.md) |
| `S0100`–`S1199` | Sparks 컴파일러. 대역 안의 배정(S01xx 어휘 … S11xx 패키지·reload·backend)은 Sparks 문서 8.1절 | [Sparks 언어](SparksLanguage/08-ErrorHandling.ko.md) 8.1절 |
| `RUI1000`–`RUI1999` | WidgetAsset 검증(`validate --ui`·쿠킹 — UiToolkit). 배정은 51.9절 | [UI 툴킷](UiToolkit/51-Ut5Completion/51.09-Ug5Design.ko.md) |

새 도구가 진단 코드를 내면 접두사와 대역을 이 표에 먼저 등록한다.

## 현재 검증 증거

[CI 실행 42771207691](https://github.com/maxidea1024/rocks/actions/runs/42771207691)의 Windows x64 Clang 20.1.8, macOS ARM64 Apple Clang 17.0.0 Debug/ASan에서 필수 프로필·정상 컴파일·의도적 경고의 오류 거부를 모두 확인했다. 로컬 Clang 21.1.6 Core-only/Debug/Release/ASan에서도 통과했다. 상세 수치와 source digest는 [Foundation 검증 기록](../Implementation/FoundationStatus.ko.md)을 따른다. 경고 정책을 문서 선언만으로 완료 처리하지 않는다.
