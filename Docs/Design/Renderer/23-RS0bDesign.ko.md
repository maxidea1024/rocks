## 23. RS0b 설계 — 머티리얼 base pass·화면 연결

17.2절 RS0b의 구현 설계다. RS0a(21·22장 — 셰이더 타입·정점 입력·공급 함수, 장면·view·GPU Scene·depth·velocity·HZB)는 끝났다. RS0b는 머티리얼로 Unlit·emissive base pass를 그리고 Sandbox `--engine` 화면을 Renderer로 바꾼다. 결정은 권장안으로 확정했다(23.9절). 개정 31은 교차 리뷰(중요 9·사소 7)를 반영했다.

### 23.1 지금 상태와 빈칸(2026-12-01 조사)

| 구성 | 상태 | 근거 |
|---|---|---|
| pass 셰이더(`ForwardOpaquePass.rsf`·`DepthPasses.rsf`)와 공급 VIEW·VERTEX·PRIMITIVE | 있음 | 21장 RS0a1 |
| MaterialRuntime(`MakeMaterialRenderState`·`EvaluateMaterialConstants`·`MaterialTextureReference`) | 있음(순수 계산) | 머티리얼 MS4a |
| 머티리얼 묶음 쿠킹(Project 라이브러리) | 있음 | 머티리얼 MS3f |
| 런타임 Project 라이브러리 열기(RR9)·묶음 id 조회 | 없음 — `EngineRenderResources`는 Engine 라이브러리만, `ShaderSet::FindEntry`는 묶음 id 0 고정 | RenderBase 9장 |
| 변경 목록의 머티리얼(인스턴스·section 머티리얼, 머티리얼 추가·갱신) | 없음 | 22.2절 |
| base pass(`MeshPass` 셋째 값)·머티리얼 GPU 자원·공용 기본 정점 stream | 없음 | 22.9절, 21.5절 |
| 엔진 기본 머티리얼 에셋·상수 id·렌더러 lease | 없음(쿠킹 검사 EC2·EC3만) | AssetSystem 10.4 EC4 |
| 게임 lane → 변경 목록(StaticMeshComponent, CR12)·메시 GPU 업로드(`MakeStaticMeshRenderDesc`) | 없음 | 22.2절 RA7 |
| Renderer 화면 처리기(lane)·tone map·UI 덧그리기 | 없음 — Sandbox `ScreenRenderer`가 자체 장면을 그린다 | 22장 RA1 |
| 시험 머티리얼·메시(TestContent) | 없음(텍스처만) | — |

### 23.2 하위 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| RS0b1 | 런타임 Project 셰이더 라이브러리(RR9)와 머티리얼 묶음 조회 | 단위 시험(묶음 조회·완결 판정·없는 묶음·빈 Project 라이브러리) |
| RS0b2 | 머티리얼 렌더 데이터: `RenderData` 머티리얼 id·desc·변경, 인스턴스 section 머티리얼, Renderer 머티리얼 표(렌더 lane 상수 평가), section 단위 판정과 그리기 항목, `MeshPass::BasePass` | 단위 시험(적용 순서·판정·항목·계약 위반) |
| RS0b3 | base pass GPU: 머티리얼 상수 블록·텍스처·샘플러(공유 포함), 공용 기본 정점 stream, `ForwardOpaque` 파이프라인, 머티리얼 depth pass(마스크·WPO·PDO), 렌더러 설정 `depthPrepass`, 장면 색 | self-test 4부(TestContent 시험 머티리얼, 8장치), 깊이 bit 일치 |
| RS0b4 | 화면 연결: Renderer lane 처리기, 게임 lane 변경 목록 송신(CR12 최소 — StaticMeshComponent), 메시 GPU 업로드, tone map·UI 덧그리기, Sandbox `--engine` 교체 | 기준 영상 (d)(D3D12·Vulkan·GLES 미리보기, 채널 ±8·2%) |
| RS0b5 | 엔진 기본 머티리얼 대체: EC4(기본 머티리얼 원본·상수 id·`EngineContent.json5` 항목·렌더러 lease — 렌더 세션이 머티리얼 세션과 함께, 에셋 EC1b 뒤)와 대체 경로 | 대체 판정 시험, 대체가 필요한데 기본 머티리얼이 없으면 Fatal |

다른 세션을 기다리는 것은 RS0b5의 선행(에셋 EC1b)뿐이다. RS0b4까지 그리지 못하는 section(머티리얼 없음·미지원·자원 Failed)은 **모든 pass에서 빼고**(23.4절) Warning 한 번이다(대체 자리만 둔다 — 조용한 대체 없음).

### 23.3 RS0b1 — 런타임 Project 셰이더 라이브러리

- `EngineRenderResources`(RenderBase)가 Engine 라이브러리와 함께 **Project 라이브러리**를 연다(같은 쿠킹 매니페스트의 `ShaderLibraryKind::Project` — `CookedManifestShaderLibraries::ReadLibrary`). 머티리얼이 없는 쿠킹 결과의 Project 라이브러리는 빈 집합이고 오류가 아니다(엔진 전용 쿠킹도 형식마다 Project 라이브러리를 가진다 — EC2). 쿠킹 원천에 Project 라이브러리가 아예 없으면 매니페스트 어긋남이라 Warning 한 줄을 남기고 Project 집합 없이 연다(머티리얼은 모두 대체). 손상·타입 집합 불일치는 엔진 라이브러리와 같이 Open 실패다(손상 쿠킹으로 실행하지 않는다). Project 집합도 `ShaderSetSlot`으로 두어 파이프라인 캐시 lease가 풀린 뒤에만 파괴한다(구현 리뷰 반영).
- 셰이더 집합은 라이브러리 종류마다 하나다: `EngineShaders()`(지금 것)와 `ProjectShaders()`. 머티리얼 셰이더는 Project 집합에서만 찾는다. Open 때 완결성 검사(`EnumerateShaderLibraryCombinations`)는 라이브러리 종류마다 그 소유의 비머티리얼 타입만 본다(Engine 집합은 엔진 타입, Project 집합은 Project 소유 타입 — 머티리얼 타입은 건너뛴다). 머티리얼 묶음 완결은 머티리얼 판정이 본다(아래).
- 조회: `ShaderSet::FindMaterialEntry(bundleId, typeNameHash, vertexInputType, permutationId = 0)` — 키 `ShaderLibraryKey{bundleId, …}`. 기존 `FindEntry`는 묶음 0(엔진 타입)이다.
- 묶음 완결 판정: `MaterialBundlePasses(set, bundleId, vertexInputType, traits)` — `ForwardOpaqueVertex`·`ForwardOpaquePixel`이 있어야 하고, `DepthPassVertex`·`DepthPassPixel`은 traits가 요구할 때(21.4절 `DepthPassVertexNeeded`·`DepthPassPixelNeeded`)만 있어야 한다. 엔진 기본 머티리얼은 넷 모두를 요구한다. 요구하는데 없으면 "불완전"(머티리얼 단위 — 23.6절). 퍼뮤테이션 0만 본다(머티리얼 퍼뮤테이션 차원은 RS1 — 14.3절).
- 런타임 머티리얼 컴파일은 없다(Project 라이브러리는 쿠킹 결과만 — `DevelopmentShaderProvider`는 엔진 셰이더만 공급한다). 그래서 머티리얼 셰이더에는 Pending 상태가 없다. 개발 실행 머티리얼 재컴파일이 생기면 UE처럼 컴파일 중 머티리얼을 기본 머티리얼로 대체한다(그 단계에서 연다).
- 시험: `ShaderSet_FindsMaterialBundleEntries`(묶음 id로 찾기, 묶음 0과 섞이지 않음), `RendererShaders_MaterialBundleCompleteness`(traits 요구 pass 빠짐 = 불완전, WPO·PDO·기본 머티리얼·다른 정점 입력), `RenderBase_EngineRenderResourcesOpenProjectLibrary`(없음·빈 집합·묶음 항목·lease 남은 Retire 뒤 다시 열기·타입 집합 불일치·손상). 쿠킹 Project 라이브러리의 실제 묶음 확인은 시험 머티리얼이 생기는 RS0b3에서 한다.

### 23.4 RS0b2 — 머티리얼 렌더 데이터

- **id·desc(RenderData).** `RenderMaterialId`(`SlotHandle` — 22.2절 id 규칙, 할당은 게임 lane `RenderIdAllocator`). `RenderMaterialDesc`:
  - `artifact` — 쿠킹 `MaterialArtifact`(불변 에셋 데이터)의 참조. 게임 lane이 머티리얼 에셋 lease로 `materialRemoves`가 렌더 lane에 적용되고 그 프레임 GPU가 끝날 때까지 살려 둔다(메시 bulk와 같은 수명 규칙 — 22.2절). 묶음 id(`MaterialShaderBundleId(artifact.shaderSetId)`)·렌더 상태(`MakeMaterialRenderState`)는 렌더 lane이 이 artifact에서 얻는다.
  - `parameters` — 머티리얼 파라미터 값(인스턴스 재정의가 없는 RS0b는 기본값 — MS6에서 재정의). 상수 식 실행은 **렌더 lane**이 한다(MaterialSystem 9장 9.3절과 같다 — 결정 RB1).
  - `textures` — 머티리얼 텍스처 slot마다 `RenderTextureRef`(텍스처 handle slot — `RenderBufferRef`와 같은 규칙). 텍스처 크기 입력(`MaterialTextureExtent`)은 렌더 lane이 handle 표의 텍스처 desc에서 얻는다.
  - 파라미터 컬렉션(MPC — `MaterialCollection<k>`)을 쓰는 머티리얼은 RS0b 미지원(판정 `Unsupported`)이다.
- **변경 목록.** `SceneChangeList`에 `materialAdds`·`materialUpdates`(파라미터·텍스처 교체 — artifact가 바뀌면 제거 + 추가)·`materialRemoves`·`materialAssignments`(인스턴스·section·머티리얼). 머티리얼은 장면이 아니라 Renderer 전역 표(메시 표와 같다 — 장면 여럿이 공유, 사용자 수)다. 적용 순서(22.3절 표를 대체):

  | 순서 | 변경 |
  |---|---|
  | 1 | `materialAdds` |
  | 2 | `materialUpdates` |
  | 3 | 메시 추가 |
  | 4 | 인스턴스 제거 |
  | 5 | 인스턴스 추가 |
  | 6 | 변환 |
  | 7 | 플래그, 이어서 섹션 상태(49.10절) |
  | 8 | `materialAssignments` |
  | 9 | 메시 제거 |
  | 10 | `materialRemoves` |

  그래서 같은 packet에서 인스턴스를 지우거나 다른 머티리얼로 다시 묶은 뒤 옛 머티리얼을 지울 수 있다. 사용 중인 머티리얼 제거는 계약 위반(Log Error, 무시)이다.
- **인스턴스 머티리얼.** `RenderInstanceDesc::sectionMaterials`(`RenderMaterialId` span, 메시 section 수와 같음 — 다르면 계약 위반 Log Error, 그 인스턴스 추가 거부). 메시 section은 머티리얼 slot 번호를 갖지 않는다(인스턴스가 section 순서로 준다 — UE `GetMaterial(sectionIndex)`). 장면이 span을 복사해 갖는다(packet arena 수명 — 메시 desc 복사와 같다).
- **section 판정(모든 pass 앞).** section마다 상태를 하나로 정한다: `Draw`(지원·묶음 완결·자원 Ready), `Skip`(머티리얼 없음·미지원·불완전·자원 Failed — RS0b5부터는 기본 머티리얼로 대체), `Wait`(자원 Pending — 그리지 않음, 대체하지 않음). `Draw`가 아닌 section은 **depth prepass·velocity·base pass 모두에서 뺀다**(보이지 않는 occluder·HZB·velocity 오염 방지 — 21.4절 "모든 pass를 머티리얼 단위로"). 상태가 바뀔 때 Warning(Skip)·Info(Wait) 한 번.
- **그리기 항목.**
  - base pass·머티리얼 depth pass: section마다 항목, 키 `{pass, mesh, cull, material, section}`(section마다 머티리얼이 다르다).
  - 위치 전용 depth·velocity: (mesh, cull)마다 항목이고 그 컬의 `Draw` section 목록을 갖는다. 컬은 section 머티리얼의 양면 여부(양면이면 None)와 행렬식 부호로 정한다(21.3절 — UE `DepthRendering.cpp:1016–1017`). 같은 메시에 컬이 둘이면 항목이 둘이다.
  - 저장 구조: `RenderScene`의 그리기 항목 캐시는 행 × 고정 pass 수 배열에서 행마다 가변 목록(section 수에 비례)으로 바뀐다(인스턴스 추가·메시 교체·머티리얼 배정·행렬식 부호가 바뀔 때만 다시 만든다 — 22.3절).
- **pass 분류(21.4절, UE `FDepthPassMeshProcessor`·`DepthRendering.h:93–98, 136`).** `Draw` section마다: 머티리얼이 WPO·PDO·마스크 가운데 하나를 쓰면 머티리얼 depth pass(`DepthPassVertex`·마스크·PDO면 `DepthPassPixel`), 아니면 위치 전용 depth. base pass는 모든 `Draw` section(`ForwardOpaque*`).
- **velocity(RS0b — 결정 RB7).** 위치 전용 velocity 그대로다. 마스크·WPO·PDO section은 velocity 묶음에서 뺀다(위치 전용 VS·PS는 clip·변위가 없어 틀린 값을 쓴다 — 표지로 남아 소비자가 카메라 이동분을 쓴다). 그런 section이 있으면 렌더러마다 Info 한 번. 머티리얼 velocity 타입은 FU5가 더했다(53.5절) — 이제 그 section도 velocity를 쓴다.
- **쿠킹 데이터 검증(머티리얼 EC4c — rocks-55, 2026-12-01, MaterialSystem 개정 55 11.3절).** 렌더 lane이 `materialAdds`의 머티리얼 렌더 데이터를 만들 때 한 번 `material::ValidateCookedMaterial(parameters, artifacts, formatArtifacts, referencedTextures.Size(), parameterCollections.Size())`(`<MaterialSchema/MaterialArtifactValidation.h>`)를 부른다. 에셋 로더에 실패 가능한 클래스 로드 hook이 없어 쓰는 쪽이 검증하기로 했다. 실패(`CorruptData`)면 그 머티리얼은 자원 Failed다 — section 판정 `Skip`(RS0b5부터 기본 머티리얼 대체), Log Error 한 번(머티리얼 이름·원인). 시험: 손상된 artifact(파라미터 표 범위 밖 offset)가 Failed·Skip이 된다.
- **Renderer 머티리얼 표.** `RenderMaterialTable`(id → desc·렌더 상태·묶음 판정·상수 바이트·사용자 수). 판정 = `RendererSupportsMaterial`(21.4절) ∧ 컬렉션 미사용 ∧ RS0b1 묶음 완결. 상수는 추가·갱신 때 `EvaluateMaterialConstants`로 채운다(렌더 lane, 결정적).
- **구현 세부(개정 32 — RS0b2 착수).**
  - **desc 모양.** RenderData는 MaterialSchema에 의존할 수 없다(MaterialSchema가 RenderData에 의존한다 — 순환). 그래서 `RenderMaterialDesc`는 머티리얼 타입을 전방 선언으로만 받고(span·포인터, 정의는 Renderer가 include) 쿠킹 `Material` 데이터를 빌린다: `parameters`(`MaterialParameterInfo` — 기본값, MS6 전), `artifacts`, `formatArtifacts`, `referencedTextureCount`, `parameterCollectionCount`, `textures`(`RenderTextureRef` — `Material::referencedTextures` 순, slot → 번호는 `MaterialTextureReference`). 빌린 머티리얼 데이터의 수명은 게임 lane의 머티리얼 lease다(`materialRemoves`가 적용되고 그 프레임 GPU가 끝날 때까지 — 메시 bulk와 같다). `textures`는 packet arena라 표가 복사한다. `RenderMaterialUpdate`의 `parameters`도 같은 lease 규칙이다(게임 lane이 다음 갱신 적용·GPU 완료까지 살린다).
  - **artifact 고르기.** 렌더러가 `formatArtifacts`에서 (장치 형식 id, 렌더러 품질)로 고른다(게임 lane은 장치 형식을 모른다). 없으면 자원 Failed(Log Error — 머티리얼 id·형식).
  - **판정 문맥 `RendererMaterialContext`.** 머티리얼 판정이 장치·셰이더 라이브러리에 닿는 부분을 hook으로 받는다(RS0b2는 장치 없이 시험한다): 형식 사실(`ShaderFormatFacts` — `RendererSupportsMaterial`·형식 id), 품질, 묶음 판정 hook(RS0b3의 `RendererGpu`가 Project 셰이더 집합의 `MaterialBundlePasses`로 채운다), 텍스처 상태 hook(Ready·Pending·Failed — RS0b3이 handle 표로 채운다, 없으면 Ready). 문맥을 바꾸면 모든 머티리얼을 다시 판정하고 상수를 다시 평가한다. 문맥이 없는 동안(장치 열기 전) 머티리얼은 `Wait`다.
  - **머티리얼 자원 상태.** Ready·Pending·Failed다. Failed: `ValidateCookedMaterial` 실패, 형식 artifact 없음, `MakeMaterialRenderState`·traits 읽기·상수 평가 실패. Pending: 문맥 없음, 텍스처 하나라도 Pending(Failed 텍스처가 있으면 Failed가 이긴다).
  - **그리기 항목은 section 단위로 한다.** 설계 초안은 위치 전용 depth·velocity 항목을 (mesh, cull)마다 section 목록과 함께 두었는데, 묶음 키에 가변 목록이 들어가 비교·정렬이 복잡해진다. 그래서 모든 pass를 `{pass, mesh, cull, material, section}` 키(위치 전용 pass는 material을 null로 둔다)로 통일한다. 그리기 수는 같고(section마다 한 번 — RS0a도 같았다), InstanceIndices가 section 수만큼 늘어나는 것이 대가다. pass는 `PositionDepth`(위치 전용 depth)·`MaterialDepth`·`Velocity`·`BasePass` 넷이다.
  - **컬.** section 머티리얼이 양면이면 None, 아니면 행렬식 부호(음수면 Front)다. 위치 전용 pass도 section 머티리얼의 양면 여부를 쓴다.
  - **저장.** 행마다 그리기 항목 목록(가변 — section 수 × 해당 pass)과 section 상태 목록을 둔다. 다시 만드는 때는 인스턴스 추가, 행렬식 부호 변화, 그 행의 머티리얼 배정, 쓰는 머티리얼의 판정·render state 변화다(렌더러가 바뀐 머티리얼의 사용 행을 다시 만든다).
  - **로그.** section 상태가 바뀔 때 Warning(Skip — 원인)·Info(Wait) 한 번(행·section·머티리얼). 마스크·WPO·PDO section의 velocity 제외는 렌더러마다 Info 한 번.
- 시험: 적용 순서(위 표 — 다시 묶은 뒤 옛 머티리얼 제거 성공, 사용 중 제거 거부), section 판정 셋, section 수 불일치 거부, `Skip` section이 depth·velocity·base 모두에서 빠짐, 컬 분리(양면 section + 단면 section 메시 → 위치 전용 항목 둘), 마스크 section의 velocity 제외, 항목 정렬 결정성, 렌더 lane 상수 = 게임 lane 없이 같은 입력의 `EvaluateMaterialConstants`.

### 23.5 RS0b3 — base pass GPU

- **머티리얼 GPU 자원(`RendererGpu`).** 머티리얼마다 상수 블록(`ConstantBlock`, 수명 `Persistent` — 갱신 때만 commit, 생성 HLSL `cbuffer MaterialConstants { float4 materialFloats[N]; }`)과 텍스처 묶기. 바인딩 이름은 MaterialCompiler 생성 원문(`MaterialSourceWriter.cpp`)을 따른다: 텍스처 `MaterialTexture<k>`, 자기 샘플러(Own) slot의 짝 샘플러 `MaterialTexture<k>Sampler`(텍스처 desc 샘플러), 공유 샘플러 slot은 `SharedWrapSampler`·`SharedClampSampler` — 렌더러가 고정 desc(Wrap·Clamp, 선형·이방성 없음 — 머티리얼 시스템 샘플러 표)로 `SetSampler` 값을 묶는다(값이 없으면 그리기가 무시된다 — `Device.h` 공유 샘플러 규칙). 텍스처 handle이 Pending이면 section `Wait`, Failed면 `Skip`(23.4절). 바인딩 지도는 묶음 항목의 binding layout으로 머티리얼마다 만든다(`ShaderResourceMap`).
- **공용 기본 정점 stream(21.5절, 22.1절 RA1).** 메시에 없는 선택 정점 칸은 렌더러의 공용 기본 stream(stride 0 — 정점마다 같은 값)으로 채운다: 색 흰색(`UByte4Unorm` 255), UV 0. 법선·tangent는 머티리얼 pass에 **필수**다(VERTEX 공급의 tangent 기저 — UE `FLocalVertexFactory`도 tangent stream을 요구한다): 없는 메시는 머티리얼 pass에서 `Skip`이고 Warning 한 번(위치 전용 depth·velocity는 위치만 쓰므로 그리지만, section 판정이 `Skip`이면 모든 pass에서 빠진다 — 23.4절 규칙이 우선). 정점 배치는 StaticMesh 정점 입력 표(21.5절)의 location·형식 그대로다.
- **파이프라인.** 키 = (pass, 묶음 항목 VS·PS, 컬, 정점 stream 배치, 블렌드·깊이 상태).
- **깊이 상태(UE `BasePassRendering.cpp:383–436`).** `depthPrepass` 켬: base pass는 깊이 쓰기 없이 `GreaterEqual`(reversed-Z의 UE `CF_DepthNearOrEqual`)이고, prepass에서 마스크한 머티리얼(머티리얼 depth pass의 마스크)만 `Equal`이다(UE `MaskedInEarlyPass` — `SetDepthStencilStateForBasePass`). 끔: 쓰기와 함께 `GreaterEqual`. 마스크 머티리얼의 PS는 늘 clip한다(21.3절 — 셰이더 하나).
- **렌더러 설정 `depthPrepass`**(Boot CVar `render.depth_prepass`, 기본 1 — 21.12절). 끄면 depth prepass를 만들지 않고 base pass가 깊이를 쓴다. 그 뒤 velocity pass와 HZB를 base pass 깊이에서 만든다(21.12절 — 순서: base pass → velocity → HZB). 모바일 프로필에서 velocity·HZB를 없앨지는 21.12절대로 RS1·SH6에서 정한다.
- **장면 색.** `RGBA16Float`(bufferSize, clear (0, 0, 0, 0)) — base pass가 `emissive × preExposure`를 쓴다(Unlit만 — 21.4절). 출력 `RendererSceneOutput::sceneColor`. tone map은 `oneOverPreExposure`로 되돌린 뒤 화면 마일스톤 `TonemapPixel`을 쓴다(RS0b는 노출 1).
- **순서.** prepass 켬: depth prepass(위치 전용 + 머티리얼 depth) → velocity → base pass → HZB. 끔: base pass → velocity → HZB.
- **self-test 4부(RS0b3).**
  - TestContent에 시험 머티리얼을 더한다: `M_UnlitConstant`(emissive 상수 색), `M_UnlitTexture`(emissive = 비압축 RGBA8 sRGB 시험 텍스처, mip 1개·point 샘플러 — CPU가 같은 표본을 고른다), `M_Masked`(opacity mask = 비압축 마스크 텍스처 — 머티리얼 depth pass·base pass `Equal`), `M_TwoSided`(양면), `M_Wpo`(상수 WPO — 머티리얼 depth VS), `M_Pdo`(상수 PDO — `SV_Depth`), `M_SharedSampler`(공유 Wrap 샘플러 slot). 머티리얼 원본 작성은 머티리얼 세션 도구 형식을 따르고 TestContent 재쿠킹 항목(라이브러리 v3·그래프 형식 3·TextureBuildVersion 9·매니페스트 v4)과 함께 한다.
  - 메시는 self-test가 만든 정점 버퍼(cube·plane — 위치·법선·tangent·UV·색 전체 StaticMesh 배치)다(TestContent 메시 에셋은 RS0b4 선행).
  - Sandbox가 쿠킹 TestContent(Project 라이브러리)를 열어 장면 D를 그리고, 장면 색을 CPU 참조(광선 교차 + 머티리얼 식 — 상수·텍스처 point 표본, 경계 제외 내부 픽셀)와 대조한다(채널 허용 오차는 RenderBase 8절 기준). 묶음 조회(RS0b1)를 쿠킹 결과로 여기서 확인한다.
  - **깊이 bit 일치(위치 불변 — 21.3절 최종 확인):** 같은 장면을 `depthPrepass` 켬·끔으로 그려 prepass 깊이와 base pass 깊이가 bit 단위로 같다(위치 전용 VS·머티리얼 VS의 clip 위치 불변), 장면 색도 같다(마스크 `Equal` 포함).

- **구현 세부(개정 33 — RS0b3 착수, 2026-12-04).** RS0b3을 셋으로 나눈다.

  | 단계 | 내용 | 완료 기준 |
  |---|---|---|
  | RS0b3a | 렌더러: 머티리얼 depth·base pass 묶음, `render.depth_prepass`, 머티리얼 GPU 자원, 정점 stream 배치, 공용 기본 stream, 파이프라인 깊이 상태, 장면 색 — **끝(2026-12-04)**, 리뷰 반영(중요 1: 머티리얼 자원 놓기 지연) | Renderer 단위 시험(묶음 셋, 설정, 정점 배치), RenderBase(`pixelSet`, 자원 지도 external), Sandbox `--renderer-self-test` 1–3부가 그대로 통과(8장치) |
  | RS0b3b | TestContent 시험 머티리얼 원본(`Sources/Materials/*.rmaterial`)·임포트(`Content/Materials/*.rasset`)·쿠킹 — **끝(2026-12-04)**: 시험 텍스처 `T_MaterialChecker`(Checker.png, EditorIcon 비압축 sRGB, NoMipmaps, Nearest)·`T_MaterialMask`(AlphaMask.png, 같은 설정 linear), 머티리얼 7종(사용 대상 `usage.vertexInputs = StaticMesh` 선언 — 시험 메시가 에셋이 아니다), `CookSettings.json5`에 `/Game/Materials/`. RS0b3c 리뷰에서 교체 텍스처 `T_MaterialCheckerAlt`(CheckerAlt.png, 체커와 같은 설정)와 `M_SharedSamplerClamp`를 더하고 공유 샘플러 둘을 UV × 2로 바꿨다(머티리얼 8종) | 쿠킹 결과에 머티리얼 8개와 Project 라이브러리 묶음(형식 3개 — Masked·Pdo 4타입, Wpo 3타입, 나머지 2타입) |
  | RS0b3c | Sandbox self-test 4부(쿠킹 TestContent로 장면 D) — **끝(2026-12-04)** | 장치 6개(D3D12·D3D11 각 하드웨어·WARP, Vulkan 하드웨어·lavapipe) 장면 색 CPU 참조 대조, 깊이 bit 일치, PDO 깊이, 장면 둘·한 그래프의 머티리얼 갱신. OpenGL ES 둘은 Windows 쿠킹에 GLES 형식이 없어 NOT RUN |

  - **CPU 묶음.** `RenderViewResult`에 `materialDepthBatches`(`MeshPass::MaterialDepth`)와 `baseBatches`(`MeshPass::BasePass`)를 더한다. 렌더러는 넷을 늘 만들고, prepass를 그릴지는 GPU 쪽(`depthPrepass`)이 정한다. velocity 묶음은 그대로 위치 전용이다(RB7).
  - **설정.** Boot CVar `render.depth_prepass`(정수 0·1, 기본 1)와 `DepthPrepassSetting()`. `RendererGpuDesc::depthPrepass`가 받는다(lane 처리기는 설정 값, self-test는 켬·끔을 직접 준다).
  - **열기.** `RendererGpu::Open(engineShaders, projectShaders, slots, handles)`. Project 집합은 null일 수 있다(쿠킹 원천에 Project 라이브러리가 없음 — RS0b1 Warning). null이면 모든 머티리얼이 `Incomplete`(Skip)다. `RendererGpu`가 판정 문맥(`RendererMaterialContext`)을 갖고 `Renderer::SetMaterialContext`로 건다.
    - 형식 사실은 Project 집합 라이브러리의 facts(없으면 엔진 집합 facts)다.
    - 품질은 `None`이다(형식 artifact 고르기의 품질 무관 항목 — 품질 설정은 RS6).
    - 묶음 판정 hook은 `MaterialBundlePasses(project, bundle, StaticMesh, traits)`다.
    - 텍스처 상태·크기 hook은 handle 표(`RenderTextureRef` slot)에서 읽는다.
    - `Close`가 문맥을 뗀다.
  - **머티리얼 GPU 자원.** `Draw` 판정인 머티리얼마다 처음 그릴 때 만들고, 머티리얼 revision이 바뀌면 다시 만든다(개정 640부터 구조가 같으면 상수·묶기만 바꾼다 — 45.2.11). revision은 판정·렌더 상태·상수가 바뀔 때와 **텍스처만 바꾼 갱신**(`RenderMaterialUpdate::textures`가 다름) 때 오른다(개정 35 — 올리지 않으면 GPU 자원이 옛 텍스처를 계속 묶는다, RS0b3c 리뷰에서 발견). 머티리얼이 표에서 빠지면 Retire한다.
    - 상수 버퍼: `ConstantBufferLifetime::MultiFrame`, `constants` float 수를 16 byte로 올린 크기. 상수가 없으면 만들지 않는다.
    - pass마다(base pass, 필요하면 머티리얼 depth) 묶음 항목 VS·PS와 그 binding layout에서 찾은 자리를 둔다.
      - `MaterialConstants`(단계마다 `FindConstantBufferSlot`).
      - 텍스처 `MaterialTexture<k>`(`FindTextureSlot`).
      - 공유 샘플러 `SharedWrapSampler`·`SharedClampSampler`(`FindSamplerSlot`).
      - 장면 공유 상수(View·Scene — `SharedConstantSlotMap`)와 장면 자원(`ShaderResourceMap` — RS0a pass와 같은 `MeshPassParameters`).
    - 자기 샘플러 slot은 값을 주지 않는다. 장치가 짝 텍스처의 `TextureDesc::sampler`를 쓴다(Device.h 규칙).
    - 공유 샘플러는 고정 desc를 준다: Wrap·Clamp, AnisotropicPoint, maxAnisotropy 0(장치 기본 이방성 — 33.2절 개정 235, 처음에는 선형 필터·이방성 없음).
    - 텍스처 view는 handle 표의 텍스처다. Pending·Failed 텍스처는 판정에서 이미 `Wait`·`Skip`이다(23.4절).
  - **정점 stream 배치(21.5절 location 표).** 머티리얼 pass 파이프라인 배치는 location 0(위치), 1(tangent), 2(법선), 3–6(UV 쌍 — 메시에 있는 쌍 수까지, 셰이더가 더 읽으면 마지막 쌍을 되풀이), 7(색)이다.
    - 메시에 tangent·법선이 없으면 그 메시의 머티리얼 pass 묶음은 그리지 않는다. 메시마다 Warning 한 번이다(위치 전용 depth·velocity는 그린다 — 23.5절).
    - 색이 없거나 UV가 하나도 없으면 공용 기본 stream이다.
  - **공용 기본 stream(21.5절).** 렌더러가 기본값 버퍼 하나를 둔다. 정점 하나에 흰색 `UByte4Unorm`(location 7)과 0 `Float4`(location 3)를 담은 stride 20 배치다. 필요한 메시 정점 수까지 2의 거듭제곱으로 늘리고, 옛 버퍼는 Retire한다. stride 0은 Graphics 정점 배치 검사가 받지 않는다(`DeviceTypes.cpp` — `stream.stride == 0` 거부, GLES에는 stride 0 상수 속성도 없다).
  - **파이프라인 키**는 (pass, 머티리얼 id·revision, 컬, 메시 배치 서명, 깊이 상태)다.
    - 깊이 상태: prepass 켬이면 base pass는 쓰기 없이 `GreaterEqual`, early pass 마스크 머티리얼만 `Equal`이다. 끔이면 쓰기와 함께 `GreaterEqual`이다. 머티리얼 depth pass는 쓰기와 함께 `GreaterEqual`(위치 전용 depth와 같다).
    - 블렌드는 불투명(쓰기 마스크 RGBA)이다.
  - **그래프 순서.** prepass 켬: depth prepass(위치 전용 → 머티리얼 depth, 한 그래프 pass 안 두 그리기 목록) → velocity → base pass(장면 색 Clear, 깊이 Load 읽기 전용) → HZB. 끔: base pass(깊이 Clear·쓰기) → velocity → HZB.
  - **장면 색.** `RendererSceneOutput::sceneColor`(`RendererSceneColorFormat` = `RGBA16Float`, clear (0, 0, 0, 0))다. view 사각형만 그린다(depth와 같은 viewport·scissor).
  - **머티리얼 자원 수명(리뷰 반영).** 장면 여럿을 한 그래프에 기록하면 앞 장면 기록 뒤 다음 장면 packet이 머티리얼을 바꾸거나 지울 수 있다(머티리얼 표는 장면 공용). 그래서 바뀐(revision)·빠진 머티리얼의 GPU 자원(지도·상수 버퍼)은 바로 놓지 않고 놓을 목록에 옮긴 뒤, Renderer 프레임 번호가 넘어간 다음 `AddScenePasses`에서 놓는다(그 프레임 그래프는 실행됐다). 목록 용량은 옮기기 전에 확보한다(못 하면 그 프레임에는 옮기지 않는다). 공용 기본 stream을 늘릴 때 옛 버퍼 handle은 `retired`로 넘기고 주인이 그래프 실행 뒤 회수한다.
  - **실패 로그.** 머티리얼 준비 실패는 revision마다, 그리기 기록 실패(텍스처 import 등)는 머티리얼 revision마다, 정점 배치 실패는 메시마다, 기본 stream 생성 실패·머티리얼 할당 실패는 다시 성공할 때까지 한 번이다.
  - **공유 샘플러 필터.** UE `FSharedSamplerState`는 World 텍스처 그룹의 필터·최대 이방성(기기 프로필)을 쓴다(`SceneManagement.cpp:1393–1408`). 처음에는 텍스처 그룹 설정이 없어 Trilinear·이방성 없음으로 고정했다. 33장(개정 235)에서 World 그룹 값 AnisotropicPoint와 장치 기본 이방성(`render.max_anisotropy`)으로 바꿨다(`MaterialSharedSamplerDesc`). 실행 중 텍스처 그룹 표는 19장 RN-TF1이다.
  - **self-test 4부 구현(RS0b3c).** `Programs/Sandbox/Private/MaterialSceneSelfTest.cpp`.
    - 시험 콘텐츠 쿠킹의 엔진·Project 셰이더 집합은 쿠킹 셰이더 호스트(`CookedSelfTestShaders::TestContent`)로 연다. 이 호스트는 서비스가 아니라 Renderer 모듈 Startup이 하는 렌더러 공유 상수 slot(View·Scene) 등록을 직접 한다(빠지면 `AddScenePasses`가 InvalidArgument).
    - 머티리얼·텍스처는 엔진(`EngineAssetsSubsystem`, 쿠킹 루트 지정)의 `AssetManager::LoadBlocking`으로 읽는다. 텍스처는 `MakePlatformTextureSource` → `PrepareCookedTexture` → 장치 생성으로 lane 없이 올린다.
    - 메시는 내장 cube·plane 정점(위치·UV)에 tangent·법선 Byte4Snorm stream을 붙이고, 색은 공용 기본 stream이다.
    - 장면 D(3 × 3 격자, 300 cm 앞, 256 × 256): 상수 cube, 텍스처 plane, 마스크 plane, 양면 머티리얼 뒷면, 단면 머티리얼 뒷면(안 보여야 함), 공유 wrap 샘플러 plane, WPO cube, PDO cube, 공유 clamp 샘플러 plane. 공유 샘플러 머티리얼 둘(M_SharedSampler·M_SharedSamplerClamp)은 UV × 2로 표본해 wrap(사분면 반복)과 clamp(가장자리 texel 연장)가 다른 그림이 된다.
    - 장면 B(M_UnlitTexture plane)를 같은 그래프에 장면 D 뒤에 기록한다. 둘째 프레임에서 B packet이 M_UnlitTexture의 텍스처를 교체 체커(T_MaterialCheckerAlt)로 바꾼다. 둘째 프레임 장면 D는 옛 체커로(머티리얼 GPU 자원 놓기 지연), 셋째 프레임 장면 D는 새 체커로 그려져야 한다.
    - CPU 참조는 내장 메시 삼각형 광선 교차(앞면 판정, 양면, 마스크 clip 0.3333, WPO +20 cm)와 사분면 텍스처 값이다. 텍스처 사분면 경계·가장자리 한 texel 안(clamp는 사분면 경계만)과 id 경계는 안쪽 대조에서 뺀다. 대신 보이는 영역(인스턴스 × 사분면)마다 안쪽 대조 픽셀이 6 이상이어야 하고, 뺀 경계 픽셀 가운데 어긋난 비율이 10% 이하여야 한다(한 픽셀 밀린 래스터를 잡는다).
    - PDO 깊이는 셰이더 정의(UE `PODM_CAMERAVECTOR`)대로 view z가 offset × cos(광선과 시선 방향 사이 각)만큼 늘어난다.
    - 발견·수정: Vulkan에서 텍스처 머티리얼 파이프라인이 단계 연결 검사에 걸렸다. SPIR-V PS 입력 location의 구멍 때문이며, ShaderSystem 개정 74로 연결 규칙을 backend별로 나눴다. 그리기 기록 실패 로그에는 실패 단계·오류·연결 실패 이유를 담는다. 리뷰에서 텍스처만 바꾼 머티리얼 갱신이 revision을 올리지 않는 결함을 찾아 고쳤다(단위 시험 `RenderMaterial_TextureSwapBumpsRevision`).
  - **정점 배치 함수.** `BuildMaterialVertexLayout`(`Renderer/MaterialVertexLayout.h`)은 순수 함수다(단위 시험 `MaterialVertexLayout_*`: 메시 stream, UV 되풀이, 기본 stream, 정점 수 없음·tangent 없음·표 밖 location).

### 23.6 RS0b5 — 엔진 기본 머티리얼 대체(21.4절)

- 대체 대상(머티리얼 단위 — section 판정 `Skip`): section 머티리얼 없음(null id), 미지원(`RendererSupportsMaterial` 거짓·컬렉션 사용), 묶음 불완전, 머티리얼 텍스처·상수 자원 Failed. `Wait`(자원 Pending)는 대체하지 않고 그리지 않는다. RS0b5부터 `Skip` section은 모든 pass를 기본 머티리얼로 그린다(위치 전용 depth·velocity는 기본 머티리얼의 양면 여부로 컬을 정한다).
- 기본 머티리얼(머티리얼 세션 rocks-55와 합의 2026-12-01): one-sided·Opaque·Unlit, emissive = 월드 좌표 100cm 격자(UE WorldGridMaterial 성격 — 검은 표면 금지). lit pass(RS2)가 생기면 DefaultLit로 바꾼다. 격자는 머티리얼 문맥 값 `WorldPosition`(`MaterialContextWorldPosition(c)` → 문맥 칸 `worldPosition`, MaterialDouble3 — `Engine/Shaders/Private/Material/MaterialContext.rsh`)을 읽으므로, base pass(RS0b3)는 `MATERIAL_SUPPLY_VERTEX 1`을 정의하고 픽셀 문맥의 `worldPosition`(LWC — translated world position과 view의 tile·offset으로 채움)과 `translatedWorldPosition`을 정점 보간으로 채운다. 공급하지 않으면 기본값 0이라 격자가 한 색이 된다(MD15 — 오류 아님, 그래서 시험으로 고정: 격자 두 칸의 색이 다르다).
- 기본 머티리얼 에셋 들어옴(머티리얼 EC4 push 32c6d80cf): `<Material/EngineMaterialIds.h>` `rocks::EngineDefaultSurfaceMaterialId`(740a1bef-3301-4c55-bd57-1e11ac78a5f3) = `/Engine/Materials/M_DefaultSurface`, `Engine/Config/EngineContent.json5` 필수 항목이라 모든 쿠킹에 든다(EC3 완결 검사 통과 — D3D12_SM6). 시험 머티리얼 원본은 `.rmaterial`(임포터 `material_source`, MaterialSystem 4.7절 — 예: `Engine/SourceArt/Materials/M_DefaultSurface.rmaterial`)로 쓴다.
- 기본 머티리얼은 고정 AssetId `EngineDefaultSurfaceMaterialId`(AssetSystem 10.4 EC4 — 상수와 `EngineContent.json5` 항목 대조 시험)이고 게임 lane이 엔진 시작 gate에서 로드를 끝낸 뒤 첫 packet에 `engineDefaultMaterial` 머티리얼로 보낸다(렌더러 lease — 표에서 지우지 않는다). 대체가 필요한 그리기가 생겼는데 기본 머티리얼이 표에 없거나 base pass 묶음이 불완전하면 Fatal이다(EC3의 쿠킹 완결 검사를 통과한 결과와 시작 gate를 지킨 게임 쪽에서는 일어나지 않는다 — 21.4절).
- 시험: 대체 넷과 `Wait` 비대체(판정 함수 단위 시험), 기본 머티리얼 없음의 Fatal 판정(판정 함수 — death test·probe 대화상자 금지).
- **구현(개정 36).**
  - 판정 함수 `ChooseSectionMaterial(own, engineDefault, hasContext)`(`Renderer/RenderMaterialTable.h`, 순수 함수) → `SectionMaterialChoice`:
    | section 머티리얼 | 기본 머티리얼 | 결과 |
    |---|---|---|
    | `Draw` | — | `Own` |
    | `Wait` | — | `Wait`(그리지 않음) |
    | 없음(null·표에 없음) 또는 `Skip` | `Draw` | `EngineDefault` |
    | 〃 | `Wait` | `Wait` |
    | 〃 | 없음 또는 `Skip` | 문맥 없으면 `Wait`, 있으면 `MissingDefault` |
  - `SceneChangeList::engineDefaultMaterial`(null이면 그대로): 같은 packet의 머티리얼 추가 뒤 `RenderMaterialTable::SetEngineDefault`가 받는다. 표가 사용자 하나를 잡아 그 머티리얼은 지워지지 않는다(바꾸면 옛 것의 사용자를 놓는다). 살아 있지 않은 id는 계약 위반(Log Error, 그대로)이다. 바꾸면 그 id를 바뀐 목록에 넣어 `Skip` section이 있는 행을 다시 만든다. 기본 머티리얼의 판정이 바뀔 때도 같다(`ApplyMaterialChanges`가 기본 머티리얼 id를 `Skip` section의 사용으로 본다). `releaseEngineDefaultMaterial`이 참이면 같은 packet의 머티리얼 제거 바로 앞에서 그 사용자를 놓는다(`ReleaseEngineDefault`, 2026-12-22 — lane은 도는데 연결이 먼저 사라지는 에디터 셸 종료에서만 쓴다. 모든 장면이 빠진 뒤 보낸다).
  - `RenderScene` section 상태는 section 머티리얼 자신의 판정·원인에 `choice`를 더한다. 대체한 section의 그리기 항목은 기본 머티리얼 id로 만들고 컬·material depth 여부도 기본 머티리얼 것이다. 상태가 바뀔 때 `EngineDefault`는 Warning("drawn with the engine default material"), `MissingDefault`는 Error 로그다. 장면은 `MissingDefault` section 수를 센다.
  - 리뷰 반영(개정 38): 판정 문맥을 붙이거나 떼면(`SetContext`) 다음 적용에서 모든 장면의 모든 행을 다시 만든다(문맥 유무가 머티리얼 없는 section의 `Wait`·`MissingDefault`를 가른다 — 빠지면 Fatal 검출이 조용히 빠진다). 기본 머티리얼은 교체만 있고 해제는 없다(렌더러 전역 — 월드를 내려도 남고 표와 함께 사라진다). 게임 lane은 기본 머티리얼을 **어느 장면이든 렌더러에 처음 적용되는 packet**에 싣는다(렌더러 전역이라 다른 장면 packet에 실으면 앞 장면 적용이 Fatal). Project 셰이더 집합 교체(감시 재컴파일)는 아직 없다 — 생기면 새 집합을 모두 연 뒤 문맥을 바꿔 그 사이 기본 머티리얼이 `Incomplete`로 판정되지 않게 한다.
  - `Renderer::ApplyFrame`은 머티리얼 변경을 반영한 뒤 어느 장면이든 `MissingDefault` section이 있으면 `Log::Fatal`이다(쿠킹 완결 검사와 시작 gate를 지킨 게임에서는 일어나지 않는 계약 위반 — 21.4절). 판정 시험은 함수 단위로만 한다.
  - self-test 4부: 장면 D 뒤에 머티리얼 없는 plane 벽(카메라 앞 550 cm, 격자 칸 경계를 피한 x)을 두고, 첫 packet이 `M_DefaultSurface`를 추가하며 `engineDefaultMaterial`로 보낸다. CPU 참조는 월드 위치 격자 parity(`floor(x/100)+floor(y/100)+floor(z/100)` 짝수 0.2, 홀수 0.5)이고 격자선 근처는 경계로 뺀다. 두 색이 모두 나와야 한다(MD15 — 월드 위치를 공급하지 않으면 한 색). 벽이 배경을 채우므로 PDO 깊이 확인도 id 경계(이웃 8 픽셀)를 뺀다(전에는 배경 깊이 0이 가장자리 덮임 차이를 가렸다). 결과: 장치 6개 PASS, GLES NOT RUN.

### 23.7 RS0b4 — 화면 연결

- **Renderer lane 처리기.** `RendererLaneProcessor`(Renderer 모듈, `RenderLaneProcessor` 구현): `OnLaneStart`에서 `EngineRenderResources`(Engine·Project)·`PipelineCache`·`GraphResourcePool`·`RendererGpu::Open`, 프레임마다 `RenderFrameFunction`으로 `ApplyFrame`(장면마다)·`UploadScene`·`AddScenePasses`·tone map·UI 덧그리기(`LaneUiRenderer`, Load)·present, `OnLaneStop`에서 `Close`(handle은 lane Retire). 직전 HZB 등 `retired`는 그래프 실행 뒤 lane Retire.
- **게임 lane 송신(CR12 최소).** `WorldIntegration`의 `RenderSceneSender`: 월드마다 `RenderSceneId`, 프레임 끝에 `StaticMeshComponent`의 등록·이동·해제·머티리얼 바뀜을 `SceneChangeList`로 모아 `RendererFramePacket`(view는 플레이어 카메라)으로 보낸다. 컴포넌트 렌더 상태 dirty(`MarkRenderStateDirty`)를 쓴다. 머티리얼은 머티리얼 에셋마다 `RenderMaterialId` 하나(로드된 에셋 표 — 사용자 수로 제거, 제거 뒤 GPU 완료까지 artifact lease 유지), 파라미터 값과 artifact 참조를 보낸다(상수 평가는 렌더 lane — 결정 RB1).
- **메시 GPU 업로드.** `MakeStaticMeshRenderDesc(lod, bulkBuffer)`(22.2절)와 게임 lane `PostResource` 업로드(`TextureRenderCache`와 같은 방식 — 결정 RA7): 메시 에셋마다 bulk 버퍼 handle 하나, 컴포넌트가 고른 LOD마다 하나씩이다(LOD 선택은 [EngineRuntime 30.9절](../EngineRuntime/30-MeshComponents.ko.md)).
- **TestContent 메시(선행).** TestContent에 StaticMesh 에셋(cube·plane — 법선·tangent 포함, 메시 임포트 경로로 쿠킹)을 더한다. 임포트 도구가 없으면 메시 세션에 요청한다.
- **Sandbox.** `--engine`의 `ScreenRenderer` 장면을 Renderer 처리기로 바꾼다(UI 덧그리기·capture는 유지). 시작 레벨에 TestContent 메시·머티리얼을 둔다.
- **기준 영상 (d).** D3D12·Vulkan·GLES 미리보기 Unlit 장면을 기준 PNG와 대조(채널 ±8, 2% — RenderBase 8절). 기준 영상은 D3D12로 만들고 사람 확인 뒤 커밋한다(사람 확인 항목은 마지막에 한꺼번에).
- **나눔(개정 37).** RS0b4a 메시 변환·업로드 캐시 → RS0b4b 장면 송신기 → RS0b4c lane 처리기 → RS0b4d Sandbox 연결(TestContent 메시 — rocks-43에 요청함 2026-12-04) → RS0b4e 기준 영상. a–c는 에셋 없이 단위 시험으로 닫는다.
- **RS0b4a 구현 — 끝(2026-12-04, 시험 `WorldIntegration_StaticMeshRenderDesc*`·`WorldIntegration_StaticMeshRenderCache*`).** 캐시 항목 표시 값은 `StaticMeshRenderInfo`(상태·오류·버퍼 handle·desc·section 머티리얼 slot)다.
  - `MakeStaticMeshRenderDesc(lod, bulk, bounds, out)`(`WorldIntegration/Meshes/StaticMeshRenderDesc.h`): 쿠킹 LOD 하나와 그 덩어리 전체를 담은 버퍼(`RenderBufferRef`)로 `StaticMeshRenderStreams`(stream 칸 8·section 표·`RenderMeshDesc`)를 채운다. desc의 span은 `out` 안을 가리킨다(옮기지 않는다).
    - location 0 위치(Float3 필수), 1 tangent·2 법선(tangentBasis 한 stream의 두 원소 — Byte4Snorm stride 8 offset +0·+4, Short4Snorm stride 16 offset +0·+8), 3–6 UV 쌍(texCoords 원소마다 — Half4·Float4는 두 채널, 마지막 Half2·Float2는 한 채널), 7 색(Bgra8Unorm·UByte4Unorm, 없으면 생략).
    - index 형식은 `IndexFormatFromNumber(lod.indexFormat)`, section은 `{firstIndex, triangleCount × 3}`(LOD section 순 — 인스턴스 section 머티리얼 순서와 같다), `texCoordCount`는 채널 수, `vertexCount`는 LOD 값, bounds는 메시 확장 bounds(`StaticMeshExtendedBounds`).
    - 거부(InvalidArgument — 쿠킹 계약 위반): 위치 형식이 Float3가 아님·tangentBasis 형식 밖·UV 원소 형식 밖·UV 쌍 5개 이상·홀수 채널 원소가 마지막이 아님·색 형식 밖·index 형식 번호 밖·section 없음·stream 구간이 덩어리 밖. 같은 규칙의 쿠킹 쪽 검사(`ValidateStaticMeshRenderData`)를 지난 데이터는 걸리지 않는다.
  - `StaticMeshRenderCache`(`WorldIntegration/Meshes/StaticMeshRenderCache.h`): `TextureRenderCache`와 같은 수명·상태(Loading → Uploading → Ready/Failed, 사용자 수, 통지 대조, Shutdown). 메시 에셋마다 LOD 0 덩어리를 bulk에서 읽어 `RenderBlob`으로 복사하고 버퍼 handle을 예약해 `PostResource(CreateMeshBufferOnLane)`로 올린다(Vertex|Index 용도 버퍼 하나). desc는 `Find`가 돌려주는 항목이 갖는다(handle 자리를 가리킨다). 렌더 메시 id는 송신기(RS0b4b)가 정한다.
  - 버퍼 생성 lane 작업 `CreateRenderBufferOnLane`(`RenderBase/RenderBufferUpload.h`): `{RenderHandle, BufferDesc, RenderBlob}`을 받아 장치 버퍼를 만들고 handle에 잇거나 Failed로 바꾸고 통지한다(텍스처 작업과 같은 통지 규칙).
- **RS0b4b 설계(개정 39, 조사 2026-12-04).** 엔진 쪽 사실: Render 시스템 상태를 만드는 컴포넌트가 아직 없고, 변환 변경은 Render 상태를 통째로 다시 만들며(`PropagateTransformUpdated` → `MarkSystemStateDirty(Render)` → 다음 PreRender에 파괴+생성), 형식별 컴포넌트 순회와 엔진 시작 gate가 없다. 그래서 UE 구조(`UPrimitiveComponent::CreateRenderState_Concurrent`·`SendRenderTransform_Concurrent`·`MarkRenderTransformDirty`)대로 다음을 둔다.
  - **변환은 다시 만들지 않고 프레임 끝에 한 번 보낸다.** `SceneComponent::PropagateTransformUpdated`는 Render 상태를 dirty로 만들지 않고 `OnTransformUpdated`만 부른다(UE `UpdateComponentToWorld` → `MarkRenderTransformDirty` — 상태를 다시 만들지 않음). 프리미티브는 "변환 dirty" 표지만 세우고, 값은 `BuildPacket` 때 컴포넌트의 최종 월드 행렬에서 읽는다(UE `DoDeferredRenderUpdates_Concurrent` → `SendRenderTransform_Concurrent` — 한 프레임 여러 이동은 항목 하나). 같은 프레임에 다시 만들기가 있으면 그것이 이긴다. 대기 목록(아직 추가 전)의 변환 갱신은 무동작이다(추가 때 최종 변환을 읽는다). 가시성·메시·머티리얼 바뀜은 Render 상태 dirty다(UE `SetVisibility`·`SetHiddenInGame`·`SetStaticMesh`·`SetMaterial` → `MarkRenderStateDirty`). Render 상태를 쓰는 컴포넌트가 아직 없어 바뀌는 동작은 없다. 순간 이동한 물체의 velocity는 `MeshComponent::ResetSceneVelocity`가 지운다(53.4절 FU4 — UE `UPrimitiveComponent::ResetSceneVelocity`).
  - **`StaticMeshComponent` Render 상태**(오디오 `AudioComponent`·`AudioWorldSubsystem`과 같은 틀): `WantsSystemState(Render)`, `CreateSystemState(Render)` → 보이면(UE `ShouldComponentAddToScene` — `IsVisible()` 그리고 게임에서 숨김 아님) `RenderSceneSubsystem::AddPrimitive(this)`, `DestroySystemState(Render)` → `RemovePrimitive`, `OnTransformUpdated` → `MarkTransformDirty`, 메시 준비 통지(`ApplyLoadedMeshInfo`)·`SetStaticMesh`·`SetMaterial`은 Render 상태 dirty(다시 만들기).
  - **`RenderSceneSubsystem`**(WorldIntegration `WorldSubsystem`, 월드마다 `RenderSceneId` 하나): 프리미티브 표(컴포넌트 handle → `RenderInstanceId` slot·세대), 쌓인 변경(추가·제거·변환), 메시 에셋 → `RenderMeshId`(`StaticMeshRenderCache` 사용자), 머티리얼 에셋 → `RenderMaterialId`(`MaterialRenderCache` 사용자). 인스턴스는 메시 기술이 있고(Uploading·Ready) 모든 section 머티리얼이 정해졌을 때(Ready, 또는 null — 로드·해석 실패도 null로 바꾸고 Warning, 렌더러가 기본 머티리얼로 대체) 추가한다. **UE와 다른 점**(결정 표): UE는 머티리얼을 기다리지 않고 proxy를 만들어 준비 전에는 기본 머티리얼로 그리지만, Rocks는 렌더러 머티리얼 표가 살아 있는 id를 요구하므로 정해질 때까지 그 인스턴스를 넣지 않는다. 대기가 `RenderSceneLongWaitFrames` 프레임을 넘은 프리미티브는 한 번 Info로 보고한다.
  - **변경은 받아들여질 때까지 쌓는다.** 변경 목록은 `SubmitFrame`이 성공한 packet에 실렸을 때만 비운다(실패·건너뛴 프레임은 다음 packet에 다시 싣는다). 메시·머티리얼 Release(handle Retire·lease 놓기)는 그 `meshRemoves`·`materialRemoves`를 실은 packet 뒤에 게시한 lane 표지(`PostMarker`)가 도달한(`IsReached`) 뒤에 한다(UE `FScene::RemovePrimitive` 뒤 fence와 같은 자리). id 재사용(세대 올림)도 그 뒤다.
  - **section 머티리얼**: section → 메시 slot(`StaticMeshRenderInfo::sectionMaterialIndices`) → 컴포넌트 override(`OverrideMaterial(slot)` — 비어 있지 않으면) 또는 메시 slot 머티리얼(`StaticMesh::materialSlots[slot].material` — 비면 null). UE `UStaticMeshComponent::GetMaterial`과 같은 순서다.
  - **`MaterialRenderCache`**(WorldIntegration, 게임 lane — 텍스처 캐시와 같은 수명·사용자 수): 머티리얼 에셋(Material·MaterialInstance)마다 lease, `ResolveMaterialInstanceParameters`(루트 artifacts·override 반영 parameters·parameter별 텍스처 handle)로 `RenderMaterialDesc`를 만든다. **텍스처 표는 parameter 단위다**(UE `FMaterialRenderProxy::GetTextureValue(ParameterInfo)`): 루트 `referencedTextures` 순 handle 뒤에 override 텍스처를 덧붙이고, 캐시가 가진 parameters 사본에서 override된 parameter의 `texture` 참조 번호만 덧붙인 번호로 고친다(쿠킹이 같은 텍스처를 한 자리로 합치므로 루트 자리를 바꾸면 다른 parameter·상수 샘플까지 바뀐다). `referencedTextureCount`는 이 표의 크기다. override 종류가 다르면 Error 로그 후 그 parameter만 루트 텍스처다(UE `ValidateTextureOverrides`). **MS7a2(개정 42, 머티리얼 rocks-55 요청):** 표의 기본 칸은 루트 `referencedTextures`가 아니라 artifact 주인의 번호 공간(`ResolveMaterialReferenceTables` — 루트 ++ 사슬의 `layerTextures`)이고, `parameterCollectionCount`도 합친 `layerCollections` 크기다(레이어 변형 artifact의 번호가 루트 크기를 넘는다). 텍스처는 `TextureRenderCache`로 올린다. Resolve 오류면 Failed(장면 쪽 null — Warning).
  - **엔진 기본 머티리얼**: 렌더 연결이 시작할 때 `MaterialRenderCache`로 `EngineDefaultSurfaceMaterialId`를 요청하고 Ready 전에는 장면 packet을 보내지 않는다(엔진 시작 gate가 생길 때까지의 대용). Failed면 `Log::Fatal`이다(쿠킹 필수 항목 — RS0b5 MissingDefault와 같은 계약 위반). 각 월드의 첫 packet과 렌더러를 새로 만든 뒤(연결 세대가 바뀐 뒤) 첫 packet에 `engineDefaultMaterial`을 싣는다(같은 id 반복은 무동작). 게임 쪽 Ready여도 렌더러 판정은 텍스처 Pending이면 Wait다 — Wait는 대체하지 않고 Fatal도 아니다(23.6절 판정 표).
  - **송신**: 렌더 연결(`RenderSceneConnection` — 캐시 셋·lane·view 공급 함수)이 프레임 끝(`EngineLoopHooks::EndFrame`)에 `Update`(캐시 통지·Update, 표지 도달한 Release 처리) → 월드마다 `BuildPacket(arena, packet)`(쌓인 변경을 프레임 arena로 복사) → `SubmitFrame` 성공이면 변경을 비우고 Release 대기 항목에 표지를 단다. view는 연결이 받는 공급 함수가 채운다(WorldIntegration은 Gameplay를 모른다 — Sandbox가 플레이어 카메라를 넘긴다). view 시간은 연결이 공급 함수를 부르기 **전에** 월드 시계로 채운다(UE `UWorld::GetTime()` → `SceneView.cpp:2891–2893`): `time` = `GameClock::GameTimeSeconds()`(pause·time scale 적용 — UE `GameTime`), `realTime` = `UnscaledTimeSeconds()`(UE `RealTime`), `deltaTime` = `LastStep().unscaledDeltaSeconds × TimeScale()`(UE `DeltaWorldTimeSeconds` ← `UWorld::DeltaTimeSeconds` — 시간 배율 적용, pause에도 흐른다: UE LevelTick.cpp는 pause에 `TimeSeconds`만 멈춘다. 그래서 pause 중에도 자동 노출이 적응한다). 공급 함수는 카메라·화면 칸만 채우고, 시간을 고정하려는 호출자(시험)만 덮어쓴다. 이 채움이 없으면 머티리얼 Time·Panner·Rotator가 0에 멈춘다(머티리얼 개정 103에서 바로잡음 — 그 전에는 Sandbox 쇼케이스 애니메이션이 모두 멈춰 있었다).
  - 렌더러 메시 상태 로그: 버퍼 Pending은 스트리밍 중 정상이라 Info, Failed는 Error다.
  - **구현 나눔(개정 40).** RS0b4b1(push c16718a51): World 변환 규칙, `MaterialRenderCache`, `BuildMaterialTextureTable`(parameter 단위 표 — 시험 `WorldIntegration_MaterialTextureTableIsPerParameter`). RS0b4b2: 아래 구조.
    - **메시·머티리얼 id는 연결이 정한다**(렌더러 메시·머티리얼 표는 렌더러 전역 — 월드마다 정하면 두 월드가 같은 머티리얼을 각자 추가해 AlreadyExists). `RenderSceneConnection`이 에셋 → `RenderMeshId`·`RenderMaterialId` 표(모든 월드의 사용자 수, 보냄 표지, Release 대기)를 갖고, 월드 `RenderSceneSubsystem`은 프리미티브와 인스턴스 id만 갖는다. 한 프레임의 packet은 월드 순서이며 전역 추가(메시·머티리얼)는 첫 packet, 전역 제거는 마지막 packet에 싣는다(인스턴스 제거 뒤 — 렌더러 적용 순서 23.4절).
    - 연결의 자원 접근은 `RenderSceneResources` 인터페이스(메시·머티리얼 Acquire·Release·Find)로 둔다. 실제 구현 `RenderSceneCaches`가 `StaticMeshRenderCache`·`MaterialRenderCache`를 갖고, 시험은 가짜 구현으로 장면·연결 규칙을 본다.
    - 메시 slot 기본 머티리얼 에셋 id는 메시마다 불변이라 공유 `StaticMeshLoadInfo::renderSlotMaterials`에 둔다(물리 슬롯 재질과 같은 읽기 자리). 컴포넌트 `RenderMaterial(slot)` = 런타임 머티리얼, override 에셋(비어 있지 않으면), 그 값 순이다(지형 14.4.2).
    - 연결은 엔진 서브시스템 `RenderSceneEngineSubsystem`이 들고(호스트가 `Attach`), 월드 서브시스템은 `Initialize`에서 그것을 찾아 연결에 등록한다(없으면 렌더 없음 — 무동작).
    - **구현 리뷰 반영(개정 41).** (1) `BuildFrame`은 모든 월드의 `Prepare`를 먼저 돌린 뒤 전역 추가를 정한다(같은 프레임에 준비된 인스턴스가 추가되지 않은 메시를 가리켜 영영 안 보이던 결함). 방어로 인스턴스 추가는 메시·모든 머티리얼이 렌더러에 갔거나 이번 packet에 실린 것만이다(`IsMeshSendable`·`IsMaterialSendable`). (2) lane 처리기는 `removedScenes`를 packet보다 먼저 적용한다(`RendererLaneScenes::Record`). 월드가 없어도 전역 제거가 쌓이면 관리용 장면(index 0) packet 하나로 보낸다. (3) `BuildFrame`과 `Commit` 사이의 프리미티브 제거·자원 놓기는 Fatal이다(계약 — 호스트 흐름에서 그 사이에 게임 코드가 돌지 않는다). (4) 머티리얼 요청 실패 Warning, 기본 머티리얼을 `RenderSceneLongWaitFrames` 넘게 기다리면 Info 한 번. (5) 가시성은 `SceneComponent::IsVisible`(visible·게임 World의 hiddenInGame)이다 — 액터 숨김 표지는 Rocks에 아직 없다.
    - **RS0b4c — 렌더 lane 도우미 `RendererLaneScenes`**(Renderer 모듈): Renderer·RendererGpu를 갖고 `Open`(RendererGpu Open + 머티리얼 문맥) → 프레임마다 `Record(device, handles, graph, cache, lane 프레임 번호, packets, removedScenes, outputs, retired)`(사라진 장면 먼저, packet마다 적용·업로드·장면 pass, 한 장면 실패는 Log Error 후 계속) → `Close`. tone map·UI·present는 처리기(Sandbox `ScreenRenderer`) 몫이다(설계 초안의 별도 `RendererLaneProcessor` 대신 — UI 덧그리기가 같은 그래프여야 한다). 텍스처 크기는 머티리얼 기술이 싣는다(53.4절 FU4).
    - **RS0b4d — Sandbox 연결(개정 43, 끝 2026-12-04).** 
      - `ScreenPacket`에 `scenes`·`removedScenes`를 싣는다. `ScreenRenderer`는 `RendererLaneScenes`를 lane 시작에 열고(못 열면 Warning 후 내장 장면), 장면 색이 나오면 그것을 tone map한다(없으면 내장 장면). 그래프 실행 뒤 장면 도우미의 handle을 lane Retire한다. 통계 `rendererSceneFrames`.
      - `ScreenHost::AttachRenderScenes(connection, caches)`: 통지를 캐시에도 넘기고, 프레임마다 캐시 Update → 연결 Update → `BuildFrame`(view = 플레이어 카메라) → `SubmitFrame` 결과로 `Commit`.
      - `EngineHost`: 엔진 서브시스템 목록에 `RenderSceneEngineSubsystem`, 렌더 lane과 텍스처 목록이 생긴 뒤 `RenderSceneCaches`·`RenderSceneConnection`을 만들어 화면·엔진 서브시스템·이미 있는 월드에 붙인다. 종료 hook은 장면 캐시를 텍스처 목록보다 먼저 끝낸다.
      - 월드가 연결보다 먼저 생기면(엔진 초기화 뒤에 lane을 연다) `AttachConnection`이 이미 등록된 정적 메시 컴포넌트의 Render 상태를 다시 만들게 표시한다(처음에는 액터마다 64개까지였고 개정 601이 제한을 없앴다 — 45.2.1절).
      - Sandbox 기본 맵: PlayerStart 앞 400 cm에 TestContent `SM_Cube`, 바닥에 `SM_Plane`(×6)을 지연 스폰으로 둔다(Static mobility라 스폰 전에 메시를 넣는다). 시험 콘텐츠 쿠킹(`--set=asset.cooked_root=<TestContent 쿠킹>`)으로 돌리면 두 인스턴스가 엔진 기본 머티리얼로 그려진다(메시 slot 머티리얼이 비어 있다). 엔진 전용 쿠킹에서는 메시 로드 Warning 뒤 내장 장면이다.
      - 확인: `--engine --window --frames 240`(TestContent 쿠킹, D3D12) 무오류, `--self-test` 전체 PASS(화면·engine host 포함), `--renderer-self-test` 장치 6개 PASS. 화면 픽셀 대조는 RS0b4e 기준 영상(사람 확인)이다.
    - **RS0b4e — 기준 영상 설계(개정 44).**
      - PNG 쓰기: 런타임 공용 `RasterCodec`에 `raster::EncodePng(image, allocator, out)`(G8·GA8·RGBA8·16비트, 행 필터 0, 공용 압축 모듈 Zlib·Core CRC-32 — 디코더와 같은 모듈, 시험은 디코더 왕복).
      - Sandbox `--engine --capture=<file.png> [--capture-frame=N]`: N 프레임(기본 마지막 프레임 앞)에 화면 capture(스왑체인 마지막 내용, UI 포함 — 상태 패널은 끈다)를 요청하고 실행 뒤 PNG로 쓴다.
      - self-test `--world-screen-self-test`: TestContent 쿠킹으로 장치마다 숨긴 창 엔진을 몇 프레임 돌려 capture하고 (가) 기준 PNG(`Programs/Sandbox/TestContent/Reference/WorldScene.png`, D3D12로 만들고 사람 확인 뒤 확정)와 채널 ±8·어긋난 픽셀 2% 이하(RenderBase 8절), (나) 장치 사이 같은 기준, (다) Renderer 장면 프레임 수 > 0, (라) 검증 오류 0. 기준 PNG가 없으면 (가)는 NOT RUN이다.
      - 사람 확인 항목: 기준 PNG(바닥 plane·cube가 엔진 기본 격자로 보임).
      - **구현 — 끝(개정 45, 2026-12-04).** `raster::EncodePng`(push 0e8b8b962), `--capture <png> [--capture-frame N]`(상태 패널 끔, frames − 1번째부터 capture), 시험은 별도 플래그 대신 엔진 호스트 self-test 묶음의 `world screen`(TestContent 쿠킹이 없으면 NOT RUN, Vulkan 장치가 없으면 그 backend만 NOT RUN, capture는 `TestContent/Saved/WorldScreen-<backend>.png`). 결과: D3D12·D3D11·Vulkan 화면이 bit 단위로 같고 기준 영상과 0% 차이. 기준 영상 `Programs/Sandbox/TestContent/Reference/WorldScene.png`(D3D12 1280 × 720)은 **사람 확인 끝(2026-12-04, 사용자 — 기준 확정)**이다.
      - 발견·수정: 바닥을 z = −100(100 cm 격자 경계)에 두면 격자 parity가 부동소수 오차로 뒤집혀 가는 줄이 생겼다 — 바닥을 −60 cm로 옮겼다. Renderer 장면 도우미를 OnLaneStop에서 닫으면 그 handle Retire가 장치 WaitIdle 뒤에 처리되어 lane closure 검사가 Busy(D3D11에서 드러남) — 종료 3단계(`WaitFramesIdle`) 뒤 lane 작업으로 닫는다.
    - 호스트는 프레임 packet을 만들 때 `RenderSceneConnection::BuildPackets(arena, view 공급, out)`로 월드 packet들을 받아 자기 lane 프레임(UI와 같은 그래프 — RS0b4c)에 싣고, 제출 결과를 `Commit(accepted)`로 알린다. 받아들여지면 그 뒤 `PostMarker`를 Release 대기 항목에 단다.
  - 시험(WorldIntegration, 기록 장치·Inline lane): 컴포넌트 등록 → 메시·머티리얼 준비 전 대기 → 준비 뒤 추가 packet, 한 프레임 여러 이동 → 변환 항목 하나(다시 만들기 없음), 숨은 컴포넌트 미추가, 머티리얼 override 바꿈 → 다시 만들기(제거+추가), 해제 → 제거 packet 뒤 표지 도달 후 Release, 제출 실패 프레임의 변경이 다음 packet에 실림, 기본 머티리얼 Ready 전 packet 없음·Failed Fatal은 판정 함수 단위, 같은 텍스처를 두 parameter가 쓰는 루트에서 한 parameter override.
- **입자 행(Plume 10.18.3절 PU6c1 — Plume이 구현, PUR21).** 효과 컴포넌트(PrimitiveComponent)가 Particles 행(53.13절 FU13)을 갖는 길이다.
  - `RenderSceneSubsystem::AddParticlePrimitive(component, bounds)`: PrimitiveComponent·유효한 bounds만(아니면 InvalidArgument), 연결이 없으면 null id. 메시·머티리얼을 기다리지 않고 바로 인스턴스 id를 받는다. 행 값은 메시와 같은 공용 읽기이고 정적 조명 플래그·런타임 가상 텍스처는 싣지 않는다(virtualTextures가 있으면 Warning 한 번). 제거는 대신할 것을 기다리지 않고 바로 뺀다.
  - `SetParticleBounds`(추가 전이면 추가 값, 뒤면 `boundsUpdates` — 거부되면 다시 싣는다, null id는 무동작 성공), `ParticleInstanceOf`(추가가 갔거나 이번 packet에 실린 뒤의 id).
  - 행 자원 `SetParticleResources(primitive, Span<const ParticleResourceGroup> groups)`(PUR25 — Plume 10.21.3절 PU7e2가 렌더러별 묶음으로 바꿈, Plume이 구현): 묶음마다 `{materials, textures, meshes}`이고 묶음 번호는 groups 차례, 칸 번호는 묶음 안 목록 순이다(한 묶음의 칸 수가 바뀌어도 다른 묶음 칸 번호가 밀리지 않는다). 내용이 같은 묶음은 그대로 두고, 바뀐 묶음은 새 사용을 먼저 잡는다. 옛 묶음이 다 정해졌으면(Ready·Failed) 새 묶음의 칸이 다 정해질 때까지 묻기가 옛 묶음을 답하고(`ParticleGroupOf → {state, showsPrevious}`), 그 뒤 옛 묶음을 받아들여진 packet 다음 Prepare에서 놓는다. 메시 칸 `ParticleMeshKey{asset, lod, lease}`(정적 메시)는 연결이 World 에셋 매니저를 쓸 때 키 판이 `lease->Object()`라 메시 행과 같은 캐시 항목이고(캐시가 첫 사용 때 lease를 복제해 쥔다), 아니면 null 판으로 캐시가 스스로 요청한다. 메시 칸 상태는 Loading·Uploading → Pending, Ready, Failed(캐시 Warning만), Empty → Failed와 Warning 한 번(캐시 항목마다 — `RenderSceneConnection::ReportEmptyMeshOnce`). 행 제거·연결 바꿈이 함께 놓는다. 묻기는 묶음 인자를 받는다: `ParticleMaterialOf(primitive, group, index)`(Pending·Ready·Failed — 메시 section과 같은 판정, Ready는 머티리얼 추가가 이번 packet까지 실렸을 때만)·`FindParticleMaterial`·`FindParticleTexture(primitive, group, texture, out)`(칸 번호가 아니라 에셋으로 지금 답하는 칸에서 찾고 Ready만)·`ParticleMeshOf(primitive, group, index, ParticleMeshView&)`(Ready는 메시 추가가 이번 packet까지 실렸을 때만 — 렌더 id와 `MeshRenderInfo`, 빈 키는 Ready·null id). 모르는 묶음·칸은 Pending. BuildFrame과 Commit 사이와 공급자 안에서 바꾸면 Fatal.
  - 프레임 공급자 `RenderParticleSource::BuildParticles(arena, views, out)`와 `SetParticleSource`: 연결의 `BuildFrame`이 World마다 view를 정하고 `SetStreamingViews` 뒤, 단순 요소 앞에서 부른다(view가 없어도). 실패는 프레임 실패다. 공급자 안의 행 추가·제거·자원 바꾸기·공급자 바꾸기는 Fatal이다.
  - 공용 행 값 읽기: `BuildChanges`의 행 값을 PrimitiveComponent 몫(변환·Actor 자리·Wireframe 색·플래그·그리기 거리·custom depth·투명 정렬)과 메시 몫(WPO·뒷면·거리장 bias·가상 텍스처·정적 조명 플래그)으로 나눴다. `ActorLocationForSceneProxy`·`WireframeColorForSceneProxy`는 PrimitiveComponent 가상 함수가 됐다(기본 흰색 — UE 프록시 기본). 투명 정렬 우선순위·거리 offset은 원래 어느 행에도 실리지 않았는데 이제 모든 행에 싣는다. Render 상태 규칙은 공용 `WantsRenderScenePrimitive(PrimitiveComponent)`다.
  - 시험 `WorldIntegration_RenderSceneParticle_*`.

### 23.8 시험 요약

- RS0b1: `ShaderSet_FindsMaterialBundleEntries`·`RendererShaders_MaterialBundleCompleteness`·`RenderBase_EngineRenderResourcesOpenProjectLibrary`.
- RS0b2: Renderer 단위 시험(적용 순서 표·section 판정·모든 pass 제외·컬 분리·velocity 제외·결정성·렌더 lane 상수).
- RS0b3: self-test 4부(8장치, 장면 색 CPU 참조, 쿠킹 묶음 조회), 깊이 bit 일치(`depthPrepass` 켬·끔).
- RS0b4: 기준 영상 (d), lane·인라인 결과 동일(17장 공통).
- RS0b5: 대체 판정·Fatal 판정 시험.

### 23.9 결정(권장안 확정)

| 번호 | 결정 | 이유 |
|---|---|---|
| RB1 | 머티리얼 상수 식은 렌더 lane이 실행한다(게임 lane은 artifact 참조와 파라미터 값만) | MaterialSystem 9.3절과 같다, 텍스처 크기는 렌더 lane이 안다, 컬렉션(뒤)이 렌더 lane 블록이다 |
| RB2 | 머티리얼은 Renderer 전역 표(메시와 같다), 인스턴스가 section 순서로 머티리얼을 준다 | 장면 여럿이 공유, UE `GetMaterial(section)` |
| RB3 | base pass 깊이: prepass 켬 쓰기 없이 `GreaterEqual`(early pass 마스크 머티리얼만 `Equal`), 끔 쓰기와 함께 `GreaterEqual` | UE `CF_DepthNearOrEqual`·`MaskedInEarlyPass`(reversed-Z) |
| RB4 | section 단위 판정을 모든 pass 앞에 두고 머티리얼 단위로 대체한다(21.4절), RS0b5 전에는 모든 pass에서 빼고 Warning 한 번 | 보이지 않는 occluder 방지, 조용한 대체 없음 |
| RB5 | 장면 색 `RGBA16Float`, tone map은 화면 마일스톤 엔진 `TonemapPixel` | 후처리(RS6) 전 최소 |
| RB6 | Renderer lane 처리기는 Renderer 모듈, 게임 lane 송신은 WorldIntegration | 엔진 층 최소(렌더 쪽·월드 쪽 분리) |
| RB7 | RS0b의 velocity는 위치 전용 그대로, 마스크·WPO·PDO section은 velocity에서 뺀다(FU5 — 53.5절에서 머티리얼 velocity로 대체) | Unlit 단계, 틀린 velocity 대신 표지 |
| RB8 | 법선·tangent는 머티리얼 pass 필수, 색·UV는 공용 기본 stream | VERTEX 공급 tangent 기저, UE `FLocalVertexFactory` |

### 23.10 RS0b6 — 엔진 셰이더 집합 교체(개정 403, 구현 기록 개정 405)

머티리얼 세션 MDS-4b(원천 모드 `SandboxSource`) 보고: 공급자 경로에서 엔진 집합이 교체되면 장면 renderer가 옛 집합을 계속 쥐어 장면이 한 번도 그려지지 않는다. `RendererGpu`는 Open 때 엔진 집합 lease를 잡고 sub-pass 셰이더·지도를 그 집합 항목으로 연다. 교체된 옛 집합은 Retired라 `FindEntry`가 NotReady다(첫 증상은 매 프레임 `PrepareHzb` Error). 쿠킹 실행은 교체가 없고, 쿠킹 없는 공급자 실행은 장면 내용이 없어 지금까지 드러나지 않았다. 감시 재컴파일(엔진 셰이더 편집) 뒤에도 같다.

- **`RendererGpu::ReplaceEngineShaders(cache, engine)`.** Project 집합 교체(`ReplaceProjectShaders` — MaterialSystem 11.6절 MDS-3 세부)와 같은 자리(프레임 첫머리, 그래프 기록 전)에서 부른다.
  - 같은 집합(포인터·epoch)이면 아무 일도 하지 않는다.
  - 엔진 쪽 열기(지금 `Open`의 엔진 부분을 `OpenEngineShaders`로 뗀다)를 새 집합으로 다시 한다: 깊이·velocity·그림자·skinned·morph·Wireframe pass, Deferred 조명·반사·SSR, 안개·볼륨 안개·sky·sky light, 굴절·장면 색 복사·반투명 합성·그림자 캐시 복사, 물 합성, rect·광원 profile atlas, AO, subsurface, VCT CS, MSAA resolve다. 새 lease를 잡고 옛 lease를 놓는다.
  - 열기에 성공하면 cache에 `ReplaceSet(옛 집합, 새 집합)`을 부른다(호스트 교체가 이미 했으면 빈 일). 새 집합에도 코드가 같은 파이프라인은 남는다(PipelinePrewarm 5.2절).
  - 늦게 만드는 파이프라인은 비운다(다음 프레임이 새 집합으로 다시 만든다): HZB, light grid, 인스턴스 culling, 후처리 사슬, 메시 pass 파이프라인 표(`pipelines_`).
  - 머티리얼 GPU 자원은 모두 놓을 목록으로 옮기고 판정 문맥을 다시 건다(모든 머티리얼 다시 판정). 데칼·광원 함수 pass가 엔진 VS(`DeferredDecalVertex`·`FullscreenTriangleVertex`)를 머티리얼마다 들고 있어서다.
  - 장면별 GPU 자원(GPU Scene·history·그림자 캐시 등)은 그대로 둔다.
  - 실패(새 집합에 필요한 항목 없음·지도 실패): Error 한 줄, 새 lease를 놓고 옛 상태와 그 파이프라인을 그대로 둔다. 옛 집합은 Retired라 이미 만든 파이프라인으로는 계속 그리고, 새로 필요한 것은 만들지 못한다(PipelinePrewarm 5.2절).
- **`RendererLaneScenes::FollowShaders(cache, engine, project)`(개정 935).** 호스트가 프레임 첫머리에 `ApplyShaderUpdates` 뒤로 프레임마다 부른다. 엔진 집합을 먼저, Project 집합을 그다음에 견줘 바뀐 것만 따라간다. 열지 못한 엔진 집합은 한 번만 시도하고 다음 집합을 기다린다.
  - Sandbox `ScreenRenderer`와 `SceneLaneRenderer`(에디터 viewport·썸네일)가 같은 함수를 쓴다. 개정 934까지 `SceneLaneRenderer`는 Project 집합만 따라갔다. 에디터에서 엔진 셰이더를 다시 컴파일하면 장면은 회수된 옛 집합에 남아, 이미 만든 파이프라인으로만 그리고 새로 필요한 것은 만들지 못했다.
  - `ApplyShaderUpdates`에는 장면 캐시를 넘기지 않는다. 넘기면 새 집합을 열기 전에 옛 파이프라인이 회수되어, 여는 데 실패했을 때 그릴 것이 남지 않는다.
- **시작 직후 헛교체.** `EngineRenderResources::Open`은 공급자 revision을 열기 전에 읽는다. 아직 만들지 않은 형식이면 0인데, 공급자 계약상 처음 만든 라이브러리는 revision 1이다(`ShaderProvider::LibraryRevision` — "1부터", 감시 재컴파일은 첫 라이브러리 뒤부터). 그래서 첫 `ApplyShaderUpdates`가 같은 내용(0 job 빌드)을 revision 1로 다시 열어 교체했다.
  - 고침: 공급자 경로로 연 집합이 Ready이면 기록 revision은 max(읽은 값, 1)이다. Project 집합도 같다(첫 공급이 실패하면 0 그대로 — 첫 성공 revision을 다음 교체가 연다).
- **시험.**
  - Sandbox 장면 ES(형식 넷 — 장면 PR과 같은 꼴): M_LitConstant 상자 하나를 Lit view(Forward+·Deferred)로 프레임 셋 그린다. 1 = 쿠킹 엔진 집합이다. 2 = 같은 쿠킹 byte로 새로 연 엔진 집합으로 `ReplaceEngineShaders`를 하고 옛 집합을 Retire한다(호스트 교체와 같은 순서). 3 = 2와 같다. 2·3의 장면 pass가 성공하고(HZB·light grid·후처리·머티리얼 pass를 새 집합으로 다시 만든다) 장면 색이 1과 같다(±1). 같은 집합으로 교체하면 아무 일도 하지 않는다(로그 없음). 옛 집합 lease가 풀렸는지도 본다.
  - 단위(RenderBase): 공급자 경로로 연 `EngineRenderResources`의 첫 `ApplyShaderUpdates`가 교체하지 않는다(revision 1 기록).
  - 화면: 머티리얼 세션 MDS-4b `check_source_mode.py` 캡처(원천 모드 장면이 그려짐)는 머티리얼 세션이 다시 돌린다.
- **구현 기록(개정 405, push 3a40a8226).**
  - `RendererGpu::Open`은 Project lease를 먼저 잡고 엔진 부분은 `OpenEngineShaders`로 연다(실패하면 Project lease를 놓는다). `ReplaceEngineShaders`는 같은 함수를 새 집합으로 다시 부른다. 열린 엔진 집합 epoch는 `engineEpoch_`에 둔다.
  - 시작 직후 헛교체 고침은 `EngineShaderHost.cpp`에 있다. 첫 열기에서 읽은 revision이 0이면 1로 기록한다(`FirstProvidedShaderLibraryRevision`). Project 집합은 첫 공급이 있을 때만 그렇다.
  - 장면 ES의 "같은 집합 교체" 판정은 lease 수가 교체 전후로 같은지 본다. 파이프라인 cache 항목도 집합 lease를 잡으므로 renderer 하나만 세면(1) 틀린다.
  - 형식 넷 PASS(D3D12·D3D11·GL ES·Vulkan software): 교체한 집합·같은 집합 모두 첫 프레임과 최대 차이 0이다. 단위 시험 `RenderBase_EngineRenderResourcesFirstBuildIsNotSwapped`를 더했다.
