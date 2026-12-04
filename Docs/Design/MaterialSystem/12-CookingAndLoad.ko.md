# 머티리얼 시스템(MaterialSystem) 설계

## 12. 쿠킹과 에셋 너겟, 실행 시 로드

### 12.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 셰이더 맵 id | 머티리얼 Guid·경로 hash, 품질·feature level, 용도, static 값, 참조 함수·컬렉션, 셰이더·pipeline·vertex factory 의존(원문 hash 포함), 텍스처 참조·include·기본 속성 override·외부 코드 hash, 번역기 종류, 코드 형식, Substrate 설정, 플랫폼 layout | `RE/Public/MaterialShared.h:1304–1401`, 기록 `RE/Private/Materials/MaterialShader.cpp:1692–1834` |
| DDC 키 | `"MATSM_"` + 파생 데이터 버전 Guid + 셰이더 형식·버전 + 셰이더 맵 id + 셰이더 타입별 환경 hash + 속성 정의 + GBuffer 키 + 번역기 버전 | `MaterialShader.cpp:207–219, 256–317`, 버킷 `:320–324` |
| 번역 결과 캐시 | 별도 버킷 `"MaterialTranslation"` | `RE/Private/Materials/HLSLMaterialTranslator.cpp:209–212` |
| 쿠킹 | 플랫폼×품질별 리소스를 만들어 셰이더 맵을 패키지에 직렬화. 셰이더 라이브러리가 켜져 있으면 코드는 라이브러리로 보내고 hash만 기록 | `RE/Private/Materials/Material.cpp:2684–2720`, `RE/Private/Materials/MaterialShared.cpp:1514–1590`, `RC/Private/ShaderMap.cpp:309–331` |
| 실행 시 로드 | 라이브러리에서 hash로 코드를 읽거나 인라인 코드 | `RC/Private/ShaderMap.cpp:344–372` |
| PSO 미리 준비 | 셰이더 맵이 준비된 뒤 vertex factory마다 PSO 초기화 정보를 모은다 | `MaterialShared.cpp:3315–3348` |

### 12.2 번역 너겟

번역 처리기(MaterialCook)의 너겟이다. AssetSystem 9절 공통 규칙을 따른다.

| AssetSystem 9절 항목 | 번역 너겟 |
|---|---|
| 형식 버전, 처리기 Guid·버전 Guid | 번역 처리기. IR·생성 규칙이 바뀌면 처리기 버전 Guid를 바꾼다 |
| 외부 도구 | 없다(번역은 도구를 쓰지 않는다) |
| 결정적 수학 버전 | 상수 접기(6.5절)가 쓰므로 넣는다 |
| 툴체인 지문 | 공통 규칙대로 넣는다 |
| 에셋 TypeId | `Material`(static 변형도 — 번역 값은 에셋과 무관하다, 개정 71) |
| 입력 bulk | 그래프 semantic hash(5.5절, 파라미터 기본값·기본 텍스처 AssetId 제외) |
| 설정 전체 | 기본 속성(`MaterialTraitsDesc`, 인스턴스 사슬 override를 합친 값), 정규화한 static 값 목록(사슬 합침, 키 순), 번역 대상 `MaterialTranslationTarget` 정규 바이트 전체(품질·형식 사실·샘플러 상한·프로필 기능 — 12.8절), custom 속성 표 서명(등록 순서 무관 정렬), 노드 타입별 (NodeTypeId, schemaVersion, lowering 버전) 정렬 목록(루트 그래프와 펼친 함수·레이어 그래프 전부에 쓰인 것), `MaterialCommon.rsh` 계약 버전. 사용 대상은 넣지 않는다(8.4절) |
| 대상 프로필과 출력 설정 | 프로필 id·출력 설정은 넣지 않는다 — 번역이 읽는 프로필 값은 모두 번역 대상 바이트에 들어간다(텍스처 너겟이 결과에 닿지 않는 칸을 고정하는 것과 같은 규칙) |
| 의존 입력 | (역할 문자열, AssetId, 의존 키) 정렬 목록(역할: Function·Material·ColorCurve·CurveAtlas·Collection·Texture). 의존 키: 함수 = SHA-256(함수 그래프 semantic hash, usage, 표시 이름, 그 함수의 의존 목록 — 중첩 의존이 재귀로 든다), 함수 인스턴스 = SHA-256(override 정규 바이트, 부모 함수 키), MaterialSample 대상 머티리얼 = (그래프 semantic hash, 표시 이름 — snapshot에 기본 속성이 없어 번역이 읽지 않는다), 컬렉션 = layout 서명(base 사슬 포함), 색 커브 = 커브 내용 정규 바이트의 SHA-256(네 채널 키·조정), 커브 atlas = 행 AssetId 목록의 SHA-256, 텍스처 = (참조한 노드 id·속성 경로, AssetId, `MaterialTextureFacts` 정규 바이트) — 파라미터 노드의 기본 텍스처 필드만 AssetId 없이 사실로(기본 텍스처를 사실이 같은 텍스처로 바꾸면 적중한다, MS3d1 정정). static 변형은 루트 머티리얼(역할 Root)의 그래프 semantic hash와 의존을 넣고, 중간 인스턴스의 정체성은 넣지 않는다. AssetSystem 9절의 "같은 처리기 build key"를 일반화한다(16절 MAS6). **구현(MS3c)**: 재귀 키 대신 모은 닫힘 전체를 (역할, AssetId) 순 평평한 목록으로 쓴다 — 함수의 함수·커브까지 같은 목록에 들어 무효화 결과가 같다. 텍스처 역할은 목록에서 빼고 참조 위치 목록(그래프 asset·노드 id·필드 순 정렬)이 대신한다 |

값(`.rnug` 부분 — 구현 part 번호, 12.8절 MS3c·MS3d2):
0. 머리(형식 버전 2, part 수 15, 진단 수)
1. 생성 원문(`/Engine/Generated/Material.rsh` 텍스트)
2. 상수 블록 layout 표(float4 수·멤버)
3. 상수 식 프로그램과 파라미터 표(기본값 0 — 처리기가 노드 hook으로 채운다)
4. 텍스처 slot 목록(출처·정체·종류·샘플러 출처 — 기본 텍스처 AssetId는 넣지 않는다, 4.5절)
5. `MaterialShaderTraits`
6. 텍스처 sampling scale 표(12.5절 — MS4까지 빈 목록)
7. 원문 위치 지도(7.6절)
8. 통계(IR 값 수)
9. IR hash
10. 진단(경고·정보)
11. `userSceneTextures`
12. `consultedTarget`
13. 파라미터 출처(수 파라미터·파라미터 텍스처마다 `ParameterKey`·이름 — 정체 순)
14. 컬렉션(모듈 순 — AssetId·float4 수)

샘플 종류는 사용마다 Texture 값에 있고, 논리 크기 사용은 프로그램에서 유도하고, 전체 상주 표지는 MS4다.

### 12.3 셰이더 job

- MaterialCook이 8.2절 축으로 job 목록을 만든다: 통과한 (static 변형, 품질 수준, pass 셰이더 타입, 퍼뮤테이션, 정점 입력 타입, 형식)의 단계마다 셰이더 시스템 job 하나다. 정점 입력 타입은 선언 ∪ 유도 사용 대상(8.4절)이다.
- job 키는 셰이더 시스템 10절 그대로다. 생성 원문은 전처리 결과(7항)에 들어가고, 머티리얼 layout 서명은 8항에 들어간다.
- 같은 pass 원문·같은 생성 원문이면 머티리얼이 달라도 job 키가 같아 너겟을 공유한다.

### 12.4 쿠킹 데이터

| 위치 | 내용 |
|---|---|
| 머티리얼 패키지(쿠킹) | 머티리얼 파라미터 표(`ParameterKey`·이름·기본값 — 인스턴스 평탄화의 바탕), `MaterialArtifact` 목록(번역 결과(artifact 정규 byte)가 같으면 한 항목, (형식 id, 품질) → 항목 번호 표): 셰이더 집합 id, `MaterialShaderTraits`, layout 표·서명, 상수 식 프로그램, 파라미터·텍스처 slot(텍스처·컬렉션은 Material의 Hard 참조 필드 번호), sampling scale 표(MS4) — 12.8절 MS3d2 |
| 인스턴스 패키지(쿠킹) | 부모 Hard 참조와 override 배열 그대로(개정 68 — UE MIC처럼 쿠킹은 평탄화하지 않고 로드 때 `ResolveMaterialInstanceParameters`가 부모 사슬로 푼다, 12.9절). static 변형이면 자기 파라미터 표·artifact·(형식, 품질) 표를 `staticPermutation`에 담는다(MS6b2 — 12.9절) |
| 프로젝트 셰이더 라이브러리(형식마다) | 머티리얼 셰이더 항목(8.6절 조회 키 → 코드 SHA). 셰이더 시스템 12.3절 프로젝트 라이브러리이며 묶음 id 열(RenderBase SX5)로 셰이더 집합을 묶는다 |
| 쿠킹 보고서 | 머티리얼별 퍼뮤테이션 수와 증감(8.5절) |

셰이더 코드는 패키지에 넣지 않는다. 패키지는 셰이더 집합 id만 가진다. UE의 "라이브러리가 켜졌을 때 hash만 기록"과 같은 구조를 항상 쓴다.

**쿠킹 품질 수준.** TargetProfile에 쿠킹할 머티리얼 품질 수준 목록을 둔다(기본 하나, 16절 AS4). 실행 중 품질 전환은 쿠킹한 수준 안에서만 된다.

### 12.5 텍스처 sampling scale(TextureStreaming T4)

TextureStreaming 결정 T4는 "머티리얼 컴파일러가 생기면 셰이더 빌드 결과로 공급"한다고 남겼다. Rocks는 IR 분석으로 정한다.
- 텍스처 샘플의 UV 식이 `TexCoord(i) × k + b`(k·b가 `Constant` 또는 `Static`)이면 (채널 i, scale |k|의 최대 성분)이다.
- k가 `Uniform`이면 기본값으로 계산한 scale과 "파라미터 의존" 표지를 둔다. 실행 중 값이 바뀌면 렌더 상태가 상수 식으로 다시 계산해 스트리밍에 알린다(측정 뒤 필요 여부 결정, 후속).
- 그 밖(world 좌표 UV·임의 식)은 "알 수 없음"이다. 텍스처 샘플 노드의 명시 scale 속성을 쓰고, 없으면 TextureStreaming의 보수적 상한 규칙(계획 9.5절 "동적 UV")을 따른다.
- 출력: 텍스처 slot마다 (UV 채널, scale, 출처: 정적·파라미터·명시·알 수 없음).
- UE는 에디터에서 debug view 셰이더로 그려 재서 `TextureStreamingData`에 저장한다(`RE/Public/Materials/MaterialInterface.h:200–211, 422`, `RE/Private/Materials/MaterialInterface.cpp:2453`, `RE/Private/DebugViewModeHelpers.cpp:337`). 측정 경로의 세부는 미확인이다. Rocks는 GPU 없이 결정적으로 계산할 수 있는 IR 분석을 먼저 쓴다.

### 12.6 실행 시 로드

1. AssetRuntime이 머티리얼 패키지를 로드한다(CPU ready). 텍스처·컬렉션·부모는 Hard 참조로 함께 로드된다.
2. `Material` 모듈이 `MaterialArtifact`로 `MaterialRenderState` 생성 요청을 렌더 lane에 보낸다(Render ready 단계, AssetSystem 3절 "Render ready 계약").
3. 렌더 lane의 MaterialRuntime이 셰이더 라이브러리에서 그 셰이더 집합 id 항목을 연다. 장치 셰이더는 처음 쓸 때 만든다(RenderBase 9.2절).
4. 열 때 layout 서명을 대조한다. 다르면 `IncompatibleCook`이고 기본 머티리얼로 대체한다(11.3절).
5. 그리기에서 (pass, 정점 입력 타입) 조합이 집합에 없으면 그 조합만 기본 머티리얼로 대체한다(11.3절).
6. 인스턴스는 가장 가까운 static 변형 조상(자기 포함 — 없으면 루트)의 셰이더 집합을 공유하고 자기 상수 블록을 가진다(12.9절 MS6b 5·9항 — `ResolveMaterialInstanceParameters`의 `artifactOwner`).

**PSO 미리 준비**는 후속이다. RenderBase 9.7절 `PipelinePrewarm`에 (머티리얼 셰이더 집합, 정점 입력 타입, pass) 목록을 넘기는 형태로 둔다(16절 MRB6). UE는 셰이더 맵이 준비된 뒤에만 PSO를 모은다(12.1절).

### 12.7 결정성

- 번역 너겟 값과 쿠킹 머티리얼 패키지는 같은 도구 빌드에서 호스트와 무관하게 같은 바이트다(AssetSystem 10절). 6.6절 규칙과 상수 접기 규칙(6.5절)이 이것을 보장하고, 패키지에 들어가는 셰이더 집합 id는 번역 결과 내용 hash라 호스트별 값이 섞이지 않는다(8.6절).
- 셰이더 job 결과의 호스트 사이 동일성은 셰이더 시스템 10절 측정(S3)을 따른다.

### 12.8 MS3 구현 세부(묶음)

MS3(15.2절)은 다섯 묶음으로 나눈다. 묶음마다 교차 리뷰(두 명)를 거친다.

| 묶음 | 내용 | 막는 선행 |
|---|---|---|
| MS3c | `MaterialCook` 모듈, `MaterialShaderTraits`, 참조 동기화(`referencedTextures` — 4.2절), 번역 입력 모으기, 번역 너겟(키·값·bucket), 셰이더 집합 id | 쿠킹 문맥에서 Build 의존 열기(16절 MAS7), 형식 정의 `platformClasses`(MSR18 — 반영) |
| MS3d | `MaterialArtifact`(품질 × 형식 묶음)와 Material 쿠킹 처리기, 원본 없이 쿠킹 데이터만으로 로드. static 아닌 `MaterialInstance`·함수·컬렉션은 MS6까지 기본 처리기다. 엔진 기본 머티리얼 에셋은 MS4(렌더 연결)에서 만들고 그때 늘 쿠킹 목록에 넣는다 | MS3c |
| MS3e | 셰이더 job 목록(8.2절 축)과 퍼뮤테이션 보고(8.5절), 머티리얼별 job 상한 | MS3d. 조합은 `EnumerateMaterialShaderCombinations`(MSR19 반영), traits 해석은 RendererShaders RS0 |
| MS3f | 머티리얼 셰이더 컴파일·프로젝트 셰이더 라이브러리 항목(묶음 id) — 실제 pass 타입 사슬 시험. 형식별 텍스처 예산 오류(MS-T10)는 MS3f2 | 셰이더 시스템 MSR17(반영 — 등록부 원천 `MaterialShaderBundleSource`)·`warningsAsErrors`(7.8절) |
| MS3g | 사용 대상 유도(8.4절, MS-T11), 부분 쿠킹 시험(함수 변경의 역의존 — 역방향 Build 확장은 쿠커에 이미 있다) | MS3e |

**pass 셰이더 타입의 출처(3.2절 정정).** 쿠커가 훑는 pass 셰이더 타입은 ShaderCore 셰이더 타입 등록부에서 `ShaderTypeMaterialShader` 표지를 단 타입이다(셰이더 시스템 12.2절 — `RendererShaders`가 그 표지로 등록한다). 그래서 `MaterialCook`은 `RendererShaders`를 링크하지 않고 등록부 원천(`ShaderCookRegistrySource` — 엔진 라이브러리 단계와 같은 원천)만 본다. 아직 머티리얼 셰이더 타입이 없으면 job 목록이 빈다(보고에 0). 시험은 `ShaderTypeMaterialShader` 표지를 단 `ShaderTypeDesc`(엔트리 `MaterialTestPass.rsf` — 7.8절)를 시험 등록부에 등록해 쓴다.

**MS3c.**
- **모듈.** `Engine/Source/Developer/MaterialCook`(3.2절 표). 의존: Material·MaterialCompiler·MaterialSchema·AssetCooker·AssetNugget·AssetRuntime·Texture·CurveAssets·CurveAtlas·ShaderCore(묶음 id `shader::MaterialShaderBundleId`), MS3d부터 ShaderCompiler(묶음 원천 `MaterialShaderBundleSource` — 수명 객체 Startup에서 `MaterialShaderBundleSources().Register`, Shutdown에서 Unregister). RendererShaders는 링크하지 않는다(MRD18). Release 링크 금지.
- **`MaterialShaderTraits`**(MaterialSchema, 8.3절 표). 번역 결과에서 `MakeMaterialShaderTraits`(MaterialCompiler — 번역 결과·기본 속성·품질)로 만든다. 정규 바이트(`WriteMaterialShaderTraits` — 형식 버전 머리, 필드 순서 고정, little-endian, 이름은 UTF-8 문자열)는 셰이더 집합 id와 너겟 값에 들어간다. requiredCapabilities는 번역이 기록한 문맥 기능 집합(19.3절)과 6.4절 capability 비트다.
- **참조 동기화.** `Material`에 `referencedTextures : ObjectRefArray<Texture>`(Hard — UE `FMaterialCachedExpressionData::ReferencedTextures`)를 둔다. 그래프와 그 함수·레이어 닫힘이 참조하는 텍스처(텍스처 노드·파라미터 기본 텍스처·atlas)를 모은 정렬 집합이다. `parameterCollections`도 같은 방식으로 그래프 컬렉션 노드에서 채운다. 채우는 함수 `SyncMaterialReferences`(MaterialCook — 원본 공급으로 함수 닫힘을 펼친다)는 에디터 컴파일(MS5)·저장 명령이 부르고, 쿠킹은 번역 결과의 텍스처·컬렉션이 이 집합 안에 있는지 대조해 빠졌으면 쿠킹 실패다("다시 저장" 진단 — 쿠킹 대상 확장과 cookKey가 이 Hard 간선에 기대므로). 이로써 그래프 텍스처가 쿠킹되고, 텍스처 설정 변경이 Hard 의존 콘텐츠로 머티리얼 cookKey에 든다.
- **번역 입력 모으기**(`MaterialCookInputs`). 쿠킹 대상 머티리얼에서 Build 의존(4.6.1절 hook — 함수·MaterialSample·레이어·커브·atlas)을 전이로 열고(MAS7), Hard 참조(텍스처·컬렉션과 컬렉션 `base` 사슬)는 패키지 열기가 이미 연다. 그 결과로:
  - 원본 공급(`MaterialSourceProvider` 구현): 함수·MaterialSample 그래프 snapshot, 색 커브 → `MaterialColorCurveSnapshot`, 커브 atlas → `MaterialCurveAtlasSnapshot`.
  - 텍스처 사실: `referencedTextures`마다 `MaterialTextureFacts`(Texture 에셋 필드 그대로 — MaterialTextureFacts.h 주석의 "키에 넣지 않는다"는 고친다: V10·주소 모드가 결과를 바꾼다).
  - 컬렉션 layout: 컬렉션마다 `MaterialCollectionLayout`.
  - custom 속성 표: 등록된 표(`MaterialAttributeTable`)와 그 서명.
  - 의존 열기(opener)가 없으면 모으기는 InvalidArgument다(열린 패키지만으로 모으면 참조 동기화가 필드를 지운다 — 에디터도 열린 패키지 집합 위 opener를 준다). 컬렉션 base 순환·함수 인스턴스 사슬이 상한(`MaxReferenceChain`)을 넘으면 그 참조는 열지 못한 것으로 둔다(번역이 진단한다).
  - 번역 뒤 `MaterialTranslation.dependencies`가 모은 집합의 부분집합인지 대조한다. 아니면 쿠킹 실패다(hook 결함을 잡는다). 의존 열기가 원본 재구성 hook으로 의존 패키지를 dirty로 만들어도 쿠킹은 메모리 값을 쓰고(쿠커 규칙 — 저장하지 않는다), 번역 키도 같은 메모리 값에서 만들므로 일관된다.
- **번역 대상.** 품질 목록은 프로필 필드(MAS4)이고, 없으면 `[None]`(기본 입력 하나)이다. 형식 사실은 형식 정의에서 온다: `isMobile`·`isPc`·`isConsole`은 형식 사실 `platformClasses`(MSR18 — 집합 `ShaderPlatformClassBits`, 셋이 서로 독립이다. `GLES31_PC`는 isPc·isMobile 둘 다 참), `maxSamplers`는 형식 `limits.samplers`다. bindless·distance field·ray tracing·virtual texture·virtualized geometry·굽기 표지·모바일 흉내는 프로필 필드가 생길 때까지 UE 기본값(끔)으로 고정한다. 번역 키에는 대상 바이트 전체를 넣는다(결정적·단순). 공유는 결과로 정한다: 같은 실행 안에서 다른 대상의 `consultedTarget` 칸 값이 같으면 번역을 다시 하지 않고 그 결과를 자기 키로 Put하고, 결과가 같으면 셰이더 집합 id가 같아 artifact·셰이더가 하나다(8.5절 품질 공유와 같은 효과 — 6.9절 ContextAndSupply의 "consultedTarget 항목만 키에"를 이것으로 고친다).
- **키 세부(MS3c 리뷰 반영).** custom 속성 표 서명은 번역에 넘기는 표(`MaterialTranslationKeyDesc::attributes`, 없으면 내장 표만 — "builtin")의 등록 정의를 id 순으로 쓴다(id·이름·핀 형·기본값·빈도·숨김·custom 출력). static 값은 parameterId 순이고 같은 parameterId가 둘이면 InvalidArgument, Bool은 값만·ComponentMask는 mask만 쓴다(정규형). 키·모으기·hook은 같은 NamePool을 써야 한다(카탈로그 풀과 Registry 풀이 다르면 InvalidArgument). 노드 종류 목록은 쓰인 Name 집합을 한 번 모아 고른다. 플러그인 노드의 정의(lowering 버전·참조 선언)는 플러그인 카탈로그 연결(ModuleLoader 단계) 때 더한다 — 그 전에는 엔진 노드만 키에 든다.
- **번역 너겟.** 에셋 너겟이 아니라 머티리얼 번역 너겟이다(키에 AssetId가 없다 — static 변형 공유, 8.5절. 셰이더 job 너겟처럼 평평한 키를 Record 키로 쓴다, 16절 MAS6). bucket `material_translation`(소문자 규칙 — UE 버킷 이름 `MaterialTranslation`과의 대응은 12.1절 표). 키 머리는 `WriteNuggetKeyHeader`(정체성 `MaterialTranslationNuggetId`, 결정적 수학 버전, 툴체인 지문 — 머리가 이미 쓴다)이고 본문은 12.2절 표 순서다(키 배치 버전 먼저).
- **값.** part 0 머리(형식 버전, part 수, 진단 개수), part 1–9는 12.2절 목록 순서, part 6 sampling scale은 12.5절 표가 생기는 MS3d까지 빈 목록, part 8 통계는 지금 IR 값 수만이다. part 10 진단 전체(경고·정보 — 적중 때도 같은 경고를 재생한다, 텍스처 쿠킹과 같다), part 11 `userSceneTextures`, part 12 `consultedTarget`. 이름(`ParameterKey`·Name)은 NamePool 번호가 아니라 UTF-8 문자열로 쓴다. 루트 그래프의 진단은 asset을 비워 저장하고 재생할 때 쿠킹 대상 id를 붙인다(공유 키의 값에 먼저 쿠킹한 에셋 id가 남지 않게 — 함수 진단은 함수 id 그대로, 그 함수는 의존 키에 든다). 기본값과 기본 텍스처 AssetId는 넣지 않는다 — 적중이면 처리기가 그래프(함수·atlas 포함)에서 다시 모은다(미적중 때 IR 기본값과 같은지 시험이 본다). 해석은 형식 버전·part id·part 수·크기·열거 범위와 의미(IrType 성분·행 ≤ 4, 피연산자 번호 < 자기 명령 번호, 멤버 명령 번호 < 명령 수, 멤버 float4 번호 < float4 수, 첫 성분 + 성분 수 ≤ 4, 텍스처 명령의 slot 번호 < 텍스처 수)가 맞지 않으면 손상(적중을 미적중으로), 할당 실패는 그 오류다. 실패하면 out 내용은 정해지지 않는다. 번역이 실패한 결과는 Put하지 않는다. `verifyNuggets`면 다시 만든 값과 대조한다(다르면 NuggetMismatch).
- **셰이더 집합 id.** SHA-256(셰이더 집합 형식 버전, 생성 원문, layout 서명, traits 정규 바이트)이다(8.6절). 라이브러리 묶음 id(u64)는 ShaderCore `shader::MaterialShaderBundleId`(앞 8 byte little-endian, 0이면 1 — 0은 엔진 묶음)이고 MaterialCook은 따로 두지 않는다. 한 라이브러리에서 다른 집합 id가 같은 묶음 id면 쿠킹 오류다(셰이더 라이브러리 단계의 Collision 진단, MS3f).
- **실패와 경고.** 번역 오류가 하나라도 있으면 그 머티리얼 쿠킹 실패다: `AssetDiagnosticCode::MaterialTranslationFailed`(16절 MAS8), detail = 첫 오류의 `MaterialDiagnosticCode`, related = 진단 asset(함수일 수 있다). 노드·문구는 쿠킹 보고서(경고 목록과 같은 자리)로 간다. 경고는 CookContext warnings로 옮긴다.
- **MS3d로 넘기는 것.** 진단 재생·의존 부분집합 대조·적중 기본값 = 미적중 IR 기본값 시험은 처리기(MS3d)와 함께 한다. 값에 파라미터 ParameterKey(이름·association — 같은 함수를 두 레이어에서 쓰면 id만으로 가를 수 없다)와 텍스처 slot의 샘플 종류·논리 크기 사용·전체 상주 표지를 더하는 일도 MS3d다(값 형식 버전 2).
- **시험.** MS-T1(같은 그래프 두 번·저장 순서만 섞음 → 같은 키·같은 값 byte), MS-T5 번역 부분(그래프·함수 그래프·컬렉션 layout·static 값·노드 lowering 버전·번역 대상·custom 속성 표·커브 내용·atlas 행·텍스처 사실을 하나씩 바꾸면 키가 달라짐, 파라미터 기본값·기본 텍스처를 사실이 같은 텍스처로·화면 데이터·사용 대상만 바꾸면 같음), 값 왕복, 손상 값의 미적중, 진단 재생(적중·미적중 같은 경고), 의존 부분집합 대조 실패, 참조 동기화 누락 실패, 셰이더 집합 id가 같은 결과의 다른 입력에서 같음, 적중 때 모은 기본값이 미적중 IR 기본값과 같음.

**MS3d(설계 — 개정 41, 교차 리뷰 반영).** 다섯 묶음으로 나눈다(묶음마다 교차 리뷰 두 명).

| 묶음 | 내용 |
|---|---|
| MS3d1 | 노드 파라미터 값 hook(UE `UMaterialExpression::GetParameterValue`), 파라미터 충돌 진단, 번역의 파라미터 출처, 번역 키의 텍스처 위치 정정 |
| MS3d2 | 번역 값 형식 버전 2(파라미터 출처·컬렉션), 런타임 형(`MaterialParameterInfo`·`MaterialArtifact`·`MaterialFormatArtifact`·상수 식 명령)과 변환 |
| MS3d3 | Material 쿠킹 처리기(대상·너겟·공유·진단 재생·의존 대조·파라미터 표·artifact·셰이더 묶음 Record), AssetCooker 개정 MAS9·MAS11 |
| MS3d4 | 머티리얼 셰이더 묶음 원천(`MaterialShaderBundleSource`)과 실행 범위 연결 |
| MS3d5 | 쿠킹 데이터만으로 로드 시험과 MS3c에서 넘긴 시험 |

- **MS3d1 파라미터 값 hook.** UE는 파라미터 기본값·이름·그룹을 번역이 아니라 노드마다 `GetParameterValue`로 모으고, 같은 파라미터가 다른 값으로 두 번 오면 처음 값을 쓰며 `r.Material.PedanticErrorChecksEnabled`일 때만 오류로 보고한다(`FMaterialCachedExpressionData::UpdateForExpressions`·`DoPostAnalyzeChecks` — `RE/Private/Materials/MaterialCachedData.cpp:436–438, 474–535, 853–922`). Rocks도 노드 정의에 hook을 둔다.
  - `MaterialParameterMetadata`(MaterialSchema, 빌린 값 — 문자열은 hook에 준 reader 버퍼를 가리키고 그 호출 동안만 유효하다. UE `FMaterialParameterMetadata`): `type`(`MaterialParameterType` — UE 5.8 `EMaterialParameterType` 순서 Scalar·Vector·DoubleVector·Texture·TextureCollection·Font·RuntimeVirtualTexture·SparseVolumeTexture·StaticSwitch·ParameterCollection, 그 뒤 UE의 NumRuntime 밖 StaticComponentMask, Rocks 고유 StaticEnum·DynamicBool — `RE/Public/Materials/MaterialParameters.h:186–207`), `parameterId`, `name`, `group`, `sortPriority`, `primitiveDataIndex`(UE `PrimitiveDataIndex` — custom primitive data 파라미터는 IR 파라미터를 만들지 않으므로 에디터가 이 칸으로 안다, 없으면 −1), 수 기본값 `defaults[4]`(double), 텍스처 기본값 `texture`(AssetId), 커브 atlas 행이면 `atlasCurve`·`atlas`(AssetId — UE `bUsedAsAtlasPosition`·`ScalarCurve`·`ScalarAtlas`).
  - `MaterialNodeDefinition::ParameterValue(fn)` — `Result<bool> (*)(NodePropertyReader&, MaterialParameterMetadata&)`(reader의 Read는 non-const다). 파라미터 노드만 hook을 가진다. 선행이 없는 파라미터 노드(RVT·SVT·텍스처 컬렉션·font)도 hook을 두지만 그 노드는 `PrerequisiteMissing`이라 번역·쿠킹에 닿지 않는다.
  - **기본값 해석 하나.** `ResolveParameterDefaults(metadata, atlas, out)`(MaterialCompiler 공개 — atlas는 커브 atlas 행 파라미터의 snapshot)가 hook 결과를 IR 기본값으로 바꾼다(atlas 행 번호). hook의 NotFound(필드 이름이 schema에 없음)는 정의의 잘못이라 번역이 InvalidArgument로 크게 실패하고, 그 밖의 Record 오류·hook이 값을 내지 못함은 InvalidProperty 진단이다. 기록되지 않은 필드는 속성 struct 초기값이다(ChannelMask 기본값 (1,0,0,0), sortPriority 32). UE를 따라 ChannelMask는 custom primitive data 번호를 채우고(VectorParameter와 같다), CurveAtlasRow는 채우지 않으며 커브·atlas가 둘 다 있을 때만 atlas 위치다. 내장 hook은 MaterialSchema Private이다 — 플러그인 파라미터 노드는 자기 hook을 둔다. 함수 인스턴스 override(UE `GetParameterOverrideValue` — `MaterialCachedData.cpp:504–516`)는 MS6이 이 함수 안에 더한다. lowering과 처리기는 이 함수만 쓴다 — 적중 때 처리기가 모은 기본값이 미적중 IR 기본값과 구조로 같다.
  - **파라미터 충돌(UE pedantic 검사를 늘 켬 — 편차).** 같은 IR 정체로 두 번째 파라미터 노드를 lowering할 때 종류(수·텍스처 표 사이 포함 — "Parameter is used with another parameter type"), 이름(대소문자 무시 — UE는 이름이 키라 다른 파라미터다), 기본값(수 파라미터 — 비트 비교) 또는 기본 텍스처(파라미터 텍스처)가 첫 노드와 다르면 번역 오류 `ParameterConflict`("Parameter <이름> has duplicates with different default values" — UE `Material.cpp:7340–7347` 문구)다. UE 기본은 처음 값을 쓰지만, Rocks는 처리기가 어느 노드를 고르든 같은 값이어야 하므로(적중·미적중 동일) 늘 오류다. 기본값은 semantic hash 밖이라 너겟 적중이면 번역이 돌지 않으므로, 처리기도 같은 대조를 한다(MS3d3 7단계).
  - **번역의 파라미터 출처** `IrParameterOrigin`: 수 파라미터·파라미터 텍스처마다 소유 에셋 Guid, `parameterId`, scope, 이름 문자열을 모듈이 기록한다.
    - 소유 에셋: 파라미터 노드를 담은 그래프의 에셋이다. 함수 인스턴스를 거친 함수는 호출된 에셋(인스턴스 id — IR 정체와 같은 기준, 9.2절도 고친다), MaterialSample로 펼친 머티리얼은 그 머티리얼, 루트 그래프는 null(처리기가 루트 Material id로 채운다 — static 변형도 루트 Material이다).
    - callPath: 루트부터 그 그래프까지의 원본 호출 노드 id(FunctionCall·MaterialSample·레이어 노드 — 사본·합성 id가 아니다, 바깥 → 안). "공유" 파라미터는 빈 경로다.
    - scope 종류: 가장 안쪽 레이어 합성 호출 안이면 Layer·LayerBlend와 그 레이어 Guid(UE 레이어 연관 — `MaterialCachedData.cpp:463–472`), 아니면 callPath가 있으면 FunctionCall, 없으면 Global. "공유" 파라미터는 경로·레이어 없이 Global이다(IR 정체가 호출·레이어를 섞지 않아 레이어 둘에서 쓴 공유 파라미터는 IR 파라미터 하나다 — UE는 레이어마다 따로 둔다, 편차).
    - IR 정체 Guid와 출처는 일대일이다(정체 hash의 호출 사본 id가 위 경로 전체를 담는다). 레이어 함수·함수 안의 레이어 노드는 번역이 거부하므로(6.12절) 레이어 scope는 하나뿐이다. 속성에 `shared`가 없는 파라미터 노드는 정체가 원래 ParameterId 그대로라 출처도 경로·레이어 없이 둔다. 시험이 중첩(경로 길이 2, 원본 id)·레이어·MaterialSample을 본다.
  - **번역 키 정정(MS3c 결함).** 텍스처 참조 위치는 파라미터 기본값 필드가 아니면 사실과 함께 AssetId를 키에 넣는다 — 모듈 텍스처 표가 AssetId로 slot을 합치고 정렬하므로(`MaterialIrModule.cpp:308–360`) AssetId가 빠지면 slot 수·순서가 다른 결과가 같은 키가 된다(UE도 `TextureReferencesHash`를 키에 넣는다). 파라미터 기본값 필드 = 노드 정의에 Parameter 표지가 있고, 필드가 비의미 필드이며, 노드의 parameterName이 비지 않음(`MaterialGraphReference::parameterDefault`). 결함이 실제로 닿던 곳은 이름이 빈 텍스처 파라미터 샘플 노드다 — UE처럼 보통 샘플로 lowering되어 AssetId slot을 만드는데 텍스처 필드는 비의미라 semantic hash에도 없었다(TextureSample처럼 비의미 필드가 없는 노드는 노드 전체가 semantic hash에 들어 원래부터 AssetId가 키에 있었다). "사실이 같으면 적중" 편차는 이름 있는 파라미터의 기본 텍스처에만 남는다.
- **MS3d2 값 v2와 런타임 형.**
  - 번역 값 형식 버전 2(part 15개, 번역 너겟 정체 버전 2): 새 part 13에 수 파라미터·파라미터 텍스처의 출처(정체 순 — 정체·소유 Guid·parameterId·scope 종류 u8·layer·callPath 목록·이름), part 14에 컬렉션(모듈 순 — `MaterialCollection<k>`, AssetId·float4 수 — 컬렉션 layout 서명은 키가 이미 담는다)을 더한다. 해석 의미 검사에 scope 종류 범위, 출처의 정체 순·중복 없음, 수 파라미터·파라미터 텍스처마다 출처가 있음을 더한다. 텍스처 slot의 논리 크기 사용은 값에 넣지 않고 변환이 프로그램(TextureSize 명령의 slot)에서 유도한다. 전체 상주 표지(7.4절)는 상주 mip helper(MS4 TextureStreaming 연결)까지 늘 거짓이다(TODO). 샘플 종류는 slot이 아니라 Texture 값 즉시값에 사용마다 있으므로 slot에 두지 않는다. sampling scale(part 6)은 12.5절 IR 분석과 함께 MS4로 넘긴다(TODO — 지금 빈 목록).
  - 런타임 형(실행 시 로드가 읽으므로 Runtime 모듈 — 컴파일러 형을 쓰지 않는다). artifact는 **순수 값**이다(`ObjectRef`는 복사·이동이 막혀 배열 원소로 둘 수 없다 — UE도 텍스처 uniform 식이 `ReferencedTextures` 번호를 가진다, `MaterialUniformExpressions.h:451–458`):
    - 모두 MaterialSchema(순수 값이라 런타임 형 모듈): `MaterialConstantOp`(6.10절 프로그램 연산 집합과 Constant·Parameter·Texture·TextureSize — UE `EPreshaderOpcode` 대응 표를 enum 주석에), `MaterialConstantProgram.h`(형식 버전 `MaterialConstantProgramVersion`·즉시값 규칙·Swizzle bit·TextureSize 모드·Double tile 크기 — 컴파일러도 이것을 쓴다), `MaterialConstantInstruction`(op·scalar(Float·Double·Texture)·components·operandCount·operands[4]·immediates[4] — Parameter·Texture의 즉시값 [3]은 artifact 파라미터 번호(번역 표 순)·텍스처 slot 번호, operandCount 밖 칸은 0), `MaterialConstantSlot`(칸 종류 Value·DoubleTile·DoubleOffset·float4 번호·첫 성분·성분 수·명령 번호), `MaterialParameterInfo`(`ParameterKey`·이름·`MaterialParameterType`·primitiveDataIndex·`defaults[4]`·기본 텍스처 번호 — 그룹·정렬 순위는 UE처럼 에디터 정보라 쿠킹 데이터에 두지 않는다).
    - `MaterialTextureSlot`(출처 Asset·Parameter, 종류, 샘플러 출처 None·Own·SharedWrap·SharedClamp, 파라미터면 `parameters` 번호, `texture` = `Material::referencedTextures` 번호(Hard 간선은 그 필드가 이미 가진다), `logicalSize`, `wholeResident`), `MaterialArtifact`(`shaderSetId`, layout 서명(인스턴스 패키지의 부모 layout 대조 — 12.4절), traits 정규 바이트, float4 수, 상수 칸, 프로그램, 파라미터 번호 목록(모듈 파라미터 표 순 → `Material::parameters` 번호), 텍스처 slot, 컬렉션 = `Material::parameterCollections` 번호 목록(모듈 순), `userSceneTextures`), `MaterialFormatArtifact`(형식 id·quality·artifact 번호 — 품질은 여기에만 둔다, artifact는 품질 사이에 공유된다). 번호 필드는 리플렉션 해석이 대조하지 않으므로 로드가 `ValidateMaterialArtifact(artifact, 표 크기)`로 한 번 검증한다(명령 연산·형·피연산자·표 번호, 칸 범위·형, 파라미터·텍스처·컬렉션 번호 — 위반 CorruptData, MS3d5가 로드에서 부른다).
    - `Material` 필드: `parameters : Array<MaterialParameterInfo>`(머티리얼 단위 파라미터 표 — UE cached expression data의 파라미터 목록, `ParameterKey` 순, 모든 artifact의 파라미터 합집합. 인스턴스 override 해석(MS6)이 이 표를 본다), `artifacts`, `formatArtifacts`. 에디터 패키지에서는 빈다 — 처리기가 쓰기 동안만 채운다. 새 `ROCKS_PROPERTY`는 `.rocksids.json`에 등록하고, Material 클래스 기본값 지문이 바뀌어 머티리얼 전체가 다시 쿠킹된다.
    - 12.4절 표의 "평탄화 기본값 배열"은 이 파라미터 표다(인스턴스의 평탄화 배열은 MS6).
  - 변환 `MakeMaterialArtifact`(MaterialCook): IR 연산 → `MaterialConstantOp`(집합 밖은 InvalidArgument — 상수 프로그램 빌더 계약 위반), IR 텍스처 종류·샘플러 → 런타임 enum(값이 같음을 static_assert로 고정). links 번호가 없음 표지이거나 텍스처 파라미터 번호가 slot 출처와 어긋나면 InvalidArgument다. 해석한 값은 의미 검사가 연산 집합·형·Texture 쓰임(TextureSize 피연산자만)·칸 형(Double ↔ tile·offset, 성분 수 같음)·출처 scope·컬렉션 순서를 이미 거르므로 손상은 CorruptData(다시 번역)로 간다.
- **MS3d3 처리기** `MaterialCookProcessor`(MaterialCook, `TypeIdOf<Material>()` — `RegisterMaterialCookProcessor(state, table)`). 등록 state(`MaterialCookServices` — 아래)가 카탈로그, 알려진 형식 정의 전부의 형식 사실(`Span<const ShaderFormatFacts>` — 등록 때는 프로필을 모르므로 Cook이 `context.profile`의 형식을 이 표에서 고른다), custom 속성 표(null이면 내장)를 준다.
  - **정체·cookKey.** 처리기 버전 Guid는 artifact 배치·처리 규칙이 바뀌면 올린다. `WriteSettingsKey`는 패키지 cookKey에 번역 결과를 바꾸지만 패키지 콘텐츠·SCC에 없는 입력을 쓴다: 엔진 노드 정의 서명(타입·schema·lowering 버전 전부), custom 속성 표 서명, 알려진 형식 사실 전부의 digest, `MaterialCommonContractVersion`·상수 프로그램·traits·번역 값·셰이더 집합 형식 버전. 그러면 형식 정의나 lowering만 바뀌어도 패키지가 재사용되지 않는다.
  1. 대표 에셋이 `Material`이 아니면 TypeMismatch, `context.dependencies`가 null이면 InvalidArgument.
  2. 모으기 → 참조 동기화 대조. 빠졌으면 `MaterialReferencesOutOfSync`(오류, related = 빠진 AssetId — "다시 저장").
  3. 번역 대상: 품질 목록은 MAS4 전까지 `[None]`(TODO MAS4), 형식은 프로필 `graphicsBackends` 순 각 backend의 `shaderFormats` 순이다. 형식 사실이 표에 없으면 InvalidArgument. 형식이 하나도 없으면(전용 서버) 번역하지 않고 빈 artifact로 쓴다. 대상 = `MakeMaterialTranslationTarget(quality, facts)`(isMobile·isPc·isConsole = platformClasses 비트, maxSamplers = limits.samplers, 나머지 끔).
  4. 대상마다: 앞선 대상의 결과 중 `consultedTarget` 칸이 모두 같은 것이 있으면 그 값을 쓰고 자기 키로 Put한다(번역 안 함 — `verifyNuggets`면 번역해 byte 대조). 아니면 키 → Get(bucket `material_translation`) → 해석. 미적중·손상·verify면 번역 → 생성 원문 → 상수 → traits → 값, verify면 byte 대조(다르면 NuggetMismatch), 성공 값만 Put. **artifact·진단 재생은 늘 값(해석본)에서 만든다**(적중·미적중이 같은 길 — MS-T1 byte 동일).
  5. 번역 오류면 `MaterialTranslationFailed`(detail = 첫 오류 코드 — MAS11로 보고서 `setting`에 간다). 경고는 `MaterialTranslationWarning`(경고, setting = 진단 코드, related = 진단 asset — 루트면 쿠킹 대상)으로 `context.warnings`에 옮기고, 대상 사이 같은 (asset, node, code, 문구)는 한 번만이다. 노드·문구는 `CookDiagnostic`에 칸이 없으므로 영어 Log(Warning·Error — 카테고리 LogMaterialCook)로 남긴다. Info는 Log만.
  6. 미적중으로 번역했으면 `MaterialTranslation.dependencies` ⊆ 모은 참조인지 대조한다. 밖이면 `MaterialDependencyUndeclared`(오류, related = 그 AssetId — 노드 참조 선언 결함).
  7. 파라미터 표: custom primitive data 파라미터는 IR 파라미터를 만들지 않으므로 처리기가 루트·모은 그래프의 파라미터 노드를 hook으로 훑어 `primitiveDataIndex`가 있는 것도 표에 넣는다(UE `GatherDefaultCustomPrimitiveDataParametersFromMaterials`가 머티리얼에서 이름으로 찾는다). 값마다 출처로 소유 그래프(루트 또는 모은 snapshot)에서 parameterId가 같은 파라미터 노드를 모두 찾아 hook과 `ResolveParameterDefaults`로 읽고, 종류·이름·기본값이 서로 다르면 `MaterialTranslationFailed`(setting = `ParameterConflict`)다 — 기본값은 semantic hash 밖이라 적중이면 번역의 충돌 진단이 돌지 않는다(UE는 cached expression data 쪽에서 본다). 노드가 하나도 없으면 InvalidArgument. 기본 텍스처·참조 텍스처는 `referencedTextures`에서, 컬렉션은 `parameterCollections`에서 번호를 찾는다(없으면 2단계가 이미 실패했다 — InvalidArgument).
  8. artifact: 정규 byte(리플렉션 부호화)가 같은 것은 하나다. 셰이더 집합 id만 같고 프로그램·slot이 다르면(형식 스위치가 uniform 식을 고름) 다른 artifact다. 순서는 대상 순 첫 등장, `formatArtifacts`는 대상 순이다.
  9. 셰이더 묶음 Record: bucket `material_shader_bundles`, 키 = 너겟 키 머리 + 쿠킹 대상 AssetId + 패키지 cookKey(MAS9 `CookContext::cookKey`), 값 = 머리 part와 셰이더 집합마다(형식 id·품질·집합 id·layout 서명·생성 원문·traits 정규 바이트 — 같은 집합 id는 원문·traits를 한 번만), 정점 입력 타입 id 목록. 같은 내용을 실행 안 표(`MaterialCookServices`)에도 넣는다.
  10. 쓰기: 파라미터 표·artifact를 대상 객체에 옮겨 넣고 `WriteCookedPackage`로 쓴 뒤 성공·실패 모두 빈 값으로 되돌린다(CurveTable 처리기 규칙 — 순수 값 배열이라 이동·되돌리기가 할당하지 않는다).
  - **static 변형 `MaterialInstance`**는 MS6이다. 그때까지 static override가 있는 인스턴스는 기본 처리기로 쿠킹되므로, 머티리얼 쿠킹 등록이 인스턴스에 검사 처리기를 두어 `MaterialStaticVariantPending`(경고 — 부모 artifact를 쓴다, related = 부모)을 낸다(조용히 대체하지 않는다). 판정은 UE `InitStaticPermutation`(`MaterialInstance.cpp:2422` — `Parent && (HasStaticParameters() || HasOverridenBaseProperties())`)을 따른다: 부모가 있어야 하고, static 값(스위치·component mask·enum·레이어) 또는 `MaterialTraitOverrides::HasStaticPermutationOverrides()`(UE `HasOverridenBaseProperties` `:5170–5191`의 11칸 — blendMode·shadingModel·twoSided·thinSurface·ditheredLodTransition·castDynamicShadowAsMasked·outputTranslucentVelocity·hasPixelAnimation·enableTessellation·opacityMaskClipValue·usage)이다. maxWorldPositionOffset·displacement·surfaceCacheSharing·blendable 둘은 변형을 만들지 않는다. UE는 부모와 값이 실제로 다를 때만(마스크 기준값은 IsNearlyEqual) 세고 부모 루트가 엔진 기본 머티리얼이면 세지 않는다 — 부모 값 대조와 엔진 기본 머티리얼 제외는 부모 사슬 평탄화가 생기는 MS6에서 한다(그 전에는 덮은 값이 있으면 센다). MS6b2부터 변형은 경고 대신 자기 집합을 쿠킹하고, 경고는 레이어 스택 override(MS7)에만 남는다(12.9절 MS6b 8항). 인스턴스 처리기는 Material 처리기처럼 `AcquireType`·`IsA`로 TypeMismatch를 가리고 나머지 실패는 `context.failure`(code None)에 채운다. 부모 AssetId를 찾지 못하면 Warning Log를 남기고 related는 null이다.
  - **MS3d3 리뷰 반영(구현 규칙).**
    - 파라미터 표는 문서(루트·모은 snapshot)마다 파라미터 노드를 한 번만 훑어 parameterId 순 목록(hook 값 + `ResolveParameterDefaults` 결과 — custom primitive data 기본값도 이 함수를 거친다)을 만들어 두고 출처마다 이진 탐색한다. 표 항목은 키 순으로 넣으며(이진 탐색 삽입) 출처 → 번호 조회는 키 사본 없이 비교한다(할당 없음 — 할당 실패가 InvalidArgument로 바뀌지 않게). 파라미터 hook이 있는 노드의 속성을 읽지 못하거나 hook이 실패하면 InvalidArgument와 영어 Log Error다(조용히 건너뛰지 않는다). 커브가 atlas에 없으면 충돌이 아니라 InvalidArgument와 그 원인 Log다(표에 합치는 노드 — 출처의 노드·custom primitive data 노드 — 에서만. 연결 안 된 노드는 번역도 보지 않으므로 훑기에서는 실패하지 않는다). 같은 키 노드의 이름이 대소문자만 다르면 byte 순으로 작은 이름을 쓴다(노드 저장 순서와 무관한 byte). 충돌 Log에는 소유 에셋·parameterId·이름이 든다.
    - `ParameterKey` 순서는 MaterialSchema 공개 `CompareParameterKeys`이고, 로드 검증 `ValidateMaterialParameterTable`이 `Material::parameters`가 이 순으로 정렬·유일한지 본다(위반 CorruptData).
    - 미적중 번역 값도 Put할 part를 다시 해석한 값(해석본)을 쓴다(4단계 "늘 해석본" — 정규화를 우연에 기대지 않는다).
    - artifact 같음은 리플렉션 정규 byte(`SaveStructRecord`)로 본다(8단계 — 필드가 늘어도 따라간다).
    - 설정 키의 형식 사실은 형식마다 (형식 id, `MakeMaterialTranslationTarget(None, facts)`의 키 byte — 번역 키와 같은 `WriteMaterialTranslationTarget`)다. 대상 유도가 다른 칸을 읽게 되면 키가 자동으로 따른다.
    - 대상 유무는 `targets_`로 가린다(backend는 있고 형식이 빈 프로필도 전용 서버와 같은 빈 표). 프로필에 backend의 형식 목록이 없거나, 기본 텍스처·참조 번호를 찾지 못하면 영어 Log Error와 InvalidArgument다.
    - verify에서 번역·Record Put이 Conflict면(같은 키에 다른 값 — 결정성 결함) NuggetMismatch다. 필수가 아닌 너겟의 Get·Reject·Put 실패는 Warning Log만 남기고 계속한다.
    - 루트 진단 경고의 related는 쿠킹 대상이다(5단계). 실패한 번역의 경고는 Warning Log로 남긴다.
    - `context.cookKey`가 0이면 InvalidArgument다(서로 다른 쿠킹이 같은 Record 키를 쓰지 않게).
    - 쓰기 뒤 되돌리기가 실패하면 Error Log를 남긴다(객체에 쿠킹 값이 남는다).
    - AssetCooker `CookRun`이 처리기 실패 detail을 보고서 `setting`(u32)으로 옮길 때 u32 최대로 포화한다. `CookDiagnostic::setting` 주석은 "설정·인자 항목 순번 또는 처리기 실패 detail"이다.
    - **구현(개정 50).** 할당 없는 조회는 MaterialSchema 공개 `CompareParameterKeyParts(key, owner, parameterId, kind, layer, callPath)`(= `CompareParameterKeys(key, 부품 키)`)로 한다. 번역 키의 대상 byte는 MaterialCook 공개 `WriteMaterialTranslationTarget`이다. static 변형 판정의 11칸은 `MaterialTraitOverrides::HasStaticPermutationOverrides()`이고 `HasOverrides()`는 값만 덮는 칸도 포함한 "덮는 칸 있음"이다. 처리기 안 (형식, 품질) 대상 구조체는 유니티 묶음의 AssetCooker 이름과 겹치지 않게 `MaterialCookTargetSlot`이다. 쿠킹 실패의 related는 루트 진단이면 쿠킹 대상이다(경고와 같다). artifact 연결에서 파라미터 표 항목·참조 텍스처·컬렉션 번호를 찾지 못하면 영어 Log Error와 InvalidArgument다. `ValidateMaterialParameterTable`·`ValidateMaterialArtifact`의 호출은 쿠킹 Material을 쓰기 전 로드 검증 자리(렌더러 lease — 기본 머티리얼 EC4와 함께)에 둔다(지금 호출처는 시험뿐 — TODO(MPQ-MaterialLoadValidation)).
- **MS3d4 묶음 원천과 실행 범위 연결.**
  - `MaterialCookServices`(MaterialCook): 모듈 수명 원천 `MaterialShaderBundles`를 MaterialCook 모듈 Startup에서 `MaterialShaderBundleSources().Register`, Shutdown에서 Unregister한다. 명령마다 쓰는 것(카탈로그·형식 사실·실행 안 표·다시 만들기 hook)은 실행 범위 연결 `MaterialCookRunBinding`(RAII — 만들 때 원천에 걸고 없앨 때 뗀다, 쿠킹 실행기와 같은 스레드)이 쥔다. 처리기 등록 state도 이 연결이다.
  - `Collect(request, sink)`: `request.packages` 중 type이 Material인 것마다 (asset, cookKey)로 묶음을 찾는다 — 실행 안 표 → Record(Get — `request.nuggets`) → 다시 만들기 hook 순이다. Record는 셰이더 집합마다 (layout 서명, 생성 원문, traits)로 집합 id를 다시 계산해 대조하고, 맞지 않거나 해석이 실패하면 없는 것으로 본다. `request.verifyNuggets`면 늘 다시 만들어 대조한다. 찾은 묶음은 프로필 형식마다 `sink.Add`(형식 id·집합 id·원문·traits·정점 입력 타입·asset)이고, 프로필 형식·품질인데 묶음이 없으면 `MaterialShaderSetMissing`(sink.Report, 오류)다.
  - 다시 만들기 hook(`MaterialShaderSetRebuilder`, 호스트가 에디터 패키지 집합·opener로 구현): 에디터 패키지를 열어 모으기 → 그 대상들 번역 → 셰이더 집합 id 대조. 연결이 없거나 hook이 없거나 id가 다르면 `MaterialShaderSetMissing`과 영어 Log Error다. 다시 만든 수는 보고서 stat로 남긴다(캐시가 꺼졌거나 밀린 반복 쿠킹의 비용이 보이게).
  - 호스트(`asset-cook`)는 ShaderCompiler와 함께 MaterialCook을 Load하고 `MaterialCookRunBinding`을 만든다. Material 타입이 등록됐는데 원천이 없으면 명령 오류다(라이브러리 단계의 "원천 없음 Info"로 조용히 넘어가지 않게).
  - **구현(MS3d4).** 원천 `MaterialShaderBundles`(전역 하나 — `MaterialCookShaderBundles()`)를 MaterialCook 모듈 수명 객체가 등록한다. 실행 안 표는 `MaterialShaderBundleTable`, 명령 범위 연결은 `MaterialCookRunBinding`(Bind 중복은 Busy)이다. 처리기는 `SetBundleTable`로 받은 표에 Record를 넣고, 호스트(`ProductCookProcessors`)는 등록 때 `LoadMaterialCookFormats`(<엔진>/Config/ShaderFormats/*.json 전부, id 순)로 형식 사실을 읽어 `SetFormats`로 넘기고 표를 원천에 건다. asset-cook은 ShaderCompiler와 함께 MaterialCook 모듈을 시작하고, 못 하면 명령이 실패한다(종료 1). Record의 정점 입력 id는 `VertexInputTypeId`(u64)다. verify에서 다시 만든 Record의 (형식, 품질) → 집합 id가 다르면 그 머티리얼은 NuggetMismatch Report다.
  - **MS3d4b(뒤로 — 렌더러 경로 다음).** 다시 만들기 hook의 호스트 구현(에디터 패키지 집합·의존 열기로 처리기의 모으기·번역을 돌려 Record를 만듦)이다. 쿠킹 실행기의 의존 열기(`CookRun.cpp` DependencyOpener)를 AssetCooker 공개로 꺼내는 개정이 필요하다. 그 전에는 실행 안 표·너겟 Record에 없는 재사용 패키지가 `MaterialShaderSetMissing`과 "다시 쿠킹" 영어 Log로 실패한다(조용히 빼지 않는다).
  - **MS3d4b 구현(개정 51).**
    - AssetCooker(MAS12): 쿠킹 실행기의 의존 열기를 공개 `EditorDependencyOpener`(에디터 패키지 집합 위 `CookDependencyOpener` — 이미 열린 패키지는 그 handle, 연 수를 센다, bulk 저장소)로 꺼내고 `CookRun`이 그것을 쓴다. `CookArtifactRequest::editorPackages`(이번 쿠킹의 에디터 패키지 집합 — CookProject가 채운다, 단계 Run 동안 dirty 없음)를 더한다.
    - 처리기 `MaterialCookProcessor::BuildBundles(context, out)`: Cook의 1–9단계와 같은 길(대상·모으기·번역·파라미터 표·artifact·묶음)로 셰이더 묶음 Record만 만든다 — 너겟 Put·실행 안 표 Put·패키지 쓰기를 하지 않는다. 실패는 Cook과 같은 `context.failure`다.
    - hook 구현 `MaterialEditorShaderSetRebuilder`(MaterialCook 공개, 처리기를 빌림): `request.editorPackages`가 없으면 영어 Log Error와 false. 패키지를 열고(그 전 열린 id 목록 → 끝에 `CloseOpened`로 이번에 연 것만 닫는다), 문맥 = 요청 allocator·프로필, 색인 항목(asset·type), cookKey = 매니페스트 항목 cookKey, **너겟 없음**(늘 새로 번역 — verify의 기준값이고 너겟 Record가 없거나 손상된 경우다), 의존 열기 = `EditorDependencyOpener`, 버리는 sink. 처리기 실패(번역 실패 등)는 영어 Log Error(진단 코드·오류)와 false, 할당 실패는 오류다. 처리기 경고는 Log만(쿠킹 때 이미 보고했다).
    - 호스트(`ProductCookProcessors`)가 rebuilder를 처리기 옆에 두고 `MaterialCookRunBinding`에 넘긴다.
    - 리뷰 반영: 부분 쿠킹이 이전 매니페스트에서 옮긴 패키지(`CookArtifactRequest::mergedPackages` — cookKey를 이번에 다시 계산하지 않았다)는 다시 만들지 않는다(지금 원천으로 만들면 패키지가 가리키지 않는 집합이 될 수 있다 — 영어 Log Error와 false → `MaterialShaderSetMissing`, "다시 쿠킹"). verify인데 hook이 없거나 다시 만들기가 실패하면 대조하지 못한 것이므로 `MaterialShaderSetMissing` Report다(있는 Record로 조용히 통과하지 않는다). 다시 만들기의 처리기 경고는 Warning Log로 남긴다.
  - 정점 입력 타입: 선언 `usage`의 이름마다 `shader::ShaderTypeNameHash(이름)`이 정점 입력 타입 id다(RendererShaders RS0a — 정점 입력 타입 id = 이름 해시, 기본 "StaticMesh"). 처리기가 Record에 선언 순으로 담는다(등록 전인 이름도 담는다 — 셰이더 컴파일이 등록된 타입만 짝짓는다). 참조로 유도한 사용 대상(8.4절)은 MS3g다.
  - traits 고정 부분 읽기(rocks-80 요청 MSR20): pass 타입 거르기가 조합마다 부르는 `ReadMaterialShaderTraitsFixed(bytes, MaterialShaderTraitsFixed&, consumed)`는 할당하지 않는다 — custom 출력 이름은 길이만 검사하고 건너뛰고 수(`customOutputCount`)만 준다. 검사(버전·열거 범위·불 값·길이)는 전체 읽기와 같다.
- **MS3d5 시험.** 처리기 쿠킹 → 패키지 byte → 쿠킹 로드(EditorOnly 필드 없음)로 파라미터 표·artifact·formatArtifacts가 같고 graph가 비어 있음, 적중·미적중 같은 패키지 byte(MS-T1), 진단 재생(대상 사이 중복 제거), 의존 대조 실패, 동기화 누락 실패, 적중 기본값 = 미적중 IR 기본값(함수 안·레이어 안·MaterialSample 안·함수 인스턴스 경유·atlas 행), 파라미터 충돌 오류, 출처 일대일, 같은 원문·다른 프로그램 → artifact 둘, consultedTarget 공유(두 형식 → artifact 하나)와 verify 대조, 텍스처 AssetId 키(사실 같은 참조 텍스처 교체 → 다른 키, 파라미터 기본 텍스처 교체 → 같은 키), 형식 사실·lowering 버전만 바꿈 → cookKey 다름, 형식 없는 프로필, 묶음 원천(실행 안 표·Record 적중·Record 손상·축출 → 다시 만들기·hook 없음 → Report·프로필 형식 누락 Report·verify), static 변형 경고.
  - **MS3d5 구현(개정 52).** 앞 묶음이 이미 둔 시험(쿠킹 로드·적중 미적중 byte·동기화 누락·파라미터 충돌·consultedTarget 공유와 verify·텍스처 AssetId 키·형식 사실 설정 키·형식 없는 프로필·static 변형 경고·실행 안 표·Record 적중·hook 없음 Report)에 다음을 더한다.
    - 진단 재생: Customized UV 수(0)를 넘는 `CustomizedUv0` 연결의 `InactiveOutput` 경고가 너겟 적중 쿠킹(통계로 적중 확인)에서도 같은 경고 하나다.
    - 형식마다 갈리는 번역: 두 번째 형식만 sampler 상한이 낮아 Sampler Budget Switch(`maxSamplers` — consultedTarget 칸)가 Gloss × 3 쪽을 고르면, 원문은 같고 상수 프로그램만 달라 artifact가 둘이고 셰이더 집합 id는 같다. 번역을 따로 해도 같은 경고는 한 번이다(대상 사이 중복 제거 — 공유 대상은 Replay 전에 끝나므로 이 fixture로만 닿는다).
    - 함수 안 파라미터: 함수 그래프의 ScalarParameter를 호출 출력으로 PDO에 이은 머티리얼의 미적중·적중(통계로 확인) 패키지 byte가 같고, 쿠킹 로드 파라미터 표에 함수 파라미터가 출처(함수 에셋)·기본값과 함께 있다.
    - 다시 만들기 통합(의존 없는 머티리얼 — 이번에 연 의존 닫기는 `EditorPackageSet::CloseOpened` 시험이 맡는다): 디스크 임시 프로젝트의 에디터 패키지 집합에 머티리얼을 만들어 저장하고 닫은 뒤, 표·너겟 없이 `MaterialEditorShaderSetRebuilder`를 묶은 원천의 Collect가 묶음을 넘기고(축출 → 다시 만들기, `Rebuilt` 1), 끝나면 패키지가 닫혀 있고, 다시 만든 Record가 같은 집합에서 쿠킹한 실행 안 표 Record와 byte로 같다. `mergedPackages`에 든 패키지는 다시 만들지 않고 Report다.
    - 묶음 원천 경계: 너겟 Record 손상(집합 id 불일치)은 Reject로 치우고(남기면 실행마다 다시 만들고 처리기의 다음 Put이 Conflict다) 다시 만들기, hook 없으면 Report. 너겟 읽기 I/O 실패는 영어 Warning(필수 캐시면 오류). 프로필 형식이 Record에 없음 → Report. verify인데 hook 없음 → Report(있는 Record로 조용히 통과하지 않는다).
    - 넘긴 시험(근거): 레이어 안·함수 인스턴스 경유 기본값은 MS6(함수 인스턴스·레이어 fixture)과 함께, MaterialSample 안·atlas 행 기본값은 MS3g 부분 쿠킹 fixture(다른 머티리얼·커브 에셋 의존)와 함께 둔다. lowering 버전은 설정 키가 엔진 노드 정의 전부를 정의 순으로 쓰는 것으로 담고(정의 표가 정적이라 시험에서 바꿀 수 없다), 의존 대조 실패(`MaterialDependencyUndeclared`)는 엔진 노드의 참조 선언으로는 닿지 않는다 — 플러그인 카탈로그 연결(ModuleLoader 단계) 때 시험 노드로 둔다.

**MS3g 사용 대상 유도(개정 59 — 8.4절, AssetSystem 개정 요청 MAS5 반영).**
- **AssetCooker(MAS5).** 처리기 hook `CookProcessor::WriteDerivedKey(writer, entry, index)`(기본 없음 — 오류: 색인 조회 실패)를 cookKey 지역 입력에 더한다(`WriteSettingsKey` 다음, 콘텐츠 해시 앞). 쿠킹 문맥에 `CookContext::index`(쿠킹 색인 — 처리기가 Cook에서 같은 유도를 한다, 문맥 없는 호스트는 null).
- **태그.** 메시 에셋은 쓰는 정점 입력 타입마다 패키지 태그 `VertexInputType` = 정점 입력 타입 이름(RenderBase 10.2절 — 예 `StaticMesh`, morph 있는 skinned는 그 이름)을 낸다(MaterialSchema `VertexInputTypeTagKey` — 메시 세션 요청, 태그 hook은 메시 타입 소유). 색인이 태그를 들고 있으므로 유도는 패키지를 열지 않는다.
- **유도.** MaterialCook `DeriveMaterialVertexInputs(index, material, out)`: 머티리얼을 Hard로 참조하는 항목을 따라가며(MaterialInstance면 그 인스턴스를 Hard로 참조하는 항목으로 계속 — 방문 집합으로 한 번씩) 참조자의 `VertexInputType` 태그 값을 모은다(byte 순·중복 없음). 같은 id가 둘인 항목도 태그를 읽는다(쿠커가 DuplicateAssetId로 따로 진단한다).
- **cookKey와 Record.** Material 처리기 `WriteDerivedKey`가 유도 목록(수 + 이름)을 쓴다 — 메시가 생기거나 태그가 바뀌면 cookKey가 바뀌어 부분 쿠킹 대상에 든다(색인은 프로젝트 전체라 부분·전체 쿠킹이 같은 목록이다). Cook은 `context.index`가 있으면 같은 유도를 해 선언 `usage`와 합친 정점 입력을 Record에 담는다(선언 순 다음 유도 순, 같은 id는 한 번). 번역 키·결과에는 넣지 않는다(8.4절).
- **시험(MS-T11).** 에디터 패키지 집합(디스크 임시 프로젝트)에 머티리얼과 태그 hook을 건 시험 에셋(메시 대신 — Hard 참조), 인스턴스 경유 참조자를 저장해 색인으로: 유도 목록(직접·인스턴스 경유·중복 없음·태그 없는 참조자 무시), 메시 추가 전후 `WriteDerivedKey` 키가 다름, Cook Record 정점 입력 = 선언 + 유도. 부분·전체 쿠킹 결과 동일은 색인이 프로젝트 전체라 같은 목록에서 따른다(쿠커 부분 쿠킹 시험은 cookKey 변화로 대상에 드는 것을 이미 본다).
- **리뷰 반영·한계.** 유도 키는 대상 자신의 cookKey에만 섞는다(Hard 전파 뒤 — 머티리얼을 쓰는 메시·레벨은 다시 쿠킹되지 않는다, `WriteDerivedKey`는 쓴 것이 있을 때만 true). 다시 만들기도 같은 유도를 하도록 단계 요청에 색인(`CookArtifactRequest::index`)을 넘기고, verify 대조(`SameSets`)가 정점 입력 목록도 본다. 부분 쿠킹도 맞다(개정 61 확인): 기존 매니페스트 항목이 모두 뿌리라(AssetSystem `AddExistingRoots`) 메시를 지우거나 참조를 끊으면 머티리얼의 유도 키가 다시 계산되어 다시 쿠킹된다 — 시험 `CookProject_PartialRecooksDerivedKey`. 실제 메시 hook(MeshAnimationAssets 5.6절 MA8)에서 색인 태그를 거쳐 Record 정점 입력까지는 `MaterialCook_UsageDerivationRealMeshes`가 본다. 남은 한계: (1) 엔진 전용 쿠킹은 색인에 프로젝트 메시가 없어 `/Engine` 머티리얼의 유도 목록이 비고 프로젝트 쿠킹과 cookKey가 다르다(엔진 기본 머티리얼은 정점 입력 전부를 쓰므로 Record는 같다). (2) `AssetIndex::Referencers`는 호출마다 색인을 훑는다(머티리얼 수 × 항목 × 의존) — 프로젝트가 커지면 실행당 역방향 표를 한 번 만드는 쪽으로 바꾼다(재서 정한다).
- MaterialSample 안·atlas 행 기본값의 적중·미적중 시험(MS3d5에서 넘김)은 MS6 함수 인스턴스·레이어 fixture와 함께 둔다 — 다른 머티리얼·커브 에셋 의존 fixture가 그때 같이 생긴다.

**MS3f 머티리얼 셰이더 컴파일(Renderer RS0a1 뒤, 개정 46).** 라이브러리 단계(셰이더 시스템 SSD85–SSD92 — 묶음 원천 Collect, 조합 열거, 머티리얼 job `warningsAsErrors = false`, Project 항목 키 = 묶음 id, Collision·Inconsistent·UnknownVertexInput)는 이미 있으므로 MS3f의 머티리얼 쪽 일은 실제 사슬의 확인이다.
- 완료 기준 시험(MaterialCook): 처리기가 실제 형식 정의(`D3D12_SM6` — 호스트가 못 만들면 SKIP)의 사실로 쿠킹한 머티리얼(사용 대상 StaticMesh)의 묶음을 `MaterialShaderBundles::Collect`로 받아, RendererShaders 타입·정점 입력 타입을 등록한 등록부로 `CompileShaderLibrary`(Project)를 돌린다. job 실패·묶음 문제가 없고, 라이브러리에 (묶음 id, pass 타입, StaticMesh, 퍼뮤테이션 0) 항목이 거르기 표(Renderer 21.4절)대로 있다 — 시험 머티리얼은 Unlit·Opaque·PDO라 머티리얼 pass 타입 넷 모두다.
- 생성 원문의 `[branch] if (상수 조건)`이 FXC에서 X3554 경고를 낸다(rocks-80 보고). UE `HLSLMaterialTranslator`도 동적 분기에 같은 `[branch]`를 쓰고 머티리얼 job은 경고를 오류로 하지 않으므로 바꾸지 않는다.
- **MS3f2(개정 64, MS-T10).** 형식별 텍스처 예산(Renderer 7.4절 — `형식 상한 − 렌더러 합계`)은 셰이더 워커의 형식별 상한 검사(컴파일한 셰이더의 SRV 수 대 형식 정의 `sampledTextures` — 렌더러 자원과 머티리얼 텍스처를 함께 센다)가 job에서 집행한다. 넘는 (머티리얼, pass, 퍼뮤테이션, 형식) job만 실패하고, 셰이더 라이브러리 단계가 실패 줄(형식·pass·정점 입력·퍼뮤테이션·묶음·머티리얼 + 진단 "sampled texture count N exceeds M")을 영어 Log로 남기고 머티리얼마다 쿠킹 오류 하나를 낸다. 번역은 형식마다 자기 샘플러 수만 막으므로(공유 샘플러 텍스처는 샘플러 상한 밖) 같은 머티리얼이 넓은 형식에서는 쿠킹된다. 시험 `MaterialCook_TextureBudgetPerFormat`: 공유 Wrap 샘플러 텍스처 파라미터 17개 머티리얼이 D3D12_SM6에서는 컴파일되고 D3D11_SM5(상한 16)에서만 pixel pass job이 실패한다. 번역 때 프로필 형식마다 예산을 미리 보여 주는 편집기 진단(Renderer 7.4절 "머티리얼 컴파일러는 번역 때…")은 pass별 렌더러 합계 표가 렌더러에 생기면(RS2 이후 pass) 더한다.
- 형식 등급: 번역 대상은 형식 등급을 읽지 않는다(traits `minimumTier`는 그래프 기능에서 유도). 등급 비교는 pass 타입 거르기가 `ShaderFormatFacts::capabilityTier`(셰이더 시스템 개정 73)로 한다.

**EC3 엔진 기본 머티리얼 완결 검사(AssetSystem 10.4절 결정 7, 개정 49).** `shader::MaterialShaderBundleSource::Collect(request, shaderTypes, sink)` — 단계가 Acquire한 Freeze 등록부를 넘긴다(셰이더 시스템 인터페이스 개정, 단계 `ShaderLibraryCookStage`가 `registry_`를 준다). `MaterialShaderBundles::Bind(table, rebuilder, formats)`가 형식 사실(`LoadMaterialCookFormats` — 호스트가 처리기와 같은 표를 준다)을 받는다. Collect는 traits `engineDefaultMaterial`인 묶음의 `vertexInputTypes`를 등록부의 정점 입력 전부로 넘기고, 형식마다 11.3절 완결 규칙을 검사한다(형식 사실이 없으면 그 형식은 `MaterialShaderSetMissing`). 불완전하면 그 형식의 묶음을 넘기지 않고 `MaterialDefaultIncomplete`를 Report한다(Project 라이브러리 단계가 그 형식을 실패로 본다).

**MS3e traits 거르기(MSR19 반영).** job 목록과 보고는 ShaderCore `EnumerateMaterialShaderCombinations(types, inputs, facts, traits, bundleId, includeDevelopment, out)`로 만든다(셰이더 라이브러리 단계와 같은 열거 — 조합 수가 같다). traits는 정규 바이트(`Span<const uint8>` — ShaderCore는 MaterialSchema를 모른다)로 넘기고 pass 타입(`RendererShaders`)의 `materialShouldCompile`이 MaterialSchema로 해석한다(머티리얼 쪽에서 pass별 규칙을 짐작해 거르지 않는다 — 그 규칙은 pass 타입 소유다. RS0a 해석기가 들어와 따로 "traits 거르기 없음"을 남기지 않는다).

**MS3e 설계(개정 54).**
- **열거 위치.** `MaterialShaderBundles::Collect`가 머티리얼마다 프로필 형식의 묶음을 넘길 때 (형식, 셰이더 집합)마다 한 번 위 함수로 조합을 센다(품질이 같은 집합을 공유하면 한 번 — 라이브러리 단계도 묶음 id로 합친다). 인자는 단계와 같다: 등록부 타입, 정점 입력 = 등록부 정점 입력 가운데 묶음 `vertexInputTypes`에 있는 것(등록부에 없는 id는 라이브러리 단계가 UnknownVertexInput으로 보고한다 — 여기서는 세지 않는다), 엔진 기본 머티리얼이면 등록부 정점 입력 전부(EC3), 형식 사실 = `Bind`의 사실, `includeDevelopment` = 요청 쿠킹 설정 `cookDevelopmentShaders`. 형식 사실이 없으면 job을 셀 수 없어 상한을 지킬 수 없으므로 영어 Log Error와 그 형식의 `MaterialShaderSetMissing`이다(조용히 세지 않고 넘기지 않는다 — 전에는 엔진 기본 머티리얼만 사실을 요구했다).
- **머티리얼별 수(`MaterialShaderJobCounts`).** 형식 수, 품질 수(넘긴 항목의 서로 다른 품질), 셰이더 집합 수, pass 셰이더 타입 수(조합의 서로 다른 타입), 퍼뮤테이션 수(서로 다른 (타입, 퍼뮤테이션 ID)), 정점 입력 타입 수(조합의 서로 다른 정점 입력 — 없음 제외), job 수(조합 수 합 — 조합 하나가 셰이더 타입 하나 = 단계 하나다). static 변형 축은 MS6 전까지 1이다(인스턴스가 부모 artifact를 쓴다 — MS6b2부터 변형 인스턴스 패키지가 자기 묶음을 넘긴다). `MaterialShaderBundles::Bind`의 jobs 배열(빌림)에 마지막 Collect의 (asset, 수) 목록을 package 순으로 담는다(MS-T4 표 시험이 읽는다). 형식 사실은 `Bind`에 필수다(빈 사실은 InvalidArgument — 모든 머티리얼이 Missing이 되는 호스트 실수를 막는다).
- **보고.** 머티리얼마다 영어 Log Info 한 줄(축별 수·job 수), 실행 끝에 합계 한 줄(머티리얼 수·머티리얼별 job 합 — 머티리얼 사이 공유 집합은 라이브러리가 한 번 컴파일하므로 실제 컴파일 수보다 클 수 있다·최대 머티리얼). 프로필 전체 job 합은 라이브러리 단계 stat `jobs`가 이미 적는다. 이전 쿠킹 대비 증감은 두 쿠킹 보고서의 stat 비교로 본다 — 쿠커가 이전 보고서를 읽는 기능은 없어 MS3e에 넣지 않는다(8.5절).
- **상한(AssetSystem 개정 요청 MAS13).** TargetProfile `materialShaderJobWarning`·`materialShaderJobError`(uint32, 0 = 끔 — 기본 끔, 프로젝트 프로필 파일이 칸별로 덮는다). 머티리얼 job 수가 오류 상한을 넘으면 진단 `MaterialShaderJobsOverLimit`(오류 — 게시하지 않는다, setting = job 수(u32 포화))이고 그 머티리얼의 묶음을 넘기지 않는다(셈과 대조를 먼저 하고 묶음은 그 뒤에 넘긴다 — 컴파일 비용을 쓰지 않는다, EC3 MaterialDefaultIncomplete와 같다), 아니고 경고 상한을 넘으면 같은 코드의 경고다. 끄는 설정은 0이다.
- **시험.** RendererShaders 타입·정점 입력으로: 형식 둘·집합 하나의 수(형식 2·집합 1·job = 형식마다 조합 합), 사용 대상 StaticMesh → 정점 입력 1, 사실 없는 형식 → Missing, 빈 사실 Bind → InvalidArgument, 상한 경고·오류 진단(오류면 묶음 없음)과 상한과 같으면 넘지 않음, 엔진 기본 머티리얼은 정점 입력 전부로 셈, MS3f 사슬 시험에서 센 job 수 = 라이브러리가 컴파일한 항목 수. 품질 여럿이 집합 하나를 공유하는 경우는 Quality Switch fixture가 생기는 MS-T4 표 시험에서 본다.

**UE와 다른 점(12.1절 대응).** UE 번역 키는 셰이더 맵 키 문자열 전체(플랫폼·`TextureReferencesHash`·Usage 포함 — `RE/Private/Materials/MaterialShared.cpp:3547`)다. Rocks는 사용 대상(8.4절)과 기본 텍스처 AssetId를 뺀다(의도한 편차 — 사용 대상은 job 목록만 바꾸고, 기본 텍스처는 사실만 결과에 닿는다). UE는 쓰는 품질 수준만 쿠킹하고 나머지를 기본 하나로 묶는다(`GetQualityLevelUsageForCooking` — `RE/Private/Materials/Material.cpp:2689–2714`). Rocks는 결과 공유로 같은 효과를 낸다(위).

### 12.9 MS6 구현 세부

- **MS6a 인스턴스 파라미터 해석(반환·주인·static 경고는 MS6b 9항이 대체 — 개정 68 — 렌더 rocks-23 합의 2026-12-04, RS0b3가 쓴다).** UE처럼 쿠킹은 static 아닌 `MaterialInstance`의 override 배열을 그대로 두고(기본 처리기), 실행 때 부모 사슬로 푼다(UE `UMaterialInstance::GetScalarParameterValue` 등이 부모를 따라간다 — `MaterialInstance.cpp`). 변형이 아닌 인스턴스는 부모가 바뀌어도 패키지 byte가 그대로다(변형은 MS6b). Material 모듈 `ResolveMaterialInstanceParameters(registry, access, material, parameters, textures)`(`Material/MaterialInstanceParameters.h`):
  - material은 Material 또는 MaterialInstance다. 잎 → 루트로 부모를 따라 루트 `Material`을 찾아 그 handle을 돌려준다(렌더는 루트 artifact·셰이더 묶음을 쓴다 — static 아닌 인스턴스는 자기 artifact가 없다).
  - `parameters`는 루트 `Material::parameters`와 같은 순서·길이의 사본이고, 키(`CompareParameterKeys`)가 같은 override 가운데 잎에 가장 가까운 것의 값이 `defaults`에 들어간다 — Scalar(`defaults[0]`), Vector(LinearColor r·g·b·a), DoubleVector(x·y·z·w), DynamicBool(0·1). `MaterialConstantInputs.parameters`에 그대로 넣는다.
  - `textures`는 `parameters`와 같은 길이의 텍스처 객체 handle이다: Texture 파라미터면 override 텍스처(가장 가까운 것) 또는 루트 `referencedTextures[texture]`, 아니면 null. 렌더는 텍스처 slot의 `parameter` 번호로 이 표를 본다(참조 텍스처 번호로 보면 같은 텍스처를 직접 샘플하는 slot까지 바뀐다 — `parameters[i].texture`는 루트 번호 그대로라 override를 담지 않는다). 값이 null인 텍스처 override는 건너뛴다(UE `IsValidParameterValue` — 부모 값으로 내려간다). override 텍스처 종류가 slot `kind`와 맞는지는 렌더가 대조해 Error Log를 남긴다(UE `ValidateTextureOverrides` — 이 함수는 slot을 모른다). static 값이 있는 인스턴스는 부모 셰이더 집합을 쓰며 Warning이다(쿠킹은 `MaterialStaticVariantPending`).
  - 키는 같고 종류가 다른 override(예: Scalar 목록에 Vector 파라미터 키)는 적용하지 않고 영어 Warning이다. 루트 표에 없는 키의 override는 UE처럼 무시한다(부모 편집 뒤 남은 override). 아직 적용하지 않는 종류(TextureCollection·Font·RuntimeVirtualTexture·SparseVolumeTexture·ParameterCollection override)가 루트 파라미터에 맞으면 Warning을 남기고 기본값을 둔다(MS6 후속).
  - 오류: material null InvalidArgument, Material·MaterialInstance가 아니면 TypeMismatch, 부모가 없는 인스턴스(루트 없음)는 NotFound, 사슬이 `MaxMaterialInstanceChain`(64)을 넘으면(순환 — V3) CorruptData와 Error Log, 루트 `referencedTextures` 번호가 범위 밖이면 CorruptData, 객체를 열지 못함·할당 실패는 그 오류. 실패하면 out 내용은 정해지지 않는다. 에셋 Registry 접근 범위 안(게임 스레드)에서 부른다.
- **MS6b static 변형 인스턴스(설계 — 개정 69, UE 교차 검증 반영).** UE `UMaterialInstance::InitStaticPermutation`(MI = `RE/Private/Materials/MaterialInstance.cpp`:2422)처럼 static 값·변형 trait가 부모와 다른 인스턴스는 자기 셰이더 집합(UE `bHasStaticPermutationResource` — 자기 셰이더 맵)을 가진다. 그 아래의 static 아닌 자식은 가장 가까운 변형 조상의 셰이더 집합을 쓴다(UE `GetMaterialResource` MI:2098–2110).
  1. **유효 집합.** 인스턴스의 유효 static 값 = 사슬(그 인스턴스 → 루트)의 `staticSwitchOverrides`·`staticComponentMaskOverrides`·`staticEnumOverrides`를 parameterId마다 가장 가까운 것으로 합친 것(한 인스턴스 안의 같은 parameterId는 처음 것 — 개정 71, 번역이 parameterId로 찾는다 — UE `GetAllParametersOfType` MI:2305–2345). 유효 traits = 루트 traits에 `traitOverrides`를 칸마다 가장 가까운 것으로 덮은 것이고, 사용 대상(`addedVertexInputs`·`removedVertexInputs`)은 목록 전체가 아니라 이름마다 가장 가까운 것으로 합친다(UE 플래그별 — MI:2673–2680).
  2. **변형 판정.** 인스턴스는 부모가 있고 자기 유효 집합이 부모의 유효 집합(부모가 Material이면 루트 값)과 다르면 변형이다 — static 값 또는 변형을 만드는 trait 11칸(`HasStaticPermutationOverrides` — UE `HasOverridenBaseProperties` MI:5178–5189). 루트가 엔진 기본 머티리얼이면 trait 칸만 판정에서 뺀다(UE MI:5172–5176 — static 값은 그래도 변형을 만든다). 편차(개선): UE는 자기 static override가 있으면 값이 부모와 같아도 변형이다(`HasStaticParameters` MI:5454–5467, `TrimToOverriddenOnly` MI:4613) — Rocks는 결과가 같은 중복 셰이더 집합을 만들지 않는다. 레이어 스택 override(`overridesLayerStack`)는 MS7이다(그때까지 `MaterialStaticVariantPending` 경고 유지).
  3. **번역 입력.** 변형의 번역 입력 = 루트 그래프 + 유효 traits 전체(셰이더 맵 id에 드는 displacement·maxWorldPositionOffset·surfaceCacheSharing 포함 — UE `GetBasePropertyOverridesHash` MI:5112–5155, `Material.cpp:376–383`) + 유효 static 값 가운데 루트 기본값(루트 그래프 닫힘의 static 파라미터 노드 기본값 — 함수 안 포함, 함수 인스턴스 override는 MS6 함수 인스턴스 단계)과 다른 것(`MaterialTranslationInput::staticParameters`). 그 차이가 비어도(부모 변형의 값을 루트 기본값으로 되돌린 자식) 변형은 자기 집합을 만든다(개정 71 정정 — 로드가 가장 가까운 변형을 고르므로 비워 두면 부모 변형을 잘못 쓴다. 같은 번역은 번역 너겟·셰이더 집합 id로 공유된다). 정점 입력은 루트 선언 사용 대상과 변형 자기 아래의 유도 집합(12.8절 MS3g를 변형 AssetId에서 — 인스턴스 referencer까지 내려간 것)의 합에 유효 추가·제거를 이름마다 적용한 것이다(개정 71 편차·개선: UE는 루트 사용 플래그 전체라 형제 사용 대상 셰이더도 만든다 — 변형 셰이더를 쓰는 것은 그 아래 referencer뿐이다).
  4. **쿠킹.** 인스턴스 처리기가 변형이면 루트 Material을 의존 opener(Hard 사슬)로 열어 Material 처리기와 같은 실행(`MaterialCookRun` — 번역 너겟·파라미터 표·artifact·셰이더 묶음 Record)을 돌리고 결과를 인스턴스의 새 쿠킹 전용 필드 `staticPermutation : MaterialStaticPermutation`(`parameters`·`artifacts`·`formatArtifacts` — Material의 같은 이름 필드와 같은 형식)에 쓴다. 변형의 파라미터 표는 자기 static 설정에서 닿는 파라미터만 담는다(루트 표와 다를 수 있다 — UE는 그래프 전체 cached data와 uniform expression set으로 나눈다, 편차). 텍스처·컬렉션 번호는 루트의 `referencedTextures`·`parameterCollections` 번호다(쿠킹 참조 모으기는 static 분기와 무관하게 그래프 전체를 모으므로 부분집합 — 아니면 `MaterialReferencesOutOfSync`). 변형 패키지 byte는 루트 그래프와 조상 인스턴스의 static·trait override에 따라 바뀐다 — 부모·루트는 Hard 의존이라 Hard 전파가 cookKey에 넣는다(조상을 고치면 아래 변형이 다시 쿠킹된다). 변형이 아니면 지금처럼 기본 처리기로 쓰고 필드는 빈다. 셰이더 묶음 Record 키는 인스턴스 AssetId + 인스턴스 cookKey이고, 인스턴스는 변형이 아니어도 빈 Record를 둔다(개정 71 — 묶음 원천이 에디터 패키지를 열지 않고 "묶음 없음"과 "Record 잃음"을 가른다). 묶음 원천 Collect·다시 만들기 hook은 `MaterialInstance` 패키지도 받고, 빈 Record는 묶음을 넘기지 않는다(머티리얼 수에 세지 않는다).
  5. **로드(MS6a 확장).** `ResolveMaterialInstanceParameters`는 잎에서 가장 가까운, `staticPermutation`이 빈 것이 아닌 인스턴스를 artifact 주인으로 삼는다(없으면 루트). 사본 표는 주인의 파라미터 표이고, override는 사슬의 모든 인스턴스에서 같은 규칙으로 적용한다(UE proxy가 잎 → 부모로 값을 찾는다 — MI:384–396). 반환은 (루트 handle, artifact 주인 handle)이고 렌더는 주인의 artifact·셰이더 묶음을 쓴다. 텍스처 기본값 번호는 루트 `referencedTextures` 번호다.
  6. **나눔.** MS6b1 유효 집합·변형 판정(`MaterialStaticVariantPending` 판정 교체), MS6b2 인스턴스 처리기의 변형 쿠킹·`staticPermutation` 필드·묶음 원천, MS6b3 로드 확장(렌더에 반환 모양 변경 알림). 12.6절 4·6항과 12.8절 static 변형 항목은 MS6b2·MS6b3에서 함께 고친다.
  7. **MS6b1 구현(개정 70).** MaterialCook `IsMaterialStaticVariant(registry, access, instance)`(`MaterialCook/MaterialStaticVariant.h`)가 2항 판정이다 — static 값은 키마다 이 인스턴스의 처음 override와 부모 사슬의 가장 가까운 같은 키 override를 비교하고(부모 사슬에 없으면 다름), trait 11칸은 부모 사슬의 가장 가까운 override 또는 루트 traits(`enableTessellation`은 루트 `traits.displacement.enableTessellation` — 처음 구현은 루트 칸이 없다고 보고 false와 비교했다, MS6b2에서 고침), 사용 대상은 이름마다 가장 가까운 추가·제거 또는 루트 usage와 비교한다. 인스턴스 처리기의 `MaterialStaticVariantPending` 판정이 이 함수를 쓴다(12.8절의 "부모 값 대조와 엔진 기본 머티리얼 제외는 MS6" 해소). 사슬 끝에 루트가 없으면(NotFound) Warning 뒤 변형이 아니다(UE MI:2431–2435). 시험 `MaterialCook_StaticVariantAgainstParent`.
  8. **MS6b2 구현(개정 71).**
     - **유효 입력.** MaterialCook `ResolveMaterialStaticVariantInputs(registry, access, instance, out)`(`MaterialCook/MaterialStaticVariant.h`)이 1항 유효 집합을 `MaterialStaticVariantInputs`(`root`, `traits`, `statics`, `addedVertexInputs`·`removedVertexInputs`)로 만든다. static 값은 잎 → 루트로 (parameterId, 종류)마다 처음 것이다(번역은 parameterId로만 찾는다 — 범위가 다른 같은 parameterId 키는 가까운 것). StaticSwitch는 `Bool`, StaticComponentMask는 `ComponentMask`이고, StaticEnum은 번역 종류·파라미터 노드가 없어 넣지 않는다(TODO(MPQ-StaticEnumParameter) — 판정에는 든다). traits는 루트 traits에 사슬 override를 루트 쪽부터 덮는다(`enableTessellation`·displacement 다섯 칸 → `traits.displacement`, blendable 둘 → `traits.postProcess`). 사용 대상은 이름마다 잎 쪽 처음 결정(한 인스턴스 안은 추가 먼저 — 판정과 같다)이다. 루트가 엔진 기본 머티리얼이면 trait·사용 대상 override를 쓰지 않고 `engineDefaultMaterial`만 끈다(변형은 엔진 기본 머티리얼이 아니다 — 묶음 원천의 전체 정점 입력 규칙을 받지 않는다).
     - **실행.** `MaterialCookProcessor::CookInstance(context)`가 인스턴스 쿠킹 전체다. `Run`·`BuildBundles`가 Material과 MaterialInstance를 함께 받는다 — 인스턴스면 판정 → 유효 입력 → 루트 Material(같은 Registry — 인스턴스 패키지 열기가 Hard 닫힘을 연다)로 모으기·번역·조립을 돌리고, 번역 키는 assetType `MaterialInstance`·statics, 번역 입력·파라미터 표 소유는 루트 AssetId, 묶음 Record 키·Log 대상은 인스턴스다. statics는 루트와 모은 그래프의 static 파라미터 노드(`parameterValue` hook의 StaticSwitch·StaticComponentMask) 기본값과 비교해, 노드가 없거나 모든 노드 기본값과 같은 것을 뺀다.
     - **리뷰 반영.** 판정의 static 값 비교는 전체 키가 아니라 parameterId(같은 인스턴스 안은 처음 것)로 한다 — 유효 입력 합치기와 같은 기준이어야 범위·소유가 다른 같은 parameterId 키에서 판정과 번역이 어긋나지 않는다. 사슬의 조상이 레이어 스택을 덮어도(유효 입력 `layered`) 변형 쿠킹을 하지 않고 `MaterialStaticVariantPending`(related = 그 조상)이다. 번역 키 assetType은 늘 `Material`이라 입력이 루트와 같은 변형은 루트 번역 너겟을 공유한다. 아래 referencer가 쓰는 정점 입력을 사용 대상 제거가 지우면 Warning Log다(UE "missing usage flag"). 루트 Material의 유도는 변형 아래까지 내려가 변형만 쓰는 입력도 루트 집합에 든다(과잉 — 변형 아래를 빼려면 유도가 변형 판정을 알아야 해 후속, TODO(MPQ-VariantUsageSplit)).
     - **인스턴스 처리기.** `MaterialInstanceCookProcessor(materials)`는 Material 처리기를 빌린다(버전 Guid 2). 설정 키·유도 키(`DeriveMaterialVertexInputs` — 인스턴스 자기 AssetId)는 Material 처리기와 같다. 레이어 스택 override 인스턴스는 `MaterialStaticVariantPending` 경고 뒤 변형 쿠킹 없이 빈 Record다.
     - **필드.** Material 모듈 `MaterialStaticPermutation`(`Material/MaterialStaticPermutation.h` — `parameters`·`artifacts`·`formatArtifacts`)과 `MaterialInstance::staticPermutation`이다. 쿠킹이 쓰기 동안만 채우고 되돌린다(Material 처리기와 같은 규칙).
  9. **MS6b3 구현(개정 72).** `ResolveMaterialInstanceParameters`는 `Result<MaterialInstanceResolution>`(`Material/MaterialInstanceResolution.h` — `root`, `artifactOwner`)을 돌려준다. 주인은 잎 → 루트로 `staticPermutation.artifacts`가 빈 것이 아닌 처음 인스턴스(없으면 루트)다. 사본 표는 주인의 파라미터 표(변형이면 `staticPermutation.parameters`, 아니면 루트 `parameters`)이고 텍스처 기본값은 그 표의 `texture` 번호로 루트 `referencedTextures`를 본다(범위 밖 CorruptData). override는 사슬의 모든 인스턴스에서 MS6a 규칙으로 적용한다(주인 표에 없는 키는 무시 — 변형이 닿지 않는 파라미터). 렌더는 주인이 루트면 루트 `artifacts`·`formatArtifacts`, 아니면 주인 `staticPermutation`의 것을 쓰고, 변형 표·artifact도 루트 `referencedTextures`·`parameterCollections` 크기로 `ValidateCookedMaterial`한다(해석은 이진 탐색 전에 주인 표만 `ValidateMaterialParameterTable` — 실패 CorruptData). 셰이더 집합은 artifact의 `shaderSetId`로 찾는다. 쿠킹 안 된 패키지(에디터·Tryout)에서 static override(값·변형 trait — 엔진 기본 머티리얼 루트면 trait 제외, 레이어 스택)를 가진 인스턴스가 주인보다 잎 쪽이면 Warning이다. 쿠킹 패키지는 경고하지 않는다 — 쿠커가 판정했다(부모와 같은 값은 변형이 아니고, 반영 못 한 레이어 스택은 쿠킹 때 `MaterialStaticVariantPending`, 형식 없는 프로필은 그리지 않는다).
