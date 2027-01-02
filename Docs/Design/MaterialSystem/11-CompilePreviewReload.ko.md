# 머티리얼 시스템(MaterialSystem) 설계

## 11. 비동기 컴파일·대체 머티리얼·미리보기·hot reload

### 11.1 UE 5.8 방식

| 항목 | UE 5.8 | 근거 |
|---|---|---|
| 캐시 조회 | 메모리 셰이더 맵 → 비동기 DDC 조회 → 없으면 컴파일 시작. 쿠킹 데이터이거나 컴파일할 수 없으면 셰이더 맵 없음(기본 머티리얼 사용). 기본 머티리얼 자신이 그렇게 되면 Fatal | `RE/Private/Materials/MaterialShared.cpp:2998–3219`(조회 `:3043, 3066`, 실패 `:3150–3176`) |
| 컴파일 | 번역 → 컴파일 환경 → 셰이더 맵 `Compile`. 비동기면 완성 전 복제본을 게임 스레드 셰이더 맵으로 둔다 | `MaterialShared.cpp:3714–3816` |
| 우선순위 | 동기 High, 비영속(미리보기) Normal, 그 밖 Low | `RE/Private/Materials/MaterialShader.cpp:2904–2915` |
| 동기 컴파일 | 기본 머티리얼은 항상 동기 | `MaterialShared.cpp:2351–2354` |
| 컴파일 모드 | None·Background·Synchronous, 기본 Background | `RE/Public/MaterialShaderPrecompileMode.h:6–13` |
| 그리는 동안 대체 | 셰이더 맵이 없거나 미완성이면 대체 사슬을 따라 완성된 머티리얼을 쓴다. 에디터는 이때 미뤄 둔 job을 제출한다 | `RE/Private/Materials/MaterialRenderProxy.cpp:870–893` |
| 대체 대상 | 영역 기본 머티리얼(`UMaterial::GetDefaultMaterial(Domain)`). 기본 머티리얼은 대체가 없다 | `RE/Private/Materials/Material.cpp:441–450, 555–558, 1094–1109` |
| 기본 머티리얼 에셋 | `WorldGridMaterial`(Surface), `DefaultLightFunctionMaterial`, `DefaultDeferredDecalMaterial`, `DefaultPostProcessMaterial` | `CFG/BaseEngine.ini:155–156, 219–220` |
| 편집 반영 | `PostEditChange`가 렌더 명령을 비우고 진행 중 컴파일을 취소한 뒤 다시 캐시. 미리보기 머티리얼(`bIsPreviewMaterial`)은 전역 컴포넌트 재생성을 건너뛴다 | `RE/Private/Materials/Material.cpp:5356–5438`, `ED/MaterialEditor/Private/MaterialEditor.cpp:695` |
| 갱신 문맥 | `FMaterialUpdateContext`(컴포넌트 재등록·렌더 스레드 동기·render state 재생성) | `RE/Public/MaterialShared.h:3480–3535` |
| 노드 미리보기 | 노드를 출력으로 삼은 별도 `FMaterial`·proxy. 생성 때 `CacheShaders(None)`, 갱신 때 지연 삭제 | `ED/MaterialEditor/Private/MaterialEditor.h:57, 117`, `MaterialEditor.cpp:7634–7691` |
| `UMaterialInstance` proxy의 대체 구현 | — | 미확인(열람하지 않음) |

### 11.2 컴파일 흐름(에디터)

**개정(2026-12-25):** 아래의 `CompileCoordinator`는 만들지 않는다. 편집 중 그래프는 사본 에셋으로 쿠킹하고(AssetSystem 22.10절), 셰이더는 개발 셰이더 공급자가 컴파일한다. 언제 다시 쿠킹할지는 [MaterialEditor 12장](../MaterialEditor/12-ApplyAndLiveUpdate.ko.md), 결과가 올 때까지 옛 모습을 두는 규칙은 [Strata 49장](../RocksStrata/49-AssetRefresh.ko.md)이다. 아래 순서는 처음 설계의 기록이다.

`CompileCoordinator`(EditorMaterial)가 맡는다. 계획 14.8절의 규칙(transaction revision·debounce·결과 수용 조건·취소 수명)을 구현하는 순서는 다음과 같다.
1. 편집 transaction이 끝나면 semantic hash를 다시 계산한다. 같으면(화면 편집만) 아무것도 하지 않는다.
2. debounce 뒤 번역 요청을 만든다. 입력은 그래프·Build 의존의 immutable snapshot과 미리보기 프로필이다.
3. **번역**은 메인 프로세스의 작업(WorkerScheduler)으로 한다. 번역 너겟을 먼저 찾는다. 번역은 도구·장치가 필요 없다. 걸리는 시간은 측정 MM1로 확인하고, 길면 별도 프로세스로 옮길지 정한다.
4. 번역 결과에서 job 목록(미리보기 프로필의 형식·정점 입력·pass)을 만들어 ShaderCompiler에 제출한다. 우선순위는 열린 머티리얼의 미리보기 > 선택 노드 미리보기 > 화면에 보이는 다른 머티리얼 > 백그라운드다(16절 MSR7).
5. 결과가 오면 수용 조건(세션 epoch·현재 semantic hash·프로필·compile generation)을 확인하고, 미리보기 프로필 범위의 완결성을 검사한다.
6. 통과하면 새 `MaterialShaderSet`(새 epoch)을 렌더 lane에 넘기고 프레임 경계에서 교체한다(RenderBase 9.8절, 11.5절).

### 11.3 대체 규칙

| 상황 | 그리는 것 | 표시 |
|---|---|---|
| 에디터, 처음 컴파일 중 | 영역 기본 머티리얼 | 컴파일 중 표시 |
| 에디터, 성공한 적이 있고 다시 컴파일 중 | 마지막 성공 셰이더 집합(계획 14.8절) | "현재 그래프와 다른 마지막 성공 버전" |
| 에디터, 컴파일 실패 | 마지막 성공 셰이더 집합, 없으면 기본 머티리얼 | 오류 위치(노드·핀) |
| 쿠킹 실행, 필요한 셰이더가 라이브러리에 없음(사용 대상 누락 등) | 영역 기본 머티리얼 | Development: 머티리얼·정점 입력 타입마다 한 번 오류 로그. Release: 오류 계수(진단 API)만 |
| 쿠킹 실행, 머티리얼 셰이더 집합 서명 불일치 | 영역 기본 머티리얼 | `IncompatibleCook` 진단 |
| 엔진 기본 머티리얼이 없거나 불완전 | — | 렌더 lane 시작 실패(`IncompatibleCook`, RenderBase 9.2절 완결성 검사) |

**검은 표면 금지.** 계획 11.1절대로 실패를 검은색이나 투명으로 처리하지 않는다. Surface 기본 머티리얼은 눈에 띄는 격자 무늬다(UE와 같은 성격, `CFG/BaseEngine.ini:155`).

**엔진 기본 머티리얼.**
- 영역마다 하나(Surface·DeferredDecal·LightFunction·PostProcess·UserInterface)다. **Volume은 자기 기본 머티리얼이 없다(개정 142):** UE도 MD_Volume 칸이 Surface 기본 머티리얼을 가리킨다(`RE/Private/Materials/Material.cpp:589–591`, `@todo`). Rocks에서 Volume 영역의 유일한 소비자는 렌더 볼륨 안개 voxel화(Renderer 40.5i절 VF5 — 머티리얼 타입 `VolumetricFogVoxelizePixel`, Volume 출력 albedo·extinction·emissive)이고, 쿠킹이 없거나 불완전한 Volume 머티리얼은 voxel화하지 않고 Warning 한 번이다(Surface 기본 머티리얼로 대체해도 voxel화 대상이 아니므로 UE와 결과가 같다). Volume 영역 노드·번역은 이미 있으므로 머티리얼 쪽 추가 작업은 없다. 엔진 에셋이며, 그 셰이더는 엔진 내장 셰이더 라이브러리(셰이더 시스템 12.3절)에 들어간다.
- 모든 엔진 정점 입력 타입과 모든 pass에 대해 컴파일한다(`isDefaultMaterial` 특성, 8.3절). 그래서 사용 대상 거르기를 받지 않는다. **구현(EC3, 개정 49 — AssetSystem 10.4절 결정 7):** 대상 판정은 traits `engineDefaultMaterial` 표지다(UE `bUsedAsSpecialEngineMaterial` — 목록 id가 아니라 머티리얼 속성). 묶음 원천이 그 묶음의 정점 입력을 등록부의 정점 입력 전부로 넘기고, 형식마다 완결을 검사한다: 머티리얼 셰이더 타입 전부(개발 전용 제외, 요구 기능을 형식이 갖춘 것) × 머티리얼 정점 입력 전부(정점 입력 축 타입만 — 아니면 축 없음 하나)의 조합이 `EnumerateMaterialShaderCombinations`에 모두 있어야 한다. 빠지면 그 형식은 `MaterialDefaultIncomplete`(오류, setting = 프로필 형식 번호 — 빠진 타입·정점 입력은 영어 Log)다. 셰이더는 엔진 콘텐츠 머티리얼도 Project 종류 라이브러리에 든다(UE도 엔진 콘텐츠 머티리얼을 프로젝트 라이브러리에 담는다 — AssetSystem 10.4절). Renderer 21.4절의 "머티리얼 pass 타입 넷"은 지금 등록된 타입 집합의 경우다. **머티리얼 정점 입력(개정 63):** 정점 입력 desc의 `usedWithMaterials`(UE `EVertexFactoryFlags::UsedWithMaterials`, `MakeMaterialVertexInputType`)가 참인 것만 머티리얼 조합에 든다 — `EnumerateMaterialShaderCombinations`가 나머지를 건너뛰고, 기본 머티리얼의 "정점 입력 전부"와 완결 검사도 이것만 센다. 엔진 셰이더 전용 정점 입력(RenderBase `BuiltinVertexInput` — 팩 메시용 fallback)은 머티리얼 정점 입력이 아니다(엔진 전용 쿠킹이 이 입력 때문에 `MaterialDefaultIncomplete`로 실패하던 것을 고친다 — 렌더 rocks-23 보고 2026-12-02).
- **EC4 에셋(개정 55 — AssetSystem 10.4절 EC4, 렌더 세션과 분담: 렌더러 lease·대체 경로는 Renderer 23.6절 RS0b5).**
  - EC4b: Surface 기본 머티리얼 `/Engine/Materials/M_DefaultSurface`(원본 `Engine/SourceArt/Materials/M_DefaultSurface.rmaterial` — 4.7절, 에디터 패키지 `Engine/Content/Materials/M_DefaultSurface.rasset`을 커밋). 고정 id 상수 `EngineDefaultSurfaceMaterialId`(Material 모듈 공개 헤더 `Material/EngineMaterialIds.h`)와 `Engine/Config/EngineContent.json5` 항목(path·id·type `Material`), 시험이 상수와 표 항목·저장소 에셋 id를 대조한다. 패키지 형식 판을 올려 옛 에셋을 다시 만들 때는 원본에서 같은 id로 임포트한다(`asset-import /Engine/Materials/M_DefaultSurface <원본> --asset-id=<이 id>` — AssetSystem A2g, 개정 62) — 상수와 표 항목은 그대로다(BLAKE3 전환 때 A2g 전이라 id가 740a1bef-…로 한 번 바뀌었다). 처음엔 렌더러 pass가 Unlit base pass뿐이라 Unlit이었고, lit pass(Renderer RS1d·RS2)가 생긴 뒤 **DefaultLit(`SurfaceSlab`)·Opaque·one-sided**로 바꿨다(2026-12-20 — Strata 요청, 렌더 세션과 합의 2026-12-01): diffuse albedo = 월드 좌표 100cm 격자(두 회색 0.2·0.5 — (`WorldPosition` − `VertexNormal` × 1cm) ÷ 100 → Floor → x+y+z → Frac(÷2)로 고른 Lerp, UE WorldGridMaterial 성격), 나머지 slab 입력은 기본값, `engineDefaultMaterial` 켬. 같은 id로 다시 임포트한다(`asset-reimport`). 월드 위치 공급은 base pass가 맡는다(`MATERIAL_SUPPLY_VERTEX`, 픽셀 문맥 `worldPosition` — Renderer 23.6절).
    - **면 안쪽으로 1cm 미는 이유(개정 194 — Strata 보고).** 축에 수직인 면이 칸 경계(윗면이 z = 0인 바닥 등)에 정확히 놓이면, 그 축의 Floor가 픽셀마다 위치 오차로 두 칸을 오가 가로 줄무늬가 생겼다. 격자에 맞춰 놓는 에디터에서 흔한 자리다. 법선 반대쪽으로 밀면 그 축만 경계에서 떨어지고, 면 위의 격자선은 움직이지 않는다. 고정값을 더하는 방법은 면 위의 격자선까지 옮기고, 법선 축을 빼고 세는 방법은 기운 면에서 축을 고르는 문턱이 필요해 쓰지 않는다. 1cm는 원점에서 먼 곳의 Double offset 오차(tile 끝에서 약 0.06cm)보다 넉넉히 크다. 시험 `BakeDefaultSurface_*`(Ignis 해석기)가 원본을 번역해 경계 ±0.25cm의 색이 같은지와 면 위의 격자선 자리를 본다.
  - 명령 시험 fixture(AssetSystem 10.4 EC2 세부 5): 저장소 `EngineContent.json5`이 비지 않게 되므로 문맥 엔진 디렉터리 없는 명령 시험은 빈 엔진 fixture(`Config/EngineContent.json5` 빈 목록을 가진 임시 엔진 디렉터리)를 기본으로 쓴다 — 실제 기본 머티리얼을 쿠킹하는 시험은 그것을 명시한 것만이다.
  - EC4c: 쿠킹 데이터 검증 — MaterialSchema `ValidateCookedMaterial(parameters, artifacts, formatArtifacts, 텍스처 수, 컬렉션 수)`(파라미터 표·artifact마다·(형식, 품질) 표 번호, 위반 CorruptData). 에셋 로더에는 실패할 수 있는 클래스별 로드 hook이 없으므로(PostLoad는 실패하지 않는다 — AssetSystem 11.6절 16) 쿠킹 데이터를 처음 쓰는 렌더러의 머티리얼 렌더 데이터 만들기가 한 번 부르고, 실패하면 그 머티리얼을 자원 Failed로 기본 머티리얼 대체한다(Renderer 23.6절 — 렌더 세션이 호출을 붙인다).
- 렌더 lane 시작의 엔진 셰이더 완결성 검사(RenderBase 9.2절)에 포함한다. UE는 기본 머티리얼을 처음 쓸 때 동기 컴파일하지만, Rocks는 쿠킹 라이브러리에서 시작 때 검사한다.
- 엔진 내장 라이브러리를 만드는 `shader-compile --engine`(셰이더 시스템 12.3절)은 지금 `Engine/Shaders` 원문만 다룬다. 엔진 기본 머티리얼 에셋을 번역해 넣는 경로를 더해야 한다(16절 MSR11). 필요 시 컴파일 형식(`GLES31_PC`)은 RenderBase SX14 셰이더 공급자가 엔진 기본 머티리얼 번역도 맡는다(16절 MRB1).
- 셰이더 시스템 12.2·12.3절은 "필요한 셰이더가 없으면 `IncompatibleCook`"이다. 머티리얼 셰이더는 그 예외로 위 표의 조합 단위 대체를 쓴다(16절 MSR10). 엔진 셰이더와 엔진 기본 머티리얼은 그 규칙 그대로다.

**엔진 내장 "구운 표면" 머티리얼**(Unreal 교환 UXR4, 2026-11-20). 다른 엔진에서 가져온 머티리얼을 그래프로 번역하지 못했을 때, 그쪽에서 구운 텍스처를 받는 부모 머티리얼이다([Unreal 교환 형식](../UnrealExchange/08-Material.ko.md) 8.5절 결과 2번). 기본 머티리얼과 달리 대체용이 아니라 보통 머티리얼이며 사용 대상 거르기를 받는다.
- 영역 Surface, Opaque와 Masked(블렌드 모드는 static 파라미터), 기본 표면 모델.
- 텍스처 파라미터: BaseColor, Normal(접선 공간), Metallic, Roughness, Specular, Emissive(HDR), Opacity, OpacityMask, AmbientOcclusion. 스칼라 파라미터: Emissive 배율, OpacityMask 기준값. 비어 있는 텍스처 파라미터는 엔진 기본 텍스처(흰색·평면 법선·검정)를 쓴다.
- 엔진 콘텐츠 `/Engine` 마운트는 후속이다(AssetSystem 4.2절). 그 전까지는 `UnrealExchange` 플러그인이 자기 콘텐츠로 이 머티리얼을 갖고, `/Engine` 마운트가 생기면 엔진 콘텐츠로 옮긴다.

### 11.4 미리보기

- **미리보기 프로필.** 에디터 호스트의 현재 backend 형식 하나, 미리보기 메시의 정점 입력 타입, 미리보기 view의 렌더 경로 pass만 컴파일한다. Deferred·Forward+ 전환(계획 14.5절 "실시간 확인")은 다른 경로 pass를 추가로 요청한다.
- **노드 미리보기.** 번역 입력의 `previewNode`가 가리킨 노드의 첫 출력을 Emissive Color로 내는 번역을 따로 한다. 노드 안 그림은 UserInterface 도메인으로 번역해 UI 머티리얼 pass로 그리고, 에디터 뷰포트로 볼 때는 Unlit 표면으로 번역한다. 전용 pass `MaterialPreview`는 두지 않는다. 텍스처 객체, 표면, 속성 집합은 정해진 색으로 보인다. 세부는 [MaterialEditor 12.5b절](../MaterialEditor/12-ApplyAndLiveUpdate.ko.md) MED42–MED48이다.
- **실시간 갱신.** 시간 의존 노드가 있으면 미리보기 viewport가 매 프레임 그린다. 끄기 선택(계획 14.5절 "realtime on/off")은 viewport 갱신만 멈춘다.
- **dynamic 파라미터 편집.** 인스턴스 에디터·머티리얼 에디터의 파라미터 값 변경은 상수 블록만 바꾼다(compile 0, 계획 MT04).

### 11.5 hot reload

| 원인 | 다시 하는 일 |
|---|---|
| 머티리얼 그래프 편집 | 그 머티리얼의 번역·job. 자손 인스턴스는 static 변형이 있으면 변형 번역, 없으면 값 배열만 다시 평탄화(9.6절) |
| 함수·함수 인스턴스 편집 | AssetIndex 역방향 Build 의존으로 쓰는 머티리얼만 다시 번역(계획 14.8절 "역의존 closure만") |
| 컬렉션 layout 편집 | 참조 머티리얼 다시 번역. 값만 바꾸면 컬렉션 상수 블록만 갱신 |
| pass 원문·`MaterialCommon.rsh` 편집(셰이더 시스템 SH4) | 번역은 그대로, job만 다시(전처리 결과가 바뀌어 job 키가 바뀐다) |
| 기본 텍스처 교체 | 셰이더 그대로, 텍스처 handle만 교체(4.5절) |

교체 규칙:
- 새 셰이더 집합은 새 epoch이고, 완결성·서명 검사를 통과해야 교체 후보가 된다(RenderBase 9.8절).
- 교체는 프레임 경계에서 셰이더 집합·상수 블록 layout·텍스처 목록을 한 묶음으로 한다(계획 14.8절). layout이 바뀌면 렌더 상태의 값을 `ParameterKey`로 옮긴다(9.6절).
- 이전 집합·상수 블록은 `Retire`하고, recording lease와 마지막 GPU fence가 끝난 뒤 회수한다(계획 11.2절, MT09).

### 11.6 개발 머티리얼 셰이더 공급(SP-AS6)

개정 128(2026-12-15, 설계 — 리뷰 2차 반영). 요청은 AssetSystem 22장 EPS9·22.5절이다(엔진 런타임 세션, Strata ST9b4 레벨 viewport·ST10e Tryout).
- 에디터 패키지 원천(SP-AS5)은 에디터 패키지를 프로세스 안에서 에셋 단위로 쿠킹해 `<Saved>/EditorCooked/<프로파일>`에서 읽는다.
- 머티리얼 패키지(상수·텍스처 참조)와 셰이더 묶음 Record(너겟)는 생긴다. `Project` 셰이더 라이브러리(비에셋 산출물, AssetSystem 10.3절)는 만들지 않는다.
- 그래서 개발 빌드에서 원천 모드 머티리얼의 셰이더를 요청 때 컴파일해 공급하는 길이 필요하다. 엔진 기본 머티리얼 묶음도 `Project` 집합에서 오므로(`MaterialShaderBundles.cpp` EC3 완결 검사), 이 길이 없으면 원천 모드는 기본 머티리얼조차 그릴 수 없다(`Renderer.cpp` 기본 머티리얼 없는 그리기 Fatal).

**UE 5.8 확인 사실.**
- 에디터는 머티리얼 셰이더 맵을 로드 때 셰이더 컴파일 관리자로 비동기 컴파일한다. 완성 전에는 대체 사슬을 따라 영역 기본 머티리얼로 그리고, 다시 컴파일 중에는 마지막으로 완성된 셰이더 맵을 쓴다(11.1절 표 — `MaterialShared.cpp:2998–3219, 3714–3816`, `MaterialRenderProxy.cpp:870–893`).
- 기본 머티리얼은 늘 동기 컴파일이다(`MaterialShared.cpp:2351–2354` — 대체할 곳이 없다).

**지금 코드(리뷰 확인).**
- `DevelopmentShaderProvider`는 이미 종류마다(Engine·Project) `ShaderLibraryReloader`를 만든다. `Project` reloader에는 머티리얼 묶음이 없다(`DevelopmentShaderProvider.cpp` 준비 — `desc.renderPaths = AllShaderRenderPaths`).
- `ShaderLibraryReloader`는 desc가 고정이다(묶음 칸 없음). `Build`는 형식마다 한 번이다. `Reload`는 원문 의존이 없으면 바로 끝난다. job 하나가 실패하면 형식 전체가 옛 라이브러리로 남는다(`ShaderLibraryCook.h` JobsFailed).
- `EngineRenderResources::Open`은 공급자 경로에서 `Project` 집합을 열지 않는다. `ApplyShaderUpdates`는 Engine 집합만 본다. `RendererGpu`는 `Project` 집합을 Open 때 날 포인터로 한 번 쥔다. 머티리얼 문맥은 그 집합이 있을 때만 설치된다.
- 전역 묶음 원천(`MaterialCookShaderBundles()`)은 형식 사실·실행 안 표·rebuilder를 Bind해야 쓴다. commandlet은 제품 처리기 표가 사는 동안 Bind를 쥔다(명령 실행 파일의 `CommandletCookProcessors` — 공용 묶음 `ProductCookProcessors`는 Bind하지 않는다, RocksStrata 39장 STD212). Bind는 배타적이고(Busy), 다시 만든 수·job 수(`rebuilt_`·`jobs_`)는 Collect 뒤 호스트가 읽는다. 쿠킹 단계의 원천 사용 수(`uses_`)는 ShaderCompiler 안에 있고 원자적이지 않다.
- 시작 순서: `RenderSceneConnection` Start가 기본 머티리얼을 요청하고, `IsReady()`는 게임 쪽 머티리얼 렌더 상태(에셋·텍스처)만 본 뒤 첫 packet에 `engineDefaultMaterial`을 싣는다. 셰이더 준비는 보지 않는다.

**결정.**

| ID | 결정 | 근거·버린 대안 |
|---|---|---|
| MDS1 | **공급 길은 기존 `ShaderProvider`의 `Project` 종류다.** 공급자의 기존 `Project` reloader에 머티리얼 묶음을 넣는다. 묶음이 바뀌면 다시 만들고 revision을 올린다. 렌더 쪽은 엔진 집합과 같은 규칙으로 프레임 경계에서 바꾼다(RenderBase 9.8절, ShaderSystem 16.3절 SSD76) | `ShaderProvisionRequest::library`·`LibraryRevision(format, library)`가 이미 종류를 받는다. 렌더러는 머티리얼 셰이더를 `Project` 집합 하나에서 찾는다(`FindMaterialEntry`). 버린 대안: (a) 원천 준비 때 셰이더 라이브러리 쿠킹 단계를 동기로 돌리기 — 머티리얼 하나가 job 수십 개라 Game 스레드가 초 단위로 멈춘다(EPS10은 패키지 쿠킹만 동기). (b) 머티리얼마다 작은 셰이더 집합 — 렌더러 조회·파이프라인 캐시가 `Project` 집합 하나를 전제한다 |
| MDS2 | **묶음 입력은 쿠킹과 같은 묶음 원천이다.** 원천 준비가 끝날 때마다 MaterialCook의 원천 구독자가 **이번 준비의 패키지만** `MaterialShaderBundleSource::Collect`로 읽는다. 결과를 에셋별 묶음 표에 합친다. 묶음 집합이 바뀌었을 때만 불변 snapshot(참조 계수)을 새로 만들어 프로세스 표 `DevelopmentMaterialBundles`(ShaderCompiler)에 올리고 세대를 올린다 | 쿠킹 Record·너겟·다시 만들기(12.8절 MS3d4)를 그대로 쓰므로 게임 쿠킹과 같은 원문·job이다(EPS1과 같은 원칙). 준비마다 누적 전체를 다시 읽으면 Game 스레드가 너겟 읽기·기본 머티리얼 열거를 되풀이한다. snapshot은 공급자가 컴파일하는 동안 산다. 셰이더 시스템은 머티리얼을 모르므로 표는 ShaderCompiler에 두고 머티리얼 쪽이 채운다(SSD87과 같은 방향) |
| MDS3 | **Collect는 binding을 받는 함수로 나눈다.** MaterialCook에 `CollectMaterialShaderBundles(binding, request, shaderTypes, sink)`를 둔다. binding은 형식 사실·실행 안 묶음 표·rebuilder·출력(job 수 배열·다시 만든 수)이고 호출자가 소유한다. 등록된 원천(`MaterialShaderBundles::Collect`)은 Bind로 건 binding으로 이 함수를 부른다(쿠킹 단계 길은 그대로). 원천 구독자는 전역 원천을 거치지 않고 자기 binding으로 이 함수를 직접 부른다 — 전역 상태를 나누지 않으므로 commandlet 쿠킹이 Bind를 쥐고 있어도 막히지 않고 경합도 없다. 원천 구독자의 binding은 원천 프로필의 형식 사실과 원천 실행 안 표·rebuilder다. 원천 `CookSettings`의 렌더 경로는 공급자와 같은 전체 경로(`AllShaderRenderPaths`)다 — 기본 머티리얼 완결 검사가 공급자가 만드는 pass와 같은 집합을 본다 | 지금 Bind는 commandlet이 처리기 표 수명 동안 쥐어 호출마다 Bind하면 늘 Busy이고, 출력 수(`rebuilt_`·`jobs_`)가 전역이다(리뷰 2차). 셰이더 시스템의 Collect 서명·원천 표는 바꾸지 않는다(1차 판의 binding 인자·사용 수 원자화는 거뒀다 — 구독자가 원천 표를 쓰지 않는다). 경로가 다르면 완결 검사와 라이브러리가 어긋난다 |
| MDS4 | **형식은 요청받은 것만 컴파일한다.** Collect는 원천 프로필의 `shaderFormats` 전부를 낸다. 공급자는 렌더 lane이 요청한 형식(장치 형식 하나)의 묶음만 넣는다. 원천 프로필에 장치 형식이 없으면 공급자가 Error 한 줄을 남기고 그 형식의 묶음은 모두 Unknown이다(기본 머티리얼도 Unknown이라 MDS6에서 Fatal로 끝난다 — 조용히 멈추지 않는다) | 엔진 라이브러리와 같다 |
| MDS5 | **비동기 다시 만들기.** 첫 `Project` 요청(렌더 lane Open — `RequestLibrary`가 그 호출 안에서 만든다)은 늘 묶음 없이 만든다(빈 라이브러리 — 렌더 lane이 머티리얼 컴파일을 기다리지 않는다). snapshot은 공급자의 다시 만들기 스레드가 맡는다: 첫 `Project` 요청 때 띄우고, 세대가 오르거나 이미 snapshot이 있으면 형식마다 `Rebuild(format, snapshot)`(MSR21)을 부른다(너겟 캐시 — 바뀐 job만 컴파일). 실패한 묶음(job 실패·Collision·Inconsistent)은 빼고 한 번 더 묶는다. 실패는 그 묶음만 Failed다(머티리얼 하나가 깨져도 나머지가 멈추지 않는다). 다시 만들기는 대기 작업 "Shaders"(PendingWork)와 진행 "Compiling material shaders"로 센다. Shutdown은 대기 작업 → 다시 만들기 스레드 → 감시 → 관리자 순으로 멈춘다 | 지금 reloader는 형식 전체 실패·원문 변경 전용이라 묶음 갱신을 못 한다(리뷰 확인). 셸에서 준비한 뒤 Tryout을 열면 snapshot이 이미 차 있어 첫 요청에서 만들면 렌더 lane이 멈춘다 |
| MDS6 | **엔진 기본 머티리얼은 장면 연결이 기다린다.** `EngineRenderResources`가 이 lane이 채택한 `Project` 집합의 묶음 id 집합을 원자적으로 게시한다(교체마다). 원천 모드에서 `RenderSceneConnection::IsReady()`는 지금 조건(게임 쪽 머티리얼 렌더 상태)에 더해 기본 머티리얼의 묶음 id가 그 집합에 있을 때 참이다. 그 전에는 `engineDefaultMaterial`을 보내지 않는다. 기다리는 동안 시작 화면 Shaders 단계 진행이다. 기본 묶음이 공급자에서 Failed이거나, 기본 머티리얼 렌더 상태가 Ready인데 묶음이 Unknown이면 Fatal이다(쿠킹의 `MaterialDefaultIncomplete`와 같은 무게 — 무한 대기 금지) | UE `InitDefaultMaterials`처럼 기본 머티리얼은 동기다. 대체할 곳이 없어 Pending으로 그리면 `Renderer.cpp` Fatal이다. 게임 스레드는 교체(lane의 `ApplyShaderUpdates`)를 직접 볼 수 없으므로 lane이 게시한다(리뷰 2차) |
| MDS7 | **묶음 상태를 알린다.** 공급자는 (형식, 묶음 id)마다 Pending·Ready·Failed를 `ShaderProvider::MaterialBundleState`로 알린다. snapshot에 없으면 Unknown이다. 짧은 잠금만 잡는다(렌더 lane이 머티리얼마다 부른다). 렌더러 규칙(MRD19): 지금 `Project` 집합에 있으면 그대로 쓴다. 없고 Pending이거나 Ready(revision은 올랐지만 아직 교체 전·교체 거부)면 오류 로그 없이 영역 기본 머티리얼이다(11.3절 "처음 컴파일 중"). Failed면 머티리얼마다 한 번 Error다(job 진단은 공급자가 SSD72 꼴로 남긴다). Unknown이면 지금 규칙 그대로다(사용 대상 누락 등 — 11.3절) | 컴파일 중을 오류로 세면 원천 모드의 첫 프레임마다 거짓 오류가 난다. 실패는 조용히 넘기지 않는다 |
| MDS8 | **묶음 유지는 로더 항목 기준이다.** snapshot은 어느 Engine의 로더 표라도 아직 가진 머티리얼 패키지 항목의 묶음을 모두 담는다. 원천이 준비 통지와 함께 그 항목 집합의 변화를 알린다(MAS14): 항목 교체(옛 항목 뺌·새 항목 더함), 로더(Engine) 파괴(그 로더 항목 전부 뺌). unload는 항목을 빼지 않는다(로더 표는 교체 때만 바뀐다). 항목이 모든 로더에서 빠져야 그 묶음을 뺀다 | 상주 에셋은 `CanReplaceEntry`가 거짓이면 내려갈 때까지 옛 패키지(옛 묶음 id)를 쥐고, Engine마다 다른 판을 쥘 수 있다(22장 EPS4·EPS8). "새 묶음이 Ready면 옛 묶음 빼기"는 아직 쓰는 묶음을 지운다 |
| MDS9 | **저장 뒤 다시 컴파일.** 저장 → 다음 준비에서 다시 쿠킹(EPS6 cookKey) → 새 묶음 → 공급자 다시 만들기 → revision → 렌더 교체. 새 셰이더가 화면에 나오는 것은 그 머티리얼을 새로 요청할 때(내려간 뒤 다시 요청, Tryout 재시작)다. 상주 중에는 옛 패키지·옛 묶음으로 계속 그린다(22장 EPS4 규칙) | 에셋 교체는 원천 규칙을 따른다. 셰이더 쪽은 두 판의 묶음을 함께 담아 어느 쪽이든 그릴 수 있다 |
| MDS10 | **원문 변경도 같은 길이다.** 감시 재컴파일(SH4 `NotifySourcesChanged`)이 만든 `Project` 형식도 그때 snapshot으로 다시 만든다(pass 원문·`MaterialCommon.rsh` — 11.5절 표 4행) | job 키가 전처리 결과를 담으므로 바뀐 job만 컴파일된다 |
| MDS11 | **범위.** 공급자 모듈이 있는 개발 실행에만 있다(Release에는 없다 — RenderBase 9.12절 4항). 쿠킹 실행은 지금처럼 쿠킹 `Project` 라이브러리를 연다(9.12절 3항 — 쿠킹 원천이 붙어 있으면 그것을 연다) | 출시 실행은 런타임 머티리얼 컴파일이 없다(UE도 쿠킹 게임은 셰이더 맵을 컴파일하지 않는다) |
| MDS12 | **머티리얼 에디터(MS5)와의 관계.** 에디터 미리보기(11.2·11.4절 `CompileCoordinator`)는 편집 중 그래프의 번역 결과를 따로 컴파일한다. 이 공급은 저장된 디스크 상태(원천)만 본다. MS5가 오면 미리보기 결과도 같은 표에 올릴지 그때 정한다 | 원천은 디스크 상태를 읽는다(EPS2). 저장하지 않은 편집이 Tryout에 보이지 않는 것은 EPS2 한계와 같다 |

**나눔과 담당.**
- **MaterialCook(머티리얼 세션):** 원천 구독자(`EditorSourceMaterialBundles` — 준비 통지 → 이번 패키지 Collect → 에셋별 표 → 로더 항목 기준 유지 → snapshot), binding을 받는 `CollectMaterialShaderBundles`(MDS3). 원천을 만드는 셸이 구독자를 만들어 첫 client 전에 붙인다(개정 132 — listener는 첫 client 전에만 붙고 그 때는 원천을 만드는 쪽만 안다).
- **ShaderCompiler·DevelopmentShaderProvider(셰이더 시스템 MSR21):** `DevelopmentMaterialBundles` 표, reloader 묶음 다시 만들기 `Rebuild(format, bundles)`·실패 묶음 빼고 다시 묶기, 공급자 다시 만들기 스레드·묶음 상태. 머티리얼 세션이 구현한다(렌더 세션 확인 뒤 — 셰이더 시스템 문서 개정은 렌더 세션).
- **RenderBase(MRB10)·Renderer·WorldIntegration(MRD19, 렌더 세션):** 공급자 경로의 `Project` 집합 열기·교체와 채택 묶음 id 게시, `MaterialBundleState` 계약, `RendererGpu`의 `Project` 교체, Pending 규칙(MDS7), `RenderSceneConnection::IsReady()`의 기본 묶음 조건과 Fatal(MDS6).
- **AssetSystem(MAS14, 엔진 런타임 세션):** 원천 준비 통지와 로더 항목 변화(교체·로더 파괴), 원천 설정(렌더 경로 전체, 장치 형식).

**MDS-1 세부(개정 129).**
- **ShaderCompiler `DevelopmentMaterialBundles.h`.**
  - `DevelopmentMaterialBundle`: 묶음 하나의 소유 사본이다(형식 id·셰이더 집합 id·생성 원문·traits byte·정점 입력 id·asset). `View()`가 `MaterialShaderBundle`(빌린 값)을 만든다.
  - `DevelopmentMaterialBundleSnapshot`: 묶음 배열이다. 올린 뒤에는 바꾸지 않는다(`SharedPtr<const …>` — 공급자가 컴파일하는 동안 산다).
  - `DevelopmentMaterialBundleTable`: `Publish(snapshot)`이 세대를 1 올리고 기다리는 쪽을 깨운다(null snapshot은 InvalidArgument). `Current()`는 (snapshot, 세대)다(처음은 null·0). `WaitForChange(afterGeneration, timeoutMilliseconds)`는 세대가 afterGeneration보다 커지면 true다(시간 초과는 상한일 뿐 — 판정에 쓰지 않는다). 스레드: 모두 어느 스레드에서나, 짧은 잠금이다.
  - 표에는 칸이 둘 있다(머티리얼, 노드 미리보기 — MaterialEditor 12.5b절 MED44). `Publish`와 `Reset`은 한 칸만 바꾸고 `Current()`는 두 칸을 이은 snapshot을 준다. 칸마다 마지막으로 올린 세대도 함께 준다.
  - `PublishResults(results, generation)`·`Results()`: 마지막으로 끝낸 다시 만들기의 묶음별 결과와 그 묶음 세대다. 빠진 묶음은 까닭과 진단, 컴파일한 묶음은 셰이더 수를 담는다. 머티리얼 에디터가 셰이더 오류와 수를 보인다([MaterialEditor 11.6절](../MaterialEditor/11-Stats.ko.md)·[12.5절](../MaterialEditor/12-ApplyAndLiveUpdate.ko.md)).
  - `DevelopmentMaterialBundles()`: 프로세스 표 하나다(ShaderCompiler 모듈 소유 — 머티리얼 쪽이 올리고 공급자가 읽는다).
- **`ShaderLibraryReloader::Rebuild(formatId, bundles, report, control)`.**
  - `Project` reloader이고 이미 만든 형식만 받는다(아니면 InvalidArgument·NotFound). bundles 가운데 그 형식 id의 것만 쓴다.
  - 컴파일이 job 실패(DependencyFailed)이고 실패 job이 모두 머티리얼 job(묶음 id가 엔진 묶음 id가 아님)이면, 또는 묶음 정규화 문제(BundleFailed)면, 그 묶음 id를 빼고 다시 묶는다. 머티리얼 실패가 없어질 때까지 되풀이한다(빠진 묶음 수만큼이 상한 — 너겟 적중이라 컴파일은 처음 한 번뿐이다). 엔진 job 실패는 형식 전체 실패다(이전 라이브러리 유지).
  - 받아들인 묶음(빠진 것 제외)을 형식에 저장한다. 원문 변경 `Reload`는 저장한 묶음으로 다시 만든다(같은 빼기 규칙).
  - 결과 `ShaderBundleRebuildReport`: outcome(Unchanged·Rebuilt·Failed — Failed는 엔진 job 실패뿐이다), 빠진 묶음(묶음 id·asset·이유 — job 실패·Collision·Inconsistent·UnknownVertexInput·NoShaders — NoShaders는 컴파일은 됐지만 그 묶음의 항목이 하나도 없는 것이다. 정점 입력을 하나도 켜지 않은 머티리얼이 그렇고, 받아들이면 렌더러가 오지 않을 항목을 끝없이 기다린다), 실패 진단(SSD72 꼴). 받아들인 묶음 id 목록은 `ReadyBundles(formatId, out)`로 읽는다.
- **공급자.**
  - 첫 `Project` 요청은 지금처럼 묶음 없이 `Build`한다. 성공하면 다시 만들기 스레드("MaterialShaderRebuild")를 띄운다(한 번).
  - 다시 만들기 스레드: 표 세대가 마지막으로 처리한 세대보다 크면, 만든 `Project` 형식마다 그 snapshot으로 `Rebuild`한다. 대기 작업 "Shaders" 일 구간과 진행 "Compiling material shaders"(사용자 취소 가능 — 취소면 이전 라이브러리, Info)로 센다. 빠진 묶음은 asset마다 Error 한 줄과 진단(SSD72)을 남기고, 그래도 진행은 성공으로 끝난다(실패 알림은 다시 만들기 자체가 되지 않았을 때만이다 — 오류는 머티리얼 에디터의 Stats 탭과 로그가 보인다)(NoShaders는 실패가 아니라 Warning 한 줄이고 통지도 실패가 아니다 — 상태는 똑같이 Failed라 기본 머티리얼로 그린다). 끝나면 통지(`ShaderReloadNotice`)를 낸다. 정지 event와 표 기다림을 번갈아 본다(`WatchIdleMilliseconds`).
  - `MaterialBundleState(formatId, bundleId)` → `DevelopmentMaterialBundleState`(Unknown·Pending·Ready·Failed): 그 형식의 받아들인 묶음에 있으면 Ready, 마지막 다시 만들기에서 빠졌으면(같은 세대) Failed, 표의 지금 snapshot에 있으면 Pending, 아니면 Unknown. 짧은 잠금이다. 렌더가 `ShaderProvider` 가상 함수로 올릴 때(MRB10) 이 함수와 enum을 그 계약으로 옮긴다.
  - Shutdown: 대기 작업 → 다시 만들기 스레드 → 감시 → 관리자 순.
- **MaterialCook.** `MaterialShaderBundleBinding`(표·rebuilder·형식 사실·job 수 배열 포인터·다시 만든 수 출력)과 `CollectMaterialShaderBundles`. `MaterialShaderBundles`는 Bind로 binding 하나를 들고 Collect가 그것으로 부른다.
- **시험.**
  - ShaderCompiler: 표 — 처음 null·0, Publish 세대 오름, null 거부, 다른 스레드 Publish를 `WaitForChange`가 받음(명시 gate — 스레드가 Publish한 뒤 신호).
  - MaterialCook(실제 컴파일, 워커 없으면 SKIP): `Rebuild` — 빈 Project 형식에 묶음 하나 → Rebuilt·`ReadyBundles` 하나·`FindMaterialEntry` 항목, 같은 묶음 다시 → Unchanged, 원문이 깨진 묶음 더함 → 그것만 빠짐·좋은 묶음 그대로, Engine reloader → InvalidArgument, 만들지 않은 형식 → NotFound. `CollectMaterialShaderBundles` — 전역 원천이 Bind된 동안 다른 binding으로 같은 묶음.
  - 공급자(실제 컴파일): `Project` 첫 요청 빈 라이브러리 → 표에 묶음 올림 → 통지 대기 → revision 2·Ready, 깨진 묶음 → Failed·통지 실패 수, 올리기 전 Unknown·올린 뒤 처리 전 Pending은 스레드 경합 없이 보려고 다시 만들기 스레드를 띄우기 전에 본다.

**MDS-1 구현 기록(개정 130).** b330d626f(시험 도우미 이동 42fe4c2da).
- ShaderCompiler `DevelopmentMaterialBundles.h`(표·snapshot), `ShaderLibraryReloader::Rebuild`·`ReadyBundles`·`ContainsReadyBundle`(형식에 받아들인 묶음 사본을 두고 원문 변경 `Reload`도 그것으로, 뺀 묶음은 `ShaderReloadReport::dropped`), `DevelopmentShaderProvider` 다시 만들기 스레드·`MaterialBundleState`·`ProcessedMaterialGeneration`, 옵션 `materialBundles`(시험용 표), MaterialCook `MaterialShaderBundleBinding`·`CollectMaterialShaderBundles`.
- 공급자 공개 헤더가 묶음 표 타입을 쓰므로 DevelopmentShaderProvider가 ShaderCompiler를 공개 의존으로 둔다. EngineTests는 DevelopmentShaderProvider를 링크하고 MaterialCook 시험 묶음이 그 헤더를 본다.
- 시험: `DevelopmentMaterialBundles_TablePublishesAndWakes`, `MaterialCook_DevelopmentRebuildLeavesOutBrokenBundles`(깨진 원문 묶음은 JobFailed로 그것만 빠지고 좋은 묶음은 byte 그대로), `MaterialCook_DevelopmentProviderCompilesPublishedBundles`(Unknown → Pending → 첫 Project 요청은 빈 라이브러리 → 다시 만들기 통지 → Ready·Failed·revision 2 → 깨진 묶음을 뺀 snapshot → Unknown). MaterialCook 49·ShaderLibrary 12 시험 통과.

**MDS-2 세부(개정 130 — AssetSystem 22장 개정 5 EPS11 반영).**
- 구독자는 `EditorAssetSourceListener`를 구현한다. 셸이 원천을 만든 직후, 첫 client 전에 붙고(뒤면 원천이 `InvalidArgument`), 원천을 파괴하기 전에 뗀다(남으면 원천이 Fatal).
- **`OnPrepared(request)`**(Game 스레드, Engine 프레임 밖): `packages`는 늘 폐포 전체이고 재사용만인 준비에도 온다. 구독자는 (AssetId, cookKey)로 이미 읽은 묶음 표를 두고, 처음 보는 (AssetId, cookKey)의 머티리얼만 골라 `CollectMaterialShaderBundles`에 넘긴다 — 레벨 요청마다 폐포를 다시 읽지 않는다(이미 아는 머티리얼은 조회 한 번). 열린 `editorPackages`는 Collect 뒤 `CloseOpened`로 닫는다. 이 표는 후보다(넘기기에서 빠질 수 있다).
- **`OnEntriesChanged(client, removed, added)`**(client Pump 안 — Engine 프레임 안일 수 있다): client마다 보유 항목 (AssetId, cookKey) 집합을 고치고, 어느 client도 갖지 않은 후보 묶음은 표에서 지운다(MDS8 — 로더 파괴는 그 client 항목 전부가 removed다). 보유 묶음이 바뀌었으면 snapshot을 바로 올린다. snapshot을 싸게 만들기 위해 snapshot은 묶음 사본이 아니라 공유 묶음 객체(`SharedPtr<const DevelopmentMaterialBundle>`)의 목록으로 바꾼다 — 다시 올리기는 포인터 복사다(프레임 안에서 무거운 복사를 하지 않는다).
- 보유 항목인데 묶음 표에 없는 머티리얼(후보로 Collect하지 못한 것 — Record 없음 등)은 Collect가 이미 Error·Report를 남겼다. snapshot에 없으므로 공급자 상태는 Unknown이고 렌더러는 지금 규칙대로 그린다.

**MDS-2 구현 세부(개정 132).**
- **형식.** MaterialCook 공개 헤더 `MaterialCook/EditorSourceMaterialBundles.h`의 `EditorSourceMaterialBundles`(final, `EditorAssetSourceListener` 구현)다. MaterialCook은 EditorAssetSource를 공개 의존으로 둔다(EditorAssetSource는 머티리얼을 모른다 — 반대 방향 의존은 없다).
- **만들기.** `EditorSourceMaterialBundles::TryCreate(desc)` → `Result<UniquePtr<EditorSourceMaterialBundles>>`다. `EditorSourceMaterialBundlesDesc` 칸은 모두 빌린 값이고 구독자보다 오래 산다.
  - `table`: 원천 처리기 표의 머티리얼 처리기가 Record를 쓰는 실행 안 표(`MaterialCookProcessor::SetBundleTable`로 건 것)다. null이면 너겟·rebuilder만 본다.
  - `rebuilder`: 원천 처리기의 `MaterialEditorShaderSetRebuilder`다(null 가능).
  - `formats`: 처리기와 같은 `LoadMaterialCookFormats` 표다(필수).
  - `shaderTypes`: Freeze된 셰이더 타입 등록부다(필수).
  - `output`: 올릴 표다. null이면 프로세스 표 `DevelopmentMaterialBundles()`다(시험은 따로 둔다).
  - 오류: `formats`가 빔·`shaderTypes` null `InvalidArgument`, 할당 실패.
- **붙이기.** 원천을 만드는 셸이 원천 `Initialize` 직후, 첫 `CreateClient` 전에 `AddListener`한다. 원천을 파괴하기 전에 `RemoveListener`하고 구독자를 파괴한다. 셸 연결은 원천을 만드는 셸 단계(Strata·Sandbox — MDS-4)에서 한다.
- **스레드·메모리.**
  - (개정 136 — AssetSystem 22.4.2 AS5f) 원천이 `Thread` 방식이면 `OnPrepared`는 준비 스레드, `OnEntriesChanged`는 Game 스레드에서 오고, 다른 기록의 둘은 동시에 돌 수 있다(`OnPrepared`끼리는 겹치지 않는다. 한 기록의 `OnPrepared`는 그 기록의 `OnEntriesChanged`보다 먼저 끝난다). `Inline`은 둘 다 Game 스레드다.
  - 상태(후보·보유 수·최신 판·다시 읽을 목록·밀림 표시·수)는 잠금 하나로 지킨다. `Prepared`는 잠금 안에서 최신 판을 고치고 읽을 항목(처음 보는 항목, 다시 읽을 목록의 사본)을 고른 뒤, 잠금을 풀고 Collect·`CloseOpened`를 하고(binding·`editorPackages`는 그 호출 스레드의 것이다 — 그래서 desc의 `table`·`rebuilder`는 원천 전용 처리기 인스턴스여야 한다. 셸 쿠킹과 같이 쓰면 데이터 경합이다, AssetSystem 22.4.2 2절), 다시 잠가 후보를 넣고 목록을 정리하고 필요하면 올린다. 넣을 때 아무도 쥐지 않고 최신 판도 아닌 키(Collect 도중 놓이고 대체된 다시 읽을 항목)는 넣지 않는다(보유 1→0 지우기를 다시 거치지 않아 남게 된다). 처음 보는 항목과 겹치는 다시 읽을 항목은 한 번만 읽는다. 그래서 프레임 안에서 오는 `OnEntriesChanged`가 Collect를 기다리지 않는다. `EntriesChanged`·`Stats`·후보 조회·파괴의 밀린 올리기는 잠금 안이다. snapshot 올리기는 잠금 안에서 표 `Publish`(짧은 잠금)를 부른다 — 잠금 순서는 구독자 → 표이고 공급자는 구독자를 부르지 않는다.
  - 후보 조회(`CandidateBundles`)는 공유 사본을 out 배열로 복사한다(잠금 밖에서 표 안을 가리키지 않게).
  - allocator는 MaterialCook 모듈이 소유한 프로세스 수명 allocator(비공개 `MaterialCookAllocator`)다. 묶음 객체·snapshot도 거기서 잡으므로 구독자가 먼저 파괴돼도 공급자가 쥔 snapshot은 유효하다. 그래서 파괴 때 표를 `Reset`하지 않는다(모든 client를 먼저 파괴하므로 마지막 snapshot은 이미 비어 있다). 프로세스 표의 `Reset`은 MaterialCook 모듈의 `Shutdown`이 부른다(2026-12-22 — 비어 있어도 snapshot 객체의 코드와 allocator는 MaterialCook의 것이다. 표를 가진 ShaderCompiler가 더 늦게 내려가므로, 남겨 두면 표 소멸이 이미 내려간 코드를 부른다).
- **표 셋(개정 133 — 리뷰 반영).** 보유 수를 후보와 따로 둔다(후보 없이 넘겨진 항목도 세어야 뒤에 생긴 후보가 snapshot에 오른다).
  - 후보: (AssetId, cookKey) → 형식별 묶음 객체 목록이다. 처음 본 키는 Collect 뒤 묶음이 없어도(Collect가 Report) 넣는다 — 같은 cookKey는 결과가 같으므로 다시 읽지 않는다.
  - 보유 수: (AssetId, cookKey) → 그 항목을 쥔 client 수다. 머티리얼·머티리얼 인스턴스 타입 항목만 센다. 0이 되면 지운다.
  - 최신 판: AssetId → 마지막 준비에 나온 cookKey다(준비 `packages`의 머티리얼 항목마다 — 이미 본 항목 포함).
  - 후보 지우기: 보유 수가 1에서 0이 되는 그 순간, 그 asset의 최신 판이 아니면(저장으로 대체됨) 지운다. 준비 때 최신 판이 바뀌는 것만으로는 지우지 않는다(개정 134 — 다른 client가 앞서 준비해 아직 넘기지 않은 판을 지우지 않게). 그래서 놓인 뒤 대체된 판과 넘겨진 적 없는 판(Held로 빠진 새 판)은 원천 수명 동안 남는다(한계 절).
  - 다시 읽을 목록: 후보 없이 넘겨진 머티리얼 항목(asset·type·cookKey 사본)이다. 다음 준비가 그 request 문맥으로 항목마다 읽어 후보로 만든다(보유 중이므로 그때 올린다). 읽기에 실패하면 목록에 남아 그 뒤 준비가 다시 읽는다. 보유 수가 0이 되면 목록에서 뺀다.
- **`Prepared(request)`**(`OnPrepared`가 부른다).
  1. `packages`의 머티리얼 항목으로 최신 판을 고친다. 후보 표에 없는 항목만 고른다. 없으면 6으로 간다(다시 읽을 목록은 6 앞에서 따로 항목마다 읽는다 — 같은 asset의 두 판이 한 Collect에 섞이지 않게).
  2. `editorPackages`가 있으면 지금 열린 패키지 id를 적어 둔다.
  3. request를 복사해 `packages`만 고른 항목으로 바꿔 `CollectMaterialShaderBundles`를 부른다. sink의 `Add`는 묶음을 공유 객체로 복사한다. `Report`는 수만 센다(문구는 Collect가 영어 Log로 남긴다). Collect는 묶음을 packages 순서로 내므로 항목마다 이어진 묶음을 그 항목의 후보로 나눈다(선형 — 순서가 어긋나면 계약 위반 Error).
  4. 한꺼번에 읽기가 실패하면(머티리얼 하나의 Record 손상·너겟 읽기 오류가 Collect 전체 실패가 된다) Error 로그 뒤 항목마다 다시 읽는다. 실패한 항목만 후보가 되지 않고 Error 로그다(다음 준비가 다시 읽는다). 레벨의 정상 머티리얼은 그대로 후보가 된다. 요청 단위 오류(`InvalidArgument` — 설정 렌더 경로·프로필 backend 목록, `OutOfMemory`)는 항목마다 다시 읽지 않는다(같은 오류를 항목 수만큼 되풀이한다).
  5. `editorPackages`가 있으면 `CloseOpened(적어 둔 id)`다. 실패는 Error 로그만이고 후보는 넣는다.
  6. 다시 읽을 목록을 읽는다. 새 후보 가운데 이미 보유 중이고 묶음이 있는 것이 있거나 앞선 올리기가 밀려 있으면 올린다. 올리기 실패는 Error 로그와 밀림 표시다(Collect 결과는 버리지 않는다). 중간에 할당 실패로 돌아갈 때도 바뀐 것이 있었으면 밀림 표시를 남긴다.
- **`EntriesChanged(removed, added)`**(`OnEntriesChanged`가 부른다 — client는 쓰지 않는다. 같은 항목을 두 client가 쥐면 보유 수가 2다).
  - removed 머티리얼 항목마다 보유 수를 1 내린다. 0이 되면 보유 수를 지우고 다시 읽을 목록에서 빼고, 후보에 묶음이 있었으면 바뀜이고, 대체된 후보면 지운다. 보유 수가 없는 항목의 removed는 내부 불일치라 Error 로그다.
  - added 머티리얼 항목마다 보유 수를 1 올린다. 0에서 1이 되고 후보에 묶음이 있으면 바뀜이다. 후보가 없으면 Error 로그와 다시 읽을 목록이다("Material {Asset} was loaded without prepared shader bundles" — 다음 준비가 읽을 때까지 Unknown이다. 앞선 Collect 실패, 저장을 사이에 둔 넘기기 등).
  - 머티리얼이 아닌 항목은 건너뛴다.
  - 바뀌었거나 밀려 있으면 보유 수가 1 이상이고 묶음이 있는 후보의 묶음 포인터를 (AssetId, cookKey) 순으로 모아 새 snapshot을 올린다. 할당 실패면 Error 로그와 밀림 표시를 두고 다음 호출에서 다시 만든다.
- **파괴.** 올리기가 밀려 있으면 한 번 더 올린다(실패는 Error 로그 — 낡은 snapshot이 남는다).
- **오류 보고.** 위의 Error 로그는 구독자가 남기고 `Stats().failures`를 센다. `Prepared`·`EntriesChanged`가 돌려주는 실패는 처음 단계의 할당 실패·잘못된 인자뿐이고 listener 함수가 그것을 Error로 남긴다.
- **`Stats`.** 후보 수, 보유 항목 수, Collect 호출 수, Collect에 넘긴 항목 누계, Report 수, 올린 수, 실패 수다.
- **snapshot 형식 바꿈(ShaderCompiler).** `DevelopmentMaterialBundleSnapshot`은 `SharedPtr<const DevelopmentMaterialBundle>` 목록이다. `MakeDevelopmentMaterialBundle(allocator, bundle)`이 공유 사본을 만들고, `AddShared(bundle)`(null `InvalidArgument`)가 포인터를 더한다. `Add(view)`는 사본을 만들어 더한다. `Bundles()`는 포인터 목록이다.
- **시험(MDS-2).** Collect 입력은 MaterialCook 처리기 시험 장면이 쿠킹한 실행 안 표다(Collect는 진짜). 원천 대신 구독자 함수(`Prepared`·`EntriesChanged`)를 직접 부른다 — 원천이 그 자리에서 부르는 것은 AS5e1 시험이 보고, 실제 원천과의 끝 연결은 MDS-4가 본다.
  - 준비 → 후보 묶음 = 같은 항목을 binding Collect한 결과(byte 같음), snapshot은 아직 없음.
  - 같은 준비 다시 → Collect를 부르지 않음.
  - added → snapshot에 그 묶음. 다른 client가 같은 항목 added → 세대 그대로.
  - 저장 뒤 준비(새 cookKey·바뀐 traits) → 한 client만 덮기(removed 옛·added 새) → snapshot에 옛·새 둘((AssetId, cookKey) 순).
  - 다른 client도 덮기 → 옛 묶음 빠짐(대체된 후보 지움).
  - client 파괴(그 client 항목 전부 removed) → 그 client만 쥔 묶음 빠짐. 최신 판 후보는 남음.
  - 회귀(리뷰 결함 1): client A가 쥔 판을 B가 준비(Collect 없음) → A가 놓음 → B가 받음 → snapshot에 그 묶음.
  - 회귀(리뷰 결함 2): 후보 없이 added(Error 로그) → 뒤 준비가 후보를 만듦 → 그때 올림 → 다른 client가 added 뒤 첫 client가 removed → 그대로 남음.
  - 회귀(재리뷰): A가 놓은 최신 판을 B가 준비 → 저장 뒤 C가 새 판 준비 → 옛 후보 남음 → B가 받음 → snapshot에 옛 판. 놓인 뒤 대체된 판이 지워진 경우는 다시 읽을 목록 → 다음 준비(새 판만 담은 request)가 옛 판을 읽어 올림.
  - 섞인 폐포(Record traits가 깨진 머티리얼 하나 + 정상 하나) → 정상만 후보, 깨진 것은 Error·후보 없음.
  - Record 없는 머티리얼 → Report 수, 후보는 묶음 없음, added에 Error 없음.
  - 요청 단위 Collect 실패(잘못된 렌더 경로 설정) → `InvalidArgument`·항목마다 다시 읽지 않음·후보 없음, 다음 준비가 다시 읽음.
  - 머티리얼이 아닌 항목 added·removed → 세대 그대로. 전역 원천이 Bind된 동안 `Prepared`가 돎. `TryCreate` 오류 둘.
  - 스레드(개정 136): 다른 스레드의 `Prepared`가 Collect 안(다시 만들기 hook에서 gate로 멈춤)에 있는 동안 Game 스레드의 `EntriesChanged`·`Stats`가 돌아온다(명시 gate — 시간 기대 없음). gate를 풀면 후보가 들어가고, 그 사이 받은 항목이면 그때 올린다. 잠금이 비어 있는지는 시험 전용 조회(`GateFreeForTest` — TryLock)로 먼저 단언한다(구현이 틀리면 멈추지 않고 실패한다).

**MDS-3 세부(렌더 — 개정 131).** MRB10·MRD19를 RenderBase·Renderer·WorldIntegration에 놓는다. 이름은 렌더 쪽 이름이다(머티리얼 세션 동의 — `DevelopmentMaterialBundleState`는 계약 쪽 enum으로 옮긴다).
- **계약(RenderBase `ShaderSet.h`).**
  - `MaterialBundleProvision`(Unknown·Pending·Ready·Failed)과 이름 함수를 둔다. 뜻은 MDS7과 같다.
  - `ShaderProvider::BundleProvision(formatId, bundleId)`(가상, 기본 Unknown)와 `ShaderProvider::BundleProvisionGeneration()`(가상, 기본 0)을 둔다. 세대는 묶음 상태가 바뀌었을 수 있을 때마다 오른다(공급자가 다시 만들기 하나를 끝낼 때 — `ProcessedMaterialGeneration`).
  - 둘 다 어느 스레드에서나 부르고 짧은 잠금만 잡는다.
  - `DevelopmentShaderProvider`는 두 함수를 override하고 자기 enum을 지운다(시험은 계약 enum을 쓴다).
  - `ShaderSet::ContainsBundle(bundleId)`는 그 묶음 id의 항목이 하나라도 있는가다(Ready일 때, 항목 키 순 이진 탐색).
- **EngineRenderResources(MRB10).**
  - 공급자 경로 `Open`은 엔진 집합 다음에 `Project` 집합도 공급자로 연다(`LibraryRevision(format, Project)`를 열기 전에 읽는다 — 엔진과 같다). 첫 요청은 빈 묶음 라이브러리다(MDS5).
  - `Project` 실패(공급 실패·검사 실패)는 Open 실패가 아니다. Error 한 줄을 남기고 `Project` 집합 없이 연다. 쿠킹 경로는 지금 규칙 그대로다.
  - `ApplyShaderUpdates(cache)`는 공급자 경로에서 `Project` revision도 본다. 엔진과 같은 규칙이다: 새 revision이면 후보를 `projectSlot_`에 Propose하고, `ApplyPending(cache)`이 교체하며(현재가 없으면 그대로 현재), 거부는 Error와 함께 그 revision을 다시 열지 않는다. 반환값은 지금처럼 엔진 교체 여부다.
  - `Project` 교체는 `ProjectShaders()`의 집합 epoch가 바뀌는 것으로 드러난다. 다른 cache를 쓰는 장면 렌더러는 다음 프레임 첫머리에 epoch를 보고 자기 cache 항목을 회수한다(아래). 옛 집합은 lease가 풀릴 때까지 산다(9.8절).
- **채택 묶음 게시(MDS6 — RenderBase).**
  - `EngineShaderHost::ProjectBundles()`가 `ProjectBundlePublication`을 돌려준다(호스트가 소유, 짧은 잠금, 어느 스레드에서나).
  - 게시 내용: 상태 None·Cooked·Provider, 형식 id, 오름차순 묶음 id 목록이다.
  - `EngineRenderResources`가 게시한다: `Open` 성공 뒤(쿠킹이면 Cooked, 공급자면 Provider — 집합이 없으면 빈 목록), `Project` 교체 뒤, `Retire`(None).
  - 묶음 id 목록은 집합 항목 키의 0이 아닌 묶음 id다.
  - 주의: 호스트 하나에 게시 하나다. 렌더 장치(lane) 하나를 가정한다. 장치를 둘 연 실행은 마지막 게시가 이긴다.
- **RendererGpu 교체(MRD19 1).**
  - `RendererGpu`는 `Open` 때 엔진·`Project` 집합의 lease를 잡고 `Close` 때 놓는다. 지금은 날 포인터라, 다른 lane 처리기가 교체한 옛 집합이 파괴되면 매달린다.
  - `ReplaceProjectShaders(cache, project)`: epoch가 같으면 아무 일도 하지 않는다.
    1. cache에 `ReplaceSet(옛 집합, 새 집합)`을 부른다. 새 집합에도 코드가 같은 파이프라인은 남는다(PipelinePrewarm 5.2절). 새 집합이 null이면 `RetireSet`이다.
    2. 머티리얼 GPU 자원(머티리얼 pass·묶기 지도)을 모두 놓는다. 다음 그리기에서 다시 만든다.
    3. lease를 바꿔 잡는다.
    4. 판정 문맥이 걸려 있으면 새 집합으로 다시 건다(`context_.format`, `Renderer::SetMaterialContext` — 모든 머티리얼 다시 판정). 새 집합이 null이면 문맥을 뗀다(모든 머티리얼 Wait).
    5. 처음으로 집합이 생기면 저장한 hook으로 문맥을 설치한다.
  - `RendererLaneScenes`·`SceneLaneRenderer`:
    - `Open`이 `EngineRenderResources*`를 받는 판을 더한다(집합 둘·공급자를 거기서 읽는다).
    - `Record`·`Render` 첫머리에 `ProjectShaders()` epoch를 보고 바뀌었으면 `ReplaceProjectShaders`를 부른다.
    - 교체 적용(`ApplyShaderUpdates`)은 그 자원으로 연 lane 렌더러(UI·장면)가 자기 프레임 맨 앞에서 한다. 먼저 온 프레임이 받고, 나머지는 할 일이 없다(2026-12-24 — 전에는 UI 프레임만 했다).
    - 주의: 엔진 집합 교체는 이 단계에서 장면 렌더러가 따르지 않는다(SH4 감시 교체 뒤 장면 pass는 lease로 붙잡은 옛 엔진 집합으로 그린다 — 후속).
- **묶음 상태 규칙(MRD19 2, MDS7 — Renderer).**
  - `RendererMaterialContext::bundleProvision(user, bundleId)`를 둔다(null이면 Unknown). RendererGpu는 다음처럼 답한다.
    - 지금 `Project` 집합에 그 묶음이 있으면(`ContainsBundle`) Unknown이다 — 있는 묶음은 지금 규칙 그대로다.
    - 없으면 공급자의 `BundleProvision(format, bundleId)`다. 공급자는 `RendererGpuMaterialHooks::provider`로 받는다.
  - 판정에서 묶음 완결이 아니면:
    - Pending·Ready → Skip `Compiling`이다. 영역 기본 머티리얼로 그리고 로그가 없다.
    - Failed → Skip `CompileFailed`이다. 머티리얼마다 Error 한 번이고, job 진단은 공급자가 남긴다.
    - Unknown → 지금처럼 `Incomplete`(Warning)다.
  - `RendererLaneScenes::Record` 첫머리에서 공급자 `BundleProvisionGeneration`이 바뀌었으면 모든 머티리얼을 다시 판정한다. 다시 만들기가 라이브러리 byte를 바꾸지 않은 실패(묶음 하나만 빠짐)도 revision 없이 Failed로 넘어간다.
- **장면 연결(MRD19 3, MDS6 — WorldIntegration).**
  - `RenderSceneConnection`은 호스트 서비스 `EngineShaderHost`의 게시를 읽는다(서비스가 없으면 지금 규칙).
  - 원천 판정: 게시가 Provider면 원천 모드다. 게시가 None(lane이 아직 안 열림)이면, 호스트에 공급자가 있고 쿠킹 원천이 없을 때만 원천 모드로 보고 기다린다. 나머지는 지금 규칙이다.
  - 원천 모드의 `IsReady()`는 지금 조건에 더해, 기본 머티리얼 desc에서 게시 형식으로 고른 artifact(`SelectMaterialArtifact`, 품질 None — 렌더러와 같은 규칙)의 묶음 id가 게시 목록에 있을 때 참이다.
  - 기다리는 동안은 지금의 긴 대기 Info와 같다.
  - Fatal(`Update`):
    - 원천 모드에서 기본 묶음의 공급자 상태가 Failed면 Fatal이다.
    - 기본 머티리얼 렌더 상태가 Ready이고 게시가 Provider인데 공급자 상태가 Unknown이면 Fatal이다(무한 대기 금지).
    - 게시 형식에 맞는 artifact가 없으면 Fatal이다(쿠킹 필수 항목 계약 위반 — 지금 Failed와 같은 무게).
- **나눔.**
  - MDS-3a(RenderBase·공급자): 계약 enum·함수, `ContainsBundle`, 공급자 경로 `Project` 열기·교체, 게시, `DevelopmentShaderProvider` override.
    - 시험: 가짜 공급자로 Project 빈 집합 → revision 올림 → `ApplyShaderUpdates`가 교체·게시 목록 바뀜. Project 공급 실패 → Open 성공·집합 없음·Error. 쿠킹 경로 게시 Cooked. Retire → None. `ContainsBundle`.
  - MDS-3b(Renderer): lease, `ReplaceProjectShaders`, 묶음 상태 규칙, lane 연결.
    - 단위: 판정 표(있는 묶음은 공급자를 묻지 않음, Pending·Ready → Compiling 무로그, Failed → CompileFailed Error 한 번, Unknown → Incomplete), 세대 변화 → 다시 판정.
    - Sandbox 장면 PR(형식 넷): 장면 X를 쿠킹 `Project` 집합으로 그리고, null로 교체(머티리얼 Wait — Project 집합이 없는 view는 머티리얼 pass를 그리지 않아 장면 색·표시 색이 없다, Renderer 25.4절)한 뒤 같은 byte로 새로 연 집합(다른 epoch)으로 교체하면 처음과 byte 같다. 옛 집합 lease가 풀려 파괴된다.
  - MDS-3c(WorldIntegration): `IsReady` 원천 조건.
    - 단위(가짜 호스트·게시): Provider·기본 묶음 없음 → 거짓, 있음 → 참. Cooked → 지금 규칙. None이고 공급자만 → 거짓. Fatal 두 갈래는 로그 sink로 Fatal 직전 판정 함수를 시험한다(판정은 함수로 나눈다).

**MDS-3 구현 기록(개정 135).** MDS-3a fb8472a6e, MDS-3b b7bec52c7, MDS-3c 32329fa2b.
- MDS-3a: `ProjectBundlePublication`(RenderBase — 출처 None·Cooked·Provider, 형식 id, 오름차순 묶음 목록, 세대, 자기 잠금)을 `EngineShaderHost::ProjectBundles`로 둔다. 공급자 경로 `Open`이 `Project` 집합도 공급자로 열고(실패는 Error·집합 없음), `ApplyShaderUpdates`가 Project revision을 엔진 집합과 같은 Propose·ApplyPending으로 바꾼 뒤 게시한다. `DevelopmentShaderProvider`는 `BundleProvision` override와 다시 만들기마다 오르는 `provisionGeneration` 세대를 준다(매터리얼 세션 요청 — `ProcessedMaterialGeneration`과 따로).
- MDS-3b: `RendererGpu::Open`은 엔진·Project 집합 lease를 끝에서 잡고 `Close`·`ReplaceProjectShaders`가 놓는다. 교체는 cache에 `ReplaceSet`(null이면 `RetireSet`), MaterialGpu를 모두 놓을 목록으로 옮기고 판정 문맥을 다시 건다(null이면 뗀다). `RendererLaneScenes::FollowShaders`는 문맥이 없으면 다시 설치하고, `Record` 첫머리 `RefreshBundleProvision`이 공급 세대 변화로 다시 판정한다. `RendererGpuMaterialHooks::provider`는 끝 멤버다(기존 집합 초기화 유지).
- MDS-3c: 판정은 `JudgeMaterialShaderReadiness`(WorldIntegration — NotSource·Waiting·Ready·ProviderFailed·ProviderUnknown·NoArtifact) 함수로 나눴다. 형식·목록을 따로 읽으므로 앞뒤 게시 세대가 다르면 Waiting이다. 공급자가 떨어진 Provider 게시는 Unknown과 같은 무게다. 연결은 `AttachShaderHost`로 호스트를 받고(Sandbox는 서비스 `EngineShaderHost`), WorldIntegration은 artifact 고르기 때문에 MaterialRuntime을 비공개 의존으로 둔다.
- 장면 PR 정정: null 교체 프레임은 화면 비교 대신 view 출력 하나·장면 색 없음·표시 색 없음을 본다(위 시험 항목).
- 시험: `RenderBase_EngineRenderResourcesProvideProjectShaders`(빈 Project → revision → 교체·게시, 공급 실패 → Error·집합 없음, Retire → None), `RenderMaterial_BundleProvisionRules`, `WorldIntegration_RenderSceneShaderReadiness*` 셋·`WorldIntegration_RenderSceneConnectionWaitsForDefaultBundle`. Sandbox 장면 PR 형식 넷 PASS(교체 뒤 차이 0, D3D12·D3D11·GLES 첫 프레임 non-zero 79972 byte, Vulkan 78869), 렌더러 self-test 형식 넷 PASS.

**MDS-4 세부(개정 137 — RocksStrata 39장 ES3 반영).** 실행 자리는 Sandbox 원천 모드(`--editor-source=<프로젝트> --engine` — RocksStrata 39.3절 3)다. 원천 모드는 Program 타깃 `SandboxSource`(같은 `Programs/Sandbox` 소스, `SANDBOX_EDITOR_SOURCE=1`)에만 있다(RocksStrata STD217 — 개정 140). 판정·옵션 연결은 `#if SANDBOX_EDITOR_SOURCE` 안이고, Game 타깃 `Sandbox`에서 `--capture-after-supply`는 `--editor-source`가 없어 사용 오류다. 원천 호스트·구독자 붙이기·EngineAssets 원천 모드·Tick·종료 순서는 Studio 세션의 ES2·ES3이 만든다. 머티리얼 세션은 공급 판정, 캡처 시점, 확인 절차를 맡는다.
- **왜 판정이 필요한가.** 원천 모드에서는 쇼케이스 머티리얼의 셰이더가 언제 채택될지 정해져 있지 않다(원천 쿠킹 → 구독자 올리기 → 공급자 다시 만들기 스레드 → 렌더 lane 채택). 지금 `--capture`는 `--frames` 끝 프레임을 찍으므로, 프레임 수로 맞추면 시간 운에 기댄다(금지). 그래서 공급이 가라앉은 사건을 판정하고 그 뒤 정한 프레임 수에서 찍는다.
- **공급 판정 `MaterialShowcaseSupply`(Sandbox `MaterialShowcaseSupply.h/.cpp`).**
  - 입력: 쇼케이스가 실제로 스폰한 머티리얼 에셋 id 목록(null 아닌 것, 중복 없음 — 전시물·바닥·이름표·터널·레일), 장면 연결(`RenderSceneConnection`), 엔진 셰이더 호스트(`ProjectBundles`·공급자), 원천 호스트(`HasPendingWork`). 목록은 `PopulateMaterialShowcase`의 출력 인자로 받는다(개정 138 — 지금은 `Result<void>`만 돌려준다). 찾지 못한 에셋은 쇼케이스가 이미 Error로 남기고 null로 두므로 판정에 넣지 않는다.
  - 머티리얼마다의 판정은 장면 연결·렌더러와 같은 규칙이다(MDS-3 묶음 상태 규칙). 연결 `FindMaterial`이 거짓이면(아직 쓰이지 않음) Loading이다. 상태가 Ready가 아니면 Loading이고 Failed면 Failed다. Ready면 desc의 artifact를 게시 형식·품질 None으로 고른다(`SelectMaterialArtifact`). 판정은 게시 세대를 앞뒤로 읽어 다르면 그 프레임은 판정하지 않는다(`JudgeMaterialShaderReadiness`와 같다). artifact가 없으면 Failed, 묶음 id가 게시(`ProjectBundles().Contains`)에 있으면 Supplied다. 게시에 없으면 공급자 `BundleProvision`으로 나눈다. Pending·Ready는 Compiling이고, Failed·Unknown은 Failed다. Unknown이 Failed인 까닭: 구독자는 항목을 넘겨받는 즉시 snapshot을 올리고(MDS-2), 머티리얼 Ready는 넘겨받은 뒤다. 그러니 Ready인데 snapshot에 없으면 공급이 빠진 것이다(구독자가 이미 Error를 남겼다). 전제: 구독자 `output`(null이면 프로세스 표 `DevelopmentMaterialBundles()`)과 공급자가 읽는 표가 같다 — Sandbox 원천 모드는 둘 다 프로세스 표다.
  - 판정은 게시 출처가 Provider일 때만 한다(쿠킹 실행은 지금 그대로다). Game 스레드에서 Engine 프레임 끝(host bridge `EndFrame`, 화면 `SubmitFrame` 앞)에 프레임마다 한다.
  - 가라앉음: Loading·Compiling이 0이고 원천 `HasPendingWork`가 거짓이다. 처음 가라앉은 프레임에 Info "Material showcase supply settled at frame {Frame}: {Supplied} supplied, {Failed} failed"를 남긴다. 수(Supplied·Compiling·Loading·Failed)가 바뀐 프레임에만 Info "Material showcase supply at frame {Frame}: {Supplied}/{Total} supplied, {Compiling} compiling, {Loading} loading, {Failed} failed"를 남긴다(로그 넘침 방지 — 처음 기본 머티리얼로 그린 근거다). Failed는 머티리얼마다 Error 한 번이다("Material {Asset} has no supplied shaders ({Reason})").
  - 한계: 가라앉음은 묶음 공급(렌더 lane이 채택해 게시함)만 보장한다. 렌더러는 그 밖에 pass 갖춤(`Incomplete`)·텍스처 대기(`PendingTexture`)도 보고, 게시는 UI lane `ApplyShaderUpdates`가 하며 scene lane은 다음 Render에서 따라간다. 자기 셰이더로 그렸는지는 K 프레임 뒤 캡처로 확인한다. 렌더 lane이 교체를 계속 거부하면 Compiling에 머물러 상한 Error로 끝난다(무한 대기 없음).
- **캡처 시점 `--capture-after-supply <K>`(Sandbox 옵션).** `--editor-source`·`--showcase materials`·`--capture`·`--window`·`--frames`(상한)와 함께 쓴다. 빠지면 사용 오류(종료 2)다(개정 140 — 창 모드는 `--frames`가 없으면 상한이 없어 가라앉지 않는 실행이 끝나지 않는다). 가라앉은 프레임 S에서 capture 프레임을 S + K로 정하고(K ≥ 1 — 렌더 lane은 채택 게시 다음 `Record`에서 다시 판정한다), 한 프레임 더 낸 S + K + 1에서 Engine 종료를 요청한다(capture pixel은 그 프레임의 `FinishFrame`에서 읽히고 PNG는 Shutdown 뒤에 쓴다 — 기존 기본값이 `frames − 1`에 찍고 한 프레임 더 도는 것과 같은 규칙). `--frames`는 상한일 뿐이고 S + K + 1 이상이어야 한다. 가라앉기 전에 끝나면(상한·창 닫기·종료 요청) Error "Material showcase supply did not settle within {Frames} frames ({Compiling} compiling, {Loading} loading)"를, 가라앉았지만 S + K + 1 전에 끝나면 Error "Material showcase supply settled at frame {Settled} but the run ended at frame {Frames} before the capture frame {Capture}"를 남기고 종료 1이다(개정 140 — 두 경우를 나눈다). Failed가 하나라도 있으면 찍은 뒤 종료 1이다(화면은 남긴다 — 확인용). `--capture-frame`과 같이 주면 사용 오류다. 실행 중 판정할 수 없으면 크게 실패한다(개정 140): 창 렌더 경로(장면 연결)가 열리지 않았으면 Error "--capture-after-supply needs the window render path and its render scene connection"과 종료 1, 쇼케이스가 머티리얼을 하나도 스폰하지 못했으면 Error "The material showcase spawned no materials to judge"와 종료 1이다(빈 목록은 0프레임에 가라앉아 조용히 통과하므로). Failed가 있으면 찍은 뒤 Error "Material showcase supply settled with {Failed} failed material(s)"를 남긴다.
- **ES3 전제(개정 138).** 지금 `Main.cpp`는 `--showcase materials`에 `asset.cooked_root`가 없으면 TestContent 쿠킹을 찾아 Session 설정에 넣고, 없으면 종료 1이다. 원천 모드(`--editor-source`)는 이 검사와 주입을 건너뛴다(ES3 — Studio 세션에 알림). 쿠킹이 없는 기계에서도 실행 A가 시작해야 한다.
- **확인 절차(`Programs/Sandbox/TestContent/Sources/Showcase/check_source_mode.py` — 개정 139: 상수를 JSON으로 고치므로 Python 하나다).** 원본 TestContent는 바꾸지 않는다. 스크립트는 실행·로그 요약·캡처 경로만 내고, 표본 색은 머티리얼 세션이 캡처를 직접 보고 잰다(표본 자리 계산을 스크립트에 복제하지 않는다).
  1. 작업 복사본 `out/MaterialSourceCheck/TestContent`: TestContent의 `Config`·`Content`·`Sources/Showcase`·`.rocksproject`를 복사하고 `Saved`·`Intermediate`는 빼서 빈 쿠킹 루트로 시작한다.
  2. 실행 A: `SandboxSource --editor-source=<복사본> --engine --window --no-splash --graphics=d3d12 --showcase materials --showcase-focus M_CarPaint --ignore-input --fixed-frame-delta --frames <상한> --capture <A.png> --capture-after-supply <K>`. K는 299다 — 쿠킹 쇼케이스 시험(`CheckMaterialShowcase`)이 `ShowcaseFrames`(300) 실행의 299번째 프레임에 찍는 것과 같은 수다(노출이 같은 수만큼 적응한다). 종료 0, 원천 ready·EngineAssets 원천 모드·공급 로그·가라앉음 줄을 본다. Compiling이 0보다 큰 줄은 나오지 않을 수 있다(개정 141 — 실측: 머티리얼이 렌더에서 Ready가 되기 전에 묶음 공급이 끝나 Loading에서 바로 Supplied로 넘어갔다). 기본 머티리얼로 그린 프레임은 판정하지 않는다(5번).
  3. 그래프 바꾸기: 복사본의 `Sources/Showcase/Materials/M_CarPaint.rmaterial`에서 바탕색 lerp의 Constant3 둘(바탕 (0.32, 0.015, 0.03)·flake (0.9, 0.25, 0.2))을 모두 초록 계열로 바꾼다(R·G 자리 바꿈, 스크립트 안 Python). 그리고 `asset-reimport /Game/Showcase/Materials/M_CarPaint --source=<복사본 원천 파일> --project=<복사본>`으로 제자리에 다시 저장한다(id 유지). `asset-import --asset-id`는 쓰지 않는다 — 이미 있는 id는 거절한다. `--source`는 꼭 준다(빼면 기록된 원래 TestContent 원천을 다시 읽는다). Sandbox가 내려간 뒤다 — 원천 실행 중에는 DB 잠금을 쥐어(RocksStrata 39.3절 2 — 대기 0) 다른 프로세스가 저장할 수 없다.
  4. 실행 B: 같은 명령으로 캡처 B를 찍는다. 원천은 바뀐 패키지만 다시 쿠킹한다(나머지는 쿠킹 기록·너겟 재사용).
  5. 판정(직접 확인 — 사람 확인 아님): A의 M_CarPaint 구체는 빨간 클리어코트이고 쿠킹 쇼케이스 캡처와 같은 모양이다(표본: `ShowcaseProbes`의 M_CarPaint — 채널 0이 채널 1의 1.8배 이상, 37 이상). B는 같은 자리가 초록이다(같은 표본 자리에서 채널 1이 채널 0의 1.8배 이상, 37 이상). 다른 것은 같다. 이른 프레임 기본 머티리얼 모습은 판정하지 않는다(시점이 기계마다 다르다 — 공급 로그의 Compiling 줄이 근거다). 필요하면 `--capture-frame`이 작은 실행으로 눈으로만 본다.
- **같은 프로세스 안 다시 요청.** Sandbox에는 편집·저장 경로가 없다. 그래서 MDS-4는 재시작 쪽(MDS-4 표의 "또는 재시작")으로 본다. 상주 중 저장 → 내려간 뒤 다시 요청 → 새 셰이더는 Strata 셸(RocksStrata 39장 ES4)과 머티리얼 에디터(MS 단계)에서 본다(MDS9 — 상주 중에는 바뀌지 않는다).
- **나눔.**
  - MDS-4a: `MaterialShowcaseSupply`와 `--capture-after-supply`. ES3 push 뒤에 한다(같은 `RunEngine`·host bridge 자리를 ES3이 고친다). 확인: 옵션 사용 오류(종료 2) 셋, 쿠킹 실행에서는 판정하지 않음(기존 `CheckMaterialShowcase` 회귀).
  - MDS-4b: 확인 스크립트와 실행 A·B. 캡처를 직접 확인하고 결과(가라앉은 프레임, 다시 쿠킹한 패키지 수, 표본 색)를 이 절에 적는다.
- **MDS-4b 결과(개정 141, 2026-12-15, Windows D3D12 Debug, GTX 1060).**
  - 첫 실행은 공급은 가라앉았으나 캡처가 빈 화면이었다. 장면 renderer가 Engine 셰이더 집합 교체를 따라가지 않아(시작 직후 같은 내용의 revision 1 교체 → 옛 집합 Retired) 매 프레임 HZB 셰이더가 NotReady였다. 렌더 RS0b6(3a40a8226 — Renderer 23.10절, `ReplaceEngineShaders`·첫 집합 revision 1)로 고친 뒤 다시 돌렸다. 공급 판정은 장면 pass 실패를 보지 않으므로(위 한계) 캡처 직접 확인이 실제 판정이다.
  - 실행 A: 빈 쿠킹 루트에서 원천 준비 287 쿠킹·301 재사용, 공급 판정 259개(쇼케이스가 스폰한 머티리얼 전부), frame 806에 259 Supplied·0 Failed로 가라앉음, frame 1105(806 + 299)에 캡처, 종료 0, Error 0. 표본 (640, 378) 5×5 평균 (45.5, 20.6, 27.0) — 채널 0이 채널 1의 2.21배·37 이상(통과). 쿠킹 쇼케이스 시험의 같은 표본 (46.0, 20.7)과 같다.
  - asset-reimport(Constant3 둘 R·G 바꿈) 종료 0.
  - 실행 B: 원천 준비 1 쿠킹(M_CarPaint)·587 재사용, frame 823에 가라앉음, 종료 0, Error 0. 표본 (16.1, 52.7, 28.8) — 채널 1이 채널 0의 3.27배·37 이상(통과). A와 B에서 8 넘게 다른 화소 5247개는 모두 Car Paint 구체 사각형 (599–680, 319–400) 안이다(나머지 화면은 같다).
  - 가라앉기 전 공급 로그는 Loading → Supplied만 있었다(Compiling 0 — 2번 주석).

**단계.**

| 단계 | 내용 | 선행 |
|---|---|---|
| MDS-1 | `DevelopmentMaterialBundles` 표, reloader `Rebuild(format, bundles)`·실패 묶음 빼기, 공급자 다시 만들기 스레드·묶음 상태(MSR21), `CollectMaterialShaderBundles`(MDS3). 시험: 첫 요청은 snapshot이 있어도 빈 라이브러리이고 다시 만들기 스레드가 채움, 묶음 추가 → revision 오름·`FindMaterialEntry` 항목·Ready, 같은 snapshot 다시 올리기 → revision 그대로, 원문이 깨진 묶음 하나 → 그것만 Failed·나머지 Ready, Shutdown 중 다시 만들기 취소 | 렌더 세션 확인 |
| MDS-2 | 원천 구독자. 시험: 디스크 임시 프로젝트를 원천으로 준비 → snapshot 묶음 = 같은 패키지를 쿠킹했을 때 Collect 결과, 저장 뒤 준비 → 옛·새 묶음 함께, 옛 항목이 모든 로더에서 빠짐 → 옛 묶음 빠짐, 같은 묶음 집합이면 세대 그대로, 로더 파괴 → 그 로더만 쥔 묶음 빠짐, 전역 원천이 Bind된 동안에도 구독자 Collect가 자기 binding으로 돎 | MAS14(AssetSystem AS5 단계) |
| MDS-3 | 렌더 연결(MRB10·MRD19 — 장면 연결의 기본 묶음 대기 포함) | 렌더 순서 |
| MDS-4 | 끝 시험: Sandbox 원천 모드 시작(기본 머티리얼 대기 뒤 그림) → 쇼케이스 머티리얼 하나가 처음 기본 머티리얼 → 공급 뒤 자기 셰이더, 그래프를 바꿔 저장 → 내려간 뒤 다시 요청(또는 재시작) → 바뀐 화면(캡처 직접 확인). 세부는 위 MDS-4 세부(공급 판정·`--capture-after-supply`·재시작 절차) | MDS-1–3, RocksStrata ES3 |

**한계.** 원천 구독자의 후보는 놓인 뒤 대체된 판과 넘겨지지 않은 판(상주 중 저장을 되풀이하면 판마다 하나)이 원천 수명 동안 남는다(원문 × 형식 크기 — 긴 세션에서 늘어난다). 문제가 되면 재서 상한·정리 시점을 정한다(측정 먼저). 다시 만들기는 `Project` 라이브러리 전체를 다시 묶는다(너겟 적중이라 컴파일은 바뀐 job만이다). 머티리얼 수가 많아 묶기 시간이 문제가 되면 재서 정한다(측정 먼저). 상주 중인 머티리얼은 저장해도 새 셰이더로 바뀌지 않는다(MDS9 — 원천 규칙).
