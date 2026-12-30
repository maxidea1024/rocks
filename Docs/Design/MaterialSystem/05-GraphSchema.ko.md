# 머티리얼 시스템(MaterialSystem) 설계

## 5. 그래프 스키마

### 5.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 노드 | `UMaterialExpression` 파생 UCLASS 하나가 노드 하나. 기본 번역기는 노드의 `Compile`이 코드 조각을 낸다. IR 번역기는 `Build(MIR::FEmitter&)`를 쓴다(구현 237개) | `RE/Public/Materials/MaterialExpression.h:284`, `RE/Private/Materials/MaterialExpressionsToMIR.cpp:330–333` |
| 출력 속성 | `EMaterialProperty`: Emissive·Opacity·OpacityMask·BaseColor·Metallic·Specular·Roughness·Anisotropy·Normal·Tangent·WPO·Subsurface·AO·Refraction·CustomizedUVs0–7·PixelDepthOffset·ShadingModel·FrontMaterial(Substrate)·SurfaceThickness·Displacement·MaterialAttributes·CustomOutput. WorldDisplacement·TessellationMultiplier는 `_DEPRECATED` | `RE/Public/SceneTypes.h:149–190` |
| 함수 입력 타입 | Scalar부터 Substrate까지 13종 | `RE/Public/Materials/MaterialExpressionFunctionInput.h:18–35` |
| attribute 집합 | `FMaterialAttributeDefinitionMap`이 속성 Guid·기본값·타입·빈도를 정의하고 custom attribute를 등록받는다 | `RE/Public/Materials/MaterialAttributeDefinitionMap.h:83–160` |
| static 분기 노드 | Quality·ShadingPath·FeatureLevel·ShaderStage Switch | `RE/Public/Materials/MaterialExpressionQualitySwitch.h:14`, `…ShadingPathSwitch.h:17, 28`, `…FeatureLevelSwitch.h:17`, `…ShaderStageSwitch.h:14` |
| 임의 HLSL 노드 | `Code`·`Inputs`·`AdditionalOutputs`·`AdditionalDefines`·`IncludeFilePaths` | `RE/Public/Materials/MaterialExpressionCustom.h:74–104` |
| IR 전용 노드 | `meta=(NewMaterialTranslator)` 노드는 기본 번역기에서 "Unsupported expression" | `RE/Private/Materials/MaterialExpressions.cpp:855–861` |
| exec wire | 5.8 deprecated | `RE/Public/Materials/Material.h:1068–1070` |

### 5.2 노드·핀·간선

형식은 [노드 그래프](../NodeGraph/06-DataModel.ko.md) 6절(문서·노드·간선·정규 순서·불변식 GI1–GI10)을 따른다. 이 절은 머티리얼 쪽 규칙만 적는다.

- **그래프** = NodeGraph `GraphDocument`(도메인 `Material`). 출력 노드(`Material.Output`)는 하나다. schema의 `CreateDefaultNodes`가 만들고 문서당 하나 capability로 지킨다. 함수 그래프는 입력·출력 노드를 여럿 가진다.
- **노드** = `{ NodeId, NodeTypeId, schemaVersion, properties(PropertyRecord) }`. 속성은 리플렉션 Record 바이트다(노드 그래프 GD23). 핀은 인스턴스로 저장하지 않는다. 저장하는 것은 입력 기본값 override와 고아 핀뿐이다(노드 그래프 GD3). 핀은 노드 타입 descriptor가 정한다. 개수가 바뀌는 핀(임의 HLSL 노드의 입력, 함수 호출 노드의 입출력)은 노드 속성에서 핀 목록을 만드는 descriptor 함수가 정한다.
- **핀** = `{ PinKey, 방향, 타입 제약, 기본값(입력 핀), 단계 제약, 필수 여부 }`. `PinKey`는 노드 타입 descriptor가 선언한 안정 키다(계획 14.6절 PinId). 표시 이름·배열 순번과 독립이라 핀 이름을 바꿔도 키는 그대로다. 핀을 없애거나 합치면 노드 migration이 옛 키를 새 키로 옮긴다.
- **간선** = `(출력 NodeId, 출력 PinKey) → (입력 NodeId, 입력 PinKey)`. 입력 핀은 간선 하나, 출력 핀은 여럿을 가진다.
- **재경유(reroute)**는 의미 비교 때 접히는 공통 노드 `Reroute`다(노드 그래프 6.1절). IR을 만들 때와 semantic hash를 계산할 때 재경유를 빼고 간선을 이어 붙인다. 그래서 재경유를 더하거나 옮겨도 compile이 일어나지 않는다. **주석**은 노드가 아니라 배치 데이터(`GraphDocumentLayout`의 주석 상자)다.
- 노드 타입 descriptor(계획 14.6절 `MaterialNodeDescriptor`)는 NodeGraph `NodeTypeDescriptor`에 머티리얼 확장(단계·capability)을 더한 것이다. MaterialSchema에 데이터로 두고, lowering 함수(노드 → IR)는 MaterialCompiler에 둔다. plugin은 둘을 같은 module lease로 등록한다(계획 14.6절 `RegisterMaterialNode`).

### 5.3 타입 체계

| 타입 | 값 | 비고 |
|---|---|---|
| `Float1`–`Float4` | 32-bit float 벡터 | half는 없다(셰이더 시스템 7.2절 5항이 막는다) |
| `Int1`–`Int4`, `UInt1`–`UInt4` | 32-bit 정수 벡터 | 상수 블록에서는 float와 다른 16 byte slot에 둔다(7.2절 5항) |
| `Bool` | 실행 중 bool | 상수 블록에는 uint 비트로 담는다(UE도 32비트 단위 비트 패킹, `RE/Private/Materials/HLSLMaterialTranslator.cpp:3792–3822`) |
| `Float3x3`, `Float4x4` | 행렬 | 상수 블록에는 `Float4x4`만 둔다(7.2절 5항). `Float3x3`는 IR 안에서만 쓴다 |
| `Double1`–`Double4` | 큰 좌표 값(LWC, 셰이더 안에서는 타일 + 오프셋 `Float` 벡터 둘) | 절대 world 위치(`Double3`, cm)·`ConstantDouble`(`Double1`)·`DoubleVectorParameter`(`Double4`). UE `MCT_LWCScalar`–`MCT_LWCVector4`와 같다(`HLSLMaterialTranslator.cpp:511, 2539`). uniform 값은 double의 high·low 두 slot이다(`MaterialUniformExpressions.cpp:1344–1365`). Float로의 의도된 변환은 명시 노드(`TruncateWorldPosition`)나 translated world 변환이다. 그 밖에 Double을 받지 않는 연산·타입이 정해진 입력에 들어가면 번역이 Float로 낮춘다(UE LWC demote — 6.8절 "입력 값과 변환"). 셰이더 안 기본 위치는 카메라 상대 world(translated world)이고, 절대 위치가 필요한 노드만 이 타입을 쓴다. 표현은 Renderer 스펙의 view 상수(16절 MRD6)를 따른다. UE는 LWC 타입을 쓰고 기본으로 켠다(`RE/Private/Materials/HLSLMaterialTranslator.cpp:150–178` `r.MaterialEditor.LWCEnabled`) |
| `Texture2D`·`Texture2DArray`·`TextureCube`·`TextureCubeArray`·`Texture3D` | 텍스처 자원 | `TextureAny`는 이 다섯을 받는 입력 전용 타입(UE `MCT_Texture`) |
| `SparseVolumeTexture` | sparse volume texture | page table·tile·상수를 묶은 자원이다(6.14절). SVT 노드만 표본한다. 같은 타입끼리만 잇는다 |
| `TextureExternal`·`TextureVirtual`·`TextureCollection`·`TextureMeshPaint`·`TextureMaterialCache` | 자원 종류가 아직 없는 텍스처 | 선언만 한다(19.4.1절 `MPQ-ExternalTexture`·`MPQ-VirtualTexture`·`MPQ-TextureCollection`). UE `MaterialValueType.h:38–40, 67–69`. 같은 타입끼리만 잇는다 |
| `StaticBool`·`StaticInt`·`StaticEnum` | 번역 때 정해지는 값 | static switch·component mask·preset 선택 |
| `Surface` | BSDF 트리(10절) | 출력 노드의 표면 입력 |
| `MaterialAttributes` | 속성 집합(표면 입력 + 등록된 custom attribute) | 레이어·혼합 함수의 입출력 |
| `ShadingModel` | shading model 번호 | UE `MCT_ShadingModel`. `ShadingModel` 노드 출력과 속성 집합의 shading model 칸 |
| `Numeric` | 폭이 정해지지 않은 수 | UE `MCT_Float`(폭 미정 float). 입력은 수 군을 받고, 출력 폭은 번역이 입력 폭으로 정한다 |
| `Any` | 무엇이든 통과 | UE `MCT_Unknown`. static switch·reroute·조건 스위치의 값 입출력이다. 연결 때 막지 않고 번역이 연결된 값의 타입으로 정한다(UE `GetRealInputValueType`과 같다). 노드 정의 코드 규칙은 19.13.3절 |

**암묵 변환.**
- scalar → 벡터 복제는 허용한다.
- 벡터 → 짧은 벡터(앞 성분 사용)는 허용하고 그래프 진단에 정보 수준으로 남긴다. 텍스처 RGBA → 색 RGB 같은 연결이 흔하기 때문이다.
- 짧은 벡터 → 긴 벡터는 오류다. 명시 Append 노드를 쓴다.
- 정수 → float는 허용하고, float → 정수는 오류다(명시 변환 노드).
- `StaticBool` → `Bool`은 허용하고, 반대는 오류다.

**핀 사용자 값.** 연결 없는 입력 핀에 사용자가 넣은 값은 NodeGraph `PinValueEntry`의 Record이고 struct는 `MaterialPinValue { x, y, z, w : float; componentCount : uint8 }`이다(MaterialSchema). componentCount는 1–4이고, 타입이 정해진 핀이면 그 폭 이하다. 정수·Bool 핀의 값도 float로 담고 번역이 핀 타입으로 바꾼다(UE도 입력 덮기 상수는 float다). 번역 규칙은 6.8절이다.

### 5.4 검증 규칙

검증은 MaterialCompiler가 한다. 진단은 `(AssetId, NodeId, PinKey, 코드, 메시지)`다(계획 MT02 "원인 node/pin 위치 일치"). 화면은 이 진단을 그대로 표시한다.

| ID | 규칙 | 시점 |
|---|---|---|
| V1 | 핀 타입 제약과 암묵 변환(5.3절). 연결 때는 타입 군만 보고(수 군·같은 자원 타입·TextureAny), 폭·변환은 번역이 본다(UE `CanConnectMaterialValueTypes`와 같다) | 연결(군)·번역(폭) |
| V2 | 데이터 흐름 순환 금지(재경유 포함) | 연결·번역 |
| V3 | 함수 호출 순환·인스턴스 부모 사슬 순환 금지 | 번역(Build 의존 SCC) |
| V4 | 단계 규칙. 픽셀 전용 노드(화면 좌표·미분·scene texture)를 정점 출력에 쓰면 오류다. 정점에서 암묵 mip 텍스처 샘플도 오류다(명시 mip 필요) | 번역(IR 분석, 6.4절) |
| V5 | 영역·블렌드 모드·shading model이 쓰지 않는 결과 노드 핀 연결(예: Opaque의 Opacity, Surface 연결 때의 BaseColor). 판정은 `IsMaterialOutputPinActive`·`IsMaterialOutputPinVisible` 하나다(5.6.1절 — 개정 146) | 번역. 연결은 경고로 남기고 IR에서 버린다 |
| V6 | 렌더 경로·pass·형식이 제공하지 않는 입력·기능 사용(예: Forward+에서 GBuffer 읽기, 불투명에서 scene color 읽기, GLES Deferred에서 GBufferD가 필요한 shading model) | 번역(capability 검사, 계획 14.7절, Renderer 14.2·14.6절) |
| V7 | static 입력에 비static 값 연결 | 번역 |
| V8 | 파라미터 이름 충돌(같은 scope에서 같은 이름·다른 파라미터 종류 — 종류는 노드 정의 파라미터 값 hook의 `MaterialParameterType`(UE `EMaterialParameterType`)이라 TextureObjectParameter와 TextureSampleParameter2D, ScalarParameter와 CurveAtlasRowParameter는 같은 종류다. 파라미터 표지 노드는 모두 hook을 가진다(카탈로그 등록 검사). 속성이 손상된 노드는 비교하지 않고 그 lowering이 진단한다 — 개정 58, 교환 UXR16) | 번역 |
| V9 | 텍스처·샘플러 수, 보간 벡터 수, 상수 블록 크기, 컬렉션 수의 형식·pass 예산 초과(7.4절 4항·13절, (pass, 퍼뮤테이션, 형식)별 텍스처 예산은 Renderer 7.4절) | 번역(프로필 형식마다 진단)·job(형식별 상한, 넘는 형식만 쿠킹 오류) |
| V10 | 텍스처 샘플 종류와 텍스처 설정 불일치(예: sRGB 텍스처를 `Normal`로 샘플) | 번역. 텍스처 메타데이터는 진단용으로만 읽고 키에 넣지 않는다 |
| V11 | NaN·Inf 상수 금지 | 연결·번역 |
| V12 | 등록되지 않은 노드 타입이 출력에 닿음(아래 "자리 노드 도달 판정") | 번역(에디터는 열 수 있고, 쿠킹은 실패) |
| V13 | 임의 HLSL 노드 규칙(7.5절) | 번역·job |
| V14 | 레이어 스택: 레이어 함수는 `MaterialAttributes` 출력 하나, 혼합 함수는 두 입력과 알파, 레이어 수 상한(MAT3 착수 때 정함) | 번역 |
| V15 | Render Path Switch가 `WorldPositionOffset`·`OpacityMask`·`PixelDepthOffset`에 닿으면 오류다. 공통 depth pass(Default 입력)와 경로 전용 base pass(경로 입력)의 깊이가 달라져 base pass 깊이 `Equal`이 깨지기 때문이다(Renderer 14.3절 "깊이 일치") | 번역(IR 분석) |

**자리 노드 도달 판정(개정 65 — Unreal 교환 UXR14).** (a) 자리 노드는 NodeGraph GD14의 미등록 종류 노드다 — 핀 목록이 없어 간선 끝의 핀 키를 검사하지 않으므로, 교환은 UE 클래스 이름 같은 미등록 종류와 내보낸 입출력 이름을 핀 키로 써서 간선을 그대로 잇는다(따로 만드는 API가 없다). (b) `FindReachingUnknownNodes(allocator, input, targets, out)`(MaterialCompiler `MaterialReachQuery.h`)가 번역 대상(엔진 컴파일 프로필의 형식·품질 — MaterialCook `MakeMaterialCookTarget`)마다 번역해 정적 해석·DCE 뒤 결과에 닿는 자리 노드를 `MaterialReachedNode`(asset, graph, node — 펼친 함수·MaterialSample 안이면 그 원본 문서 위치)로 (asset, graph, node) 순 중복 없이 준다(번역 결과 `reachedUnknownNodes`). 대상이 가르는 스위치(FeatureLevel·Quality·ShadingPath·형식 사실)는 대상으로, pass가 가르는 스위치(ShadowPass 등)는 번역이 남기는 조건 분기로 함께 본다. (c) 판정 번역(`MaterialTranslationInput::allStaticBranches`)은 static 선택에서 고른 값을 그대로 내고 고르지 않은 쪽을 그 값에 묶는다 — StaticSwitch·StaticSwitchParameter의 다른 가지, StaticSwitch `Value` 입력의 원본 값(static이 아니어도 진단하지 않는다). `CheckPending`은 고른 값에 닿으면 묶인 값도 조건부로 따라가고, 고른 값이 비면 묶인 값을 뿌리로 삼는다 — 값 타입을 맞추지 않으므로 폭·텍스처·속성·Surface 값의 가지도 놓치지 않는다. 숨긴 레이어(`visible` 거짓)도 번역한다. 인스턴스가 static 값·레이어 표시를 바꾼 변형을 포함한다(교환 8.7절 10번). 위쪽 근사다: 판정 번역은 static 값으로 아래쪽을 접지 않으므로 실제 변형에서는 닿지 않는 노드도 닿음으로 볼 수 있다. static bool이 static 스위치 밖(DynamicBranch 조건 등)으로 가는 경우의 접기는 보통 번역과 같다. 이 번역의 IR은 셰이더로 쓰지 않는다. 시험 `MaterialReach_*`.

오류가 있는 그래프도 draft로 저장·재열기할 수 있다(계획 14.8절). 쿠킹은 오류가 하나라도 있으면 게시하지 않는다.

### 5.5 안정 id와 semantic hash

- `NodeId`: 노드를 만들 때 정하는 Guid다(NodeGraph `GraphIdSource`, 노드 그래프 8.5절). 복사·붙여넣기는 새 Guid를 받는다. 저장 순서와 무관하다.
- `ParameterId`: 파라미터 노드를 만들 때 정하는 Guid다. 이름을 바꿔도 유지된다. 에셋 복제는 새 Guid를 받는다.
- **semantic hash**: [노드 그래프](../NodeGraph/08-ChangesUndo.ko.md) 8.4절 의미 바이트를 SHA-256한 값이다. 머티리얼 schema의 `NormalizeSemanticNode`가 아래 규칙을 정한다.
  - 재경유를 먼저 접는다.
  - 노드를 `NodeId`로 정렬하고, 노드마다 (`NodeTypeId`, schemaVersion, 속성 Record 바이트, 입력 기본값 override, 활성 상태, 고아 핀)을 쓴다. 속성 Record 바이트는 리플렉션 binary codec 출력이다(기본값 포함, float는 bit 패턴).
  - 간선은 노드 그래프 6.3절 정규 순서(입력 NodeId, 입력 PinKey, 출력 NodeId, 출력 PinKey)로 쓴다.
  - 출력에 닿지 않는 노드도 넣는다. 닿지 않는 노드를 고쳐도 키가 바뀌지만 번역 결과는 같으므로, 셰이더 집합 id(8.6절)가 같아 셰이더는 다시 쌓이지 않는다.
  - 파라미터 노드의 기본값(scalar·vector·텍스처·dynamic bool)은 `NormalizeSemanticNode`가 걸러 넣지 않는다(4.5절). static 파라미터 기본값은 넣는다.
  - 배치 데이터(`GraphDocumentLayout`: 위치·크기·접힘·주석 상자·색)와 선택은 넣지 않는다. 그래서 노드를 옮겨도 compile이 일어나지 않는다(계획 14.6·14.8절, MT04).
  - hash는 migration을 거친 그래프로 계산한다. 쿠커는 저장 바이트를 읽은 뒤 같은 migration을 메모리에서 적용하고 계산하므로, 에디터에서 연 그래프와 쿠커의 번역 너겟 키가 같다(노드 그래프 8.4절).
- semantic hash는 에디터 상태 판정(현재 그래프와 마지막 성공 결과의 일치, 계획 14.8절)과 번역 너겟 키(12.2절)에 쓴다. 편집 충돌 검사는 문서 revision 하나로 하고, compile 필요 여부는 semantic hash로 판정한다(노드 그래프 GD8).

### 5.6 출력 노드(영역별 typed output)

| 영역 | 출력 핀 | 단계 | 비고 |
|---|---|---|---|
| Surface | UE 결과 노드와 같은 30핀(5.6.1절 — 고전 핀 BaseColor…Displacement, `Attributes`, 맨 끝 `Surface`(BSDF)), 추가 출력 노드 | 픽셀·정점 | 보이는 핀·활성 핀은 5.6.1절 함수(V5). `Surface`가 연결되지 않으면 고전 핀이 고전 preset이다. UE `EMaterialProperty` 대응은 19.8절 |
| DeferredDecal | `Surface`(쓰는 속성 부분집합), `Opacity` | 픽셀 | 쓰는 속성(색·노멀·거칠기·발광)은 Renderer 스펙의 decal 계약이 정한다(16절 MRD12) |
| LightFunction | `LightColor`(Float3) | 픽셀 | |
| PostProcess | `Color`(Float4), scene texture 입력 노드 | 픽셀 | 삽입 위치는 계획 26절의 HDR·tone-map 위치 |
| UserInterface | `Color`(Float3), `Opacity`, `OpacityMask` | 픽셀 | UiRender UI 머티리얼 pass 타입(정점 입력 축 없음 — UE `FSlateMaterialShaderVS·PS`, UiToolkit 41.4절) |
| Volume | `Surface`(`SurfaceVolumetricFogCloud`: `Albedo`·`Extinction`·`Emissive`·`AmbientOcclusion`), 고급 volume 출력 노드 | 픽셀 | 번역은 MS2d. 그리는 pass는 Renderer volumetric fog 단계(공급 `volume`, 19.3절) |

#### 5.6.1 결과 노드 핀(MS11 — 개정 146)

사용자 보고(2026-12-19, Strata 경유 — UE 결과 노드 스크린샷)로 결과 노드(`Material.Output`)를 UE 5.8과 같게 바꾼다: 고전 핀 전부와 `Surface`(UE FrontMaterial)를 함께 둔다. 결정 MD1(Substrate형 BSDF 그래프)은 그대로다. 결과 노드가 UE 숨은 변환의 입구를 갖는 것이다(17절 MD1 보완).

**UE 근거.**
- 핀 목록·순서·툴팁: `UMaterialGraph::RebuildGraphInternal`(UnrealEd `MaterialGraph.cpp:185–218`). Substrate 여부와 상관없이 같은 목록이고 FrontMaterial이 맨 끝이다.
- 보이는 핀: `FMaterialInputInfo::IsVisiblePin`(UnrealEd `MaterialGraph.h:50–125`). 흐린(비활성) 핀: `UMaterial::IsPropertyActiveInEditor` → `IsPropertyActive_Internal`(Engine `Material.cpp:7774–8080`). 표시 이름: `FMaterialAttributeDefinitionMap::GetAttributeOverrideForMaterial`(`MaterialAttributeDefinitionMap.cpp`). Refraction은 굴절 방식 꼬리를 붙인다(UnrealEd `MaterialGraphNode_Root.cpp:235–258`).
- Rocks는 UE의 "Substrate 켬 + 숨은 변환 켬"(새 프로젝트 기본, 10.2절)과 같다. 그래서 UE `bShowAsSubstrate`는 "Surface 핀 연결"과 같다.

**핀 표.** 순서는 UE와 같다. 새 키는 UE 속성 이름이다(19.5절). 이미 있던 키(`Surface`·`Attributes`·`CustomizedUv0`–`7`)는 저장된 연결을 위해 그대로 둔다. 기본값은 UE 속성 정의(`MaterialAttributeDefinitionMap.cpp:394–430`)다. "값 편집"은 연결이 없을 때 핀 옆에 값 상자를 두는지다. UE는 WPO·Anisotropy·PDO·Displacement의 상수 값을 쓰지 않는다(UE-219232 — `MaterialShared.cpp:635–638`, 연결만 컴파일). 그래서 그 핀은 값 상자를 감춘다(NodeGraph `HideValue`).

| 순서 | 키 | 형 | 기본값 | 값 편집 | UE 속성 |
|---|---|---|---|---|---|
| 1 | `BaseColor` | Float3 | (0, 0, 0) | 예 | `MP_BaseColor` |
| 2 | `Metallic` | Float1 | 0 | 예 | `MP_Metallic` |
| 3 | `Specular` | Float1 | 0.5 | 예 | `MP_Specular` |
| 4 | `Roughness` | Float1 | 0.5 | 예 | `MP_Roughness` |
| 5 | `Anisotropy` | Float1 | 0 | 아니오(UE-219232) | `MP_Anisotropy` |
| 6 | `EmissiveColor` | Float3 | (0, 0, 0) | 예 | `MP_EmissiveColor` |
| 7 | `Opacity` | Float1 | 1 | 예 | `MP_Opacity` |
| 8 | `OpacityMask` | Float1 | 1 | 예 | `MP_OpacityMask` |
| 9 | `Normal` | Float3 | (0, 0, 1) | 예 | `MP_Normal` |
| 10 | `Tangent` | Float3 | (1, 0, 0) | 예 | `MP_Tangent` |
| 11 | `WorldPositionOffset` | Float3 | (0, 0, 0) | 아니오(UE-219232) | `MP_WorldPositionOffset` |
| 12 | `SubsurfaceColor` | Float3 | (1, 1, 1) | 예 | `MP_SubsurfaceColor` |
| 13 | `CustomData0` | Float1 | 1 | 예 | `MP_CustomData0` |
| 14 | `CustomData1` | Float1 | 0.1 | 예 | `MP_CustomData1` |
| 15 | `AmbientOcclusion` | Float1 | 1 | 예 | `MP_AmbientOcclusion` |
| 16 | `Refraction` | Float3 | (1, 0, 0) | 예 | `MP_Refraction` |
| 17–24 | `CustomizedUv0`–`7` | Float2 | 없음(같은 UV 채널 — 6.9절) | 아니오(편차 — 아래) | `MP_CustomizedUVs0–7` |
| 25 | `PixelDepthOffset` | Float1 | 0 | 아니오(UE-219232) | `MP_PixelDepthOffset` |
| 26 | `ShadingModel` | ShadingModel | 없음(traits) | 아니오 | `MP_ShadingModel` |
| 27 | `SurfaceThickness` | Float1 | 0.01 | 예 | `MP_SurfaceThickness` |
| 28 | `Displacement` | Float1 | 0.5 | 아니오(UE-219232) | `MP_Displacement` |
| 29 | `Attributes` | MaterialAttributes | 없음 | 아니오 | `MP_MaterialAttributes` |
| 30 | `Surface` | Surface | 없음 | 아니오 | `MP_FrontMaterial` |

- 기본 표시 이름은 UE 표시 이름이다("Base Color", "Emissive Color", "Customized UV0", "Pixel Depth Offset", "Material Attributes" 등). `Surface`의 표시 이름은 Rocks 이름 "Surface"다(UE "Front Material" — 핀 형·표면 노드 어휘와 같다).
- 툴팁은 UE LOCTEXT 문구 그대로다. 다음만 고친다.
  - UE 제품 이름이 든 문구(19.5절 개정 145): Opacity "Controls the translucency of the Material. When the Surface input is connected, this input overrides alpha blending over the background when AlphaComposite blend mode is selected.", SurfaceThickness "Defines the surface's thickness when Thin Surface is enabled on the material."(UE는 노드 속성 IsThinSurface를 가리키고 뒤 문장 "Only available when Substrate is enabled for the project."가 붙는다. Rocks는 traits `thinSurface`("Thin Surface")이고 뒤 문장은 늘 참이라 뺀다).
  - Customized UV: UE 문구의 노드·속성 이름을 Rocks 이름으로 쓴다("Texture Coordinate" 노드, Panner·Rotator·Bump Offset의 `constCoordinate` 속성).
  - FrontMaterial "Specify the front facing material"은 그대로다. CustomData0·1은 표시 이름이 툴팁이다(UE와 같다).
- 핀 정의에는 툴팁 칸이 없다(NodeGraph 핀 서술). 툴팁은 아래 MaterialSchema 공개 테이블이 준다.
- **편차(Customized UV 값 상자).** UE는 Customized UV 핀에 값 상자를 두지만 컴파일은 연결만 본다(`Material.cpp:7253–7263` — 미연결이면 같은 채널 UV). 값 상자는 쓰이지 않는 값이라 Rocks는 감춘다.

**공개 API**(MaterialSchema `MaterialSchema/MaterialOutputPins.h`).
- `enum class MaterialOutputPin : uint8` — 위 표 순서(30개 값 — Customized UV 여덟 개 포함).
- `Span<const MaterialOutputPinInfo> MaterialOutputPins()` — 항목은 `pin`, `key`, 기본 표시 이름, `tooltip`(영어), `valueEditable`(위 "값 편집"). `const MaterialOutputPinInfo& MaterialOutputPinInfoOf(MaterialOutputPin)`, `Optional<MaterialOutputPin> FindMaterialOutputPin(StringView key)`.
- `struct MaterialOutputPinState { const MaterialTraitsDesc& traits; bool surfaceConnected; MaterialShadingModelSet shadingModels; }`.
  - `traits`는 덮어쓰기를 적용한 값이다(인스턴스는 부모 traits + 인스턴스 덮어쓰기 — 번역이 쓰는 것과 같다).
  - `MaterialShadingModelSet`은 `ShadingModelPreset` 값(0–11, `PreintegratedSkin` 포함) 비트 집합(`uint16 bits`, `Of`·`Add`·`Has`·`IsEmpty`·`IsLit`)이다(UE `FMaterialShadingModelField` — `IsLit`은 UE처럼 Unlit이 없을 때다). `FromMaterialExpression`은 집합 원소가 아니다. 비트 번호는 Renderer 14.2절 번호와 같아 번역 결과 `shadingModels`를 그대로 담는다.
- `MaterialShadingModelSet MaterialShadingModelsForDomain(const MaterialTraitsDesc& traits, MaterialShadingModelSet graphModels)` — UE `GetShadingModels`(`Material.cpp:7468–7489`):
  - PostProcess·LightFunction·UserInterface는 Unlit 고정, DeferredDecal은 DefaultLit 고정.
  - Surface·Volume은 preset 하나면 그 원소, `FromMaterialExpression`이면 `graphModels`(비면 DefaultLit — UE `RebuildShadingModelField`, `Material.cpp:5795–5820`).
- `graphModels`의 출처:
  - 번역: 표면을 번역한 뒤 실제로 나온 shading model 집합이다. 픽셀 문맥은 집합을 정한 뒤 그 집합에서 활성인 핀만 번역한다(UE는 활성 속성만 컴파일하므로 비활성 핀 아래 노드는 진단도, 텍스처·파라미터 사용도 없다 — 개정 148):
    1. 집합을 정하는 핀을 먼저 번역한다: `Surface`, Surface 미연결이면 활성 `ShadingModel` 핀(속성 집합이면 `Attributes` 전체).
    2. Surface 미연결 고전 핀 모드면 `ShadingModel` 핀이 닿는 상수로 고전 집합을 정하고(`MaterialShadingModelsForDomain`), 그 집합에서 활성인 고전 핀과 `Opacity`(고전 기록이 읽는다)를 번역한다.
    3. 표면을 번역해 실제 집합을 정한다.
    4. 그 집합에서 활성인 출력 슬롯(AO·Refraction·Opacity·OpacityMask·PDO·SurfaceThickness 등)만 번역해 결과를 낸다. 비활성 핀 연결은 V5 경고다(Surface + Unlit BSDF의 AO). 표면 결과(Surface·Normal·Opacity 진입점)는 슬롯 결과 뒤에 낸다(결과 순서는 그대로).
    - 정점 문맥(WPO 등)은 shading model에 기대지 않아 집합 없이 판정한다. 집합을 정하기 전 판정(위쪽 오류로 집합을 못 정한 때)은 넓은 판정이다: traits가 집합을 정하면(고전 preset, Surface 미연결) 그 집합, 아니면 lit 모델 전부 또는 Unlit 하나 가운데 하나라도 활성이면 활성이다.
  - 편집기: 늘 문서에서 모은 집합이다(개정 172 — UE `IsPropertyActiveInEditor`도 번역 결과가 아니라 `RebuildShadingModelField`가 그래프에서 모은 `ShadingModels`를 본다). `Result<MaterialShadingModelSet> MaterialGraphShadingModels(const nodegraph::GraphDocument&, Name shadingModelType, Allocator& scratch)`가 문서 안(접은 그래프 포함) `ShadingModel` 노드 값을 모은다(UE `RebuildShadingModelField`와 같은 방식, `MSM_NUM` 밖 값은 건너뛴다). 함수 호출이 부르는 함수 그래프는 다른 에셋이라 부르는 쪽이 함수마다 불러 합친다. 속성 바이트가 깨졌으면 CorruptData다.
- `bool IsMaterialOutputPinVisible(MaterialOutputPin, const MaterialOutputPinState&)` — UE `IsVisiblePin`(숨은 변환 켬 고정):
  - `useMaterialAttributes`면 `Attributes`·`Surface`만.
  - UserInterface 영역: `Surface`, `Opacity`·`OpacityMask`·`WorldPositionOffset`, Surface 미연결이면 `EmissiveColor`, Customized UV는 개수 안만.
  - 그 밖: `Attributes`는 숨김, Customized UV는 `traits.customizedUvCount` 안만, Surface 연결이면 Opacity·OpacityMask·WPO·AO·Refraction·PDO·Surface·SurfaceThickness·Displacement만, 아니면 전부.
- `bool IsMaterialOutputPinActive(MaterialOutputPin, const MaterialOutputPinState&)` — UE `IsPropertyActive_Internal`을 그대로 옮긴다(영역 PostProcess·LightFunction·DeferredDecal·Volume·UserInterface 갈래, Surface 영역의 Substrate 갈래(Surface 연결)·고전 갈래(미연결), `Surface` 핀은 늘 활성). UE 입력 대응: TranslucencyLightingMode·RefractionMethod·테셀레이션(`displacement.enableTessellation`)·PostProcess 알파 출력·반투명 velocity(`outputTranslucentVelocity`)·`thinSurface`는 traits 칸, shading model은 `state.shadingModels`, `bIsSupported`는 숨은 변환이라 늘 참이다. `bUsesDistortion`은 저장한 값을 읽지 않고 `refractionMethod != None`이다(개정 172 — UE도 속성이 바뀔 때마다 `Material.cpp:5392`에서 같은 식으로 다시 정한다). 이 함수가 번역 V5의 유일한 판정이다(지금 번역기 안 `IsOutputActive`를 대신한다).
- `MaterialOutputPinLabel MaterialOutputPinDisplayName(MaterialOutputPin, const MaterialOutputPinState&)` — UE `GetAttributeOverrideForMaterial`. 결과는 고정 버퍼(`View()`)다(여러 이름을 이어 붙이므로 할당 없이 담는다 — 개정 147). 이름·툴팁은 영어 고정이고 지역화는 편집기 문구 지역화(LZ)의 후속이다:
  - UI 영역이면 Emissive "Final Color", WPO "Screen Position"
  - Surface 연결이면 Opacity "Opacity Override"
  - Volume 영역이면 BaseColor "Albedo", SubsurfaceColor "Extinction"
  - shading model별 이름(Metallic: Hair "Scatter"·Eye "Curvature", Normal: Hair "Tangent", SubsurfaceColor: Cloth "Fuzz Color", CustomData0: ClearCoat "Clear Coat"·Hair "Backlit"·Cloth "Cloth"·Eye "Iris Mask"·SubsurfaceProfile "Curvature", CustomData1: ClearCoat "Clear Coat Roughness"·Eye "Iris Distance"). 여러 shading model이 맞으면 UE `GetPinNameFromShadingModelField`처럼 이름을 " or "로 잇는다. 기본 이름은 이름을 바꾸지 않는 shading model이 집합에 남을 때만 붙인다(`MaterialAttributeDefinitionMap.cpp:624–633`).
  - Refraction은 굴절 방식 꼬리 " (Disabled)"·" (IOR)"·" (Pixel Normal Offset)"·" (2D Offset)"·" (IOR from F0)"를 붙인다.
- 편집기(Strata MaterialEditor)는 보이지 않는 핀을 숨기고, 비활성 핀을 흐리게 그리고, 표시 이름·툴팁·값 상자 여부를 이 테이블·함수로 얻는다(화면 결정은 Strata 스펙).

**번역(6장 IR — 6.10절·6.12절 개정).**
- `useMaterialAttributes`가 아니고 `Surface`가 연결되지 않았으면 결과 노드의 고전 핀이 "뿌리에 바로 이어진 고전 preset"이다(UE Blendable 숨은 변환 — `SubstrateTranslatorCommon.cpp:1579–1593`, 이 경우 UE는 고전 머티리얼로 컴파일한다). 값 소스는 결과 노드 핀이다: 연결되면 그 값, 아니면 핀 기본값(작성자가 바꾼 값 포함, 값 편집이 "아니오"인 핀은 UE 기본값). 변환은 영역마다 UE `CompileFrontMaterial`(`HLSLMaterialTranslator.cpp:1541–1600`)과 같다: Surface·DeferredDecal은 속성 집합 숨은 변환과 같은 고전 legacy 변환(`ClassicSurfaceFromAttributes`와 같은 기록), PostProcess·LightFunction·UserInterface는 영역 Unlit 표면(`SurfacePostProcess`·`SurfaceLightFunction`·`SurfaceUserInterface`와 같은 기록 — UI Additive의 emissive × saturate(opacity) 포함), Volume은 `SurfaceVolumetricFogCloud`와 같은 기록(Albedo = BaseColor, Extinction = SubsurfaceColor, Emissive, AO, shading model이 Unlit 하나면 emissive만)이다(개정 148). 연결 없는 활성 핀은 어느 변환이든 핀 값이다(UE 에디터는 결과 노드 연결이 바뀔 때마다 연결 없는 핀을 UseConstant로 두고 — `MaterialGraph.cpp:530`, 상수 초기값은 속성 기본값, `CompileWithDefaultFloatN`이 그 상수를 쓴다. 그래서 Volume Extinction 기본은 1이다). shading model은 위 `MaterialShadingModelsForDomain`이다(`FromMaterialExpression`이면 `ShadingModel` 핀, 연결이 없으면 DefaultLit). 비활성 고전 핀의 연결은 V5 경고이고 값은 버린다(UE는 비활성 속성을 컴파일하지 않는다). Renderer 번호표에 없는 preset(`PreintegratedSkin` — Renderer 14.2절이 SubsurfaceProfile로 대신)은 이 숨은 변환에서도 InvalidProperty "Shading model is not supported: PreintegratedSkin"이다(`SurfaceFromShadingModel`·속성 집합 변환과 같은 규칙, 조용히 DefaultLit로 바꾸지 않는다 — 개정 148).
  - **Normal.** 연결이 없으면 traits `tangentSpaceNormal`일 때만 핀 값(기본 (0, 0, 1))이다. 아니면 칸을 비워 정점 노멀을 쓴다(UE `Material.cpp:7246–7251` — 상수 기본값의 월드 공간 노멀은 VertexNormal). tangent 공간의 기본 축((0, 0, 1) Normal·(1, 0, 0) Tangent) 상수는 변환하면 정점 기저와 같으므로 정점 기저를 그대로 쓴다(같은 결과, 변환 식을 만들지 않는다 — 개정 147).
  - **Tangent.** 연결이 없으면 `tangentSpaceNormal`과 관계없이 핀 값(기본 (1, 0, 0))이다. 거짓이면 (1, 0, 0)을 world 방향으로 읽는다. Normal과 다르지만 UE와 같다: UE 에디터는 연결 없는 Tangent 핀을 `UseConstant`로 두고(`MaterialGraphNode_Root.cpp:46`), `CompilePropertyEx`는 Normal에만 정점 기저 예외를 둔다(`Material.cpp:7237`·`7245–7252`). 속성 기본 식의 VertexTangent(`MaterialAttributeDefinitionMap.cpp:73–80`)는 `UseConstant`가 꺼진 머티리얼(에디터 그래프를 거치지 않고 스크립트로 만든 것)에만 쓰인다. 결과 노드에는 그 상태가 없으므로 이 차이는 둔다(개정 175).
  - **비활성 핀 값.** 비활성 고전 핀은 연결도 핀 값도 쓰지 않고 UE 속성 기본값이다(UE는 비활성 속성을 컴파일하지 않고 기본 식을 쓴다 — TwoSidedFoliage의 SubsurfaceColor 0 포함).
  - **진단 문구.** 비활성 핀 V5는 "Output pin is not used by this domain, blend mode and shading model; it is ignored", Surface 연결 때의 고전 핀은 "Output pin is not used when the Surface input is connected; it is ignored"다.
  - **조합이 쓰는 핀(개정 209).** 불투명 Surface 머티리얼의 `OpacityMask`는 비활성이지만, 위쪽에 `MaterialNodeFlags::MasksOpaqueVariant` 노드(`Terrain.VisibilityMask`)가 있으면 V5를 내지 않는다. 지형은 구멍이 있는 component에 이 머티리얼을 Masked로 바꾼 조합을 쓰고(Terrain 14장) 그 조합이 이 핀을 읽기 때문이다. 사용 대상으로 가르지 않는 까닭은 사용 대상이 번역 키에 없어서다(12.8절). 위쪽은 함수, 레이어, 재경유까지 보고 static 스위치는 두 쪽을 다 본다. 핀 아래 노드는 전처럼 번역하지 않는다.
  - **오류 모으기(개정 180).** 한 핀의 오류가 다른 핀의 오류를 가리지 않는다(UE는 속성마다 컴파일해 오류를 모두 낸다 — `HLSLMaterialTranslator.cpp:1498–1608`). 고전 핀·영역 변환·표면 노드·표면 연산은 입력 하나가 실패해도 나머지 입력을 끝까지 읽어 진단하고, 하나라도 실패했으면 표면을 만들지 않는다. 실패하지 않은 입력이 내는 진단도 잃지 않는다: 선행 없는 표면의 늦은 진단은 다른 입력이 실패해도 결과로 넘기고, 연산이 받지 않는 종류의 자식은 매개변수나 다른 자식이 실패해도 진단한다. ShadingModel 핀이 실패하면 모델을 알 수 없으므로, Unlit을 뺀 모든 모델 가운데 하나라도 쓰는 핀을 모두 읽는다. 모델을 짐작해 낸 비활성 경고는 없다.
  - **연결 비트.** 표면 기록의 `connected` 비트는 결과 노드 핀에 실제로 이어진 것만 켠다(기본값으로 채운 칸은 끈다). DeferredDecal 쓰기 마스크가 이 비트를 쓴다(UE `DecalRenderingCommon.cpp:128–129` — 연결된 속성만 쓴다).
  - **Volume.** SubsurfaceColor(extinction)는 saturate하지 않는다(UE MD_Volume은 extinction 범위를 자르지 않는다 — 숨은 변환이 `VolumetricFogCloud` 기록이라 그 내보내기 규칙을 그대로 따른다, 개정 148).
  - **편차(Volume + FromMaterialExpression).** Volume 영역에서 `ShadingModel` 핀은 비활성이라 번역 집합은 DefaultLit이고 emissive만 쓰는 경로(집합이 Unlit 하나)로 가지 않는다. UE는 그래프 안 ShadingModel 노드를 모은 집합(`RebuildShadingModelField`)으로 정한다. 드문 조합이라 지금은 차이로 둔다(Volume은 preset Unlit으로 emissive만 쓴다).
- `Surface`가 연결되면 지금과 같다(BSDF 트리). 그때 고전 핀(BaseColor·Metallic·Specular·Roughness·Anisotropy·EmissiveColor·Normal·Tangent·SubsurfaceColor·CustomData0·1·ShadingModel)의 연결은 V5 경고다.
- `useMaterialAttributes`면 `Surface` 핀이 연결됐을 때 그 표면을 쓴다(UE `CompilePropertyEx`는 FrontMaterial만 루트 핀에서 읽는다 — `Material.cpp:7217, 7243`). 아니면 지금처럼 속성 FrontMaterial 칸, 그것도 없으면 고전 변환이다. 개별 고전 핀은 V5 경고(숨김)다.
  - **편차(속성 FrontMaterial 칸).** UE는 속성 집합의 FrontMaterial 칸을 루트에서 읽지 않는다. Rocks는 그 칸을 계속 읽는다(교환이 UE Substrate 속성 그래프를 그 칸으로 들인다 — MD1). `Surface` 핀이 연결되면 핀이 이긴다.
- 영역별 핀: LightFunction·PostProcess·UserInterface는 Emissive(PostProcess는 알파 출력이면 Opacity도, UserInterface는 반투명 블렌드면 Opacity도), Volume은 BaseColor = albedo·SubsurfaceColor = extinction·Emissive·AO(UE MD_Volume 고전 갈래), DeferredDecal은 블렌드 모드별 고전 속성이다. 기록 쓰임은 위 영역별 변환이 정한다(6장 IR Surface `UsageFitsDomain`).
- 기존 에셋은 그대로 열리고 같은 결과를 낸다: 이미 `Surface`가 연결된 그래프는 위 둘째 규칙이다. `Surface`도 고전 핀도 연결되지 않은 그래프는 지금 기본 표면 대신 고전 기본값(DefaultLit·BaseColor 0)으로 바뀐다(UE와 같다 — 새 머티리얼의 검은 표면).
  - 번역 결과가 바뀌므로 `MaterialTranslationNuggetId` 버전 Guid(`MaterialTranslationKey.h`)를 올린다. Surface 연결이 없는 golden·fixture(`MaterialSource_DefaultSurface.txt` 등)를 새 결과로 갱신하고 TestContent를 재쿠킹한다.
- 새 머티리얼 기본 그래프는 이미 결과 노드 하나다(`MaterialGraphSchema::CreateDefaultNodes` — UE `CreateDefaultNodes`).
- 교환: UnrealExchange는 UE 고전 루트를 결과 노드의 같은 고전 핀에 바로 잇는다(교환 8.7절 6번 UX11 — 개정 175에 반영). 표면·영역 변환·상수 노드를 만들지 않고, `UseConstant` 값은 결과 노드의 `inputDefaults`에 쓴다. 상수는 연결이 아니므로 위 "연결 비트"가 꺼진다. Substrate 모드·속성 집합 모드·구운 표면 그래프는 전과 같다. 이렇게 들인 고전 핀 머티리얼은 아래 규칙대로 MaterialSample로 읽지 못한다.
- **MaterialSample과 고전 핀(MS11d — 개정 150).** MaterialSample(다른 머티리얼의 Surface 핀 입력을 읽는 노드 — 19장)은 고전 핀만 쓴 머티리얼을 읽지 않는다. UE `UMaterialExpressionMaterialSample::DynamicCompile`(`MaterialExpressionMaterialSample.cpp:28–60`)은 참조 머티리얼의 FrontMaterial 식만 컴파일하고, 없으면 값 없이 끝난다(숨은 변환을 펼치지 않는다). Rocks는 같은 범위이고 지금처럼 "Referenced material has no Surface connection"으로 진단한다(06-IR 6.12절 MS2e2 문구). 고전 핀 머티리얼을 샘플하려면 그 머티리얼에 `SurfaceFromShadingModel` → `Surface`를 잇는다.
- MS11a(스키마·판정 함수)와 MS11b(번역)는 한 번에 push한다. 핀만 바뀌고 번역이 그대로인 중간 상태(고전 핀 연결이 무시되는 그래프)를 남기지 않는다.

UE의 RuntimeVirtualTexture 영역은 deprecated이며 로드 때 Surface + RVT 출력 노드로 바뀐다(`RE/Public/MaterialDomain.h:26–27`, `RE/Private/Materials/Material.cpp:3259–3333`). Rocks는 이것을 영역으로 두지 않는다. Surface의 추가 출력 노드 `RuntimeVirtualTextureOutput`이다(19.6절, 공급 `rvt`).

번역은 모든 영역을 받는다. 그 영역을 그리는 pass가 아직 없으면 그 조합은 거르기에서 빠지고 쿠킹 보고서에 남는다(계획 14.7절 `Unsupported`, V6·19.3절). M3 기준은 Surface(Opaque·Masked)와 `DefaultLit`·`Unlit` preset이다. 영역 이름은 Renderer 14.2절을 따른다.

### 5.7 노드 묶음

**전체 목록은 [19장](19-NodeCatalog/README.ko.md)이다(개정 10).** UE 5.8 노드 클래스 360개를 전부 대응시키고 노드마다 상태·단계·공급 조건을 정했다(결정 MD11). 아래 표는 개정 9까지의 "1차 범위"(계획 14.5절 "기본 표현식", MAT0–MAT2)다. 이 범위는 19장 단계 MS2a–MS2c·MS2e에 들어 있고, 이름은 19장 표가 정한다.

| 묶음 | 노드 |
|---|---|
| 상수·파라미터 | 상수 1–4성분, Scalar·Vector·Texture 파라미터, Static Bool·Static Component Mask 파라미터, Dynamic Bool 파라미터, 컬렉션 값 |
| 텍스처 | Texture Sample(종류·샘플 종류·mip 방식: 암묵·bias·level·gradient), Texture Size, Texture Coordinate(채널·tiling) |
| 수학 | 사칙·Min·Max·Clamp·Saturate·Lerp·Abs·Floor·Frac·Sqrt·Power·Exp2·Log2·Sin·Cos·Dot·Cross·Normalize·Length·Distance·Append·Component Mask·Swizzle·If(비교 선택) |
| 기하·공간 | World Position·Object Position·Camera Position·Vertex Normal·Vertex Tangent·Vertex Color·Pixel Normal·Transform(공간 사이)·Screen Position·Pixel Depth |
| 시간·뷰 | Time·Delta Time·View Size |
| 분기 | Static Switch·Quality Switch·Render Path Switch·Capability Tier Switch·Stage Switch |
| 표면 | Surface Slab·shading preset 노드·Surface Mix 등(10절, 단계별) |
| 재사용 | Function Call·Function Input·Function Output·Make/Break Attributes·Layer Stack(MAT3) |
| 고급 | Vertex Interpolator(정점 → 픽셀 명시 보간), 임의 HLSL(선택, 7.5절) |
