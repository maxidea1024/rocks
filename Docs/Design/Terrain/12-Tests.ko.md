# 지형 — 12. 시험

[목차](README.ko.md)

## 12. 시험

규칙: 사람 손 없는 결정적 시험(시간·경쟁 운 의존 없음 — dt는 시험이 준다), 바뀐 시험만 돌린다, 정상·오류 경로를 모두 본다. 시험 모듈은 `TerrainTests`(Runtime 핵심·World), `TerrainToolsTests`(병합·도구 계산·가져오기·쿠킹), Strata 쪽은 EditorTests와 셸 self-test다.

### 12.1 런타임 시험

| 묶음 | 내용 |
| --- | --- |
| 크기 | `TerrainSizing` 허용 값 전부·경계 밖(`InvalidArgument`), 2.8절 예의 수 |
| 좌표 | quad ↔ local ↔ World, region transform 계산·어긋남 고침 로그 |
| 높이 부호 | 16 bit ↔ cm((h − 32768)/128 × scale Z) 왕복, 끝 값 0·65535, 기본 법선 texel 127·127 |
| 병합 높이 | 4방식(Additive·LegacyAlphaBlend 올림/내림·AlphaBlend 14 bit alpha(상위)·2 bit 마커(하위)) × layer 수 1–4, 숨김·alpha 0·잠금, **layer마다 양자화**(더하기·빼기가 섞인 layer 묶음에서 마지막 한 번 반올림과 결과가 다름을 확인) |
| 병합 weight | Additive·Subtractive·Passthrough·AlphaBlend, layer마다 16 bit 양자화, layer 사이 FinalWeightBlending(합 0 처리)·PremultipliedAlphaBlending, non-weight-blended layer, 최종 8 bit |
| 법선·mip | 6 삼각형 평균(평지·기울기·가장자리·`neighborEdges` 사용), mip 2×2 평균과 가장자리 규칙(높이·법선·weight, subsection 1·2), 높이 mip을 UE float 경로(`UnpackHeight`·`round`)와 대조해 차이 1 이하·평균이 정확히 .5인 texel에서만, `mipToMipMaxDeltas`·`cachedLocalBox`(평지 ±1) UE 식 대조 |
| 렌더 배치 | heightmap 공유 테이블 값(component 크기별 K, 마지막 열·행 크기, `heightmapScaleBias`, 빈 자리 0, 열·행이 K의 배수, 배치에서 텍스처 조립까지 잇기 — y 오프셋 포함), texel 배치(경계 texel 중복·byte 순서), weightmap channel 배치(UE 가져오기 규칙 — 4개 이상·남은 수 공유·거리 같음·전부 0 layer 빠짐·입력 순서와 다른 행 우선 순회·UE 가져오기 코드를 옮긴 참조와 무작위 묶음 대조), weightmap 텍스처(channel byte 자리·빈 channel 0·주인이 여럿인 텍스처의 mip이 channel마다 따로 구한 값과 같음) |
| 합성 읽기 | `ReadCombinedHeights`가 고른 layer와 아래 layer의 병합과 같다, 차이 쓰기 뒤 병합 결과가 도구 계산 결과와 같다 |
| 편집 데이터 | `TerrainEditData` 읽기·쓰기 왕복(높이·height alpha·weight, component 경계·모서리를 걸친 사각형, 음수 `sectionBase`, 겹친 정점 모두 같은 값), 건너뛴 정점 수(빈 칸·모서리만 가진 이웃), 무작위 묶음·사각형의 `ComponentsInRect`·읽기를 무차별 참조와 비교(칸마다 찾기·전체 보기 두 경로), 병합 결과 읽기, 합성 읽기(실제 height alpha 평면 — spline layer가 값을 바꿈), sink 기록 값·첫·둘째 기록 실패 시 바뀐 것 없음, 잠긴·도구 불가 layer·Additive layer height alpha 거부, 일부 component에만 있는 height alpha 평면, weight 평면 만들기(0만 쓰는 component는 안 만듦)·전부 0이면 빼기·alpha 평면이 있으면 남기기, `RemoveUnusedPaintLayers`, 입력 오류(null `layerInfo` 읽기, int32 전체 사각형). 할당 실패 롤백은 Terrain allocator에 실패 주입이 없어 시험하지 않는다 |
| 겹침 정점 | component 경계 정점 값 일치 검사가 어긋남을 잡는다(평면마다 Error 로그·행 우선으로 작은 `sectionBase` 값으로 맞춤·없는 평면 만들기·다음 저장에 반영). 무작위 묶음(음수 칸, L·T·TL·TR만 있는 모서리)의 모든 평면(weight alpha 포함)을 정점마다 무차별 참조와 비교하고, 평면 만들기 조건과 맞춘 수를 확인한다 |
| 질의 | `GetHeightAtLocation`(칸 안·대각선 위·구멍 칸·지형 밖·회전한 지형), 법선, 에디터 weight, `RayCast`(스치는 ray·평행 ray·구멍 통과·여러 component). TN1f `TerrainHeightQuery`: 정점 높이·삼각형 보간(Chaos 식 참조 구현과 비교, 대각선 양쪽·칸 경계·끝 선)·법선(scale 포함)·`RayCast`를 모든 칸·삼각형을 보는 무차별 참조와 무작위 비교(구멍·빈 칸·음수 칸·수직·수평·스치는 ray), `RefreshBounds` 뒤 새 높이 맞춤, 입력 오류 |
| 에셋·설정 | `TerrainLayerInfo` 저장·읽기 왕복(필드 전부, 에디터·쿠킹 — 쿠킹은 에디터 전용 필드 없음)·`Validate` 경계(필드마다 경계 안·밖·NaN)·`MakePaintLayerBlend`(blendGroup은 Premultiplied일 때만, 구멍 마커)·사용 표시 색(BLAKE3 앞 세 byte를 고정 기대 byte와 대조)·새 layer info 기본(기본 원본 없음·사본), `TerrainSettings` 기본값·범위 UE 대조·`Validate` 경계·설정 문맥 등록(Engine branch Terrain 섹션, 범위 밖 층 거부), 구멍 layer 고정 id 상수와 저장소 에셋 대조(대표 에셋 형·이름 `Hole`), edit layer 능력 질의·alpha 범위·기본 이름·높이 섞기 방식 UE 값, `Validate` 경계, `MakeTerrainEditLayerState` 변환(guid null 거부, 실패 때 out 모든 칸 그대로) |
| Actor·component | 클래스 계층·필드 기본값 UE 생성자 대조(proxy·root Mobility·component 생성 기본), component 등록 순서(지연 spawn·즉시)와 root 붙이기, 등록 거부(주인이 아님 — 즉시·지연 spawn, 크기 다름·크기 셋 잘못·다른 부모 — 거부된 component는 파괴 대기·목록에서 빠짐), 상대 transform 맞춤(위치·회전만·scale만·Z만 각각 Warning, −항등 회전은 그대로), 주인 렌더 값 15개 → component(모두 PrimitiveComponent 기본과 다른 값으로 — 등록 때·편집 뒤·Interactive 취소 뒤·undo 뒤, region 편집은 region component만, 넣을 수 없는 값은 push 오류·편집 뒤 Error 로그·등록은 계속), 저장 왕복(이름 키 지도·이름 목록·soft 참조·상자·배열·component 자리·크기·Z 넓힘·에디터 전용 필드), 편집 소스 수명(`TerrainAllocatorStats`가 component 회수 뒤 처음 값) — `TerrainActorTests.cpp`(TN2b1) |
| 공유 속성 | 테이블 = `TerrainProxy` 자기 필드 − {`sectionBase`, `sceneRoot`}(base 필드 제외)·상속/덮어쓰기 가능 구분·이름 찾기, 복사(주인 공유 속성 29개 모두 기본과 다르게 두고 필드마다 손으로 이은 대조 — 덮어쓰지 않은 region은 모두 같음, 덮어쓴 region은 마커 넷만 다름·상속 필드 마커는 무시·대소문자만 다른 마커도 마커, 편집 한 번 origin `Propagation`·항목은 테이블 전체, 쓰인 region component 렌더 값, 두 번째 복사는 모두 빠짐·발행 없음, 덮어쓴 필드를 주인에서 바꾸면 그 값을 받는 region만, 상속 필드를 바꾸면 마커 있는 region도, 넣을 수 없는 렌더 값은 region마다 Error 하나), 복사 undo(되쓴 값과 component 렌더 값), 잘못된 형은 조회 오류이고 아무것도 쓰지 않음·빈 목록도 주인 형 확인, region transform 맞춤(에디터 데이터 빌드 — 회전·scale·주인 `sectionBase` 독립 계산 대조, 두 번째는 거짓·로그 없음, 위치만·회전만·scale만 어긋난 경우, 주인을 옮기면 다시 맞춤, Info 수, region root가 주인 root에 붙음·주인 root가 region root에 붙음은 `InvalidArgument`·Error, 형 다름) — `TerrainSharedPropertiesTests.cpp`(TN2b2a) |
| 편집 잠금 | TN2b2b2: region 상속 필드는 `User`·`Tool` `EditField` 거부(`Unsupported`)·`Propagation` 통과, 마커 없는 덮어쓰기 가능 필드 거부·토글로 붙인 뒤 허용·떼면 다시 거부, 공유 속성 밖 필드(`terrain`) 허용, `CanEditTargets` 기본 `User`로 거부 색인·`InteractiveEdit::Begin` 거부, 대소문자만 다른 마커, 주인 `Terrain`은 잠기지 않음, World 밖 region은 상속 필드만 허용·마커 있으면 허용, 이름 pool 없는 World(마커 없으면 로그 없이·있으면 Error), 복사·undo는 잠금과 관계없음, 테이블 항목마다 필드 id → 항목 왕복(모든 빌드)·공유 속성 밖 id는 없음 — `TerrainRegionEditLockTests.cpp`. 마커 없는 region 떼기는 값 필드 하나 `Propagation` 편집, 마커 있는 region(요청 가운데)과 섞이면 편집 둘(batch마다 origin·객체·항목 수)·outcome 합 — `TerrainSharedPropertyOverrideTests.cpp`(TN2b2b2) |
| 등록·질의 | `TerrainWorldSubsystem` 등록 순서와 관계없는 같은 결과(region 먼저·주인 나중 — 테이블·복사·맞춤), 주인 없는 region, GUID null은 등록 안 함, 크기 다른 proxy 거부(Error), 주인 둘(Warning·첫 주인 유지·component는 테이블에), region `sectionBase` 정렬, 같은 칸 component 거부와 Error 로그·배수 아닌 `sectionBase` 거부, 칸 범위(빼면 다시 구함), 나중에 더한 component·따로 파괴한 component, 해제 뒤 비움(info 지움), 편집 World와 게임 World(게임은 복사·맞춤 없음), 복사가 쓰면 Warning, subsystem 없는 World는 조용함, LOD 그룹 테이블(주인 편집·undo로 바뀜), World hook 짝(편집 World에서도·등록 고리 뒤·PreAwake 전·해제는 OnDestroy 뒤 component 해제 전·등록 안에서 파괴되면 둘 다 없음·hook 안 파괴·나중 component에는 없음 — `WorldTests`), 칠 layer 사용 테이블(주인 `targetLayers` 순서·구멍 자리 채움·`targetLayers` 편집·undo·주인 해제 때 비움·region만 있으면 빈 테이블), 병합 예약 테이블(OR 합치기·전체 예약·행 우선 꺼내기와 비우기·없는 지형·칸 테이블에 없는 component `NotFound`·종류 0 `InvalidArgument`·component 해제·World 밖 파괴 정리·info 지움), World 질의(frame — 주인·주인 없으면 첫 region·`sectionBase` 되돌림, 로컬·world 높이·법선·ray가 `TerrainHeightQuery` 직접 결과와 같음 — 회전·scale 포함, 구멍 칸 170 경계, 편집 소스 없는 component 빠짐 Warning, 칸 테이블·편집 소스 바뀜 뒤 다시 만들기, `NotifyMergedDataChanged` 높이·구멍·오류·component `With` 안 알림·빠졌던 component 되돌림, 0 scale Warning, component `With` 안 질의, 주인 해제 뒤 칸 빠짐, 단위가 아닌 기울인 ray의 t, 칠 weight 보간·없는 layer 0·밖은 비움, 없는 지형은 비움), 공유 속성 상속 복사·덮어쓰기 유지, region transform 맞춤 로그 |
| World 병합 | TN2d1: `TerrainWorldEdit` 묶음(layer 순서·상태, 칸 키 자리, 주인 없음·편집 소스 없음·null layer는 오류와 로그, 사라진 component는 `PruneGone`이 Warning과 정리), `Process` 결과 = 같은 입력을 `TerrainMerge`로 직접 병합한 값(높이·법선·weight — 두 component 경계·이웃 한 줄 법선·처리 순서 무관), 예약 없음은 무동작, `full`과 component 예약 합치기, Heightmap만이면 weight·배치 그대로, 0인 칠 layer 빼기, 배치 필드는 칠 layer 집합이 바뀔 때만·같은 값은 쓰지 않음·Transaction 안이면 기록됨, bounds·LOD 오차 값, 질의 묶음이 새 값으로 답함, 섞기 값 소스 실패는 오류·로그·예약 되돌림 |
| 편집 소스 hook | TN2f: hook 직접 왕복(용도 Undo·Tryout·Duplicate 모두 같은 byte, 2.3절 형식과 같음, 용도마다 비운 뒤 읽기), `Validate`를 못 넘는 편집 소스 쓰기는 `InvalidArgument`·아무것도 붙이지 않음(블록 쓰기도), 등록된 component에 읽으면 질의가 새 값, 편집 소스 없음 → 0 byte → 읽기가 있던 편집 소스를 비움, 손상·잘림·새 판 byte → 빈 상태와 `CorruptData`·`Unsupported`, `HasNativeEditData` 참, `AppendNativeEditData`·`ApplyNativeEditData` 왕복(편집 소스 없는 다른 component로 — byte 일치), Tryout 복제(`EncodeLevelForTryout`·`AdoptTryoutLevel` — 노드 하나, 편집 소스 byte 일치, Tryout World 높이 질의 값이 편집 World·평면 식과 같음, 로그 없음) |
| 저장 | 저장·불러오기 byte 일치(레벨 테이블 `componentData` 행 — TNR13), 빠진 bulk·잘린 bulk·손상 byte는 hook 반환 `CorruptData`와 열기 성공·`failedComponentData`·패키지 읽기 전용(LP3d — 열기 실패가 아니다), 형 바뀐 행 읽기 전용, 편집 데이터 형식 판 번호 |
| 충돌 | 칸 재질(UE `AddUnique` 순서 — 복잡 다음 단순, 구멍 → 255, layer 재질·기본·엔진 기본 사슬), 우세 layer(최소 weight 문턱, 구멍 layer > 170이면 다른 layer보다 weight가 낮아도 이김, 같은 weight는 앞 layer, 칸 값 = 왼쪽 위 정점), mip 높이·크기가 UE 식과 같음(subsection 공유 경계), 단순·복잡 mip과 질의 마커(같은 mip이면 형상 하나·다르면 둘), ray·sweep·overlap이 구멍을 지난다, 병합·undo 뒤 형상 갱신, 높이·재질 질의, 캐릭터가 지형 위를 걷고 구멍으로 떨어지는 World 시험(TN3 세부 단계 — 4.6절) |
| 렌더 기술 | LOD 식(3.1절 2·3)의 테이블 값, 강제 우선순위(충돌 보기 > view > render system > component), 이웃 LOD max, LOD 그룹 두 지형의 경계 LOD 일치, 조합 머티리얼 키 정렬 |
| grass | 같은 seed·component → 같은 인스턴스, 밀도 0·1, `max_instances_per_component`를 넘으면 component 분할 수(clamp(ceil(N / √Max), 1, 16))와 하위 component별 수, Halton 시작 번호 이어짐, 격자, weight 감쇠 최대 크기 |
| 내비 | heightfield 원소 → 삼각형 수·구멍 빼기, navmesh가 지형 높이를 따른다 |
| 편집 표시 | TN6a: 선택·영역 mask(`TerrainSelection_*`), 색인 번호(`Terrain_InfoRevisions`), component마다의 표시와 갱신(`TerrainWorldDisplay_*`), 엔진 머티리얼(`TerrainDisplayMaterials_*`), 보기 모드 CVar, 모든 장치의 쇼케이스 `terrain-display`. 볼 것은 7.8.6절 |
| 편집 표시 장면 | SandboxSource 쇼케이스 `terrain-display`(7.8.6절 TN6a5). 실행: `SandboxSource.exe --engine --window --window-size 1920x1080 --showcase terrain-display --editor-source=Programs/Sandbox/TestContentTerrain --capture <png> --frames <상한> --ignore-input`(장치마다 `--graphics=`). 종료 코드 0이 통과이고, 화면마다 그 이름을 붙인 PNG가 남는다. 먼저 `import_terrain.sh`로 콘텐츠를 가져온다(12.1.1절). `--capture` 없이 실행하면 창에서 `terrain.debug_view_mode`를 바꿔 가며 볼 수 있다. `--self-test`에는 들어 있지 않다 |
| 구멍 장면 | SandboxSource 쇼케이스 `terrain-holes`(14.7.4절 TN5f3). 실행: `SandboxSource.exe --engine --window --showcase terrain-holes --editor-source=Programs/Sandbox/TestContentTerrain --capture <png> --frames <상한> --ignore-input`. 종료 코드 0이 통과다. 먼저 `import_terrain.sh`로 콘텐츠를 가져온다(12.1.1절). `--self-test`에는 들어 있지 않다 |
| 산맥 장면 | SandboxSource 쇼케이스 `terrain-mountain`(14.7.5절 TN5g4). 실행: `SandboxSource.exe --engine --window --window-size 1920x1080 --showcase terrain-mountain --editor-source=Programs/Sandbox/TestContentTerrain --capture <png> --frames <상한> --ignore-input`. 종료 코드 0이 통과이고, 화면 셋과 weight 그림 셋이 남는다. 먼저 `import_terrain.sh`로 콘텐츠를 가져온다(12.1.1절). 산맥을 만드는 계산이 길어 Development 빌드로 돌린다. `--self-test`에는 들어 있지 않다 |
| CVar | `terrain.*` 이름이 등록 규칙을 지난다(컴파일 시 검사), 기본값이 UE와 같다 |

#### 12.1.1 지형 콘텐츠의 프로젝트

지형 장면의 콘텐츠는 `Programs/Sandbox/TestContentTerrain`에 있다. 다른 시험 콘텐츠(`TestContent`)와 나눈 까닭은 셰이더 형식이다.

- `TestContent`는 GLES 미리보기 형식(`GLES31_PC`)도 쿠킹한다(Renderer 31.10절). 이 형식은 셰이더 하나가 읽는 텍스처가 16개까지다.
- 렌더러가 스스로 쓰는 텍스처와 지형의 heightmap을 빼면 머티리얼에는 두 장쯤만 남는다. 텍스처가 셋인 지형 머티리얼도 17개가 되어 쿠킹 오류다.
- 넘친 형식을 조용히 빼지 않고 쿠킹 오류로 두는 규칙은 그대로다. 그래서 미리보기 형식을 쿠킹하지 않는 프로젝트를 따로 둔다. 지형 레벨은 제품이 쓰는 backend로만 쿠킹한다.

| 자리 | 내용 |
| --- | --- |
| `Config/` | 두 렌더 경로(Forward+, Deferred)를 쿠킹하고, 정적 메시마다 distance field를 만든다 |
| `Content/Meshes`, `Content/Materials/M_LitConstant` | `TestContent`와 id가 같은 사본. 쇼케이스가 바닥과 물체에 쓴다. 원본(`Sources/BasicShapes.rxbundle`, `Sources/Materials/M_LitConstant.rmaterial`)도 같은 사본이라, `TestContent`의 원본을 고치면 여기도 옮기고 다시 가져온다 |
| `Sources/` | 텍스처, 메시, 머티리얼의 소스와 `import_terrain.sh`, 화면을 견주는 스크립트 |

나머지 `Content/`는 저장소에 없다. `bash Programs/Sandbox/TestContentTerrain/Sources/Terrain/import_terrain.sh`가 소스에서 만들고, 레벨은 스크립트가 저장한다.

### 12.2 에디터 시험

| 묶음 | 내용 |
| --- | --- |
| 모드 | 등록·전환·Shift+숫자, 누르기 흐름(카메라 조작 중 무시·Ctrl 규칙 3값·잠긴 layer 이유 글), `,`·`.`, 단축키 |
| 도구 | 도구마다 정상·Invert·경계(붓이 지형 밖으로 걸침)·선택 영역 mask·음수 mask, Sculpt를 멈춘 채 누르고 있으면 계속 쌓인다, Paint는 멈추면 적용하지 않는다(기본), Sculpt·Paint 붓 크기가 따로다 |
| 붓 | 감쇠 4식 테이블 값, Alpha·Pattern(텍스처 channel·회전), Component |
| undo | 누르기 하나 = Transaction 하나, undo·redo 뒤 편집 소스 byte와 병합 결과 일치(배치 필드는 다시 쓰지 않음), `TerrainRectChangeStep`의 `BoxCount`·`SnapshotBytes`, 열린 Transaction 없이 쓰기·획 중 Transaction이 바뀐 쓰기 거부(`NotFound`), 없는 component 기록은 건너뛰고 Warning, edit layer 조작(5.5절 테이블 — TN2d2a·TN2d2b) 전부와 layer 항목 기록(멱등 되돌림), layer 속성 undo 뒤 병합 결과 일치(`AfterUndo` 예약), 예산을 넘는 조작의 Warning, 삭제 → undo 뒤 편집 소스 byte 일치(TN2d4 — hook은 TN2f), commandlet 경로는 기록하지 않는다 |
| 가져오기 | PNG 16·8 bit(`RasterCodec`), r16·r8·raw(+json), 타일 `<x>`·`<y>` 이름, alphamap Additive·Layered, 새 지형 크기 후보, 기존 지형 변환 Original·Expand·Resample·Subregion, 손상 파일 |
| 내보내기 | 왕복 byte 일치(가져오기 → 내보내기), `exportEditLayer` 참·거짓, 저장한 레벨을 명령줄로 넣고 꺼내기(TN7g5), region마다의 파일과 `flipYAxis`(TN12b4) — 나눠 읽은 값이 전체를 읽은 값과 같음(빈 칸 포함), 쌓이는 그림의 상한 |
| 화면 | 셸 self-test: 실제 UI 경로로 새 지형 → Sculpt 한 번 → Undo → 저장·다시 열기 같음(1.1절 1–4). edit layer 메뉴 항목이 UE와 같다(5.5절 TN2d2 세부 "메뉴(TN6) 목록"). snapshot은 push 전 직접 본다 |
| commandlet | `terrain-import`·`terrain-export`의 종료 코드 0·1·2 |

### 12.3 UE 식 대조

UE 코드를 실행하지 않는다. 대신 **UE 식을 그대로 옮긴 작은 참조 계산**(시험 안의 단순 구현 — 최적화 없음, 각 줄에 UE 줄 번호 주석)과 `TerrainMerge`·도구 결과를 같은 입력에서 비교한다. 대상:

- 높이·weight 병합 식(5.1절 — `PackHeight`·`PackWeight` layer마다 양자화, 최종 `PackWeightmapPS`), 법선·mip(5.1절).
- spline 래스터 α 식·segment 삼각형·uint16 잘라내기(6.1절 4). 점의 삼각형은 8.13.2절이다. spline 시험의 전체 목록은 8.12.8절과 8.13.9절.
- 붓 감쇠·세기 규칙(Sculpt dt·Paint gamma·dt 없음)·Sculpt(clay 포함)·Erase·Smooth·Flatten(Terrace 포함)·Noise·Paint target value·exclusive 칠(8장).
- 합성 읽기(`bCombinedLayersOperation` — 5.1절 10)로 Smooth·Flatten·Erosion·Hydro Erosion·Ramp가 쓰는 차이.
- LOD 식·강제 우선순위(3.1절)와 grass 인스턴스 수·component 분할 식(6.5절 3).
- 칠 쓰기(5.6절 — UE `FLandscapeEditDataInterface::SetAlphaData`): TN8에서 UE 줄 번호를 다시 대조하고 참조 계산에 옮긴다.

참조 계산이 UE와 어긋나면 그 자체가 결함이므로 리뷰어가 UE 원본과 줄 단위로 대조한다.

### 12.4 결정성·쿠킹

- 같은 입력 → 같은 병합 결과 byte(스레드 수 1·N).
- 같은 입력 → 같은 쿠킹 byte. 이웃을 고쳐 병합하면 가장자리 법선이 바뀐 component만 다시 쿠킹된다(9.3절). 물리 재질이나 layer info를 고치면 그것을 읽는 행만 다시 쿠킹된다(9.7.4절).
- 가장자리 일치: 이웃 둘의 쿠킹 결과에서 공유 가장자리 높이·법선·mip이 같다(9.3절). 같은 LOD 그룹의 두 지형 경계도 같다(9.3.1절 — `TerrainTools_Group*`, 에디터가 따라가는 것은 `TerrainEditorGroup_*`).
- 저장 압축: 쿠킹 heightmap bulk를 풀면 원본 texel과 같다(무손실 — TND17).
- 서버 대상 쿠킹에 렌더 데이터·grass가 없다.
- 저장한 레벨을 제품 경로로 쿠킹해 게임 World에 올린다(`TerrainTools_LevelCookLoadsInAGame`): 렌더 데이터가 있고, 물리 질의와 `CollisionHeightAtLocation`이 답한다. 서버 profile은 렌더 데이터 없이 질의에 답한다.
- `stripPhysicsWhenCookedServer`를 너겟이 있는 상태에서 껐다 켜면 서버의 충돌 행이 따라 바뀐다. 화면 있는 profile은 이 필드를 보지 않는다(`TerrainTools_LevelCookStripsServerCollision`).
- 쿠킹한 산맥 레벨을 에디터 데이터가 없는 Sandbox로 연 세 화면이 소스 쇼케이스의 화면과 같다(`check_cooked_level.sh`, 9.7.7절). 레벨에 태그가 없거나 경로가 틀리면 실행이 실패한다.

### 12.5 측정

- `TerrainMerge` 예산(5.3절)은 시험이 아니라 측정 도구가 잰다: 붓 적용 한 번(반경 2048 cm, 영향 component 최대 4개, 합성 읽기·layer마다 양자화 포함) ≤ 4 ms, 505² 정점 × layer 4 × 칠 layer 8 전체 ≤ 200 ms(Development 빌드, 측정 기계 기록). 넘으면 구간별 숫자와 함께 GPU 병합을 그 단계에서 더하는 결정(5.3절)을 이 문서에 적는다.
- weightmap 배치(2.4절 규칙 6) 시간: component 256² 묶음에서 (모두 layer 3개 / layer 1·3개 섞음 / 드문드문 놓인 component) 경우를 재어 이 문서에 적는다(TN1f `TerrainBench`).
- `TerrainBench`(`Programs/TerrainBench`, Development 빌드)가 재는 것. 경우마다 여러 번 돌려 중앙값과 구간별 숫자를 찍는다.
  - 붓 적용 한 번: 2 × 2 component(CSQ 63), edit layer 4개(표준 셋 + 맨 위 spline 하나 — LegacyAlphaBlend와 height alpha 평면), 칠 layer 8개(FinalWeightBlending 여섯·PremultipliedAlphaBlending 하나·구멍 하나, edit layer마다 평면 여덟). 네 component가 만나는 모서리 중심 41 × 41 정점 사각형에 맨 위 표준 layer로 쓴다(`TerrainEditData`). UE처럼 붓 종류마다 바뀐 쪽만 병합한다(5.3절). 조각 붓: 합성 읽기·layer 읽기 → 값 바꾸기 → 쓰기 → 걸친 component 넷의 높이 병합·법선(네 component 묶음 격자). 칠 붓: 칠 layer 하나 weight 읽기 → 값 바꾸기 → 쓰기 → 걸친 component 넷의 weight 병합(다른 칠 layer 맞춤은 TN8). 예산은 둘 다 4 ms.
  - 지형 전체 병합: 8 × 8 component(505² 정점), 같은 layer 구성의 높이 병합·법선(지형 전체 격자)·weight 병합. 예산 200 ms. 병합 결과 전체의 FNV-1a 값을 찍어 병합 구현을 바꿔도 결과가 같은지 비교한다.
  - weightmap 배치: 위 세 경우.
  - `RayCast`: 8 × 8 component 지형에 무작위 ray 한 번당 시간. 위에서 45도로 비스듬히(최고 높이 위에서 출발)와 기울기 2%로 거의 수평(시작점 지면 위 1 m에서 출발 — 지면을 따라 멀리 가다 맞는다), scale 100. 예산은 없고 붓 trace(7.4절)가 프레임마다 한 번이라 기록만 한다.
- **TN1f 측정 기록**(2026-12-15, Development 빌드, Intel Core i5-13600KF·메모리 64 GB·Windows 11, `TerrainBench` 기본값 — 붓 200회·병합 10회·배치 5회·ray 5 × 20000개의 중앙값):

  | 측정 | 구간(ms) | 합 | 예산 |
  | --- | --- | --- | --- |
  | 조각 붓 | 읽기·값 바꾸기 0.220, 쓰기 0.009, 높이 병합 0.292, 법선 1.051 | 1.622 ms | 4 ms |
  | 칠 붓 | 읽기·값 바꾸기 0.008, 쓰기 0.010, weight 병합 1.863 | 1.881 ms | 4 ms |
  | 지형 전체 병합 | 높이 4.592, 법선 16.809, weight 30.597 | 51.981 ms | 200 ms |
  | 배치: 모두 layer 3개 | component 65536개, 텍스처 65536장 | 47.768 ms | — |
  | 배치: layer 1·3개 바둑판 | component 65536개, 텍스처 32768장 | 43.774 ms | — |
  | 배치: 4칸마다 하나(1·3개 바둑판) | component 4096개, 텍스처 2048장 | 2.946 ms | — |
  | `RayCast` 45도 | ray 하나 1.961 µs(맞음 90.4%) | — | 기록만 |
  | `RayCast` 2% | ray 하나 2.577 µs(맞음 89.2%) | — | 기록만 |

  - 처음 잰 값은 붓 한 번(높이·weight 함께 병합) 8.7 ms, 지형 전체 158.9 ms(weight 132.0 ms)였다. 원인을 구간별로 재 보니 weight 병합이 정점마다 칠 layer·edit layer를 도는 구조(texel당 약 10 ns)였고, 기준 x86-64 빌드(SSE2)에서 `floorf`가 texel마다 2–3번 라이브러리 호출이었다. 두 가지를 고쳤다: 반올림 도우미(`RoundHalfToEven` — 2²³ 더했다 빼기, `UnormToByte` — 음 아닌 값의 정수 변환)를 floor 없이 같은 값으로(모든 float 2³²개에서 같음을 확인), weight 병합을 정점 256개 덩이·칠 layer 평면 단위로(alpha 평면 없는 흔한 경우의 안쪽 고리가 벡터화된다). 병합 결과 FNV 값은 바꾸기 전과 같다. 붓은 UE처럼 조각·칠로 나눴다(5.3절).
  - 배치는 component마다 칠 layer가 전부 0인지 보는 비용(정점 4096개 × layer 수)이 대부분이다. 편집 중 다시 계산(11.2절)은 바뀐 묶음 하나에만 한다.
- **쿠킹 텍스처의 저장 크기**(TND17, 2026-12-24). 산맥 지형 64 component(63×2, scale 400) mip 사슬 전체를 component마다 Zstd로 압축해 쟀다. 높이와 weight의 원본은 각각 5,591,040 byte다. 값은 원본에 대한 비율이다.

  | 전처리 | 높이, level 3 | 높이, level 9 | weight, level 3 | weight, level 9 |
  | --- | --- | --- | --- | --- |
  | 없음 | 86.5% | 86.1% | **19.5%** | 18.6% |
  | 평면으로 나눔 | 72.9% | 70.4% | 20.9% | 20.3% |
  | 평면 + 왼쪽 차이 | 56.4% | 56.2% | 22.2% | 21.8% |
  | 평면 + 왼쪽 + 위 − 왼쪽 위 차이 | **47.6%** | 47.8% | 24.8% | 24.5% |

  그래서 heightmap은 마지막 전처리, weightmap은 전처리 없음, 둘 다 level 3이다. level 9는 거의 줄지 않는다. 시험 지형 하나의 값이라 다른 지형에서는 비율이 다르다. 올리는 시간과 메모리는 TN12a6에서 더 적는다.
