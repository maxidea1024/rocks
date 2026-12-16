# 21. 결정

모든 결정은 권장안으로 확정했다(2026-12-14, 메모리 "Decisions default to recommended"). "UE"는 UE와 같은 결정, "개선"은 UE와 다르게 더 낫게 한 결정, "차이"는 Rocks 사정으로 다른 결정이다.

| ID | 결정 | 종류 | 근거 | 버린 대안 |
|---|---|---|---|---|
| PUD1 | 시스템 이름 Plume, 타입 접두 `Plume`, 효과 컴포넌트는 `EffectComponent` | — | 사용자 결정, CD16 | — |
| PUD2 | 모듈: Runtime `PlumeVm`·`Plume`·`EnginePlume`·`PlumeSchema`, ClientOnly `PlumeRender`, Developer `PlumeCompiler`·`PlumeCook`, Editor `EditorPlume`. `EnginePlume`은 `PlumeRender`에 의존하지 않고 `PlumeSceneBridge` interface로 연결 | 차이 | 3.3절 — Server 타깃은 ClientOnly를 링크하지 않음(BuildTargets 03.07), 도구가 렌더 없이 싣기, 오디오 backend 분리와 같음 | UE처럼 한 모듈(24.5만 줄) — 서버 빌드에 렌더 의존이 딸려 옴. `EnginePlume`→`PlumeRender` 직접 의존 — Server 링크 검사 위반 |
| PUD3 | 데이터 모델은 Niagara 그대로(System·Emitter·단계 스크립트·스택·이름공간 매개변수 맵) | UE | 사용자 지시, UE 자료·숙련 이전 | Unity VFX Graph식 그래프 전용 — UE 사용자 흐름과 다름 |
| PUD4 | CPU 실행은 자체 벡터 VM | UE | 7.1절 | Sparks VM 재사용(스칼라·객체 의미 — 맞지 않음), ISPC·C++ AOT(편집 중 즉시 반영 불가, 플랫폼마다 빌드), JIT(콘솔·iOS 금지) |
| PUD5 | 컴파일은 그래프 → IR → VM 바이트코드·HLSL 두 백엔드 | 개선 | 6.7절, EIP 21절, 컴파일 시간 | UE처럼 HLSL → 셰이더 컴파일러 VM 형식 — 크로스 컴파일러 의존·왕복 시간 |
| PUD6 | 사용자 코드 노드는 HLSL 부분집합(양쪽) + GPU 전용 표지(원문) | 차이 | PUD5의 결과 | CPU에서도 HLSL 전부 — HLSL 전체 프런트엔드가 필요 |
| PUD7 | 이름공간 문자열(`Particles.` 등)은 UE와 같다 | UE | 사용자에게 보이는 업계 표기, UE 자료와 1:1 | Rocks식 새 이름 — 자료·습관 단절 |
| PUD8 | Plume IR은 머티리얼 IR과 따로, 수치 의미·HLSL 조립 도우미는 공유 | 차이 | 6.7절 | IR 하나로 통합 — 공통 부분이 산술뿐 |
| PUD9 | 스택은 그래프의 보기(별도 스택 데이터 없음) | UE | 6.4절, undo 하나 | 스택 전용 데이터 + 그래프 생성 — 두 진실 원천 |
| PUD10 | 이미터 데이터셋 식별은 slot id | 개선 | 4.3절, UE HACK 주석 | 이름 |
| PUD11 | 이미터는 시스템에 복사(부모 기억·병합) | UE | 4.4절 | 참조 공유 — 시스템별 수정 불가 |
| PUD12 | VM SIMD 폭: x64 SSE2 4 기본 + AVX2 8(함수 단위 target 매크로 `ROCKS_TARGET_X64_AVX2`, CPU 감지), Arm64 NEON 4 | 개선 | 7.2·7.9절 — Rocks x64 기준 명령 집합은 SSE2(전역 `-m` 인자 금지) | SSE4.1 기준 — 빌드 기준과 어긋나 감지 단계가 하나 더 필요. 4 고정 |
| PUD13 | 합친 연산 목록은 측정으로 정하고 UE 목록에서 시작 | 차이 | 7.4절 | UE 81개를 그대로 확정 |
| PUD14 | bool 표현 −1/0 | UE | VM·GPU 공통 mask | 1/0 — select에 변환 필요 |
| PUD15 | 데이터셋 SoA, float·int32·half 세 배열 | UE | 5.6절 | AoS — SIMD 불리 |
| PUD16 | 시스템·이미터 스크립트는 인스턴스 묶음 실행 | UE | 8.3절 | 인스턴스마다 실행 |
| PUD17 | 이벤트는 CPU 전용 | UE | 8.7절, GPU는 파티클 읽기·채널 | GPU 이벤트 구현 — UE도 없고 대안 있음 |
| PUD18 | GPU 이미터 Dynamic 경계는 컴파일 오류 | 개선 | 조용한 대체 금지 | 몰래 Fixed로 |
| PUD19 | 경계 없는 Programmable 이미터는 경고 + 시스템 고정 경계 요구 | 개선 | 8.12절 | UE처럼 무경계 |
| PUD20 | 효과 채널 현재 프레임 읽기는 명시 tick gate | 개선 | 12.4절, 메모리 "No timing dependence" | 순서 운에 맡김 |
| PUD21 | GPU 시뮬레이션 지점 셋(view 준비 전·뒤·불투명 뒤) | UE | 8.11절 | 한 지점 — 깊이 버퍼 쓰는 충돌 불가 |
| PUD22 | 효과 품질 수준은 CVar `plume.QualityLevel` 하나, 값은 효과 품질 `CVarGroup`이 정함 | UE | 11.1절, 메모리 "CVar supersedes console settings" — UE `fx.Niagara.QualityLevel`·`sg.EffectsQuality`와 같은 구조 | 품질 수준 자체를 CVarGroup으로 — 시스템이 읽을 단일 값이 없어짐. 별도 설정 체계 |
| PUD23 | 머티리얼 사용 대상 없으면 기본 머티리얼 + 오류 로그(편집기는 자동 켜기) | UE + 개선(로그) | 10.8절 | 그리지 않음 |
| PUD24 | 노드 값 미리보기·VM 명령 추적 | 개선 | 7.7·17.5절 | 없음(UE) |
| PUD25 | 개요 그래프에 이벤트·포트 의존 점선 | 개선 | 18.1절 | 없음(UE) |
| PUD26 | 스택 모델은 비객체(GraphViewModel 방식) | 차이 | 16.1절 — UE `UNiagaraStackEntry` 객체 수천 개 | 객체 나무 |
| PUD27 | 편집기 타임라인은 자체로 먼저 만들되 트랙 모델 interface는 Strata `EditorSequence`(컷씬)와 공유 | 차이 | Rocks Sequencer 아직 없음, 계획된 `EditorSequence`와 나중에 합침 | Sequencer를 먼저 만들기 — 범위 폭발. 완전히 따로 — 컷신 효과 트랙과 두 벌 |
| PUD28 | 커브·그라데이션 편집 화면은 공용 `EditorCurve` | 차이 | 공용 부품(메모리 "No duplicate shared utilities") | Plume 안에 따로 |
| PUD29 | 원격 디버거는 Rocks 개발 연결(Trace + 명령 채널) | 차이 | UE Session Frontend 없음 | — |
| PUD30 | 기록 압축은 공용 Compression | 차이 | 공용 모듈 | 자체 압축 |
| PUD31 | 버전 변환은 C++ 등록 hook + 입력 이름 대응표. hook은 편집 API `PlumeSystemEdit`(16.13절, UE SystemAdapter)로 쓴다 | 차이 + 개선 | Python·Blueprint 없음, 단순 갱신 자동화 | Sparks 도구 스크립트를 첫 경로로 — 편집 API의 Sparks 바인딩은 PU21 뒤 후속(같은 API 위라 막히지 않음) |
| PUD32 | 기본 라이브러리 범위는 UE 5.8 Niagara 콘텐츠 전수(25장 1,157개), 이름·입력·기본값은 UE와 같다 | UE | 19.1절, 25장 | Rocks 새 이름. 일부 모듈만 — UE 자료로 배운 사용자가 못 찾음 |
| PUD33 | 전용 서버·commandlet에서 효과 비활성 | UE | 12.8절 | 서버 시뮬레이션 옵션 — UE에 없음, 게임 판정에 쓰면 안 됨 |
| PUD34 | 해석 이미터 CPU 경로는 C++ SIMD(VM 미사용) | 차이 | 14.4절, 식 고정 | VM 바이트코드 — 고정 식에 해석 비용 |
| PUD35 | 머티리얼 매개변수 binding은 렌더러 상수(동적 머티리얼 인스턴스 없음) | UE | 10.8절 | 인스턴스 생성 |
| PUD36 | UE가 주석으로 남긴 미구현 명령 다섯(이미터 선택 이동·LOD 미리보기)을 구현하고, 계획 단축키의 겹침(`Shift+D`)을 `Shift+S`로 피함. 등록 때 단축키 중복 검사 | 개선 | 15.5절 | UE처럼 명령 없음 — 이미터 많은 시스템에서 키보드 탐색 불가 |
| PUD37 | 쿠킹 결과는 시스템마다 `CompiledSystem` 하나 | 차이 | 4.6절 | 스크립트별 map |
| PUD38 | LWC Rebase가 못 옮기는 속성 컴파일 경고 | 개선 | 5.5절 | 주석만(UE) |
| PUD39 | 게임 코드 노출은 C++와 Sparks(Blueprint 노드 없음) | 차이 | Rocks 스크립트 결정(EIP 23절) | — |
| PUD40 | 범위 밖: Cascade·변환기·Verse 제외, Fluids·UIRenderer·Nanite 경로·MRQ·OpenVDB·sparse volume 후속 | 차이 | 1.4절 | — |
| PUD41 | `Noise` 연산(1–3D)은 Plume 기준 simplex 식으로 CPU·GPU 모두 구현 | 개선 | 7.4절 — UE VM·GPU 모두 0을 돌려주는 미구현, 조용한 대체 금지 | UE처럼 0 반환. CPU에서 쓰면 컴파일 오류 — UE 자산 옮기기가 막힘 |
| PUD42 | 영속 ID 배정은 모든 이미터에서 행 번호만의 함수: `acquire_id`는 행 r에 `freeIds[F − 1 − r]`, `update_id`는 chunk 기록 뒤 chunk 순서 후처리(개정 2 — 결정성 이미터만에서 모두로 넓힘) | 개선 | 7.6절 — 잠금·원자 연산 없이 chunk 크기·worker 수·폭과 무관 | chunk별 구간(PUO7 안) — 분할에 따라 ID가 달라짐. UE 원자 연산 — 실행 순서에 따라 달라짐 |
| PUD43 | 화면 없이 시스템·스택을 고치는 편집 API `PlumeSystemEdit`(UE SystemAdapter) | UE | 16.13절 — 변환 hook·commandlet·시험·Sparks 바인딩의 공통 기반 | hook마다 그래프 직접 조작 — undo·통지 규칙이 갈라짐 |
| PUD44 | 이미터 선택 이동·LOD 미리보기처럼 UE가 주석으로 남긴 기능(`// todo`)은 구현하고 "UE 미구현, Plume 개선"으로 표시 | 개선 | 15.5절, 메모리 "UI better than UE" | UE처럼 없음 |
| PUD45 | VM 연산 의미는 CPU·GPU 공통 단일 표(7.12절): UE VM의 0 나누기 보호(1e-8)는 유지하고 HLSL 백엔드도 같은 보호를 내며, 보호가 아닌 UE VM·HLSL 차이(`frac`·`sign`·`signi`·`asin`·정수 `>>`·`f2i` 범위 밖·`randomi`)는 HLSL 뜻을 따른다. `rcp`·`rsq`는 근사 대신 정확, `mad`는 융합 금지 | 개선 | 7.12절 — UE VM 바이트코드는 그래프의 HLSL을 컴파일한 결과라 HLSL이 원래 뜻, CPU·GPU 일치(PU9 완료 기준) | UE VM 그대로 — CPU·GPU가 음수 `frac` 등에서 갈림. HLSL 그대로 — 0 나누기에서 NaN이 퍼짐 |
| PUD46 | VM 출력 압축은 항상 행 순서: 순차면 누적 위치에 바로, 병렬이면 chunk 시작 위치에 쓰고 chunk 순서로 당김 | 개선 | 7.14절 — 병렬 여부·chunk 크기와 무관한 출력 | UE 원자 덧셈 — 실행 순서에 따라 행 순서가 달라짐 |
| PUD47 | `random`은 (seed, 행 번호, 명령 위치)의 정수 해시(CPU·GPU 같은 식) | 개선 | 7.13절 — 분할·폭·장치와 무관한 재현 | UE xorwow(시각 시드) — 재현 불가 |
| PUD48 | VM 초월 함수·반올림 함수는 lane 공통 template 하나(기본 연산만), CRT·SVML 금지 → 결과 bit가 폭·아키텍처 무관(PUO2 닫음) | 개선 | 7.13절 — `-ffp-contract=off`와 함께 x64·Arm64 bitwise | 플랫폼 수학 라이브러리 — 장치마다 bit가 다름 |
| PUD49 | 버전 데이터(`PlumeEmitterVersion`·`PlumeScriptVersion`)는 자산 안의 하위 객체(`ObjectRefArray`)이고, 시스템 안 이미터 복사본도 시스템 패키지의 하위 객체 | 같음(표현만 다름) | 4.11.3절 — 버전 데이터가 스크립트·렌더러 객체를 소유하므로 Rocks Registry의 소유·참조 규칙(StructRefArray·InstancedStruct는 강한 참조를 못 담거나 소유를 못 함)에 맞는 표현이 객체다 | UE처럼 버전 struct 배열 — Rocks에서는 struct 안 객체 소유를 표현할 수 없음 |
| PUD50 | 스크립트 그래프 핀 타입 id = `PlumeTypeId` 값, 정적 핀은 고정 offset(4352)을 더한 별도 id. 핀 타입 표는 사용자 타입 자리까지 미리 둔다 | 같음(표현만 다름) | 6.11.1절 — NodeGraph 핀 타입은 표 색인 하나라 UE `FNiagaraTypeDefinition`의 static 표지를 id에 담는다. 사용자 타입은 schema 등록 뒤에도 늘어 표를 미리 둔다 | 실행 중 표를 늘리기 — schema 표는 등록 동안 고정이어야 함 |
| PUD51 | 연결 판정은 UE 엄격 모드(`bEnforceStrictStackTypes` 기본 참)를 따른다: position↔vec3는 변환 노드, 손실 변환은 경고 사유와 함께 연결 | UE | 6.11.2절 — UE 기본값과 같은 결과 | 느슨한 모드 — position과 vec3를 섞으면 LWC 값이 조용히 깨짐 |
| PUD52 | 스크립트 그래프 핀 키는 고정 영어 이름이고 UE 내부 핀 이름과 다른 곳이 있다: 입력 노드 출력 `Output`(UE `Input`), 출력 노드 맵 입력 `Source`(UE `Out`), OutputTag `Source`·`Dest`(UE 빈 이름), 이벤트 `Source`·`Dest`·`Condition`(UE `__ParamMapIn`·`__ParamMapOut`·`__Condition`). 이벤트 그래프의 `Plume.Output`도 삭제할 수 없다(UE 이벤트 처리기 출력은 삭제 가능). 변환을 끼우는 연결은 찬 입력의 간선을 끊지 않고 `EdgeLimit`로 거부된다(UE는 끊고 끼운다). 핀 키가 겹치는 목록(MapGet `A`와 `A Default`)은 거부한다(UE는 GUID로 구별) | 차이 | 6.11.2·6.11.3절 — NodeGraph 핀 키는 노드 안에서 유일한 이름이고 간선이 키로 핀을 가리킨다. 키는 data에 남으므로 같은 뜻의 짧은 이름을 모든 맵 노드에 쓴다. UE 자산 가져오기(PU21)가 이름 대응을 한다. 출력 노드 삭제 금지는 단계 그래프가 출력 노드로 단계를 찾기 때문이다. 변환 연결 교체는 NodeGraph 공통 `MakeWithConversion` 계약 | UE 이름 그대로 — `__ParamMapIn` 같은 내부 이름이 화면·data에 드러남. 변환 연결이 입력을 끊도록 NodeGraph 계약 확장 — Plume만을 위한 공통 규칙 변경, 사용자는 기존 간선을 먼저 끊으면 됨 |
| PUD53 | 컴파일러 IR은 스칼라 typed SSA이고 계산 연산은 VM 연산 의미 표(7.12절)를 그대로 쓴다. 벡터 타입은 앞단이 성분으로 펼친다 | 개선 | 6.12.1절 — VM register가 32 bit lane이고(UE VVM 백엔드도 스칼라로 펼침) GPU thread도 스칼라라 두 백엔드가 같은 IR을 그대로 옮긴다. 의미 표가 CPU·GPU 단일 정의(PUD45)라 IR 연산 표를 따로 두면 같은 뜻을 두 번 적게 된다 | 벡터 IR — 백엔드마다 펼치기를 따로 짜야 하고 VM은 결국 스칼라. IR 전용 연산 표 — 의미 표와 어긋날 자리가 생김 |
| PUD54 | 스크립트 그래프 입력 핀 값은 PlumeSchema `PlumePinValue{value: Array<uint8>}` Record이고 byte는 매개변수 저장소 값 형식(타입 layout 값 byte)이다. 연산 핀의 기본값은 연산 표의 UE 문자열을 `ParsePlumeOpDefault`가 같은 형식으로 읽는다 | 차이 | 6.12.4절 — `Plume.Input.defaultValue`·저장 매개변수·핀 값이 한 형식이라 컴파일러·편집기·쿠킹이 변환 없이 같은 byte를 쓴다. UE는 핀마다 문자열 `DefaultValue`를 두고 쓸 때마다 타입별로 파싱한다 | UE 문자열 그대로 — 컴파일 때마다 파싱, 실수 표기 왕복 문제(같은 값이 다른 글이 됨) |
| PUD55 | `Plume.Convert` 연결의 성분 이름은 UE 구조체 속성 이름이다: 벡터·quat·position `X`·`Y`·`Z`·`W`, color `R`·`G`·`B`·`A`, id `Index`·`AcquireTag`, 스칼라 `Value`, 사용자 struct는 스칼라 성분 이름. 두 성분 이름이 비면 핀 전체다 | 같음 | 6.12.4절 — UE `UNiagaraNodeConvert`의 연결은 `FNiagaraConvertPinRecord`(핀 GUID + 속성 경로 — `FVector3f`의 `X`, `FLinearColor`의 `R`, `FNiagaraID`의 `Index`)이고 빈 경로가 핀 전체다. 이름을 그대로 쓰면 UE 자산 가져오기(PU21)가 경로를 옮기기만 한다 | 성분 번호 — 타입 layout이 바뀌면 data가 조용히 다른 성분을 가리킴, 가져오기에 변환 표가 필요 |
| PUD56 | `StaticSwitch` enum 선택은 보이는 enum 값 중 선택자 값과 같은 경우다. 맞는 값이 없거나 정수 선택자가 경우 범위 밖이면 값을 경우 번호로 `[0, 경우 수 - 1]`에 잘라 고르고 `StaticSwitchOutOfRange` Warning을 남긴다 | 개선 | 6.12.4절 — UE는 enum 값을 바로 경우 번호로 쓰고 말없이 자른다(`GetBaseInputChannel`). 값이 0부터 이어지는 enum은 같은 결과이고, 값이 띄엄띄엄한 사용자 enum에서 UE는 엉뚱한 경우를 고른다. 자르기는 UE와 같게 두되 경고로 알린다 | 값을 번호로(UE 그대로 — 띄엄띄엄한 enum이 틀린다), 범위 밖 오류(PU4b1 초안 — UE에서 열리는 자산이 Rocks에서 컴파일되지 않는다) |
| PUD57 | 컴파일 메시지 수준은 code가 정한다(`PlumeCompileMessageSeverity`). UE 연산 입력 타입 검사(위치 규칙)와 StaticSwitch 범위 밖은 Warning이고 컴파일은 이어진다 | UE | 6.12.4절 — UE `InputTypeValidationFunction` 실패는 Warning(`bEnforceStrictTypesValidations` 아래)이고 번역을 계속한다 | 오류로 멈춤(PU4b1 초안 — UE 자산이 Rocks에서만 실패한다), 메시지마다 수준 인자(같은 code가 다른 수준을 가질 수 있어 편집기 거르기·현지화가 흔들린다) |
| PUD58 | 컴파일러의 핀 값 타입 바꿈은 연결 판정과 같은 `PlumeGraphSchema::Assignable`로 정하고 성분마다 변환한다. 대입할 수 없으면 `IncompatiblePinType` 오류다 | UE | 6.12.4절 — UE 번역기도 `TypesAreAssignable`로 받은 연결을 HLSL 암시 변환으로 옮긴다. 연결 규칙과 컴파일 규칙이 한 곳이다 | 성분 형이 같을 때만 넘김(PU4b1 초안 — int → float 직접 연결이 schema는 받는데 컴파일은 거부), 이름 비교만 하는 `TypeMismatch` 재사용(변수 문구라 뜻이 맞지 않는다) |
| PUD59 | 연산 입력의 위치 검사는 연산 표 `positionRule`(`PlumeOpPositionRule` — UE `InputTypeValidationFunction`마다 하나)이고 메시지 code도 규칙마다 하나(UE 문구 그대로)다. `Custom` 출력 타입도 같은 규칙이 정한다 | UE | 6.12.5절 — UE의 검사 함수 아홉과 문구 아홉을 그대로 옮긴다. 규칙이 data라 편집기(PU17)가 컴파일 없이 같은 검사를 보일 수 있다 | 연산 이름 분기(PU4b1 — 규칙이 코드에 흩어짐), 연산 표에 함수 포인터(PlumeSchema가 컴파일러 형에 의존), code 하나에 연산 이름 넣기(현지화 키가 문구를 고르지 못함) |
| PUD60 | seed 난수의 호출 번호는 번역기가 seed 난수 연산을 낮추는 순서로 1부터 센다(번역마다 다시) | 차이 | 6.12.5절 — UE는 생성 HLSL 문장 순서의 static 카운터다. Plume 낮추기 순서(근원 먼저 깊이 우선)도 정의가 쓰임보다 앞서는 같은 원리지만 형제 순서가 UE와 다를 수 있어, 같은 seed라도 UE와 값이 다를 수 있다. 결정성(같은 그래프는 같은 값)과 호출마다 다른 값은 같다 | 노드 GUID 해시(모듈 인라인 사본이 같은 값을 냄), UE HLSL 문장 순서 재현(번역기 구조를 HLSL 생성 순서에 묶음) |
| PUD61 | 호출은 IR 안에 인라인한다(틀마다 노드 상태·출력 값) | 차이 | 6.12.7절 — UE는 부른 그래프를 static 값 조합마다 HLSL 함수로 만들고 HLSL 컴파일러가 인라인한다. VM에는 호출 명령이 없고 IR이 스칼라라 함수 경계의 이득이 없다. 값은 같다 | IR 함수와 호출 명령(백엔드가 다시 인라인 — 일이 둘), 피호출 그래프를 펼친 사본 문서(편집 위치를 잃음) |
| PUD62 | 쓰지 않은 맵 읽기가 기본값·즉시 상수로 정해지면 그 값을 단계 번역의 암시 쓰기 표에 남겨 뒤의 같은 이름 읽기가 같은 값을 쓴다 | UE | 6.12.7절 — UE는 그 값을 `ParamMapSetVariablesToChunks`에 그 변수의 쓰기로 기록한다. 기본값 핀이 다른 두 MapGet이 처음 값을 같이 쓰고 즉시 상수 기본값 byte가 하나로 정해진다 | 읽기마다 다시 정함(MapGet마다 값이 다를 수 있다) |
| PUD63 | `Translator.CallID` 기준은 FNV-1a 32(이미터 이름) + 역할 번호 × 1024이고 n은 낮추는 순서로 센다(uint32 감김) | 차이 | 6.12.7절 — UE `GetTypeHash(FString)`은 대소문자를 무시하는 문자열 CRC라 FString 표현에 묶이고, n은 생성 HLSL 순서다(PUD60과 같은 이유로 형제 순서가 다를 수 있다). 결정성과 이미터·역할마다 다른 기준은 같다 | UE 해시·HLSL 순서 재현 |
| PUD64 | `Plume.Assignment` 대상 핀은 연결만 쓰고 값은 즉시 상수·override·`defaults`다. `defaults`는 전용 struct `PlumeAssignmentDefault{value, binding}`이다 | 차이(확장) | 6.12.7절 — UE Assignment 호출 노드에는 값 핀이 없고 값은 즉시 상수다. 대상 핀 연결은 override 연결과 같은 결과의 지름길이다. UE 기본값 글은 값이거나 엔진 상수 이름이라 두 칸으로 나눈다 | 핀 저장 값도 씀(값 근원이 둘), `PlumeStoredParameter` 재사용(`name` 뜻이 겹쳐 대상 자신을 읽는 문서가 생긴다) |
| PUD65 | 호출 핀에 저장 값이 없으면(연결 없는 required 입력) 피호출 기본값을 쓴다 | UE | 6.12.7절 — UE는 호출 핀을 만들 때 피호출 기본값을 핀 inline 기본값으로 복사하므로 같은 값이다. Plume 호출 핀 목록은 interface 사본이라 값을 복사하지 않는다 | 0(6.12.4 핀 기본값 규칙 — 기본값 1인 scale이 0이 된다) |
| PUD66 | 피호출 StaticSwitch·static Input은 호출 static 핀의 연결된 static 값도 받고, 중첩 호출 static 전달은 핀 연결로 한다 | 차이 | 6.12.7절 — UE `ResolveConstantValue`는 연결 없는 핀 기본값만 읽고 바깥 입력 전달은 `PropagatedStaticSwitchParameters`(호출 핀 이름 → 부른 함수 핀 이름 표)로 한다. Plume은 static 값이 연결을 따라 흐르므로 같은 결과를 표 없이 낸다 | UE 전달 표 도입(연결과 표 두 경로) |
| PUD67 | 별칭의 `Module` 규칙은 첫 마디 치환과 둘째 마디 치환 중 하나만 적용하고, `StackContext`·`Module` 마디 비교는 모두 대소문자를 무시한다 | 차이 | 6.12.7절 — UE `AliasStandardParameter`는 첫 마디 `Module`을 바꾼 뒤 둘째 마디 `Module`도 다시 바꿔 `Module.Module.X`가 `A.A.X`가 되고, `StackContext`는 대소문자 구분(`Equals`)·`Module`은 무시(`==`)로 비교한다. 둘째 치환은 별칭 첫 마디가 `Module`인 이름을 다시 바꾸는 부작용이고, 이름 마디 비교를 하나로 맞춰 대소문자만 다른 이름이 규칙을 빠져나가지 않게 한다 | UE 동작 그대로(이중 치환·비교 규칙 둘) |
| PUD68 | IR 상수 접기 값은 접을 값만 출력하는 IR을 VM으로 한 행 실행해 정한다 | 차이 | 6.12.9절 — UE는 HLSL 컴파일러가 접는다. 별도 평가기를 두면 VM kernel 식(초월 함수·반올림·noise)과 bit가 어긋날 수 있다. Plume 코드 앞단의 상수 정수 식(루프 경계·index)은 낮추기 전에 정해야 하므로 예외다 | 컴파일러 안 스칼라 평가기 |
| PUD69 | 공통식은 IR 조립기가 합친다(`random`·`randomi`·효과 명령 제외) | 차이 | 6.12.9절 — UE는 HLSL 컴파일러 몫. 앞단이 벡터 펼침·인라인으로 같은 식을 많이 만든다 | 따로 도는 공통식 제거 단계 |
| PUD70 | 속성 다듬기는 합성(PU4e)에서 한다 | 순서 | 6.12.9절 — 이미터 layout·렌더러 binding·`attributesToPreserve`가 있어야 판정한다(UE `FNiagaraAttributeTrimmer`도 이미터 단위) | PU4d에서 스크립트 하나로 |
| PUD71 | 생성 단계의 `Particles.Initial.` 읽기는 UE와 같고, `Particles.Previous.` 중간 읽기는 그 시점 원본 읽기 값이다 | 차이 | 6.12.9절 — UE는 생성 중 `Initial.X`를 읽을 때 그 자리에서 `Initial.X = X`를 쓰지만(원본을 쓴 이력이 있으면), `Previous` 중간 읽기는 기본값 경로를 탄다. 생성·갱신 양쪽에 쓰는 모듈이 생성에서도 뜻 있는 값을 얻는다 | UE 그대로(기본값) |
| PUD72 | 수식 속성(`Initial`·`Previous`) 쓰기는 `EngineManagedWrite`이고, position 원본을 vec3로 읽는 UE 예외는 두지 않는다 | 차이 | 6.12.9절 — 엔진이 채우는 값이라 그래프 쓰기는 생성 끝 복사가 덮는다. position ↔ vec3 엄격 규칙(PUD58) | UE 그대로 |
| PUD73 | Plume 코드 출력 핀과 초기값 없는 지역 변수는 0에서 시작하고, 입력 핀 대입은 지역 사본이다 | 차이 | 6.12.9절 — HLSL `out` 매개변수·초기값 없는 지역은 대입하지 않으면 값이 정해지지 않는다(DXC 경고). `in` 매개변수는 HLSL에서도 사본이다 | 대입 전 읽기는 오류 |
| PUD74 | Plume 코드 `if`는 두 쪽 계산 + select, `for`는 상수 펼침(256회), `return`·`while`·`break`류·함수 정의·식 안 `++`·`--`·4×4 아닌 행렬은 받지 않는다 | 차이 | 6.6·6.12.9절 — 분기 없는 VM. 실행 조건 탈출은 행마다 mask가 필요하고 UE 모듈 코드에 드물다. 식에 부수 효과가 없어야 단락 평가 없음·삼항 두 쪽 계산이 HLSL 값과 같다. IR 행렬은 4×4뿐이다 | 탈출을 mask로 낮춤 |
| PUD75 | Plume 코드 맵 접근은 `<맵 핀>.<이름>` 또는 맵 핀이 있을 때 이름공간으로 시작하는 이름이고, 쓰기는 맵 출력 핀이 있어야 하며 타입 근원(그래프·속성·엔진 상수)에 있는 이름만 쓰고(코드가 새 이름을 만들지 않는다 — UE와 같다) 사슬과 `attributesWritten`에 들어가 속성을 커밋한다 | 차이 | 6.12.9절 — UE는 맵 핀 이름 낱말과 이름공간 낱말을 Context 맵으로 바꾸지만 노드 이력에는 읽기만 등록하고 이력 밖 이름은 오류다. Plume은 아는 이름의 코드 쓰기를 그래프 MapSet처럼 다룬다 | UE 그대로(쓰기 미등록) |
| PUD76 | Plume 코드 암시 변환은 HLSL 규칙이고 벡터 줄임은 Warning이며, int·float → bool은 0이 아니면 참(`cmpneq`)이다 | UE | 6.12.9절 — UE Custom HLSL은 HLSL 컴파일러 규칙(X3206 경고). 그래프 핀 변환은 UE처럼 `a > 0`(VM `i2b`·`f2b`)이라 둘이 다르다 | 줄임 오류 |
| PUD77 | 난수 값은 컴파일 결과(명령 자리)에 묶인다. 최적화 전후 bit 비교는 난수 없는 스크립트만 한다 | 차이 | 6.12.9절 — VM `random` site는 code word 자리라 합치기·접기가 앞 명령을 바꾸면 값이 바뀐다. `optimize`는 컴파일 키에 들어가고 같은 컴파일 결과의 결정성은 그대로다 | site를 IR 순번으로(7장 개정) |
| PUD78 | `Initial`·`Previous` 수식어는 `Particles.` 이름의 둘째 마디에만 둔다 | 차이 | 6.12.9절 — UE `IsInitialValue`·`IsPreviousValue`는 모든 이름공간의 가운데 아무 마디나 본다. 엔진이 채우는 값은 데이터셋 속성뿐이고 UE 편집기 수식어 자리도 둘째 마디다 | UE 그대로 |
| PUD79 | 접은 값이 VM 리터럴 한도(`PlumeVmBuilderMaxLiterals`)를 넘게 하면 명령 순서로 뒤쪽 경계 값을 접지 않고 그 사슬과 함께 계산으로 남긴다(`unfoldedValues`) | 개선 | 6.12.9절 — 접기 전에는 register이던 경계 값이 모두 서로 다른 리터럴이 되어, 최적화가 `optimize` 거짓으로는 컴파일되는 스크립트를 `ScriptTooLarge`로 만들 수 있다. 원 `Constant` bit를 먼저 세어 결과가 늘 한도 안이다. UE는 HLSL 컴파일러 몫이라 해당 없음 | 한도를 넘으면 최적화 실패(`ScriptTooLarge`) |
| PUD80 | 코드 노드 맵 읽기는 떨어진 값을 기록하지 않는다(앞선 기록은 읽는다 — PUO12) | UE와 같음 | 6.12.9절 — UE 코드는 Context 값을 읽고 사슬 기본값은 MapGet만 기록한다. 코드가 먼저 읽어 0을 기록하면 뒤 MapGet의 연결 기본값을 덮는다. 연결 기본값 이름을 코드가 먼저 읽으면 코드 값은 0인 차례 의존은 UE HLSL 내보내기 차례와 같은 한계 | 사슬별 기록(UE 사슬마다 기록 — 연결 기본값 차례 의존은 그대로라 이득 없음) |
| PUD81 | 시스템 그래프는 `PlumeSystem.graph`(편집) 하나이고 시스템 생성·갱신 출력 노드가 함께 산다 | UE와 같음 | 6.12.11절 — UE 시스템 스크립트 둘은 `UNiagaraScriptSource` 하나를 함께 쓴다. 이미터 버전 데이터의 `graph`와 같은 꼴 | 단계 스크립트마다 그래프 — 이미터 노드를 두 번 관리 |
| PUD82 | 이미터 단계는 시스템 그래프의 `Plume.EmitterRef`가 펼치고(UE `UNiagaraNodeEmitter`), 활성 이미터마다 단계당 정확히 하나여야 한다(없으면 `EmitterRefMissing`) | 개선 | 6.12.11절 — UE는 노드가 없으면 그 이미터의 이미터 단계를 조용히 뺀다(편집기 `RebuildEmitterNodes`가 늘 맞추므로). 낡은 그래프를 오류로 알린다 | 컴파일러가 노드 없이 slot 순서로 펼침 — 시스템 그래프 화면·사슬 위치(UE: 출력 노드 바로 앞)가 그래프와 어긋남 |
| PUD83 | 근원이 없는 uniform(엔진·인스턴스·User·즉시 상수 어디에도 없음)은 0이고 `ParameterNotProvided` Warning이다 | 개선 | 6.12.11절 — UE는 매개변수 저장소 기본값 0으로 조용히 돈다. 조용한 대체 금지 | 오류 — UE에서 열리는 자산이 Plume에서 막힘 |
| PUD84 | 보간 생성 스크립트(`ParticleSpawnInterpolated`) 컴파일은 PU5에서 실행과 함께 한다. 그 전에는 `Interpolation` 이미터가 `UnsupportedFeature`다 | 순서 | 6.12.11절 — 보간 값(`SpawnInterpolation`·생성 시각 dt)은 런타임 생성 정보(8.5절)와 한 쌍이다 | PU4e에서 컴파일만 — 값 정의 없이 IR만 정하면 PU5에서 다시 고침 |
| PUD85 | 컴파일 메시지에는 고침이 없고 고침은 스택 검사가 낸다 | UE와 같음 | 6.9·6.12.11절 — UE `FNiagaraCompileEvent`에는 fix가 없고 fix는 스택 issue에 있다 | 컴파일러가 고침 명령까지 — 컴파일러가 스택 구조(모듈 순서 규칙)를 알아야 함 |
| PUD86 | `InvalidWriteNamespace`는 Warning이고 그 쓰기를 버린다(시스템·이미터 단계). 입자 단계의 별칭 전 `System.`·`Emitter.` 쓰기는 `ExternalConstantWrite` 오류다 | UE와 같음 | 6.12.4·6.12.11절 — UE `IsWriteAllowedForNamespace` 실패의 기본 수준(`UNiagaraSettings::InvalidNamespaceWriteSeverity`)은 Warning이고 쓰기를 건너뛴다. 입자 스크립트는 그보다 먼저 `IsExternalConstantNamespace`가 Error를 낸다 | 오류(PU4b 초안 — UE에서 열리는 자산이 Plume에서 막힘), 수준 설정(프로젝트 설정 하나 늘리는 이득이 없음 — 필요하면 뒤에 더함) |
| PUD87 | 시스템·이미터 단계의 `DataInstance.` 읽기는 받고(`DataInstance.Alive`는 참), 쓰기는 `InvalidWriteNamespace` Warning이다 | 차이 | 6.12.11절 — UE는 읽기·쓰기를 모두 받지만 시스템 스크립트 인스턴스에는 남김 mask가 없어 쓴 값이 아무 일도 하지 않는다. 조용히 버려지는 쓰기를 알린다 | 읽기도 오류(UE에서 열리는 자산이 막힘), 쓰기를 인스턴스 종료로(인스턴스 수명은 실행 상태가 정한다 — 8.4절) |
| PUD88 | 속성 다듬기는 IR 의존으로 하며 코드 노드(Custom HLSL)도 실제 의존만 남긴다. 시작은 효과가 있는 외부 호출뿐이다 | 개선 | 6.12.11절 — UE 공격 모드는 Custom HLSL이 읽는 이름을 모두 남기고 데이터 interface 호출을 모두 뿌리로 본다. Plume은 코드 노드를 IR로 낮추고 외부 함수 표에 효과 표지가 있다. 남은 속성 값은 같다 | UE처럼 코드 노드 읽기·외부 호출 전부를 남김 — 쓰지 않는 속성이 메모리를 먹음 |
| PUD89 | 이미터 이름은 식별자 꼴(ASCII 영문자·숫자·`_`, 첫 글자는 숫자 아님)이고 컴파일러가 검사한다(`InvalidEmitterName`) | 개선 | 6.12.11절 — UE는 편집기가 고유 이름을 만들 때 기호로 쓸 수 있게 고친다. Plume은 자산을 직접 고친 경우도 잡는다 | 검사 없음(이름이 매개변수 이름 마디가 되어 깨진 이름이 생김) |
| PUD90 | 인스턴스 layout에 `<이미터>.ExecutionState`가 없는 활성 이미터는 `Disabled`로 보고 `EmitterStateNotWritten` Warning을 낸다 | 개선 | 6.12.11절 — UE `GetSafe(…, Disabled)`도 돌지 않지만 조용하다 | `Active`로 봄(UE와 결과가 달라짐), 오류(Emitter State 모듈 없이 실험하는 그래프가 막힘) |
| PUD91 | 같은 역할 출력 노드가 둘 이상이면 첫 노드를 쓰고 뒤 노드마다 `DuplicateOutputNode` Warning이다 | 개선 | 6.12.11절 — UE `FindOutputNode`는 첫 노드를 쓰고 조용하다 | 오류(UE에서 열리는 자산이 막힘) |
| PUD92 | 컴파일 상수(`Emitter.LocalSpace`·`Determinism`·`InterpolatedSpawn`·`OverrideGlobalSpawnCountScale`·`SimulationTarget`, `Script.Usage`·`Script.Context`, `Function.DebugState`, 로컬 공간 `Engine.Emitter.SimulationPosition`)는 UE 값표대로 번역 때 정하고 `switchConstant` static 분기(UE `IsSetByCompiler`)도 이 값으로 고른다 | UE와 같음 | 6.12.11절 — UE `GetLiteralConstantVariable`·`FCompileConstantResolver`. 시스템 단계 `Emitter.SimulationTarget`이 0인 것도 UE와 같다 | uniform(static 분기를 못 고르고 UE 모듈이 다른 쪽을 탐) |
| PUD93 | 즉시 상수 값은 컴파일 결과 형식 안에서 제자리로 덮어쓴다(`ApplyPlumeLiveConstantValues`) — 캐시 적중 뒤에도 입힌다 | UE와 같음 | 6.12.11절 — UE는 `RapidIterationParameters`를 컴파일 결과와 따로 적용한다. 값이 키에 없어 값만 바뀌면 재컴파일하지 않는다(5.4절) | 값을 키에 넣음(값을 끌 때마다 재컴파일), 값을 형식 밖에 둠(쿠킹 결과가 둘로 나뉨) |
| PUD94 | 엔진 Plume 스크립트(모듈·함수·동적 입력)는 텍스트 원본 `.rplumescript`(`Engine/SourceArt/Plume/`)에서 가져온 패키지(`/Engine/Plume/`)를 커밋하고 고정 id(`Plume/PlumeEngineScriptIds.h`)로 가리킨다 | Rocks 방식 | 6.12.13절 — 머티리얼 EC4b와 같음. UE는 바이너리 `.uasset`만 둔다 | 코드로 그래프 만들기(편집기에서 열어 고칠 원본 없음), 패키지만 커밋(리뷰·병합 불가) |
| PUD95 | 생성 정보 타입 `PlumeSpawnInfo` 등록을 PU5에서 PU4f5로 앞당긴다 | 순서 조정 | 6.12.13절 — Spawn Rate·Spawn Burst golden이 `spawnInfos` 결합과 값을 확인해야 함. 필드는 8.5절 그대로(UE `FNiagaraSpawnInfo`) | PU5까지 미룸(생성 모듈 golden이 결합을 못 봄) |
| PUD96 | 시스템 합성에서 갱신 단계만 읽는 입자 속성은 오류가 아니라 속성이 되고 입자 생성이 기본값(UE `HandleReadUnknownMissingDefault` 순회 — 연결된 외부 상수 읽기·지역 MapGet 기본값 핀 따라감·핀 저장 값 → 속성 기본값 표 → 0)을 쓴다. 갱신이 먼저 읽고 나중에 쓰는 속성도 그 읽기 기본값을 쓴다. 단일 스크립트 컴파일은 `AttributeNotWritten`을 유지한다 | UE와 같음 | 6.12.13절 — UE 번역기는 읽은 데이터셋 변수를 모두 속성으로 모으고 `BuildMissingDefaults`로 생성 끝에서 채운다. 변수 기본값 모드·binding 메타데이터는 아직 없다(Custom 길만) | 오류 유지(Initialize Particle 없이 힘 모듈만 둔 UE 이미터가 Rocks에서 막힘) |
| PUD97 | 엔진 스크립트는 UE와 같은 인터페이스·동작을 Rocks 그래프로 짓는다 — 구조(모드·묶음·호출·맵)는 노드, 긴 산술은 코드 노드, UE 자산·기계 변환 그래프는 넣지 않음 | UE 그래프 변환기(Epic 콘텐츠를 옮김), 전부 코드 노드(static 분기·호출이 편집기에서 안 보임) | 6.12.15절 |
| PUD98 | UE 콘텐츠 enum은 Plume 엔진 타입(`PlumeLibraryEnums`)으로 코드에 등록 — 값은 UE 차례, 이름 PascalCase, 표시 문자열은 PU16 | enum 자산 타입(PUO15 — 사용자 enum 자산과 함께) | 6.12.15절 |
| PUD99 | 엔진 함수는 UE 노출 버전의 인터페이스·동작을 따르고 Rocks 모듈은 노출 버전 핀으로 부른다(옛 버전 호출은 식이 같음을 판독으로 확인하고, 핀 이름·타입·쓰지 않는 입력·엔진 값 읽기 방식의 차이는 그 단계 절에 모두 적는다 — `TransformPosition` 1.0 vec3 ↔ 2.0 position) | 옛 버전 판도 원본에 둠(여러 버전 원본은 PU16) | 6.12.15절 |
| PUD100 | `Plume.Call`은 입력과 출력이 같은 이름일 수 있다 — 출력 핀 키를 `<이름>#Out`으로(규칙은 공개 `PlumeCallOutputPinKey` 하나), 표시 이름과 짝 짓기는 목록 이름, 호출 새로 고침은 간선을 (방향, 목록 이름)으로 옮김 | NodeGraph 핀 키를 방향별로 나눔(노드 안 키 유일이 문서·편집기 불변식이라 영향이 넓다), 같은 이름 거부(UE 함수 TransformPosition 2.0을 못 부름) | 6.11.3절 핀 세부 |
| PUD101 | `TransformStack_Rotation`은 맵 쓰기 묶음 대신 출력마다 `Rotation Mode` StaticSwitch로 값을 고른다(맵이 함수 밖으로 나가지 않아 값이 같다) | UE처럼 `Local.Module` 맵 묶음 | 6.12.15절 |
| PUD102 | `MatrixToQuaternion`은 UE VM 판 `FastMatrixToQuaternion` 식(같은 값 대각은 앞 index 가지), GPU 판도 같은 규칙 | UE GPU HLSL 판 식 | 6.12.15절 |
| PUD103 | 노출된 함수 매개변수라도 이름이 엔진 상수 표·흔한 입자 속성 표(UE `GetCommonParticleAttributes`)에 있으면 호출 핀을 보지 않고(UE `GetKnownConstant`) Rocks `Plume.Input` 읽기 규칙으로 읽는다. 판정은 byte 비교다(Rocks 매개변수 이름 규칙). UE와 다른 점: `DataInstance.Alive`는 남김 mask(UE `Emitter.` uniform), `Particles.*`는 사슬 쓰기를 보지 않는 속성 읽기(UE는 HLSL 방출 차례의 맵 값), 대소문자가 다른 철자는 아는 이름이 아님 | 그런 이름을 컴파일 오류로 막음(UE 자산과 다르게 동작) | 6.12.11절 |
| PUD104 | sin·cos가 든 시험 기대값은 같은 시스템 probe 연산으로 VM bit를 얻어 계산(bit 비교) | 절대 오차 4e−6, PlumeVm 스칼라 sin·cos 공개 | 6.12.15절 |
| PUD105 | 스크립트 변수 기본값 모드를 버전 `variables`(원본 `version.variables` — 원본이 전부 정함)에 두고 컴파일 부분을 PU4f2c에서 앞당김: Value·Binding은 UE와 같고(푸는 틀·표·안쪽 읽기는 UE 함수 호출 입구 규칙 — 24.39절), FailIfPreviouslyNotSet은 UE에서 진단이 없는 경우만(앞선 쓰기는 보이는 핀 기록만), 나머지와 Custom은 `UnsupportedFeature`(PU17) | PU17까지 Binding을 Value로(조용한 값 차이) | 6.12.16절 |
| PUD106 | 엔진 모듈 `moduleDependencies`는 UE `RequiredDependencies`를 그대로 옮김(Gravity Force에 빠진 `SolveForcesAndVelocity` 더함) | 의존은 스택 편집기 단계에서 | 6.12.16절 |
| PUD107 | Custom 기본값 모드: MapGet 기본값 핀은 schema가 늘 연결을 받고 모드가 Custom이 아닌 연결은 컴파일러가 `DefaultPinLinkNotCustom`으로 막음. 호출 입구는 그 호출에서 처음 등록되고 앞 쓰기 없이 읽히는 비static 변수를 UE 히스토리 등록 차례·첫 접촉 기본값 핀으로 평가(seed 번호·기본값 핀 UE와 같음), `Begin Defaults`는 기본값을 푸는 자리의 맵, 쓰이지 않는 연결은 `DefaultPinLinkIgnored` 경고, `Engine.` 기본값 핀은 schema가 막음, 편집기(PU17)가 연결할 때 모드를 Custom으로 바꿈 | 첫 읽기 자리 평가(몸체 난수가 먼저면 번호가 UE와 다름), Value 모드 연결도 컴파일(컴파일러가 원본 모드를 몰래 바꾸는 것 — UE는 그래프 검사가 Custom으로 바꿈) | 6.12.17절 PU4f2d1 |
| PUD108 | 생성 단계 속성 이름의 Binding·연결된 Custom은 비속성 변수와 같은 입구 규칙으로 풀고 그 값이 속성의 생성 값 (UE 입구 처리). 갱신 단계·FailIfPreviouslyNotSet 속성은 PUO17 | 규칙 5대로 막음(Initialize Particle의 `RibbonUVDistance`를 못 만듦) | 6.12.17절 PU4f2d1 |
