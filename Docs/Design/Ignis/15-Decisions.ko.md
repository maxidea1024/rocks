# Ignis — 15. 결정·UE와 다른 점·개정 기록

[목차](README.ko.md)

## 15. 결정·UE와 다른 점·개정 기록

### 15.1 결정

| ID | 결정 | 고르지 않은 안과 이유 |
| --- | --- | --- |
| IGD1 | 두 백엔드가 같은 추정식(GPU Lightmass식 경로 추적: NEE·MIS·Russian roulette)을 쓴다(7장) | CPU는 CPU Lightmass식 photon map + final gather: 두 백엔드 결과의 기댓값이 달라 CPU↔GPU 대조가 불가능하고, 백엔드를 바꾸면 화면이 바뀐다 |
| IGD2 | 백엔드 선택은 `Auto`·`Cpu`·`Gpu`. `Auto`는 GPU 조건(8.4절)을 보고 고른 이유를 Info로 남긴다. `Gpu` 명시에서 조건 미달은 오류(3.3절) | `Gpu` 실패 때 CPU로 조용히 대체: 사용자가 고른 것과 다른 일이 일어난다 |
| IGD3 | 두 백엔드 모두 자식 프로세스 `IgnisWorker`에서 돈다(3.6절) | GPU를 에디터 프로세스 안에서(GPU Lightmass): 장치 분실·TDR·crash가 에디터를 죽이고, 취소·재개·headless 경로가 갈린다 |
| IGD4 | 런타임 데이터 형식은 UE 5.8과 같다(9장) | 자체 형식: 렌더러가 UE 표본 식을 그대로 옮길 수 없고, UE 결과를 가져오는 길이 닫힌다 |
| IGD5 | 결정성: Owen-scrambled Sobol + 정수 hash, 표본 번호 순서 누적, seed = (굽기 키·LOD, 할당 안 texel 위치)(3.5·7.3절) | 부동소수 원자 더하기·스레드 순서 누적: 재개·반복 굽기 checksum이 달라진다 |
| IGD6 | 머티리얼은 Material IR을 CPU에서 평가한다(6장) | UE처럼 GPU로 텍스처에 렌더: 계획 14.10절이 GPU 없는 굽기를 요구한다 |
| IGD7 | irradiance cache를 두지 않는다 | GPU Lightmass식 cache: 원자 더하기 순서로 결과가 바뀐다. 품질은 표본 수·denoise로 맞춘다. 측정(IG-P)에서 시간이 문제면 결정적인 cache(고정 순서 2단계)를 별도 결정으로 다룬다 |
| IGD8 | 추정식을 C++와 HLSL로 따로 쓰고 단일 경로 시험으로 같음을 확인한다(8.1·13.4절) | 한 원본에서 두 언어 생성: 생성기 비용이 크고, 디버깅이 어려워진다 |
| IGD9 | GPU는 compute 셰이더 inline ray query. Graphics에 가속 구조 최소 API를 정식으로 넣는다(IG-RT, 14.2절) | RT pipeline(raygen·hit·SBT): 머티리얼 셰이더를 hit에서 돌리지 않아 필요 없고, API 면적이 크다 |
| IGD10 | 경로 최대 반사 32, 첫 반사부터 러시안 룰렛(GPU Lightmass 그대로, 7.4절) | CPU Lightmass식 간접 반사 3회 상한: 닫힌 실내에서 에너지를 잃고 white furnace 정답(13.3절)과 어긋난다 |
| IGD11 | portal은 하늘 표본 분포를 portal 방향 50% + cube 중요도 50%로 섞는다(MIS, 7.4.2절) | UE CPU Lightmass식 portal 방향만 표본: portal 밖 하늘 기여의 분산이 커진다 |
| IGD12 | 라이트맵 텍스처는 LOD 그룹 규칙대로 스트리밍한다(9.7절) | UE 기본(`GAllowStreamingLightmaps` 거짓 — 상주): 큰 레벨의 메모리 예산을 넘는다. 계획 14.10절 "lightmap mip을 streaming budget에 포함" |
| IGD13 | 라이트맵 UV가 없는 Static 메시는 굽기에서 가림·반사에 참여하고 라이트맵은 받지 않는다. 런타임은 볼륨 라이트맵(4.1·11.3절) | GPU Lightmass처럼 장면에서 뺌: 가림이 사라져 빛이 샌다 |
| IGD14 | WorldSettings를 선행 단계 WT로 정식 구현하고 그 위에 레벨 굽기 설정을 둔다(14.1절) | LevelAsset 필드·프로젝트 설정에 임시로 둠: 없는 기반을 우회하는 임시안이다(사용자 결정 2026-12-16 — "임시로 하지 말고 정식 구현이 먼저") |
| IGD15 | seam 값을 따로 맞추지 않는다(10.2절, UE와 같다) | 후처리에서 seam 양쪽을 최소 제곱으로 맞춤(개정 1): UE에 없는 추가이고 seam 테이블 캐시·풀이 비용이 들며 UE 결과와 멀어진다. 개정 1의 근거(GPU Lightmass seed가 가상 위치라 다름)는 리뷰에서 틀린 것으로 확인됐다 — GPU Lightmass seed도 라이트맵 안 위치다 |
| IGD16 | 볼륨 조명은 볼륨 라이트맵만(UE 5.8 기본). indirect lighting cache는 두지 않는다 | UE 옛 방식까지: UE도 기본이 아니고, 같은 역할의 형식이 둘이 된다 |
| IGD17 | OIDN의 TBB 의존을 받아들이고 `IgnisWorker`에만 링크한다(14.4절) | 자체 denoiser: UE가 쓰는 OIDN `RTLightmap`과 같은 품질을 내기 어렵다(어려우면 외부 lib 규칙) |
| IGD18 | Stationary 정적 그림자는 두 백엔드 모두 SDF(UE CPU Lightmass 기본)다. 면적 그림자는 선택(7.5절) | GPU Lightmass식(SDF 없음, 가림 값): UE 런타임 형식(9.3절)의 뜻과 맞지 않고 그림자 경계 upsample 품질이 떨어진다 |
| IGD19 | 정점 색·world 위치·인스턴스 값을 읽는 머티리얼은 인스턴스 공간에서 정확히 평가한다(6.3·6.5절) | UE CPU Lightmass식 상수화(정점 색 1·위치 0): 정점 색으로 칠한 벽이 굽기에서 흰색이 된다. GPU Lightmass(hit마다 셰이더)와 같은 뜻을 택한다 |
| IGD20 | 바뀌거나 지워진 Static 광원을 관련 광원으로 가진 primitive와 그 광원을 포함한 볼륨 라이트맵은 에디터에서 미구움이다(11.3절) | UE처럼 광원만 무효(Guid 교체): 옛 라이트맵의 직접광과 동적 직접광이 겹친다. 계획 14.10절 이중 가산 금지에 어긋난다 |
| IGD21 | 진행 중 미리보기는 두 백엔드 모두 tile 스냅샷(파일 + 진행 JSONL)으로 내고, 굽기 중 편집은 새 revision으로 처음부터 다시 쌓는다(12.7절) | 에디터 프로세스 안 GPU 굽기로 미리보기(GPU Lightmass): IGD3과 충돌. 편집을 무시하고 끝난 뒤 stale 표시(CPU Lightmass): 대화형 조명 작업이 안 되고 계획 14.10절 progressive preview 요구에 못 미친다 |
| IGD23 | 조명 시나리오는 여러 벌 가운데 한 벌을 고르는 것만 한다(UE Lighting Scenario와 같다). 라이트맵·볼륨 라이트맵 여러 벌을 시간대에 따라 섞는 혼합은 하지 않는다(사용자 결정 2026-12-16 — "라이트맵 블렌딩은 고려하지마. 현실적으로 무리가 따르는듯") | 낮·밤 혼합: 벌 수만큼 메모리·스트리밍 예산, 두 벌 표본 셰이더, Stationary 그림자 마스크·반사 capture 밝기까지 섞어야 해 비용이 크다. 계획 14.10절 LT04의 "혼합" 사례는 이 결정으로 뺀다 |
| IGD22 | LOD는 UE와 같이 LOD 원본이 있으면 LOD마다 굽고, 자동 생성 LOD만 있으면 LOD 0을 공유한다(4.1절) | 늘 LOD 0만 굽고 공유(개정 1): 가져온 LOD는 UV·형상이 달라 조명이 틀린다 |
| IGD24 | 라이트맵 atlas 텍스처는 `LevelLightingData` 옆 별도 `Texture2D` 패키지이고 ImportRecord 소유자가 `LevelLightingData`다(14.6.4절, Font FD18과 같다) | UE처럼 `_BuiltData` 패키지 안 하위 텍스처: Rocks 에셋 규칙(Asset의 Outer는 Package, 패키지당 대표 에셋 하나 — 에셋 시스템 6.1절)과 맞지 않고, 쿠킹 처리기·스트리밍·컴포넌트 로더가 대표 에셋 단위다 |
| IGD25 | `LevelAsset.lightingData`는 Soft 참조이고 게임 레벨 로더가 레벨과 함께 읽는다(14.6.7절). World에는 AssetId만 넘기고 등록부가 lease를 얻어 테이블을 복사한다(14.6.6·14.6.8절) | Hard 참조: 자료 실패가 레벨 적재 실패가 되어 미구움 규칙(13.8절)과 맞지 않는다. World에 에셋 객체 handle: Registry가 달라 수명이 맞지 않는다(에셋 시스템 6.1절) |
| IGD26 | LQ 라이트맵 디코딩의 LogL은 인코딩(Lightmass `GetLUVW`)과 같은 휘도 계수 0.3·0.59·0.11로 구한다(14.6.5절). CPU 디코딩과 RS7e 셰이더가 이 계수를 직접 쓴다 | UE 5.8 셰이더의 `Luminance()`: 기본이 작업 색 공간 계수(0.2126·0.7152·0.0722)라 Lightmass가 0.3·0.59·0.11로 인코딩한 값과 어긋나 색 있는 빛의 LQ 밝기가 달라진다. 인코딩과 디코딩은 같은 계수여야 왕복이 맞는다 |
| IGD27 | Level 인스턴스의 볼륨 라이트맵은 주 Level 자료 안에 인스턴스마다 따로 두고(`VolumeLightmapEntry::levelInstance`) 등록부가 인스턴스 Guid로 찾는다(14.6.8절). UE는 소유 Level 볼륨 하나에 합치고 소유자가 아닌 Level은 볼륨을 장면에 넣지 않는다(`EN/Private/Level.cpp:3486–3490, 3739–3743`) | 인스턴스를 내리면 그 벽돌도 빠져야 한다(UE는 내린 인스턴스 자리의 벽돌이 남는다) |
| IGD28 | 라이트맵 굽기 시험의 기본 장면은 Cornell box 레벨이다(13.3.1절 — 사용자 결정 2026-12-18 "라이트맵 빌드 테스트는 코넬 박스 형태로 구성한다음해"). 시험은 광원·이동성·칸막이 같은 변형만 더한다 | 시험마다 따로 만든 장면: 결과를 서로 대조하기 어렵고 다중 반사·색 번짐이 드러나지 않는 장면이 섞인다. 식 정답 장면(white furnace·평면)은 정답 계산을 위해 따로 둔다 |
| IGD29 | 라이트맵 UV 검사기는 굽기가 실제로 읽는 채널(제약을 적용한 `lightMapCoordinateIndex`)을 검사한다(14.7.4절) | UE 일괄 보고 `CheckLightMapUVs`처럼 좌표 번호 0 이하·채널 둘 이상이면 1을 검사: 굽기 보고에 굽기가 쓰지 않는 채널의 결과가 들어간다(UE Lightmass도 `LightMapCoordinateIndex`를 쓴다) |
| IGD30 | UE `FLayoutUV` 결과와의 chart 수·면적 비 대조는 IG-U(13.9절)에서 한다. IG2는 해석 가능한 입력(평면·상자·원통·격자)으로 배치 규칙을 확인한다(14.7.5절) | IG2에서 대조: UE가 만든 라이트맵 UV를 담은 교환 묶음이 아직 없어 대조 기준이 없다 |
| IGD31 | 굽기 설정 형(`LightBakeWorldSettings`·enum·범위 검사)은 새 런타임 모듈 `StaticLightingTypes`(Core·ObjectRuntime·CoreTypeBindings만 — World가 이미 쓰는 것)에 두고 World와 `StaticLighting`이 함께 쓴다(14.8.1절) | `StaticLighting`에 두고 World가 의존: Texture·AssetRuntime·GraphicsTypes가 World에 공개로 들어와 "World는 텍스처 모듈을 모른다"·14.6.1절 원칙이 깨진다. World에 두기: `LevelLightingData` 헤더 snapshot을 `StaticLighting`이 담을 수 없다 |
| IGD32 | 형식 판이 다른 `LevelLightingData`·`BakeScene`은 `CorruptData`다 | `UnsupportedVersion`: `ErrorCode`에 없다(에셋 진단 코드에만 있다). 기존 `Validate`도 `CorruptData`다 |
| IGD33 | 추출은 조작 집합(편입 Level 전부 — 광원·하늘·볼륨·가림)과 굽기 집합(`buildLevels` — 할당)을 나눈다. UE `ShouldOperateOnLevel`·`ShouldBuildLightingForLevel`과 같다 | 굽기 집합만 담기: 굽지 않는 Level의 벽·광원이 사라져 결과가 편입 상태와 달라진다 |
| IGD34 | LOD 공유 UV 대조(IGN009)는 IG3d가 함수와 손으로 만든 LOD 시험까지 만들고, 추출 경로 시험은 축소 LOD 빌드가 생기는 단계가 더한다(RQ-IG8) | IGN009를 미룸: 축소 LOD가 생길 때 대조 규칙이 없다. 원본 LOD로 시험: 원본이 있는 LOD는 공유가 아니라서 만들 수 없다 |
| IGD35 | 하늘 광원이 둘 이상이면 굽기 키가 가장 작은 것을 쓰고 나머지마다 IGN029 | UE GPU Lightmass(나중 등록한 것): Rocks 등록 순서는 결정적이지 않다. CPU Lightmass(모두): 런타임 렌더러는 하늘 하나만 써서 굽기와 런타임이 어긋난다 |
| IGD36 | `BakeScene` Settings chunk에는 결과를 바꾸는 값만 넣는다. backend·진행 막대·workload·예산은 worker 인자로 넘긴다 | 설정 전부: 진행 막대를 바꿔도 revision이 바뀌어 재개가 깨진다(4.5절 "실행 환경은 넣지 않는다") |
| IGD37 | 추출은 메시·텍스처 원본을 에디터 패키지 집합(`EditorPackageSet::Open`)에서 읽고, 새로 연 패키지는 끝에 닫는다. UE Lightmass가 에디터 `UStaticMesh` 원본 모델을 읽는 것과 같다 | 컴포넌트 렌더 사본(`ComponentAssetLoader` lease): 에디터 AssetManager는 `EditorAssetSource`가 쿠킹한 객체라 원본 bulk가 없다. 연 패키지를 그대로 둠: 큰 레벨 굽기마다 메시 패키지가 쌓인다 |
| IGD38 | 메시 원본을 열 수 없거나 빌드할 수 없으면 Error IGN032로 막는다(IGN030과 같은 규칙) | 렌더러처럼 빼고 진행: 쿠킹 사본은 그려지는데 굽기만 빠지면 결과가 조용히 어긋난다. Result 실패: 사용자가 어느 컴포넌트인지 알 수 없고 다른 진단을 한 번에 보지 못한다 |
| IGD39 | 원본 없는 텍스처는 에디터 패키지 Texture의 `platformData`(차이 저장)를 풀고 IGN023으로 알린다. 원본·쿠킹 풀기 함수는 TextureTools 공용 API다 | AssetManager lease로 쿠킹 사본 받기: 비동기라 추출 결과가 적재 상태에 따라 달라진다. Ignis 안에 디코더: 머티리얼 평가(6.4절)·다른 도구와 중복된다 |
| IGD40 | IG3e를 둘로 나눈다: ISM(IG3e1)은 지금, Terrain(IG3e2)은 지형 조합 머티리얼 instance(지형 TN5·TNR1c)가 생긴 뒤(RQ-IG9 — 그 전에는 IGN010 detail 2). ISM 인스턴스 world는 인스턴스 × 컴포넌트를 행 Gram-Schmidt로 직교화한 값(UE 렌더·GPU Lightmass와 같다)이고 LOD 0만 넣는다. IGN010은 굽기 집합 컴포넌트만 낸다 | Terrain을 지형 머티리얼 하나나 엔진 기본 머티리얼로 지금 추출: layer blend가 빠져 반사 색이 조용히 틀린다. CPU Lightmass식 곱만: 렌더 기하와 shear가 달라진다. 굽기 LOD마다 인스턴스: UE는 ISM에 LOD 0만 쓰고, 표본점이 없는 가림 LOD는 어떤 광선에도 맞지 않는다. 굽기 집합 밖에도 IGN010: 굽지 않는 Level마다 알림이 쌓인다 |
| IGD41 | 굽기가 읽는 텍스처 값은 호스트 에디터 프로필로 돌린 텍스처 빌드(쿠킹과 같은 규칙 — 보정·위도·경도 → cube·`maxTextureSize`·합성·형식 선택)에서 쿠킹 LOD 편향과 마지막 손실 부호화만 뺀 값이다(TextureTools `BuildTextureLinear` — 형식 표본 규칙: 인코더 채널 배치 → 값 범위 → view swizzle). 하늘은 UE scratch cube(`CopyCubemapToCubeFaceColorPS`)처럼 첫 mip bilinear·이음매 없는 면 경계·하반구 섞기·a = 1·FP16 범위(32F는 배율 되돌림)·half 반올림이다. IES는 `TextureLightProfile`만 받고 밝기 둘을 모든 광원 종류에 담는다 | 원본 mip 0을 그대로 풀기(IG3d3): 보정·위도·경도 원본·크기 제한이 빠져 UE 에디터 화면과 값이 다르다. 쿠킹된 압축 값을 풀기: UE도 압축된 자원으로 굽고 쿠킹 너겟을 다시 쓸 수 있다. 그러나 압축 오차와 형식 대체(Android ASTC LDR — HDR 하늘이 [0, 1]로 잘림)가 프로필마다 달라 같은 장면이 프로필마다 다르게 구워진다. 압축 오차는 에셋의 뜻이 아니다. 대상 플랫폼 프로필로 빌드하기: 같은 이유로 기각한다. 선택안도 프로필(LOD 그룹·형식 범위)에 달리므로 호스트 에디터 프로필로 고정하고 쿠킹 편향을 뺀다(UE 에디터 자원과 같은 mip 사슬). 선택안의 비용: 굽기마다 빌드(mip 사슬·보정)를 다시 돌리고, 6.4절 캐시 키가 유효 빌드 설정·`TextureBuildVersion`까지 넓어진다. 캐시가 이 비용을 덮는다. 상자 평균 축소: UE는 첫 mip만 읽는다. UE의 그다음 단계(GGX prefilter mip 0·8면체 다시 표본)는 재현하지 않는다(15.2절) |
| IGD42 | 굽기 번역 대상은 호스트 에디터 프로필 첫 셰이더 형식 사실 + 품질 None + `lightBake`다. 렌더 경로 표지는 `renderPaths`에 Deferred가 있으면 Deferred다(14.9.1절) | 품질 High(UE 에디터 기본): QualitySwitch를 쓰는 머티리얼이 런타임(None)과 다른 입력으로 구워진다. 대상 플랫폼 형식: IGD41과 같은 이유로 프로필마다 굽기가 달라진다 |
| IGD43 | 격자 평가의 미분은 2 × 2 quad 차분(`ddx_fine` 규칙)이고 Implicit mip은 그 미분의 D3D LOD 식이다(14.9.2·14.9.4절). 격자 quad는 삼각형마다 외삽한다(14.9.5절 — 인스턴스 격자, 재질 공간 캔버스 개정 36). 정점 평가만 미분 0(IGN021). 개정 26까지의 "미분 0"을 바꾼다 | 미분 0: 재질 공간 128 격자에서 고해상 텍스처를 mip 0으로 표본해 aliasing이 생기고 UE(GPU 렌더 미분)와 값이 다르다. 식 자동 미분: GPU 결과(quad 차분)와 뜻이 달라진다 |
| IGD44 | 라이트맵 할당이 없는 인스턴스(가림 전용)의 인스턴스 공간 머티리얼은 정점에서 평가하고 hit에서 보간한다(14.9.5절, IGN021) | 재질 공간 값으로: 정점 색·world 값이 조용히 빠진다. 할당 없는 인스턴스에 임시 UV 배치: 가림 메시마다 IG2 배치를 돌려야 하고 해상도 근거가 없다 |
| IGD45 | Grayscale 수동 감마 근사(`MATERIAL_MANUAL_GRAYSCALE_SRGB`)는 굽기에 적용하지 않는다(14.9.4절) | 호스트 형식대로 적용: 빌드 값은 이미 정확히 선형화되어 두 번 바뀐다 |
| IGD46 | 표면 채널 다섯을 모두 `lightBake` 번역 하나로 평가한다(14.9.5절) | UE처럼 Translucent·Modulate 색만 Lightmass 상수 없는 번역: 그 값은 내보내기 view의 시점 값에 기대 뜻이 없고 번역이 둘로 는다 |
| IGD47 | 재질 공간 한 변을 2의 거듭제곱으로 올리고, 이방성 filter는 mip filter가 같은 등방 filter로 평가한다(점 mip → Bilinear, 선형 mip → Trilinear — 14.9.4·14.9.5절, 개정 50) | UE `TruncToInt` 크기: GPU 백엔드 배열 층이 크기 등급마다 하나라 층이 크기 수만큼 는다. 이방성 재현: 표본 수와 자리를 구현이 정해 대조할 기준이 없다. 둘 다 Trilinear(개정 49까지): 기본 그룹의 점 mip을 섞어 화면과 다르다 |
| IGD48 | 해석기의 초월 함수는 float 피연산자를 double DeterministicMath로 계산해 한 번 반올림한 값이다. DXC가 펼치는 함수(`exp`·`log`·`log10`·`pow`·`atan2`)는 특수값만 전개식의 IEEE 결과, 드라이버가 정하는 DXIL 연산(`tan`·`asin`·`acos`·`atan`·`sinh`·`cosh`·`tanh`)은 수학 극한을 따른다(14.9.2절 — 개정 32 고침) | GPU 전개식 재현(`exp2(y·log2 x)` 등을 float로 그대로): GPU마다 근사 오차가 달라 재현할 기준이 없고 정확도만 떨어진다. CRT 함수: 기계마다 값이 다르다 |
| IGD49 | WARP 대조는 생성 원문 전체를 8 × 8 렌더 타깃 픽셀 셰이더로 그려 Preview 결과를 읽는다(14.9.7절) | 연산마다 손으로 쓴 compute 셰이더: 생성 원문을 거치지 않아 원문 식과의 차이를 못 잡고, compute 미분은 SM6.6 quad 규칙에 기대야 한다 |
| IGD50 | 해석기는 비정규 수를 IEEE 그대로 보존하고, WARP 대조는 비정규 수와 ±0을 같은 분류로 본다 | FTZ로 평가: DXC에 `-denorm`을 주지 않아 GPU 처리가 정해지지 않으므로 기준이 없고, CPU 결정성은 보존으로도 같다. 비정규 수를 대조에서 뺌: 곱하기·`Convert` 경계 시험이 없어진다 |
| IGD51 | 조건 가지에 남은 `Pending`은 형별 0으로 평가하고, 굽기 조건 값이 그 가지를 고른 담는 칸(helper·다른 삼각형 칸 제외 — 개정 36)이 있으면 IGN033 detail 3이다 | 계약 위반으로 늘 거부: 번역이 Warning으로 통과시킨 머티리얼을 쓰지 않는 가지 때문에 굽지 못한다. 조용히 0: 진단이 가리키는 미완성 값을 구워 결과가 틀린 줄 모른다 |
| IGD52 | WARP 대조 시험은 EngineTests(Ignis 시험)에 두고 D3D12 WARP 장치로 그린다. EngineTests의 "GPU 시험 제외" 규칙은 하드웨어 GPU 시험에 대한 것이고, WARP는 CPU 소프트웨어 장치라 예외다. 장치를 못 만드는 호스트(Windows 밖 포함)는 WARP 부분만 SKIP이다(14.9.2절 IG4a2c) | Sandbox self-test로 옮김: Sandbox는 Game 타깃이라 Release에서 Developer 모듈에 닿지 못하는데 대조에는 Developer 모듈 Ignis의 평가기와 ShaderCompiler가 필요하고, 실패가 엔진 시험 결과에 모이지 않는다. CPU 부분만 EngineTests에 두고 그리기는 따로: 한 경우의 IR·CPU 값·GPU 값을 한 곳에서 대조하지 못한다 |
| IGD53 | `SubsurfaceProfile` 값은 늘 행 0(기본 profile)으로 굽는다. 인스턴스 override도 null 아닌 profile 연산도 없는 조합만 정확이고, 나머지는 근사(IGN021)다(개정 42) | 런타임 행을 흉내 내기: 렌더러 profile 표 행은 등록 순서가 정해 굽기 때 알 수 없다. UE 내보내기도 그때 에디터 장면 표의 행을 읽어 결정적이지 않다 |
| IGD54 | 컬렉션 기본값 펼치기(base 사슬·override·UE 배치)는 Material 모듈 공용 함수 `FlattenParameterCollection` 하나이고 쿠킹 layout 계산도 이 함수를 쓴다 | 굽기에 따로 두기: 같은 배치를 두 곳에서 계산한다(공용 유틸리티 중복 금지). 런타임 렌더러가 컬렉션 버퍼를 채울 때도 같은 함수다 |
| IGD55 | 굽기의 파라미터 표·연결은 쿠킹 처리기에서 뺀 공용 클래스 `MaterialTranslationLinker`(MaterialCook)와 `ApplyMaterialInstanceOverrides`(Material)로 만든다. 연결 실패는 오류(IGN033)다(개정 42) | `ResolveMaterialInstanceParameters`만 부르기: 에디터 패키지의 쿠킹 표가 비어 인스턴스 override가 조용히 빠진다. 굽기 전에 머티리얼을 쿠킹하기: 셰이더 묶음까지 만들어야 하고 쿠킹 대상에는 `lightBake` 번역이 없다. IR 기본값으로 대신하기: 틀린 값을 조용히 굽는다 |
| IGD56 | 파라미터에 기대는 Uniform 식 가운데 상수 프로그램이 접는 부분은 해석기가 계산하지 않고, 런타임 함수 `EvaluateMaterialConstants`가 만든 상수 블록 칸을 읽는다. 그 함수의 초월 함수는 DeterministicMath로 바꾼다(개정 46) | 셰이더 규칙으로 계산하고 오차 줄로 대조(개정 41–45): 0 제수·반올림·나머지의 뜻이 달라 구운 값이 화면과 다르다. 해석기에 preshader 규칙을 한 벌 더 두기: 같은 규칙이 두 곳에 생긴다. CRT를 그대로 두기: 구운 결과가 기계마다 다르다 |
| IGD57 | 머티리얼 텍스처 값에는 쿠킹 view swizzle을 적용하지 않는다. ASTC 노멀 배치만 A를 G로 옮긴다(14.9.4절 — 개정 50) | 적용한 값: 런타임 view는 항등이라 LOD 그룹이 데이터인 단일 채널 텍스처의 Data 표본이 런타임과 다르다. Normalmap만 적용(개정 49): 비압축으로 대체된 노멀의 B·A를 잃는다. 아무것도 하지 않음: ASTC 노멀의 Y를 읽지 못한다 |
| IGD58 | 텍스처 검사(크기·샘플러·진단)와 texel 빌드를 나누고, texel은 캐시에 없는 표면이 쓰는 것만 byte 상한 묶음으로 만든다(14.9.4절) | 장면 텍스처를 모두 풀어 둠: 4096² 사슬 한 장이 약 341 MB라 메모리가 텍스처 수에 비례한다. float16으로 줄여 모두 둠: 값이 바뀌고 비례는 그대로다 |
| IGD59 | 격자 덮기는 1/256 texel 정수 변 함수다 | float·double 변 함수: 이웃 삼각형이 나눠 쓰는 변에서 반올림이 달라 틈·겹침이 생길 수 있고 GPU 격자와도 맞지 않는다 |
| IGD61 | 인스턴스 격자는 중심 덮기 뒤 빈 texel을 보수적으로 한 번 더 덮는다(14.9.9절 — 개정 54) | 중심 덮기만: 한 texel보다 가는 chart가 값을 갖지 못한다. 가장 가까운 값으로 채우기: 다른 삼각형의 값이다 |
| IGD60 | 표면 캐시는 선택 인자다. 없으면 모두 평가한다 | 필수 인자: 시험과 캐시를 끈 도구가 빈 캐시를 만들어야 한다. 추출이 스스로 캐시를 엶: 호스트가 이미 연 캐시와 설정·메모리가 둘이 된다 |
| IGD62 | 항목 지문에는 UE가 라이트맵을 떼는 값만 넣고, 나머지 입력은 레벨 지문에 넣는다(개정 58) | 머티리얼까지 항목에 넣기(개정 56): 머티리얼을 조절하는 동안 구운 조명이 사라지고, 그리기 판정이 머티리얼 번역을 기다린다. 환경 지문을 따로 저장하기(개정 56): 쓰는 곳이 없다 |
| IGD63 | 항목 지문은 추출과 판정이 같은 함수로, 레벨 지문은 추출만 만든다(개정 58) | 레벨 지문을 만드는 계산기를 따로 두기(개정 56): 머티리얼 요약 캐시와 낡음 추적이 필요하고 추출과 어긋날 수 있다 |
| IGD64 | 메시 모양 키만 캐시하고, 낡음은 저장 전 세대·파일 지문으로 본다(개정 58) | 편집 알림(CU5)을 구독해 무효로 하기: 재임포트·파일 교체처럼 알림이 없는 길을 놓친다 |
| IGD65 | 광원 키 테이블과 광원 답은 등록부가 갖고 hook은 World 상태가 없다 | Ignis의 World subsystem: 등록부가 이미 World마다 있고, 바뀐 답을 알리는 것도 등록부다 |
| IGD66 | 굽던 때 있던 Level이 빠져 있으면 없는 관련 광원을 유효로 본다 | 늘 무효로 보기: 하위 Level 하나만 열거나 Level을 스트리밍하면 모두 미구움이 된다 |
| IGD67 | 지문과 관련 광원은 provider가 조명 자료의 에디터 패키지에서 읽어 등록부에 테이블로 준다(개정 59) | 올린 자료에서 읽기(개정 58): 에디터 원천도 쿠킹한 꼴을 주므로 EditorOnly 칸이 비어 판정이 늘 유효가 된다. 쿠킹 형식에 런타임 필드로 넣기: 게임이 쓰지 않는 칸이 형식에 남는다. 에디터 원천만 EditorOnly 칸을 남기기: 모든 에셋의 쿠킹 꼴과 캐시 키가 둘로 갈린다 |
| IGD68 | Embree 4.5.0을 원본으로 들여 x64 SSE2·Arm64 NEON 하나씩으로 빌드하고, 근사 역수 명령을 정확한 나눗셈으로 바꾼다 | 실행 때 CPU를 보고 경로 고르기(UE 배포판 방식): 기계마다 결과가 다르다. 근사 명령 그대로: Intel과 AMD의 bit가 다르다. 직접 BVH: 검증 비용이 크다 |
| IGD69 | 서드파티 manifest에 `exceptions` 선언을 더한다(`rtti`와 같은 모양) | 예외 끄고 `throw`를 종료로 바꾸기: 메모리 상한 초과(IGN019)가 오류가 아니라 프로세스 종료가 된다 |
| IGD70 | 광원 밝기 환산(단위·IES)은 추출이 런타임 함수로 하고 `BakeLight`는 결과 한 값만 담는다 | IgnisCore가 환산: 런타임과 같은 식이 두 벌이 된다 |
| IGD71 | 표본열은 정점마다 4차원 Owen Sobol 하나, seed를 갈아 이어 간다 | 24차원 Sobol + PCG(개정 1): 정점 4부터 층화가 없고 차원 테이블이 크다 |
| IGD72 | texel 부분 위치는 2 × 2 칸마다 하나인 고정 네 점 | Halton 앞 4점(개정 1): 한 칸에 둘이 들고 평균이 texel 중심이 아니다 |
| IGD73 | 라이트맵을 받는 texel의 shading 법선에 법선 맵을 넣지 않는다 | 넣기(개정 1): 런타임이 방향성 라이트맵에 법선 맵을 또 적용해 두 번이 된다 |
| IGD74 | 첫 광선이 무효한 뒷면에 닿은 표본은 하늘·간접 항의 나눌 수에서만 뺀다. 직접 항은 모든 표본으로 나눈다(개정 63) | 값 0으로 세기(개정 1): 벽에 조금 묻힌 texel이 어두워진다. 직접 항까지 버리기(개정 60, UE GPU Lightmass): 직접 항이 방향 표본의 결과에 따라 골라져 치우친다 |
| IGD75 | 단위 파일이 자기 조건을 담고 manifest는 없다 | manifest를 단위마다 고쳐 쓰기: 쓰다가 죽으면 파일과 manifest가 어긋난다 |
| IGD76 | Tryout World의 구운 조명 유효성은 시작할 때의 답을 끝까지 쓴다 | 편집 World처럼 프레임마다 갱신(개정 58): 게임이 Static 광원을 끄는 순간 구운 조명이 사라져 쿠킹한 게임과 달라진다 |
| IGD77 | 표면 머티리얼의 sparse volume texture 표본은 미지원(IGN005)이다 | page table·tile을 추출 때 풀어 CPU로 표본하기: 이 표본은 볼륨 머티리얼용이고 굽기는 볼륨 머티리얼을 읽지 않는다. 불균일 볼륨 조명을 구울 때 함께 다시 정한다. 0으로 대신하기: 조용한 대체라 하지 않는다 |
| IGD78 | 양면 texel은 두 반구의 평균이다 | 더하기(GPU Lightmass): 누적 단위와 인코딩이 CPU Lightmass를 따르고, CPU Lightmass는 직접·간접 모두 평균이다 |
| IGD79 | 대기 태양의 색에 지면 투과율을 곱해 담고, 지문에는 대기 설정 값을 넣는다 | 곱하지 않기: 실시간 해와 구운 해의 색이 다르다. 투과율을 지문에 넣기: C 런타임 지수 함수의 끝자리가 CPU마다 달라 다른 기계에서 모두 미구움이 될 수 있다. 항목 지문에 넣기(개정 63): 대기를 고치는 순간 구운 조명이 떨어진다(UE는 떼지 않음 — 개정 65에서 레벨 지문만) |
| IGD80 | IES 세로 좌표의 부호는 런타임 셰이더를 따른다 | UE path tracer의 부호: 실시간 광원과 구운 광원의 무늬가 좌우로 뒤집힌다 |
| IGD81 | `castShadowAsMasked`인 반투명 표면은 opacity와 transmission을 모두 담는다 | opacity만(개정 54, UE 저장 형식): 간접 광선이 쓸 투과색이 없어 유리가 검거나 투명해진다 |

### 15.2 UE와 다른 점

| 항목 | UE 5.8 | Ignis | 근거 |
| --- | --- | --- | --- |
| CPU 계산 방식 | photon map + final gather + irradiance cache | 경로 추적(GPU Lightmass와 같은 계열) | IGD1 |
| GPU 실행 위치 | 에디터 프로세스 | 자식 프로세스 | IGD3 |
| 머티리얼 내보내기 | GPU 렌더(텍스처) | CPU IR 평가, 인스턴스 공간 추가 | IGD6·IGD19 |
| 굽기가 읽는 텍스처 값 | 빌드된(압축된) 텍스처 자원 | 같은 빌드(호스트 에디터 프로필, 쿠킹 편향 없음)에서 손실 부호화만 뺀 값 | IGD41 |
| 하늘 값의 단계 | reflection prefilter mip 0(한 변 ≤ 512면 GGX 32 표본)을 GPU Lightmass가 8면체 맵으로 다시 표본한 값 | 필터 전 scratch cube 값(첫 mip bilinear·FP16). specular용 prefilter는 diffuse 굽기의 뜻이 아니고 표본 잡음이 섞인다 | IGD41 |
| 32F 하늘의 65504 초과 | 렌더러는 배율로 줄였다 되돌린다. GPU Lightmass는 되돌림을 빼먹어 더 어둡게 굽는다 | 렌더러와 같게 되돌린다 | IGD41 |
| IES 테이블 값 | atlas R16F 반올림·해상도 다시 표본 | 빌드 값 R 그대로(float) | IGD41 |
| GPU RT | RT pipeline + path tracer 머티리얼 | compute ray query + 표면 데이터 | IGD9 |
| irradiance cache | GPU Lightmass 기본 켬 | 없음 | IGD7 |
| 라이트맵 UV 없는 Static 메시 | GPU Lightmass는 장면에서 뺌 | 가림·반사에 참여 | IGD13 |
| 라이트맵 스트리밍 | 기본 상주 | 그룹 규칙대로 스트리밍 | IGD12 |
| 정적 그림자(GPU) | GPU Lightmass는 SDF 없음 | SDF | IGD18 |
| 굽기 결과 판정 | 결정성 보장 없음 | 같은 입력 같은 checksum(같은 ISA) | IGD5 |
| 레벨 굽기 설정 위치 | `AWorldSettings` | WorldSettings(같음, 선행 구현) | IGD14 |
| 하늘 capture의 먼 기하 | 실행 중 sky capture가 장면 전체를 렌더 | 먼 기하를 하늘 전용 기하로 경로 추적, 먼 표면 specular 없음 | 4.3절 |
| 무효 판정 지문 | 컴포넌트·광원 Guid 바꾸기 | 입력 지문 비교(에디터만) | 11.3.1절 |
| 볼륨 조명 옛 방식 | indirect lighting cache 선택 가능 | 없음 | IGD16 |
| Static 광원 편집 뒤 | 광원만 무효(라이트맵 그대로 — 직접광 겹침) | 관련 primitive·볼륨 라이트맵도 미구움 | IGD20 |
| 미리보기 전달 | 에디터 안 preview 가상 텍스처 | worker 스냅샷 파일 + 미리보기 텍스처 | IGD21 |
| `BakeWhatYouSee` | 있음 | 가상 텍스처 스펙 뒤 | 1.3절 |
| 화면 미분(ddx·ddy) | 머티리얼을 GPU로 렌더해 실제 미분 | 격자 평가는 같은 quad 차분(같은 뜻), 할당 없는 가림 인스턴스의 정점 평가만 0 | IGD43·IGD44 |
| 할당 없는 인스턴스의 정점 색·world 값 머티리얼 | 상수화(정점 색 1·위치 0) | 정점에서 평가해 보간 | IGD44 |
| Grayscale 수동 감마(단일 채널 sRGB 없는 형식) | 그 형식 렌더면 적용 | 적용 안 함(빌드 값이 이미 선형) | IGD45 |
| Translucent·Modulate 색 내보내기 | Lightmass 상수 없는 컴파일러(내보내기 view 값) | `lightBake` 번역 하나 | IGD46 |
| 재질 공간 표면 크기 | 기본 크기 × 배율 `TruncToInt` | 2의 거듭제곱으로 올림 | IGD47 |
| 이방성 filter | GPU 이방성 표본(짧은 축으로 mip을 고름) | mip filter가 같은 등방 표본(긴 축으로 mip을 고름 — 두 축 비율이 다르면 더 흐림) | IGD47 |
| `StaticLightingLevelScale` | CPU Lightmass 표본 간격·반경 배율 | 두지 않음(GPU Lightmass도 쓰지 않음) | 5.4절 |
| 반사 capture | 굽기 때 capture를 찍어 결과에 저장 | 실행 중 capture가 라이트맵을 표본 | 11.7절 |
| `Float3Packed` 아주 작은 값 | 2⁻⁴⁶ 미만(0·float32 비정규 포함)에서 비정규 shift가 32 이상(정의되지 않은 동작 — x86은 shift & 31이라 2⁻⁴⁷이 3.05e−5) | 0(수학적 결과) | 결정성(IG1a 리뷰) |
| 큰 값·+Inf의 byte 변환 | SSE `cvtss2si`가 2³¹ 이상·+Inf에서 INT_MIN을 내 clamp가 0 — ARM은 포화라 255(플랫폼마다 다름) | 255(포화) | 플랫폼 독립 결정성(IG1a 리뷰) |
| LQ 디코딩 휘도 계수 | 셰이더 `Luminance()`(작업 색 공간 계수) — 인코딩 0.3·0.59·0.11과 다름 | 인코딩과 같은 0.3·0.59·0.11 | IGD26 |
| Level 인스턴스 볼륨 라이트맵 | 소유 Level 볼륨에 합침, 인스턴스 Level은 볼륨을 장면에 넣지 않음 | 인스턴스마다 따로 두고 편입·해제 때 합치고 뺀다 | IGD27 |
| 라이트맵 UV 배치 래스터 정수 | int32(2048 초과에서 넘침) | int64(설정 상한 2048이라 결과 같음) | 14.7.1절 |
| 라이트맵 UV 배치 정렬 | `Algo::IntroSort`(불안정) | 같은 IntroSort를 그대로 옮김 | 결정적이고 UE와 bit 같음(14.7.1절) |
| 라이트맵 UV 채널이 가득 찬 dst | 채널 밖 번호에 씀(범위 검사 실패) | 마지막 채널에 씀 | 빌드가 멈추지 않음(14.7.2절) |
| 라이트맵 설정 제약 경고 | 없음(조용히 고침) | 바뀐 필드마다 `LightmapSettingAdjusted`(detail = 필드) | 조용한 변경 금지(14.7.3절) |
| 라이트맵 UV `minLightmapResolution` 범위 | 메타값 1–2048, 3 미만이면 uint32로 감김 | 3–2048, 밖이면 `InvalidSetting` | 14.7.2절 |
| 라이트맵 설정 제약 시점 | 빌드·`PostLoad`에서 에셋 값을 고침 | 임포트만 에셋에 쓰고, 쿠킹·추출·렌더 proxy는 제약한 값을 씀 | 14.7.3절 |
| 빌드 LOD UV 채널 0개 | `NumUVs > 0` check 실패 | 1로 셈 | 14.7.3절 |
| baked LOD가 있는 메시의 LOD 공유 | (baked LOD 없음 — 축소 LOD는 base UV 상속) | 따로 굽기(LOD 0 UV는 Rocks가, baked LOD UV는 UE가 만듦) | 14.7.4절 |
| 라이트맵 UV 검사 채널 | 좌표 번호 0 이하·채널 둘 이상이면 1 | 굽기가 읽는 채널 | IGD29 |
| 라이트맵 atlas 크기 범위 밖 | `Clamp(RoundUpToPowerOfTwo(x), 512, 4096)`로 조용히 고침(`WorldSettings.cpp:890`) | IGN026로 거부 | 조용한 대체 금지 |
| boost 음수 | `FLightmassPrimitiveSettings`에 하한 없음 | setter가 거부(≥ 0) | 음의 빛 |
| 볼륨 라이트맵 밀도 범위 | `AllowedMipLevelRange` 범위 제한 없음 | 0 ≤ min ≤ max ≤ 3(벽돌 단계 넷 — 9.5절) | 14.8.2절 |
| 하늘 cubemap 없음 | GPU Lightmass는 log 뒤 하늘을 뺌 | IGN030 Error | 조용한 대체 금지 |
| 하늘 광원 여럿 | GPU: 나중 등록, CPU: 모두 | 키가 가장 작은 것 + IGN029 | IGD35 |
| 첫 광선이 뒷면에 닿은 표본 | GPU: 직접 항까지 버림 | 하늘·간접 항의 나눌 수에서만 뺌 | IGD74 |
| 둘째 광선부터 뒷면에 닿은 표본 | GPU: 표본을 버림 | 경로만 끝냄 | 14.10.9절 |
| 캡슐 광원의 휘도 | 표본 함수와 추적 함수의 반지름 식이 다름 | 표본 함수 식 하나 | 14.10.7절 |
| ISM 인스턴스 행렬 | CPU Lightmass: 인스턴스 × 컴포넌트 곱만(shear 남음). GPU Lightmass·렌더: 곱 → 행 Gram-Schmidt | GPU Lightmass·렌더와 같다(곱 → Gram-Schmidt) | IGD40 |

### 15.3 개정 기록

- 개정 66(2026-12-22): 고친 WARP 대조를 다시 돌려 쌍곡 함수 오차 줄을 32768 ulp로 넓힘 — `cosh`의 상대 오차가 1.4·10⁻³까지 나온다(14.9.7절).
- 개정 65(2026-12-22): IG5b·IG5c 초안을 짜며 확정 — 색온도, Directional은 IES 없음, 굽기 대상 조건은 런타임의 세기 조건, 대기 값은 레벨 지문에만(IGD79 개정)·Movable 해도 후보, 표본열 seed 해시, texel 겹침 하한, IES 부호(IGD80), `castShadowAsMasked`의 두 채널(IGD81), 같은 거리의 반투명 층
- 개정 64(2026-12-22): IG4 묶음 첫 빌드·시험 결과 — WARP 오차 줄 확정과 대조하지 않는 셋(14.9.7절), 레벨 지문에 해상도 override 여부·메시 모양 키(14.9.10절), 장면 파일 손상 시험의 zstd unused bit 예외(14.8.7절)
- 개정 63(2026-12-22): IG5 설계 리뷰 반영(15.4절 리뷰 15) — 닿음과 pdf를 나눔, 직접·모음 두 묶음(IGD74 개정), 가장 가까운 hit 앞의 반투명 층, BVH는 메시마다 한 스레드, 양면 평균(IGD78), 대기 태양 투과율(IGD79), 단위 묶음 처리, 진단 파일, 일이 멈춘 worker 감시
- 개정 62(2026-12-22): engine-runtime 병합 — 머티리얼 SVT(MaterialSystem 6.14절) 연산 넷은 미지원(IGD77), 파라미터 표·연결의 참조 번호 공간에 SVT 추가
- 개정 61(2026-12-22): IG4b 구현 리뷰 반영(15.4절 리뷰 14) — 광원 자신의 답도 기억한 값으로 하고 그 자료에 알림, `bakedLevelInstances`(없는 인스턴스의 광원), Tryout World는 갱신하지 않음(IGD76), 잠깐 읽을 수 없는 에셋은 앞선 값을 두고 다시 읽음, 렌더러 약속에 transform 갱신·Mobility 추가
- 개정 60(2026-12-22): IG5 세부(14.10절) — Embree 4.5.0(IGD68)과 빌드 도구 `exceptions`(IGD69), 광원 밝기는 추출이 환산(IGD70), 표본열을 UE path tracer 구조로(IGD71), 부분 위치(IGD72), 법선 맵을 받는 쪽에서 뺌(IGD73), 뒷면 표본 버림(IGD74), 단위 파일(IGD75), 조도 단위 표기 정정(`/ π`는 인코딩 몫). 3.3–3.5·7.2–7.7·8.1.1·8.2·12.3·14.3–14.5절을 맞춤
- 개정 59(2026-12-22): IG4b2 구현에서 찾은 설계 구멍 수정 — 등록부가 올린 자료에는 EditorOnly 칸이 없으므로(에디터 원천도 쿠킹한 꼴) 지문·관련 광원·`bakedLevels`를 provider의 판정 테이블(`LightingValidityTable`, hook `FindTable`)로 준다(IGD67). 관련 광원 판정을 표로 정하고, Level·자료가 들고 날 때도 다시 묻게 함
- 개정 58(2026-12-22): IG4b 설계 리뷰 반영(15.4절 리뷰 13) — 항목 지문을 UE가 라이트맵을 떼는 값으로 줄이고 머티리얼·하늘·설정은 추출이 만드는 레벨 지문으로(IGD62·IGD63), 환경 지문 필드를 없앰, 광원 키 테이블과 답을 등록부로(IGD65), `ValidityChanged` 알림, 빠진 Level의 관련 광원(IGD66), `EditorPackageSet::CloseTemporary`, `LevelLightingData` 판 3. 11.3.1·12.5·13.8·14.6.8·14.8절을 맞춤
- 개정 57(2026-12-22): IG4a5 구현 리뷰 반영(15.4절 리뷰 12) — 동작 변경 없음. 컴파일 오류 둘, 시험 셋 추가(칸마다 다른 투과색·메시 모양 키·깨진 캐시 값), 캐시 적중 때의 텍스처 진단 차이를 적음
- 개정 56(2026-12-22): IG4b 세부(14.9.10절 새 파일) — 지문을 항목·환경·레벨로 나눔(IGD62), 추출과 편집기가 같은 계산기를 씀(IGD63), 에셋 요약 캐시와 낡음 판정(IGD64), `World::ComponentRevision`과 광원 키 테이블, 편집기 등록. 11.3.1·12.5·13.8·14.8절을 맞춤
- 개정 55(2026-12-22): IG4a5 구현 — 파일 배치, 작업 자료 상한 둘을 추출 인자로, Volume 표면 크기와 `variantHash` 규칙, 캐시 키에서 custom primitive data 제외(공급이 읽지 않음)
- 개정 54(2026-12-22): IG4a5 설계 리뷰 반영(15.4절 리뷰 11) — 불투명도는 `Opacity` 진입점, 캐시 키에 라이트맵 UV 채널, 보수적 덮기(IGD61), 유효 traits·`signedNormal` 보관, 너겟 version Guid와 바꾸는 조건, 묶음 byte 세는 법, 키 계산 스레드, Surface가 아닌 도메인, `MPQ-LightBake` 정리
- 개정 53(2026-12-22): IG4a4 구현 리뷰 반영(15.4절 리뷰 10) — 동작 변경 없음. 컴파일 오류 셋, 시험 보충(저장 채널·쿠킹 mip 사슬·`OnlyFirstMip` 그룹 값과 쿠킹 대조·거리장 크기), WARP 경우 수 정정(48개)
- 개정 52(2026-12-22): IG4a5 세부(14.9.9절 새 파일) — 하위 단계 IG4a5a–IG4a5d, 자료형·표본 함수·채널 표기, 격자 덮기는 정수 변 함수(IGD59), 추출 연결 순서, 캐시 인자·키 표기(IGD60). 고침: lit 판정은 번역 모듈의 shading model 집합, `exportResolutionScale` [0.1, 10], `TranslucentColoredTransmittance` 채널
- 개정 51(2026-12-22): IG4a4 구현 — 텍스처 자료 이름(`BakeTextureSource`·`BakeTextureOptions`·`BakeTextureFailure`), 섞는 식 a + (b − a) · w, 쿠킹 차원 불일치는 IGN034 이유 3 + `TypeMismatch`, 텍스처 피연산자·slot 범위 계약, WARP 텍스처 경우 48개(덮는 연산 92개)
- 개정 50(2026-12-22): IG4a4 설계 리뷰 반영(15.4절 리뷰 9) — `OnlyFirstMip` 판정을 쿠킹과 공유, 이방성은 mip filter가 같은 등방 filter로(IGD47), 캐시 키에 합성 원본·저장된 mip·`OnlyFirstMip`, 채널은 늘 `Stored`(IGD57), Border 색 성분, 유한하지 않은 좌표, cube 면 순서 Z·Y·X, `DescribeTextureLinear`과 빌드의 설정 검사 공유, 상수 블록 평가 시점, 합성 참조 검사, WARP 조건
- 개정 49(2026-12-22): IG4a4 세부 — `BuildTextureLinear`은 이미 mip 전부를 냄(선택 항목 삭제), 머티리얼 값은 swizzle 없이(IGD57), 검사와 빌드 나눔·byte 상한 묶음(IGD58), 공급은 `Texture(slot)`만, 표본 식·고정값, 닿은 slot만 검사, Bias 표본도 미분, IGN034 원인 코드, WARP 텍스처 경우
- 개정 48(2026-12-22): IG4a3c 구현 — 상수 블록 만들기·평가 두 함수와 파일, 시험 공급은 float 배열, WARP 경우 11개(덮는 연산 89개)
- 개정 47(2026-12-22): IG4a3b·IG4a3c 리뷰 반영 — 상수 블록을 만들기(번역 직후)와 평가(텍스처 크기를 안 뒤)로 나눔, 닿은 `TextureSize`만 크기 요구, profile 연결은 기본 행 하나, NaN bit 고정, 캐시 키에 닿은 멤버의 배치와 값, 손상 모듈 범위 검사, 시험 보충
- 개정 46(2026-12-22): IG4a3c 설계 바꿈 — 파라미터 식은 런타임 상수 프로그램 값을 그대로 읽는다(IGD56). `EvaluateMaterialConstants` 초월 함수의 결정성, 공용 함수 `MakeMaterialArtifactConstants`, 공급의 `Parameter`·`SubsurfaceProfile`을 `Constants`로 바꿈, Uniform 오차 줄 없앰
- 개정 45(2026-12-22): IG4a3b 구현 — 공용 linker·override 적용·컬렉션 펼치기의 실제 모양, 조합마다의 값 `BakeMaterialValues`(텍스처 slot 포함), IGN021 순서, 레이어 scope 시험은 쿠킹 시험이 맡음
- 개정 44(2026-12-22): IG4a3a 리뷰 반영 — 라이트맵 UV 채널이 없는 메시의 격자 묶음 거부와 정점 묶음 규칙, 역이 없는 인스턴스 행렬의 고정값, 넓은 칸 설명을 `perLane`까지 맞춤, 시험 보충(출처 개수·상수 전부·Double → Float 통과·넓은 조건 `Branch`·정점 단계 격자 위치)
- 개정 43(2026-12-22): IG4a3a 구현 — `BakeMaterialSupply`와 값 출처 테이블, 칸마다 다른 문맥 값의 `perLane` 표시(IR 빈도는 그대로, 평가기가 칸을 넓힌다), 자리 검사 `SetPlace`, 크기 0 축·길이 0 법선의 고정값, 더한 파일 목록
- 개정 42(2026-12-22): IG4a3 세부 리뷰 반영 — 파라미터 표·연결을 쿠킹과 같은 공용 클래스로(IGD55 — 에디터 패키지에는 쿠킹 표가 없다), 하위 단계 IG4a3c 분리, 지금 자리는 quad 16개 배열, `TwoSidedSign` 상수 1, `Evaluator` 출처, 정점 단계 격자 위치, `ObjectPosition` = world bounds 중심, 접선 기저는 행 정규화·보간 뒤 정규화 없음, profile 상태는 조합마다(IGD53), Uniform 오차 줄 둘, WARP profile 행 37, 묶음 조립(14.9.5절)
- 개정 41(2026-12-20): IG4a3 세부 — 하위 단계 IG4a3a(공급 뼈대·문맥 값 굽기 값)·IG4a3b(파라미터·컬렉션·profile·Uniform 대조·WARP 경우 셋), `BakeMaterialSupply`와 빌린 자료 넷, 칸 값 보간, 값 출처 테이블(247칸), 정본은 런타임 pass 공급 식(`MaterialPassSupply.rsh`), 격자 값, 컬렉션 펼치기 공용 함수(IGD54), profile 행 0 근사(IGD53)
- 개정 40(2026-12-20): IG4a2c 구현(9878de170)과 리뷰 반영 — 더한 파일(입력·오차·IR 조립 도우미·덮기·분류 차이), unity용 파일별 namespace 이름, 행렬은 문맥 값으로만, 분류 차이 목록(처음 빈 목록), Noise `UnusedRepeat` 64, Double 채우기 둘, Double 담기 A는 결과에 가장 가까운 tile 배수(비교·`Select`로 고름), Double 오차는 `Multiply`·`Divide`만 (b)·나머지 0, `Reciprocal`은 나누기 줄, Noise LUT 3D 절대 오차 줄, 원문 생성 실패 진단, 덮기 테이블 위치 `BakeMaterialWarpCoverage.cpp`·정수 덮기 범위
- 개정 39(2026-12-20): IG4a2c 세부 리뷰 반영 — WARP 시험은 EngineTests에 두고 `EngineTestDependencies`에 `D3D12Graphics`(IGD52 — target 주석은 하드웨어 GPU로 좁힘), 행렬 × 벡터 삭제(IR에 없음), 그리기 확인(덮기 타깃·`IgnoredDraws`·NotFound slot은 묶지 않음), Double 연산 전부를 (b) 묶음으로 대조·덮기는 (연산, 스칼라 종류) 쌍, `MaterialVertexResult` 0 초기화, 단계 사이 struct·w = 1·깊이 없음, Double3·4는 둘씩, 14.9.7절 문장 맞춤, stub 함수는 공용 시험 헤더 `MaterialSupplyStubs.h`, traits `tangentSpaceNormal` 거짓, 하네스 공급 `BakeMaterialWarpSupply`, 규모·캐시 없음·실패 원문 폴더, Noise 범위 밖 6·VectorNoise 0–4와 5
- 개정 38(2026-12-20): IG4a2c 세부 — 범위 86개(IG4a3·IG4a4 셋씩 뺌), 시험 파일·모듈 의존(EngineTests Ignis 행에 D3D12Graphics·Graphics·ShaderCompiler), 피연산자는 실행 값(빌더·DXC 상수 접기), pass 셰이더 자원(픽셀 일곱 칸 버퍼·행렬 cbuffer·noise 텍스처)·캔버스 그리기·정점 셰이더 꼭짓점 값, CPU 쪽 삼각형마다 격자 묶음과 시험 공급, Preview 담기(Double은 `Convert`와 기준 상수 뺀 `Convert`), 한 번 컴파일·경우마다 그리기, 시험 목록
- 개정 37(2026-12-20): IG4a2b 구현 — 단계 경계 `BakeMaterialStageReach`(평가기·상태 검사 훑기 공용), `Supply`면 `CustomizedUv` 결과는 정점 루트 아님, 픽셀 닿음도 `Interpolate` 피연산자 검사, 결과 형 계약(`CustomizedUv` Float2·Normal Float3), `TwoSidedSign` IR 값 빈도 Pixel·실패 값 `PixelNormal`, profile 행 255 초과는 `InvalidArgument`, 보간 같은 값 문장 정정(부호 있는 0), 시험 고정 장치 나눔
- 개정 36(2026-12-20): IG4a2b 세부 리뷰 반영 — 단계는 빈도가 아니라 평가 상태(같은 `TexCoord` 값 번호가 정점·픽셀 단계에 걸침), 단계별 닿음(`Interpolate` 경계, 상수 채널 k → `CustomizedUv k` — 상태 검사 훑기도), 정점 닿음의 Pixel 값·미분은 계약 위반, `PixelNormal`은 원문 `EvaluateMaterialNormal` 값 그대로(변환 없음 — traits면 `TwoSidedSign` 곱, `PixelNormal`은 인스턴스 값 아님), 격자 묶음은 (quad, 삼각형) 평가 16개와 재질 공간 캔버스 꼭짓점 순서·top-left 소유·quad 규칙(IGD43), `Pending`은 Pending마다 mask·담는 칸만 진단(IGD51), WARP 하네스용 `pixelTexCoordSource`, Library 즉시값·기본 분기·고정값 변환, LUT 2D 유클리드 wrap·3D 섞기 식, Double 파라미터·profile row 형, `BakeMaterialEvaluatorOptions`
- 개정 35(2026-12-20): IG4a2b 세부 — 묶음 기하(`barycentrics` (b1, b2)·`corner`·`resultLanes`, 칸 = y × 8 + x), 평가 순서(정점 단계 꼭짓점 셋 → 보간 v0 + b1 · (v1 − v0) + b2 · (v2 − v0) → 대표 노멀 → 나머지), 평가기가 채우는 문맥 값(픽셀 `TexCoord(k)`는 `CustomizedUv k` 보간 또는 (0, 0) — k ≥ 8 고정값, `PixelNormal`은 `TwoSidedSign` 곱 뒤 `TransformTangentNormalToWorld`), `ddx_fine`·`ddy_fine` 식, `Pending`은 칸 mask와 출처로 따라가 담는 칸만 진단, Library 서명 대조·LUT 표본 식, `SubsurfaceProfile`은 공급이 행을 주고 평가기가 / 255, 텍스처 연산 셋은 IG4a4로 옮김(공급 `Fetch`·`Size`와 함께)
- 개정 34(2026-12-19): IG4a2a 평가기 구현 — `BakeMaterialEvaluator`(묶음 64칸, 넓은 칸 규칙, Branch는 조건이 같으면 한쪽만, 실패는 코드와 값 번호), 연산 테이블에 평가 함수 칸(빈 칸은 IG4a2b 몫 11개와 Custom 셋), `Extern` 형 대조는 MaterialCompiler 공개 함수 `MaterialContextValueIrType`(lowering과 같은 함수), DXC 확인으로 특수값 테이블 보강(`atan2` 전부 — x = 0·y < 0 → −π/2, y = ±0·x < 0 → +π, `pow` 전개식 전부·리터럴 splat 2만 x · x, `step(e, NaN)` = 1), `mul`·`dot`는 축약하지 않는 곱·더하기(D3D가 축약을 정하지 않음)
- 개정 33(2026-12-19): IG4a2a 구현 중 확인 — 피연산자 형 검사는 두지 않는다(`IrModule`은 `IrBuilder`의 형 규칙으로만 만들어진다 — 규칙 두 벌 금지), 호출자가 형을 정하는 `Extern`·`Library`만 평가가 확인, 번역 레코드 수명 확인 끝(모듈의 `StringView`는 정적 원문 — 복사 없음). `SplitMaterialDouble`은 `MaterialDoubleParts`(MaterialSchema 공개 struct) 반환, MaterialSchema가 DeterministicMath에 의존한다(private).
- 개정 32(2026-12-19): IG4a2 세부 리뷰 반영 — DXC 내림 세 묶음(D3D11.3 정밀도 DXIL 연산·DXC 전개·드라이버가 정하는 DXIL 연산 `tan`·`asin`·`acos`·`atan`·`sinh`·`cosh`·`tanh`)으로 값의 뜻과 허용 오차 테이블을 나눔(IGD48 고침), 특수값 테이블(`pow` 지수 상수 2 → x · x, `atan2` ±0·±inf), `Fmod`는 DXC 전개식·float `Modulo`는 정확한 나머지(DeterministicMath `Fmod` 더함 — 함수 아홉), 정의되지 않은 경우의 고정값(float → int·정수 0 나누기·INT_MIN / −1, WARP에서 뺌), 비정규 수 보존(IGD50), 원문 `ddx`·`ddy`는 coarse라 미분 WARP 대조는 quad 안 선형 식만, `WorldPositionTile`은 계약 위반(원문을 내지 않음 — 원문 연산 92개), `Pending`은 형별 0이고 고른 칸만 IGN033 detail 3(IGD51), 공급 interface에 `SubsurfaceProfile`·Extern 인자, 텍스처는 평가기가 LOD·샘플 종류 처리를 하고 공급은 `Fetch`(raw 값), Noise LUT는 RenderBase noise 표를 직접 표본(LUT 시험을 IG4a2b·c로 당김), `SplitMaterialDouble`은 `deterministic::Floor`이고 원문 생성기 `DoubleLiteral`도 부름, tile 경계 ±1,048,576 cm, WARP 하네스 보강(결과 나누기·문맥 입력·단계별 `MaterialPassTexCoord`·시험 모듈 의존·컴파일 오류는 실패·`sin`·`cos` 범위), CoreDataFoundations 초안 8(Asin·Log·Tan 커널, 생성기 제약, `Fmod`)
- 개정 31(2026-12-19): IG4a1 구현 리뷰 반영 — 표면 기저 규칙(`lightBake`면 번역기가 넣는 기저·export NoV는 UE 캔버스 값, world 노멀은 `TransformWorldVectorToTangent` — 14.9.1절), `Normal` 칸은 normal 채널을 쓰는 blend mode에서만·Normal 진입점은 `PixelNormal`이 닿을 때만 훑음, world 노멀 공간 규칙 삭제(일반 규칙으로), 번역 키 실패는 IGN033 detail 2, 피연산자 형 검사는 IG4a2a. 머티리얼 개정 149(IG4a1 접수를 145에서 다시 매김 — 145–148은 머티리얼 세션 몫).
- 개정 30(2026-12-19): IG4a2 세부 — IG4a2를 IG4a2a(DeterministicMath 함수 여덟 `Exp`·`Log`·`Log10`·`Asin`·`Tan`·`Sinh`·`Cosh`·`Tanh`, MaterialSchema `SplitMaterialDouble`, 평가기 뼈대·연산 평가 함수)·IG4a2b(미분·정점 단계·`PixelNormal`·Noise)·IG4a2c(WARP 대조 하네스)로 나눔. 입력 공급 interface `BakeMaterialInputs`, 초월 함수 특수값은 DXC 전개식(IGD48), WARP 대조는 생성 원문 Preview 결과를 8 × 8 픽셀 셰이더로(IGD49), Uniform 값 대조는 IG4a3, Noise LUT 값 시험은 IG4a4. CoreDataFoundations 초안 7.
- 개정 24(2026-12-19): IG3e를 IG3e1(ISM)·IG3e2(Terrain — RQ-IG9 지형 조합 머티리얼 instance 뒤, 그 전에는 IGN010 detail 2)로 나눔(IGD40). ISM 인스턴스 world(곱 → 행 Gram-Schmidt, UE 렌더와 같다 — RQ-IG10)·LOD 0만·플래그·라이트맵 진단 제외·진단 object 후보·축척 0·custom data, 시험 항목. 4.1절 Terrain 행.
- 개정 25(2026-12-19): IG3d3 리뷰 반영(IG3d4) — 텍스처를 빌드 값으로 풀기(TextureTools `PrepareTextureBuild`·`BuildTextureLinear`, 추출 인자 `profile`은 호스트 에디터 프로필, IGD41 — 위도·경도 cube·보정·크기 제한이 빠지던 문제, 쿠킹 LOD 편향은 UE 에디터처럼 뺌, 형식 표본 규칙은 인코더 채널 배치 → 범위 → swizzle), 하늘 다시 표본을 UE scratch cube 규칙으로(첫 mip bilinear·이음매 없는 면 경계·하반구 섞기·a = 1·FP16, 32F는 배율 되돌림 — 상자 축소 지움), IES는 `TextureLightProfile`만·`iesBrightness`(모든 광원 종류, Lights chunk schema 2), 쿠킹 풀기 sRGB → swizzle 순서, 꼬리 mip byte 자르기, 너무 큰 `cubemapResolution`은 IGN030.
- 개정 26(2026-12-19): IG3d4 구현 리뷰 반영 — 32F 하늘 배율은 다시 표본·하반구 섞기 뒤 목표 해상도 FP32 cube의 최대로 정함(UE `ComputeSpecifiedCubemapColorScale`), Directional만 쓰는 IES는 텍스처를 빌드·풀지 않고 밝기만 읽음, 면 경계 대응은 방향 기하(테이블 아님)로 문구 정정, 시험 보강(합성 참조·IGN030 원인·바둑판 편향·최대 크기·BC4·BC7 무알파·norm16 대체·HalfFloat).
- 개정 29(2026-12-19): IG4a1 구현 — 번역 입력 조립은 MaterialCook 공개 클래스 `MaterialTranslationPrepared`(모으기는 쿠킹과 같은 Private 함수), `variantHash`는 `lightBake` 대상 번역 너겟 키, 진단 칸 `asset`·`node`와 머티리얼 진단 object 규칙(14.9.8절), 진단 정렬 키에 두 칸, 추출 인자 `formats`(형식 사실 표 — 14.9.1절), IGN033 detail 4(열 수 없는 머티리얼).
- 개정 28(2026-12-19): IG4 설계 리뷰 반영(15.4절 리뷰 8) — CustomizedUV·`Interpolate`는 정점에서 평가해 보간(재질 공간은 UE 캔버스 사각형), Double은 원문 tile + offset·행렬은 Float3x3·4x4, UV 채널은 메시 빌드 결과 전부·없는 채널은 마지막 채널, 인스턴스 격자 quad는 삼각형마다 외삽, 번역 입력 조립을 MaterialCook 공개 함수 `MaterialTranslationPrepared`으로(쿠킹도 이동), 품질 None·렌더 경로 규칙(IGD42), `ReflectionVector` CustomWorldNormal `lightBake` 상수, 문맥 값 규칙 정정(형별 기본값·굽기 view·`PerInstanceFadeAmount` 1·`EyeAdaptationInverse` 통과·`UnMirrored`·mip bias 정확), 채널 출처(`SurfaceOpacity` 우선·`castShadowAsMasked`면 transmission 없음), 캐시 키 보강, `BuildTextureLinear` mip 사슬, chunk 6 표기·검사, IGN033·IGN034 detail, IGN023 detail 3, 이웃 채우기 Jacobi 4겹, IGD47.
- 개정 27(2026-12-19): IG4 세부(14.9절) — IG4a1 번역 연결(`GlobalIlluminationPassSwitch` → StaticIndirect, 조합 `variantHash`·공간, 상태 검사), IG4a2 해석기(연산 99개, 64점 묶음 = 8 × 8 tile·quad 미분), IG4a3 문맥 값 247개 규칙, IG4a4 텍스처(빌드 값 공유·샘플 종류·주소·filter·mip 방식·gather), IG4a5 표면 데이터(재질 공간·인스턴스 격자·정점 평가, 캐시 키), chunk 5·6 schema 2. 진단 IGN033·IGN034, IGD42–IGD46. 6.3절 `MaterialReachQuery` 언급 정정, 6.4·6.5절 미분 규칙 갱신.
- 개정 23(2026-12-19): IG3d3 세부 — 텍스처 풀기(원본·쿠킹 경로, slice 수, 하늘 다시 표본·회전 UE 식, IES 첫 채널, 스레드), 원본 없는 텍스처는 `platformData`(IGD39), TextureTools 공용 풀기 API(AssetSystem 12.17.7절).
- 개정 22(2026-12-19): IG3d2 세부 — 추출이 메시·텍스처 원본을 에디터 패키지 집합에서 연다(IGD37), 메시 원본 없음 Error IGN032(IGD38), 메시 빌드는 게임 스레드·UV 검사와 LOD 대조는 `scheduler` 병렬, Cornell box 메시 함수 분리, 4.5절 용어(헤더·테이블).
- 개정 21(2026-12-19): IG3a 구현 — 새 모듈 `StaticLightingTypes`(굽기 설정 형·enum·`ValidateLightBakeWorldSettings`, 의존에 ObjectRuntime — 리플렉션), WorldSettings `lightBakeSettings`·`forceNoPrecomputedLighting`·`forceVolumeLightmapsOnly`, primitive `lightmapType`·`lightBakeSettings`, `LightComponent` `lightBakeSettings`, `LevelLightingData` 판 2(snapshot 셋, `Auto` 거부).
- 개정 20(2026-12-19): IG3 세부(14.8절) — IG3a 설정 형(새 모듈 `StaticLightingTypes`)·필드, IG3b 볼륨·portal, IG3c `BakeScene` 형식(필드 순서·표기·정렬·읽기 검사), IG3d 추출(조작·굽기 집합, ForceSurface, 그림자 AND, IES, 대상 Level 테이블, Task 병렬), IG3e 가림 전용 ISM·Terrain. 지문·hook·광원 테이블은 IG4b로. 진단 IGN026–IGN031(4.6절), IGD31–IGD36, RQ-IG7·RQ-IG8, 4.2절 광원 설정 자리 `LightComponent`. 설계 리뷰 반영(15.4절 리뷰 7).
- 개정 16(2026-12-18): IG2 세부(14.7절) — 세 커밋(IG2a `LightmapUvLayout`·2D 할당기, IG2b 빌드 연결·채널 규칙·`LightmapUvPackFailed`·설정 제약·`LightmapSettingAdjusted`·임포트 기본값·쿠킹 키, IG2c 검사기·해상도·LOD 규칙), UE 옮김 값(임계값·배율 탐색·병렬 문턱), 시험(14.7.5절). IGD29(검사 채널)·IGD30(UE 대조는 IG-U). 리뷰 반영: 배치 실패는 경고(UE와 같이 빌드 계속), 첫 성공 탐색은 빈 래스터로 끝남(`ScaleUnderflow` 없음), 검사기 식(외적 곱 ≥ 0.001), 쿠킹 제약은 render 경로, 임포트 해상도는 UE Interchange와 같이 쓰지 않음(4), `WorkerScheduler`, wedge 단위 입력, 스킨 보존 유지, baked LOD·complex 충돌 빌드는 생성 안 함, 설정 검증, 병렬 중단 규칙, 5장 정정(배율 하나·좌표 번호는 임포트가 맞춤·검사 시점).
- 개정 15(2026-12-18): IG1c2b 시험 장면을 정함(14.6.9절) — Cornell box 모양 레벨, 조명 자료·텍스처는 alwaysCook 밖(`Follow`·`Skip` 판정만으로 대상), 쿠킹 참조는 AssetManager 적재로 확인. 시험 파일 `StaticLightingCook/Tests/LightingCookFlowTests.cpp`.
- 개정 14(2026-12-18): 라이트맵 굽기 시험의 기본 장면을 Cornell box 레벨로 정함(13.3.1절, IGD28 — 사용자 결정). 형태·재질 값·변형·쓰는 곳, 장면 함수는 IG3·TestContent 레벨은 IG7(14.5절).
- 개정 13(2026-12-18): IG1c2를 IG1c2a(`StaticLightingCook` 모듈·태그 hook·처리기·진단 `StaleIndexTags`·레벨 처리기 `Follow`·등록 목록·쿠커 버전 3·단위 시험)와 IG1c2b(`CookProject` 두 프로파일 흐름·공유 HQ 텍스처·적재·레벨 로더 성공과 취소 시험)로 나눔(14.6.9절). 에셋 타입 모듈 목록에 `StaticLighting`.
- 개정 12(2026-12-18): 14.6.9절 IG1c 세부 — IG1c1(에셋 시스템 10.2절 개정 32: 처리기의 의존 판정 `ClassifyCookDependency`(Default·Skip·Follow)·대상 계산의 처리기 표·프로파일·ImportOwner 소유자 뿌리 판정·에디터 소스 준비 폐포, TargetProfile 라이트맵 칸 둘)·IG1c2(`StaticLightingCook` 태그 hook·처리기, 레벨 처리기의 조명 자료 `Follow`, 진단 `StaleIndexTags`, 레벨 로더 성공·기다리는 중 취소 시험). 깊이 맵·볼륨 bulk는 쿠킹 패키지 안. 설계 리뷰 반영(15.4절 리뷰 6).
- 개정 11(2026-12-18): IG1b2 리뷰 반영(15.4절 리뷰 5) — 주 Level은 레벨 listener 알림 안에서도 `MainLevel()`(14.6.6절 — 주 편입은 `Adopted` 앞, 파괴는 `Removing` 뒤), 자료를 내린 뒤 남은 자료가 있으면 인스턴스 Level 재알림(14.6.8절에 적음), 알림 안 `BindManager` Busy, 올린 자료 옮기기에 할당 없음, 시험 다섯(손상·훑기·기다리던 Level 내리기·재알림·칸마다 사본).
- 개정 10(2026-12-18): IG1b2 구현 — `StaticLightingWorld` 모듈(`LevelLightingRegistry`·찾기 결과 넷·`LightingValidityProvider`·`MakeLightBakeKey`, 관측 값 `LevelLightingRegistryStats`), 테이블 검색 공용 함수 `StaticLighting/LevelLightingSearch.h`, `World::IsLevelPendingDestroy`(레벨 패키지 06장 개정 12). 실림: EngineTests·Commandlet·RocksStrata(`DynamicModules`·`StrataRuntimeModules`). 시험 `StaticLightingWorld_` 10개.
- 개정 9(2026-12-18): IG1b1 리뷰 반영(15.4절 리뷰 3) — 14.6.6절 `Removing`은 `Adopted`를 받은 Level만, 알림 안 `DestroyLevel` Busy. 로더 시험에 준비 callback 실패(TypeMismatch)·동기 준비 경로, 편집 저장 값을 새 집합으로 다시 읽기.
- 개정 8(2026-12-18): 14.6.8절 IG1b2 세부(선 리뷰 15.4절 리뷰 4 반영) — 늦은 묶기 기다림 목록, 손상·형 불일치 Warning(상주 경로는 등록부가 형 판정), 공유 통지 창, 찾기 결과 구조체(`const AssetLease*` 포함)와 유효 기간(그 자료의 `Unregistering`까지 — 자료마다 고정 주소), bulk 읽기 두 길(패키지 안 `BulkBytes`·sidecar `OpenStreamedBulk`), 인스턴스 Level 볼륨을 인스턴스 Guid로 찾기(`FindVolume`, `isBase` — IGD27), 바뀜 알림을 대상 Level마다 `Registered`·`Unregistering`으로 하고 자료를 올리고 내릴 때 편입된 인스턴스 Level 전부에 알림(처음 적은 "늦게 온 경우만·내릴 때 없음"은 렌더러가 Adopted 순서·볼륨 빼기를 놓치므로 정정), 유효성 hook이 컴포넌트를 받음, 훑기는 파괴 대기 Level을 건너뜀(`World::IsLevelPendingDestroy`), 테이블 검색 공용 함수, 관련 광원이 광원 테이블에 없으면 무효, 모듈을 싣는 대상. 11.3.1절 hook 위치를 `StaticLightingWorld`로 정정.
- 개정 7(2026-12-18): IG1a 리뷰 반영(15.4절 리뷰 2) — 14.6.4절 `Validate` 넘침 검사·벽돌 층 규칙·atlas 없는 그림자 mask, 15.2절 `Float3Packed` 아주 작은 값과 큰 값 byte 변환.
- 개정 6(2026-12-18): IG1b를 IG1b1(World·LevelAssets·LevelAssetsEditor 경로)·IG1b2(`StaticLightingWorld`)로 나눔. 14.6.6절 레벨 listener가 알리지 않는 경우(CreateLevel·persistent·EndPlay·Shutdown)와 선언 위치, 14.6.7절 로더가 조명 자료를 요청하는 때(`LevelAsset` 상주 뒤)·동기 경로, 사본 저장 정정(`LevelCopyFields`는 `lightingData`를 쓰지 않는다)과 복제 칸 맞바꿈. 레벨 패키지 문서 개정 20·06장 개정 11(병합 때 LevelScript LS2가 10을 먼저 씀).
- 개정 5(2026-12-18): IG1a 구현 반영(14.6절) — `StaticLighting` 의존에 GraphicsTypes, `Mat4`·`Mat4d` 리플렉션 미러(CoreTypeBindings), `shadowMapChannel` int32, 볼륨 층 `pixelFormat` uint8 번호와 층별 받는 형식, `atlases`는 StructRefArray, `Validate`는 등록부·쿠킹 처리기가 부름(에셋 단위 자동 hook 없음), `DecodeStaticShadow` 인자(표본 거리), SH 정규화 배율 함수, LQ 디코딩 휘도 계수(IGD26), Strata 런타임 모듈에 `StaticLighting`.
- 개정 4(2026-12-17): 14.6절 IG1 세부 — IG1a(굽기 키·자료 타입·`LevelLightingData`·CPU 디코딩·인코딩)·IG1b(World 레벨 조명 자료 통로·레벨 listener·`LevelAsset.lightingData`·`StaticLightingWorld` 등록부·유효성 hook)·IG1c(TargetProfile 두 칸·폐포 걸러내기·쿠킹 처리기). 리뷰 2 반영(15.4절): atlas 텍스처 별도 패키지(IGD24), `lightingData` Soft·AssetId 통로(IGD25), persistent Level → 주 Level(9.5.2·9.6·12·13장), 모듈 `StaticLightingWorld`·`StaticLightingCook`(3.2절), 볼륨 인스턴스별, 정적 그림자 깊이 맵.
- 개정 3(2026-12-16): 선행 단계 코드 WS → WT와 WorldSettings 스펙 링크(14.1절), 소비자 목록 정정(28·37장 빼기), `lightBakeSettings` 형 이름. 조명 시나리오는 선택만, 혼합 제외(IGD23 — 사용자 결정, 1.3·13.1·14.5절).
- 개정 2(2026-12-16): 리뷰 반영(15.4절)과 진행 중 미리보기(12.7절, IGD21 — 사용자 질문 "프로그레시브 방식도 지원하는거지?"에 따라 GPU Lightmass 대화형 굽기 수준으로 넓힘). LOD 규칙(IGD22), Static 광원 편집 무효 규칙(IGD20), seam 값 맞춤 철회(IGD15), 진단 IGN015–IGN025.
- 개정 1(2026-12-16): 초안. IG0 범위 전부(1–15장). 사용자 결정 반영: 이름 Ignis·서술형 이름 유지(1.4절), WorldSettings 정식 구현 선행(IGD14), 없는 기반을 임시안으로 메우지 않음(하늘 capture 전부 계산 — 4.3절, 볼륨 라이트맵 레벨 나누기 — 9.5.2절).

### 15.4 리뷰

리뷰 15(2026-12-22, IG5 설계 — 14.10절 개정 60, 서브에이전트 하나, 읽기 전용, UE 5.8·Embree 4.5.0 원본과 수치 실험 대조). 중요 13건, 작은 것 18건이다. 나머지 식(MIS·SH 누적·단위·표본점 위치)은 맞다고 확인했다.

| 지적 | 반영 |
| --- | --- |
| 1 pdf 0을 "닿지 않음"으로 쓰면 평균보다 어두운 하늘빛이 빠짐 | 닿음과 pdf를 나눔, 고르기 가중은 cos = 1 |
| 2 뒷면 표본을 통째로 버리면 직접 항이 치우침 | 직접·모음 두 묶음, 나눌 수 따로(IGD74 개정) |
| 3 가장 가까운 hit 앞의 반투명 투과·발광이 없음 | `TraceClosest`가 함께 냄, 가까운 8층 |
| 4 같은 거리 규칙만으로는 BVH 모양에 무관하지 않음 | 메시마다 한 스레드로 만듦, 겹친 삼각형 시험 |
| 5 표본 번호의 bit를 두 번 뒤집음 | `OwenScramble` 안에서만 뒤집음, 층화 시험 |
| 6 양면 texel을 더할지 평균할지 | 평균(IGD78), 반구마다 칸을 둠 |
| 7 기하 법선 아래 방향의 처리가 (a)와 (b)에서 다름 | 정점 1부터 둘 다 0, 정점 0은 둘 다 쏘고 + 쪽으로 밂 |
| 8 대기 태양 투과율 없음 | 추출이 곱함(IGD79) |
| 9 줄이 오는지만 보면 계산 스레드가 멈춘 것을 모름 | `alive` 줄에 일의 양 |
| 10 재개하면 IGN022 수가 달라짐 | 단위 파일에 진단 수 |
| 11 worker 진단이 부모에 오는 길이 없음 | `diagnostics.json`, 시작 때 옛 결과 지움 |
| 12 메모리 상한이 BVH만 셈 | 표면·표본점·누적 포함, 단위 묶음마다 만들고 놓음 |
| 13 반사율 × 배율이 1을 넘음 | 휘도 1로 줄임 |
| 14–24 수렴 기준, portal pdf, 하늘 맵의 확률과 표본, 캡슐 식, SH 부호, `maxBounces` 1, 반구 seed, `castShadowAsMasked`, spot 각, EV 광원, 지문이 읽는 칸 | 14.10.3–14.10.10절에 적음 |
| 25–29 Embree filter 켜기, 한 성분 근사 명령, 생성 헤더, 전수 교차 식, 결정적 환경의 자리 | 14.10.2·14.10.4·14.10.11절 |
| 30 인코딩이 C 런타임 함수를 씀 | IG7이 바꿈(14.10.14절) |
| 31 설정 해시의 뜻이 없음 | 없앰(revision이 덮음) |

리뷰 14(2026-12-22, IG4b 구현 — 14.9.10절, 서브에이전트 하나, 읽기 전용). 중요 5건, 작은 것 6건이고 컴파일 오류는 찾지 못했다. 빌드 전이라 컴파일·시험 결과는 묶음 끝에 확인한다.

| 지적 | 반영 |
| --- | --- |
| 1 광원이 뒤집혀도 그 광원의 Level에 알리지 않아 직접광이 겹치거나 빠짐 | 광원 항목을 가진 자료에도 알리고, `FindValidLight`도 기억한 답을 씀 |
| 2 transform 갱신은 proxy를 다시 만들지 않음 | 렌더러 약속에 넣음(transform 갱신에서 다시 묻기) |
| 3 Level 인스턴스가 빠지면 그 안의 광원을 지워진 것으로 봄 | `bakedLevelInstances` |
| 4 실행 중인 게임이 구운 조명을 무효로 만듦 | Tryout World를 갱신하지 않음(IGD76) |
| 5 파일이 잠깐 잠기면 무효가 되고 다시 읽지 않음 | 앞선 값을 두고 정한 횟수 뒤 다시 읽음 |
| 6 다시 판정할 때 모름이 나오면 앞선 무효를 잊음 | 앞선 답을 둠 |
| 7 표면 키와 통째로 쓰는 배열의 −0 | 예외로 적음(키는 그대로) |
| 8 시험의 빈 곳 | 인스턴스 광원, 광원 자신의 알림, 다시 읽기, 셸 배선 시험 추가. Mobility는 렌더러가 거르므로 RS7e 몫 |
| 9 닫기 실패를 버림 | Warning |
| 10 문서의 옛 이름과 깨진 주석 줄 | 고침 |
| 11 Mobility·`lightmapType`이 지문에 없음 | 렌더러 약속에 넣음 |

리뷰 13(2026-12-22, IG4b 입력 지문·유효성 설계 — 14.9.10절 개정 56, 서브에이전트 하나, 읽기 전용, 코드·UE 5.8 대조). 높음 5건, 중간 14건, 낮음 8건이다. UE를 다시 확인해 보니 머티리얼을 항목에 넣은 것이 여러 지적의 원인이라 지문을 나누는 기준부터 바꿨다.

| 지적 | 반영 |
| --- | --- |
| H1 `twoSided`·마스크 clip이 지문에 없음 | 머티리얼 요약에 표면 계획이 읽는 값을 더함 |
| H2 section 목록을 메시 객체만으로 만들 수 없음 | 목록을 없앰. 레벨 지문은 추출이 빌드한 메시를 씀 |
| H3 패키지를 닫으면 에셋 undo가 지워지고 끌기 중에는 실패 | `CloseTemporary` |
| H4 Level 편입에서 광원 테이블을 되풀이해 만듦 | `LightRevision`은 광원만 묶음마다 한 번, 광원 답을 기억 |
| H5 Volume 도메인은 번역이 없음 | Volume 표지 |
| M1·M2 Stationary 세기·색, Directional 위치 | UE 제외 목록을 따름. 레벨 지문에는 넣음 |
| M3 머티리얼 편집이 라이트맵을 뗌 | 항목에서 뺌(IGD62) |
| M4 엔진 버전이 오르면 모두 미구움 | 모양 키에 빌드 버전 없음, `fingerprintVersion` |
| M5 프로필에 기대는 값 | 항목 지문에는 프로필이 없음. 레벨 지문은 실제 입력이 다르면 다른 것이 맞음 |
| M6·M7 머티리얼 의존 목록과 표식 | 머티리얼 캐시를 없앰. 표식은 깨끗하면 파일 지문 |
| M8 함께 연 Level에 따라 달라짐 | `bakedLevels`, IGD66. 다른 Level의 가림 이동은 한계로 적음 |
| M9 Level 인스턴스의 레벨 지문 자리 | 주 Level 지문에 이어 씀 |
| M10·M11 테이블에 넣는 광원과 revision 자리 | 모든 광원을 넣고, 컴포넌트 기록에 넣는 두 자리에서 올림 |
| M12 이미 만든 proxy를 다시 묻는 길 | `UpdateValidity`·`ValidityChanged` |
| M13 hook 안에서 패키지를 엶 | hook은 열지 않음. `Update`가 정한 수만큼 |
| M14 hook이 없거나 늦게 걸림 | hook이 바뀌면 다시 알림. 원천 시작과 나눔 |
| 낮음 8건 | 모양 키에서 section 정보를 뺌, `WriteBuildSettingsKey` 공용화, −0 정규화, 12.5절 문구를 UE와 맞춤, 편집기 의존 추가. `forceNoPrecomputedLighting`은 추출이 굽지 않아 지문이 없고 그리기는 정책 선택(11.4절)이 막음. `ForceVolumetric`은 항목을 묻지 않음 |

리뷰 12(2026-12-22, IG4a5 구현 — 14.9.9절, 서브에이전트 하나, 읽기 전용). 지적 5건이고 값이 틀리는 결함은 없었다. 빌드 전이라 컴파일·시험 결과는 묶음 끝에 확인한다.

| 지적 | 반영 |
| --- | --- |
| 1 조건식이 `Result<void>` 복사를 요구함 | `Failure`로 새로 만든다 |
| 2 `SurfaceJob::key` 생략이 경고(오류로 다룸) | 기본 초기값 |
| 3 캐시 적중이면 읽을 수 없는 텍스처의 진단이 없음 | 의도한 차이로 적음(14.9.9절) |
| 4 막힌 추출의 `batches`가 작업 자료 상한에 따라 다름 | 주석 |
| 5 추출 수준 시험의 빈 곳 | 투과색·메시 모양·깨진 캐시 값 시험 추가. 평가 실패는 장면으로 만들 수 없다고 적음 |

리뷰 11(2026-12-22, IG4a5 표면 굽기 설계 — 14.9.9절 개정 52, 서브에이전트 하나, 읽기 전용, 코드 대조). 지적 15건, 모두 반영했다(개정 54). 높음 둘은 코드로 다시 확인했다.

| 지적 | 반영 |
| --- | --- |
| 1 반투명 불투명도를 SSS 칸(`SurfaceOpacity`)에서 읽음 | `Opacity` 진입점, 훑기에서도 뺌 |
| 2 캐시 키에 라이트맵 UV 채널 번호가 없음 | 키 항목·시험 추가 |
| 3 유효 traits를 둘 곳과 `signedNormal`이 없음 | `MaterialRecord` 사본, 계획 항목 |
| 4 `BakeMaterialEvaluatorVersion`의 형과 올리는 조건이 없음 | 너겟 version Guid, 조건 목록 |
| 5 묶음 기준이 뒤 단계의 결과를 씀, 세지 않는 byte | 한 변² 상한, 입력 사본·전체 사슬 포함 |
| 6 texel 중심을 덮지 못한 삼각형이 0 | 보수적 덮기(IGD61) |
| 7 키 계산 스레드 | 게임 스레드 |
| 8 lit 판정과 키 목록이 다름 | 모듈의 shading model 집합 |
| 9 `WriteBakeScene`이 늘 거부하지는 않음 | 부르는 쪽이 상태를 봄 |
| 10 실패를 고르는 번호의 범위 | (표면, pass, 묶음) 순서 |
| 11 결정적 부동소수 범위 | 무게중심·채우기까지 |
| 12 clip·two-sided는 필요 없는 키 입력 | 뺌 |
| 13 선행 진단이 남음 | 두 행 삭제 |
| 14 겹친 큰 삼각형의 비용 | 상한과 까닭 기록 |
| 15 감긴 방향·삼각형 번호 | 적음 |

리뷰가 확인하지 못한 "Surface가 아닌 도메인"은 렌더러 규칙을 찾아 같은 규칙을 적었다.

리뷰 10(2026-12-22, IG4a4 구현 — 개정 51, 서브에이전트 하나, 읽기 전용). 지적 11건이고 동작 결함은 없었다. 빌드 전이라 컴파일·시험 결과는 묶음 끝에 확인한다.

| 지적 | 반영 |
| --- | --- |
| 1·2 `SamplerType`을 namespace 없이 씀(평가기, WARP 경우) | using 추가 |
| 3 `CHECK` 인자 안의 중괄호 쉼표 | 괄호 |
| 4 합성 참조 누락 시험 없음 | 시험 장면으로 만들 수 없다고 기록(14.9.7절) |
| 5 ASTC 노멀 배치·IGD57 채널 시험 없음 | `BakeMaterialTextureExtract_StoredChannels` |
| 6 쿠킹 텍스처 시험의 mip이 하나뿐 | `BakeMaterialTextureExtract_CookedMips`(자기 bulk + 상주 꼬리) |
| 7 `OnlyFirstMip` 판정과 쿠킹 결과를 대조하지 않음 | `TextureCook_StreamingRules`에서 대조, 추출 시험에 그룹 값 |
| 8 `TextureCookSampler`를 부르는 시험 없음 | 바꾸지 않음. 쿠킹이 이 함수로 샘플러를 만들고 `TextureCook_SamplerAndNorm16`이 그 값을 확인한다 |
| 9 거리장 크기 경우 없음 | 경우 둘 추가 |
| 10 WARP 경우 수 47 → 48 | 정정 |
| 11 차원이 어긋난 쿠킹 텍스처에 IGN023도 나옴 | 의도한 동작이라 단언 추가 |

리뷰 9(2026-12-22, IG4a4 텍스처 설계 — 14.9.4절 개정 49, 서브에이전트 하나, 읽기 전용, 코드·D3D11.3 명세 대조). 지적 18건, 모두 반영했다(개정 50). 높음 셋과 M2·M7·M9는 코드로 다시 확인했다. D3D 명세에 대한 지적(M1·M4–M6)은 명세 원문을 다시 대조하지 않았다. 그 가운데 Border 색과 면 순서는 WARP 시험이 확인한다.

| 지적 | 반영 |
| --- | --- |
| H1 `OnlyFirstMip`이면 늘 mip 0 하나 — 쿠킹은 조건이 더 있음 | 공용 함수 `TextureKeepsOnlyFirstMip` |
| H2 `AnisotropicPoint`를 Trilinear로 — 기본 그룹이 모두 점 mip | 점 mip → Bilinear, IGD47 고침 |
| H3 캐시 키에 합성 원본·저장된 mip·mip 옵션이 없음 | 키 항목 보충(14.9.5절) |
| M1 Border 색의 없는 성분 | 형식의 성분 수로 G·B = 0, A = 1 |
| M2 정점 단계 gather가 계약 위반이 됨 | gather 제외 |
| M3 `Normalmap` 전부 `Swizzled`면 비압축 노멀의 B·A를 잃음 | 늘 `Stored`, ASTC 노멀만 A → G(IGD57 고침) |
| M4 무한대 좌표를 모두 0으로 | 주소 방식마다 |
| M5 NaN λ의 근거 | 우리 고정값이라고 적고 대조에서 뺌 |
| M6 cube 면 같은 절댓값 순서 | Z, Y, X |
| M7 `DescribeTextureLinear`의 크기·오류가 빌드와 갈릴 수 있음 | 편향 없는 크기, 설정 검사 공유, `fitZ` 대조 |
| M8 상수 블록 평가 시점이 두 절에서 다름 | 14.9.5절 순서 4 하나 |
| M9 검사가 합성 참조를 열지 않음 | `DescribeTextureComposite`까지 |
| L1 WARP 오차, L2 미분 타원 변환 | 조건·처음 오차, 하지 않음을 기록 |
| L3 빌드 중 메모리 | 3배로 셈 |
| L4 없는 override 에셋 | UE 규칙(부모 값) 기록 |
| L5 External 시험, L6 문구 | 손으로 만든 IR, 문구 고침 |

리뷰 8(2026-12-19, IG4 설계 — 14.9절, 서브에이전트 하나, 읽기 전용, 코드·UE 5.8 대조). 지적 15건, 모두 반영했다.

| 지적 | 반영 |
| --- | --- |
| CustomizedUV·`Interpolate`가 정점 단계 값인데 표본점에서 바로 계산 | 정점에서 평가해 보간, 재질 공간은 캔버스 사각형(14.9.2절) |
| Double은 tile + offset, Double 행렬 없음 | 원문 표현·연산, tile 분할은 런타임 상수 프로그램과 같은 함수 |
| UV 1 이상의 자료가 없고 없는 채널 규칙이 런타임과 다름 | 메시 빌드 결과 전부, 마지막 채널(14.9.3·14.9.5절) |
| 인스턴스 격자 quad 미분이 seam에서 섞임 | 삼각형마다 quad 외삽 |
| 캐시 키 누락(샘플러·slot 테이블·LUT·profile·너겟 공통 키), libm, 스레드별 FP 설정, WARP bit 같음 비현실 | 키 보강, DeterministicMath, 작업마다 설정, D3D 정밀도 테이블 허용 오차 |
| 품질 High가 런타임과 다름, 렌더 경로 bit 묶음 | 품질 None·Deferred 우선(IGD42) |
| "쿠킹과 같은 함수"가 없음 | `MaterialTranslationPrepared` 공개 클래스, 모으기는 쿠킹과 같은 함수로 이동 |
| 문맥 값 오류(`PerInstanceFadeAmount`·`EyeAdaptationInverse`·`ReflectionVector` custom·`UnMirrored`·인스턴스 열·mip bias·형별 기본값·Particle 상태) | 14.9.3절 정정, `ReflectionVector` lowering 규칙 추가 |
| 채널 출처 모호 | `SurfaceOpacity` 우선, Surface `Normal`, `castShadowAsMasked` 채널 규칙 |
| chunk 표기·검사 빈칸 | 14.9.6절 표기·검사 보강, 14.8.3절 연결 |
| 원본 없는 텍스처 mip | 저장된 사슬, IGN023 detail 3 |
| 참조 줄·6.3·6.5·6.7절 낡음, 크기 올림·이방성 차이 미기록 | 정정, IGD47 |
| 진단 흐름(멈춤 시점·detail·렌더 타겟·스레드) | 14.9.5절 흐름, IGN033·IGN034 detail, 스레드 구분 |
| 이웃 채우기 근거·결정성·비용 | Jacobi 4겹, 경계 texel 비용 |
| 시험 빈칸 | 14.9.7절 보강 |

리뷰 7(2026-12-19, IG3 설계 — 14.8절, 서브에이전트 하나, 읽기 전용):

| 지적 | 반영 |
| --- | --- |
| World → `StaticLighting` 공개 의존이 레이어 원칙을 깸 | 새 모듈 `StaticLightingTypes`(IGD31) |
| `UnsupportedVersion`은 `ErrorCode`에 없음 | 판 불일치는 `CorruptData`(IGD32) |
| LOD 공유 인스턴스가 8.1.1절과 모순, IGN009가 지금 나올 수 없음 | 공유면 LOD 0만, 대조 함수와 손 LOD 시험, 추출 경로 시험은 RQ-IG8(IGD34) |
| ISM·Terrain을 가림에서도 빼 4.1절과 모순 | IG3e로 가림 전용 추출, Polyte는 RQ-IG7 |
| 해상도 0 진단이 5.4절과 다름, 제약 뒤 값 모호, `LightmapSettingAdjusted` 빠짐 | IGN002 detail 1, 제약 뒤 메시 값 명시, IGN031 |
| atlas 크기 범위·UE 근거 틀림 | 512–4096, 15.2절 |
| 그림자 플래그가 static 값만 봄 | `castShadow && castStaticShadow`(광원·하늘도) |
| `ForceSurface` 무시, `ForceVolumetric`가 IGN004보다 뒤 | UE `HasStaticLighting`대로, 판정 순서 |
| 인스턴스·광원의 Level 몫 기록 없음 | `BakeExtractResult` 대상 Level 테이블 |
| 정렬·중복 키가 LOD를 빼먹음, 진단 동률, Guid 무작위로 만들 수 없는 시험 | (key, subIndex, lod), (코드, object, detail), `guidSeed` |
| 실행 환경 값이 revision에 들어감 | Settings chunk 축소(IGD36) |
| IES가 7장과 모순, IGN011을 worker가 낼 수 없음 | `iesProfile` 추출, IGN011은 추출이 냄 |
| 조합 키에 슬롯 이름 | `AssetId`만 |
| 광원 설정이 하늘에도 생김 | `LightComponent`로 |
| UE 인용 오류(GetLightmapType 위치, boost ClampMin, MaxBounces, 하늘 둘, mip 범위) | 정정 |
| 모듈 의존 빠짐(WorldIntegration·TextureTools·Serialization 등), 메시 bulk 읽기 경로 | 3.2절·14.8.4절 의존 테이블, `Package::BulkBytes` |
| 볼록체 형상 없음, 형상 실패 진단 없음 | 상자·구·캡슐, IGN028 detail 2 |
| cubemap null·축소 aliasing | IGN030, 2 × 2 상자 평균 축소 |
| API(Level 포인터, allocator 인자, 진단 enum 자리, Auto backend, 실패 때 out) | `ObjectHandle`, 모듈 기본 allocator, `IgnisCore`, Validate 거부, out 비움 |
| 부분 굽기에서 다른 Level을 아예 뺌 | 조작·굽기 집합(IGD33) |
| 파일 필드 순서·행렬·bool 표기, 남는 byte, zstd 수준 | 표기 규칙, `BakeTransform` 축 벡터, 수준 3 단일 스레드 |
| 게임 스레드 O(n²) 계산 | snapshot 뒤 Task 병렬 |
| stale 참조(14.6.8·14.6.9·15장·WorldSettings 5장·4.5절 chunk·4.6절) | 모두 정정, IGN026–IGN031을 이번 개정에 4.6절로 |
| 시험 빈틈(IGN023·광원 종류·ForceSurface·여러 진단·형상 실패·castShadow), Cornell box 해상도·벽 두께·머티리얼 참조 | 14.8.7절 보강, override 128·64, 벽 10 cm, `AssetId` |

리뷰 6(2026-12-18, IG1c 설계 — 14.6.9절·에셋 시스템 10.2절 "IG1c1 개정", 서브에이전트 하나, 읽기 전용):

| 지적 | 반영 |
| --- | --- |
| 계약을 어긴 결과를 "로드 NotFound"로 적음 — 실제로는 매니페스트 검증이 게시를 막고 소스는 색인 낡음 실패 | 두 문서의 결과 문장 정정 |
| 디렉터리 alwaysCook(`/Game/Maps/`)·부분 쿠킹 디렉터리 인자가 텍스처를 직접 뿌리로 넣어 제외를 우회 | 디렉터리·PrimaryAsset 뿌리는 ImportOwner 소유자 처리기의 판정으로 뺌, 에셋 경로 뿌리는 남김 |
| `lightingData`가 Soft라 기본 설정에서 조명 자료가 쿠킹되지 않음(14.6.7절 문장 틀림) | hook을 세 갈래 판정(`Default`·`Skip`·`Follow`)으로, 레벨 처리기가 `LightBake.LevelData` 태그 간선을 `Follow` |
| 에디터 소스 준비 폐포(`EditorPrepareTable`)가 판정 없이 Hard를 따라가 붙을 기록이 어긋남 | 공용 판정 helper를 소스 폐포도 씀 |
| UE 근거가 런타임 판정(`AllowHighQualityLightmaps`)뿐 | 쿠킹 기준 `SupportsFeature`·Android Vulkan SM5·IOS Metal SM5/SM6, ES3.1급 형식이라 거짓임을 적음 |
| `r.SupportLowQualityLightmaps`는 쿠킹 기준이 아님 | `lowQualityLightmaps`는 Rocks 확장, UE 굽기 쪽 대응은 IG7(14.8.1절), VT·서버 쿠킹 기록 |
| 낡은 태그를 `CorruptPackage`로, 반대 방향은 조용히 통과 | 남기는 텍스처 `Skip`은 `MissingDependency`(NotFound), 태그 없음은 경고 `StaleIndexTags` |
| 빠진 의존이 색인에 없을 때 단계마다 결과가 다름 | 실행기 `MissingDependency`가 맞다고 기록(에디터 자료 손상) |
| 시험·계약 빈칸(디렉터리 뿌리·계약 위반·타입 0·소스 붙기·hook 스레드·그림자 역할) | 시험 목록, hook 계약(Registry 안 건드림·소스 스레드), 대표 타입 0은 판정 없음, `LightBake.ShadowTexture` |

리뷰 5(2026-12-18, IG1b2 구현, 서브에이전트 하나, 읽기 전용):

| 지적 | 반영 |
| --- | --- |
| 상주 경로 편입 알림 안에서 주 Level 볼륨 `isBase`가 거짓(World가 알림 뒤에 주 Level을 정하고 파괴 때 알림 앞에서 지움) | World가 주 편입은 `Adopted` 앞, 파괴는 `Removing` 뒤에 주 Level을 바꿈(14.6.6절), 알림 안 `isBase` 시험 |
| 자료를 내린 뒤 인스턴스 Level 재알림이 스펙에 없고 시험도 없음 | 14.6.8절에 적음, 자료 둘 중 하나를 내리는 시험 |
| 올린 자료를 끝으로 옮길 때 할당 실패면 순서가 바뀌어 늦게 올린 자료가 이김 | 뒤 자료를 한 칸씩 당겨 할당 없음 |
| 손상 자료·Initialize 훑기·기다리던 Level 내리기 시험 없음 | 시험 셋 더함 |
| 사본 주석이 "칸마다 본다"지만 시험은 일부 칸만, World 종료 뒤 확인이 늘 참 | `SameValue` 칸마다 비교 시험, 종료 뒤 남은 lease 0 확인 |
| 알림 안 `BindManager`가 자료 순서를 바꿈 | 알림 중 Busy, 알림 안에서는 찾기만(문서) |
| 주석 줄바꿈 깨짐 | 고침 |

리뷰 4(2026-12-18, 14.6.8절 IG1b2 설계, 서브에이전트 하나, 읽기 전용):

| 지적 | 반영 |
| --- | --- |
| 인스턴스 Level 알림이 볼륨 있는 것으로 좁혀짐 — 라이트맵·광원 항목도 주 자료에 있음 | 자료를 올리고 내릴 때 편입된 인스턴스 Level 전부에 알림 |
| 결과 유효 기간("다음 등록부 변경까지")과 대상 Level 알림이 맞지 않음, lease는 이동 전용 | 자료마다 고정 주소, 그 자료의 `Unregistering`까지 유효, `const AssetLease*`, 오래 쥐려면 `DuplicateLease` |
| `OpenStreamedBulk`는 패키지 안 bulk에 Unsupported | 패키지 안은 `With` + `Package::BulkBytes`, sidecar는 `OpenStreamedBulk` |
| Deinitialize 뒤 늦은 callback이 소멸한 등록부를 건드림 | 공유 통지 창(inbox), 내린 뒤 `Cancelled`는 Warning 없음 |
| 인스턴스 Level 볼륨이 UE와 다른데 기록 없음, 합치기 기준 볼륨 표시 없음 | IGD27·15.2절, `VolumeLightmapFound::isBase` |
| 유효성 hook이 컴포넌트를 받지 않아 지문을 못 냄 | hook과 `FindValid*`가 컴포넌트를 받음, 키만 아는 관련 광원은 Ignis 테이블(IG4b — 14.8절) |
| 상주 경로 형 판정 없음, 훑기가 파괴 대기 Level을 올림, 11.3.1절 hook 위치, 중복 키 드러남 알림 | 등록부 형 판정, `World::IsLevelPendingDestroy`, 정정, "알리지 않음" 명시 |
| 시험 목록 빠짐 9건 | 시험 목록에 더함 |

리뷰 3(2026-12-18, IG1b1 구현 34362bb65):

| 지적 | 반영 |
| --- | --- |
| 비동기 조명 기다림(준비 callback·Validating 대기)을 시험이 지나지 않음 | 형이 다른 에셋으로 callback TypeMismatch 시험, `PrepareLevelNow` 없음·형 불일치 시험. 기다리는 중 취소는 rig가 기다림을 붙잡을 수 없어 IG1c 쿠킹 자료로 |
| `Adopted`를 받지 않은 Level(CreateLevel 뒤 파괴)이 `Removing`을 받음 | Level 레코드 `announced`, 알린 Level만 `Removing` |
| listener 안 `DestroyLevel`이 막히지 않아 편입이 파괴 대기 Actor로 계속 | 알림 중 `DestroyLevel` Busy |
| 편집 저장 값 확인이 메모리 값뿐 | 새 `EditorPackageSet`으로 다시 열어 확인 |

리뷰 2(2026-12-18, IG1a 구현 9947e8305, 서브에이전트 하나, 읽기 전용, UE 5.8 줄 단위 대조). 식·상수·반올림·채널 배치는 UE와 같음을 확인했다. 지적과 반영:

| 지적 | 반영 |
| --- | --- |
| `Validate` byte 수 곱셈이 uint64를 넘쳐 손상 자료가 통과(볼륨 차원·깊이 맵) | 곱셈마다 넘침 검사, 벽돌 atlas 축 상한(256 벽돌)·(brickSize + 1) 배수, 시험에 감기는 입력 |
| `Float3Packed` 비정규 shift ≥ 32(UB) | shift ≥ 24면 0, 시험 `Float3Packed_TinyValuesAreZero`, 15.2절 |
| 큰 값·+Inf byte 변환이 UE SSE(0)와 다름(Rocks 255) | UE 결과가 플랫폼마다 달라(ARM 255) 포화를 유지, 15.2절에 기록 |
| 벽돌 층 일부만 빈 자료, indirection 없는 벽돌, atlas −1에 그림자 mask 통과 | 벽돌이 있으면 UE가 늘 만드는 층 모두 필수, atlas −1이면 mask 0(14.6.4절) |
| 굽기 키 시험이 같은 해시로 기대값을 만들어 해시 변경을 못 잡음 | 독립 BLAKE3 구현으로 구한 golden 키 시험 `StaticLighting_LightBakeKeyGolden` |
| 시험 fixture 벽돌 차원이 UE 배치와 다름 | brickSize 3·벽돌 4³, SH 여섯 층 모두 채움 |

리뷰 1(2026-12-16, 서브에이전트 하나, 읽기 전용, UE 5.8.4 원본·Rocks 코드 대조). 지적 23건, 모두 반영했다.

| 지적 | 반영 |
| --- | --- |
| LOD 0만 굽는다는 서술이 UE와 다름 | 4.1절 LOD 규칙, 8.1.1절 LOD 거르기, 9.6절 (키, LOD) 항목, IGD22 |
| 그림자 광선 앞·뒷면, `castStaticShadow` 규칙 불일치 | 4.1·6.6·8.1.1절을 UE 규칙(직접 그림자는 한면, 그 밖은 양면, 그림자 끔은 모든 광선 투명)으로 통일 |
| SDF upsample 식이 뒤집힘 | 7.5절 2단계를 UE 식(√(2ρ), `T − T mod 2 + 1`)으로 |
| FLayoutUV 탐색 방향·병렬 선택 | 5.3절·2.6절: 0.5배씩 줄이는 탐색, 큰 배율 첫 성공 |
| HQ·LQ 상수 저장 | 9.1·9.6절 `ScaleVectors[4]`·`AddVectors[4]`, 적재 때 고름 |
| 볼륨 SH를 L1으로 줄인다는 서술 | 7.6절: L2 그대로 |
| GPU 누적 결정성 | 8.3.2절 지속 누적 버퍼에 번호 순서로, 13.4절 구간 분할 불변 시험 |
| OIDN·Embree 스레드 수 결정성 | 10.3절 `maxMemoryMB` 고정, 8.2절 동률 hit 규칙, 13.10절 스레드 수 시험 |
| Static 광원 편집 뒤 이중 가산 | 11.3절 무효 규칙, IGD20 |
| 표본점 위치(파일 안·밖) 모순 | 8.1절을 4.5절(worker가 만듦)에 맞춤 |
| directional 원뿔 각도 이름 겹침 | 굽기 전용 필드를 빼고 런타임 `lightSourceAngle`(GPU Lightmass와 같음) |
| 해상도 조건 셋이 다름 | > 0(UE), 1–3은 IGN015, 여백 조건(5.4절) |
| 벽돌 거두기 순서 | 기하에서 먼 것부터(10.5절) |
| `staticLightingLevelScale` 쓰는 곳 없음 | 필드를 빼고 15.2절에 기록 |
| seed·seam 근거 오독 | 7.3절 seed = 굽기 키 + 라이트맵 안 위치, seam 값 맞춤 철회(IGD15) |
| 장·절 참조 오류 10곳 | 모두 고침 |
| stale 정의 셋 | 11.3.1절 하나로(머티리얼 캐시 키·관련 광원 포함), 1.5·12.5절이 따름 |
| 계획 14.10절 빠진 것 | GPU 없는 굽기 시험·스레드 수 시험(13.10절), probe cell 스트리밍 예산(9.7절), required/deferred 보고(13.1절), 재베이크 영향 범위(12.5절), 이동 수신자 정책(11.6절) |
| 진단 코드 없는 실패·저하 | IGN015–IGN025(4.6절) |
| 단계·의존 | IG3 선행에 IG2, 모듈 의존(3.2절), 14.3절 TargetProfile·CVar 행 |
| white furnace 정답 | 잘린 급수(13.3절) |
| 15.2절 빠진 항목 | ddx·ddy, `StaticLightingLevelScale`, 반사 capture, Static 광원 편집, 미리보기 전달, `BakeWhatYouSee` |
| `GMaxLightmapRadius` 뜻, `MeshOverlappingCorners` 이름 | 9.2절 경계 구 반경, 5.3절 `FindOverlappingWedges` |

리뷰 2(2026-12-17, 14.6절 IG1 세부, 서브에이전트 하나, 읽기 전용). 지적 13건, 모두 반영했다.

| 지적 | 반영 |
| --- | --- |
| 하위 텍스처가 에셋 규칙(패키지당 대표 에셋 하나)과 맞지 않음 | 별도 텍스처 패키지 + ImportOwner(IGD24, 14.6.4절) |
| Hard 참조면 자료 실패가 레벨 실패 | Soft + 로더가 함께 읽음, 실패는 Warning(IGD25, 14.6.7절) |
| World에 다른 Registry의 객체 handle | AssetId 통로, 등록부가 lease·사본(14.6.6·14.6.8절) |
| 편입·저장 경로가 실제와 다름(편집 열기·Tryout은 navigationData를 채우지 않음, 사본 저장) | 경로별 규칙(14.6.7절) |
| persistent Level은 패키지가 없음 | 주 Level(9.5.2·9.6·12·13장, 14.6.8절) |
| 볼륨 자료가 하나뿐 | `VolumeLightmapEntry` 인스턴스별, 빈 층 허용(14.6.3절) |
| `FStaticShadowDepthMapData`를 UE 런타임이 씀 | `StaticShadowDepthMap` 형식(채우기 IG6, 14.6.3절) |
| 쿠킹: 하늘 가림·AO도 HQ와 함께 뺌, LQ scale ≥ 0, 설정 키, 둘 다 거짓 | 14.6.5·14.6.9절 |
| 디코딩에 뒷면 조명이 없음 | 14.6.5절 |
| 컴포넌트 → 키 함수가 Developer에 있으면 런타임이 못 씀 | `StaticLightingWorld`(14.6.2절) |
| listener·조회 오류 규칙이 World 관례와 다름 | 14.6.6절 |
| `IgnisCore` → `StaticLighting` → World | 모듈 나눔(14.6.1절, 3.2절) |
| 이름·압축 표기·seed·`Removing` 알림·hook 범위 | 14.6.3–14.6.8절 |
