# 지형 — 10. 단계·선행·요청

[목차](README.ko.md)

## 10. 단계·선행·요청

### 10.1 단계

계획 순서대로 간다. 막힌 단계는 막힌 까닭만 적고 다음 막히지 않은 단계로 간다. 단계마다 리뷰어 하나가 구현과 이 스펙을 대조한다.

| 단계 | 내용 | 선행 | 완료 조건 |
| --- | --- | --- | --- |
| TN0 | 이 스펙과 리뷰 | — | 리뷰 반영·병합 |
| TN1 | 모듈 둘의 핵심(World 없이). `Terrain`: `TerrainSizing`, 칠 layer 정의 값(`TerrainLayerInfo` 필드 묶음 — 2.6절), 편집 원천 메모리 객체 `TerrainComponentEditData`와 byte 형식(2.3절), edit layer 값, 높이·법선 질의와 `RayCast`(4.4절의 World 없는 핵심). `TerrainTools`: CPU 병합 `TerrainMerge`(5.3절 — 높이 4방식·weight 3방식·layer 사이 2방식·layer마다 양자화·법선·mip·렌더 데이터 생성), `TerrainEditData`(5.5절 — 합성 읽기, 변경 sink), 병합 측정 gate | — | 단위 시험(12.1절)·UE 식 대조(12.3절)·측정 예산(5.3절) 기록 |
| TN2 | Actor·component·`TerrainInfo`·`TerrainWorldSubsystem`(LOD 그룹 표 포함), 공유 속성 meta(TNR6 전에는 meta 이름만 두고 Inspector 표시는 TNR6 뒤), `TerrainLayerInfo` 에셋 타입과 구멍 layer 엔진 콘텐츠, edit layer 조작(5.5절 표 — 함수만), 저장·불러오기(component별 bulk — TNR13), `TerrainRectChangeStep` undo(5.7절 — 기존 `StructuralStep`) | TN1, TNR13(TN2e만), TNR15(TN2f만) | 저장·다시 열기 byte 일치, undo·redo 시험 |
| TN3 | `TerrainCollisionComponent`, Jolt heightfield·칸 구멍 patch, 단순·복잡 질의 표지, 물리 머티리얼 표·우세 layer, 질의 API의 충돌 원천, 편집 획 충돌 갱신 | TN2, TNR8 | 충돌 시험(12.1절)·캐릭터가 지형 위를 걷는 World 시험 |
| TN4 | 렌더: World interface `RenderTerrainScene`, 인스턴스 종류 `Terrain`·`TerrainRenderDesc`·`TerrainVertexInput`·LOD(강제 우선순위)·morph·LOD 그룹 이웃 LOD·component LOD bias·구멍(Masked)·편집 부분 갱신, mip 전체 상주 | TN2, TNR1, TNR2, TNR4(사용 표지 "지형") | 렌더 시험(같은 입력 → 같은 이미지 해시, GL ES·Vulkan·D3D11), 화면 직접 확인 |
| TN5 | 머티리얼 노드 8개 `Terrain.*`(`TerrainMaterial` 모듈 등록, 코드의 `Landscape.*` 이름 바꿈 — 10.4절), 조합 머티리얼 instance, 런타임 머티리얼 instance·파라미터 API, 칠 layer 썸네일 | TN4, TNR4(정적 파라미터) | 머티리얼 컴파일 시험·화면 |
| TN6 | 편집 모드 틀(TNR11 — Strata 장 먼저), `TerrainEditMode`, `TerrainEditor` 패널 뼈대, Manage: New·Import(높이)·Select·Add·Delete, 붓 표시·보기 모드(TNR5) | TN4, TNR11, TNR5, ST9b | 실제 UI 경로로 새 지형 만들기·저장·다시 열기(self-test·snapshot) |
| TN7 | Sculpt 도구 12개(합성 읽기·Flatten eyedropper 포함)·붓 7종·단축키, 기존 지형 가져오기 변환(8.8절) | TN6, ST9c(gizmo가 쓰는 Copy/Paste·Mirror·가져오기 변환만) | 도구별 UE 식 대조 시험, 실제 UI 경로 |
| TN8 | Paint 도구·TargetLayers 패널·Create Layer Info 화면·칠 제한·layer 가져오기·내보내기. `TerrainLayerInfo` 새 에셋 만들기 hook(새 layer info 기본)과 `layerName` 태그 hook(2.6절 TN2a 세부) | TN7, TN5 | 칠 시험·화면 |
| TN9 | EditLayersStack 패널·메뉴(UE 항목 — 7.5절) | TN8 | 조작마다 undo 시험·화면 |
| TN10 | spline 데이터·래스터·Splines 도구·텍스트 복사·붙이기·`EditorApplySpline`(메시 생성은 CM6 뒤 TN10b) | TN9, ST9c | 래스터 UE 식 대조·화면 |
| TN11 | grass type·grass map(TNR10)과 그 쿠킹·배치(component 분할)·수명·`SetGrassEnabled` | TN5, TN12, CM6, TNR10 | 결정적 배치 시험·화면 |
| TN12 | 쿠킹: 렌더 데이터·충돌·가장자리 일치(9.3절 — LOD 그룹 포함)·대상별 빼기·증분 키·저장 압축 측정(TND17). CR22 뒤 TN12b: region 공간 로드·격자 크기 바꾸기·편집 영역·spline 메시 Actor | TN3, TN4, TNR13, (TN12b) CR22·CM6 | 쿠킹 결정성·쿠킹 게임에서 같은 결과(1.1절 4 — grass는 TN11 뒤) |
| TN13 | 내비게이션 heightfield 원소·수집 방식 | TN3, TNR7 | navmesh 시험(1.1절 5) |
| TN14 | HLOD `TerrainMeshProxyComponent` | TN12b, CR36, CM19 | HLOD 시험 |
| TN15 | Polyte 지형, runtime virtual texture, Sparks 스크립트 brush·사용자 도구(절차 edit layer, EditLayersStack Brushes 메뉴), LandscapePatch 대응, GPU 물리 머티리얼 출력, 머티리얼 위치 오프셋 충돌 굽기, render target 그리기·가져오기·내보내기, 절차 edit layer GPU 그리기(GPU 병합 전체는 TN1 측정이 예산을 넘으면 그때 — 5.3절) | Polyte, 렌더 RVT·render target, Sparks | 항목별 |

텍스처 스트리밍 연결(TNR3)은 단계 번호를 두지 않는다. 텍스처 스트리밍 시스템이 생기면 그 문서의 단계에서 지형 삽입 텍스처를 붙인다(3.6절·9.5절). 그 전까지 지형은 mip 전체 상주다.

#### TN1 세부 단계

TN1은 여섯 묶음으로 나눠 묶음마다 커밋·리뷰한다. 모두 World·에셋·렌더러 없이 돈다.

| 묶음 | 모듈 | 내용 | 시험 |
| --- | --- | --- | --- |
| TN1a | `Terrain` | 모듈 뼈대(`Terrain.Build.cs`·안정 ID 파일·등록 함수 `RegisterTerrainTypes`). `TerrainSizing`(크기 값·검사·정점·quad 수 — 2.2절). `TerrainHeightCodec`(UE `LandscapeDataAccess`: 높이 ↔ 로컬 cm, 법선 B·A 부호, 기본 texel — 2.1절 6·7). 칠 layer 섞기 값: 리플렉션 enum `TerrainLayerBlendMethod`와 병합 입력 값 `TerrainPaintLayerBlend`(`layerInfo` `AssetId`·`blendMethod`·`blendGroup`·`hole` — 2.6절 필드 중 병합이 쓰는 것, 나머지 필드는 TN2 에셋). 편집 원천 `TerrainComponentEditData`와 byte 형식(2.3절 — 형식 판 번호, 빠진·잘린 입력은 `CorruptData`) | 크기·높이 부호·형식 왕복·손상 입력 |
| TN1b | `TerrainTools`(Developer) | 모듈 뼈대. alpha 부호(UE `PackHeightAlpha`·`UnpackHeightAlpha`·`PackWeightAlpha`). `TerrainMerge` 높이: 4방식·layer마다 양자화(5.1절 3·5.3절 2), 법선(5.1절 5·5.3절 4 — 가장자리 null 삼각형, `neighborEdges`) | 높이·법선 UE 식 대조(12.3절) |
| TN1c | `TerrainTools` | `TerrainMerge` weight: Additive·Subtractive·Passthrough·AlphaBlend, layer마다 16 bit 양자화, PremultipliedAlphaBlending(비가산 단계 포함), FinalWeightBlending(합 0), 구멍 layer 빼기, 최종 8 bit(5.1절 4·5.3절 3) | weight UE 식 대조 |
| TN1d1 | `TerrainTools` | heightmap 렌더 데이터(2.4절 렌더 데이터 규칙 1–4·7·8): component texel 배치(subsection 경계 texel 중복)·mip, `cachedLocalBox`·`mipToMipMaxDeltas`, 묶음 공유 배치(한 변 component 수·`heightmapScaleBias`)와 텍스처 mip 조립 | mip·bounds·LOD 오차 UE 식 대조, 배치 표 값 |
| TN1d2 | `TerrainTools` | weightmap 렌더 데이터(2.4절 렌더 데이터 규칙 5·6): 묶음 channel 배치(`TerrainWeightmapLayout` — 칠 layer 번호로, `TerrainWeightmapAllocation` 변환은 TN2)·텍스처 조립·mip | 배치 UE 가져오기 규칙 대조, mip UE 식 대조 |
| TN1e | `TerrainTools` | `TerrainEditData`(5.5절): component 묶음 위의 읽기·쓰기(높이·height alpha·weight, 걸친 component 모두에 같은 값), 합성 읽기, 병합 결과 읽기, `ComponentsInRect`, 건너뛴 칸 수, `TerrainChangeSink`, 잠긴·도구 불가 layer 거부, 겹침 정점 검사(2.3절 — Error 로그·작은 `sectionBase` 값으로 맞춤). component 묶음은 World 없는 값(component마다 `sectionBase`와 편집 원천)으로 받고 TN2가 `TerrainInfo`에서 채운다. `ChangeGridSize`는 region이 생기는 TN12b에 둔다 | 읽기·쓰기·합성 읽기·sink·겹침 |
| TN1f | `Terrain`·`TerrainBench` | World 없는 높이 질의 `TerrainHeightQuery`(정수 격자·삼각형 보간 높이·법선·`RayCast` — 4.4절, 대각선 (x, y)–(x + 1, y + 1)). TN2의 `TerrainInfo` 질의가 이것을 부른다. 측정 프로그램 `Programs/TerrainBench`(붓 적용 한 번·지형 전체 병합 — 12.5절)와 측정 기록 | 질의 시험, 측정값을 12.5절에 적음 |

#### TN2 세부 단계

TN2는 열 묶음으로 나눠 묶음마다 커밋·리뷰한다. TN2b2b1은 끝났고(개정 37) TN2b2b2는 TNR19가 Strata EQ1(b91cb5e60)로 끝나 착수했고(개정 40), TN2e는 TNR13(레벨 패키지 component별 bulk) 뒤다. TN2f(구조 스냅샷·복제 부가 byte — TNR15)는 Strata NP1·NP2로 할 수 있어 TN2d 앞에 한다(개정 32). TN2d는 TN2d1–TN2d5로 나누고 단계마다 착수 때 세부를 적는다(TN2d1 끝 — 개정 34). TN2d2a3(Create·Delete)과 TN2d2b2(Collapse·Collapse All — 끝이 Delete)는 TNR20(Strata SO1 — 기록되는 하위 객체 생성·삭제) 뒤다(개정 43·46). TNR20은 SO1(ee0a994d4)로 끝나 착수했다(개정 48). TN2d2a3은 끝났다(개정 49, 리뷰 반영 개정 50). TN2d2b1(Clear)은 layer 객체를 만들거나 없애지 않아 먼저 했다(개정 46·47). TN2d3(새 지형)도 기본 layer "Layer"를 객체로 만들어(UE `ALandscapeProxy::Import` → `CreateDefaultLayer` — `L/Private/LandscapeEdit.cpp:3748`·`L/Private/LandscapeEditLayers.cpp:8821`) TNR20 뒤다(개정 47). TNR20이 끝나 계획 순서(TN2d2a3 → TN2d2b2 → TN2d3 → TN2d4)로 간다(개정 48). TNR17은 Strata EF1(09d7d4f55)로 끝났지만 UE 5.8 확인으로 TN2b2b가 명시 토글이 되어 지형은 쓰지 않는다(개정 36). 나머지는 막힘이 없다. 편집 World에 모듈 subsystem이 생기는 것(TNR14)은 Strata WS1(624924c9f)로 끝났다. TN2 시험은 subsystem을 넣어 만든 World로 돈다.

| 묶음 | 모듈 | 내용 | 시험 |
| --- | --- | --- | --- |
| TN2a | `Terrain` | 에셋·설정·edit layer 타입. 의존 추가(공개 AssetRuntime·PhysicsAssets·Texture·CoreTypeBindings, 비공개 Config·ContentHashing). `TerrainLayerInfo` 에셋(2.6절 필드 전부, `Validate` — `hardness`·`minimumCollisionRelevanceWeight` 0–1, 병합 입력 값 `TerrainPaintLayerBlend`로 바꾸기). `TerrainSettings`(설정 struct `Settings(Branch = "Engine", Section = "Terrain")` — 7.5절 끝 값과 UE 기본값). edit layer 클래스 `TerrainEditLayer`(추상)·`TerrainStandardLayer`·`TerrainSplineLayer`·`TerrainProceduralLayer`(추상)와 필드·능력 질의 일곱(5.2절), `TerrainHeightBlendMode`를 `Terrain`으로 옮김, TN1e 입력 `TerrainEditLayerState`로 바꾸기(`TerrainTools` `MakeTerrainEditLayerState`). 구멍 layer 엔진 콘텐츠 `/Engine/Terrain/HoleLayer`(`asset-new`로 만든 에디터 패키지 커밋, 고정 id 상수 `EngineTerrainHoleLayerId`. 지형이 Hard로 참조하므로 `EngineContent.json5`의 `requiredAssets`에는 넣지 않는다 — 지형 없는 게임에 들지 않게. 같은 id로 다시 만드는 `asset-new --asset-id`는 TNR16). 새 리플렉션 타입·필드의 안정 ID 등록 | 에셋 저장·읽기 왕복(필드 전부), `Validate` 경계, 설정 기본값 UE 대조, 고정 id 상수와 저장소 에셋 대조, 능력 질의 UE 값, 상태 변환 |
| TN2b1 | `Terrain` | Actor·component 클래스와 필드, component 등록 규칙, 주인 렌더 값을 component에 넣기(2.2절 TN2b 세부). 의존 추가(World). 렌더 표현은 TN4, 충돌은 TN3 | World 시험: Actor spawn·`AddComponent`·등록 순서·root 붙이기, 주인이 아니거나 크기가 다르거나 다른 부모에 붙은 component 등록 거부, 상대 transform 맞춤과 Warning(위치·회전·scale·Z 각각), 주인 렌더 값 → component(등록 때·바뀔 때·편집 취소 뒤, 주인과 region), 필드 기본값 UE 생성자 대조, 저장 왕복, 편집 원천 수명(component가 없어지면 해제) |
| TN2b2a | `Terrain` | 공유 속성 표(TNR6 전 — meta 이름 `TerrainInherited`·`TerrainOverridable`은 TNR6 뒤)·복사(`TerrainSharedProperties`, 에디터 데이터 빌드만 — `EditObjects` 한 번(origin `Propagation`)이라 Transaction 하나, 덮어쓴 이름은 건너뜀, `AfterUndo`에서는 다시 복사하지 않음), region transform 맞춤(2.2절 TN2b 세부) | 표와 스키마 대조, 상속 복사와 덮어쓰기 유지(모든 필드 대조, 같은 값 region 빠짐), 복사 뒤 region component 렌더 값, 복사 undo 되돌림, transform 맞춤(에디터 데이터 빌드만)과 Info 로그 |
| TN2b2b1 | `Terrain` | 덮어쓰기 표지 토글 `SetTerrainSharedPropertyOverride`(2.2절 — UE `SetSharedPropertyOverride`: 붙이기는 표지만, 떼기는 주인 값 복사 뒤 표지 빼기, `EditObjects` 한 번 — TN2b2b2에서 떼기는 둘) | 붙이기·떼기·이미 그 상태(빠짐), 표 순서 자리, 대소문자만 다른 중복 떼기, 상속·표 밖 이름·잘못된 origin·형 거부, 떼기 뒤 렌더 값, 붙인 뒤 복사가 건너뜀, undo가 두 필드를 함께 되돌림 |
| TN2b2b2 | `Terrain` | region 편집 잠금 `TerrainRegion::CanEdit`(TNR19 끝 — 상속 필드·표지 없는 덮어쓰기 가능 필드는 `User`·`Tool` 편집 거부, World 밖 region은 상속 필드만 허용), 필드 id → 표 항목 `FindTerrainSharedPropertyByField`, 토글 떼기를 표지 있는·없는 region 편집 둘로(2.2절 개정 40·41). 후속: `terrain`의 grid 기반 잠금은 9.2절 격자 단계 | 상속·표지 없는 필드의 `User`·`Tool` 편집 거부·표지 뒤 허용·공유 속성 밖 필드 허용, 복사(`Propagation`)·undo 통과, `CanEditTargets`(기본 `User`), World 밖 region은 상속 필드만 열림·주인 `Terrain`은 잠기지 않음, pool 없는 World는 표지 있을 때 Error, 표 항목마다 필드 id 조회 왕복, 표지 없는 region 떼기는 `Propagation` 편집·표지 있는 region과 섞인 떼기의 outcome 합 |
| TN2c1 | `World`·`Terrain` | World Component 등록 hook 짝(EngineRuntime 17.8절 — 편집 World도), `TerrainWorldSubsystem`(모듈 객체가 World subsystem catalog에 제공 — Navigation 선례, 의존 추가 ModuleLoader)과 `TerrainInfo` 등록 색인(2.7절 TN2c 세부): proxy·component 등록·해제(region이 주인보다 먼저 와도 같은 결과), GUID 표, 크기 다른 proxy 거부, 주인 둘 Warning, region 정렬, `(componentX, componentY)` → component(같은 칸 두 번·배수 아님은 Error), 칸 범위, LOD 그룹(TND16), 에디터의 등록 때 공유 속성 복사·transform 맞춤 | World hook 순서·편집 World·파괴 경로, 12.1절 "등록·질의"의 등록 항목 |
| TN2c2a | `Terrain` | 칠 layer 사용 표(주인 `targetLayers` 순서, 구멍 자리 채우기, 주인 등록·편집·undo·해제 때 다시 만들기)와 병합 예약 표(`TerrainMergeKind`, component·지형 전체 예약, 행 우선으로 꺼내며 비우기, component가 빠지면 예약도) — 둘 다 에디터 데이터 빌드만(2.7절 TN2c2 세부) | 12.1절 "등록·질의"의 layer 표·예약 표 항목 |
| TN2c2b | `Terrain` | World 질의(2.7절 TN2c2b·4.4절 — frame `TerrainToWorld`, 로컬·world 높이·법선·ray·칠 weight, 질의 묶음 지연 생성·버림·`NotifyMergedDataChanged`, `TerrainHeightQuery::Locate` 공개). 에디터 데이터 빌드만(원천은 병합 높이). 쿠킹 원천과 게임 빌드 공개는 TN3 | 12.1절 "등록·질의"의 질의 항목 |
| TN2f | `Terrain`(시험은 `TerrainTools`도) | 구조 스냅샷·복제의 편집 원천(TNR15 — Strata NP1·NP2 끝, 개정 32에서 TN2d 앞으로 당김): `TerrainComponent`의 hook 짝 `WriteNativeEditData`·`ReadNativeEditData`(2.3절 "구조 스냅샷·복제" — 2.3절 byte 형식 그대로, 용도마다 같은 byte, 편집 원천이 없으면 0 byte). 복제·복사·붙이기(NP3)는 Strata 복제 명령이 같은 hook을 부른다 — 지형 쪽 일은 없고 시험은 그 명령 단계에 든다 | hook 직접 왕복(용도 셋 byte 같음)·없는 편집 원천·손상·새 판 byte(빈 상태와 오류), `HasNativeEditData` 참, `AppendNativeEditData`·`ApplyNativeEditData` 왕복(다른 component로), Tryout 복제 뒤 편집 원천 byte 일치와 Tryout World 높이 질의. 삭제 → undo는 TN2d4(EditorBackend 구조 삭제) |
| TN2d1 | `Terrain`·`TerrainTools` | World 편집 묶음과 병합 처리(2.7절 TN2d1 세부): `PruneGone` 공개, `TerrainInfo`에서 `TerrainEditData` 묶음 채우기(`TerrainWorldEdit` — 주인 `editLayers` → `TerrainEditLayerState`, component 편집 원천은 Borrow로 쥠), 칠 layer 섞기 값 원천 `TerrainPaintLayerSource`, 병합 예약 처리(`TerrainWorldMerge::Process` — 높이·법선(이웃 한 줄)·bounds·LOD 오차·weight(0인 칠 layer 빼기)·배치 필드(`EditObjects`)·`NotifyMergedDataChanged`, 실패하면 예약 되돌림). 렌더 부분 갱신(3.2절)·충돌·grass·내비 갱신은 그 단계(TN3·TN4·TN11·TN13)가 이 처리 끝에 더한다 | 묶음 채우기(layer 순서·상태, 편집 원천 없는 component), 처리 결과 = 직접 병합, 배치 필드, 질의 묶음 갱신 |
| TN2d2a1 | `Terrain`·`TerrainTools` | 끝(3bc974b3a) — 편집 원천 항목 빼기·자리 넣기·자리 찾기·`TerrainEditLayerData::TryClone`, sink `RecordLayerEntry`와 기록 형식, `TerrainEditLayer::CanEdit` 잠금 | 항목 빼기·되넣기 byte, 넣기 거부(자리·GUID·평면 크기·겹침), 복제, 잠금 hook UE 대조 |
| TN2d2a2 | `Terrain`·`TerrainTools` | `TerrainEditLayerOps`의 Reorder·Rename·보이기·잠그기·alpha·빼기 표지·Show Only·Show All, 거부 값 enum `TerrainEditLayerRefusal`·이유 글, 질의 함수(Create 것은 종류 판정과 함께 TN2d2a3), 병합 예약, `TerrainEditLayer::CanEdit` 출처를 `User`만으로(개정 43), World 병합이 alpha 평면 없는 비Additive layer를 alpha 0으로 읽음(개정 44) — 끝. 리뷰 반영(개정 45): 실패 되돌리기, 무변화 경로의 진입 검사, Visibility alpha 거부, 불변식·예약 실패 로그, alpha 0 평면 공용 도우미. 다른 형 hook 거부(`Unsupported`)는 지금 이 필드를 `Tool`로 막는 형이 없어 `EditObjects` 시험이 덮는다. 되돌리기 경로는 쓰기 실패 주입이 없어 시험하지 못한다(TN1e 할당 실패와 같은 한계) | 거부 규칙마다 질의(로그 없음)·조작(Warning 정확히 하나·아무것도 바뀌지 않음), Reorder 잠금 거부·같은 자리·범위 밖·원소 쓰기 뒤 순서와 편집 원천 그대로, Rename(자기 이름·대소문자만 바꾸기 `NameExists`·None 받음·잠김), alpha 경계 −1·0·1과 NaN·inf, Visibility 대상과 spline의 `AlphaUnsupported`(잠금보다 먼저), 잠긴 layer가 섞인 Show Only·Show All(잠긴 layer도 바뀜), 빼기 표지 정렬 자리·이미 그 상태면 변화 없음, 병합 예약 종류(Rename·잠그기·변화 없음은 예약 없음), 조작 뒤 `TerrainWorldEdit` 묶음 만들기 성공, 보이기·Reorder 뒤 `Process` 결과 = 직접 병합, hook은 `User`만 거부(`Tool`·`Propagation`·`Undo` 통과), 다른 hook 거부는 `Unsupported`·진행 중 `InteractiveEdit`면 `Busy`(바뀐 것 없음), `editLayers` undo(`CaptureUndoReferences`·`UndoTarget.referenceFields`) 뒤 목록. 리뷰 반영: 이유 글 문자열, Reorder 뒤 `Process` = 직접 병합, 잠기지 않은 layer를 잠긴 layer 자리로 옮기기 성공, 진행 중 `InteractiveEdit`면 무변화 경로까지 `Busy`, null·파괴된 항목(다른 형 항목은 `ObjectRefArray` 형 검사로 만들 수 없다), 주인이 아닌 handle, Show Only의 없는 GUID, alpha −∞·범위 밖, 조작 함수의 잠긴 spline alpha(`AlphaUnsupported`), 잠긴 layer의 빼기 표지·잠금 풀기, 다른 layer 이름으로 Rename 거부, None 질의, World 병합의 alpha 없는 비Additive layer |
| TN2d2a3 | `Terrain`·`TerrainTools` | Create·Delete(5.5절 TN2d2a3 세부 — 개정 48, layer 객체는 sink 구조 함수 `CreateSubobject`·`DestroySubobjects`, TNR20 = Strata SO1 ee0a994d4로 풀림), 항목 기록, Delete 기록 크기 Warning | 상한·종류 하나(IsA)·이름 규칙("Layer"·"Layer1"이 있으면 "Layer2", 메뉴 이름 "Splines", 대소문자)·객체 이름, 주인·region component 모두 항목, 편집 원천 없는 component·불변식 위반, 두 번째 component에서 sink 실패 시 첫 component도 그대로, `EditObjects` 실패 뒤 byte 같음과 남은 기록이 무해함, 항목 기록(순서·자리·뺀 항목 byte), redo의 `Added` 중립 항목, 예산 Warning, Delete·Create undo 뒤 저장 집합에 떼어 낸 layer 없음(에디터 sink — TN2d4와 함께) — 끝(개정 49). 시험 `Terrain_EditLayerOpsCreate*`·`…Delete`: 질의(상한이 먼저·종류 입력 오류는 로그 없음), 거부 글(단수·복수), 이름 "Layer1"·"Layer"·"layer2"와 객체 이름 `TerrainStandardLayer_0…2`·`TerrainSplineLayer_0`, 기록과 멱등 되돌리기·다시 적용, Delete 거부·예산 Warning·`Discard`(이름 풀림·`CollectInners`에서 빠짐), sink 기록·만들기·없애기 실패, 목록 쓰기 실패(마지막 기록 뒤 시작한 `InteractiveEdit`로 `Busy` 주입) 뒤 되돌림, `Busy`, 편집 원천 없음·항목 없는 component, 이름 pool 없음 `NotReady`, 기록하지 않는 sink. 시험하지 못하는 길: 주인 타입 hook 거부(`Tool`로 막는 형이 없다 — TN2d2a2와 같다), 새 GUID 항목이 이미 있는 component(무작위 GUID), 항목 넣기 중간 실패(자리를 미리 잡는다), 64 byte 형 조각 자르기(그렇게 긴 layer 형이 없다). 리뷰 반영(개정 50): Create 되돌림의 객체 없애기를 묶음을 닫은 뒤로(시험 sink가 Strata처럼 GC 안전 지점을 본다), 실패 원인 Error 보강, 이유 글 형 이름을 형 조각으로, 이름·구분자 상수, 시험 보강(번호 붙은 요청 이름 "Layer_3" → "Layer_31", 0번 Delete의 순서·기록 자리, 묶음 열기 실패 Error 수 정확히) |
| TN2d2b1 | `TerrainTools` | Clear·칠 layer 하나 Clear(5.5절 TN2d2b1 — 개정 46): `TerrainEditLayerClearTargets`, 거부 `Hidden`·`Locked`·`ReservedForSplines`·`EditingUnsupported`·`NoLayerInfo`와 질의 둘, 항목 바꿔 넣기 기록(`TerrainLayerEntryRecord.added`), 병합 예약 — 끝(cb8e0e169). 리뷰 반영(개정 47): 예산 Warning은 기록이 모두 성공한 뒤, 목록 확보 실패 로그, 형 이름을 읽지 못하면 Error, 병합 예약 실패 계약 주석 | 대상 표지마다 지운 항목(높이 32768·구멍 아닌 weight 평면과 alpha 평면 빼기·구멍 평면만·한 평면만)과 그대로인 나머지, 주인·region component 모두, 거부 넷(이유 글·순서 — 숨김이 잠금보다 먼저. `EditingUnsupported`는 편집 도구를 거부하는 구체 형이 아직 없어 시험으로 만들 수 없다), 빈 대상 Error, 이미 지워짐은 변화 없음·예약 없음·진행 중 편집 `Busy`, 기록 순서(component마다 `Removed`·`Added` 같은 자리·`added` 내용), 두 번째 component sink 실패 시 아무것도 안 바뀜, 예산 Warning, 기록으로 되돌리기·다시 적용(멱등 규칙을 시험 쪽에서 적용), 빼기 표지 그대로, 예약 종류(전체·weight만), 처리 결과 = 직접 병합. 개정 47 보강: 칠 layer 하나(alpha 평면 rock·구멍 layer)를 조작으로, 남은 평면·높이·height alpha byte 그대로, Weightmap이 높이를 남김, Base 항목 byte 그대로(주인·region), 처리한 병합 weight(Weightmap·Visibility 뒤 Base grass만), 이미 지운 대상의 `Busy`, sink 실패 때 기록 한 쌍 |
| TN2d2b2 | `TerrainTools` | Collapse·Collapse All(5.5절 TN2d2b2 세부 — 개정 51): 두 layer 선택 병합(`TerrainMerge::MergeIntermediateWeights` — 최종 정규화 없음·내림), Collapse All은 최종 병합을 0번에, 바꿔 넣기 뒤 Delete 기록, 병합 처리와 나눠 쓰는 내부 함수 | 직접 병합과 같은 결과, 거부 규칙, 항목 기록·되돌리기, 실패 뒤 바뀐 것 없음 |
| TN2d3 | `TerrainTools` | 새 지형 만들기(TNR20 뒤 — 기본 layer 객체는 sink 구조 함수, 개정 47. UE `FLandscapeEditorDetailCustomization_NewLandscape::OnCreateButtonClicked`·`ALandscapeProxy::Import`(`LE/Private/LandscapeEditorDetailCustomization_NewLandscape.cpp:1145`·`L/Private/LandscapeEdit.cpp:3156`) — 크기 검사, GUID, component 배치, 표준 layer "Layer" 하나, 가져온 높이, 새 칠 layer info 기본값 — 2.6절) | 크기 경계, 만든 지형의 등록·병합 결과·질의 |
| TN2d4 | `TerrainEditor`(새 Editor 모듈) | 에디터 sink(기록 시점 — 5.5절)와 `TerrainRectChangeStep`(5.7절), 병합 처리 시점(5.4절 — 도구·조작 직후, 자기 Transaction 끝 전, undo·redo 뒤, 다른 편집기가 연 Transaction의 예약), 타입 hook의 병합 예약(`AfterEdit`·`AfterUndo` — edit layer가 subsystem을 찾는 길) | 12.2절 "undo"(삭제 → undo 포함) |
| TN2d5 | `TerrainEditor` | 저장 쪽: 저장 전 남은 병합 끝내기(5.4절 — UE `OnPreSave`), 재저장 목록(2.7절 `ModifiedProxyCount`)으로 레벨 수정됨 표시와 저장 뒤 비우기(UE "Save Modified Landscapes"). Strata에 저장 전·뒤 hook과 Transaction 밖 레벨 dirty 표시가 없어(개정 32 확인) 착수 때 세부와 함께 요청한다(TNR18) | 저장 전 병합, 재저장 목록 dirty·비우기 |
| TN2e | `Terrain`·`TerrainTools`·`TerrainEditor` | 저장·불러오기(TNR13a 뒤 — LevelPackage 7장 개정 5, LP-D17–D25). 편집 원천은 레벨 표 `LevelAsset::componentData`의 행 bulk다: 에디터 저장·열기가 이미 있는 hook 짝 `WriteNativeEditData`·`ReadNativeEditData`를 새 용도 `NativeEditDataPurpose::LevelSave`로 부르므로 `TerrainComponent`가 따로 할 일은 없고, 이 용도 byte는 디스크에 남아 판 번호가 byte 안에 있어야 한다(2.3절 `TerrainEditDataFormat` 판 1 — 이미 그렇다). 행 읽기는 레벨 편입 전(`LevelBodyLoaded`)이라 등록 hook은 읽은 편집 원천을 본다. `TerrainEditor`가 거는 레벨 열기 hook(`Validate`·`ReconcileSharedVertices` — 2.3절)은 `OpenLevel`이 돌아온 뒤 건다. 저장 전 병합(TN2d5)은 `SaveLevel`을 부르기 전에 끝낸다. 레벨을 다시 저장하는 commandlet은 에디터 데이터 빌드라 같은 hook을 건다. 빠지거나 잘린 bulk·read hook 실패(`CorruptData`)는 열기를 실패시키지 않는다 — Warning, `LevelOpenResult::failedComponentData`, 패키지 읽기 전용(LP3d 규칙 — 원인 오류는 로그). 형이 바뀐 행도 읽기 전용이고 `level-data-drop --mismatched`로 버린 뒤 저장한다. 지형은 배치 prefab에 넣지 않는다(prefab이 펼친 Actor의 native 편집 데이터는 레벨에 저장되지 않는다 — Warning) | 저장·다시 열기 byte 일치, 손상·빠진 bulk는 hook 반환 `CorruptData`와 읽기 전용 열기, 형 바뀐 행 읽기 전용, 겹침 맞춤 로그 |

### 10.2 선행(다른 문서의 단계)

| 선행 | 쓰는 단계 | 지금 |
| --- | --- | --- |
| Strata ST9b(레벨 viewport·구성 요소 트리) | TN6, component Details | 설계 37장, ST9b1–3 막힘 없음 |
| Strata ST9c(picking·gizmo) | TN7(Copy/Paste·Mirror·가져오기 변환)·TN10 | SP-RN2 스펙 대기 |
| 카탈로그 CM6(ISM·SplineMesh) | TN10b·TN11·TN12b | 대기 |
| 카탈로그 CR22(World Partition) | TN12b·TN14 | 없음 |
| 카탈로그 CR36(HLOD) | TN14 | 없음 |
| 물리 PA07(heightfield 형상) | TN3 | 계획 — TNR8 |
| 레벨 패키지 component별 bulk(TNR13) | TN2e·TN12 | 설계 끝(LevelPackage 7장 개정 5 — a28b671ec, LP-D17–D25), 구현 TNR13a부터(TN2e는 TNR13a 뒤). 표 `LevelAsset::componentData`(`LevelComponentData{entity, subPath, type, data, codec, rawBytes, hash}` — 키는 레벨 값 entityGuid와 Actor 아래 이름 경로), 에디터 용도 `NativeEditDataPurpose::LevelSave`, 쿠킹 `LevelComponentDataCooker`(`WriteLevelKey`·`WriteComponentKey`·`CookComponent` — `LevelCookProcessor::AddComponentDataCooker(TypeId, cooker)`, base 사슬로 찾음), 런타임 타입 hook `ReadCookedLevelData(CookedLevelDataReader&)`(쿠커를 건 형에 없으면 쿠킹 `Unsupported`) |
| 편집 World subsystem(TNR14) | TN6 | 끝(Strata WS1 624924c9f) |
| 편집 동반 필드(TNR17) | — | 끝, 지형은 쓰지 않음(개정 36 — UE 5.8은 명시 토글이라 동반 필드가 없다) — Strata EF1(09d7d4f55, engine-runtime 병합 918730652): 형의 `CollectEditCompanions(EditCompanions& out) const`(`Object/EditChange.h`)가 `out.Add(fieldId)`로 알리고 Transaction이 같은 첫 기록 규칙으로 기록한다(Strata 40.9절, ChangeNotification CN-D31). origin으로만 거르고 kind로는 거르지 않는다 |
| 구조 스냅샷·복제 부가 byte(TNR15) | TN2f | 지형 쪽에 필요한 것 끝 — Strata NP1(6b718f544): 형의 hook 짝 `WriteNativeEditData`·`ReadNativeEditData`(`<Object/NativeEditData.h>`, 에디터 데이터 빌드, 판 번호는 형 byte 안, 읽기 실패는 빈 상태와 `CorruptData`), 삭제 undo 스냅샷이 싣고 되읽음. NP2(95f9bf947): 용도 `NativeEditDataPurpose`(Undo·Tryout·Duplicate), Tryout World 복제가 본문에 실리는 노드의 byte를 싣고 편입 전에 읽음. 복제·복사·붙이기(NP3)는 Strata 복제 명령 단계가 같은 hook을 부른다(아직 그 명령이 없다) |
| 텍스처 스트리밍 시스템 | 지형 mip 스트리밍(TNR3) | 설계만, 착수 전([텍스처 스트리밍](../TextureStreaming.ko.md) `:15`) — 그 전까지 mip 전체 상주 |
| Polyte·RVT·render target·Sparks 스크립트 brush | TN15 | 각 문서 |

### 10.3 요청

| 번호 | 받는 곳 | 내용 | 쓰는 단계 |
| --- | --- | --- | --- |
| TNR1 | 렌더 세션(Renderer·RendererShaders·RenderData·WorldIntegration) | World interface `RenderTerrainScene`(광원 `RenderLightScene`과 같은 방식)과 `RenderSceneSubsystem` 구현(삽입 텍스처 올리기·packet), 인스턴스 종류 `Terrain`과 처리기, `RenderData`의 `TerrainRenderDesc`(LOD 그룹 키·component LOD bias 포함), 정점 입력 타입 `TerrainVertexInput`(`UByte4`), LOD 그룹별 view LOD 버퍼(3.2절) | TN4 |
| TNR2 | 렌더 세션(RenderLane·RenderBlob) | 텍스처 부분 갱신(사각형·mip 하나 — 지금 `RenderLane.h:350` `UpdateTexture`는 mip 전체) — 편집 중 heightmap·weightmap 올리기 | TN4 |
| TNR3 | 텍스처 스트리밍(렌더 세션) | 에셋이 아닌 삽입 텍스처(레벨 패키지 bulk)의 mip 스트리밍 기록, 그룹 둘(heightmap·weightmap — 지금 3.1절은 "Terrain" 하나), 상주 mip → component LOD bias | 텍스처 스트리밍 도입 때 |
| TNR4 | 머티리얼 | 사용 표지 "지형"(UE `bIsUsedWithLandscape` — `TerrainVertexInput` 셰이더 조건, TN4 선행), 정적 파라미터 종류 "지형 layer weight"(UE `FStaticTerrainLayerWeightParameter` — Rocks 9.3절 표에 없음, TN5 선행) | TN4·TN5 |
| TNR5 | 렌더 세션 | 지형 처리기의 편집 표시 상태(붓 감쇠 색·선택 mask·구멍 칸·보기 모드 — 3.9절). 선·원·상자는 기존 simple element 묶음(RS13) | TN6 |
| TNR6 | EditorMetadata·Inspector | meta `TerrainInherited`(읽기 전용 표시)·`TerrainOverridable`(override 표지) | TN2 |
| TNR7 | Navigation | 수집 원소에 heightfield(칸 → 삼각형, 구멍 칸 빼기 — 4.5절), 수집 방식(Default·Instant·Lazy) | TN13 |
| TNR8 | 물리(PhysicsModule·PhysicsJoltAdapter) | PA07 heightfield 형상, Jolt 칸 구멍 patch(재질 번호 255 — CastRay·CastShape·CollideShape·삼각형 열거 모두), 단순·복잡 형상 두 개를 질의 표지(`simpleQuery`·`complexQuery`)로 거르기(4.2절) | TN3 |
| TNR9 | (지움 — 개정 1) | 요청하던 "사용자 변경 기록 단계"는 기존 `StructuralStep`(EditorBackend)으로 충족한다(5.7절). 번호는 다시 쓰지 않는다 | — |
| TNR10 | 렌더 세션 | 고정 LOD 오프스크린 그리기로 머티리얼 `Terrain.GrassOutput` 값 읽기(6.6절) | TN11 |
| TNR11 | Strata | 편집 모드 틀(7.3절) — Strata 새 장, 모드 콤보·Modes 패널·입력 먼저 받기·ray·편집 명령 가로채기 | TN6 |
| TNR12 | 입력·UI 툴킷 | 펜 압력(뒤로 미룸 — 없으면 1) | TN7 뒤 |
| TNR13 | 레벨 패키지(LevelAssets·AssetRuntime) | 레벨 안 Actor·component가 쓰는 bulk를 두는 자리: `LevelAsset` 옆 표(entity·component 경로 → `BulkDataRef` — `navigationData`와 같은 방식, 레벨 패키지가 (가)로 정함). 에디터 저장 staging·열기, 쿠킹 sidecar 배치, component 단위 증분 쿠킹 hook(이웃 가장자리 해시 키 — 9.3절). 접수: 2026-12-15 레벨 패키지 담당 세션 회신(SP-AS5 나머지·Prefab 요청 뒤 착수, 착수 때 LevelPackage 문서에 먼저 적음) | TN2e·TN12 |
| TNR14 | Strata·World(편집 World 만들기) | 편집 World(`WorldKind::Editor`)도 모듈 World subsystem catalog의 subsystem을 만든다(지금 `EditorLevelSession.cpp:75–81`은 `WorldDesc::subsystems`를 넣지 않고, catalog를 모으는 곳은 `GameInstance.cpp` `BuildSubsystemLists`뿐이다). 제공하는 쪽이 World 종류를 고를 수 있게(편집 World에만·게임 World에만) | TN6 전(TN2 시험은 subsystem을 넣어 만든 World로 돈다) |
| TNR15 | ObjectSerialization·Strata(구조 스냅샷·복제·Tryout) | 리플렉션 밖 native 데이터를 가진 component가 구조 스냅샷(삭제 undo — Strata 17.2절 STD17·17.11절)·복제·복사·붙이기·Tryout World 복제 때 부가 byte를 직접 쓰고 읽는 hook. 지형은 `TerrainComponentEditData`(2.3절 형식)를 담는다 | TN2f |
| TNR17 | ObjectRuntime(ChangeNotification `EditObjects`)·Strata(`TransactionHistory`) | 편집 동반 필드: 타입 hook(에디터 데이터 빌드만)이 편집 항목마다 자기 `AfterEdit`가 함께 쓰는 다른 최상위 필드를 편집 전에 알린다(예: 덮어쓰기 가능 필드 → `overriddenSharedProperties`). `EditObjects`·`EditField`·`InteractiveEdit::Begin`이 관찰자 `OnBeforeEdit` 전에 객체마다 모아 `EditBatch`에 싣고, Transaction 기록이 편집 항목과 같은 첫 기록 규칙으로 함께 기록한다. undo는 그 필드도 되쓰고 `AfterUndo`의 `fields`에 넣는다. UE는 `Modify`가 객체 전체를 기록해 같은 결과다 | TN2b2b |
| TNR19 | ObjectRuntime(ChangeNotification `CanEdit`)·Strata | 끝 — Strata EQ1(b91cb5e60·병합 0fb23cf24, Strata 40.11절 개정 16·ChangeNotification 개정 22). 편집 가능 판정의 출처: `EditQuery`에 편집 출처(`EditOrigin`)를 싣는다 — `EditObjects`·`EditField`·`InteractiveEdit::Begin`은 요청의 origin, `CanEditTargets`(Inspector 행 잠금 질문)는 `User`. 지금은 `Propagation` 편집도 `CanEdit`에 막혀, UE `CanEditChange`처럼 사용자 편집만 잠그는 형(region 상속 필드 — UE `CopyProperty`는 `CanEditChange`를 거치지 않는다)이 전파를 막게 된다 | TN2b2b2 |
| TNR16 | AssetCommandlets | 끝 — `asset-new --asset-id=<AssetId>`(72290686a·리뷰 eebd76f94, AssetSystem 7.1절 27번 A2l 개정 31). 패키지 형식 판을 올린 뒤 옛 파일을 지우고(`asset-delete /Engine/Terrain/HoleLayer --force`) 같은 명령에 `--asset-id=`(소문자 AssetId 글자)를 붙여 구멍 layer를 같은 id로 다시 만든다(경로 점유가 먼저 `DuplicatePath`, 그다음 id 점유 `DuplicateAssetId`) | 패키지 형식 판을 올릴 때(TN2a는 막지 않음) |
| TNR20 | Strata(`StructuralEdits`) | 끝 — Strata SO1(ee0a994d4, 40.13절 개정 23). 접수 때: Strata SO1(40장 개정 19, ea6d9dc1b — SN1b 다음, RM1 앞). Actor·Component가 아닌 하위 객체를 기록하며 만들고 지우는 진입점 `NewSubobjectRecorded(history, world, outer, type, name)`·`DestroySubobjectsRecorded(history, world, objects)`(undo·redo는 같은 handle·이름·Outer로 되살림, NP1 부가 byte, 같은 Transaction 값 기록 고정은 17.11절 규칙). 레벨 저장이 Actor 아래 Inner를 모두 모으므로 `editLayers`에서 떼어 기록 고정으로만 사는 layer가 저장되지 않게 한다(5.5절 TN2d2 세부 "layer 객체 수명") | TN2d2a3 |

요청은 받는 곳 문서에 먼저 적고(스펙 먼저), 렌더 세션 요청은 렌더 세션에 알린다. 렌더 쪽 급하지 않은 요청은 TN4 직전에 한 번에 보낸다.

### 10.4 다른 문서 개정

| 문서 | 개정 | 시점 |
| --- | --- | --- |
| [컴포넌트 카탈로그](../ComponentCatalog/README.ko.md) 8장 | 지형 컴포넌트 Rocks 이름 `Terrain*`(폐기 표 포함), CR35 문서 링크 | 개정 0·1(카탈로그 개정 15) |
| [엔진 셰이더](../EngineShaders/README.ko.md) 05장 | 컴포넌트 이름 `Terrain*`, A34 지형 정점 입력 범위를 이 문서 3장으로 | 개정 1(엔진 셰이더 개정 12) |
| [엔진 구현 계획](../EngineImplementationPlan.ko.md) 21절 | 21.1절 terrain 항목에 이 문서 링크 | 개정 0 |
| [머티리얼](../MaterialSystem/README.ko.md) 19장 노드 표(`NodeTableRendering.ko.md:218–229` — "Landscape 모듈")·README | `Landscape.*` → `Terrain.*`, 등록 모듈 `TerrainMaterial`. 19.5절 이름 규칙("플러그인 노드는 그 모듈 이름을 접두로")에 "기능 런타임 모듈 이름을 접두로 쓸 수 있다(`Terrain.*` — 등록은 `TerrainMaterial`)"를 더한다. 코드(`MaterialSchema/MaterialNodeCatalog.json` 8개 항목의 `"category": "Landscape"`와 id·`Private/MaterialUnrealClassTable.cpp:123–130`)와 함께 바꾼다. 9장 9.3절 표에 정적 파라미터 종류(TNR4) | TN4(사용 표지)·TN5 |
| [텍스처 스트리밍](../TextureStreaming.ko.md) 3.1절 | 지형 그룹 둘(heightmap·weightmap)·삽입 텍스처(TNR3) | 텍스처 스트리밍 착수 때 |
| [레벨 패키지](../LevelPackage/README.ko.md) | 레벨 안 component별 bulk·쿠킹 sidecar·component 증분 쿠킹(TNR13) | TN2e 전(담당 세션이 적음) |
| [렌더러](../Renderer/README.ko.md) 4.2절·WorldIntegration | 인스턴스 종류 `Terrain`, World interface `RenderTerrainScene`(TNR1), 텍스처 부분 갱신(TNR2), 편집 표시 상태(TNR5), grass 출력 읽기(TNR10) | TN4 직전 |
| [Plume](../Plume/README.ko.md) 9장 | `LandscapePort` → `TerrainPort`(Plume 세션에 요청) | Plume 세션 |
| [물리 Jolt 어댑터](../PhysicsJoltAdapter.ko.md) | heightfield 칸 구멍 patch·질의 표지 거르기(TNR8) | TN3 |
| [내비게이션](../Navigation/README.ko.md) 2.4절 | heightfield 원소·수집 방식(TNR7) | TN13 |
| [Strata](../RocksStrata/README.ko.md) 20장·새 장 | 모드 콤보·편집 모드 틀(TNR11) | TN6 |
| [Strata](../RocksStrata/README.ko.md)·[레벨 패키지](../LevelPackage/README.ko.md) 6장 World | 편집 World의 모듈 subsystem(TNR14) | TN6 전 |
| [Strata](../RocksStrata/README.ko.md) 17장·ObjectSerialization | 구조 스냅샷·복제·Tryout의 native 부가 byte(TNR15) | NP1·NP2 끝, NP3은 Strata 복제 명령 때 |
| [에셋 시스템](../AssetSystem/README.ko.md) 13절 | `asset-new --asset-id`(TNR16) | 패키지 형식 판을 올릴 때 |
| [변경 통지](../ChangeNotification.ko.md) CN-D19·[Strata](../RocksStrata/README.ko.md) 15장 | 편집 동반 필드(TNR17 — 끝, 지형은 쓰지 않음)·편집 가능 판정의 출처(TNR19 — 끝) | 끝 |
