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
| 가상 텍스처·텍스처 컬렉션·커브 atlas | 해당 에셋 참조 | 없음 | TODO — 노드 서술과 속성은 MS1b, lowering은 선행(19.4.1절 `MPQ-RuntimeVirtualTexture`·`MPQ-TextureCollection`) 뒤. 커브 atlas는 MS2c5(6.10절)에서 구현 — 행 번호 scalar 파라미터 |
| font | — | — | TODO(`MPQ-Font`, 19.4.1절). 파라미터 노드 `FontSampleParameter`, 값은 (미리 구운 Font, 페이지). 함께 들일 비파라미터 노드 `FontSample`·`FontSignedDistance`, 단계 FT7 — [글꼴 설계](../Font/07-Consumers.ko.md) 7.4절 |
| 지형 layer weight | (layer 이름, weightmap 번호) | static 변형 | 받은 요청(접수 전) — 지형 TNR4, 아래 |

- **받은 요청 TNR4 정적 파라미터(접수 전).** [지형](../Terrain/10-StagesRequests.ko.md) 10.3절이 보낸 요청을 보낸 쪽이 적어 둔 것이다(2026-12-17, 설계 [지형 3.4절](../Terrain/03-Rendering.ko.md)). 지형 조합 instance가 칠 layer마다 (layer 이름, weightmap 번호)를 static 값으로 갖는다(UE `FStaticTerrainLayerWeightParameter{LayerName, WeightmapIndex}` — `RE/Public/StaticParameterSet.h:238`, 9.1절 static 행). `Terrain.LayerBlend`·`LayerSample`·`LayerWeight`·`LayerSwitch` 노드가 이 값으로 weightmap 채널을 고르거나 layer 없음을 정적으로 해석한다. 값 칸·override 규칙·번역 키 자리는 머티리얼 세션이 접수할 때 정한다(개정 번호도 그때). 쓰는 단계: 지형 TN5.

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
- **렌더 상태** `MaterialRenderState`: artifact traits를 `ReadMaterialShaderTraitsFixed`(할당 없음)로 읽은 domain·blendMode·twoSided·shadingModels·usesOpacityMask·usesWpo·usesPdo·castsShadow·engineDefaultMaterial과 `floatVectors`·텍스처 slot 수다. `MakeMaterialRenderState(artifact, out)` — traits 손상은 CorruptData. 마스크 기준값은 생성 원문 정의(`MATERIAL_OPACITY_MASK_CLIP`)라 상태에 없다.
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
- **월드 메시 컴포넌트의 동적 인스턴스(개정 178).** UE `UPrimitiveComponent::CreateDynamicMaterialInstance`와 `UMaterialInstanceDynamic::SetScalarParameterValue`에 대응한다. 값은 저장하지 않는다(실행 중에만 있다).
  - **게임 쪽.** `MeshComponent::CreateDynamicMaterialInstance(slot)`이 그 메시 슬롯에 `DynamicMaterialValues`(이름 → scalar·vector 목록과 version)를 만든다. `SetMaterialScalar(slot, name, value)`와 `SetMaterialVector(slot, name, value)`가 값을 적고, 값이 실제로 바뀌면 version을 올린다. 머티리얼이 아직 로드되지 않았어도 부를 수 있다: UE MID처럼 값을 이름으로 쥐고 있다가 준비되면 적용한다. 없는 이름은 처음 적용할 때 Warning을 한 번 낸다(UE는 조용히 무시한다). 슬롯의 머티리얼을 바꾸면(`SetMaterial`) 값은 남고 새 머티리얼에 다시 적용한다.
  - **장면 쪽.** 프리미티브가 준비될 때 동적 슬롯을 쓰는 section은 부모 에셋의 공유 id 대신 `RenderSceneConnection::UseDynamicMaterial(부모)`이 주는 자기 렌더 머티리얼 id를 쓴다. 같은 컴포넌트의 같은 슬롯을 쓰는 section은 id 하나를 나눈다. 연결은 부모의 사용자를 하나 잡고(셰이더 산출물·텍스처·profile·SVT를 부모가 살린다) `DynamicMaterialInstance`를 부모 표로 만든다. 부모가 렌더러에 간 packet 또는 그 뒤 packet에 추가를 싣는다.
  - **갱신.** `BuildFrame`이 version이 바뀐 인스턴스만 `SceneChangeList::materialUpdates`에 싣는다. 텍스처·profile·SVT는 부모 것을 그대로 싣는다. 받아들여지지 않은 packet의 값은 다음 packet에 다시 싣는다.
  - **수명.** 렌더러가 파라미터 표를 빌리므로 보낸 표는 제자리에서 고치지 않는다. 인스턴스마다 표를 돌려 쓰고, 새 표를 실은 packet이 받아들여진 뒤 lane 마커가 도달하면 옛 표를 다시 쓴다. 인스턴스를 놓으면 렌더러 제거를 싣고 마커가 도달한 뒤 표와 부모 사용자를 놓는다.
  - **부모의 새 판.** 부모를 다시 저장하거나 그 텍스처·SVT가 새 판이 되면 부모의 교체와 같은 packet에서 인스턴스도 같은 id로 교체한다(`materialReplaces`, 부모 다음). 파라미터 모양이 달라질 수 있으므로 새 부모 표에 `DynamicMaterialValues`를 다시 적용한 뒤에 싣는다. 교체를 기다리는 인스턴스가 있으면 옛 판의 자원을 놓지 않는다: 렌더러가 아직 옛 산출물로 그린다. 부모가 교체를 기다리는 동안에는 인스턴스의 추가·갱신도 싣지 않는다.
  - 텍스처 파라미터를 바꾸는 API는 쓰는 곳이 생길 때 더한다(연결이 텍스처 사용자를 잡아야 한다).
- **텍스처 값.** 텍스처 override는 텍스처 에셋의 논리 handle이다. 실제 장치 자원은 그래프 구성 때 TextureStreaming의 바인딩 snapshot으로 해석한다(TextureStreaming 결정 "교체 게시": descriptor를 제자리에서 덮지 않는다). 그래서 스트리밍이 mip을 바꿔도 머티리얼 상수 블록을 다시 만들지 않는다. UE도 간접 참조를 묶어 같은 효과를 낸다(`RE/Private/Materials/MaterialUniformExpressions.cpp:1712–1729`).
- **layout이 바뀔 때(hot reload).** 새 layout의 slot을 `ParameterKey`로 찾아 이전 값을 옮긴다. 없어진 키의 override는 에셋에는 남기고(복원 가능) 진단으로 표시한다. 타입이 바뀐 키는 기본값으로 두고 진단한다.

### 9.7 파라미터 컬렉션

- **에셋.** scalar·vector 파라미터 목록(`ParameterId`·이름·기본값). layout = scalar를 4개씩 묶은 `float4` + vector `float4` 배열이다(UE와 같은 배치, `RE/Private/Materials/ParameterCollection.cpp:720–731`).
- **펼치기(Ignis IGD54, 2026-12-22).** base 상속을 펼친 layout과 기본값(가까운 base override가 이김 — UE `GetParameterData`)은 Material 모듈 `FlattenParameterCollection`(`Material/ParameterCollectionFlatten.h`) 하나가 계산한다. 쿠킹의 layout, 조명 굽기의 값, 런타임 컬렉션 버퍼가 함께 쓴다. 항목 형 `MaterialCollectionEntry`는 MaterialSchema에 있다(MaterialCompiler에서 옮김).
- **머티리얼당 개수.** 처음에는 2개다. UE 값과 같다(`RE/Public/ParameterCollection.h:13–18`). pass 셰이더 하나의 상수 버퍼는 공유 slot 5 + 정적 조명 1 + 머티리얼 블록 1 + 컬렉션 2 + pass 1 = 최대 10으로 형식 정의 상한 12–14 안이다(RenderBase 9.5절, 개정 5). 늘리려면 이 예산을 다시 본다.
- **크기 상한(개정 5).** GLES는 상수 버퍼·루트 상수가 모두 uniform `vec4` 배열이라 단계의 합(렌더러 공유 slot·정적 조명·머티리얼 블록·컬렉션·pass 상수·루트 상수)이 PS 에뮬레이션 `vec4` 224 안이어야 하고, 셰이더 워커가 job 형식 상한으로 그 합을 검사한다(셰이더 시스템 7.2절 4항, RenderBase 9.5절). 그래서 컬렉션 하나의 `float4` 상한 = (224 − 렌더러 쪽 합 − 루트 상수 8 − 머티리얼 블록 상한) ÷ 2로 정한다. 렌더러 쪽 합이 구조체 확정(Renderer RS0) 뒤 정해지므로 값도 그때 정하고, 렌더러 추정(약 100, Renderer 15.2절)으로는 컬렉션당 약 50이다. 넘으면 컬렉션 에셋 저장·쿠킹 오류다(UE는 경고만 낸다).
- **바인딩.** 컬렉션은 공유 상수 slot(RenderBase 9.5절)이다. slot 등록은 정적 표가 아니라 컬렉션 에셋 identity로 하는 동적 등록이다(16절 MRB4). 생성 원문은 `cbuffer MaterialCollection<k>`로 내고, layout 서명은 컬렉션 layout의 SHA-256이다.
- **값.** World마다 `ParameterCollectionState`가 있고 게임 lane이 값을 바꾼다. 바뀐 값은 프레임 packet으로 넘어가고 렌더 lane이 컬렉션 상수 블록을 갱신한다.
- **키.** 컬렉션 **layout**(파라미터 목록·순서)이 번역 키에 들어간다. 기본값·실행 중 값은 들어가지 않는다. UE는 컬렉션 StateId를 셰이더 맵 키에 넣는다(`RE/Public/MaterialShared.h:1351–1354`).
