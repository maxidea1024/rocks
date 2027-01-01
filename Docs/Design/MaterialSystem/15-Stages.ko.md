# 머티리얼 시스템(MaterialSystem) 설계

## 15. 단계와 완료 기준

### 15.1 선행 작업

| 선행 | 담당 문서 | 막는 단계 | 이유 |
|---|---|---|---|
| SH1(워커·전처리기·두 층 키·너겟) | 셰이더 시스템 | MS2 | 생성 원문을 컴파일해 검증 |
| SH2(리플렉션 정규화·워커 규칙 검사·P14 셰이더 타입) | 셰이더 시스템 | MS2·MS4 | 7.2절 규칙 검사, pass 셰이더 타입 |
| SH3·P7(파라미터 구조체·`ShaderParameterLayout`) | 셰이더 시스템 | MS2c | 동적 layout 형식(결정 MD3). 데이터 형식 `ShaderParameterLayout`(ShaderCore, SH2a2 손 표)은 이미 있어 MS2c가 그 형식을 낸다. MetaCompiler(P7)는 C++ 쪽 생성만 바꾸므로 MS2c를 막지 않는다 |
| 셰이더 결정 4(파라미터 선언, 2026-11-18 MetaCompiler 방식으로 확정) | 셰이더 시스템 13·15절 | MS2 | MD3의 `ShaderParameterLayout` 데이터 형식(MSR4) |
| `ShaderParameterLayout` 확장(16절 MSR14): 이름을 소유하는 builder, 텍스처·샘플러 자원 slot 표, 머티리얼별 layout을 job 키 8행·라이브러리 항목에 넣는 경로 | 셰이더 시스템 13절 | MS2c | 지금 헤더는 cbuffer 멤버만 있고 정적 수명 목록이다(`ShaderParameterLayout.h`, `ShaderType.h:113`) |
| 셰이더 타입의 공급 기능 선언과 traits를 받는 거르기(16절 MSR15·MRB9) | 셰이더 시스템 12.2절·RenderBase 10.2절 | MS2b(MS-T13) | 지금 거르기 서명에 traits가 없다(`ShaderType.h:87–89`). 없으면 MS-T13은 MaterialCompiler 시험용 거르기로만 한다 |
| P6b(TargetProfile·라이브러리 묶음 id) | 셰이더 시스템 | MS3 | 셰이더 집합 쿠킹 |
| 셰이더 시스템 개정 MSR1–MSR11(16절) | 셰이더 시스템 | 각 단계 | |
| A1–A4(AssetRuntime·ProjectLayout·에셋 너겟·Cooker) | 에셋 시스템 | MS3 | 에셋·너겟·쿠킹 |
| A5(텍스처 에셋) | 에셋 시스템 | MS3 | 텍스처 파라미터 |
| NG0–NG3(문서 모델·Record 바이트 속성 GD23·`GraphMutator`·조각 codec·migration·고아 핀) | [노드 그래프](../NodeGraph/README.ko.md) | MS1 | 그래프 데이터·노드 속성 저장·migration |
| RB3–RB5(셰이더 집합·바인딩·상수 블록·정점 입력 타입) | 렌더 기반 | MS4 | 실행 시 바인딩 |
| Renderer 스펙 14절 계약(개정 3)과 MRD1–MRD12 처리(Renderer 14.7절) | Renderer | MS2(계약)·MS4(구현) | 생성 원문 계약 |
| Renderer RS0(Unlit base pass·depth prepass)·RS2(Deferred) | Renderer 17.2절 | MS4(RS0), MS-T6(RS2) | 렌더 연결과 두 경로 기준 영상. 반대로 Renderer RS0은 MS1–MS3과 MS4의 렌더 상태 부분을 선행으로 둔다(Renderer 17.1절) |
| TextureStreaming 바인딩 snapshot | 텍스처 스트리밍 | MS4 | 텍스처 handle 해석 |
| 정점 입력 타입 선언의 장치 없는 위치(16절 MRB8) | 렌더 기반 | MS3 | 쿠커의 거르기 |

### 15.2 단계

| 단계 | 내용 | 완료 기준 | 계획 대응 |
|---|---|---|---|
| MS1a | MaterialSchema 기반: 핀 타입 표(5.3절), 머티리얼 노드 정의 형식(단계·capability·문맥 기능·상태·선행 ID, 19.2·19.3절)과 등록표(엔진·플러그인 공용, 19.7절), `GraphSchema` 구현, 출력 노드(5.6절)와 `CreateDefaultNodes`, `NormalizeSemanticNode`(5.5절), `RegisterMaterialAttribute`(19.12절) | 화면 편집의 semantic hash 불변(배치는 문서 밖), 모르는 노드 속성 바이트 보존, 노드 등록 해제의 lease 해제, 가짜 플러그인 등록·해제, 속성 표 등록·해제. 저장/재열기 왕복은 그래프 필드가 생기는 MS3b에서 본다 | MAT0 |
| MS1b | 19장 노드 정의 전부(상태 "구현"·"TODO" 297개): 핀·속성 struct(리플렉션, 에셋 참조는 19.4.3절 형식)·메뉴·migration 자리, 문맥 값 표(19.3.2절), 단일 원본 `MaterialNodeCatalog.json`과 policy 검사(19.2.2절) | MS-T12 (a), policy 검사 | MAT0 |
| MS2a | MaterialCompiler 기반: IR(6.2절)·분석·최적화·HLSL 생성 골격(7.3절 진입점 함수와 정의 — 표면 함수는 Renderer `SurfaceAttributes` 계약대로, custom·previous 진입점은 MS2b·MS2d가 채움)·`MaterialCommon.rsh`; 상수·수학·`DynamicBranch`·`Operator`·이름 있는 재경유·출력 노드 스칼라 핀 lowering | MS-T1·T2·T3, V1·V2·V4·V5·V7·V8·V11·V12 음성 대조 | MAT0 |
| MS2b | 문맥 값 표 전부(19.3.2절)와 진입점별 사용 정의(19.3.1절)·previous 문맥(19.3.5절)·좌표·벡터·공간 변환·미분·스위치(19.3.4절 해석 시점별)·보간기·파티클·하늘·데칼 등 공급 노드 | MS-T3·MS-T13, V6·V15 음성 대조 | MAT0–MAT1 |
| MS2c | 텍스처·파라미터·상수 식 프로그램(9.4절)·동적 layout(MSR14 뒤)·scene·깊이 노드; TODO 노드와 속성 TODO의 `PrerequisiteMissing`(19.2.1절 — static 해석·DCE 뒤) | MS-T3·MS-T7(GPU readback은 MS4)·MS-T10, V9·V10 음성 대조, MS-T12 (b)의 MS2c 범위 | MAT0–MAT2 |
| MS2d | 표면: BSDF 노드·표면 연산을 closure 하나로 접기(MD1)·대표 노멀(19.3.3절)·`SurfaceFromShadingModel`·영역별 표면·추가 출력 노드·custom 출력 진입점(6.11절 — `SurfaceFromAttributes`는 MS2e로 옮김) | MS-T3, 접기 규칙 골든, MS-T12 (b)의 MS2d 범위(`MaterialCacheOutput`·`SurfaceToon`) | MAT0·MAT4 |
| MS2e | 함수·레이어·속성: `MaterialSourceProvider`(19.4.2절), 함수 펼치기·scope(9.2절)·레이어 결합·Make/Break/Get/Set/Blend Attributes·`Blend`·`Aggregate`(MaterialAttributes 종류)·`SurfaceFromAttributes`(MS2d에서 옮김)·다른 머티리얼 참조 | MS-T9(메모리 provider), V3·V14 음성 대조 | MAT2–MAT3 |
| MS2f | 고급·보조: 임의 HLSL(7.5절)·노이즈 전 종류·Sobol·색 변환·Fresnel·BumpOffset·RotateAboutAxis 등 | MS-T3, V13 음성 대조 | MAT1–MAT2 |
| MS2 완료 | MS2a–MS2f 전부 | MaterialCompiler 시험용 pass 셰이더(정점·픽셀, 공급 표지 전부·없음 두 퍼뮤테이션 — 7.8절)로 머티리얼 모음의 생성 원문이 엔진 컴파일 프로필 모든 형식에서 컴파일·워커 규칙 검사 통과. 시험 정점 입력 타입은 MRB3(정점 입력 `.rsh` 인터페이스) 때, Renderer pass가 생기면 그 조합도 같은 시험에 든다. 셰이더 값 대조는 MS4(GPU 시험 장치) | MAT0 |
| MS3a | Material 에셋 모듈 골격: `MaterialBase`(Abstract)와 `Material` 클래스만, 필드 없음(4.2절 필드는 MaterialSchema·MaterialRuntime이 있어야 하므로 MS3에서 더한다). 의존은 AssetRuntime뿐(3.2절의 MaterialSchema·MaterialRuntime 의존은 MS3에서 더한다). 메시 슬롯(`ObjectRef<MaterialBase>` — MeshAnimationAssets 4.3절)이 참조할 타입이 MS1·MS2보다 먼저 필요해서 앞당긴다(사용자 결정 2026-11-23 "Material 에셋 클래스만 먼저 만들어"). `MaterialInstance` 등 나머지 클래스는 MS3·MS6 | 두 클래스 등록, `Material`이 `MaterialBase`·`Asset`으로 판정됨(`ObjectRef<MaterialBase>` 대입 조건), `MaterialBase`가 추상이라 만들 수 없음, 에디터 패키지 저장·로드·재저장 왕복. **구현**(2026-11-23 — 모듈 `Engine/Source/Runtime/Material`, `RegisterMaterialTypes`, 시험 `Material_*`) | MAT0 |
| MS3b | 에셋 클래스 제대로(사용자 지시 2026-11-25 "타입만 임시로 선행 … 이젠 제대로"): 클래스당 파일로 나눔(이동 커밋), `MaterialBase`·`Material`·`MaterialInstance` 필드(4.2절, 19.9–19.11절 — `MaterialTraitsDesc`·`MaterialTraitOverrides`·파라미터 override·사용 대상·profile·물리 재질 TODO 필드), `graph : MaterialGraph` 필드와 MaterialSchema 의존. `MaterialFunction`·`MaterialFunctionInstance`·`ParameterCollection`도 같은 단계에서 필드까지 | 리플렉션 등록, 에디터 패키지 저장·로드·재저장 왕복, Hard·Build 참조 보고(4.4절), TODO 필드의 기본값 아닌 값 진단 | MAT0 |
| MS3 | MaterialCook(MS3b 클래스 위): 번역 너겟·job 목록·쿠킹 데이터·라이브러리 항목·퍼뮤테이션 보고. 묶음 MS3c–MS3g는 12.8절 | MS-T4·T5, 원본 없이 쿠킹 데이터만으로 로드, 부분 쿠킹(함수 변경의 역의존만) | MAT0–MAT2 |
| MS4 | MaterialRuntime + Renderer 연결: 렌더 상태·상수 식 실행·상수 블록·텍스처 handle·기본 머티리얼·두 렌더 경로 | MS-T6·T7·T8, 계획 MT03 | MAT1 |
| MS5 | 에디터 지원(E1–E14): CompileCoordinator·PreviewSession·노드 미리보기·hot reload·통계 | 계획 MT04·MT05·MT07·MT09 | MAT1–MAT2 |
| MS6 | 함수·Attributes·컬렉션·인스턴스 static 변형·Dynamic Bool·Component Mask. 사용자 aggregate(`MaterialAggregate`·Aggregate UserDefined — MPQ-MaterialAggregate, 6.12절 개정 88) | 계획 MT06(함수·인스턴스), MS-T9 | MAT2 |
| MS7 | 레이어 스택·레이어 인스턴스(머티리얼 — 12.10절). SF2(반투명 블렌드 모드)·DeferredDecal·PostProcess·UserInterface 영역은 번역·쿠킹 기반이 MS2·MS3에서 끝났고(개정 76) 남은 pass·기준 영상은 Renderer·엔진 셰이더·UI 단계 몫 | 계획 MT06(레이어), 12.10절 MS7 시험. 영역별 기준 영상은 Renderer RS5·RS7·SL7·SL8·UW4u | MAT3 |
| MS8 | SF3 표면(고급 shading model preset·slab 직접 입력·표면 연산 — 번역·쿠킹은 MS2d에서 끝, 12.11절 개정 79). 남은 profile 에셋·toon은 렌더러 단계 | 기준 영상(Renderer RS9), GLES Deferred 거르기(결정 RN4) | MAT4 |
| MS9 | SF4 여러 closure 저장, Hair(P3). LS1 끝(LS1a 표면 연산 한도 — 6.11절 개정 82, LS-G3 Blendable 완전 단순화 — 개정 83, Adaptive 예산 루프·저장 배치 결과 — 개정 84). 남은 closure 여럿 내보내기는 렌더 LS2와 함께 | 필수 후속 [LayeredSurface](../LayeredSurface.ko.md)(LS1은 SF3 뒤)·계획 11.1절 P3 gate 판정 | 필수 후속 |
| MS10 | 핀 UE 표시 이름의 빈틈(UnrealExchange UXR13, 19.13.3절 개정 81): 정적 핀 표시 이름을 동적 핀 함수가 속성·연결에 따라 바꿈(`PinList::SetDisplayName`), Operator 27번째부터 "Input <n>" | 노드마다 속성·연결 값별 표시 이름 시험(UE GetInputName과 같은 글자), 키·순서 불변 | — |
| MS11 | 결과 노드 UE 핀(5.6.1절 개정 146 — 사용자 보고 2026-12-19): MS11a 스키마(`Material.Output` 30핀 UE 순서·기본값, `MaterialOutputPins.h` 핀 테이블·툴팁·`IsMaterialOutputPinVisible`·`IsMaterialOutputPinActive`·`MaterialOutputPinDisplayName`·`MaterialShadingModelsForDomain`·`MaterialGraphShadingModels`, 값 상자 여부). MS11b 번역(Surface 미연결 고전 핀 숨은 변환, 표면 먼저 번역한 shading model 집합으로 활성 판정, 속성 집합의 Surface 핀, V5를 공개 판정 하나로, 영역별 고전 대응, Normal·연결 비트·Volume extinction 규칙, 번역 너겟 버전·golden 갱신). MS11a·b는 한 번에 push. MS11d MaterialSample의 고전 핀 머티리얼은 UE와 같이 읽지 않음으로 닫음(개정 150 — 구현 없음). MS11c 알림(Strata 화면, UnrealExchange 단순화 후속) | 판정 함수: UE 표와 같은 값(영역 6 × 블렌드 모드 × shading model × Surface 연결 × 속성 집합 — UE 함수에서 옮긴 기대 테이블), 표시 이름(shading model 겹침 " or " 포함)·Refraction 꼬리. 번역: 고전 핀만 연결한 그래프 = 같은 값의 `SurfaceFromShadingModel` 그래프와 같은 IR 결과, 기존 Surface 그래프 결과 불변, 비활성 핀 V5 경고, 속성 집합 + Surface 핀, Volume(extinction saturate 없음)·LightFunction·UI 고전 핀, PostProcess 알파 → Opacity, DeferredDecal 블렌드 모드별 + 쓰기 마스크(연결 핀만), `tangentSpaceNormal` 끔 → 정점 노멀, PreintegratedSkin, 인스턴스 덮어쓰기 traits, Surface + Unlit BSDF → AO 비활성 | — |
| MS12 | sparse volume texture(`MPQ-SparseVolumeTexture` 해소 — 6.14절 개정 152, Renderer 48.10절·47.5g절 6 요청): MS12a1 참조 역할·노드 참조 선언, MS12a2 머티리얼·레이어 SVT 표·인스턴스 override 형·동기화·인스턴스 해석·첫 SVT 파라미터 함수(HV8b), MS12b IR 종류 7·연산 넷·노드 넷 lowering·주소 모드 사실·선행 해제·HLSL 생성·샘플러 셈, MS12c artifact 번호·render cache SVT 표·장면 연결 id·DynamicMaterialInstance·UI 거부(b·c는 함께 push) | 6.14절 10항 시험, 렌더 Sandbox GPU 값 대조(48.10절 6) 뒤 머티리얼 장면 SVT self-test | — |
| MSC | 머티리얼 쇼케이스(20장 — SC1–SC5): Sandbox에서 지금까지 구축한 머티리얼 기능을 전시대로 보인다 | 20.7절 |
| PCV1 | 컬렉션의 World 값(9.8절): `ParameterCollectionSubsystem`, 펼친 값의 이름, 알림, 다시 저장 | 9.8절의 시험 목록. 선행 없음. Plume PU11a3이 기다린다. 코드와 시험은 있고 빌드와 실행은 묶음을 기다린다(2027-01-01) |
| PCV2 | 9.9절: layout 서명, 머티리얼이 가진 기본값과 장면이 가진 World 값, 이름으로 묶기, 값이 바뀐 장면의 캐시 | 9.9절 시험. 패키지만 다시 쿠킹한다. 코드와 시험은 있고 빌드와 실행은 묶음을 기다린다(2027-01-01) |
| PCV2b | UI 머티리얼과 노드 미리보기의 컬렉션(9.10절, b1–b3) | 위젯이 속한 World의 값으로 그려짐, 미리보기는 기본값 |
| PCV3 | Sparks API(9.8절 "Sparks") | 스크립트에서 이름으로 읽고 쓰고 되돌림. 알림은 주지 않는다(UE도 C++에만 있다). 코드와 시험은 있고 빌드와 실행은 묶음을 기다린다(2027-01-01) |
| PCV4 | Sandbox 장면 `PC`(9.9절) | 컬렉션 값을 바꾸면 여러 머티리얼이 그 프레임에 함께 바뀜(화면 확인). 코드와 에셋의 소스는 있고 임포트와 실행은 묶음을 기다린다(2027-01-01) |

### 15.3 시험

| ID | 시험 | 판정 |
|---|---|---|
| MS-T1 | 같은 그래프 같은 바이트: (a) 같은 파일 두 번 번역 (b) 노드 저장 순서만 섞은 파일 (c) Windows·macOS (d) 작업 디렉터리·locale 변경 | 생성 원문·layout·상수 식·번역 너겟 값·쿠킹 패키지 byte 동일 |
| MS-T2 | 화면 편집만(노드 이동·주석·재경유 추가) | semantic hash 불변, 번역·job 0개 |
| MS-T3 | 골든 원문 | fixture 그래프의 생성 원문이 저장된 기대 원문과 같음(생성 규칙 변경은 처리기 버전과 함께 기대 원문 갱신) |
| MS-T4 | 퍼뮤테이션 수 | fixture 머티리얼 묶음 × 엔진 기본 프로필의 축별 수·job 수가 기대 표와 같음. 사용 대상 축소·품질 공유·static 변형 공유가 수를 줄이는지 확인 |
| MS-T5 | 너겟 무효화 | 그래프·함수·컬렉션 layout·static 값·노드 lowering 버전·프로필을 하나씩 바꾸면 번역 너겟 미적중. 파라미터 기본값(scalar·vector·텍스처)·컬렉션 값·화면 데이터·사용 대상만 바꾸면 번역 너겟 적중(기본값은 cookKey만, 사용 대상은 job 목록과 cookKey만 바뀐다) |
| MS-T6 | 기준 영상 | 같은 머티리얼 fixture를 Deferred·Forward+로 그린 결과가 Renderer가 정한 허용 오차(채널 ±8·2%로 시작, Renderer RS2 (a)·14.7절 MRD10) 안. backend별 결과가 D3D12와 셰이더 시스템 self-test 허용 오차(채널 ±8·2%) 안 |
| MS-T7 | 상수 식 | 상수 식으로 계산한 상수 블록 값과, 같은 식을 셰이더 안에서 계산한 값의 차이가 허용 오차 안(GPU readback) |
| MS-T8 | 대체 | 사용 대상이 빠진 조합·서명 불일치·라이브러리 항목 누락에서 기본 머티리얼로 그리고 진단 1회 |
| MS-T9 | override 보존 | 파라미터 이름 변경·레이어 순서 변경·함수 반복 호출에서 override가 키로 보존되고 서로 덮지 않음 |
| MS-T10 | 텍스처 예산 | (pass, 퍼뮤테이션, 형식)별 예산(Renderer 7.4절)을 넘는 머티리얼이 그 조합에서만 쿠킹 오류이고, 진단에 상한·사용 수·pass·퍼뮤테이션·형식이 나옴. 같은 머티리얼이 데스크톱 형식에서는 쿠킹되고 GLES 형식에서만 오류인 fixture를 포함 |
| MS-T11 | 사용 대상 유도 | 메시를 추가한 뒤 부분 쿠킹하면 그 메시가 쓰는 머티리얼의 cookKey가 바뀌어 다시 쿠킹되고, 전체 쿠킹과 결과가 같음 |
| MS-T12 | 노드 목록 대조(19장) | (a) 등록된 엔진 노드 정의(id·상태·선행·범주)가 단일 원본 `MaterialNodeCatalog.json`(19.2.2절)의 "구현"·"TODO" 행과 같음 (b) "TODO" 노드와 값을 넣은 속성 TODO마다 lowering이 그 선행 ID의 `PrerequisiteMissing`을 노드 위치로 내고, static 해석·DCE로 빠진 노드는 진단이 없음 (c) "구현" 노드마다 골든 원문 fixture가 하나 이상 있음 |
| MS-T13 | 문맥 공급 기능(19.3절) | (a) 생성 파일의 `MATERIAL_<진입점>_USES_*`가 진입점이 실제로 쓰는 기능과 같음(쓰지 않는 기능은 정의 없음) (b) 영역 밖 값은 V6, 단계 밖 값은 V4, 형식 등급이 값의 최소 등급보다 낮은 조합은 거르기에서 V6 (c) 기능을 공급하지 않은 pass와의 조합은 UE 기본값으로 컴파일되고 쿠킹 보고서에 정보로 남음(결정 MD15 — 오류가 아니다), 공급한 pass는 칸 값을 읽음 |

계획 14.9절 MT01–MT10은 위 단계의 완료 기준으로 그대로 쓴다(MT01 → MS1, MT02 → MS2, MT03 → MS4, MT04·MT05·MT07·MT09 → MS5, MT06 → MS6·MS7, MT08 → MS2·MS3, MT10 → MS1·MS5).

### 15.4 측정

| ID | 측정 | 쓰는 곳 |
|---|---|---|
| MM1 | 번역 시간(p50·p95, 노드 수별) | 11.2절 번역을 메인 프로세스 작업으로 둘지 |
| MM2 | 상수 식 평가 비용(인스턴스 수·프레임당 변경 수) | 9.4절 병렬 평가 |
| MM3 | GLES highp 전용의 성능 비용 | 13절 half 미지원 영향 |
| MM4 | 머티리얼당 job 수·쿠킹 시간(대표 프로젝트) | 8.5절 상한 기본값 |
| MM5 | 대표 콘텐츠의 머티리얼 텍스처 수 분포 대 GLES 형식의 (pass, 퍼뮤테이션)별 예산(Renderer 7.4절 합계 13–15 조합), 16장을 넘는 머티리얼 비율 | 모바일 형식 오류 비율, 공유 샘플러(MSR13) 시점(10.4절 D3) |
