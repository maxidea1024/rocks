# 머티리얼 시스템(MaterialSystem) 설계

## 9. 파라미터

### 9.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 종류 | Scalar·Vector·DoubleVector·Texture·TextureCollection·Font·RuntimeVirtualTexture·SparseVolumeTexture·StaticSwitch·ParameterCollection(실행 중 종류), StaticComponentMask(에디터 전용) | `RE/Public/Materials/MaterialParameters.h:187–207` |
| 식별 | 이름 + 연관(전역·레이어·혼합) + 레이어 index. 전역은 index 없음 | `MaterialParameters.h:25–46` |
| 메타데이터 | 값·primitive data index, 에디터 전용 그룹·설명·범위·정렬·Guid | `MaterialParameters.h:446–497` |
| 상수 layout | preshader 버퍼(`float4` 배열), VT·텍스처 컬렉션 묶음, 텍스처·샘플러 slot(최대 128), 공유 샘플러 `Wrap_`·`Clamp_WorldGroupSettings`. 이름 `"Material"`, 정점 전용 압축판 `"MaterialVS"` | `RE/Private/Materials/MaterialUniformExpressions.cpp:524–700, 960–1001` |
| 기본값 | `DefaultValues` 바이트 표에 오프셋으로 | `RE/Public/MaterialShared.h:729–737, 860`, `MaterialUniformExpressions.cpp:1105–1111` |
| preshader | opcode 집합(상수·파라미터·산술·TextureSize 등) | `RE/Public/Shader/Preshader.h:19–75` |
| 평가 | 렌더 스레드 `EvaluateUniformExpressions`가 버퍼를 채우고 uniform buffer를 만들거나 갱신, 결과를 캐시 | `RE/Private/Materials/MaterialRenderProxy.cpp:458–637`, 캐시 `RE/Public/Materials/MaterialRenderProxy.h:48–85` |
| 값 해석 순서 | proxy 값 → (에디터) 임시 override → 기본값 표 | `RE/Private/Shader/Preshader.cpp:390–465`, `MaterialUniformExpressions.cpp:1526–1543` |
| 인스턴스 | 타입별 해시 맵에 값, 없으면 부모 proxy로 재귀. 게임 스레드 변경은 렌더 명령으로 전달하고 캐시를 무효화 | `RE/Private/Materials/MaterialInstanceSupport.h:207, 259–265, 406–418`, `RE/Private/Materials/MaterialInstance.cpp:295–398, 608–625` |
| static | static switch·component mask·지형 레이어 가중치(랜드스케이프 바인딩)·레이어 구성이 셰이더 맵 키에 들어간다 | `RE/Public/StaticParameterSet.h:396–468`, `RE/Public/MaterialShared.h:1345–1348` |
| 컬렉션 | 머티리얼당 최대 2개(초과 시 번역 오류), 컬렉션 크기 `r.MPC.MaxVectorStorage` 1280(초과는 경고만), `float4` 배열 하나짜리 uniform buffer, 씬의 버퍼 → 없으면 기본 인스턴스 | `RE/Public/ParameterCollection.h:13–18`, `RE/Private/Materials/HLSLMaterialTranslator.cpp:5069–5072`, `RE/Private/Materials/ParameterCollection.cpp:25–30, 798–830`, `RR/Private/ShaderBaseClasses.cpp:119–141` |
| 함수 안 파라미터 | 일반 함수 호출은 연관을 바꾸지 않으므로 전역 연관이다. 그래서 같은 이름은 같은 파라미터가 된다(레이어·혼합 호출만 연관을 바꾼다, `RE/Private/Materials/MaterialExpressions.cpp:7238–7239, 7273–7274`) | 근거에서 추론. 번역기의 파라미터 소유자 스택(`RE/Private/Materials/HLSLMaterialTranslator.h:803–807`) 전체 경로는 추적하지 않았다(미확인) |

### 9.2 식별

`ParameterKey = { ownerAssetId, ParameterId, scope }`.
- **ownerAssetId** = 파라미터 노드가 있는 에셋(머티리얼 또는 함수 — 함수 인스턴스를 거쳐 부른 함수면 호출된 인스턴스(레이어·혼합 scope는 그 기반 함수 — 12.10절 MS7a 6항, 레이어 파라미터의 callPath는 레이어 노드 id로 시작), MaterialSample로 펼친 머티리얼이면 그 머티리얼, 12.8절 MS3d1)이다. 계획 14.7절의 "MaterialAssetId·ParameterId·layer instance 경로·function call-site NodeId 경로"와 같다.
- **scope** = 전역 | 함수 호출 경로(호출 위치 NodeId 목록) | 레이어(레이어 Guid, 그 안의 호출 경로) | 혼합(혼합 Guid, 그 안의 호출 경로).
- 계획 14.7절대로 함수 안 파라미터는 **호출 위치마다 독립**이다. 같은 함수를 두 번 부르면 두 파라미터다. 여러 호출이 공유해야 하는 파라미터는 파라미터 노드의 "공유" 표시로 전역 scope에 둔다. 이것은 UE와 다르다(9.1절: UE는 같은 이름이면 합쳐진다).
- **이름**은 표시·검색용이다. 인스턴스 에디터는 이름과 그룹으로 보여 주고, 저장은 키로 한다. 같은 scope의 같은 이름은 V8 오류다.
- **외부 그래프 번역**(Unreal 교환 UXR4, 2026-11-20 — 개정 58에서 UXR16 반영): UE 그래프는 이름이 같은 파라미터 노드를 하나의 파라미터로 친다. 번역기([Unreal 교환 형식](../UnrealExchange/08-Material.ko.md) 8.7절)는 노드를 지우지 않고, 머티리얼 그래프 안에서 같은 이름·같은 파라미터 종류(5.4절 V8)의 파라미터 노드 묶음 모두에 첫 노드의 `parameterId`와 기본값을 넣는다 — 입력이 있는 파라미터 노드(StaticSwitchParameter 등)의 서로 다른 입력이 남는다. 같은 `parameterId`·같은 값의 노드는 번역(LowerParameters·파라미터 표 Merge)이 파라미터 하나로 친다(값이 다르면 ParameterConflict). 함수 안에서 UE global association인 파라미터는 위의 "공유" 표시를 붙인 전역 scope 파라미터로 옮긴다. 인스턴스 override 하나는 Rocks 키 하나로 옮겨진다.
- 레이어 순서를 바꿔도 레이어 Guid가 그대로라 override가 남는다. UE는 index를 다시 매긴다(`RE/Public/Materials/MaterialParameters.h:78, 134` `RemapLayerIndex`).

### 9.3 종류와 단계

| 종류 | 값 | 재컴파일 | 단계 |
|---|---|---|---|
| Scalar | float | 없음 | MAT0 |
| Vector | float4(색·벡터) | 없음 | MAT0 |
| Texture | 텍스처 에셋 참조(종류는 그래프가 고정) | 없음(종류가 같으면) | MAT0 |
| Dynamic Bool | bool(셰이더 분기) | 없음 | MAT2 |
| Static Bool | bool | static 변형 | MAT0 |
| Static Component Mask | RGBA 4비트 | static 변형 | MAT2 |
| Static Enum(preset 선택 등) | 정수 | static 변형 | MAT2 |
| Collection 참조 | 컬렉션 에셋 | static 변형(layout이 원문에 들어간다) | MAT2 |
| Layer Stack | 레이어·혼합 함수 목록 | static 변형 | MAT3 |
| Double Vector(절대 위치 등) | `Double4`(5.3절 — uniform은 double high·low 두 slot) | 없음 | MS2c(19장) |
| sparse volume | `SparseVolumeTexture` 참조 | 없음 | 6.14절(MS12). 번호는 SVT 번호 공간이다 |
| 가상 텍스처·텍스처 컬렉션·커브 atlas | 해당 에셋 참조 | 없음 | 런타임 가상 텍스처는 구현([VirtualTexture](../VirtualTexture/07-MaterialSampling.ko.md) 7.5·7.6절). 텍스처 컬렉션은 TODO — 노드 서술과 속성은 MS1b, lowering은 선행(19.4.1절 `MPQ-TextureCollection`) 뒤. 커브 atlas는 MS2c5(6.10절)에서 구현 — 행 번호 scalar 파라미터 |
| font | (미리 구운 Font, 페이지) | 없음 | 구현([6.15절](06-IR/FontSamples.ko.md)). 파라미터 노드는 `FontSampleParameter`다. 쿠킹한 표에는 페이지의 텍스처 파라미터로 적는다 |
| 지형 layer weight | (layer 이름, weightmap 번호) | static 변형 | 지형 TN5b, 아래 |

- **지형 layer weight(개정 157 — 요청 TNR4, 지형 TN5b).** 규칙은 [지형 14.6.2절](../Terrain/14-MaterialCombination.ko.md)이 정한다. 다른 static 종류와 다른 점은 셋이다. (1) 키가 parameterId가 아니라 layer 이름이다. 그래서 `MaterialStaticParameterValue`에 넣지 않고 따로 `MaterialInstance::staticLayerWeights`, `MaterialTranslationInput::layerWeights`를 둔다. (2) 사슬에서 이름마다 합치지 않고 목록이 있는 가장 가까운 instance의 목록 전체를 쓴다. (3) 노드는 공개 문맥의 `StaticLayerWeight`로 읽고, 번역이 그래프에 노드가 없는 파라미터(`Weightmap<i>`, `LayerMask_<이름>`)를 만든다. 이 파라미터의 owner는 `GeneratedMaterialParameterOwner`이고 `IrParameterOrigin::generated`가 참이다. 그래프의 파라미터가 같은 이름이면 ParameterConflict다.

- **IR 정체(6.12절 MS2e2).** 번역은 파라미터를 ParameterKey에서 만든 정체 Guid로 구분한다: 주 그래프 파라미터는 ParameterId, 함수 안은 SHA-256(소유 에셋, ParameterId[, 호출 경로 — "공유"가 아니면]) 앞 128 bit. IR 파라미터·텍스처 표는 이 정체로 찾고, static 값 입력은 원래 ParameterId로 찾는다(개정 74 — 12.9절 MS6c 10항, UE StaticParameters 이름 일치).

### 9.4 상수 식 프로그램과 상수 블록

- **상수 식 프로그램**(`MaterialConstants::steps`): 모든 `Uniform` 빈도 출력을 함께 계산하는 명령열 하나다. 명령은 모듈 번호 순 IR 값이고 피연산자는 앞 명령 번호이며 형식 버전을 가진다(6.10절 MS2c2 — 스택 기계는 버렸다).
  - 명령: 상수, 파라미터 읽기(모듈 파라미터 표 번호), 그리고 UE가 uniform 식으로 접는 연산과 같은 목록(사칙·Min·Max·Abs·Floor·Ceil·Round·Truncate·Frac·Saturate·Sign·Sqrt·Reciprocal·Length·Normalize·Dot·Cross·삼각·역삼각·Exp·Log 계열·Fmod·Modulo·Negate·Clamp·swizzle·구성·Float↔Double). Lerp·Pow·비교·선택은 UE처럼 접지 않는다(셰이더가 계산하고 피연산자가 출력이 된다). 컬렉션 값은 World마다 실행 중에 바뀌므로 명령이 아니라 컬렉션 cbuffer 읽기다.
  - UE preshader opcode(`RE/Public/Shader/Preshader.h:19–75`)와 같은 연산 집합이다.
  - 텍스처 크기는 텍스처 slot의 논리 크기를 읽는 프로그램 명령(TextureSize)이다 — 셰이더는 그 결과 상수를 읽는다(7.4절, TextureStreaming 5.3절).
  - 실행은 float32이고 Double 값만 double이다(LWC 파라미터 — UE도 double 두 칸이다). 실행 결과는 쿠킹 바이트가 아니므로 결정성 규칙(AssetSystem 10절) 대상이 아니다. 다만 같은 실행 파일에서는 같은 입력에 같은 결과를 낸다(멀티스레드 평가도 순서 무관).
- **상수 블록 layout**(`MaterialConstants`): 머티리얼 컴파일러가 7.4절 5항 규칙으로 정한다.
  - 순서: float 계열 slot(상수 식 출력을 크기 큰 것부터, 같은 크기는 값 번호 순으로 채움, Double은 tile·offset 두 칸) → int·uint slot → bool 비트 slot. MS2c2는 float 계열만 낸다(프로그램 값이 Float·Double뿐이다). int·uint·bool slot은 Dynamic Bool 파라미터(MAT2)가 생길 때 더한다.
  - 텍스처는 상수 블록 밖의 자원 slot `MaterialTexture<k>`(k는 모듈 텍스처 표의 (출처, id) 순 — 6.10절 MS2c3)이다. Texture Size는 slot의 논리 크기를 읽는 프로그램 명령이고 결과가 float 멤버가 된다(6.10절 MS2c3b).
  - layout 표 = 상수 블록 멤버 목록(`MaterialConstants` — 출력 값·칸·성분) + 모듈 텍스처 표(`IrModule::Textures()` — 출처·id·종류·기본 asset). 자기 샘플러를 쓰는 slot은 표에 칸을 두지 않고 생성 원문이 샘플 값에서 유도한다.
  - UE는 preshader 버퍼를 `float4` 배열 하나로 두고 이름 없이 오프셋으로 접근한다(`MaterialUniformExpressions.cpp:642`). Rocks는 GLES 에뮬레이션의 타입 분리 규칙 때문에 float·int·uint를 나눈다.
- **평가 위치.** 렌더 lane이 `MaterialRenderState`마다 (파라미터 version, 컬렉션 version)이 바뀐 때만 상수 식을 실행하고 상수 블록을 채운다(UE와 같은 위치, 9.1절). 게임 lane은 바뀐 파라미터 값만 프레임 packet으로 보낸다(RenderBase 1절 "불변 값 묶음"). 평가가 많으면 CP2 병렬 실행을 쓴다(구현 때 측정).
- **상수 블록 수명.** 머티리얼 렌더 상태의 상수 블록은 `Persistent`(RenderBase 9.4절)다. 값이 바뀌면 새 블록을 할당하고 이전 블록은 `Retire`한다(진행 중 프레임이 읽고 있을 수 있다). GLES는 CPU 사본이고 업로드 판단은 RenderBase 9.4절대로다.

**MS4a 런타임 평가(MaterialRuntime — Renderer 17.1절 "MS4 최소", 개정 47).** 렌더 lane이 쓰는 순수 계산만 둔다(장치·상수 블록 할당·업로드는 RS0b 렌더러 몫). 모듈 `MaterialRuntime`(Engine Runtime, 의존 MaterialSchema·Core — 3.2절 표의 RenderBase·ShaderCore·GraphicsTypes 의존은 셰이더 집합 열기·상수 블록을 더할 때 붙인다).
- **렌더 상태** `MaterialRenderState`: artifact traits를 `ReadMaterialShaderTraitsFixed`(할당 없음)로 읽은 domain·blendMode·twoSided·shadingModels·usesOpacityMask·usesWpo·usesPdo·castsShadow·castsRayTracedShadow·engineDefaultMaterial과 `floatVectors`·텍스처 slot 수다. `MakeMaterialRenderState(artifact, out)` — traits 손상은 CorruptData. 마스크 기준값은 생성 원문 정의(`MATERIAL_OPACITY_MASK_CLIP`)라 상태에 없다.
- **상수 평가** `EvaluateMaterialConstants(artifact, inputs, workspace, out)`: `out`은 `floatVectors × 4` float(상수 블록 byte 그대로 — float4 배열). 명령 번호 순으로 한 번 실행하고(피연산자는 앞 명령 — 로드 검증 `ValidateMaterialArtifact`가 보장, 평가도 범위를 다시 보고 위반은 CorruptData), slot마다 그 명령 값의 성분을 `vector·firstComponent`에 쓴다. `workspace`는 명령마다 값 4칸을 담는 재사용 버퍼(`MaterialConstantWorkspace` — 처음 크기를 맞춘 뒤 할당 없음)다.
  - 입력 `MaterialConstantInputs`: 파라미터 값 표(`Span<const MaterialParameterInfo>` — 지금은 `Material::parameters` 기본값, 인스턴스 override 평탄화는 MS6)와 텍스처 slot마다 크기(`MaterialTextureExtent` x·y·z — 수는 slot 수와 같아야 하고 아니면 InvalidArgument, 텍스처가 없는 slot은 0 — 렌더러가 해석한 텍스처의 크기, UE `GetResource()->GetSizeX/Y/Z`).
  - 값 형: Float 명령은 float32로, Double 명령은 double로 계산한다(UE `FValue` 성분 형). 결과 성분 수는 명령 `components`다. 피연산자가 1성분이면 넓히고 성분 수 밖은 0이다(UE `AsType` — 컴파일러는 같은 형만 만든다). 연산별 피연산자 수(`MaterialConstantOperandCount`)·TextureSize 모드는 로드 검증과 평가가 같은 규칙으로 본다.
  - 연산 의미(UE `ShaderValue.cpp:965–1013`·`Preshader.cpp`): Divide·Reciprocal·Fmod·Modulo는 안전 제수(|x| < 1e-5면 부호대로 ±1e-5 — UE `GetSafeDivisor`, 0은 +), Fmod·Modulo는 그 뒤 C fmod(UE `FMath::Fmod` — |y| ≤ 1e-8이면 0), Round = floor(x + 0.5), Frac = x − floor(x), Sign = −1·0·1, Saturate = clamp(x, 0, 1), Clamp = min(max(x, lo), hi)(UE preshader `ShaderValue.cpp:1569–1572` — lo > hi면 hi), Min·Max = UE `(a < b)`, Abs = UE `(x < 0) ? −x : x`(−0 유지), Asin·Acos는 [−1, 1]로 자른 뒤(UE `FMath`), Exp2 = pow(2, x), Log2 = ln(x) × 1/ln 2(UE `FMath` 상수), Length = sqrt(dot), Normalize = x × 1/sqrt(max(dot, 1e-5²))(UE `NormalizeInPlace`), Log10 = ln(x)·(1/ln 10), Atan2(y, x), Splat·Swizzle(즉시값 2 bit씩 — 피연산자 성분 수 밖이면 0)·Append·Convert(Float↔Double — Double→Float은 float 반올림), Parameter = 표의 `defaults[0..components)`, Texture = slot 번호(TextureSize의 피연산자), TextureSize Logical = (x, y, z), Texel = (1/x, 1/y, z > 0 ? 1/z : 0) — 텍스처가 없으면(크기 0) UE처럼 (0, 0, 0).
  - slot 종류: Value는 값 성분(Double 값이면 float로), DoubleTile·DoubleOffset은 tile = floor(v / `MaterialDoubleTileSize` + 0.5)(double로 — 생성 원문 상수·`MaterialDouble.rsh`와 같은 규칙. UE `GetTileFor`는 float로 바꾼 뒤 floor해 큰 값 경계에서 다를 수 있다), offset = v − tile × 크기를 float로 쓴다.
  - 결정성: 같은 입력이면 모든 기계에서 같은 byte다(부동소수 환경이 기본일 때). 조명 굽기(Ignis 결정 IGD56)가 이 함수의 값을 그대로 구우므로, 초월 함수와 fmod는 CRT가 아니라 DeterministicMath로 계산한다(Float 명령은 double로 넓혀 계산해 float로 한 번 반올림). NaN은 `out`에 쓸 때 고정 quiet NaN(0x7FC00000)으로 바꾼다(CPU 기본 NaN의 부호가 다르다). 식의 모양과 특수값 처리는 위 UE 의미 그대로다.
- **텍스처 slot 해석** `MaterialTextureReference(artifact, parameters, slot)`: 파라미터 slot이면 그 파라미터의 기본 텍스처 번호(`MaterialParameterInfo::texture` — 파라미터 번호가 표 밖이면 NoMaterialReference), 아니면 slot의 `texture` — 둘 다 `Material::referencedTextures` 번호다(없으면 NoMaterialReference — 렌더러는 Error 로그와 엔진 기본 텍스처, RenderBase 대체 규칙). 샘플러 상태는 slot `sampler`(텍스처 자기 샘플러·노드 샘플러)이고 장치 샘플러 선택은 렌더러 몫이다.
- 시험(MS-T7 일부): 연산마다 UE 값 대조(안전 제수·Fmod 0·Normalize 0·Round 음수·Sign 0), 성분 넓히기, Double tile·offset 경계(±크기/2), TextureSize·TexelSize·텍스처 없음, 손상(피연산자 앞 번호 아님·slot 범위 밖·표 번호 밖) CorruptData, 출력 크기 InvalidArgument, 같은 입력 두 번 같은 byte, 렌더 상태·텍스처 slot 대상. 실제 쿠킹 artifact를 렌더러가 평가하는 사슬 시험은 RS0b 연결 때 둔다.

### 9.5 static 파라미터와 변형

- 부모가 있는 인스턴스가 static 값(Static Bool·Component Mask·Enum·컬렉션 참조·레이어 구성)이나 **변형을 만드는 기본 속성 override**(UE `HasOverridenBaseProperties`의 11칸 — 블렌드 모드·shading preset·양면·thin surface·dithered LOD·masked 그림자·반투명 velocity·pixel animation·테셀레이션·마스크 기준값·사용 대상, 12.8절 MS3d3)를 바꾸면 static 변형이 생긴다. maxWorldPositionOffset·displacement·surfaceCacheSharing·blendable 위치·우선순위 override는 변형을 만들지 않는다. UE도 기본 속성 override가 있으면 static 변형을 만든다(`RE/Private/Materials/MaterialInstance.cpp:2415–2424`, 키 `RE/Public/MaterialShared.h:1376` `BasePropertyOverridesHash`).
- 변형은 부모 머티리얼 그래프 + 인스턴스 사슬의 static 값으로 번역한다. 번역 너겟 키에 정규화한 static 값 목록이 들어간다(12.2절).
- static 변형이 없는 인스턴스는 부모 산출물(셰이더 집합)을 그대로 쓰고 자기 값 배열만 가진다.
- 에디터는 static 값을 바꿀 때 "새 변형 컴파일" 비용을 표시한다(계획 14.5절 "static variant"). dynamic 값만 바꾸면 compile job은 0이다(계획 MT04).
- `DynamicMaterialInstance`는 static 값을 바꿀 수 없다(실행 API 오류 `ErrorCode::Unsupported` — `UnsupportedSetting`은 4.2절 에셋 진단 코드다, 개정 86).

### 9.6 인스턴스 override 해석

- **평탄화.** 인스턴스를 로드하거나 편집할 때, 셰이더 집합을 가진 조상(머티리얼 또는 static 변형)의 layout 기준으로 값 배열을 만든다. slot마다 가장 가까운 override, 없으면 머티리얼 기본값이다.
  - 부모가 바뀌면(편집·hot reload) 자손 인스턴스의 배열을 다시 만든다. 자손 목록은 AssetIndex 역방향 의존으로 찾는다.
  - 그리기 경로에서 부모를 거슬러 찾지 않는다. UE는 렌더 스레드에서 부모 proxy로 재귀한다(9.1절).
- **`DynamicMaterialInstance`**(MaterialRuntime — UI MaterialBrush와 월드가 함께 쓴다, 개정 86). 부모의 평탄화 배열(렌더 표 공간 — 인스턴스면 텍스처 override를 덧붙인 번호, UiToolkit 41.12절 3항)을 복사해 시작하고, 종류별 설정(`SetScalar`·`SetVector`·`SetDoubleVector`·`SetBool`·`SetTexture`)으로 slot 하나를 바꾸고 값이 실제로 바뀌면(비트 비교) version을 올린다. slot index를 미리 얻는 API(`FindSlot`)를 두어 매 프레임 키 검색을 피한다. 이름 찾기(`FindSlot(Name)`)는 전역 scope만 보고(없음 NotFound, 모호 InvalidArgument), 표의 이름과 pool(Name domain)이 다른 이름은 WrongContext다 — 같은 글자인데 없다고 하는 오진단을 막는다(개정 87, UiToolkit 41.13절). UE도 index 기반 설정을 둔다(`RE/Public/Materials/MaterialInstanceDynamic.h:41, 48`). 텍스처 값은 참조 번호이고, `referencedTextureCount` 이상은 소유자가 붙인 런타임 텍스처 칸이다(UE MID의 임의 텍스처 — 기본값 null 파라미터·같은 텍스처를 나누는 파라미터도). 쿠킹 검증(`ValidateCookedMaterial`)은 쿠킹 데이터만 보고, 인스턴스는 `SetTexture` 때 소유자가 알린 전체 수로 범위를 검사한다(InvalidArgument — 개정 85, UiToolkit 41.4절 b4).
- **텍스처 값.** 텍스처 override는 텍스처 에셋의 논리 handle이다. 실제 장치 자원은 그래프 구성 때 TextureStreaming의 바인딩 snapshot으로 해석한다(TextureStreaming 결정 "교체 게시": descriptor를 제자리에서 덮지 않는다). 그래서 스트리밍이 mip을 바꿔도 머티리얼 상수 블록을 다시 만들지 않는다. UE도 간접 참조를 묶어 같은 효과를 낸다(`RE/Private/Materials/MaterialUniformExpressions.cpp:1712–1729`).
- **layout이 바뀔 때(hot reload).** 새 layout의 slot을 `ParameterKey`로 찾아 이전 값을 옮긴다. 없어진 키의 override는 에셋에는 남기고(복원 가능) 진단으로 표시한다. 타입이 바뀐 키는 기본값으로 두고 진단한다.

### 9.7 파라미터 컬렉션

- **에셋.** scalar·vector 파라미터 목록(`ParameterId`·이름·기본값). layout = scalar를 4개씩 묶은 `float4` + vector `float4` 배열이다(UE와 같은 배치, `RE/Private/Materials/ParameterCollection.cpp:720–731`).
- **펼치기(Ignis IGD54, 2026-12-22).** base 상속을 펼친 layout과 기본값(가까운 base override가 이김 — UE `GetParameterData`)은 Material 모듈 `FlattenParameterCollection`(`Material/ParameterCollectionFlatten.h`) 하나가 계산한다. 쿠킹의 layout, 조명 굽기의 값, 런타임 컬렉션 버퍼가 함께 쓴다. 항목 형 `MaterialCollectionEntry`는 MaterialSchema에 있다(MaterialCompiler에서 옮김).
- **머티리얼당 개수.** 처음에는 2개다. UE 값과 같다(`RE/Public/ParameterCollection.h:13–18`). pass 셰이더 하나의 상수 버퍼는 공유 slot 5 + 정적 조명 1 + 머티리얼 블록 1 + 컬렉션 2 + pass 1 = 최대 10으로 형식 정의 상한 12–14 안이다(RenderBase 9.5절, 개정 5). 늘리려면 이 예산을 다시 본다.
- **크기 상한(개정 231).** 컬렉션에 따로 상한을 두지 않는다. 셰이더 워커가 형식마다 단계의 uniform `vec4` 합(GLES PS 224)과 상수 버퍼 크기를 검사하므로(셰이더 시스템 7.2절 4항), 넘는 머티리얼은 그 형식의 셰이더 컴파일 오류로 알 수 있다. 같은 컬렉션이라도 함께 쓰는 블록에 따라 들어가는지가 달라서 에셋 저장 때 정할 수 없다(개정 5의 고정 값 계획을 바꾼다).
- **바인딩(개정 231).** 생성 원문은 `cbuffer MaterialCollection<k>`로 내고, 렌더러는 머티리얼 상수 블록(`MaterialConstants`)처럼 이름으로 찾아 묶는다(9.9절). 공유 상수 slot의 동적 등록(16절 MRB4)은 하지 않는다.
- **값.** World마다 컬렉션별 값이 있고 게임 lane이 바꾼다(9.8절). 바뀐 값은 프레임 packet으로 넘어가고 렌더 lane이 컬렉션 상수 블록을 갱신한다.
- **키.** 컬렉션 **layout**(파라미터 목록·순서)이 번역 키에 들어간다. 기본값·실행 중 값은 들어가지 않는다. UE는 컬렉션 StateId를 셰이더 맵 키에 넣는다(`RE/Public/MaterialShared.h:1351–1354`).

### 9.8 컬렉션의 World 값

Plume 요청 PUR31([Plume 12.10.3절](../Plume/12-GameplayIntegration/12.10-Pu11Plan.ko.md))과 게임 코드가 쓴다. 9.7절 "값"을 이 절이 구체로 정한다. 단계는 PCV1(값과 알림), PCV2(렌더 상수), PCV3(Sparks), PCV4(Sandbox 장면)다. PCV1은 렌더 없이 혼자 쓸 수 있다.

**UE 5.8 방식.**

| 항목 | 동작 | 근거 |
|---|---|---|
| 소유 | World가 컬렉션마다 `UMaterialParameterCollectionInstance` 하나. World를 만들 때와 컬렉션을 읽었을 때 메모리의 컬렉션마다 만들고, 그래도 없으면 처음 물을 때 만든다 | `RE/Private/World.cpp:1897–1953`, `:1981–2011`, `RE/Private/Materials/ParameterCollection.cpp:84–98` |
| 값 | 이름 → 바꾼 값 맵 둘(scalar·vector). 없는 이름이면 거짓 | `RE/Private/Materials/ParameterCollection.cpp:969–1045` |
| 알림 | 값을 바꾼 그 자리에서 (이름, 값) 하나씩. 같은 값을 다시 넣으면 없다 | 같은 곳, `RE/Public/Materials/MaterialParameterCollectionInstance.h:65–77` |
| 렌더 | 프레임 끝에 한 번 상수 버퍼를 갱신한다. 전용 서버는 하지 않는다 | `RE/Private/LevelTick.cpp:1391–1405`, `ParameterCollection.cpp:1081–1096` |
| 되돌리기 | `ForceReturnToDefaultValues` | `ParameterCollection.cpp:1113–1119` |

**자리(MD17).** WorldIntegration의 World Subsystem `ParameterCollectionSubsystem`(`WorldIntegration/Materials/ParameterCollectionSubsystem.h`)이다. WorldIntegration을 싣는 타깃의 게임·편집·Tryout·미리보기 World에 모두 있다(`WorldSubsystemWithPreview`). 렌더를 쓰지 않으므로 그 모듈을 싣는 전용 서버에도 있다. 다른 Subsystem은 정리 순서를 위해 의존으로 선언한다(관찰자를 먼저 뺀다). 값은 World 것이다: 새 World(레벨 이동, Tryout)는 기본값에서 시작하고, 에셋은 바뀌지 않는다. 네트워크로 복제하지 않는다(UE와 같다).

**키는 `AssetId`다.** World 객체는 에셋 객체를 직접 쥐지 않는다([EngineRuntime 30.1절](../EngineRuntime/README.ko.md)). UE는 이미 메모리에 있는 에셋을 받으므로 바로 답하지만, Rocks는 읽는 중일 수 있다. 그래서 컬렉션마다 상태가 있다.

| 상태 | 뜻 | `Use` | `Set` | `Get`·이름 목록 |
|---|---|---|---|---|
| `Unused` | 아무도 쓰지 않았다 | 읽기를 시작한다 | 읽기를 시작하고 `Loading`처럼 | `NotReady`(읽기를 시작하지 않는다 — const 함수다) |
| `Loading` | 읽는 중 | 그대로 | 적어 두고 성공. 같은 이름·종류는 뒤의 값이 이긴다 | `NotReady` |
| `Ready` | 값이 있다 | 그대로 | 바로 바뀐다 | 지금 값 |
| `Failed` | 읽지 못했다 | 다시 읽는다 | 읽기 오류를 돌려주고 적지 않는다 | 읽기 오류 |

- 이미 상주한 에셋이면 `Use`나 첫 `Set` 안에서 바로 `Ready`가 된다(`AssetManager::AcquireResidentLease`). 컬렉션을 쓰는 머티리얼이 레벨과 함께 올라왔으면 대개 이 경우다(머티리얼의 Hard 참조). 상주하지 않았거나(`NotReady`) 편집기의 로더 테이블에 아직 없으면(`NotFound`) `RequestAsset`으로 읽는다. 정말 없는 에셋은 그때 가려진다.
- `Loading`에서 적어 둔 값은 `Ready`가 될 때 넣는다. 그때 없는 이름이나 다른 종류는 Warning을 이름마다 한 번 남기고 버린다. 상주한 에셋에 처음 부른 `Set`은 이름을 바로 알 수 있으므로 적어 두지 않고 오류를 돌려준다.
- 읽지 못하면 적어 둔 값을 그대로 쥔다. 에디터에서 다시 저장하거나 `Use`를 다시 불러 읽히면 그때 넣고 `Ready`를 알린다.
- 한 번 쓴 컬렉션은 World가 끝날 때까지 lease를 쥔다. UE는 에셋이 GC되면 값을 조용히 잃는다. Rocks는 값이 참조 여부에 따라 사라지지 않는다.

**API.**

```cpp
enum class ParameterCollectionState : uint8 { Unused, Loading, Ready, Failed };

// 바뀐 까닭이다.
enum class ParameterCollectionChangeKind : uint8 {
    Ready,    // 값을 쓸 수 있게 됐다. 이름은 전부다.
    Values,   // Set·ResetValues로 값이 바뀌었다. 이름은 Get이 달라진 것이다.
    Reloaded, // 에디터에서 다시 저장한 에셋으로 바꿨다. 이름은 전부다(없어진 이름이 있을 수 있다).
    Failed    // 읽지 못했다. 이름은 없다.
};

struct ParameterCollectionChange {
    AssetId collection;
    ParameterCollectionChangeKind kind;
    // 종류마다의 이름이다(겹치지 않는다). 알림 함수 안에서만 유효하다.
    Span<const Name> scalars;
    Span<const Name> vectors;
};

using ParameterCollectionObserver = Delegate<void(const ParameterCollectionChange&)>;

struct ParameterCollectionObserverHandle {
    AssetId collection;
    DelegateHandle observer;
};

// 렌더 연결이 읽는 지금 값이다(PCV2).
struct ParameterCollectionConstants {
    Span<const Vec4> vectors;
    // float4의 비트가 하나라도 바뀌면 오른다(알림과 따로다).
    uint64 version = 0;
};

class ParameterCollectionSubsystem final : public WorldSubsystem {
public:
    static WorldSubsystemType Type() noexcept;
    // 엔진 Subsystem 없는 호스트(도구·시험)가 묶는다.
    Result<void> BindManager(AssetManager& manager) noexcept;

    Result<ParameterCollectionState> Use(AssetId collection) noexcept;
    ParameterCollectionState State(AssetId collection) const noexcept;

    Result<void> SetScalar(AssetId collection, Name parameter, float value) noexcept;
    Result<void> SetVector(AssetId collection, Name parameter, const LinearColor& value) noexcept;
    Result<float> GetScalar(AssetId collection, Name parameter) const noexcept;
    Result<LinearColor> GetVector(AssetId collection, Name parameter) const noexcept;
    Result<void> ResetValues(AssetId collection) noexcept;

    // 깊은 base부터의 순서이고 겹치지 않는다. Reloaded나 World의 끝까지 유효하다.
    Result<Span<const Name>> ScalarNames(AssetId collection) const noexcept;
    Result<Span<const Name>> VectorNames(AssetId collection) const noexcept;

    Result<ParameterCollectionObserverHandle>
    AddObserver(AssetId collection, ParameterCollectionObserver observer) noexcept;
    void RemoveObserver(const ParameterCollectionObserverHandle& handle) noexcept;

    Result<ParameterCollectionConstants> Constants(AssetId collection) const noexcept;
    // 다시 저장한 컬렉션의 새 판을 요청한다(프레임마다 — 렌더 연결이 부른다).
    void RequestChangedCollections() noexcept;
};
```

- **이름 찾기.** 자기 파라미터를 먼저 보고 base 사슬을 따라간다(UE `GetScalarParameterByName`). scalar와 vector는 따로 찾는다. base와 자식에 같은 이름이 있으면 `Get`은 자식 것을 읽고, `Set`은 이름이 같은 파라미터를 모두 바꾼다(UE `GetParameterData`가 이름으로 덮는 것과 같다). 오류: null 컬렉션이나 빈 이름 `InvalidArgument`, 없는 이름 `NotFound`, 이름이 다른 종류로만 있으면 `TypeMismatch`, 다른 pool의 이름 `WrongContext`(9.6절과 같다. 읽는 중에도 에셋 Registry의 pool과 견줘 바로 알린다). 한 컬렉션 안에 이름이 겹치면 앞의 것을 읽는다(UE와 같다).
- **그 밖의 오류.** AssetManager가 없으면 `Unsupported`, World가 끝난 뒤 `ShuttingDown`이다. 이 둘과 인자 오류는 상태를 바꾸지 않는다. `RequestAsset`이 그 자리에서 거절하면 그 오류를 돌려주고 `Failed`가 된다.
- **되돌리기.** `ResetValues`는 `Ready`면 기본값으로 바꾸고, `Loading`·`Failed`면 적어 둔 값을 지운다. `Unused`면 무동작이고 읽기를 시작하지 않는다.
- **기본값.** `FlattenParameterCollection`이 펼친 값이다. UE의 `Get`은 바꾼 값이 없으면 base 파라미터의 `DefaultValue`를 돌려줘, 자식이 base override로 덮은 값을 무시한다(`ParameterCollection.cpp:1067–1079`). 그리는 값(`GetParameterData`)과 다르므로 분명한 결함이다. Rocks의 `Get`은 늘 그리는 값이다.
- **같은 값.** 비트로 견준다(9.6절과 같다 — NaN을 거듭 넣어도 알림이 되풀이되지 않는다). 기본값과 같은 값을 처음 넣으면 바꾼 값으로 기억하되 알리지 않는다. UE는 이때도 알린다.
- **알림.** `Set`이 돌아오기 전에 그 자리에서 부른다(게임 스레드). 에셋을 읽은 뒤의 `Ready`·`Failed`·`Reloaded`는 AssetManager의 Pump(프레임 시작, World Tick 전)에서 온다. 상주한 에셋의 `Ready`와 그 자리에서 거절된 `Failed`는 그것을 부른 `Use`나 `Set` 안에서 온다. 첫 `Set`이 `Ready`를 부르면 값을 넣은 뒤 `Ready` 하나만 알린다. `Failed`는 다시 읽히기 전까지 한 번만 알린다. 이미 `Ready`인 컬렉션에 건 관찰자에게는 지난 일을 다시 알리지 않는다. 건 뒤 `State`를 본다.
- **`Ready`와 `Reloaded`를 받으면** 이름 목록부터 모두 다시 읽는다. `Values`는 알린 이름만 다시 읽으면 된다.
- **알림 안에서 할 수 있는 일.** 이 객체의 모든 함수를 부를 수 있다. 컬렉션마다 `MulticastDelegate` 하나를 주소가 바뀌지 않는 항목에 둔다. 그 안에서 더한 관찰자는 다음 알림부터 받고, 뺀 관찰자는 바로 더 부르지 않는다(자기 자신도 뺄 수 있다). 안에서 값을 바꾸면 안쪽 알림이 먼저 끝난다. 이름 목록은 알림마다 자기 것이라 안쪽 알림이 덮지 않는다. World를 끝내는 것은 안 된다. 관찰자가 사라질 때는 스스로 `RemoveObserver`를 부른다.
- **다시 저장(에디터).** 새 판이 준비되면 기본값과 이름을 바꾸고 World에서 바꾼 값은 이름으로 옮긴다. 없어진 이름이나 종류가 바뀐 이름의 값은 Warning을 남기고 버린다. 이름과 값이 그대로면 알리지 않는다. 새 판을 읽지 못하면 Error를 남기고 옛 값을 그대로 쓴다. `RequestChangedCollections`가 요청을 시작하고, `RenderSceneConnection`이 `ComponentAssetLoader::RequestChangedAssets`와 같은 자리에서 부른다. 렌더 연결이 없는 World는 다시 저장을 따라가지 않는다(다른 컴포넌트 에셋과 같다). base 컬렉션만 다시 저장해도 자식을 새로 펼친다(`AssetManager`가 Hard 참조하는 쪽의 판도 올린다).

Plume의 쓰임(PU11a3)은 이렇다: 연결된 컬렉션마다 `AddObserver` → `Use` → `Ready`면 `ScalarNames`·`VectorNames`로 모두 읽는다. 그 뒤 `Values`는 알린 이름만, `Reloaded`는 처음처럼 모두 다시 읽는다. 쿠킹에서 이름과 타입이 필요하면 World 없이 `FlattenParameterCollection`을 쓴다.

**펼친 값의 이름.** `FlattenedParameterCollection`에 항목과 순서가 같은 `names : Array<Name>`과 `levels : Array<uint32>`(가장 깊은 base가 0)를 더한다. 쿠킹 layout과 서명은 그대로다(이름은 셰이더에 들어가지 않는다).

**렌더 상수(PCV2).** 9.9절이다.

**Sparks(PCV3).** UE는 Blueprint에 `UKismetMaterialLibrary`의 `Set`·`GetScalarParameterValue`, `Set`·`GetVectorParameterValue`를 준다(`Engine/Classes/Kismet/KismetMaterialLibrary.h:30–42`). Rocks는 모듈 `ScriptRendering`이 `World.Rendering`에 host 정의 함수로 준다([RenderTargetTexture 13장](../RenderTargetTexture/07-Sparks.ko.md)과 같은 bridge).

| 함수 | C++ |
|---|---|
| `SetCollectionScalar(collection: ParameterCollection, name: string, value: float)` | `SetScalar` |
| `SetCollectionVector(collection: ParameterCollection, name: string, value: Color)` | `SetVector` |
| `GetCollectionScalar(collection: ParameterCollection, name: string): float?` | `Use`, `GetScalar` |
| `GetCollectionVector(collection: ParameterCollection, name: string): Color?` | `Use`, `GetVector` |
| `ResetCollection(collection: ParameterCollection)` | `ResetValues` |
| `IsCollectionReady(collection: ParameterCollection): bool` | `Use`, `State` |

- **대상은 스크립트의 World다.** 다른 World의 값은 바꾸지 않는다. 렌더 연결이 없는 전용 서버에서도 값을 읽고 바꾼다.
- **읽는 중.** `Set`은 적어 두고 성공이다. `Get`은 null이고 `IsCollectionReady`는 거짓이며 Warning이 없다. 정상인 상태이기 때문이다. 셋 다 쓰지 않은 컬렉션이면 읽기를 시작한다. 스크립트는 `?? 기본값`으로 쓰거나 `IsCollectionReady`를 기다린다. UE는 에셋이 늘 메모리에 있어 이 상태가 없다.
- **실패.** 하지 못한 부름은 원인 Warning 한 줄이고 `Get`은 null이다(RTD14와 같다). 없는 이름, 다른 종류, 빈 이름, 읽지 못한 컬렉션이 여기에 든다. UE의 `Get`은 없는 이름에 0을 준다. 0은 쓸 수 있는 값이라 null로 가른다.
- **`IsCollectionReady`와 실패.** 읽기를 시작하지 못한 그 부름만 Warning이다. 이미 실패한 컬렉션은 거짓만 준다. 프레임마다 묻는 함수라서 되풀이해 알리거나 다시 읽지 않는다. 읽지 못한 원인은 subsystem이 Error로 한 번 남긴다. 에셋 관리자가 없는 World는 컬렉션의 상태가 남지 않아 부를 때마다 알린다.
- **`ParameterCollection`에 `ScriptType`을 붙인다.** 스크립트 필드와 `Asset(...)`에 쓸 수 있는 타입이 된다.
- **알림은 주지 않는다.** UE도 값이 바뀐 알림(`OnScalarParameterUpdated`)은 C++에만 있다. host 정의 이벤트의 인자는 객체와 엔진 struct뿐이라 컬렉션과 이름을 넘길 수도 없다. 스크립트는 필요한 때 `Get`으로 읽는다.

시험: 읽기 전의 `Set`과 `Get`(Warning 없음, 읽은 뒤 적용), 지금 값과 되돌리기, 렌더 연결이 있을 때와 없을 때, 없는 이름·다른 종류·빈 이름의 `Set`과 `Get`, 읽을 수 없는 World, `EveryHostMember.spark`의 모든 함수 링크.

**시험(PCV1).** 기본값(base 둘, 가까운 override), `Get`이 덮은 기본값을 돌려줌, 이름이 겹치는 base와 자식(값과 판 번호), 한 컬렉션 안의 겹친 이름, 오류(인자, 없는 이름, 다른 종류, 다른 pool, manager 없음, World가 끝난 뒤), 같은 값·NaN·기본값과 같은 첫 값의 알림 없음, 읽기 전에 적은 값(순서, 없는 이름, 다른 종류, 지우기), 상주한 에셋의 첫 `Use`와 첫 `Set`(알림 하나), 읽기 실패와 다시 읽기(적어 둔 값이 남음, `Failed` 한 번), World 둘의 값이 따로임, 알림 안의 Set·Add·자기 Remove·다른 컬렉션 Use, 다시 저장(값 유지, 없어진 이름, 기본값만 바뀜, base만 바뀜, 그대로면 알림 없음, 새 판 실패), World가 먼저 끝난 뒤 온 통지, 미리보기 World에 있음.

### 9.9 컬렉션의 렌더 상수(PCV2)

World 값(9.8절)을 머티리얼이 읽게 한다.

**UE 5.8 방식.** 렌더 장면이 `StateId → 상수 버퍼` 맵을 갖고(`Renderer/Private/ScenePrivate.h:2080`, `RendererScene.cpp:778–797`), 그릴 때 장면의 버퍼가 없으면 컬렉션의 기본값 버퍼를 묶는다(`Renderer/Private/ShaderBaseClasses.cpp:127–140`). `StateId`는 컬렉션의 layout이 바뀌면 바뀐다. 값이 바뀌어도 그림자 캐시를 무효로 하지 않는다.

**키.** (컬렉션 `AssetId`, layout 서명)이다. 서명이 UE의 `StateId` 몫을 한다. 같은 서명이면 같은 자리에 같은 파라미터가 있다.

- 서명은 MaterialSchema `MaterialCollectionSignature(entries, vectors)` 하나가 계산한다: float4 수, 항목마다 `ParameterId`·칸·성분. 이름과 기본값은 들어가지 않는다(셰이더가 읽는 자리와 상관없다).
- 쿠킹한 artifact에 `collectionLayouts : Array<ContentHash>`를 더한다. `collections`와 수와 순서가 같다(다르면 쿠킹 데이터 손상). 번역 너겟과 셰이더 묶음에는 들어가지 않으므로 다시 번역하거나 컴파일하지 않는다. 패키지만 다시 쓰게 처리기의 설정 키에 `MaterialArtifactFormatVersion`(1)을 더한다.

**누가 무엇을 갖는가.**

| 값 | 자리 | 수명 |
|---|---|---|
| 기본값 | `RenderMaterialDesc::parameterCollections` → `RenderMaterial` → 머티리얼 GPU 상태의 상수 버퍼 | 머티리얼 |
| World 값 | `SceneChangeList::parameterCollectionUpdates` → `RenderScene` → 장면 GPU 상태의 상수 버퍼 | 장면 |

- `MaterialCollectionValues { AssetId collection; ContentHash layout; Span<const Vec4> values; }`다. 순서는 `ResolveMaterialReferenceTables(artifact 주인)`의 `collections`(루트 다음에 사슬 레이어의 것)이고, `artifact.collections[k]`가 그 번호다. 셰이더의 `MaterialCollection<k>`는 `k`이지 이 번호가 아니다. 읽지 못했거나 비어 있는 칸은 null id다. `MaterialRenderCache`가 `FlattenParameterCollection`으로 채운다. 기본값 버퍼를 UE처럼 컬렉션마다 하나로 나누지 않는다. 머티리얼마다 많아야 두 개의 작은 버퍼이고, 그 대신 등록과 해제 순서가 따로 필요 없다.
- `RenderParameterCollectionUpdate { AssetId collection; ContentHash layout; Span<const Vec4> values; }`다. 장면은 컬렉션마다 하나를 쥐고, 새 갱신이 서명과 값을 함께 바꾼다.
- 그릴 때 장면에 키가 같은 값이 있으면 그것을, 아니면 기본값을 묶는다. World가 한 번도 쓰지 않은 컬렉션은 보내지 않으므로 기본값으로 그려진다. 미리보기처럼 값을 바꾸지 않는 World도 같다.

**판정.** artifact가 읽는 컬렉션의 칸이 없거나 null이거나 서명이 artifact와 다르면 지금처럼 `Collections` 판정(기본 머티리얼)이다. 칸이 어긋난 머티리얼을 렌더러가 그리는 일은 없다.

**다시 저장(에디터).** 컬렉션을 고쳐 저장하면 머티리얼 캐시가 새 기본값으로 새 판을 만들지만, 머티리얼을 다시 쿠킹하기 전까지는 artifact의 서명이 옛것이다. 연결은 그 판을 `MaterialNextVerdict::Drop`으로 버리고 경고를 남긴다. 기다리게 두지 않는 까닭은, 다시 쿠킹하지 못하는 머티리얼이면 끝이 없어 풀 지도와 표면 추적이 계속 `NotReady`가 되기 때문이다. 캐시는 다음 에셋 바꾸기가 끝나면 다시 요청한다. 지금 판이 자기 옛 기본값으로 계속 그려지고(World 값은 새 서명이라 맞지 않는다), 다시 쿠킹한 판이 오면 바꾼다. 없어진 컬렉션을 읽는 판은 버리지 않는다(다시 쿠킹해도 생기지 않는다).

**보내기.** `RenderSceneSubsystem`이 packet을 만들 때 `ParameterCollectionSubsystem`의 `Ready` 컬렉션을 훑어, 판 번호나 서명이 마지막으로 보낸 것과 다르면 싣는다. 한 프레임에 여러 번 바꿔도 마지막 값 한 번이다. packet이 받아들여지지 않으면 다음 프레임에 다시 싣는다. 새 연결에 붙으면 그 장면은 비어 있으므로 보낸 기록을 지운다. `ParameterCollectionConstants`에 `layout`을 더하고, 훑는 함수 `ForEachConstants`를 더한다. 값이 바뀐 packet은 그림을 바꾸는 변경이다(`HasDrawnSceneChanges` — 에디터의 다시 그리기와 경로 추적 누적이 본다).

**묶기.** 머티리얼 pass를 여는 세 함수가 단계마다 `MaterialCollection0`·`MaterialCollection1`의 자리를 `MaterialConstants`와 함께 찾고, `BindMaterial`이 묶는다. 그리기를 만드는 쪽은 `RendererGpu::BindMaterialShaders` 하나로 버퍼를 정한다. 셰이더가 읽는 칸에 버퍼가 없으면 `BindMaterial`이 거짓이고 그리지 않는다. 장면은 지금 그래프를 만드는 장면(`Renderer::LastScene`)이다. 장면 버퍼는 `UploadScene`에서 판 번호가 다를 때만 새로 만들고 옛것은 `Retire`한다. 개수 상한 2(`MaxMaterialCollections`)는 번역기와 함께 쓰도록 MaterialSchema로 옮긴다.

**값이 바뀌면 다시 그리는 것.** 머티리얼 상수가 바뀐 것과 같은 규칙을 그 장면에만 적용한다.

- 그림자 깊이를 머티리얼 셰이더로 그리거나 변위를 쓰는 머티리얼이 바뀐 컬렉션을 읽으면, 그 행의 머티리얼 번호를 올린다(`ApplyMaterialChanges`의 `ShadowValues`). 바뀐 컬렉션을 읽는 그런 머티리얼이 없으면 행을 훑지 않는다. 값을 프레임마다 바꾸는 World의 정적 그림자 캐시는 그 행에서 프레임마다 다시 그려진다(머티리얼 파라미터를 프레임마다 바꿀 때와 같다). 비용은 PCV4 장면에서 잰다. 지형은 그림자 서명에 컬렉션 판 번호를 섞는다. UE는 이때 캐시한 그림자를 그대로 둔다. 캐시가 낡은 모양을 남기는 분명한 결함이고, 머티리얼 상수에는 이미 이 규칙이 있다.
- voxel화한 재질과 Radia의 지형 카드도 머티리얼 revision을 섞는 자리에 컬렉션 판 번호를 섞는다.
- 광선의 불투명도·투과 테이블은 여러 장면이 메시마다 나눠 쓴다. 컬렉션을 읽는 머티리얼의 테이블만 장면마다 따로 두고(`RayOpacityKey::scene`), 텍스처의 지문에 컬렉션 판 번호를 섞어 낡은 것으로 만든다. 다시 구한 테이블은 경로 추적 누적을 처음부터 시작하게 한다.
- Radia의 메시 카드와 지형의 풀 지도는 따로 무효로 하지 않는다. 카드는 배경 갱신이 차례로 새 값을 담고, 풀은 머티리얼 파라미터 값이 바뀐 때와 같다.
- 런타임 가상 텍스처의 페이지는 다시 그리지 않는다. 머티리얼 파라미터 값이 바뀐 때와 같다(VirtualTexture 8.3절).
- 컬렉션을 쓰지 않는 머티리얼의 행은 건드리지 않는다.

**이전 프레임 값.** 컬렉션 값으로 정점을 미는 머티리얼의 velocity는 이전 위치도 지금 컬렉션 값으로 구한다(UE와 같다).

**UI 머티리얼(PCV2b).** UiRender는 상수와 묶기가 따로라 나중 단계로 나눈다(9.10절). 그때까지 UI 머티리얼과 노드 미리보기는 지금 오류 그대로다.

**시험(PCV2).**

- 서명: 칸·성분·id·float4 수가 바뀌면 다름, 이름과 기본값은 같음. 쿠킹한 artifact에 서명이 있음, 수가 다르면 손상.
- 판정: 칸 없음, null, 다른 서명, 맞는 서명. 기본값 사본이 desc가 사라진 뒤에도 유효함.
- 장면: 갱신 적용, 같은 값이면 판 번호 그대로, 서명 교체, 장면 둘이 따로임, 잘못된 갱신(null, 유한하지 않은 값은 그대로 받음 — 값은 검사하지 않는다).
- 캐시: 마스크 머티리얼 행만 번호가 오름, 다른 장면의 행과 컬렉션을 쓰지 않는 행은 그대로, 지형 그림자 서명, voxel 키.
- 보내기: 쓰지 않은 컬렉션은 없음, 첫 `Ready`, 여러 번 바꾼 값은 마지막 하나, 같으면 없음, 거절된 packet 뒤 다시 보냄, 다시 저장 뒤 새 서명.
- 불투명도: 컬렉션을 읽는 머티리얼의 테이블만 장면의 것.
- 다시 저장: 배치가 낡은 새 판은 버리고 지금 판이 남음, 다시 쿠킹한 판은 바꿈.
- 그리기: 아래의 Sandbox 장면 `PC`. 머티리얼 셰이더는 쿠킹해야 생기므로 단위 시험이 아니라 쿠킹 장면으로 본다. WARP가 광선 pass를 돌리지 못하면 실제 GPU에서 본다.

**Sandbox 장면 `PC`(PCV4, 장면 번호 94).** 컬렉션으로 칠하고 민 그림을, 같은 값을 상수로 적은 머티리얼의 그림과 프레임마다 견준다. 물체와 기준 그림은 장면 `CP`(Renderer 58.9절)의 것을 쓴다.

- 에셋은 `/Game/Collections`에 둔다. 컬렉션 둘(`PC_Tint`의 벡터 `Tint`, `PC_Motion`의 스칼라 `Lift`)과 머티리얼 넷(표면, Volume, 광원 함수, 후처리)이다. 두 컬렉션은 크기가 다르고, 읽지 않는 파라미터의 값은 -300이다. 칸이나 컬렉션이 어긋나면 그림이 크게 달라진다. 소스와 임포트 명령은 `Sources/Collections/make_collections.py`가 만든다.
- 렌더러에 주는 기본값은 쿠킹한 컬렉션을 `FlattenParameterCollection`으로 펼친 것이다. World 값은 `parameterCollectionUpdates`로 바로 보낸다. 컴포넌트에서 packet까지는 9.8절과 9.9절의 시험이 본다.

| 부분 | 읽는 곳 | 경로 |
|---|---|---|
| 메시(보통, 묶음, 스플라인, 스킨), Polyte, 지형 | 픽셀과 정점 셰이더, 그림자 깊이 | 둘 다(Polyte는 Deferred) |
| 이종 볼륨, 안개, 구름 | 볼륨 compute와 픽셀 셰이더 | 둘 다(이종 볼륨은 Deferred). 구름은 원근 view만 |
| 광선 | 광선이 맞은 재질의 확산색과 정점 변위 | Deferred, 광선을 쏘는 장치 |
| 광원 함수, 후처리 | 광원 함수 atlas, 후처리 pass | 둘 다 |

- 표면과 광선의 프레임: (1)(2) 기본값, (3) World가 높이를 바꿈, (4) World가 색을 바꿈, (5) 색을 기준의 값으로 되돌림. (4)만 기준과 다르다. 기본값과 World 값이 모두 상수와 같은지 이렇게 본다.
- 나머지 부분의 기본값은 기준과 다르다. World가 (1)부터 기준의 값을 보내고 (4)에 바꾼다. 광원 함수와 후처리는 (5)에 되돌린다. 안개와 볼륨과 구름은 앞 프레임의 이력을 섞으므로 되돌리지 않고 (5)에서 다른지만 본다.
- 컬렉션이 민 정점은 velocity를 쓰지 않는다(이전 위치도 지금 값으로 구한다). 변환을 옮긴 기준과 다르므로 견주지 않고, 메시와 Polyte에서 움직인 화소가 없는지 본다.
- 그림자 atlas는 모든 프레임에서 기준과 같다. 그림자 캐시가 낡은 모양을 남기지 않는지 이것으로 본다. 다시 그린 그림자 view의 수를 적어 프레임마다 값을 바꾸는 비용을 본다.
- UI 머티리얼의 칸은 World 값이 UI에 닿는 PCV2b3과 함께 더한다. 그 앞의 UI는 기본값만 읽고, 그것은 `UiMaterialTable` 시험과 미리보기가 본다.

### 9.10 UI 머티리얼이 읽는 컬렉션(PCV2b)

상태: 설계(개정 234, UI 담당의 검토 반영). b1은 바로 구현한다. b2는 여섯째 묶음이 트렁크에 든 뒤(그 묶음이 `Element`를 고친다) 시작하고, 렌더러 쪽은 시작 전에 렌더 담당과 맞춘다.

**UE 5.8.4에서 확인한 것.**

- Slate의 그리기 요소는 만들 때의 장면 번호(`GetCurrentSceneIndex`)를 갖고, 묶음의 키에도 들어간다(`FSlateRenderBatch`의 `SceneIndex`). 장면이 다르면 한 묶음이 되지 않는다.
- 장면은 범위로 정한다. `FSceneViewport`, `SRetainerWidget`, 위젯 디자이너가 자기 World의 장면을 `RegisterCurrentScene`으로 걸고 범위가 끝나면 앞 값으로 돌린다. 캐시한 위젯은 그릴 때의 번호(`IncomingSceneIndex`)를 기억했다가 다시 그릴 때 건다.
- 컬렉션은 그 장면의 버퍼를 읽고, 장면이 없거나 장면에 없으면 컬렉션의 기본값 버퍼를 읽는다(`FMaterialShader::GetParameterCollectionBuffer`).

**누가 무엇을 갖는가.** 9.9절과 같이 나눈다. 기본값은 UI 머티리얼이, World 값은 값 범위가 갖는다.

| 이름 | 모듈 | 내용 |
|---|---|---|
| `UiMaterialDesc::parameterCollections` | UiCore | 기본값. 9.9절의 `MaterialCollectionValues`를 그대로 빌린다(UiCore는 전방 선언만 하고, UiRender는 MaterialSchema를 거쳐 정의를 안다). `RenderMaterialDesc`처럼 `parameterCollectionCount`와 함께 둔다 |
| `UiValueScopeId` | UiCore | 값을 읽을 범위. 렌더러가 발급하는 slot과 세대이고, 기본값 없음은 "머티리얼의 기본값만" |
| `UiRenderer::CreateValueScope`, `UpdateValueScope(scope, Span<const MaterialCollectionValues>)`, `ReleaseValueScope` | UiCore, UiRender | World 하나에 범위 하나. 갱신은 `UpdateMaterial`과 같이 다음 프레임 기록 앞에 마지막 값만 보낸다 |

**범위를 거는 곳.** `Element`의 상속 그리기 상태다(픽셀 맞춤 `pixelSnap`과 같은 길). 게임 viewport 위젯, 월드 위젯의 뿌리, 위젯 디자이너가 자기 World의 범위를 속성으로 정한다. 그리기 목록의 스택만으로는 안 된다. 바뀐 요소만 다시 기록하는 `CacheRoot::Refresh`와 창 끝에서 그리는 `PaintDeferredEntry`는 조상의 그리기를 거치지 않아 범위를 잃는다.

- 속성의 값은 셋이다: 물려받음(기본), 범위 없음(머티리얼의 기본값), 범위 하나. 범위 안에 놓인 미리보기가 기본값으로 돌아갈 수 있어야 하므로 앞의 둘은 다른 값이다.
- 속성이 바뀌면 `SetPixelSnapping`처럼 그리기 계획을 무효로 해 모두 다시 기록한다.
- 상자와 그리기 명령이 `UiValueScopeId`를 갖는다. 묶음은 범위가 같은 머티리얼 명령끼리만 합친다. 머티리얼이 없는 상자의 범위는 비워 두어, 범위 때문에 이미지와 글자의 묶음이 나뉘지 않게 한다.
- 상속 상태를 저장하고 되돌리고 견주는 곳을 모두 고친다: `Element`의 상속 상태와 지연 그리기, `CacheRoot`의 항목·가지 재사용·뿌리 인자·"정점만 갱신" 판정, `DrawBatch::Build`, `PaintList::Clear`, 그리고 따로 기록하는 `SurfaceContentCapture`의 상태와 키(`OffscreenLayer`, `ShadowBox`).
- 팝업과 툴팁은 여는 요소의 하위 트리 밖에 붙으므로, 연 요소가 물려받은 범위를 붙일 때 그 뿌리에 정한다. UE가 이 경우에 어느 장면을 쓰는지는 b2를 시작할 때 확인한다.
- 해제한 범위의 번호로 그리는 명령은 기본값을 읽는다(UE는 이때 모든 위젯을 무효로 한다). 세대가 있어 새 World의 값을 잘못 읽지 않는다.

**보내기.** World마다 범위를 하나 만들고 프레임마다 `ParameterCollectionSubsystem::ForEachConstants`로 판 번호나 서명이 바뀐 컬렉션만 보내는 일은 UiWorld가 한다. 장면 packet으로 보낸 값과 같은 프레임의 값이다. 범위는 World가 사라질 때 해제한다.

**다시 그리기.** 창은 그리기 목록이 바뀐 프레임만 제출한다. 그래서 값이 바뀐 범위를 쓰는 머티리얼 명령이 있는 창과 보관 표면은 목록이 같아도 다시 제출한다. 그 머티리얼이 바뀐 컬렉션을 실제로 읽을 때만이다(`MaterialContentRevision`에 범위를 함께 묻는 판을 더한다).

- `DrawsChangedContent`는 전체 revision이 그대로면 명령을 보지 않는다. 그래서 범위의 값이 바뀌면 전체 revision(`TextureContentRevision`)도 올린다.
- revision은 `UpdateValueScope`를 부른 때 올린다. GPU로 보낼 때 올리면 제출할 것이 없는 프레임에는 올라가지 않는다. 값이 그대로면 올리지 않는다.
- `ReleaseValueScope`도 올린다. 그러지 않으면 사라진 World의 값이 화면에 남는다.

**판정과 그리기.** 표(`UiMaterialTable`)의 판정은 9.9절과 같다. artifact가 읽는 칸이 없거나 비었거나 서명이 다르면 `Collections`다. 그릴 때 범위에 키가 같은 값이 있으면 그 버퍼를, 아니면 머티리얼의 기본값 버퍼를 묶는다. 범위의 버퍼는 값이 바뀐 때만 새로 만들고 옛것은 프레임이 끝난 뒤 놓는다. 셰이더가 읽는 칸에 버퍼가 없으면 그리지 않고 색으로 대신한다(지금의 `Tint`).

**노드 미리보기와 평면 미리보기.** 범위를 걸지 않으므로 기본값으로 그려진다(UE도 미리보기 World에 값을 쓰지 않는 한 같다). 노드 그림의 값은 번역이 모은 참조(`MaterialCookSources::CollectionValues`)에서, 평면 그림의 값은 머티리얼 캐시에서 온다. 컬렉션을 고치면 기존의 참조 변경 경로로 미리보기를 다시 만든다. 노드 그림은 컬렉션 때문에 막히지 않는다. 평면 그림은 컬렉션이 없거나 쿠킹한 뒤 배치가 바뀐 때만 까닭을 보인다.

**머티리얼 값 읽기.** `RequestMaterialValues`(픽셀을 읽어 오는 도구)는 범위를 인자로 받지 않고 기본값을 읽는다.

**시험.**

- 명령: 같은 범위는 합쳐짐, 다른 범위는 나뉨, 머티리얼이 없는 명령은 범위가 달라도 합쳐짐, 정점 수가 같고 범위만 바뀌면 명령도 새로 만듦.
- 상속: 물려받음과 범위 없음의 구분, 범위 안의 요소 하나만 다시 그림, 지연 그리기, `CachePanel` 가지를 다시 쓰는 중에 조상의 범위가 바뀜, `OffscreenLayer`와 `ShadowBox` 안의 머티리얼, 팝업과 툴팁.
- 표: 칸 없음, 비어 있음, 다른 서명, 맞는 서명, desc가 사라진 뒤의 기본값.
- 범위: 값 교체, 같은 값은 다시 만들지 않음, 해제한 범위는 기본값, 두 World의 값이 섞이지 않음, 할당 실패 뒤 옛 값 유지.
- 다시 그리기: 읽는 컬렉션이 바뀐 창만 다시 제출(텍스처가 바뀌지 않은 프레임), 읽지 않는 컬렉션은 제출하지 않음, 범위를 해제한 뒤 다시 제출.
- 보내기: 첫 `Ready`, 바뀐 것만, World가 사라지면 해제.
- 그리기: Sandbox 장면 `PC`(9.9절)에 UI 머티리얼 칸을 더한다(b3과 함께).

**나누는 순서.** PCV2b1 desc와 표의 기본값, 미리보기 → PCV2b2 범위와 명령 묶기 → PCV2b3 World 값 보내기와 다시 그리기. b1만으로 컬렉션을 읽는 UI 머티리얼이 기본값으로 보인다.
