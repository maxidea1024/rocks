# 24. 개정 기록

| 개정 | 날짜 | 내용 |
|---|---|---|
| 0 | 2026-12-14 | 첫 초안. UE 5.8.4 Niagara 조사(2장), 런타임(3–14장)·편집기(15–19장)·단계 PU0–PU24·결정 PUD1–PUD40·요청 PUR1–PUR12·열린 항목 PUO1–PUO8 |
| 1 | 2026-12-14 | 리뷰 반영(24.1절). 25장(콘텐츠 전수 목록) 추가, 11.9절(프로젝트 설정)·16.13절(편집 API) 추가, 결정 PUD41–PUD44·요청 PUR13–PUR15·열린 항목 PUO9 추가 |
| 2 | 2026-12-14 | PU0 요청 알림 결과(23.1절 상태 테이블 — PUR1·PUR2·PUR6·PUR7·PUR14 닫힘), 머티리얼 회신 반영(10.8절 쿠킹 태그·편집기 진단). PU1 세부: 7.9–7.15절(모듈·부호화·검증기·연산 의미 테이블·수치 핵·실행·NaN), SIMD 기준 SSE2(PUD12), 영속 ID 결정성 확대(PUD42), 결정 PUD45–PUD48, PUO2·PUO7 닫힘, 22.2절 VM 시험 |
| 3 | 2026-12-14 | PU1 구현에 맞춘 정정: 7.5절 외부 함수 맥락 API(`ErrorCode` 반환·`Random01` stream), 7.9절 헤더 이름·의존(`Task` 비공개)·kernel 본문 헤더 구성, 7.11절 규칙 6(dataSet마다 `update_id`·`acquire_id` 한 번)·규칙 7(scope 깊이 ≤ 32), 7.12절 `asin` 식(`atan2` — 0 근처 자리 상실), 7.13절 반올림 공통 식·π/4 다섯 조각 축소·역삼각 낮은 조각·측정 ulp 테이블(`asin` 3, `pow` 2 + \|b · log2 a\|), 7.14절 `ExecutePlumeVm`·바인딩 검사 목록·ID 후처리 검사(공유 ID 테이블 거부). 23.3절 ulp 항목 닫음. PU1 구현 리뷰 반영(24.2절) |
| 4 | 2026-12-14 | PU2 세부 5.8절(`Plume` 모듈 의존, 타입 등록 테이블·값 표현·사용자 enum·struct 등록 규칙, 매개변수 저장소 API·결합·마커·position 원값, 데이터셋 layout·버퍼 크기 정책·셋 순환·ID 테이블 성장, 할당 모드 테이블·추정, PU2 시험). 5.6절 stride를 32 byte 정렬·끝 여백 없음으로 정정(PlumeVm은 register로 복사), 할당 모드 셋(UE `ManualEstimate` 포함)·상한 `PlumeMaxCpuParticlesPerEmitter` = 1,000,000 확정, 추정 기록 밀어내기를 결정적으로(UE 무작위). PU2 구현 리뷰 반영(24.3절): 버퍼 참조 수 소유, 셋 호출 순서 계약, FixedCount는 UE대로 preAllocationCount, `overLimit`, struct position 성분 취급 |
| 5 | 2026-12-15 | PU3a 자산 클래스 세부 4.11절(미룬 필드 테이블, 공용 struct·enum, 클래스 테이블, 컴파일 결과 형식 틀 `PLMC`, 시험). UE 기본값 정정: 확장성 `cullReaction` 기본 `KillAndClear`(UE `DeactivateImmediate`), 기록 속성 기본 `All`(13.1절). 형식 버전 불일치는 `Unsupported`. 매개변수 저장 함수에 이름 pool 인자, 사람이 읽는 문구 필드는 `Text`. PUD49(버전 데이터는 하위 객체). PU3a 구현 리뷰 반영(24.4절): UE 편집 전용 필드를 편집 데이터로, `gpuAlwaysRunUpdate` 뺌, `significance` 기본 `None`, 모듈 사용 bit 기본, 모듈 의존 `requiredVersion`·`evaluateUsageMask`, 채널·자산 버전 필드, 형식 예약 칸·크기 0 구역 검사, 매개변수 읽기의 결합 저장소 거부·bool·enum 값 검사 |
| 6 | 2026-12-15 | PU3b `PlumeSchema` 세부 6.11절(핀 타입 테이블·연결 판정·노드 종류 20개와 속성·연산 테이블 100개·기본 노드·시험). PUD50·PUD51. PU3b 구현 리뷰 반영(24.5절): 저장 타입 이름 hook(NodeGraph 개정 32), 출력 쪽 객체 타입 변환 허용, 분기 노드 핀 순서(경우 → 선택자 → 출력), 입력 노드 `Default` 핀, 목록 맵 핀 `Hidden`, 연산 테이블 compactName·행렬 기본값, 사유 `CycleCheckFailed`, PUD52 |
| 7 | 2026-12-15 | PU4 컴파일러 세부 단계 테이블 6.12절(PU4a–PU4f), PU4a IR·VM 백엔드 세부 6.12.1–6.12.3절, PUD53(스칼라 typed SSA IR, VM 연산 의미 테이블 재사용). PU4a 구현 리뷰 반영(24.6절): 조립기 선언 검사(이름 UTF-8·길이, flags, uniform 수 — 검증기가 거부할 IR을 조립기에서), 백엔드 형식 상한(상수 slot·code word) Error 로그, 상수 테이블 할당 실패 전파, IR 글 이름 escape·NaN bit, IR 글 꼴 전부, 찾기 hash 색인, 7.9절 VM 조립기 칸 상한 공개 상수 |
| 8 | 2026-12-15 | PU4b1 그래프 앞단 틀 6.12.4절 정정: 이름 pool은 `registry.Names()`(요청 `names` 뺌), 엔진 상수 51개(UE `SystemParameters` 실제 수), 두 번 번역(쓰는 속성 모으기 → 결과), 근원 확인 뒤 낮추기(고르지 않은 분기 근원은 낮추지 않음), uniform 이름은 문자열, bool 속성 열 `InputBool`, 핀 타입 바꿈 규칙, 메시지 code 24개, 고정 핀 이름 공개 헤더 `PlumePinNames.h`, `NodePropertyReader::ReadBytes`, MapGet 기본값 핀 대응, `Convert` 성분 이름(PUD55), `AutoConvert` 타입 근원, 연산 `genericNumeric` 해석(`UnresolvedNumeric`·`Add`·`Subtract` custom 출력 타입·스칼라 확장), 6.12.6절 시험 목록(IR 글 golden으로 바꿈). PU4b1 구현 리뷰 반영(24.7절): `Select`는 첫 경우가 기본이고 `Select`·`If`는 모든 경우를 낮춤, 핀 타입 바꿈은 schema `Assignable`(PUD58, `IncompatiblePinType`), 메시지 수준은 code가 정함(PUD57 — 위치 검사·StaticSwitch 범위 밖은 Warning, `ScriptTooLarge`), StaticSwitch clamp와 enum 값 찾기(PUD56), enum 숨김 마커(5.8.1절), `Scalar` 규칙, static 연산 접기, 분기 `genericNumeric` 해석, 출력 노드 역할 검사, 메시지 code 29개 |
| 9 | 2026-12-15 | PU4b2 연산 낮추기 6.12.5절: 공통 순서(수치 제한·위치 검사·출력 타입·static 접기·계산 꼴·성분 맞춤·더한 입력 접기), 위치 규칙 테이블(PUD59, 연산 테이블 `positionRule`), 연산 100개 낮추기 테이블, seed 난수 호출 번호(PUD60)·해시 전개, 행렬 성분 번호, 메시지 code 37개. PU4b2 구현 리뷰 반영(24.8절): `FModFast` 정수 판(UE `Modulo(int)`), static bool 0·1 정규화, 낮추기 항목의 static 접기 칸(`PlumeOpFold`) |
| 10 | 2026-12-15 | PU4c 호출과 즉시 상수 6.12.7절: PU4c1(호출 인라인·틀·이름 별칭·override 읽기·static 전파·호출 오류)과 PU4c2(즉시 상수 uniform과 굽기·`Plume.Assignment`·번역기 상수·기본값 틀)로 나눔, 요청 `scripts`·`emitterName`·`rapidIteration`·`rapidIterationValues`, `Plume.Call`·`Plume.Assignment` 속성 `name`, 메시지 code 43개, PUD61–PUD66, PUO10. 설계 리뷰 반영(24.9절): 호출 입력 대응(UE stale·required·optional — PUD65), `RapidIterationParameter`는 단계 틀만, 기본값 핀 연결·`Begin Defaults`는 PUO10, 떨어진 값 기록(PUD62), 깊이 ≤ 1, 빈 이미터 이름 꼴, 굽기 대체(이름·타입), uniform `defaultValue`, position 값 byte, `PlumeAssignmentDefault`, 이름 검사, 노드 상태 상한, 캐시 키, 시험 목록 |
| 11 | 2026-12-15 | PU4d 세부 6.12.9·6.12.10절(6.12 세부 절은 장 폴더 파일로 나눔): PU4d1 IR 최적화(조립기 공통식, VM 한 행 실행 상수 접기, 상수 조건 select, 요청 `optimize`), PU4d2 `Particles.Initial.`·`Particles.Previous.`(이름·읽기·커밋), PU4d3 Plume 코드 구문(`PlumeCodeParse.h`), PU4d4 Plume 코드 의미·낮추기(맵 접근·HLSL 변환·내장 함수 테이블·`if`·`for` 펼침·식 꼴), 메시지 위치 칸·code 59개, 속성 다듬기는 PU4e로, 합친 연산은 성능 측정 단계로. 설계 리뷰 반영(24.12절 — 삼각 함수 라디안 판, HLSL bool 변환, 정수 `%`, 난수 자리, 별칭 바퀴, 식 꼴 `expression` 마커, 맵 타입 근원·swizzle 가르기, 난수·해시 내장). PUD68–PUD78 |
| 12 | 2026-12-15 | PU4e 합성·결과 형식·캐시·메시지 설계 6.12.11·6.12.12절(PU4e1 시스템·이미터 단계 번역, PU4e2 시스템 합성, PU4e3 형식 구역 내용, PU4e4 키·캐시, PU4e5 메시지 위치·`Text`). PUD81–PUD85, 4.11.3절 필드 `PlumeSystem.graph`·`graphLayout`·`PlumeScript.liveConstants`, 6.9절 고침은 스택 검사로 |
| 13 | 2026-12-15 | PU4e 설계 리뷰 반영(24.22절): 즉시 상수 값 덮어쓰기(캐시 뒤), 컴파일 상수 값 테이블, 이미터 경계 가리기, 쓰기 이름공간 Warning, UE 별칭 차례, 영속 ID 꺼짐 읽기 오류, 형식 읽기 검사 보강·엔진 근원 이름, 키에 타입 정의·환경 테이블, 이미터 제어 결합·User 타입 검사. PUD86–PUD93 |
| 14 | 2026-12-16 | PU4e2d 자산 → 요청 결정(06.12.11절), PU4e3 구현 결정(런타임 타입을 Plume으로, `PlumeCompiledSystemData`, 이름 테이블·읽기 검사 더함, `ParticleLayouts` 이미터 수), PU4e2 구현 리뷰 반영(24.24절 — 쿠킹 선택 실효 값을 UE와 같게, 스펙 문장 맞춤, 출력 노드 property 손상 `CorruptData`). 24장 리뷰 기록을 절 파일로 나눔 |
| 15 | 2026-12-16 | PU4e3 구현 리뷰 반영(24.25절 — 근원 타입·slot 끝·실행 상태 열 타입·이미터 값 엔진 이름 읽기 검사, 정규 꼴, 쓰기 뒤 읽기 확인, 엔진 타입 등록), PU4e2 리뷰 반영 2(버린 속성 타입을 코드 맵 근원에), PU4e4 구현 결정(키 byte 차례·타입 모으기·나눔 PU4e4a·b) |
| 16 | 2026-12-16 | PU4e4a 키 구현(시험 목록 맞춤), PU4e4b 구현 결정(06.12.11절 — 캐시 원소는 값 없이 컴파일, 값 메시지는 `ApplyPlumeLiveConstantValues`가 `messages`에, `PlumeCachedCompile` 칸, 손상 원소·키 실패 처리, 메모리 캐시 LRU, 메시지 byte 꼴), 키 타입 모으기 정정(rapidIteration이면 값의 타입도 키에 없음) |
| 17 | 2026-12-16 | PU4e4 구현 리뷰 반영(24.26절 — 같은 이름 입력 `DuplicateParameter`, 이름 글 실패 `InvalidArgument`, 적중 원소 형식 전체 읽기, 키 헤더에 메시지 판, 입히기 이름 겹침 검사, 새 결과 손상은 Error, pin 글은 검사 뒤), PU4e5 구현 결정(06.12.11절 — 메시지 위치·메시지 byte 판 2·`Text`) |
| 18 | 2026-12-16 | PU4e5a 메시지 위치 구현(`emitter`·`role`·`callPath`, 결합 메시지는 같은 code·subject 한 번, 메시지 byte 판 2·`PlumeCompilerVersion` 2), 시험 목록 맞춤 |
| 19 | 2026-12-16 | PU4e5b 메시지 문구 구현(code마다 `Loc("Plume.Compile.<code>")`, `FormatPlumeCompileMessage`, Localization 공개 의존, text-sync) — PU4e5 끝 |
| 20 | 2026-12-16 | PU4e5 구현 리뷰 반영(24.27절 — 결합 메시지는 자리마다(`ParameterNotProvided`만 subject당 하나), 이미터 이름 메시지의 emitter, 틀 못 찾음 Warning, 즉시 상수 근원 없음 `CorruptData`, 캐시 적중 형식 한 번 읽기, 같은 이름 검사 이름 글 실패 오류, 스펙 낡은 문장) |
| 21 | 2026-12-16 | PU4f 설계(6.12.13·6.12.14절): 세부 PU4f1–PU4f5, 원본 형식 `.rplumescript`·가져오기 `plume_script_source`(PlumeCook), 자리 `Engine/SourceArt/Plume`·`/Engine/Plume`(UE NICT 경로)·고정 id, golden 틀 `PlumeModuleBench`, 첫 모듈 Gravity Force(`Transient.PhysicsForce`), 근거 모으기(로컬 L 자산 평문 — PUO1), PUD94·PUD95 |
| 22 | 2026-12-16 | PU4f 설계 리뷰 반영(24.28절): PU4f1을 a(형식·가져오기)·b(갱신만 읽는 속성 — PUD96, UE `BuildMissingDefaults`, `AttributeDefaultNotConstant`·PUO13)·c(fixture·id 테이블·golden 틀·Gravity)로 나눔, 입자 생성 묶음을 힘·적분 앞으로(PU4f2·PU4f3 바꿈), PU4f5에 `spawnInfo` 열 검사·판 올림·`NiagaraClearEachFrame`, Text 칸 Localized(결정적 id), 쓸 수 없는 칸 `version.id`, 정규 순서 저장, 역할 검사(라이브러리 역할·출력 노드 하나), 버전 교체 규칙, 무작위 v4 Guid·고유 검사, 고정 id 테이블 배열, 엔진 자산 검사(기록 해시·임포터 판·패키지 그래프), 호출 대상 검사·PUO14, golden float 차례·형식 경유 실행, 공용 fixture `PlumeTestFixtures` |
| 23 | 2026-12-16 | PU4f1a 구현에 맞춘 정정(6.12.13·6.12.14절): 종류 검사(모르는 노드 종류는 가져오기가 막음 — 공통 불변식은 미해석 노드를 허용), Plume.Output은 끄기가 없어 꺼진 출력 노드는 GI13, 등록 시험은 `RegisterPlumeScriptSourceImporter`(제품 묶음은 PU4f1c 실제 가져오기가 확인) |
| 24 | 2026-12-16 | PU4f1a 구현 리뷰 반영(24.29절): 에셋 타입 세션 목록에 `PlumeSchema`(의존 폐포에 `Plume`, ProductAssetHooks가 링크 — 빠지면 모든 asset-import 실패, `Plume`만이면 원본 그래프 record 미등록), `version` 칸 전체 대입 막음, 버전 교체 차례(그래프 먼저 검사·새 버전 `Version_<id>`·옛 버전은 성공 뒤에 지움·Outer 확인), 안쪽 Text(`moduleDependencies[i].description`) Localized, 빈 문자열은 빈 Text, 원본 밖 실패 로그, 시험 보강 |
| 25 | 2026-12-16 | PU4f1b 구현 결정(6.12.13절): `PlumeMissingAttribute`(이름·타입·저장 값 byte — 비면 읽기 규칙 5), 갱신 읽기의 일반 속성 읽기 길만(수식 읽기는 밖), 저장 값 마커로 연결 값과 가름, 최종 컴파일은 미루지 않음, Warning은 합성이 모으기 결과에서 옮김, 커밋 원소 타입·크기 오류 |
| 26 | 2026-12-16 | PU4f1b 구현 리뷰 반영(24.30절): 갱신만 읽는 속성 기본값을 UE `HandleReadUnknownMissingDefault` 순회로(연결된 MapGet 이름 `bindings` — 외부 상수에서 멈추고 지역은 기본값 핀으로 재귀, 그 밖엔 핀 자신의 저장 값), `AttributeDefaultNotConstant` 없앰(PUO13 닫음), 갱신이 먼저 읽고 나중에 쓰는 속성도 기본값을 남김, 저장 값은 핀 타입이 읽기 타입과 같을 때만. PU4f1a 리뷰 낮음 넷: `role` 칸은 임포터가 읽고 `properties` 대입은 모든 검사 뒤 게시, 확정 뒤 옛 버전 지우기 실패는 경고와 성공, 버전 객체 이름 겹침은 `_N`, 의존 설명 Text 키는 의존 이름 |
| 29 | 2026-12-16 | PU4f1c를 c1(fixture·고정 id 테이블·golden 틀·Gravity Force·엔진 원본 검사)과 c2(엔진 패키지 검사)로 나눔. 실행 도움 `VmRun`·`DataRun`·`DataRunFill`·`VmRunCarry`, 틀 해석기의 버전 규칙, Gravity Force 원본 그래프·버전 칸, golden 질량을 `(ExecIndex + 1) × 0.5`로, 즉시 상수·생성 단계 호출 이름(6.12.13·6.12.14절) |
| 30 | 2026-12-16 | PU4f1c1 구현 리뷰 반영(24.31절): fixture 안 시험 대상 판정은 `Expect`(꽂힌 실패 보고 함수 — 시험 실행 파일이 TestSupport 실패 기록을 꽂음, 준비 실패만 `Need` Fatal), `DataRunFill` 근원 종류·크기 판정, `SourceArt/Plume` 원본 목록 = 테이블(양방향), Gravity 호출별 즉시 상수 시험 |
| 31 | 2026-12-16 | PU4f1c2 엔진 패키지 검사(6.12.13절 자리와 고정 id): `Content/Plume` 패키지 목록 = 테이블, 에디터 종류·지금 엔진 버전으로 열어 에셋 id·가져오기 기록(소유·임포터 이름·판·원본 role·root·경로·크기·해시)·노출 버전·그래프 정규 dump 비교. PU4f1c1 반영분 리뷰 반영(24.31절): golden 틀 판정 CHECK, Core 목록 함수, `DataRunSourceFits` |
| 32 | 2026-12-16 | PU4f1c2 리뷰 반영(24.32절): 패키지 타입 판 = 지금 판·커스텀 버전 없음, 스크립트·노출 버전 칸 전부 비교와 칸 수 대조, 재귀 목록 폴더 수 상한 4096(6.12.13·6.12.14절) |
| 33 | 2026-12-16 | PU4f1c2 재리뷰 반영(24.32절): 타입 판 어긋남 실패 메시지(타입·판·명령), 칸 수 대조 별도 시험, 다른 모듈 판 올림도 다시 만들기 조건(6.12.13절) |
| 34 | 2026-12-16 | PU4f2 설계(6.12.15절): 근거 등급 G(GitDependencies 콘텐츠를 받아 그래프 읽기 — PUO1 해결 방법, 19.1절), 작성 꼴 PUD97, 라이브러리 enum PUD98(30종 테이블), 세부 PU4f2a–f, PU4f2a 무작위 함수 다섯의 입력·난수 뜻·시험, Gravity `Coordinate Space` 누락 확인(PU4f2b), PUO15 |
| 35 | 2026-12-16 | PU4f2 설계 리뷰 반영(24.33절): UnitVector 호출별 static 전파(실제 Fixed = Override ∧ Fixed, 생성 단계 SpawnOnly), 전파 목록 핀만 연결 규칙, 결정성 시험 보강(seed 자리·CallID 절대값), 함수별 정렬, Bool 의도 차이, mask는 함수 호출을 거르지 않음, 미룬 분기 `UnsupportedFeature`. PU4f2a 라이브러리 enum 30종 등록·등록 테이블이 엔진 타입을 처음 찾을 때 등록 |
| 36 | 2026-12-16 | PU4f2a 무작위 함수 다섯 구현(`Functions/V2/CalculateRandom*` 원본·패키지·고정 id): 호출 일반 수치 핀 규칙(6.12.7절 — 구체 호출 핀·`UnresolvedNumeric`·`CallInterfaceMismatch`), 외부 상수 Input 별칭(6.12.4절 — 이미터 틀 `Emitter.X`), 결과 형식 읽기의 `Emitter.` 엔진 이름(6.12.11절), 입력 메타데이터(고급·설명·EditorSortPriority)는 PUO10과 함께, 시험 묶음·VM 실행 seed(6.12.15절) |
| 37 | 2026-12-16 | PU4f2a 구현 리뷰 반영(24.34절): `Plume.Op` `pinTypes`(6.11.3절 — 일반 수치 테이블 핀을 구체 수치 타입으로 고정, UE 저장 핀 타입)와 고정 핀 읽기·수치 제한(6.12.5절), 호출 출력 구체 타입 불일치는 `InternalError`(6.12.7절), Integer 폭을 UE 그래프대로, 결과 형식 읽기 문구, 일반 수치 int 범위를 경로별로, 전파·호출 순서·이미터 둘 시험(6.12.15절). PU4f2b를 PU4f2b1(공간 함수 다섯·Gravity Coordinate Space)·PU4f2b2(회전)로 나누고 PU4f2b1 상세, PUD99(엔진 함수는 UE 노출 버전 인터페이스) |
| 38 | 2026-12-16 | PU4f2b1 구현(`Functions/Localspace/TransformBase`·`SimulationPosition`·`TransformVector`·`TransformPosition`, `Functions/DirectionAndLengthSafe` 원본·패키지·고정 id, Gravity Force `Coordinate Space`)과 리뷰 반영(24.35절): 외부 상수 Input은 어느 틀이든 컴파일 상수를 먼저 봄(6.12.11절 — 함수 안 `Emitter.LocalSpace`), TransformBase 원값 조건을 같은 공간 셋으로, PUD99 차이 목록, `Plume.Call` 같은 이름 입력·출력(6.11.3절 핀 세부 — 출력 키 `<이름>#Out`, 짝은 목록 이름, PUD100), 시험 보강(연산 고정 핀은 Mul, 결정적 int는 Max가 나옴) |
| 39 | 2026-12-16 | PU4f2b1 구현 리뷰 반영(24.36절): 호출 출력 키 규칙을 공개 `PlumeCallOutputPinKey` 하나로, 호출 새로 고침은 간선을 (방향, 목록 이름)으로 옮긴다는 불변식(6.11.3절 핀 세부·PUD100), 호출 출력 짝 실패 subject는 목록 이름, 컴파일 상수는 어느 틀이든 Parameter·SystemConstant Input에 먼저(노출 함수 매개변수도 — UE `GetParameter`, 6.12.11절), DLS 기본 문턱 경계 시험. PU4f2b2 상세(6.12.15절 — 회전 함수 아홉(`MatrixToQuaternion` 더함)·`TransformStack_Rotation` 테이블과 식, `FindQuatBetween` 1.0은 DLS 호출로, PUD101 값 StaticSwitch, PUD102 VM 판 `FastMatrixToQuaternion`) |
| 40 | 2026-12-16 | PU4f2b2 구현(`Functions/Rotation/` 회전 함수 아홉·`TransformStack/TransformStack_Rotation` 원본·패키지·고정 id)과 설계 리뷰 반영(24.37절): 흔한 입자 속성 테이블(`PlumeCommonAttributes` — UE `GetCommonParticleAttributes` 38개), 노출 함수 매개변수가 엔진 상수·흔한 입자 속성 이름이면 호출 핀 대신 매개변수 읽기(PUD103 — UE `GetKnownConstant`), 삼각 함수 기대값은 VM probe bit(PUD104), 같은 틀 호출 이름 접미 001·002, `Source` 맵 핀, MVQ 연산 열둘, 시험 보강(FQB 동점·W 경계, MatrixToQuaternion 같은 값 대각·tr = 0, TransformStack 축 경계, UE 의미 고정) |
| 41 | 2026-12-16 | PU4f2b2 구현 리뷰 반영(24.38절): PUD103은 호출 핀을 보지 않는 데까지 UE와 같고 그 뒤는 Rocks Input 규칙(UE와 다른 `DataInstance.Alive`·`Particles.*` 두 경우와 byte 비교를 6.12.11절·결정 테이블에 적음), 회전 시험 보강(행마다 다른 입력 셋 — 실행 가지 합치기, UE 의미 Pitch·Roll·Additional 곱 차례), `TransformStack_Rotation` 원본의 쓰지 않는 숨은 Input `Emitter.LocalSpace` 뺌, 호출 이름 접미 문구 |
| 42 | 2026-12-16 | PU4f2c 설계(6.12.16절 새 파일): 스크립트 변수 기본값 모드(PUD105 — 버전 `variables`, Binding은 틀 입구 맵에서 bound 이름 읽기·즉시 상수 아님·`CannotFindBinding`, FailIfPreviouslyNotSet은 진단 없는 경우만, Custom·속성 변수 모드는 `UnsupportedFeature`, PUO10 일부 닫음), 함수 넷(`SaturateFloat`·`NormalizeDistanceRange`·`DistanceBasedFalloff`·`CalculateRandomPointInConeSphereIntersection` — 노출 버전이 안 쓰는 `ConeSphereIntersection`·`RandomRangeFloat` 뺌), Add Velocity 1.2 입력·식, Gravity Force 모듈 의존(PUD106) |
| 43 | 2026-12-16 | PU4f2c 설계 리뷰 반영(24.39절)·PU4f2c1 구현 결정(6.12.16절): binding은 규칙 7로 가는 읽기에만(외부 이름공간·남김 mask·static은 보지 않음), 푸는 틀·테이블(호출 틀 입구, 단계·이미터 틀은 MapGet 자리, 깊이 2 이상 별칭 없는 이름은 깊이 1 모듈 테이블·입구 — 함수 자기 테이블 모드는 `UnsupportedFeature`), 안쪽 읽기는 기본값 핀 없음(아무도 쓰지 않은 이름·생성 단계 속성은 0), FailIfPreviouslyNotSet 앞선 쓰기는 보이는 핀 기록만(숨은 핀 마커), 원본 `version.variables` 배열(원본이 전부 정함 — `version.properties` 칸 예약), `PlumeCompileVariable` 이름은 Name, Gravity Force 의존 SameScript·설명, 시험 목록 보강, PUO16(사용 mask) |
| 44 | 2026-12-16 | PU4f2c2 함수 넷 그래프 정정(6.12.16절 — 판독한 UE 1.1 그래프 대조): `SaturateFloat`는 `Script.Context`·`Emitter.SimulationTarget` static switch(Usage·Target 고르기 노드 아님), `DistanceBasedFalloff`는 `Plume.If`(UE If — 잇지 않은 `SaturateFloat` 호출은 짓지 않음), 원뿔 함수는 코드 노드 없이 노드 그대로(Convert 상수는 핀 리터럴)·static 입력 정렬은 UE 변수 metadata·`Enable` 셋 FailIfPreviouslyNotSet은 맵 읽기가 없어 싣지 않음 |
| 45 | 2026-12-16 | PU4f2c1 구현 리뷰 반영(24.40절): binding 이름이 컴파일 상수면 그 값(`Engine.Emitter.SimulationPosition` 로컬 0·월드 소유자 위치, `Emitter.LocalSpace` 접기), 둘째 마디 `Module` 이름은 모듈 별칭 이름(제 틀 테이블), 입구 FailIfPreviouslyNotSet은 진단 없음·숨은 기록 여부는 노드 틀 테이블, 입구 binding 별칭은 기본값 틀 문맥, 생성 단계 0은 속성 길에서만, 갱신 미루기 차이 명시(PUO17), 시스템 키 `variables` 문장. 숨은 기록을 뒤 보이는 읽기가 바꾼다는 지적은 기각(UE 7820은 정하지 않은 읽기에서만) |
| 46 | 2026-12-16 | PU4f2c1 2차 구현 리뷰 반영(24.40절 2차 테이블): 보이는 기본값 핀 노드 맵 읽기가 숨은 떨어진 값 기록을 다시 읽으면 명시 정의가 된다(UE 7896 — 개정 45의 리뷰 4 기각 철회), 숨은 기록 마커는 노드 틀 테이블 항목의 원래 모드(Binding·FailIfPreviouslyNotSet)와 `Engine.` 이름으로 정한다, `PlumeCompilerVersion` 6 |
| 47 | 2026-12-16 | PU4f2c2 시험 틀(6.12.16절): 부품 라이브러리 함수 호출도 같은 시스템 probe bit, 새 probe가 없을 때까지 컴파일·실행 되풀이, golden 경우 8개씩 한 시스템(호출 번호는 앞 경우만큼 밀림 — PUD60), 틀 `PlumeFunctionBench.h`(seed 난수 기준 구현 공용) |
| 48 | 2026-12-16 | PU4f2c2 구현 리뷰 반영(24.41절): 코드 노드 읽기가 숨은 기록을 내리지 않는 근거(기본값 핀 없음), 원뿔 성질 길이 d^(1/3)·축 0 성질 경우, Seed 경우 따로 컴파일, 원뿔 호출 이름을 UE `FunctionDisplayName`으로 |
| 49 | 2026-12-16 | PU4f2c3 Add Velocity 1.2 구현(6.12.16절 시험 꼴): 모듈 입력은 앞선 별칭 쓰기, 부품 함수 기대값 공용 헤더, In Cone seed 번호(Range 1 → 원뿔 2–4), probe 패스는 probe만 넣은 시스템(마지막 패스만 시험 호출과 함께)·가져오기는 패스들이 함께 |
| 50 | 2026-12-16 | PU4f2c3 구현 리뷰 반영(24.42절): 마지막 패스의 probe bit 단언, Fixed·Override를 따로 주는 seed 셋 시험(행마다 비교), 낡은 probe 정리, 이미터는 가져온 bench만 받음, Add Velocity 호출 이름을 UE `FunctionDisplayName`으로 |
| 51 | 2026-12-16 | PU4f2d Initialize Particle 설계(6.12.17절): 기본값 길(Custom 기본값 핀 연결·`Begin Defaults`·입구 평가 PUD107, 생성 단계 속성 Binding·Custom PUD108, 메시지 셋), 색 함수 셋(`RGBToHSV`·`HSVToRGB`는 모듈이 부르지 않음 — 라이브러리 함수), 모듈 맵 사슬·입력·variables, Mesh Renderer Info 분기 PU8 |
| 52 | 2026-12-16 | PU4f2d 설계 리뷰 반영(24.43절): static 입력 기본값은 UE `StaticSwitchDefaultValue`(6.12.15절 규칙, 저장 값 없는 호출 static 핀은 피호출 기본값 — 6.12.7절·컴파일러 버전 7, `CalculateRandomPointInConeSphereIntersection` `Enable Random Position` 참·Gravity Force `Coordinate Space` World로 원본 고침·재가져오기, 저장하지 않은 핀 시험), Initialize Particle static 기본값 여섯, 입구 평가 규칙(대상·거르기·첫 접촉 핀·등록 차례 — PUD107), 자리 `V2` 유지, `DefaultPinLinkNotCustom` 근거·Custom 안내 문구, `DefaultPinLinkIgnored` 경고, `Engine.` 기본값 핀 연결 막음, Mesh 분기 원본 꼴(포트 함수 `Plume.Call`), 호출 이름 스물셋, Position Direct Set 식, 시험 더함, PU4f2d1을 d1a·d1b로 나눔 |
| 53 | 2026-12-16 | PU4f2d 설계 2차 리뷰 반영(24.43절 2차 테이블): 입구 평가는 타입을 거르지 않음(`dataPort` 포함 — Mesh 분기 메시지 차례), 호출 노드 순회는 입력 핀 모두, d1b 컴파일러 버전 9, 호출 static 핀 방침·단계 틀 static, 첫 접촉 핀 경계 |
| 54 | 2026-12-17 | PU4f2d1a 구현(24.44절): schema `Engine.` 기본값 핀만 막음, 읽는 자리 Custom 기본값 핀 연결(쓰임 분류 — 필요한 그래프만 낮춤), `Begin Defaults`(단계 틀 MapGet 자리 맵·호출 틀 입구 맵), 메시지 넷(code 79개), 컴파일러 버전 8. 자체: 갱신 단계 속성 Custom 연결은 데이터셋 값·미룬 속성만 연결 값(UE `HandleReadUnknownMissingDefault`), 시스템 단계 그래프 연결은 `DefaultPinLinkNotCustom`(6.12.17절) |
| 55 | 2026-12-17 | PU4f2d1a 구현 리뷰 반영(24.44절 리뷰 테이블): 속성 판정은 읽기 길과 같음(인스턴스 이름 uniform 연결은 Ignored), 연결 값이 같은 이름 기록을 덮음, `BeginDefaultsShared`(code 80개), 뿌리 검사는 쓰이는 연결만, 변수 항목 없음·FailIfPreviouslyNotSet 연결은 UE처럼 컴파일(속성 이름은 Custom만), static 분류 차례, 함수 몸체 `Begin Defaults` UE 차이 명시 |
| 56 | 2026-12-18 | PU4f2d1b 구현(24.45절): 히스토리 테이블(`FrontEntryTable` — 마지막 모으기 번역이 UE 맵 히스토리 차례로 걸음), 호출 입구 평가(`EvaluateEntry` — 규칙 5 거르기·첫 접촉 핀·기본값 그래프 먼저 낮춤), PUD108 생성 단계 속성 Binding·연결 Custom, 컴파일러 버전 9. 자체: 깊은 틀 연결 핀은 읽는 자리가 알림, 별칭 판정은 푼 이름과 별칭 전 이름 비교(UE `bIsAliased`), 입구 메시지 자리는 피호출 틀, 앞 쓰기 Binding 값은 읽은 속성 아님 |
| 57 | 2026-12-18 | PU4f2d2 구현(24.46절): 라이브러리 enum `PlumeHsvToRgbInput`(31개), 색 함수 셋 원본·패키지(UE 노출 판 그래프), golden 시험 넷(probe sin·cos, 왕복 1e−5). 정정: HSVToRGB `Use Input`은 enum Select(static 아님). 자체: UE `bSuggested`는 필드가 생기는 PU17 때 켬. 시험이 찾은 틈: 잇지 않은 optional 입력은 피호출 기본값(UE `bDefaultValueIsIgnored`) |
| 58 | 2026-12-18 | PU4f2d1b·PU4f2d2 구현 리뷰 반영(24.45·24.46절 리뷰 테이블): 히스토리 걷기 — 맵 핀이 빈 코드 노드는 입력도 걷지 않음(맵 핀은 형으로 찾음), 비활성 노드는 입력을 먼저 걷고 우회, 끝난 테이블에서 호출 구간이 없으면 `InternalError`, 컴파일러 버전 10, UE와 다른 입구 자체 결정 여섯을 적음. 색 함수 — `PlumeScriptVersion.suggested`(UE `bSuggested`, Add Velocity·RGBToHSV·HSVToRGB 참), HueShift 설명문, Select 사슬 차례를 작은 Δ로 고정, NaN·무한대·범위 밖·행마다 다른 입력 시험 |
| 59 | 2026-12-18 | PU4f2d1b 시험 빈틈 보강(24.45절 끝 테이블): T1–T8·T11–T14 시험 15개(`PlumeScriptEntryOrderTests`·`PlumeScriptEntryFilterTests`), 도움 함수 `PlumeScriptEntryTestEnv.h`, `ScriptLibrary::AddAlternating`. 제품 결함 없음 |
| 60 | 2026-12-18 | PU4f2d3 구현(24.47절): Initialize Particle 1.0 원본·패키지(UE 그래프 노드 그대로, 포트 호출 둘), `dataPort` 맵 읽기 `UnsupportedFeature`, 생성 단계 입자 속성의 Binding·연결 Custom 값을 쓴 속성으로(시험이 찾은 틈 — 합성 layout에서 빠짐), 컴파일러 버전 11, golden 시험 열여덟, 엔진 원본 호출 노드 97 |
| 61 | 2026-12-18 | PU4f2d3 구현 리뷰 반영(24.47절): UV 뒤집기 UE `If` 노드를 `Plume.If`로(다시 가져옴), 묶음 static → `Randomness Mode` 간선 단언, 인스턴스 이름 음성 단언, 연결 Custom 합성 시험, PUO18(보간 생성 판정), PUO15 덧붙임, 노드 수 설명 정정 |
| 62 | 2026-12-18 | PU4f2e·PU4f2f Shape Location 설계(6.12.18절): 단계를 함수 아홉과 모듈 전체로 다시 나눔(PUD109), 함수 아홉의 입력·식·작성 꼴 확인 항목·시험, PU4f2f 예고(Lathe Profile은 PU8 전 막음). 고친 문서의 용어를 바꿈(표→테이블, 표지→마커, 원천→소스) |
| 63 | 2026-12-18 | PU4f2e 설계 리뷰 반영(24.48절): RandomPointInBox 겉면 vec4 성분(x = 판 고르기, yzw = 판 안 점), 부피 Normal·Tangent 성질, 같은 이름 Input 노드 차례(노드 배열 첫 노드 — Seed 7), PU4f2f 앞 결정 둘, 작성 꼴 항목·시험 빈틈 |
| 64 | 2026-12-18 | PU4f2e 구현(24.49절): Shape Location 함수 아홉을 UE 그래프 변환기로 옮김(같은 이름 Input 차례 값 통일, 숨은 자동 binding은 외부 상수, 연산 핀 이름 차례 맞춤), 컴파일러 변경 없음, 시험 스물 |
| 65 | 2026-12-18 | PU4f2e 구현 리뷰 반영(24.49절): 변환 도구를 `Tools/PlumeUeGraphImport/`로(id는 `PlumeEngineScriptIds.h`에서), 숨은 자동 binding은 `Parameter` 용도·엔진 상수 이름만 외부 상수, 빈 기본값 규칙 통일, int `RemapRange` 출력 타입은 `Clamp Results`에 따름, Box 시험 TickCount·`Emitter.RandomSeed` 0 아님·Override 거짓·차례 민감도 64행, Isolate NaN |
| 66 | 2026-12-18 | PU4f2f 설계(6.12.19절 신설): 판독(노출 1.1 = `NiagaraScriptSource_0`, 노드 697, 옛 버전 호출 다섯·포트 호출 둘), static 33·Module 입력 62 테이블, 맵 사슬, 세부 f1–f4. PUD110(옛 버전 호출 테이블 — NEI 1.0 펼침, 연결 없는 `TransformPosition` 1.0, vec3 → position 규칙), PUD111(enum 값은 UE 패키지·Rocks 테이블에서 — PU4f2e 변환기 N = 값 결함), PUD112(데이터 포트 입구 평가 — 06.12.17절 규칙 변경), PUD113(변환기 모듈 규칙) |
| 67 | 2026-12-18 | PU4f2f 설계 리뷰 반영(24.50절): PUD112를 막힌 포트 마커로(`dataPort` MapGet 출력·Input은 메시지 없는 마커, 포트 호출·그 밖 소비 자리에서만 막음 — Lathe 끈 Cylinder 메시지 없음, Mesh 막힘 각 `GetNumMeshes` 하나), vec3 ↔ position 간선에 component Convert(Custom Matrix 길 둘 — PUD110), PUD114(곡선 기본값 PU8), 변환기 규칙(ExportText 기본값, 지금 출력만 짝, 입력 없는 reroute, 컴파일러 switch, 이름 바꾼 전파, 인터페이스 밖 호출 핀, 포트 호출 핀 확인 제외, 버리는 맵 확인 넓힘), 메타데이터 suggested·키워드, Module 입력 값 근원, f1–f3 완료 기준 보강, 결정 테이블 PUD97–PUD113 열 정리 |
| 68 | 2026-12-18 | PU4f2f 설계 재리뷰 반영(24.50절 재리뷰): PUD112 판정 차례(기본값 분류 Blocked — 그래프 결함 검사만, 마커가 기본값·사슬 읽기보다 먼저)와 막는 자리(입력 값 통로 하나, Reroute·switch 고른 경우는 넘김), 버린 대안 근거 정정, 이름 바꾼 전파 간선 여섯, 6.12.17절 옛 `dataPort` 문장 정정, `SwitchConstant` 우선, PUD97–PUD114 종류 열 |
| 69 | 2026-12-18 | PU4f2f1 구현: 기본값 분류 `Blocked`·막힌 포트 마커·`ForwardValue`(Reroute·switch 고른 경우)·맨 위 `dataPort` Input 마커·컴파일러 버전 12, PUD115(`Plume.Convert` 같은 이름 출력 키 `<이름>#Out` — 6.11.3절), 변환기 `SwitchConstant` 우선·연산 더한 입력은 `pinTypes`에서 뺌·Convert 출력 키, Shape Location 원본·패키지·고정 id·시험 넷. 판독 정정: Lathe 켬 메시지는 `Surface Only` 거짓이면 하나(`SampleCurve001`), 참이면 둘 |
| 70 | 2026-12-18 | PU4f2f1 구현 리뷰 반영(24.51절): Convert 연결 `toPin`이 출력 목록 이름이 아니면 `InvalidComponent`(조용한 0 성분 없앰), 연결 없는 피호출 `dataPort` 매개변수는 막힌 포트 마커, `LatheCurve`는 피호출 매개변수 길(PU8 — 모듈 호출 숨은 `dataPort` 핀, PUO15), 변환기 직접 간선의 vec3 ↔ position 확인, Lathe 메시지 노드 단언 |
| 71 | 2026-12-18 | PU4f2f2a 구현·리뷰 반영(24.52절): 6.12.19절 "PU4f2f2 나눔과 host 모델"(f2a–f2d, 공통 변환 고정, 사슬, 보는 값, 분포 성질 — \|V\|² ≤ ε면 법선·접선 0, 행·seed 사이 다름), 공용 호출 틀 `PlumeShapeLocationExpected.h`, Sphere golden(Uniform·Direct·Random × 입력·경계, seed 셋) |
| 72 | 2026-12-18 | PU4f2f2b–d 구현·리뷰 반영(24.53·24.54절): 공용 시험 틀 `PlumeShapeLocationBench.h`, Box/Plane golden(마지막 MapSet `_54` — 접선 cross(T, N)·종법선 T, `Normalize Band Thickness` 기본값 참·결과 미사용), Cylinder golden(Random·Direct, 뚜껑 Top = 낮은 끝 UE 그대로), Cone golden(Spherical Cone — Cone 004 결과 X↔Z, Spherical Wedge — 방위각·극각·분포 seed 호출 1·2·3, 안쪽 각은 늘 도), 모듈 static `Evaluation Type` 비전파 단언(Box·Plane·Cylinder·Cone·Wedge), 6.12.19절 공통 변환 문장을 모양별 마지막 MapSet과 `MapSet_9` 조건으로 정정 |
| 73 | 2026-12-18 | PU4f2f3 구현·리뷰 반영(24.55절): 6.12.19절 "PU4f2f3 Ring/Disc·Torus" 절(f3a·f3b), Ring/Disc golden(Circle·Hexagon × Random·Direct, Uniform은 NEI 1.0 펼침 길 — 모드 무관·max 보호 없음·인덱스는 행, 생성 단계 호출 중 Hexagon 구역 호출만 `Evaluation Type` 전파 — Every Frame이면 s2 = TickCount), Torus golden(Torus·Knot × Random·Direct, Knot은 √ 없는 반지름, Knot 관 반지름), 시험 틀 `Engine.System.TickCount`를 0이 아닌 값으로 |
| 74 | 2026-12-18 | PU4f2f4 구현·리뷰 반영(24.56절): 6.12.19절 "PU4f2f4 공통 변환" 절(사슬 판독, f4a·f4b), 모양 기대값을 모양 값(`SlRaw`)과 공통 변환으로 나눔, 공통 변환 golden(Scale — Sphere·Torus는 역 크기 정규화·나머지는 크기 곱, Offset 공간 셋, Rotation 여섯·Additional, 차례 둘, Custom Matrix — Origin·Scale·Offset·Rotation 무시, Apply·Output, `MaskSpawnGroup`, 무작위 static 셋 전파 — Fixed·Deterministic, `Shape Origin` 생성·갱신), 시험 틀 갱신 단계(`SlCheckWith`), 갱신 단계 seed 난수는 PU4f3 사슬 golden으로 미룸 |
| 75 | 2026-12-18 | PU4f3 설계·설계 리뷰 반영(24.57절): 6.12.20절(입자 갱신 힘·적분 모듈 — Drag 1.1·Solve Forces and Velocity 1.0·Particle State 1.2·함수 셋 판독, 세부 a–e), PUD116(갱신 단계 속성 이름 변수의 기본값 모드 — 미룬 속성 즉시·미룸 묶음, 핀마다 모드, 즉시 묶음 대상은 생성 커밋 값, 핀 없는 첫 접촉은 타입 기본값, 근원 특례 없앰 — PUO17 닫음), PUD117(변환기 static 핀·Select 선택자 대체·빈 binding·OutputTag), PUD118(`Plume.OutputTag` 컴파일 태그), PUO19(태그 쿠킹·실행 조회), 6.12.13·6.12.16절 옛 규칙 표시 |
| 76 | 2026-12-18 | PU4f3a 구현·리뷰 반영(24.58절): PUD116(갱신 단계 속성 이름 읽기는 모드 무시 — static 읽기는 static 길, 미룬 원소 `immediate`·`hasPin`, 핀마다 그래프 모드, 생성 커밋 binding 풀기, 핀 없는 원소는 `GetHlslDefaultForType` 값, 입구 깊은 첫 접촉 표지, `attributesChainWritten` → `spawnWrittenAttributes` — FailIfPreviouslyNotSet 판정은 UE보다 좁음·PU17), PUD117(변환기 static 핀·Select 선택자·빈 binding·OutputTag, `ue2plume_tests.py`, 가져오기가 빈 binding 받음), PUD118(`Plume.OutputTag` 컴파일 태그·`OutputTagNotConstant` 노드 심각도), 컴파일러 버전 13 |
| 77 | 2026-12-18 | PU4f3b 함수 셋·리뷰 반영(24.59절): 변환기로 `DragVelocity`(Unexposed)·`CentimeterMeterConversion`·`ApplyRotationVector` 생성, 생성 도구 `visibility` 칸, id 행 셋(경로 순)·엔진 패키지, 함수 golden·static 조합·visibility 시험, 일반 수치 출력 Largest·DLS 1.0 호출 문구 |
| 78 | 2026-12-19 | PU4f3c Drag·Particle State·리뷰 반영(24.60절): 변환기로 `Drag` 1.1·`ParticleState` 1.2 생성, PUD119(Op 일반 수치 핀의 enum — 스키마 `NumericInput`, Scalar enum = int, 변환기는 enum 리터럴 핀만 `pinTypes`·연결 핀은 일반 수치 그대로, `ENiagaraExecutionState`), 생성 도구가 UE `changeNote`·제공·모듈 의존을 옮김, bench 프레임마다 `prepare`·열 쓰기 확인, 모듈 golden·static 기본값·경계 경우·자산 메타 시험 |
| 79 | 2026-12-19 | PU4f3d Solve Forces and Velocity·리뷰 반영(24.61절): 변환기로 `SolveForcesAndVelocity` 1.0 생성, 변환기 핀 선택 static switch(UE `IsSetByPin`)·`None` 변수 버림, PUD120(여러 프레임 probe — `BenchFramesWithProbes`, 패스 상한 max(프레임 수 + 2, 단일 실행 상한)), `BenchChain::WriteStatic`, Solve golden(선형·제한·Presolve·내장 쓰기·override·회전·끌림 오프셋·미룬 속성 기본값)·자산 시험, 엔진 원본 호출 노드 166 |
| 80 | 2026-12-19 | PU4f3e 사슬 golden 설계·설계 리뷰 반영(24.62절): 값 흐름 다섯(Transient 누적·생성 속성 전달·생성 모듈 사이·위치 누적·갱신 seed), bench(`BenchChainValues` — owner 변환·서로 다른 seed, `spawned` 오버로드, UniqueID 짝짓기, 기대 함수 공용 헤더), seed 경로(갱신 결정 s3 = G, Every Frame → PU5 미룸, n 차례), 경우(사슬 A 비결정·B 결정·갱신 Shape Location·IP 없는 갱신 사슬) |
| 81 | 2026-12-19 | PU4f3e 사슬 golden 구현·리뷰 반영(24.63절): 기대 함수 공용 헤더(`PlumeUpdateExpected.h`·`PlumeSpawnExpected.h`), 사슬 시험 넷, bench `spawned` 판(probe 테이블·`BenchProbeSetup`)·`BenchWriteRows`, seed 셋 인자(`SlSeedBase`·`IpRandom` 묶음 seed), 리뷰 낮음 여섯(새 probe면 재확인 건너뜀, 수명 범위는 비교, 중복 id, 질량 1 비교, 스펙 문구) |
| 82 | 2026-12-19 | PU4f4 설계(6.12.21절): 세부 a·b(PUD121), 판독(Scale Color 1.1 정수 모드 넷, Scale Sprite Size 1.1 기본 Uniform Curve, Sprite Rotation Rate `Madd`, SubUV V2 1.2 예고), 읽기 도구 FText `DevNotes`(UE 260) 정정과 변환기 시험, 미룬 포트 기본값 자리 셋, enum `PlumeScaleSpriteSize`, PUO15 덧붙임, PUO20(입력 표시 메타데이터), 21장 빠진 행 PUD119·PUD120, 06.12.20 사용 mask 128 = 시뮬레이션 단계 정정, 설계 리뷰 반영(24.64절 — PUO20·PUO10 경계, reader 조건 `PKG_FilterEditorOnly`, 시험 보강, Initial 기본값 (50, 50) 경우) |
| 83 | 2026-12-19 | PU4f4b SubUV Animation 설계(6.12.22절): 판독(static·입력·맵 사슬 차례·모드별 식·Set Bool By Timer), enum 다섯(`PlumeSubUvLookupModeV2`·`PlumeAutomaticManual`·`PlumeMeshOrSprite`·`PlumeFpsPlayrate`·`PlumeWrapClamp`), 미룬 포트 기본값 자리 둘, 라이브러리 둘, 시험 목록, PUD122 |
| 84 | 2026-12-19 | PU4f4a 구현 리뷰 반영(24.65절): 생성 없는 `SpriteSize` 초기 크기는 PUD116 규칙 5 차이(Rocks (50, 50), UE (0, 0) — PU17이 맞추면 시험 기대 값 바뀜, 06.12.20·06.12.21절 문구), bench 주석, 공용 `VmMadd`, 자산 단언 보강 |
| 85 | 2026-12-19 | PU4f4b 설계 리뷰 반영(24.66절): Random 난수 호출은 모듈 난수 static 넷을 전파받음(갱신 Spawn Only = 입자마다 프레임 사이 같은 값), Random Every Frame은 생성이 `Particles.SubImageIndex`를 써야 컴파일(규칙 7 — 음성 시험 추가), 시험 TickCount를 프레임마다 바꿈(prepare), 행 수·정사각 아닌 크기·W 범위·`Retype` 등 문구 정정 |
| 86 | 2026-12-19 | PU4f4b 구현 리뷰 반영(24.67절): 공용 `RandomExpectedInteger`와 겹친 지역 정의 제거(빌드 깨짐), `SlFloor`·`SlCeil` 제거, W 범위 주석·시험 의도 주석 |
| 87 | 2026-12-19 | PU4f3–PU4f4b 묶음 첫 시험 실행 정정(24.68절): 모듈 기본값은 static 핀을 두고 값을 비움, `#Out` 키, 생성 없는 Scale Sprite Size는 음성 시험(`AttributeNotWritten`·`CannotFindBinding`), Solve manual은 static 맵 쓰기, Suggested 목록, 엔진 패키지 다섯 폴더 |
| 88 | 2026-12-19 | PU4f5 설계(6.12.23절 새 파일): 셋으로 나눔(PUD123), 구조체 `PlumeSpawnInfo`·`PlumeRandInfo`·`clearEachFrame` 읽기 규칙(PUD124), `spawnInfo` 열 검사·판(형식 3·컴파일러 14), 시스템 여러 프레임 bench, Get Random Info·Random Range Float·Spawn Rate 1.0·Spawn Burst Instantaneous 1.1 판독·시험 |
| 89 | 2026-12-20 | PU4f5 설계 리뷰 반영(24.69절)·PU4f5a 구현: Burst 창 [Age − dt, Age), 컴파일 키 타입 정의에 `clearEachFrame` 마커, 제어 열 결합 공용 함수와 읽기의 다시 만들어 비교(PUD125 — 세 제어 열), PUD124 적용 단계 넓힘, seed 경로(Rate·Burst·seed 호출 번호), 첫 프레임 나머지·다듬기, 음수 비율·Burst 수 시험, `BenchSystemFrames`는 PU4f5b로, 06.12.13·06.12.14 나눔 반영 |
| 90 | 2026-12-22 | PU4f5b 구현·구현 리뷰 반영(24.70절): Get Random Info·Random Range Float·Spawn Rate·Spawn Burst Instantaneous 원본·패키지(호출 노드 184), 변환기 int 기본값은 UE `LexTryParseString` 규칙(실패·범위 밖은 `ConvertError` — UE는 0·포화로 조용히 받음)·구조체 0 기본값·UsageSelector, R = 0은 VM `div` 보호로 간격 0(정정), `BenchSystemFrames`(인스턴스 열 모두 씀 검사), 시험 11개(아주 작은 음수 비율 −0.0, 확률 생성·비생성 단언, 두 모듈 seed 번호 1, VM 난수 명령 수, SpawningbCanEverSpawn probe), `VmF2i`는 커널처럼 포화, `BenchModuleCall` static bool 핀 |
| 91 | 2026-12-22 | PU4f5c 설계(6.12.24절 새 파일): 엔진 enum `PlumeExecutionStateSource`·`PlumeExecutionStateManagement`와 변환기 enum 값 리다이렉트(PUD126), 라이브러리 enum 다섯, Emitter Change State 1.0·Emitter State 1.0 판독(수명 주기·반복·지연·규모 판정·상태 바꾸기 차례·다시 깨우기·이동 거리), 시험 계획, PU4f5d System State 더함(PUD127). 설계 리뷰 반영(24.71절 — 소유자 비활성 호출은 두 수명 주기 모두, 시험 경우 넷·기존 시험 갱신, `Num`은 Management만, UE 근거 정정, PU4f5d 범위) |
| 92 | 2026-12-22 | PU4f5c 구현·구현 리뷰 반영(24.72절): Emitter Change State·Emitter State 원본·패키지, 엔진 enum 둘·라이브러리 enum 다섯, 변환기 호출 이름 중복은 UE `GetUniqueName` 규칙으로 바꿈(PUD128 — FName 숫자 접미면 `ConvertError`), 함수 출력 핀은 Outputs 이름 별칭, 중첩 호출까지 Module 별칭 확인, 시험 bench 쓰기·비교 helper를 `PlumeModuleBench.h` 공용으로 합침, 이미터 상태 시험(최소 거리 판정·Kill/Continue 구별·Owner가 막는 Multiple) |
| 93 | 2026-12-22 | PU4f5d 설계(6.12.25절 새 파일): 라이브러리 enum `PlumeSystemInactiveMode`, System Change State 1.0 판독(끝난 상태를 막지 않고 출처로만 지킴), System State 1.0 판독(반복·지연·다시 계산 하한 없음·완료 반응·소유자 호출 차례·죽은 `NumEmittersAlive` 가지), 같은 이름 호출 `SystemChangeState003`·`004`(PUD128), 시험 계획(시스템 갱신 모듈 bench, 전수 800행, 여러 프레임, System State + Emitter State + Spawn Burst 사슬). 설계 리뷰 반영(24.73절 — `Transient.ScalabilityExecutionState`는 앞의 규모 판정 모듈이 씀·규모 판정 대역 시험, Once·`Loop Duration` 0, Once 다시 계산, 사슬 전제값) |
| 94 | 2026-12-22 | PU4f5d 구현·구현 리뷰 반영(24.74절): System Change State·System State 원본·패키지, 라이브러리 enum `PlumeSystemInactiveMode`, 시험 fixture 시스템 갱신 사슬(`SystemDoc` `openUpdate`·`CloseUpdate`), 사슬 golden의 지연 없는 경우는 `System.CurrentLoopDelay` `ParameterNotProvided` Warning 하나(PUD83 — 소음 여부는 PU6), 열 비교·전수 행 helper를 `PlumeModuleBench.h`·`PlumeEmitterStateExpected.h` 공용으로 합침, 시험 보강(규모 판정 중 Once 끝, 사슬 지연, Once 길이 0 하한, 전수 두 범주) |
| 95 | 2026-12-22 | PU5 세부 단계 나눔(8.14절 새 파일 — PU5a–PU5h, PUD129)과 PU5a 설계(8.15절 새 파일 — 시스템 단계 외부 값 읽기를 데이터셋 1 매개변수로, PUD130), 새 인스턴스 생성 프레임 갱신(PUD131). 6.12.11절·5.7절에 매개변수 연결. 설계 리뷰 반영(24.75절 — 판정은 UE 이름공간 규칙, 시험 틀·단언 변경 목록, `ExtendInputs`, 엔진 값 공급·시드를 PU5b로, 형식 검사, 묶음 = 하나씩 시험, 묶음 실패 처리) |
| 96 | 2026-12-22 | PU5a 구현·구현 리뷰 반영(24.76절): 시스템 단계 인스턴스 매개변수(데이터셋 1 입력 열 — 컴파일러 버전 15, 결과 형식 버전 4), 읽기는 바이트 코드를 보지 않고 프로그램 일치 검사는 PU5b로(8.15.4절), half 성분 타입은 uniform 그대로·half와 섞인 같은 이름은 `TypeMismatch`(8.15.2절), 데이터셋 1 번호 확인, 이름 표 해석 메시지 중립 문구, 바뀐 시험 기대 목록, 배포 모듈 여러 행 증명 시험 |
| 97 | 2026-12-22 | PU5b 시뮬레이션 핵심 설계(8.16절): 세부 PU5b1–b3(PUD132), 실행 설정 구조체(PUD133), 엔진 값 공급 테이블 51개, 시드 규칙(PUD134·PUD135), 스크립트 입력 채우기 계획, 시스템 묶음·이미터 인스턴스·호스트 tick 차례, CPU·NoInterpolation만(PUD136). 설계 리뷰 반영(24.77절 — 공급 테이블 51개, Disabled 고정, 입자 VM seed에 InstanceSeed, User 선언 설정, 최소 완료 처리, dt < 1e-8, 바인딩 inputOffset) |
| 98 | 2026-12-22 | PU5b1 구현(8.16.2–8.16.5절): 실행 설정 구조체, 엔진 값 공급(`PlumeEngineFrame`·`PlumeEngineValue` 51개·Owner 변환), 시드 규칙(`PlumeSimSeeds`), 스크립트 입력 채우기 계획(`PlumeScriptInputPlan`). `InternalError` 대신 `TypeMismatch`·`Unsupported`·`CorruptData`(Core에 없음). 활성 이미터가 없으면 인스턴스 시드를 뽑지 않음(8.16.4절). 8.16.9절 PU5b1 시험 칸의 설정·프레임 값 시험을 PU5b2로. 구현 리뷰 반영(24.78절) |
| 99 | 2026-12-22 | PU5b2 구현(8.16.6절): 시스템 묶음 `PlumeSystemBatch`(만들기 검사·인스턴스 추가·제거·`Tick` — 생성·갱신·짧은 갱신·결과 옮기기·완료 처리), `PlumeSystemInstance`·`PlumeEmitterInstance`·`PlumeParameterColumns`, `ParticleSet` 입력 버퍼 선택·`RemoveRowSwap`. 이미터가 모두 끝나면 시스템 Complete(UE `HandleCompletion`), 완료 처리는 이미터 tick 뒤·앞 행부터(UE 차례), enum 밖 실행 상태·묶음 Disabled 마무리·Disabled 이미터 프레임 값·dt 계약을 구현 세부에 적음. 시험 기대 쪽은 독립 묶음 모델(8.16.9절), 할당 추정 지우기는 PU5b3로. 구현 리뷰 반영(24.79절) |
| 100 | 2026-12-23 | PU5b3 구현(8.16.7·8.16.8절): 이미터 스크립트 `PlumeEmitterScripts`(입자 프로그램 적재·계약 검사 — 열을 모두 씀, ID 명령이 영속 ID layout과 맞음), 이미터 tick(`PreTick`·`Tick` — 실행 상태, 생성 합계, 할당·추정·전역 상한, 갱신 뒤 생성, 영속 ID, 실행 실패 때 그 이미터만 Disabled), 묶음 이미터 tick(UE `Tick_Concurrent` 차례)·`PlumeBatchTickArgs` `vmOptions`·`scheduler`, 호스트 `PlumeSimulationHost`. 전역 상한 판정을 자르기 전 할당 기준으로(UE `AllocationSize` — 5.8.3절), 버퍼 비우기 실패는 경고만, 생성 바인딩 입력 `Destination`·`None`. 손 조립 시험 시스템을 공용 헤더로, 호스트 golden. 구현 리뷰 반영(24.80절) |
| 101 | 2026-12-23 | PU5c 인스턴스 상태 기계 설계(8.17절 — PU5c1 활성·비활성·재설정·재초기화·완료 알림, PU5c2 일시정지), 결정 PUD137(Spawning 상태 없음)·PUD138(Disabled 요청은 알리지 않고 이미터 객체는 남김)·PUD139(이미터 시드 한 번)·PUD140(알림 대기열). 8.16.3·8.16.4·8.16.6절 PU5c 이전 문구 정정. 설계 리뷰 반영(24.81절) |
| 102 | 2026-12-23 | PU5c1 인스턴스 수명 조작 구현(`Activate`·`Deactivate`·`SetRequestedExecutionState`·`SetCompletionHandler`, 재설정 모드, 알림 대기열, 호스트 재진입 막기)·구현 리뷰 반영(24.82절 — 행 지우기 실패 때 빈 버퍼 실패는 경고, Disabled 요청이 대기 알림을 뺌, 지운 인스턴스 다시 쓰기 막음, 전이 표 검사, 호스트 묶음 이중 tick 막음). 8.17.2·8.17.6·8.17.8절 보강 |
| 103 | 2026-12-23 | PU5c2 인스턴스 일시정지 구현(`SetPaused`·`IsPaused`, 일시정지 셋·목록, `ParticleSet::AppendRow`)·구현 리뷰 반영(24.83절 — 행 없는 목록도 UE `RemoveAtSwap` 차례, `AppendRow`가 이 셋의 현재 아닌 버퍼를 막음). 8.17.2·8.17.6·8.17.7·8.17.8절 보강 |
| 104 | 2026-12-23 | PU5d 생성 세부 설계(8.18절 — 보간 생성 = 생성·갱신 IR link, 이전 프레임 값, 영속 ID 확인, PUD141–PUD144)·설계 리뷰 반영(24.84절). PUO18 닫음, 06.12.5·06.12.11·06.12.17·08.16·8.5·04장 보간 서술 갱신 |
| 28 | 2026-12-16 | PU4f1b 2차 반영 재리뷰(24.30절 셋째 테이블): 의존 설명 키의 이름 조각에서 `\`·`#`·`]` 이스케이프(이름 `A#2`와 둘째 `A`가 같은 키), 확정 실패 주석을 스펙 표기에 맞춤, 닿지 않는 오류 길 두 곳은 주입 시험 없음으로 적음(6.12.13·6.12.14절) |
| 27 | 2026-12-16 | PU4f1b 리뷰 반영 리뷰(24.30절 둘째 테이블): binding은 생성의 첫 읽기 기본값·외부 상수로만 풂(UE `UniqueVarToChunk`), 근원 기본값 속성은 Binding 모드처럼 핀을 보지 않음, 순회 깊이 한도 대신 노드 수 초과는 `GraphCycle`, 확정 실패는 새 버전을 지우고 남는 상태를 적음, 의존 이름 겹침·빈 이름 허용(`#n` 키), 역할 칸은 이름만 |

## 리뷰 기록

- [24.1 개정 0 리뷰](24-Revisions/24.1-DraftReview.ko.md)
- [24.2 PU1 구현 리뷰](24-Revisions/24.2-Pu1Review.ko.md)
- [24.3 PU2 구현 리뷰](24-Revisions/24.3-Pu2Review.ko.md)
- [24.4 PU3a 구현 리뷰](24-Revisions/24.4-Pu3aReview.ko.md)
- [24.5 PU3b 구현 리뷰](24-Revisions/24.5-Pu3bReview.ko.md)
- [24.6 PU4a 구현 리뷰](24-Revisions/24.6-Pu4aReview.ko.md)
- [24.7 PU4b1 구현 리뷰](24-Revisions/24.7-Pu4b1Review.ko.md)
- [24.8 PU4b2 구현 리뷰](24-Revisions/24.8-Pu4b2Review.ko.md)
- [24.9 개정 10 PU4c 설계 리뷰](24-Revisions/24.9-Pu4cDesignReview.ko.md)
- [24.10 PU4c1 구현 리뷰](24-Revisions/24.10-Pu4c1Review.ko.md)
- [24.11 PU4c2 구현 리뷰](24-Revisions/24.11-Pu4c2Review.ko.md)
- [24.12 개정 11 PU4d 설계 리뷰](24-Revisions/24.12-Pu4dDesignReview.ko.md)
- [24.13 PU4d1 구현 리뷰](24-Revisions/24.13-Pu4d1Review.ko.md)
- [24.14 PU4d2 구현 리뷰](24-Revisions/24.14-Pu4d2Review.ko.md)
- [24.15 PU4d3 구현 리뷰](24-Revisions/24.15-Pu4d3Review.ko.md)
- [24.16 PU4d4a 구현 리뷰](24-Revisions/24.16-Pu4d4aReview.ko.md)
- [24.17 PU4d4b1 구현 리뷰](24-Revisions/24.17-Pu4d4b1Review.ko.md)
- [24.18 PU4d4b2 구현 리뷰](24-Revisions/24.18-Pu4d4b2Review.ko.md)
- [24.19 PU4d4c1 구현 리뷰](24-Revisions/24.19-Pu4d4c1Review.ko.md)
- [24.20 PU4d4c2 구현 리뷰](24-Revisions/24.20-Pu4d4c2Review.ko.md)
- [24.21 PU4d4d 구현 리뷰](24-Revisions/24.21-Pu4d4dReview.ko.md)
- [24.22 PU4e 설계 리뷰](24-Revisions/24.22-Pu4eDesignReview.ko.md)
- [24.23 PU4e1 구현 리뷰](24-Revisions/24.23-Pu4e1Review.ko.md)
- [24.24 PU4e2 구현 리뷰](24-Revisions/24.24-Pu4e2Review.ko.md)
- [24.25 PU4e3 구현 리뷰](24-Revisions/24.25-Pu4e3Review.ko.md)
- [24.26 PU4e4 구현 리뷰](24-Revisions/24.26-Pu4e4Review.ko.md)
- [24.27 PU4e5 구현 리뷰](24-Revisions/24.27-Pu4e5Review.ko.md)
- [24.28 PU4f 설계 리뷰](24-Revisions/24.28-Pu4fDesignReview.ko.md)
- [24.29 PU4f1a 구현 리뷰](24-Revisions/24.29-Pu4f1aReview.ko.md)
- [24.30 PU4f1b 구현 리뷰·PU4f1a 후속](24-Revisions/24.30-Pu4f1bReview.ko.md)
- [24.31 PU4f1c1 구현 리뷰](24-Revisions/24.31-Pu4f1c1Review.ko.md)
- [24.32 PU4f1c2 구현 리뷰](24-Revisions/24.32-Pu4f1c2Review.ko.md)
- [24.33 PU4f2 설계 리뷰](24-Revisions/24.33-Pu4f2DesignReview.ko.md)
- [24.34 PU4f2a 구현 리뷰](24-Revisions/24.34-Pu4f2aReview.ko.md)
- [24.35 PU4f2b1 설계·구현 리뷰](24-Revisions/24.35-Pu4f2b1Review.ko.md)
- [24.36 PU4f2b1 구현 리뷰](24-Revisions/24.36-Pu4f2b1ImplementationReview.ko.md)
- [24.37 PU4f2b2 설계 리뷰·구현](24-Revisions/24.37-Pu4f2b2Review.ko.md)
- [24.38 PU4f2b2 구현 리뷰](24-Revisions/24.38-Pu4f2b2ImplementationReview.ko.md)
- [24.39 PU4f2c 설계 리뷰](24-Revisions/24.39-Pu4f2cDesignReview.ko.md)
- [24.40 PU4f2c1 구현 리뷰](24-Revisions/24.40-Pu4f2c1ImplementationReview.ko.md)
- [24.41 PU4f2c2 구현 리뷰](24-Revisions/24.41-Pu4f2c2ImplementationReview.ko.md)
- [24.42 PU4f2c3 구현 리뷰](24-Revisions/24.42-Pu4f2c3ImplementationReview.ko.md)
- [24.43 PU4f2d 설계 리뷰](24-Revisions/24.43-Pu4f2dDesignReview.ko.md)
- [24.44 PU4f2d1a 구현·구현 리뷰](24-Revisions/24.44-Pu4f2d1aImplementation.ko.md)
- [24.45 PU4f2d1b 구현](24-Revisions/24.45-Pu4f2d1bImplementation.ko.md)
- [24.46 PU4f2d2 구현](24-Revisions/24.46-Pu4f2d2Implementation.ko.md)
- [24.47 PU4f2d3 구현](24-Revisions/24.47-Pu4f2d3Implementation.ko.md)
- [24.48 PU4f2e·PU4f2f 설계 리뷰](24-Revisions/24.48-Pu4f2eDesignReview.ko.md)
- [24.49 PU4f2e 구현](24-Revisions/24.49-Pu4f2eImplementation.ko.md)
- [24.50 PU4f2f 설계 리뷰](24-Revisions/24.50-Pu4f2fDesignReview.ko.md)
- [24.51 PU4f2f1 구현 리뷰](24-Revisions/24.51-Pu4f2f1Review.ko.md)
- [24.52 PU4f2f2a 구현 리뷰](24-Revisions/24.52-Pu4f2f2aReview.ko.md)
- [24.53 PU4f2f2b 구현 리뷰](24-Revisions/24.53-Pu4f2f2bReview.ko.md)
- [24.54 PU4f2f2c·d 구현 리뷰](24-Revisions/24.54-Pu4f2f2cdReview.ko.md)
- [24.55 PU4f2f3 구현 리뷰](24-Revisions/24.55-Pu4f2f3Review.ko.md)
- [24.56 PU4f2f4 구현 리뷰](24-Revisions/24.56-Pu4f2f4Review.ko.md)
- [24.57 PU4f3 설계 리뷰](24-Revisions/24.57-Pu4f3DesignReview.ko.md)
- [24.58 PU4f3a 구현과 구현 리뷰](24-Revisions/24.58-Pu4f3aImplementation.ko.md)
- [24.59 PU4f3b 함수 셋과 구현 리뷰](24-Revisions/24.59-Pu4f3bFunctionSet.ko.md)
- [24.60 PU4f3c Drag·Particle State와 구현 리뷰](24-Revisions/24.60-Pu4f3cDragParticleState.ko.md)
- [24.61 PU4f3d Solve Forces and Velocity와 리뷰](24-Revisions/24.61-Pu4f3dSolveForcesAndVelocity.ko.md)
- [24.62 PU4f3e 사슬 golden 설계 리뷰](24-Revisions/24.62-Pu4f3eChainDesignReview.ko.md)
- [24.63 PU4f3e 사슬 golden 구현과 리뷰](24-Revisions/24.63-Pu4f3eChainImplementation.ko.md)
- [24.64 PU4f4 외형 모듈 설계 리뷰](24-Revisions/24.64-Pu4f4DesignReview.ko.md)
- [24.65 PU4f4a 외형 모듈 구현 리뷰](24-Revisions/24.65-Pu4f4aImplementationReview.ko.md)
- [24.66 PU4f4b SubUV Animation 설계 리뷰](24-Revisions/24.66-Pu4f4bDesignReview.ko.md)
- [24.67 PU4f4b SubUV Animation 구현 리뷰](24-Revisions/24.67-Pu4f4bImplementationReview.ko.md)
- [24.68 PU4f3–PU4f4b 묶음 첫 시험 실행 정정](24-Revisions/24.68-Pu4fBatchTestRun.ko.md)
- [24.69 PU4f5 이미터 생성 모듈 설계 리뷰](24-Revisions/24.69-Pu4f5DesignReview.ko.md)
- [24.70 PU4f5b 이미터 생성 모듈 구현 리뷰](24-Revisions/24.70-Pu4f5bImplementationReview.ko.md)
- [24.71 PU4f5c 이미터 상태 모듈 설계 리뷰](24-Revisions/24.71-Pu4f5cDesignReview.ko.md)
- [24.72 PU4f5c 이미터 상태 모듈 구현 리뷰](24-Revisions/24.72-Pu4f5cImplementationReview.ko.md)
- [24.73 PU4f5d 시스템 상태 모듈 설계 리뷰](24-Revisions/24.73-Pu4f5dDesignReview.ko.md)
- [24.74 PU4f5d 시스템 상태 모듈 구현 리뷰](24-Revisions/24.74-Pu4f5dImplementationReview.ko.md)
- [24.75 PU5 세부 단계·PU5a 설계 리뷰](24-Revisions/24.75-Pu5aDesignReview.ko.md)
- [24.76 PU5a 인스턴스 매개변수 구현 리뷰](24-Revisions/24.76-Pu5aImplementationReview.ko.md)
- [24.77 PU5b 시뮬레이션 핵심 설계 리뷰](24-Revisions/24.77-Pu5bDesignReview.ko.md)
- [24.78 PU5b1 엔진 값·시드·입력 계획 구현 리뷰](24-Revisions/24.78-Pu5b1ImplementationReview.ko.md)
- [24.79 PU5b2 시스템 묶음 구현 리뷰](24-Revisions/24.79-Pu5b2ImplementationReview.ko.md)
- [24.80 PU5b3 이미터 tick·호스트 구현 리뷰](24-Revisions/24.80-Pu5b3ImplementationReview.ko.md)
- [24.81 PU5c 인스턴스 상태 기계 설계 리뷰](24-Revisions/24.81-Pu5cDesignReview.ko.md)
- [24.82 PU5c1 인스턴스 수명 조작 구현 리뷰](24-Revisions/24.82-Pu5c1ImplementationReview.ko.md)
- [24.83 PU5c2 인스턴스 일시정지 구현 리뷰](24-Revisions/24.83-Pu5c2ImplementationReview.ko.md)
- [24.84 PU5d 생성 세부 설계 리뷰](24-Revisions/24.84-Pu5dDesignReview.ko.md)
- [24.85 PU5d 생성 세부 구현 리뷰](24-Revisions/24.85-Pu5dImplementationReview.ko.md)
- [24.86 PU5e 공간·경계 설계 리뷰](24-Revisions/24.86-Pu5eDesignReview.ko.md)
- [24.87 PU5e 공간·경계 구현 리뷰](24-Revisions/24.87-Pu5eImplementationReview.ko.md)
- [24.88 PU5f 시간·결정성 설계 리뷰](24-Revisions/24.88-Pu5fDesignReview.ko.md)
- [24.89 PU5f 시간·결정성 구현 리뷰](24-Revisions/24.89-Pu5fImplementationReview.ko.md)
- [24.90 PU5g 이벤트 설계 리뷰](24-Revisions/24.90-Pu5gDesignReview.ko.md)
- [24.91 PU5g1 이벤트 처리기 요청 구현 리뷰](24-Revisions/24.91-Pu5g1ImplementationReview.ko.md)
- [24.92 PU5g2 이벤트 번역·합성 구현 리뷰](24-Revisions/24.92-Pu5g2ImplementationReview.ko.md)
- [24.93 PU5g3 결과 형식 판 6 구현 리뷰](24-Revisions/24.93-Pu5g3ImplementationReview.ko.md)
- [24.94 PU5g4 이벤트 런타임 구현 리뷰](24-Revisions/24.94-Pu5g4ImplementationReview.ko.md)
- [24.95 PU5h World 연결·`EffectComponent` 설계 리뷰](24-Revisions/24.95-Pu5hDesignReview.ko.md)
- [24.96 PU5h1 호스트 무리 tick·옮기기·setter 구현 리뷰](24-Revisions/24.96-Pu5h1ImplementationReview.ko.md)
- [24.97 PU5h2 World subsystem·자산 → 실행 설정 구현 리뷰](24-Revisions/24.97-Pu5h2ImplementationReview.ko.md)
- [24.98 PU5h3a `EffectComponent` 뼈대 구현 리뷰](24-Revisions/24.98-Pu5h3aImplementationReview.ko.md)
- [24.99 PU5h3b1 `EffectComponent` 매개변수·소유자 속도 구현 리뷰](24-Revisions/24.99-Pu5h3b1ImplementationReview.ko.md)
- [24.100 PU5h3b2 시스템 쿠킹 처리기·로드 왕복 구현 리뷰](24-Revisions/24.100-Pu5h3b2ImplementationReview.ko.md)
- [24.101 PU5h3c 실효 phase 다시 계산·solo·시간·경계 API 구현 리뷰](24-Revisions/24.101-Pu5h3cImplementationReview.ko.md)
- [24.102 PU5h4 효과 생성 함수·효과 Actor·카탈로그 구현 리뷰](24-Revisions/24.102-Pu5h4ImplementationReview.ko.md)
- [24.103 PU6a 렌더러 자산·binding 설계 리뷰](24-Revisions/24.103-Pu6aDesignReview.ko.md)
- [24.104 PU6a 렌더러 자산·binding 구현 리뷰](24-Revisions/24.104-Pu6aImplementationReview.ko.md)
- [24.105 PU6b cutout 굽기 설계 리뷰](24-Revisions/24.105-Pu6bDesignReview.ko.md)
- [24.106 PU6b cutout 굽기 구현 리뷰](24-Revisions/24.106-Pu6bImplementationReview.ko.md)
- [24.107 PU7a Ribbon·Mesh·Light 렌더러 자산·binding 설계 리뷰](24-Revisions/24.107-Pu7aDesignReview.ko.md)
- [24.108 PU7a Ribbon·Mesh·Light 렌더러 자산·binding 구현 리뷰](24-Revisions/24.108-Pu7aImplementationReview.ko.md)
- [24.109 PU7b Ribbon CPU 정점 자료 설계 리뷰](24-Revisions/24.109-Pu7bDesignReview.ko.md)
- [24.110 PU7b Ribbon CPU 정점 자료 구현 리뷰](24-Revisions/24.110-Pu7bImplementationReview.ko.md)
- [24.111 PU7c Light 모으기 설계 리뷰](24-Revisions/24.111-Pu7cDesignReview.ko.md)
- [24.112 PU7c Light 모으기 구현 리뷰](24-Revisions/24.112-Pu7cImplementationReview.ko.md)
- [24.113 PU7d Mesh 준비 설계 리뷰](24-Revisions/24.113-Pu7dDesignReview.ko.md)
- [24.114 PU7d1·PU7d2 구현 리뷰](24-Revisions/24.114-Pu7d12ImplementationReview.ko.md)
- [24.115 PU7d3a·PU7d3b 구현 리뷰](24-Revisions/24.115-Pu7d3ImplementationReview.ko.md)
- [24.116 PU7d4 구현 리뷰](24-Revisions/24.116-Pu7d4ImplementationReview.ko.md)
- [24.117 PU8 세부 단계·PU8a 포트 기반 설계 리뷰](24-Revisions/24.117-Pu8aDesignReview.ko.md)
- [24.118 PU8a 구현 리뷰](24-Revisions/24.118-Pu8aImplementationReview.ko.md)
- [24.119 PU8b 포트 컴파일 설계 리뷰](24-Revisions/24.119-Pu8bDesignReview.ko.md)
- [24.120 PU8b1 구현 리뷰](24-Revisions/24.120-Pu8b1ImplementationReview.ko.md)
- [24.121 PU8b2 구현 리뷰](24-Revisions/24.121-Pu8b2ImplementationReview.ko.md)
- [24.122 PU8c 포트 근원 풀이·포트 객체 쿠킹 설계 리뷰](24-Revisions/24.122-Pu8cDesignReview.ko.md)
- [24.123 PU8c1 구현 리뷰](24-Revisions/24.123-Pu8c1ImplementationReview.ko.md)
- [24.124 PU8c2 구현 리뷰](24-Revisions/24.124-Pu8c2ImplementationReview.ko.md)
- [24.125 PU8d 설계 리뷰](24-Revisions/24.125-Pu8dDesignReview.ko.md)
- [24.126 PU8d1 구현 리뷰](24-Revisions/24.126-Pu8d1ImplementationReview.ko.md)
- [24.127 PU8d2 구현 리뷰](24-Revisions/24.127-Pu8d2ImplementationReview.ko.md)
- [24.128 PU8e 설계 리뷰](24-Revisions/24.128-Pu8eDesignReview.ko.md)
- [24.129 PU8e1 구현 리뷰](24-Revisions/24.129-Pu8e1ImplementationReview.ko.md)
- [24.130 PU8d2 User 포트 override 재설계 리뷰](24-Revisions/24.130-Pu8d2UserPortOverrideReview.ko.md)
- [24.131 PU8d2b 포트 실행 시험 리뷰](24-Revisions/24.131-Pu8d2bTestReview.ko.md)
- [24.132 PU8e3a 구현 리뷰](24-Revisions/24.132-Pu8e3aImplementationReview.ko.md)
- [24.133 PU8e3b 구현 리뷰](24-Revisions/24.133-Pu8e3bImplementationReview.ko.md)
- [24.134 PU8f1 설계 리뷰](24-Revisions/24.134-Pu8f1DesignReview.ko.md)
- [24.135 PU8f1 구현 리뷰](24-Revisions/24.135-Pu8f1ImplementationReview.ko.md)
- [24.136 PU8f2 설계 리뷰](24-Revisions/24.136-Pu8f2DesignReview.ko.md)
- [24.137 PU8f2 구현 리뷰](24-Revisions/24.137-Pu8f2ImplementationReview.ko.md)
- [24.138 PU8f3 설계 리뷰](24-Revisions/24.138-Pu8f3DesignReview.ko.md)
- [24.139 PU8f3 구현 리뷰](24-Revisions/24.139-Pu8f3ImplementationReview.ko.md)
- [24.140 PU8f4 설계 리뷰](24-Revisions/24.140-Pu8f4DesignReview.ko.md)
- [24.141 PU8f4 World 객체 값 설계 리뷰](24-Revisions/24.141-Pu8f4WorldObjectReview.ko.md)
- [24.142 PU8f4 구현 리뷰](24-Revisions/24.142-Pu8f4ImplementationReview.ko.md)
- [24.143 PU8f5 설계 리뷰](24-Revisions/24.143-Pu8f5DesignReview.ko.md)
- [24.144 PU8f5 구현 리뷰](24-Revisions/24.144-Pu8f5ImplementationReview.ko.md)
- [24.145 PU8g·PU8g1 설계 점검](24-Revisions/24.145-Pu8gDesignSelfCheck.ko.md)
- [24.146 PU8g0·PU8g1 구현 중 정정](24-Revisions/24.146-Pu8g1ImplementationNotes.ko.md)
- [24.147 PU8g0·PU8g1 시험 작성 중 정정](24-Revisions/24.147-Pu8g1TestNotes.ko.md)
- [24.148 PU8g0·PU8g1 빌드·실행 중 정정](24-Revisions/24.148-Pu8g1BuildFixes.ko.md)
- [24.149 PU8g0·PU8g1 구현 리뷰 반영](24-Revisions/24.149-Pu8g1ImplementationReview.ko.md)
- [24.150 PU8g2 DebugDraw 설계 리뷰 반영](24-Revisions/24.150-Pu8g2DesignReview.ko.md)
- [24.151 PU8g2 구현 중 정정](24-Revisions/24.151-Pu8g2ImplementationNotes.ko.md)
- [24.152 PU8g3 StaticMesh 설계 리뷰 반영](24-Revisions/24.152-Pu8g3DesignReview.ko.md)
- [24.153 PU8g3a·PU8g3b 구현 중 정정](24-Revisions/24.153-Pu8g3abImplementationNotes.ko.md)
- [24.154 PU8g3b 구현 리뷰 반영·PU8g3c 기준값](24-Revisions/24.154-Pu8g3bImplementationReview.ko.md)
- [24.155 PU8g3c UV 찾기 구현](24-Revisions/24.155-Pu8g3cImplementation.ko.md)
- [24.156 PU8g3d 편집기·변환기 설계 정정](24-Revisions/24.156-Pu8g3dDesign.ko.md)
- [24.157 PU8g3d 편집기·변환기 구현](24-Revisions/24.157-Pu8g3dImplementation.ko.md)
- [24.158 PU8g4 SkeletalMesh 포트 설계](24-Revisions/24.158-Pu8g4Design.ko.md)
- [24.159 PU8g4a 기반 구현](24-Revisions/24.159-Pu8g4aImplementation.ko.md)
- [24.160 PU8g4b 런타임 1 구현](24-Revisions/24.160-Pu8g4bImplementation.ko.md)
- [24.161 PU8g4c 런타임 2 구현](24-Revisions/24.161-Pu8g4cImplementation.ko.md)
- [24.162 PU8g4d UV 찾기 구현](24-Revisions/24.162-Pu8g4dImplementation.ko.md)
- [24.163 PU8g4e 편집기·변환기 구현](24-Revisions/24.163-Pu8g4eImplementation.ko.md)
- [24.164 PU8g4f 엔진 원본 라이브러리 설계 리뷰 반영](24-Revisions/24.164-Pu8g4fDesignReview.ko.md)
- [24.165 PU8g4f 엔진 원본 라이브러리 구현](24-Revisions/24.165-Pu8g4fImplementation.ko.md)
- [24.166 PU8g4 빌드 반영과 g4c 남은 시험](24-Revisions/24.166-Pu8g4BuildAndTests.ko.md)
- [24.167 PU8g5 CollisionQuery 포트 설계](24-Revisions/24.167-Pu8g5CollisionQueryDesign.ko.md)
- [24.168 PU8g4 첫 전체 시험 반영](24-Revisions/24.168-Pu8g4FirstRun.ko.md)
- [24.169 PU8g5a·g5b CollisionQuery 포트 구현](24-Revisions/24.169-Pu8g5abImplementation.ko.md)
- [24.170 PU8g5c·g5d CollisionQuery 변환기·쿠킹 흐름 시험·엔진 라이브러리 마른 실행](24-Revisions/24.170-Pu8g5cImplementation.ko.md)
- [24.171 PU8h 포트 문제 수집·외부 포트 예제 설계](24-Revisions/24.171-Pu8hDesign.ko.md)
- [24.172 PU8h1 포트 문제 수집 구현](24-Revisions/24.172-Pu8h1IssueCollection.ko.md)
- [24.173 PU8h3 PU8 완료 확인](24-Revisions/24.173-Pu8h3CompletionChecks.ko.md)
- [24.174 PU6c 렌더 데이터 설계 교차 검증](24-Revisions/24.174-Pu6cDesignReview.ko.md)
- [24.175 PU6c1 렌더 장면 입자 행 구현](24-Revisions/24.175-Pu6c1ParticleRows.ko.md)
- [24.176 PU6c2 효과 컴포넌트 장면 연결 구현](24-Revisions/24.176-Pu6c2EffectScene.ko.md)
- [24.177 PU6c3 Sprite 묶음 구현](24-Revisions/24.177-Pu6c3SpriteBatches.ko.md)
- [24.178 대표 병합본 병합 맞춤과 PU6c 첫 시험 고침](24-Revisions/24.178-RepMergeFixes.ko.md)
- [24.179 PU6c4 Sprite 머티리얼 구현](24-Revisions/24.179-Pu6c4SpriteMaterials.ko.md)
- [24.180 PU8h2 예제 플러그인 MousePositionPort 구현](24-Revisions/24.180-Pu8h2MousePositionSample.ko.md)
- [24.181 PU6d 머티리얼 계약 설계](24-Revisions/24.181-Pu6dDesign.ko.md)
- [24.182 PU6d1 리뷰 반영과 PU6d2 렌더러 쿠킹 제외 구현](24-Revisions/24.182-Pu6d2RendererCookOut.ko.md)
- [24.183 PU6d2 리뷰 반영과 PU6d3 static bool 머티리얼 구현](24-Revisions/24.183-Pu6d3StaticSwitchMaterial.ko.md)
- [24.184 PU6e 설계](24-Revisions/24.184-Pu6eDesign.ko.md)
- [24.185 PU6e1–PU6e3a 구현과 리뷰 반영](24-Revisions/24.185-Pu6e3aLevelCheck.ko.md)
- [24.186 PU7e 설계](24-Revisions/24.186-Pu7eDesign.ko.md)
- [24.187 PU7e2 입자 행 자원 묶음 구현](24-Revisions/24.187-Pu7e2ResourceGroups.ko.md)
- [24.188 PU7e3 Ribbon 묶음 구현](24-Revisions/24.188-Pu7e3RibbonBatches.ko.md)
- [24.189 PU7e4a 메시 정보 보강·메시 에셋 찾기](24-Revisions/24.189-Pu7e4aMeshInfo.ko.md)
- [24.190 PU7e4b Mesh 렌더러 상태·메시 목록 풀이·자원 묶음](24-Revisions/24.190-Pu7e4bMeshResources.ko.md)
- [24.191 PU7e5a Ribbon·Mesh 사용 대상 태그·Ribbon static bool·정적 값 새로 고침 확장](24-Revisions/24.191-Pu7e5aRibbonMeshContract.ko.md)
- [24.192 PU7e5b Mesh static bool 머티리얼](24-Revisions/24.192-Pu7e5bMeshStaticSwitch.ko.md)
- [24.193 PU9 GPU 시뮬레이션 계획](24-Revisions/24.193-Pu9Plan.ko.md)
- [24.194 PU9a HLSL 백엔드 설계](24-Revisions/24.194-Pu9aDesign.ko.md)
- [24.195 PU9a HLSL 백엔드 구현](24-Revisions/24.195-Pu9aCode.ko.md)
- [24.196 PU9b1 GPU kernel 컴파일과 형식](24-Revisions/24.196-Pu9b1GpuCompileFormat.ko.md)
- [24.197 PU9g1 포트 GPU 함수 틀](24-Revisions/24.197-Pu9g1PortGpuFunctions.ko.md)
- [24.198 PU9g2 렌더러 정보·MousePosition 포트 GPU 함수](24-Revisions/24.198-Pu9g2InfoPortsGpu.ko.md)
- [24.199 PU9g3a 배열 포트 GPU 읽기](24-Revisions/24.199-Pu9g3aArrayPortsGpuRead.ko.md)
- [24.200 PU9g4 EmitterPropertiesPort GPU 함수](24-Revisions/24.200-Pu9g4EmitterPropertiesGpu.ko.md)
- [24.201 PU10a 시뮬레이션 단계 설계](24-Revisions/24.201-Pu10aSimulationStages.ko.md)
- [24.202 PU10a2 나눔과 반복 정보 근원](24-Revisions/24.202-Pu10a2Split.ko.md)
- [24.203 PU10a2b kernel 단계 함수 설계](24-Revisions/24.203-Pu10a2bKernelStages.ko.md)
- [24.204 PU10a2c 단계 형식 설계](24-Revisions/24.204-Pu10a2cStageFormat.ko.md)
- [24.205 PU11 계획](24-Revisions/24.205-Pu11Plan.ko.md)
- [24.206 PU11a1 컬렉션 컴파일 설계](24-Revisions/24.206-Pu11a1CollectionCompile.ko.md)
- [24.207 PU11a2 컬렉션 런타임 설계](24-Revisions/24.207-Pu11a2CollectionRuntime.ko.md)
- [24.208 시스템 단계의 쓰지 않은 자기 속성 읽기](24-Revisions/24.208-OwnAttributeReads.ko.md)
- [24.209 PU11a2 World 컬렉션 값·Sparks·자산 새 판 구현 리뷰](24-Revisions/24.209-Pu11a2ImplementationReview.ko.md)
- [24.210 PU11a2 첫 시험에서 나온 고침](24-Revisions/24.210-Pu11a2FirstTestFixes.ko.md)
- [24.211 불 장면 불꽃 값 고침](24-Revisions/24.211-CampfireFlameValues.ko.md)
- [24.212 불 장면 불꽃 flipbook](24-Revisions/24.212-CampfireFlameFlipbook.ko.md)
- [24.213 PU11a3 머티리얼 컬렉션 연결 설계](24-Revisions/24.213-Pu11a3Design.ko.md)
- [24.214 PU11b1 효과 채널 핵심 설계](24-Revisions/24.214-Pu11b1Design.ko.md)
- [24.215 PU11c1 채널 포트 CPU 설계](24-Revisions/24.215-Pu11c1Design.ko.md)
