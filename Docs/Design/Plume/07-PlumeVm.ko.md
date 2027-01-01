# 7. PlumeVm

## 7.1 왜 따로 두나

Sparks VM(`SparksVm`)은 게임플레이 스크립트용 스칼라 VM이다(객체 참조·호출 스택·예외 경계·핫 리로드). Plume 스크립트는 같은 명령열을 수천–수십만 행에 똑같이 적용하는 **데이터 병렬** 실행이다. 분기 없는 SIMD 실행, SoA 직접 입출력, register 폭 4·8 같은 요구가 전혀 달라서 VM을 따로 둔다(UE도 VectorVM을 따로 둔다 — PUD4). 같은 엔진 안에 VM이 둘이 되지만 공유할 부분(명령 표 형식·검증기 틀)은 없다.

## 7.2 실행 모델

- **행 단위 데이터 병렬.** 명령 하나가 chunk 안 모든 행에 적용된다. register는 "행마다 값 하나"인 SIMD 배열이다.
- **분기 없음.** 조건은 비교 + select로 표현한다. 컴파일러가 모든 제어 흐름을 select로 평탄화한다.
- **chunk.** 한 번에 `InstancesPerChunk`행(기본 128, 측정으로 확정 — UE는 `MaxLoopsPerChunk << 2`)을 처리한다. register 파일이 L1에 들어가는 크기가 기준이다. 이미터 인스턴스 수가 병렬 문턱(`ParallelInstanceThreshold`, 측정)을 넘으면 chunk 묶음을 Task 시스템으로 나눠 돌린다.
- **SIMD 폭.** x64는 SSE2 4폭 기본(Rocks x64 빌드의 기준 명령 집합이 SSE2다 — 전역 `-m` 인자 없음), AVX2가 있으면 8폭 경로(실행 시 `platform::QueryCpuFeatures`로 고름, 함수 단위 target 속성 — 7.9절). ARM64는 NEON 4폭. 폭은 해석기 내부 상수이고 바이트코드는 폭과 무관하다(UE는 SSE4.1 4폭 고정 — `VECTOR_WIDTH_FLOATS`. 8폭은 개선, PUD12). 결과 bit는 폭·아키텍처와 무관하다(7.13절).
- **register 형.** float·int32·half 저장(half는 입출력 때만, 계산은 float). bool은 int32 마스크(5.1절).

## 7.3 바이트코드 형식

```text
PlumeVmProgram
  header      : magic "PLVM", formatVersion u32, opTableVersion u32
  constants   : float·int32 상수 배열(정렬 16 byte)
  registers   : 임시 register 수(float·int 공용 32-bit slot)
  inputs      : 데이터셋 입력 결합(속성 성분 → 입력 slot)
  outputs     : 데이터셋 출력 결합
  externals   : 외부 함수 표(포트 slot, 함수 이름, 입력·출력 수, flags — 직렬·순수, 7.10절)
  code        : 명령 배열
```

- 명령은 `opcode u16 + 피연산자 u16 목록`이다. 피연산자는 register 또는 상수다(bit 15). 데이터셋 입출력은 피연산자 종류가 아니라 명령(`inputdata_*`·`outputdata_*`)이 맡는다. 길이는 opcode 표로 정해진다(외부 함수 호출만 외부 함수 표의 입출력 수로). 부호화 세부는 7.10절.
- 형식 버전·연산 표 버전이 다르면 로드가 `ErrorCode::Unsupported`(세부 `UnsupportedFormatVersion`·`OpTableVersionMismatch`)로 거부하고 쿠킹 재생성을 요구한다. 손상(크기·필드 규칙 위반)은 `ErrorCode::CorruptData`다(메모리 "CorruptData error code": 손상과 버전 불일치를 구분 — Core `ErrorCode`에 버전 불일치 값이 없어 Sparks bytecode처럼 세부 오류로 나눈다).
- 로드 시 **검증기**가 한 번 검사한다(7.11절). 쿠킹 결과를 믿지 않는다.

## 7.4 연산 목록

UE `VVM_OP_XM_LIST` 179개(2.4절) 중 앞쪽 **기본 연산 98개**(`done`부터 `iasf`까지 — 그 뒤 `exec_indexf`부터가 "Merged ops" 주석 아래 합친 연산 81개, `VVM/Public/VectorVM.h:146–154`)를 같은 의미로 둔다: 산술·초월·비교·select·정수·비트·논리·형 변환·데이터셋 입출력(float·int32·half, noadvance 판)·`acquireindex`·`external_func_call`·`exec_index`·`noise`(1–3D)·`random`·`randomi`·`update_id`·`acquire_id`·`half_to_float`·형 재해석(`fasi`·`iasf`).

UE의 합친 연산 81개(`exec_indexf`, `mad_add`, `cmplt_select`, `sin_cos` 등)는 UE 최적화기(`VectorVMOptimizer`, 컴파일 시 실행)가 자주 나오는 쌍을 찾아 만든 것이다. Plume은 IR에서 바로 명령을 고르므로 **같은 방식으로 합친 연산을 두되, 목록은 Plume 기본 라이브러리(19장) 바이트코드를 측정해 정한다**(PUD13). 시작 목록은 UE 목록과 같다.

수치 의미의 전체 표는 7.12절이다. 요점:
- `div`는 UE VM과 같이 `|b| > 1e-8`일 때만 나누고 아니면 0이다(`VectorVMRuntime.cpp:1924`, UE `Epsilon` 상수 1e-8). 정수 `divi`는 UE `VVM_SafeIntDivide`(`VVM/Private/VectorVMRuntime.cpp:958`)와 같다: 분모 0이면 0, `INT32_MIN / -1`이면 `INT32_MAX`, 나머지는 C++ 정수 나눗셈(0 쪽 버림).
- `rcp`·`rsq`는 UE의 근사 명령(`_mm_rcp_ps` — CPU 제조사마다 값이 다름) 대신 정확한 나눗셈·제곱근을 쓴다(결정성).
- `random`은 행마다 독립 난수. UE VM은 batch마다 시각으로 시드한 xorwow 상태를 쓰므로(`VectorVMRuntime.cpp:445–483`) 값 자체는 UE와 대조할 수 없다 — 시험은 분포·범위 성질로 한다. Plume은 (seed, 행 번호, 명령 위치)의 해시로 만들어 chunk 분할·폭과 무관하게 같은 값을 낸다(7.13절). 결정성 켠 이미터는 시드 난수(`Seeded Random`)만 쓰도록 컴파일러가 바꾸고(8.10절), 시드 해시 식은 UE HLSL `rand3`(`NiagaraEmitterInstanceShader.usf:261`)와 같게 두어 값 golden으로 대조한다(PU1은 정수 연산으로 짠 `rand3` 프로그램을 C++ 기준과 대조, 컴파일러 대응은 PU4).
- `noise`(1–3D): **UE에는 구현이 없다.** VM `VVM_noise` 셋이 모두 0을 돌려주고(`VVM/Private/VectorVMRuntime.cpp:1113–1126`), GPU 쪽도 선언만 있다(`NISH/Private/NiagaraEmitterInstanceShader.usf:497–500`). 0을 돌려주는 것은 조용한 대체라 따르지 않는다. Plume은 CPU·GPU 같은 simplex noise 식(값 범위 −1–1, 기울기 연속)을 Plume 기준 식으로 정하고 두 경로 결과를 golden으로 맞춘다(개선 — PUD41). UE 자산에서 옮긴 그래프가 `Noise` 연산을 쓰면 UE와 값이 다르므로 컴파일 메시지(정보)로 알린다.

## 7.5 외부 함수

포트 함수(9장)는 `external_func_call`로 부른다. 결합은 로드 시 한 번: 외부 함수 표 항목 번호마다 컴파일 결과 `externals[번호]`(포트 원소·함수·specifier — 09.8.6절)로 `PlumeDataPort::BindVmFunction`을 불러 함수 포인터 + 인스턴스 데이터 포인터를 얻는다(UE `GetVMExternalFunction`). VM 표의 포트 slot·함수 이름은 대조와 진단에 쓴다(specifier만 다른 두 선언은 이름으로 구별할 수 없다 — 09.8.8절 개정, PU8b2). 결합 실패는 시스템 초기화 실패(로그 + 시스템 비활성)다.

외부 함수 호출 규약:

```cpp
// chunk 하나를 처리한다. ErrorCode::None이 아니면 실행이 그 오류로 끝난다(7.14절).
using PlumeVmExternalFunction = ErrorCode (*)(const PlumeVmExternalContext& context) noexcept;

class PlumeVmExternalContext {
public:
    int32 RowCount() const;      // 이 chunk의 유효 행 수
    int32 StartRow() const;      // 이 chunk 첫 행의 실행 안 행 번호
    void* UserData() const;      // 결합 때 받은 포트 인스턴스 데이터
    uint32 InputCount() const;
    uint32 OutputCount() const;
    float InputFloat(uint32 input, int32 row) const;  // 상수 피연산자면 모든 행이 같은 값
    int32 InputInt(uint32 input, int32 row) const;
    void SetOutputFloat(uint32 output, int32 row, float value) const;  // 버림 출력(0xFFFF)이면 버려진다
    void SetOutputInt(uint32 output, int32 row, int32 value) const;
    float Random01(int32 row, uint32 stream = 0) const;  // 7.13절 Rand01
    int32 NextRandomCounter(int32 row) const;            // 행 난수 카운터(돌려주고 하나 올림)
};

struct PlumeVmBoundExternal {
    PlumeVmExternalFunction function;
    void* userData;
};
```

`Random01`의 site는 호출 명령의 code word 번호 + `stream × 2²⁰`(32 bit 감싸기)이다. code word 번호는 2²⁰보다 작으므로 stream마다 겹치지 않는 난수열이고, 한 함수가 행마다 난수를 여러 개 쓸 때 stream으로 구분한다.

`NextRandomCounter`는 UE `Context.GetRandCounters()[row]++`이다(09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.6절). 선언 flag bit2(`PlumeVmExternalUsesRandomCounter`)가 있는 함수만 부른다(없으면 `platform::Fatal` — 개발 오류). 프로그램에 그런 함수가 하나라도 있으면 실행이 시작할 때(병렬 분할 앞) 행 수만큼 int32 카운터를 0으로 만든다(할당 실패는 실행 `OutOfMemory`). 카운터는 실행 행 번호(`StartRow() + row`)로 세므로 chunk 분할·병렬과 무관하다(PUD344 — UE는 chunk 안 자리로 센다). `PlumeVmCallRows`도 같은 카운터를 넘긴다. 시험은 `ScopedPlumeVmAllocatorOverride`(`PlumeVm/PlumeVmAllocatorOverride.h` — 호출 스레드에서 모듈 할당기를 바꿈, NetBase `ScopedNetAllocatorOverride`와 같은 꼴)로 실행 계획의 할당 실패를 넣어 `OutOfMemory`를 보고, 카운터를 선언한 프로그램만 할당이 하나 많음(배열)과 선언 없는 사용의 Fatal(자식 프로세스 probe)을 본다.

## 7.6 영속 ID

`acquire_id`·`update_id`의 뜻은 UE와 같다: 이미터 데이터셋의 free ID 목록에서 새 ID를 꺼내고, 살아남은 행의 ID → index 표를 갱신하고, 죽은 행의 ID를 free 목록에 돌려준다. UE는 chunk마다 원자 연산(CAS·InterlockedAdd)으로 free 목록을 나눠 가져 chunk 실행 순서에 따라 ID 배정이 달라진다(`VectorVMRuntime.cpp:1419–1503`). Plume은 **모든 이미터에서** 배정이 행 번호만의 함수다(결정성 이미터만이 아님 — PUD42 개정, PUO7 닫음):

- `acquire_id`: 실행 시작 때 free 수가 `F`이면 행 `r`(실행 안 행 번호)은 `freeIds[F − 1 − r]`를 받는다(UE처럼 목록 끝에서 꺼냄). 잠금·원자 연산이 없다. 실행 뒤 free 수는 `F − 행 수`이고, 받은 ID는 행 순서로 생성 목록(`spawnedIds`)에 붙는다. 호출자는 실행 전에 `F ≥ 행 수`를 보장한다(아니면 바인딩 검사가 `InvalidArgument`).
- `update_id`: chunk는 남는 행의 ID(chunk 안 출력 순서)와 지워지는 행의 ID를 chunk 몫 scratch에 적기만 한다. 모든 chunk가 끝난 뒤 chunk 순서로 한 번 훑으며 `idToIndex[id] = 최종 출력 index`, 지워진 ID는 `idToIndex[id] = −1`·free 목록 끝에 행 순서로 붙이고, `maxUsedId`를 갱신한다. 음수 ID(유효하지 않은 행 — UE HLSL `bValid ? ID : -1`)는 건너뛴다.
- 같은 실행에 둘이 다 있으면 `acquire_id`가 쓰는 free 목록은 실행 시작 상태이고, `update_id`가 돌려준 ID는 실행 뒤에 붙는다.

그래서 chunk 크기·worker 수·SIMD 폭이 바뀌어도 ID 배정이 같다(22.2절 시험).

## 7.7 디버그

- **명령 단위 추적**: 편집기 디버그 모드에서 행 하나를 골라 명령마다 register 값을 기록한다(UE에는 없음 — 개선. 18.6절 디버거가 보여 준다).
- **NaN 검사**: 개발 빌드 CVar `plume.Vm.CheckNaN`이 켜지면 출력 쓰기 때 NaN·inf를 검사하고, 처음 난 명령·속성·모듈 이름을 로그에 낸다.
- **통계**: 스크립트별 실행 시간·행 수를 TraceSystem `Plume` 채널로 보낸다.

## 7.8 성능 기준

- 기준 효과 셋(22.4절)에서 같은 장비 UE 5.8 VectorVM 시간과 비교해 같거나 빠르다.
- 측정은 구간별(입력 읽기·연산·외부 함수·출력)로 숫자를 낸다(메모리 "Measure root cause").

## 7.9 모듈 구성(PU1)

- 위치 `Engine/Source/Runtime/PlumeVm`(엔진 층 모듈, 공개 의존 `Core`, 비공개 의존 `Task` — 공개 헤더는 `WorkerScheduler`를 앞 선언으로만 쓴다). CVar·로그 카테고리 이름 정책은 `Plume`(PU2)이 갖고, VM은 실행 옵션(7.14절)으로 받는다. 그래서 `Config` 의존이 없다.
- 공개 헤더(`Public/PlumeVm/`, 클래스당 파일):
  - `PlumeVmOpcode.h` — 연산 열거(98개, UE 번호와 같은 순서)와 연산 정보 표(이름, 입력 수, 출력 수, 명령 꼴).
  - `PlumeVmProgram.h` — 불변 프로그램(로드·검증 결과, 스레드 사이 공유), `Load`·`Save`, 세부 오류 `PlumeVmLoadError`, 상한 상수.
  - `PlumeVmProgramBuilder.h` — 명령을 쌓아 바이트코드를 만드는 조립기(컴파일러 백엔드 PU4와 시험이 쓴다). 피연산자는 `Emit(op, {a, b, c})`(배열 참조 — `std::initializer_list` 이름을 쓰지 않는다) 또는 `Span`이다. 조립기 칸 상한은 공개 상수다: 프로그램 상수 `PlumeVmBuilderMaxLiterals`(0x4000 — uniform 표지 bit 아래), uniform 번호 `PlumeVmBuilderMaxUniforms`(0x3FFF 미만 — 0x3FFF 표지는 버림 word와 같다). 넘으면 `Finish`가 `CapacityExceeded`다(컴파일러 백엔드는 미리 검사해 칸을 Error 로그로 알린다 — 6.12.2절).
  - `PlumeVmIdTable.h`·`PlumeVmDataSetBinding.h`·`PlumeVmExternal.h`·`PlumeVmExecution.h` — 실행 인자, `ExecutePlumeVm`(7.14절), 공용 `PlumeVmHash`·`PlumeVmRandom01`(7.13절 — `Plume`의 CPU 쪽 같은 난수와 시험이 쓴다).
- 내부: lane 헤더(스칼라·SSE2·AVX2·NEON — 같은 이름·같은 뜻의 기본 연산 모음), kernel 본문 헤더 `PlumeVmKernelBody.h`(반올림·초월 함수·noise·해시와 계산 명령 분기 — 7.13절), 데이터·ID·외부 함수·통계 명령의 폭 무관 구현(`PlumeVmChunkOps.cpp`), 실행 진입(`PlumeVmExecution.cpp`), 폭마다 해석기 번역 단위.
- 해석기 번역 단위는 첫 `#include` 앞에서 kernel 매크로(namespace 이름·함수 속성·진입 함수 이름)를 정의하고 `PlumeVmKernelBody.h`를 한 번 포함한다. 그래서 unity 묶음에서 빠진다(UnityBuildPch 6.1절). 매크로 정의 바로 뒤에 `Base/Compiler.h`를 포함한다(정책 `target-macro-order` — `ROCKS_ARCH_*` 앞).
- AVX2 경로는 함수 단위 target 매크로 `ROCKS_TARGET_X64_AVX2`(`avx2`만, `fma`는 켜지 않음 — 융합 금지)를 `Base/Compiler.h`에 더하고, 정책 검사 `target-intrinsics`에 계열 "AVX2 vector kernels"(디렉터리 `Engine/Source/Runtime/PlumeVm/Private/Avx2/`)를 등록한다. AVX2 lane 헤더와 해석기는 그 디렉터리에 둔다.
- UE `VectorVMOptimizer`의 합친 연산 81개는 PU1 범위가 아니다(PUD13 — 컴파일러가 IR에서 직접 고르는 PU4 뒤 측정).

## 7.10 바이트코드 부호화

little-endian, `formatVersion` 2(1 → 2: 외부 함수 flag bit2 `UsesRandomCounter` — PU8g3a), `opTableVersion` 1.

```text
u32 magic            0x4D564C50 ("PLVM")
u32 formatVersion    2
u32 opTableVersion   1
u32 flags            0(예약 — 0이 아니면 CorruptData)
u16 registerCount    임시 register 수(≤ 4096)
u16 literalCount     프로그램 상수 수
u16 uniformCount     실행 때 호출자가 주는 상수 수(매개변수 저장소 값 — PU2·PU4)
u16 dataSetCount     ≤ 8
u16 externalCount    ≤ 1024
u16 statScopeCount   ≤ 256
u32 codeWordCount    ≤ 2^20
u32 literal[literalCount]                        상수 bit
dataSet[dataSetCount]  u16 × 6                   입력 float·int32·half, 출력 float·int32·half component 수
external[externalCount]
    u16 portSlot, u16 nameBytes, u8 name[nameBytes](UTF-8),
    u8 inputCount, u8 outputCount, u8 flags(bit0 직렬 실행 필요, bit1 순수 — 실행은 보지 않음, 06.12.11 PU4e2b, bit2 행 난수 카운터 사용 — 9.20.6절), u8 0
statScope[statScopeCount]  u16 nameBytes, u8 name[nameBytes]
u16 code[codeWordCount]
```

- 피연산자 word: bit 15가 1이면 상수 slot(`0..literalCount−1`은 프로그램 상수, 그 뒤 `uniformCount`개는 호출자 상수), 0이면 register. 외부 함수 출력만 `0xFFFF`(버림 — UE 더미 register)를 허용한다.
- 명령 꼴(word 수):

| 꼴 | 연산 | word |
|---|---|---|
| 계산 | 산술·초월·비교·select·정수·bit·논리·변환·`noise`·`random`·`randomi`·`half_to_float`·`fasi`·`iasf` | opcode, 입력 n개, 출력 1개(연산 정보 표의 n) |
| 입력 | `inputdata_*`(6) | opcode, dataSet, component, 출력 register |
| 출력 | `outputdata_*`(3) | opcode, dataSet, component, 값(register 또는 상수) |
| 남김 | `acquireindex` | opcode, dataSet, 남김 mask |
| 행 번호 | `exec_index` | opcode, 출력 register |
| 외부 | `external_func_call` | opcode, 외부 index, 피연산자 (입력 수 + 출력 수)개 |
| ID | `update_id` / `acquire_id` | opcode, dataSet, ID 값 / opcode, dataSet, ID 출력, tag 출력 |
| 통계 | `enter_stat_scope` / `exit_stat_scope` | opcode, scope / opcode |
| 끝 | `done` | opcode |

- 저장은 `ProgramBuilder`가 같은 입력에서 같은 byte를 낸다(컴파일 결과 byte 재현 — 22.2절).

## 7.11 검증기

`Load`가 실행 전 한 번 모두 검사하고, 처음 어긋난 규칙을 `PlumeVmLoadError`와 code word offset으로 돌려준다. 실패한 프로그램은 만들어지지 않는다.

1. 헤더: magic이 다르면 `CorruptData`(`BadMagic`), 버전 둘은 `Unsupported`(7.3절), `flags ≠ 0`·상한 초과는 `CorruptData`.
2. 길이: 각 구간이 입력 끝을 넘지 않고, 끝에 남는 byte가 없다(`Truncated`·`TrailingBytes`).
3. 명령열: opcode가 표 안이고, 명령이 code 끝을 넘지 않고, `done`이 정확히 하나이며 마지막 명령이다.
4. 피연산자: register < `registerCount`, 상수 < `literalCount + uniformCount`, 출력 자리는 register만(외부 출력의 `0xFFFF` 예외), dataSet < `dataSetCount`, component < 그 dataSet의 해당 형 component 수, 외부 index < `externalCount`, scope < `statScopeCount`.
5. 쓰기 전 읽기: 명령 순서대로 register 쓰임을 따라가서 쓰기 전에 읽히는 register가 있으면 거부(분기가 없으므로 순서 = 실행 순서).
6. 출력 규칙: dataSet마다 `acquireindex`는 많아야 한 번이고 그 dataSet의 `outputdata_*`·`update_id`보다 앞이다. 출력이나 `update_id`가 있는데 `acquireindex`가 없으면 거부. 같은 (dataSet, 형, component) 출력은 한 번이고, dataSet마다 `update_id`·`acquire_id`도 각각 한 번이다(`DuplicateOutput` — 둘 이상이면 ID 표 후처리 순서가 정해지지 않는다). 컴파일러는 죽이지 않는 스크립트에도 참 상수 mask로 `acquireindex`를 낸다.
7. 통계 scope: enter·exit 짝이 맞고 끝에서 깊이 0이며, 깊이가 `PlumeVmMaxStatDepth`(32)를 넘지 않는다(`BadStatScope` — 실행 맥락의 scope 쌓기 크기).
8. 외부 함수: 이름이 비지 않았고 UTF-8이 올바르며, 피연산자 수 = 입력 수 + 출력 수.

register는 형이 없는 32 bit slot이다(UE와 같다). float를 int 연산에 넣는 형 섞임은 검사하지 않는다 — 형은 컴파일러의 typed IR(PU4)이 보장하고 `fasi`·`iasf`가 bit 재해석을 명시한다.

## 7.12 연산 의미

원칙(PUD45): 이 표가 CPU(VM)와 GPU(HLSL 백엔드, PU9)가 함께 따르는 단일 정의다. UE는 VM과 HLSL이 갈린다 — VM에만 있는 0 나누기 보호, HLSL과 다른 `frac`·`sign`·`asin`·정수 `>>`. UE VM 바이트코드는 그래프가 낸 HLSL을 컴파일한 결과이므로 HLSL이 원래 뜻이다. 그래서 (1) UE VM의 보호(문턱 1e-8)는 유지하고 HLSL 백엔드도 같은 보호 함수를 내며, (2) 보호가 아닌 차이는 HLSL 뜻을 따른다. 비교 결과 mask는 참 `0xFFFFFFFF`, 거짓 0이다.

| 연산 | Plume 의미 | UE VM과 차이 |
|---|---|---|
| `add`·`sub`·`mul` | IEEE | 없음 |
| `div` | `|b| > 1e-8 ? a / b : 0` | 없음(UE GPU는 보호 없음) |
| `mad` | `a × b + c`, 반올림 두 번(융합 금지) | UE Arm64는 `vfmaq`로 융합 — 플랫폼마다 다름 |
| `lerp` | `b × c + a × (1 − c)` | 없음(UE `VectorLerp` 식 순서) |
| `rcp` | `|a| > 1e-8 ? 1 / a : 0`(정확 나눗셈) | UE는 근사 명령 |
| `rsq` | `a > 1e-8 ? 1 / √a : 0` | 근사 대신 정확 |
| `sqrt` | `a > 1e-8 ? √a : 0` | 없음 |
| `neg`·`abs` | 부호 bit 뒤집기·지우기 | 없음 |
| `min`·`max` | `a < b ? a : b`·`a > b ? a : b`(NaN이면 b) | 없음(SSE `minps`·`maxps` 규칙. NEON `fmin`은 NaN 전파라 비교 + select로 구현) |
| `clamp` | `min(max(a, lo), hi)` | 없음 |
| `floor`·`ceil`·`trunc` | IEEE(−0 보존) | 없음 |
| `round` | 가장 가까운 정수, 반은 짝수 | 없음 |
| `frac` | `a − floor(a)` | UE VM은 `a − trunc(a)`(음수에서 HLSL `frac`과 다름) |
| `fmod` | `|b| ≤ 1e-8 ? 0 : a − b × trunc(a / b)` | UE VM은 C `fmodf`. 이 식은 UE GPU `ModuloPrecise`와 같다 |
| `sign` | `a > 0 → 1`, `a < 0 → −1`, 그 밖(±0·NaN) 0 | UE VM은 0에서 1 |
| `step(a, b)` | `b ≥ a ? 1 : 0` | UE VM은 `b − a ≥ 0`(무한대끼리 다름) |
| `exp`·`exp2` | eˣ·2ˣ(7.13절 정확도) | 구현만 다름 |
| `log` | `a > 0 ? ln a : 0` | 없음 |
| `log2` | IEEE 특수값(0 → −∞, 음수 → NaN) | 없음 |
| `pow` | `a > 1e-8 ? exp2(b × log2 a) : 0` | 없음 |
| `sin`·`cos`·`tan`·`atan` | 라디안 | 구현만 다름 |
| `atan2(a, b)` | 점 (x = b, y = a)의 편각 | 없음 |
| `acos` | `atan2(sqrt((1 − a)(1 + a)), a)`(`sqrt` 보호 포함 — `|a| > 1`이면 0 또는 π, HLSL `acos(clamp(a))`와 같음) | 없음(UE 식 그대로) |
| `asin` | `atan2(a, sqrt((1 − a)(1 + a)))`(`sqrt` 보호 포함 — `|a| > 1`이면 ±π/2, HLSL `asin(clamp(a))`와 같음) | UE VM은 π/4에서 뺀다(오류). `π/2 − acos(a)`는 0 근처에서 자리 상실이 커서 쓰지 않는다 |
| 비교 `cmplt`·`cmple`·`cmpgt`·`cmpge`·`cmpeq`·`cmpneq` | mask, NaN이면 `cmpneq`만 참 | 없음 |
| `select(m, a, b)` | bit 단위 `(m & a) | (~m & b)` | 없음 |
| `addi`·`subi`·`muli`·`negi` | 2의 보수 감싸기 | 없음 |
| `divi` | UE `VVM_SafeIntDivide` | 없음 |
| `clampi`·`mini`·`maxi`·`absi` | `absi(INT32_MIN) = INT32_MIN` | 없음 |
| `signi` | `a > 0 → 1`, `a < 0 → −1`, 0 → 0 | UE VM은 0에서 1 |
| 정수 비교 6종 | mask | 없음 |
| `bit_and`·`bit_or`·`bit_xor`·`bit_not` | bit 연산 | 없음 |
| `bit_lshift` | `a << (b & 31)` | UE는 count ≥ 32에서 플랫폼마다 다름 |
| `bit_rshift` | 산술 `a >> (b & 31)`(HLSL `int >>`) | UE VM은 논리 shift |
| `logic_and`·`logic_or`·`logic_xor`·`logic_not` | bit 연산(mask 입력) | 없음 |
| `f2i` | 0 쪽 버림, NaN → 0, ≥ 2³¹ → `INT32_MAX`, ≤ −2³¹ → `INT32_MIN`(D3D 변환 규칙) | UE x64는 범위 밖·NaN에서 `INT32_MIN`, Arm64는 포화 |
| `i2f` | 가장 가까운 값(짝수) | 없음 |
| `f2b`·`i2b` | `a > 0` mask | 없음 |
| `b2f`·`b2i` | bit 단위 select(m, 1.0, 0.0)·select(m, 1, 0) | 없음 |
| `fasi`·`iasf` | bit 그대로 | 없음 |
| `half_to_float` | slot 아래 16 bit를 binary16으로 읽어 정확 변환 | 없음 |
| `inputdata_float`·`_int32` | 행 `inputOffset + r`의 component | 없음 |
| `inputdata_half` | binary16 → float 정확 변환 | 없음 |
| `inputdata_noadvance_*` | 모든 행이 행 `inputOffset`의 값 | 없음 |
| `outputdata_float`·`_int32`·`_half` | `acquireindex`가 남긴 행만 행 순서로 압축 기록, half는 float → binary16 짝수 반올림(Core `Float16`) | 없음(압축 순서는 7.14절) |
| `acquireindex(m)` | mask bit 31이 1인 행을 남김 | 없음 |
| `exec_index` | 실행 안 행 번호 r(0부터, chunk 분할과 무관) | 없음 |
| `random(a)` | `Rand01(seed, r, site) × a` | 값 생성 방식(7.13절) |
| `randomi(a)` | `f2i(Rand01 × i2f(a))` — a > 0이면 [0, a) | UE는 결과를 입력 register에 쓰고 int bit를 float로 읽는 오류(`VectorVMRuntime.cpp:1018–1043`) |
| `noise`·`noise2D`·`noise3D` | simplex(7.13절), [−1, 1] | UE는 0(미구현 — PUD41) |
| `external_func_call` | 7.5·7.14절 | 없음 |
| `update_id`·`acquire_id` | 7.6절 | 배정이 결정적 |
| `enter_stat_scope`·`exit_stat_scope` | 통계 켰을 때만 시간 기록 | 없음 |
| `done` | 끝 | 없음 |

## 7.13 수치 핵

- **결정성.** 스칼라·SSE2·AVX2·NEON 경로는 같은 순서의 같은 기본 연산(IEEE `+ − × ÷ √`, 비교, bit·정수 연산)만 쓰고, 초월 함수·noise·해시는 lane 공통 template 하나로 구현한다. 빌드 전체가 `-ffp-contract=off`라 융합이 없다. 그래서 결과 bit가 폭과 아키텍처에 무관하다(PUO2 닫음 — x64·Arm64 bitwise). CRT·SVML 수학 함수는 부르지 않는다.
- **NaN bit.** IEEE는 NaN 결과의 bit를 정하지 않아 x64와 Arm64 명령이 다르다(기본 NaN: x64 `0xFFC00000`, Arm64 `0x7FC00000`. 전파: x64는 첫 피연산자, Arm64는 signaling NaN 먼저). x64 규칙을 기준으로 한다. Arm64 스칼라 lane은 연산마다 맞추고(`MatchX64NaN`), NEON은 결과에 NaN이 있는 묶음만 스칼라 식으로 다시 구한다(`KeepX64NaN` — NaN이 없으면 검사 하나만 는다).
- **전제.** 부동소수점 환경이 기본(nearest, 비정규 수 보존)이다. 환경은 스레드마다라 개발 빌드는 chunk 묶음을 도는 스레드(호출 스레드·worker)마다 묶음 진입에서 검사하고 어긋나면 오류 로그를 한 번 낸다(조용한 차이 금지).
- **반올림 함수.** 모든 폭이 같은 공통 식을 쓴다: `trunc`는 |a| < 2²³이면 정수 변환 왕복에 부호 bit를 붙이고(−0 보존) 그 밖(큰 수·±∞·NaN)은 그대로, `floor`·`ceil`은 `trunc`에서 ±1 보정, `round`는 |a| + 2²³ − 2²³(기본 반올림이 짝수로 맞춘다)에 부호를 붙인다. `vroundps`·`vrnd*`는 쓰지 않는다 — 폭마다 다른 명령을 쓰면 같은 bit를 시험으로만 보장하게 되므로, 기본 연산만으로 짜서 식이 같음을 구조로 보장한다.
- **초월 함수.** Cephes float 식(sinf·cosf·tanf·expf·exp2f·logf·log2f·atanf). 삼각 함수 범위 축소는 π/4를 다섯 조각으로 나눈 Cody-Waite다: 앞 넷은 유효 bit 10개라 축소 배수 j < 2¹⁴(|a| < 12867)이면 j × 조각이 정확하고, 다섯째는 나머지를 float로 반올림한 값이다(Cephes의 세 조각은 j × 둘째 조각이 반올림되어 |a| 수천에서 수십 ulp가 났다). 역삼각 함수는 기준 각(π/4·π/2·π)의 float 반올림 차를 마지막 덧셈 앞에 더한다. 정확도 상한(시험 기준, DeterministicMath double 값을 float로 반올림한 값과의 ulp 거리)과 PU1 측정 최대값(무작위 20만 행, x64)은 아래와 같다(23.3절 미확인 항목 닫음).

  | 연산 | 입력 범위 | 상한 | 측정 |
  |---|---|---|---|
  | `sin`·`cos` | \|a\| ≤ 8192 | 2 | 2·2 |
  | `tan` | \|a\| ≤ 8192, \|cos a\| ≥ 0.01 | 4 | 3 |
  | `exp`·`exp2`·`log`·`log2` | 유한 범위 전체(로그는 양의 float 전체, 비정규 포함) | 2 | 1·1·1·1 |
  | `atan`·`atan2`·`acos` | 크기 2⁻³⁰–2³⁰ 섞음, `acos`는 [−1, 1] | 2 | 2·2·2 |
  | `asin` | [−1, 1] | 3 | 3 |
  | `pow` | 결과가 정규 수 | 2 + \|b · log2 a\| | 초과분 최대 2 |

  `asin`은 `sqrt((1 − a)(1 + a))`와 나눗셈의 반올림이 `atan2` 앞에 쌓여 상한이 3이다. `pow`는 7.12절 식(`exp2(b × log2 a)`)을 float로 계산하므로 지수 `t = b × log2 a`의 상대 오차가 결과에 `|t|`배로 커진다. 상한을 `|t|`에 비례하게 둔 것은 UE VectorVM(같은 식, 근사 명령)보다 나쁘지 않은 범위에서 double-float 계산 비용을 피한 결정이다. |a| > 8192의 삼각 함수는 결정적이지만 정확도를 보장하지 않는다.
- **`DeterministicMath`와 관계.** Core `DeterministicMath`는 쿠킹용 스칼라 double 함수다(호스트 무관 bit). VM은 행 단위 SIMD float가 필요해 핵을 따로 둔다(메모리 "No duplicate shared utilities"의 예외 사유 — 정밀도·형·폭이 다름). 시험은 `DeterministicMath`를 정확도 기준값으로 쓴다.
- **해시·난수.** `H(x)`: `x ^= x >> 16; x *= 0x7FEB352D; x ^= x >> 15; x *= 0x846CA68B; x ^= x >> 16`(32 bit 정수). `Rand01(seed, r, site) = (H(H(H(seed) ^ r) ^ site) >> 8) × 2⁻²⁴`이고 [0, 1)이다. `seed`는 실행 인자, `r`은 행 번호, `site`는 그 명령의 code word offset이다. GPU 경로(PU9)는 같은 해시 꼴이되 `site`가 IR 명령 번호이고 행 순서가 원자 압축으로 달라져 CPU와 bit가 같지 않다(8.25.4절, PUD475).
- **simplex noise.** Gustavson 식(1D·2D·3D)에 격자 기울기를 표 대신 `H`로 고른다: 격자 정수 좌표 (i, j, k)의 해시 `H(H(H(i) ^ j) ^ k)`(낮은 차원은 앞 항만). 1D 기울기는 `1 + (h & 7)`에 bit 3 부호, 2D는 8방향, 3D는 12 모서리 방향. 배율은 1D 0.395, 2D 70, 3D 32이고 결과를 [−1, 1]로 자른다. 기준 값 golden은 이 식의 C++ 스칼라 기준 구현으로 만든다.

## 7.14 실행

```cpp
// 프로그램 하나를 rowCount행에 실행한다. 반환하면 모든 chunk·후처리(압축·ID)가 끝났다.
Result<PlumeVmExecutionReport> ExecutePlumeVm(const PlumeVmProgram& program, const PlumeVmExecuteArgs& args) noexcept;
```

- `PlumeVmExecuteArgs`: 행 수, `uniforms`(u32 slot — 수가 `uniformCount`와 다르면 `InvalidArgument`), dataSet 바인딩(입력 component 열 포인터·`inputOffset`·`inputRowCount`, 출력 열 포인터·용량·`outputOffset`, 선택 `PlumeVmIdTable`), 결합된 외부 함수 표(함수 포인터 + 인스턴스 데이터 — 7.5절, 결합은 `Plume`이 로드 때 한 번), `randomSeed`, 옵션(아래), 병렬용 scheduler(없으면 순서 실행), 통계 배열. chunk scratch는 모듈 소유 allocator에서 받는다(호출자 allocator 인자 없음).
- 옵션: `chunkRows`(8의 배수, 8–8192, 기본 128 — 측정으로 확정), `parallelThreshold`(행 수, 기본 2048 — 측정으로 확정), `width`(Auto·Scalar·Four·Eight — 시험용 강제, 지원하지 않는 폭은 `UnsupportedCapability`), `checkNaN`, `collectStats`. Auto는 x64에서 AVX2가 있으면 Eight, 없으면 Four(SSE2), Arm64는 Four(NEON)다.
- 바인딩 검사(실행 전, `InvalidArgument`, 아무것도 쓰지 않음): 열 포인터 수 = 프로그램 선언 component 수(null 없음), 입력을 읽으면 `inputOffset + 행 수 ≤ inputRowCount`(noadvance만이면 1행), 출력 용량 ≥ `outputOffset + 행 수`, ID 명령이 있으면 ID 표가 있고 `freeCount ≤ freeIds 크기`, `acquire_id`가 있으면 free 수 ≥ 행 수·`spawnedCount + 행 수 ≤ spawnedIds 크기`, ID 명령을 쓰는 두 dataSet이 같은 ID 표를 가리키지 않는다(후처리 순서가 정해지지 않으므로 — dataSet마다 표).
- ID 후처리 검사(chunk 실행 뒤, ID 표를 바꾸기 전): `update_id`가 받은 ID가 `idToIndex` 크기 이상이면 `CorruptData`, 지워진 ID를 받을 free 목록 용량이 모자라면 `InvalidArgument`다. 둘 다 표를 하나도 바꾸기 전에 모든 dataSet을 먼저 검사한다(실패하면 ID 표는 그대로이고 출력 열 내용은 정해지지 않는다).
- **register 파일.** `(registerCount + 1) × chunkRows × 4` byte(버림 열 포함)와 dataSet마다 남긴 행 목록을 chunk 묶음(순서 실행이면 전체, 병렬이면 `ParallelFor` batch 하나)마다 한 번 받아 그 묶음의 chunk가 차례로 쓴다. 상수는 실행 시작 때 lane 폭 8로 펼친 표에 두고 증분 0으로 읽는다(UE와 같은 방식).
- **꼬리 행.** 마지막 chunk의 남는 lane은 계산하되, 입력은 유효한 행만 복사하고(나머지 0) 출력·ID·외부 함수는 유효한 행만 다룬다.
- **출력 압축 순서(PUD46).** 남긴 행은 항상 행 순서로 놓인다. 행 수가 문턱 아래면 chunk를 순서대로 돌며 누적 위치에 바로 쓴다. 문턱 이상이면 chunk를 Task `ParallelFor`로 나눠 각 chunk가 자기 시작 행 위치(`outputOffset + chunk 시작 행`)에 쓰고, 끝난 뒤 chunk 순서로 블록을 앞으로 당긴다(`memmove`). 두 방식의 결과가 같다. 당기기는 프로그램이 쓰는 출력 열(`WritesOutput`)만 옮긴다 — 선언만 하고 쓰지 않는 열은 두 방식 모두 건드리지 않는다. 출력 수 뒤의 자리(`outputOffset + 출력 수` 이후)는 순서 실행에서 그대로이고 병렬에서는 정해지지 않는다. UE는 원자 덧셈으로 chunk마다 출력 위치를 받아 실행 순서에 따라 행 순서가 달라진다(`VectorVMRuntime.cpp:868`).
- **외부 함수.** chunk마다 부른다. 맥락은 유효 행 수, chunk 시작 행, 인스턴스 데이터, 입력 접근자(상수면 증분 0), 출력 접근자, `Rand01`(같은 식, site = 그 호출 명령 offset)다. 출력 register는 부르기 전에 0으로 채운다(입력과 같은 register면 그대로) — 함수가 쓰지 않은 행이 앞 chunk 값을 물려받으면 결과가 chunk 분할·병렬에 따라 달라지기 때문이다. flag "직렬 실행 필요"인 함수가 있으면 그 실행 전체를 한 스레드로 돈다. 함수가 오류를 돌려주면 실행이 그 오류로 끝난다(먼저 실패한 chunk — `ParallelFor` 규칙과 같다).
- **보고.** `PlumeVmExecutionReport`: 출력 행 수(dataSet마다), NaN 검사 결과(처음 — 가장 작은 행 — 난 명령 offset·dataSet·component·행), scope별 시간(통계 켰을 때).

## 7.15 NaN 검사·통계

- `checkNaN`이 켜지면 float·half 출력 쓰기 때 NaN·±∞를 검사한다. 처음 난 곳을 보고에 적고 경고 로그 `PlumeVm`을 실행마다 한 번 낸다. component·모듈 이름으로 바꿔 알리는 일은 `Plume`(PU5)이 한다. 켜는 CVar `plume.Vm.CheckNaN`은 `Plume`이 정의한다(개발 빌드 기본 끔).
- `collectStats`가 켜지면 `enter_stat_scope`·`exit_stat_scope` 사이 시간을 scope마다 더한다. TraceSystem 전송과 명령 단위 추적(7.7절)은 PU22다.
