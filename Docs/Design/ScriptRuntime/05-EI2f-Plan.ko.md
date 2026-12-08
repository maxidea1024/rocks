# ScriptRuntime 설계 — EI2f 값 확장 — 하위 단계

## 12. 설계(EI2f — 값 확장)

- **하위 단계(의존 순):**

  | 단계 | 내용 |
  |---|---|
  | EI2f1 Result 반환 | `ReturnsResult` 엔진 함수(`R<T>`)의 묶기·호출, 엔진 ErrorCode ↔ Sparks `Error` case 대응, VM host용 Result 버퍼 생성 API |
  | ~~EI2f2 Name·Tag~~ | EI5로 옮김(아래 "EI2f2 이동") |
  | EI2f3 Soft | VM `Soft<T>`(AssetId 두 Scalar slot) ↔ 엔진 SoftObjectReference(AssetId + objectPath) — objectPath가 있으면 손실이라 읽기 거부 |
  | EI2f4 수학 미러 | 엔진 수학 struct(Vector2/3/4·Quaternion·Rotator·Transform·LinearColor·Matrix — CoreTypeBindings 미러) ↔ VM 수학 글자(`v2`·`v3`·`v4`·`q`·`r`·`t`·`c`·`m` — Scalar 묶음) |
  | EI2f5 엔진 struct | `st`·StructField 묶기(배치 `structSlots`·`offset`), InitializeStruct, host struct 버퍼 API, 멤버 단위 경로 읽기·쓰기, struct 매개변수·반환(FunctionCall 반사 칸 접근) |
  | EI2f6 컨테이너 | `A<…>`·`M<…>`·`S<…>` ↔ 엔진 Array·Map·Set(경로 Count·Index·Key 연산), 원소 접근 API |
  | EI2f7 계산 속성 | 형식 10 REFS 둘째 ID(setter) — getter·setter FunctionId 묶기·호출, setter 실패 경고·값 유지(B33) |
  | EI2f8 스크립트 필드 형식 | Sparks 클래스 필드의 enum(엔진 enum·Sparks enum 등록 — SR-D12)·struct·컨테이너·Name·Soft 형식 |
  | EI2f9 component 필드 | `NEWC`·subobject attribute 필드 — default subobject(Prefab PF1)로 엔진이 만들고 subobject 기본값 hook이 생성 인자를 재생하고 VM 자리를 채운다(08장) |
  | EI2f10 interface 대상 | 엔진 참조 쓰기·로드의 interface 기대 타입 검사(`Implements`) — 그 뒤 interface 대상 스크립트 필드를 받는다 |
  | ~~EI2f11 엔진 변경 → VM Changed~~ | EI3e로 옮김(14절 — 개정 84). 스크립트 객체의 Registry 통지를 VM Changed 대기열로(엔진 경로 쓰기도 `on X.Changed`) |

- **빠진 형식의 자리(리뷰 반영):** `Class<T>`(ClassReference — VM은 이름 번호 Scalar)는 EI5(f2와 함께), 엔진 `Optional<T>` 필드·매개변수는 f5(aggregate 경로), `Text`(Loc)는 EI5. 순서는 표 그대로다(계획 순서 — EI3는 EI2 전체 뒤에 시작하므로 f9를 앞당길 이유가 없다).
