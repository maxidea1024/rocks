# 7. PlumeVm

## 7.1 왜 따로 두나

Sparks VM(`SparksVm`)은 게임플레이 스크립트용 스칼라 VM이다(객체 참조·호출 스택·예외 경계·핫 리로드). Plume 스크립트는 같은 명령열을 수천–수십만 행에 똑같이 적용하는 **데이터 병렬** 실행이다. 분기 없는 SIMD 실행, SoA 직접 입출력, register 폭 4·8 같은 요구가 전혀 달라서 VM을 따로 둔다(UE도 VectorVM을 따로 둔다 — PUD4). 같은 엔진 안에 VM이 둘이 되지만 공유할 부분(명령 표 형식·검증기 틀)은 없다.

## 7.2 실행 모델

- **행 단위 데이터 병렬.** 명령 하나가 chunk 안 모든 행에 적용된다. register는 "행마다 값 하나"인 SIMD 배열이다.
- **분기 없음.** 조건은 비교 + select로 표현한다. 컴파일러가 모든 제어 흐름을 select로 평탄화한다.
- **chunk.** 한 번에 `InstancesPerChunk`행(기본 128, 측정으로 확정 — UE는 `MaxLoopsPerChunk << 2`)을 처리한다. register 파일이 L1에 들어가는 크기가 기준이다. 이미터 인스턴스 수가 병렬 문턱(`ParallelInstanceThreshold`, 측정)을 넘으면 chunk 묶음을 Task 시스템으로 나눠 돌린다.
- **SIMD 폭.** x64는 SSE4.1 4폭 기본, AVX2가 있으면 8폭 경로(실행 시 CPU 기능 검사로 고름). ARM64는 NEON 4폭. 폭은 해석기 내부 상수이고 바이트코드는 폭과 무관하다(UE는 4폭 고정 — `VECTOR_WIDTH_FLOATS`. 8폭은 개선, PUD12).
- **register 형.** float·int32·half 저장(half는 입출력 때만, 계산은 float). bool은 int32 마스크(5.1절).

## 7.3 바이트코드 형식

```text
PlumeVmProgram
  header      : magic "PLVM", formatVersion u32, opTableVersion u32
  constants   : float·int32 상수 배열(정렬 16 byte)
  registers   : 임시 register 수(float·int 공용 32-bit slot)
  inputs      : 데이터셋 입력 결합(속성 성분 → 입력 slot)
  outputs     : 데이터셋 출력 결합
  externals   : 외부 함수 표(포트 slot, 함수 이름, 입력·출력 수, 인스턴스 데이터 필요 여부)
  code        : 명령 배열
```

- 명령은 `opcode u16 + 피연산자 목록`이고 피연산자는 `{kind: Register | Constant | Input | Output, index u16}`다. 고정 길이 부호화(피연산자 수는 opcode 표로 정해짐)로 해석기 분기를 줄인다.
- 형식 버전·연산 표 버전이 다르면 로드가 `CorruptData`가 아니라 `VersionMismatch`로 거부하고 쿠킹 재생성을 요구한다(메모리 "CorruptData error code": 손상과 버전 불일치를 구분).
- 로드 시 **검증기**가 범위 밖 index, 쓰기 전 읽기 register, 외부 함수 인자 수 불일치를 검사한다. 쿠킹 결과를 믿지 않고 한 번 검사한다(검증 비용은 로드 시 한 번).

## 7.4 연산 목록

UE `VVM_OP_XM_LIST` 179개(2.4절) 중 앞쪽 **기본 연산 98개**(`done`부터 `iasf`까지 — 그 뒤 `exec_indexf`부터가 "Merged ops" 주석 아래 합친 연산 81개, `VVM/Public/VectorVM.h:146–154`)를 같은 의미로 둔다: 산술·초월·비교·select·정수·비트·논리·형 변환·데이터셋 입출력(float·int32·half, noadvance 판)·`acquireindex`·`external_func_call`·`exec_index`·`noise`(1–3D)·`random`·`randomi`·`update_id`·`acquire_id`·`half_to_float`·형 재해석(`fasi`·`iasf`).

UE의 합친 연산 81개(`exec_indexf`, `mad_add`, `cmplt_select`, `sin_cos` 등)는 UE 최적화기(`VectorVMOptimizer`, 컴파일 시 실행)가 자주 나오는 쌍을 찾아 만든 것이다. Plume은 IR에서 바로 명령을 고르므로 **같은 방식으로 합친 연산을 두되, 목록은 Plume 기본 라이브러리(19장) 바이트코드를 측정해 정한다**(PUD13). 시작 목록은 UE 목록과 같다.

수치 의미는 다음을 따른다.
- `div` 0 나누기: float는 IEEE(±inf·NaN). 정수 `divi`는 UE `VVM_SafeIntDivide`(`VVM/Private/VectorVMRuntime.cpp:958`)와 같다: 분모 0이면 0, `INT32_MIN / -1`이면 `INT32_MAX`, 나머지는 C++ 정수 나눗셈(0 쪽 버림).
- `rsq`·`rcp` 빠른 판(Reciprocal Fast)은 근사 명령을 쓰고, 정확 판은 나눗셈을 쓴다.
- `random`은 행마다 독립 난수. UE VM은 batch마다 xorwow 상태를 쓰므로(`VectorVMRuntime.cpp:955`) 값 자체는 UE와 대조할 수 없다 — 시험은 분포·범위 성질로 한다. 결정성 켠 이미터는 시드 난수(`Seeded Random`, 해시 기반)만 쓰도록 컴파일러가 바꾸고(8.10절), 시드 해시 식은 UE HLSL 식과 같게 두어 값 golden으로 대조한다.
- `noise`(1–3D): **UE에는 구현이 없다.** VM `VVM_noise` 셋이 모두 0을 돌려주고(`VVM/Private/VectorVMRuntime.cpp:1113–1126`), GPU 쪽도 선언만 있다(`NISH/Private/NiagaraEmitterInstanceShader.usf:497–500`). 0을 돌려주는 것은 조용한 대체라 따르지 않는다. Plume은 CPU·GPU 같은 simplex noise 식(값 범위 −1–1, 기울기 연속)을 Plume 기준 식으로 정하고 두 경로 결과를 golden으로 맞춘다(개선 — PUD41). UE 자산에서 옮긴 그래프가 `Noise` 연산을 쓰면 UE와 값이 다르므로 컴파일 메시지(정보)로 알린다.

## 7.5 외부 함수

포트 함수(9장)는 `external_func_call`로 부른다. 결합은 로드 시 한 번: 외부 함수 표 항목마다 포트 slot과 함수 이름으로 `PlumeDataPort::BindVmFunction`을 불러 함수 포인터 + 인스턴스 데이터 포인터를 얻는다(UE `GetVMExternalFunction`). 결합 실패는 시스템 초기화 실패(로그 + 시스템 비활성)다.

외부 함수 호출 규약:

```cpp
// 한 chunk 처리. inputs·outputs는 피연산자 접근자(상수면 모든 행 같은 값).
using PlumeVmExternalFunction = void (*)(PlumeVmExternalContext& context);

struct PlumeVmExternalContext
{
    int32 instanceCount;              // 이 chunk 행 수
    int32 startInstance;              // 데이터셋 안 시작 행
    void* userData;                   // 포트 인스턴스 데이터
    PlumeVmOperandReader Input(int32 index);
    PlumeVmOperandWriter Output(int32 index);
    PlumeVmRandom& Random();          // 결정성 규칙을 따른 난수
};
```

## 7.6 영속 ID

`acquire_id`·`update_id`는 UE와 같다: 이미터 데이터셋의 free ID 목록에서 새 ID를 꺼내고, 살아남은 행의 ID → index 표를 갱신한다. 병렬 chunk 사이 경합은 chunk마다 free ID 구간을 미리 나눠 주는 방식으로 잠금 없이 처리한다(UE는 원자 연산 — 측정 뒤 결정, PUO7). 단 **결정성 켠 이미터**는 chunk 분할과 무관해야 하므로(8.10절) 각 chunk가 자기 생성 수만 세고, 모든 chunk가 끝난 뒤 free 목록 순서대로 행 index 순으로 ID를 매기는 두 번째 짧은 단계를 둔다. 그래서 chunk 크기·worker 수가 바뀌어도 ID 배정이 같다.

## 7.7 디버그

- **명령 단위 추적**: 편집기 디버그 모드에서 행 하나를 골라 명령마다 register 값을 기록한다(UE에는 없음 — 개선. 18.6절 디버거가 보여 준다).
- **NaN 검사**: 개발 빌드 CVar `plume.Vm.CheckNaN`이 켜지면 출력 쓰기 때 NaN·inf를 검사하고, 처음 난 명령·속성·모듈 이름을 로그에 낸다.
- **통계**: 스크립트별 실행 시간·행 수를 TraceSystem `Plume` 채널로 보낸다.

## 7.8 성능 기준

- 기준 효과 셋(22.4절)에서 같은 장비 UE 5.8 VectorVM 시간과 비교해 같거나 빠르다.
- 측정은 구간별(입력 읽기·연산·외부 함수·출력)로 숫자를 낸다(메모리 "Measure root cause").
