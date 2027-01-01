# 머티리얼 시스템(MaterialSystem) 설계

기준일: 2027-01-01, 개정 237(컬렉션 값의 Sandbox 장면 `PC` — 9.9절; 이전: 개정 236 — 컬렉션 값의 Sparks 함수 — 9.8절; 이전: 개정 235 — UI 머티리얼과 미리보기의 컬렉션 기본값 — 9.10절; 이전: 개정 234 — UI 머티리얼이 읽는 컬렉션의 범위 상속 — 9.10절; 이전: 개정 233 — UI 머티리얼이 읽는 컬렉션 설계 — 9.10절; 이전: 개정 232 — 컬렉션의 렌더 상수 구현 — 9.9절; 이전: 개정 231 — 컬렉션의 렌더 상수 설계 — 9.9절; 이전: 개정 230 — custom primitive data의 이전 프레임 값 — 6.10절; 이전: 개정 229 — 컬렉션의 World 값 — 9.8절; 이전: 개정 228 — 글꼴 샘플 노드의 구현 — 6.15절; 이전: 개정 224 — 그림자를 늘 다시 그릴 머티리얼을 알리는 특성 — 8.3절; 이전: 개정 223 — 물 재질의 SceneDepthWithoutWater, 번역 규칙 버전 17 — 6.10절; 이전: 개정 222 — 표면 물리 재질의 장치 시험 장면 SP — 21장 RT5; 이전: 개정 221 — 표면 물리 재질의 렌더러 그리기, 21장 RT3b; 이전: 개정 220 — 표면 물리 재질을 묻는 플러그인 API, 21장 RT5; 이전: 개정 219 — 표면 물리 재질의 World 쪽 요청, 21장 RT4; 이전: 개정 218 — 표면 물리 재질의 특성과 셰이더, 21장 RT3a; 이전: 개정 216 — 출력마다의 물리 재질, 21장 RT1; 이전: 개정 215 — 광선이 맞은 표면의 물리 재질 설계, 21장; 이전: 개정 214 — Polyte 대체 머티리얼, 4장; 이전: 개정 212 — 번역 규칙 버전 15의 까닭; 이전: 개정 211 — 상주 mip 변환과 전체 상주 표시 — 6.10절, 7.4절; 이전: 개정 210 — 텍스처 표본 배율, 12.5절; 이전: 개정 209 — 구멍 조합이 쓰는 OpacityMask 핀의 경고 — 5.6.1절; 이전: 개정 208 — 효과가 없는 속성의 쿠킹 진단 — 12.8절; 이전: 개정 207 — subsurface profile slab의 산란 표지, 6.11절; 이전: 개정 206 — UI 영역 Additive의 고전 preset, 6장 Surface, 번역 규칙 버전 10; 이전: 개정 204 — 런타임 가상 텍스처의 번역 — 6.8절 진단 111; 이전: 개정 202 — render target 사용 대상 — 8.4절; 이전: 개정 201 — 광선의 그림자 특성, 8.3절; 이전: 개정 199·200 — 변위, Polyte 9장; 이전: 개정 198 — 번역 규칙 버전 7 — 6.8절; 이전: 개정 197 — 번역 규칙 버전 6 — 6.8절; 이전: 개정 196 — 번역 규칙 버전 5; 이전: 개정 195 — Custom HLSL 문맥 인자 이름 `Parameters`, 6.13절; 이전: 개정 194 — 기본 머티리얼 격자의 경계 줄무늬, 11.3절 EC4b; 이전: 개정 192 — `Opaque` 참조 선언의 클래스, 19.4.3절; 이전: 개정 191 — 번역 규칙 버전 4; 이전: 개정 190 — 기본값을 정한 에셋 — 12.8절; 이전: 개정 189 LayerStack 입력 핀의 이름 — 19.13.3절, 개정 188 인스턴스의 레이어 배열을 최상위 필드로 — 4.6.1절, 개정 187 — 빈 경로의 static override — 12.9절; 이전: 개정 185 — 함수에서 없어진 핀, 6.12절; 이전: 개정 184 — 참조 표를 다시 만드는 쿠킹, 12.8절; 이전: 개정 183(SVT 장면 자체 시험 설계 — 6.14절 11항; 이전: 개정 182 — 색 투과 블렌드 LS3; 이전: 개정 181 — specular profile, LayeredSurface 10·12장; 이전: 개정 180 — 입자 공급 헤더를 렌더러의 것 하나로 — 6.9절, 핀 오류 모으기 — 5.6.1절, 원본 `usesDistortion` 필드 삭제; 이전: 개정 179 — 스플라인 메시 사용 대상, 8.4절; 이전: 개정 178 — 맞춤 UV의 채널 수는 결과에 이어진 TexCoord만 센다, 6장; 이전: 개정 177 — 결정 MD4, D3D11 SM5의 텍스처 상한 128; 이전: 개정 176 — 기울기를 직접 계산하는 판, 7.9절; 이전: 개정 175 — 고전 루트 교환 UX11 반영·연결 없는 Tangent 핀 규칙 — 5.6.1절; 이전: 개정 174 — 쿠킹 설정 키에 번역 너겟 버전 — 12.8절; 이전: 개정 173 — 입자가 아닌 메시의 구형 불투명도 — 문맥 값 표의 대체 함수, 6.9절; 이전: 개정 172 — 굴절 사용 여부는 `refractionMethod`로 정함 — 5.6.1절; 이전: 개정 168–171 — Renderer 53장 FU13과 54장 TS1·TS5a의 사용 대상과 셰이더 특성; 이전: 개정 161–167 — LayeredSurface·Toon·Renderer 53장 FU2·FU5·FU6·FU8의 재질 규칙과 셰이더 특성; 이전: 개정 160 — Plume 입자 공급 함수 헤더·사용 대상 이름 — 6.9·8.4절; 이전: 개정 159 — 머티리얼 설정 규칙 — sky·음수 emissive·영역별 블렌드 모드 검사, 6.8절; 157·158은 지형 몫; 이전: 개정 156 — Ignis 접수 — 공용 `MaterialTranslationLinker`·`ApplyMaterialInstanceOverrides`의 SVT, `MPQ-LightBake` 충족, 12장·19.4절; 이전: 개정 155 — MS12b 리뷰 반영·MS12c — SVT 샘플러 셈, 장면 연결의 SVT id, UI 머티리얼 거부, 6.14절; 이전: 개정 154 — MS12b — SVT IR·lowering·HLSL 생성, tile 샘플러 둘, 6.14절; 이전: 개정 153 — MS12a2 — SVT 파라미터 번호는 해석이 대조, 임포터 SVT override는 ObjectRef 값, 6.14절; 이전: 개정 152 — MS12 sparse volume texture 설계, 6.14절; 이전: 개정 151 — 상수 접기는 NaN·Inf 피연산자를 접지 않음·행렬 Select는 스칼라 조건만, 6.5절; 이전: 개정 150 — MS11d 결정 — MaterialSample은 UE처럼 고전 핀 머티리얼을 읽지 않음, 5.6.1절; 이전: 개정 148 — MS11 리뷰 반영 — 비활성 핀 아래 노드를 번역하지 않는 단계 번역, 영역별 숨은 변환(UI·PostProcess·LightFunction·Volume은 영역 표면), 고전 핀 PreintegratedSkin은 InvalidProperty, 5.6.1절; 이전: 개정 147 — MS11a·b 구현 반영(표시 이름 고정 버퍼, 그래프 shading model 수집, MS11d 후속); 개정 146 — 결과 노드 UE 핀(고전 핀 + Surface, 핀 판정·표시 이름 공개 함수, Surface 미연결 숨은 변환, 단계 MS11); 개정 145 — 화면 문구의 UE 제품 이름을 Rocks 이름으로, 19.5절·6장 IR, EditorMetadata 개정 24; 개정 144 — TNR4a 지형 태그 유도 구현·시험 MS-T11b, 12.8절; 개정 143 — 지형 사용 대상 `Terrain` 접수, 8.4절, 지형 TNR4). 개정 142(초안 — Volume 기본 머티리얼 없음(UE와 같음)·VF5 소비자 기록, 11절; 이전: 개정 141 — SP-AS6 MDS-4b 결과·MDS-4 끝, 11.6절; 개정 140 — MDS-4 SandboxSource 타깃 맞춤·판정 불가 실패; 개정 139 — MDS-4 확인 스크립트 이름; 개정 138 — MDS-4 설계 리뷰 반영; 개정 137 — SP-AS6 MDS-4 세부(공급 판정·캡처 시점·재시작 절차); 개정 136 — SP-AS6 MDS-2 스레드 규칙(AS5f); 개정 135 — SP-AS6 MDS-3 구현 기록, 11.6절; 이전: 개정 134 — MDS-2 재리뷰 반영; 개정 133 — MDS-2 구현 리뷰 반영; 개정 132 — MDS-2 구현 세부; 개정 131 — MDS-3 세부(렌더); 개정 130 — MDS-1 구현 기록·MDS-2 세부; 개정 129 — MDS-1 세부; 개정 128 — SP-AS6 개발 머티리얼 셰이더 공급 설계; 개정 127 — Plume 사용 대상·입자 공급 확인·MSR20 산술 의미 테이블; 개정 126 — 스킨 사용 대상의 기본 StaticMesh 입력, 8.4절; 개정 125 — traits 버전 8 lightFunctionAtlasCompatible; 개정 124 — SC24 롤러코스터 연출, 20.24절; 개정 123 — SC23 전시물 바로 보기; 개정 122 — SC22 투명 전시물을 불투명으로 둘러싸기; 개정 121 — SC21 무늬 판; 개정 120 — 물 구 굴절 주의; 개정 119 — SC20 배치 8 × 16·빠른 투어·HDRI 하늘; 개정 118 — SC19 물 줄; 개정 117 — 진단 109 Surface 영역 한정·물 굴절 핀; 개정 116 — 진단 109 SingleLayerWater 규칙; 개정 115 — SC18 얇은 투명 줄, 20.18절; 개정 114 — 진단 108·109 기록·RS9d2 ThinTranslucent 번역 대상·Hair 색 값; 개정 113 — SC17 머리카락 줄 설계, 20.17절; 개정 112 — SC16 눈 줄, 20.16절; 개정 111 — traits 버전 7 irisNormal 기록, 8.3절; 개정 110 — 자기 굴절 해결 기록·레이 트레이싱 반투명 주의, 20.11·20.14절; 개정 109 — 굴절 자기 굴절 원인 정정·Ice·Honey 되돌림, 20.11절; 개정 108 — 쇼케이스 먼 곳 무늬 거르기 SC15, 20.15절; 개정 107 — 셰이더 특성 usedSceneTextures·usesDBufferLookup, DBuffer 조회 기본값, 8.3·6.10절; 개정 106 — Smoke DepthFade·SceneColor 간유리 Frosted Glass, 20.6·20.11절; 개정 105 — 터널 노출 하한·화면 공간 굴절 주의·Crystal IOR 1.8, 20.6·20.14절; 이전: 개정 104 — 쇼케이스 갤러리 12줄 SC13·터널 도입 SC14; 개정 103 — 쇼케이스 자동 투어 SC12·view 시간 공급·반사 capture 자리; 개정 102 — 쇼케이스 갤러리 6 × 8·굴절·고급 노드·이름표 그림자; 개정 101 — 쇼케이스 확장 계획 SC7–SC12·파라미터 격자 홀·전시 메시 설계; 개정 100 — 쇼케이스 SC2–SC5 구현 반영; 개정 99 — 쇼케이스 설계; 개정 98 — Noise LUT 값 대조 리뷰 반영; 개정 97 — Noise LUT 값 대조 구현; 개정 96 — Noise LUT 값 대조 설계·MUT2; 개정 95 — MPQ-NoiseTexture 해소: Noise LUT 함수 번역; 개정 94 — MPQ-SubsurfaceProfile 해소; 개정 88 — 사용자 aggregate `MaterialAggregate`·Aggregate UserDefined, 6.12절; 개정 87 — FindSlot(Name) 다른 pool WrongContext; 개정 86 — DynamicMaterialInstance 자리 MaterialRuntime·실행 오류 코드·렌더 테이블 공간 부모; 개정 85 — 노드 범위를 UE 5.8 전체로 19장, MS3b 리뷰 반영 4.6.1·4.6.2절, 노드 정의 코드 19.13절과 MS1b 리뷰 반영, MS2a 번역기·생성 원문 6.8·7.7절, MS2b 문맥 값·평가 문맥·LWC·공간 변환·스위치 6.9절, MS2c 늦은 진단·파라미터·상수 식 6.10절, MS2d 표면·대표 노멀·추가 출력·BSDF 접기 6.11절, MS2e 속성 집합·함수·레이어 6.12절, MS2f 고급·보조 노드 6.13절). [엔진 구현 계획](../EngineImplementationPlan.ko.md) 14.1·14.4–14.9절의 머티리얼 요구를 구현 스펙으로 정한다. 범위는 다음과 같다.
- 머티리얼 에셋 모델(머티리얼·인스턴스·함수·레이어·파라미터 컬렉션)과 쿠킹 데이터
- 그래프 스키마, typed IR, IR에서 HLSL을 만드는 코드 생성
- 퍼뮤테이션, 파라미터 layout과 상수 식, 인스턴스 override와 static 변형
- 표면 출력 모델(shading model·Substrate 대응)과 렌더러에 넘기는 계약
- 비동기 컴파일·대체 머티리얼·미리보기·hot reload, 쿠킹·에셋 너겟·실행 시 로드
- backend 제약, 에디터가 요구하는 런타임·도구 기능

> **콘텐츠 해시 전환(예정, [ContentHash](../ContentHash.ko.md), 2026-11-28).** 이 문서가 콘텐츠 주소·동일성 판정으로 정한 SHA-256 값(번역 너겟 키, layout 서명(MSR14), 셰이더 집합 id 입력)은 `ContentHash`(BLAKE3-256, 32 byte)로 바뀐다. 하위 호환 없이 일괄 B(CH-B3b)에서 한 번에 바뀌고, 그때 본문과 형식 버전을 고친다. 외부 무결성·프로토콜 SHA-256(CH5)은 남는다.

머티리얼 에디터 화면(그래프 편집 UI)은 에디터 단계의 일이라 범위 밖이다. 이 문서는 에디터가 쓸 런타임·도구 기능만 요구로 적는다(14절).

UE 근거는 UE 5.8.4(`release`, commit `f45729c0b6f097038e72b52d366a62baeca3275b`, 로컬 클론) 원본이다. 경로 약어는 다음과 같다.
- `RE/` = `Engine/Source/Runtime/Engine/`
- `RR/` = `Engine/Source/Runtime/Renderer/`
- `RC/` = `Engine/Source/Runtime/RenderCore/`
- `ED/` = `Engine/Source/Editor/`
- `SH/` = `Engine/Shaders/`
- `CFG/` = `Engine/Config/`
- 그 밖은 `Engine/Source/` 기준으로 적는다.

확인하지 못한 사실은 "미확인"으로 적는다. 근거 없이 채운 항목은 없다.

**관계 문서.**
- [셰이더 시스템](../ShaderSystem/README.ko.md)(개정 12): 원문 규약·바인딩 규약 7.2절·job 키·셰이더 타입과 퍼뮤테이션(P14)·파라미터 구조체(P7)·라이브러리. 이 문서는 그 위에 머티리얼이 만드는 원문과 layout을 얹는다. 충돌은 그 문서의 결정을 따르고, 고칠 곳은 16절에 모은다.
- [렌더 기반](../RenderBase/README.ko.md)(개정 9): 셰이더 집합·바인딩 지도·상수 블록·공유 상수 slot·파이프라인 캐시·정점 입력 타입.
- [에셋 시스템](../AssetSystem/README.ko.md)(개정 8): 에셋·참조 종류·에셋 너겟 키·Cooker.
- [텍스처 스트리밍](../TextureStreaming/README.ko.md)(개정 22) 결정 T4: 텍스처 표본 배율 공급.
- [Renderer](../Renderer/README.ko.md)(개정 3): GBuffer 배치·조명 평가·pass 목록과 pass 셰이더, 그리고 14절 "렌더러가 머티리얼에 요구하는 계약"(`SurfaceAttributes`와 머티리얼 함수, shading model·블렌드 모드·영역 번호표, pass별 경로·퍼뮤테이션, 경계표, 이 문서 요구의 처리). 이 문서는 그 계약에 맞춘다(10.1절). 두 문서의 정합 결과는 10.4절이다. 이 문서에서 "Renderer 스펙"이라 부른다.
- [노드 그래프](../NodeGraph/README.ko.md)(개정 2): 그래프 문서 모델(`GraphDocument`)·노드 서술 등록표·`GraphSchema`·변경·undo·복사·의미 바이트·migration. 머티리얼 그래프는 그 위의 도메인 schema다(3.2·4.3·5.2·5.5·14절).

**용어 방침.** UE 구조는 따르되 이름은 Rocks 이름을 쓴다. UE의 클래스·함수·CVar 이름은 대응표(2절)와 "UE 5.8 방식" 테이블·근거에만 적는다. shader·pass·BSDF·closure·GBuffer·uniform·sampler·permutation처럼 업계에서 함께 쓰는 말은 그대로 쓴다. 계획 문서에 이미 있는 Rocks 이름(MaterialSchema·MaterialCompiler·MaterialRuntime·MaterialCook·CompileCoordinator·PreviewSession)은 그대로 쓴다.

**UE 레거시 제외.** UE가 하위 호환을 위해 남긴 경로는 따르지 않는다(사용자 원칙). 다만 UE 5.8은 "이름은 legacy이지만 기본값인" 경로를 갖고 있어(6.1절 번역기, 10.2절 shading model) 조사에서 기본 여부와 레거시 표시를 따로 확인했다.

상태 표기는 AssetSystem과 같다: **구현**(동작·시험), **계약**(API·형식이 있고 미지원 값은 명시 오류), **후속**(API도 없음). MS3a(에셋 클래스 골격) 말고는 **설계**다. 노드 목록의 상태 "구현"·"TODO"는 19.2절 정의다.

## 장 목록

- [1. 결정 요약](01-DecisionSummary.ko.md)
- [2. 용어 대응](02-Terms.ko.md)
- [3. 모듈 배치와 의존](03-Modules.ko.md)
- [4. 에셋 모델](04-AssetModel.ko.md)
- [5. 그래프 스키마](05-GraphSchema.ko.md)
- [6. IR](06-IR/README.ko.md)
- [7. 코드 생성](07-CodeGeneration.ko.md)
- [8. 퍼뮤테이션](08-Permutations.ko.md)
- [9. 파라미터](09-Parameters.ko.md)
- [10. shading model과 출력](10-SurfaceModel.ko.md)
- [11. 비동기 컴파일·대체 머티리얼·미리보기·hot reload](11-CompilePreviewReload.ko.md)
- [12. 쿠킹과 에셋 너겟, 실행 시 로드](12-CookingAndLoad.ko.md)
- [13. backend 지원표와 제약](13-BackendSupport.ko.md)
- [14. 에디터 요구](14-EditorRequirements.ko.md)
- [15. 단계와 완료 기준](15-Stages.ko.md)
- [16. 다른 문서에 반영할 요구](16-OtherDocRevisions.ko.md)
- [17. 결정 사항](17-Decisions.ko.md)
- [18. 개정 이력](18-Revisions.ko.md)
- [19. 노드 목록과 머티리얼 체계 대응(UE 5.8 전수)](19-NodeCatalog/README.ko.md)
- [20. 머티리얼 쇼케이스(Sandbox)](20-Showcase.ko.md)
- [21. 광선이 맞은 표면의 물리 재질](21-RenderTracePhysicalMaterial.ko.md)
