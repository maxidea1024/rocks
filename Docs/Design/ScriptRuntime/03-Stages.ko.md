# ScriptRuntime 설계 — 단계

## 4. 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| EI2a 형식 8 | CLAS 클래스 TypeId, 필드 FieldId·attribute, 컴파일러가 manifest로 ID를 채움, 읽기·쓰기·덤프 | 컴파일러 시험(manifest로 CLAS ID·attribute 왕복), corpus golden 갱신 |
| EI2b 모듈·session | 모듈 뼈대, `ScriptHost`(VmHost) — handle 변환·IsAlive·GetContext, 모듈 로드·링크·session 소유(누가 만들고 닫는지 — Registry보다 먼저), 시험 fixture(시험에서 SparksCompiler로 소스 컴파일, SparksTestHost 재사용, 엔진 fixture는 ReflectionTestFixtures + 생성 binding schema) | handle 왕복·죽은 handle·session 수명 시험 |
| EI2c1 참조 ID | 형식 8 REFS의 선언 ID·주인 TypeId, 컴파일러가 binding schema `id`로 채움, VM 묶기 요청(`VmBindRequest`)에 실음, 덤프 | 컴파일러 시험(엔진 함수·필드·타입·이벤트 참조의 ID), corpus golden 갱신 |
| EI2c2 엔진 묶기·호출 | Bind(NativeFunction·Field·Type — ID로), CallNative, GetField·SetField, IsA, AppendEnumName, 미지원 함수의 진단 | Sparks 모듈이 엔진 fixture 함수 호출·필드 읽기·쓰기·`as?` |
| EI2d1 VM host API | VmSession `CaptureInitialValues`·`ReleaseInitialValues`·`AttachInstance`(캡처로 채움, `$init` 없음)·`RunInit`·`FieldLocation`·`InstanceStorage`, `VmHost::OnFieldWritten`(SETF가 값을 바꾼 때만) — 9절 | 캡처(상수·문자열·기반 필드 읽기)·NeedsInit(host 호출·비결정)·캡처로 만든 instance·RunInit·필드 접근·hook(바뀐 값만, `$init` 제외) 시험 |
| EI2d2a 형식 9 | CLAS 기반 TypeId(엔진 기반·Sparks 기반), 컴파일러가 schema·manifest ID로 채움, 읽기·쓰기·덤프·verifier | 컴파일러 시험(엔진·Sparks 기반 ID), corpus golden 갱신 |
| EI2d2b 클래스 등록 | `ObjectRegistry::MarkExternalWrite`, `ScriptRuntime::RegisterClasses`·`UnregisterClasses`(TypeSchema·함수표 합성 — SR-D8·SR-D9), attach·release·`Initialize`, SETF 통지(bitset·`FlushFieldWrites` — SR-D7) — 10절 | 등록·생성(캡처 초기값)·Initialize(NeedsInit)·엔진 경로 읽기·쓰기·VM 쓰기 통지·소멸·거부 사유 시험 |
| EI2d3 레코드 대조 | SR-D13(ObjectSerialization 의존), 그래프 저장·읽기 왕복 | 레코드 대조·그래프 왕복 시험 |
| EI2e 정리 | 연동 목록 SE 항목 상태, 문서 | — |
| EI2f 값 확장 | 엔진 struct·배열·Name·Soft 값 대응, 계산 속성(getter·setter FunctionId — 형식 8 REFS 칸), Result 반환 함수, 스크립트 필드의 enum·struct·컨테이너 형식, component 생성 필드(default subobject), interface 대상 객체 필드(엔진 참조 검사의 interface 대상), 엔진 쪽 변경의 VM Changed 연결(스크립트 객체 Registry 통지 → VM Changed 대기열 — EI3와 함께) | 형식별 왕복 시험 |
| EI2g 런타임 노출 표지 | 생성 schema가 `ScriptCallable` 함수·노출 필드 표지를 런타임 schema에 싣고(FunctionFlags·FieldFlags), host가 노출하지 않은 선언의 묶기를 거부 | 노출하지 않은 함수·필드 ID를 가리키는 모듈 거부 시험 |
