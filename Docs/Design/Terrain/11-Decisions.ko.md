# 지형 — 11. 결정·UE와 다른 점

[목차](README.ko.md)

## 11. 결정·UE와 다른 점

### 11.1 결정

모두 권장안으로 확정했다(사용자 지시가 없으면 권장안 — 바꾸려면 이 테이블과 해당 장을 함께 고친다).

| 번호 | 결정 | 대안(버린 까닭) | 상태 |
| --- | --- | --- | --- |
| TND1 | **이름은 Terrain이다.** 모듈·타입·노드·CVar·문서 모두 `Terrain`, UE `Landscape`는 대응 테이블(1.4절)과 근거에만 | Landscape 그대로(사용자가 금지) | 확정(사용자 결정) |
| TND2 | **모듈 넷**: `Terrain`(Runtime — 데이터·질의·런타임 동작), `TerrainTools`(Developer — 병합·편집 데이터·edit layer 조작·도구 계산·가져오기·쿠킹), `TerrainMaterial`(Developer — 머티리얼 노드), `TerrainEditor`(Editor — 모드·화면·undo 단계·병합 처리 시점·열기와 저장 전 hook). 병합은 편집·쿠킹 코드라 `TerrainTools`에 둔다(게임에는 쿠킹 결과만 있다). 렌더 처리기·셰이더는 렌더 모듈 | 런타임 하나에 모두(UE처럼 — 도구·쿠킹 코드가 게임에 들어간다), 병합만 런타임에(Engine/Source/Runtime엔 핵심만 규칙 위반) | 확정(권장안, 개정 1 보강) |
| TND3 | **Actor 셋은 UE와 같다**: 추상 `TerrainProxy`, 주인 `Terrain`, 묶음 `TerrainRegion` | Actor 하나(큰 지형의 저장·스트리밍 단위가 없다) | 확정(권장안) |
| TND4 | **크기 규칙은 UE와 같다**(subsection quad·수·component 수) | 자유 크기(UE 데이터 교환·LOD 수가 어긋난다) | 확정(권장안) |
| TND5 | **region transform은 주인에서 계산한 값**(sectionBase 이동 × 주인)이고, 어긋나면 고친다 | region이 자기 transform을 가짐(어긋남이 생긴다) | 확정(권장안) |
| TND6 | **편집 소스는 정점 배열**이고 리플렉션 밖 메모리 객체(`TerrainComponentEditData`)로 편집하며 component별 bulk(TNR13)로 저장한다. GPU 텍스처 배치는 만들어 쓴다 | UE처럼 텍스처 객체(편집 소스가 렌더 배치·공유 텍스처 규칙에 묶인다), 리플렉션 필드 배열(중첩 배열·큰 필드 상자 — 리플렉션 RMC2304·undo 비용) | 확정(권장안, 개정 1 보강) |
| TND7 | **`Terrain` 모듈은 렌더 모듈을 모른다**: World interface `RenderTerrainScene`에 `RenderData`의 기술 값만 낸다. 텍스처 올리기·packet은 `WorldIntegration` 구현 몫 | 지형 모듈이 렌더 proxy를 가짐(렌더러 규칙 위반 — 가상 proxy 없음), 지형 모듈이 `RenderBase`로 직접 올림(게임 쪽 장면 송신 경로가 둘이 된다) | 확정(권장안, 개정 1 보강) |
| TND8 | **LOD는 렌더 lane에서 view·component마다 UE 식 그대로**(강제 우선순위 포함) | Game 스레드 계산(view가 늦게 정해진다) | 확정(권장안) |
| TND9 | **병합은 CPU로 시작**하고 예산(붓 적용 한 번 4 ms·전체 200 ms)을 넘으면 GPU 경로를 더한다. 적용마다 병합한다(UE와 같다) | 처음부터 GPU(UE 5.7+) — 시험·결정성·에디터 없는 도구가 어렵다 | 확정(권장안, 측정 gate) |
| TND10 | **undo는 사각형 차이 기록**: `TerrainEditor`의 `TerrainRectChangeStep`(기존 `StructuralStep` 구현)과 `TerrainEditData`의 변경 sink | 필드 값 상자(편집 소스가 리플렉션 밖이라 되돌릴 수 없고 큰 배열 전체 복사), 새 Transaction 단계 종류 요청(이미 `StructuralStep`이 있다) | 확정(권장안, 개정 1 보강) |
| TND11 | **칸 구멍은 Jolt patch**(재질 번호 255) | 표본 구멍(UE와 구멍 모양이 다르다), 구멍 칸 별도 형상(비싸다) | 확정(권장안) |
| TND12 | **편집 중 형상을 따로 두지 않고** 병합마다 쓰는 형상을 `ReplaceHeightfield`로 바꾼다(개정 78 정정 — 붓 trace는 TND14라 형상을 기다리지 않는다, 획 중 미루기는 TN7에서 재고 필요하면) | UE처럼 에디터 전용 형상 하나만 획 중 갱신(Visibility 전용 형상 하나를 더 유지) | 확정(권장안) |
| TND13 | **grass map은 GPU로 만든다**(UE와 같다 — TNR10) | CPU 머티리얼 평가(머티리얼 그래프 CPU 실행기가 없다) | 확정(권장안) |
| TND14 | **붓 trace는 편집 높이와 직접 교차**(`TerrainWorldSubsystem::RayCast`) | UE처럼 편집 전용 충돌 형상(편집 중 충돌 갱신을 기다린다·물리 의존) | 확정(권장안) |
| TND15 | **가장자리는 쿠킹이 맞추고 런타임 보정을 두지 않는다**(9.3절 — 같은 지형과 같은 LOD 그룹의 이웃) | UE 런타임 edge fixup(GPU 텍스처 고치기 — 복잡, 쿠커가 이웃을 읽고 저장이 무손실이면 필요 없다) | 확정(권장안, 개정 1 보강) |
| TND16 | **LOD 그룹(`lodGroupKey`)을 들인다**: 같은 키의 지형이 한 LOD 격자를 쓰고 쿠킹 가장자리 맞춤도 그룹 이웃까지 한다. 그룹 이웃은 component 크기·XY scale·회전이 같고 격자가 맞물려야 한다 | 들이지 않음(지형 사이 이음매를 풀 수 없다) | 확정(권장안, 개정 1) |
| TND17 | **쿠킹 heightmap 저장은 무손실 압축, GPU 텍스처는 무압축**: 레벨 패키지 bulk의 공용 codec으로 저장하고, 측정(12.5절)으로 heightmap만 delta 전처리를 하기로 했다 | 압축 없음(UE보다 쿠킹 크기가 크다), UE delta 형식을 바로 복제(효과를 재기 전 — 공용 codec만으로 충분할 수 있다) | 확정(권장안, 개정 1, 측정으로 닫음 — 개정 207) |
| TND18 | **쿠킹한 지형 텍스처는 압축 byte를 메모리에 쥐고 올릴 때 푼다**(9.7.2절) | 풀린 mip 사슬을 쥔다(지금의 에디터 방식 — 약 3배), 아무것도 쥐지 않고 디스크에서 다시 읽는다(UE — 텍스처 스트리밍이 생기면 그 길로 옮긴다, TNR3) | 확정(권장안, 개정 207) |
| TND19 | **쿠킹한 component는 자기 heightmap과 weightmap을 갖는다**(9.7.3절) | 에디터처럼 이웃과 나눠 쓴다(행 하나의 쿠킹이 이웃에 기대고, region이 따로 내려갈 때 주인을 정할 수 없다). 노는 weight channel이 많으면 레벨을 올릴 때 묶는다(TN12a6 측정) | 확정(권장안, 개정 207) |
| TND20 | **가장자리 법선은 병합이 맞추고 쿠커는 저장된 병합 결과를 쓴다**(9.3절) | 쿠커가 이웃을 읽어 다시 계산(에디터 화면과 쿠킹한 게임이 달라질 수 있고 같은 계산이 두 곳에 생긴다) | 확정(권장안, 개정 207 — TND15의 방법을 바꿈) |
| TND21 | **내비게이션 수집 방식 속성을 두지 않는다**(4.5절) | UE `NavigationGeometryGatheringMode`(Default·Instant·Lazy)를 그대로 들인다(Rocks는 tile을 지을 때만 모으고 높이 표본을 공유하므로 고를 것이 없다) | 확정(권장안, 개정 217) |
| TND22 | **component를 region에 넣을지는 지형의 격자 크기가 정한다**(9.8.2절) | 레벨의 스트리밍 설정으로 정한다(UE — 설정을 껐다 켜면 새 component의 자리가 달라진다) | 확정(권장안, 개정 220) |
| TND23 | **격자를 바꿀 때 component를 새로 만들어 편집 소스를 옮긴다**(9.8.3절) | component를 다른 Actor로 옮기는 기능을 World와 Transaction에 더한다(쓰는 곳이 여기뿐이고 객체 참조·기록·저장 id의 규칙이 모두 새로 필요하다) | 확정(권장안, 개정 220) |
| TND24 | **로드되지 않은 region을 편집하는 기능은 에디터가 레벨의 일부만 열 때 만든다**(9.8.1절) | 지금 만든다(에디터가 레벨을 통째로 열어 쓰이지 않고 시험할 수 없다) | 확정(권장안, 개정 220) |
| TND25 | **셀이 쓰는 파생 에셋은 그 셀의 에셋 목록에 둔다**(9.8.4절) | 모두 주 레벨에 둔다(내려간 셀의 조합 머티리얼이 메모리에 남는다) | 확정(권장안, 개정 220) |
| TND26 | **grass map은 에디터가 만들어 저장하고 쿠커는 읽기만 한다**(6.8.2절). 낡았으면 쿠킹 Error | 쿠킹 때 GPU로 만들기(쿠킹 프로세스마다 장치와 World가 필요하다) | 확정(권장안) |
| TND27 | **런타임 grass map 생성을 두지 않는다**(6.8.2절) | UE `grass.GrassMap.UseRuntimeGeneration`(게임에서 지형을 고칠 때만 뜻이 있다) | 확정(권장안) |
| TND28 | **구멍 칸에는 grass를 놓지 않는다**(6.8.3절) | UE처럼 머티리얼이 weight를 빼게 두기(잊으면 구멍 위에 뜬다) | 확정(권장안) |
| TND29 | **grass map의 생성 키는 머티리얼이 무엇을 읽는지 가려내지 않는다**(6.8.2절). 법선과 모든 칠 layer가 든다 | 머티리얼이 읽는 입력만 넣기(가려내는 규칙이 틀리면 낡은 grass가 남는다. 아끼는 것은 component 하나를 다시 그리는 시간이다) | 확정(권장안) |
| TND30 | **만든 때의 자리는 키와 따로 저장하고 에디터만 견준다**(6.8.2절) | 키에 넣기(품은 레벨은 쿠킹할 때 자리가 옮겨져 늘 낡은 것이 된다), UE처럼 보지 않기(옮긴 지형에 옛 map이 남는다) | 확정(권장안) |
| TND31 | **grass를 쿠킹에서 빼는 속성을 두지 않는다**(6.8.2절). 그래픽 backend가 없는 대상에서는 늘 뺀다 | UE `bStripGrassWhenCookedServer`, `bStripGrassWhenCookedClient`(서버에는 읽는 곳이 없고, 화면이 있는 대상에서 빼는 것은 grass를 없애는 것과 같다) | 확정(권장안) |
| TND32 | **저장하지 않은 편집이 있는 머티리얼은 저장될 때까지 앞의 grass map을 둔다**(6.8.2절) | 편집 중인 그래프로 키 구하기(화면은 저장한 내용을 그리므로 옛 값이 새 키로 저장된다) | 확정(권장안) |
| TND33 | **편집 중인 grass 종류는 World가 에디터에 묻는다**(6.8.4절 `TerrainGrassTypeSource`) | 에셋 창이 고칠 때마다 World에 값을 밀어 넣기(닫거나 버린 값을 되돌리는 통지를 따로 해야 하고, 다시 만든 World는 앞의 값을 모른다) | 확정(권장안) |
| TND34 | **저장하지 않은 새 grass map도 낡은 것으로 세고, "Build Grass Maps"가 레벨을 dirty로 만든다**(6.8.2절) | map이 생길 때마다 dirty로 두기(레벨을 열기만 해도 수정됨이 된다), 세지 않기(머티리얼만 고친 레벨의 쿠킹이 까닭 없이 실패하는 것처럼 보인다) | 확정(권장안) |
| TND35 | **만든 spline 메시를 지형 Actor가 아니라 `TerrainSplineMeshesActor`에 두고 저장한다. undo에는 기록하지 않는다**(8.13.5절) | 지형과 region의 컴포넌트로 두기(UE — 지형 삭제의 되살리기와 다시 만들기가 겹친다), 저장하지 않고 열 때마다 만들기(쿠킹과 라이트맵이 읽을 것이 없다), 쿠킹 전에 따로 돌리는 builder(UE World Partition — 돌리지 않으면 옛 길이 나간다) | 확정(권장안) |
| TND36 | **패치를 CPU에서 정점마다 계산해 병합 입력으로 넣고, 패치 layer의 데이터는 저장하지 않는다**(15.2절) | GPU로 그려 다시 읽기(UE — 병합이 CPU라 왕복만 늘고 명령줄과 서버에서 돌지 않는다), 계산한 평면을 edit layer 항목으로 저장하기(패치를 옮길 때마다 낡은 사본이 남는다) | 확정(권장안) |
| TND37 | **component마다 적용한 패치의 상태를 저장하고, 지금의 패치와 다를 때만 병합한다**(15.7절) | 패치가 바뀔 때마다 지형 전체를 병합하기(UE — 큰 지형에서 느리고, 레벨을 열 때마다 다시 한다), 바뀐 영역만 기억하기(다른 레벨에서 바뀐 패치를 놓친다) | 확정(권장안) |
| TND38 | **텍스처 패치의 내부 데이터를 바뀌지 않는 묶음으로 컴포넌트가 쥐고, 필드에는 내용에서 만든 id만 둔다**(15.9절) | 값을 제자리에서 고치고 앞뒤 값을 따로 기록하기(배열 원소를 Inspector에서 지우거나 복제할 때 데이터가 어긋난다), 텍스처 하위 객체(UE — undo마다 텍스처 전체를 복사하고 렌더 자원까지 만든다) | 확정(권장안) |
| TND39 | **패치의 Inspector 칸과 선택 표시를 엔진 공용 기능을 넓혀 만든다**(15.11절): `SoftEntityId` 행의 객체 고르기, Guid 필드의 후보 목록, 아이콘 없는 컴포넌트의 선택 선 | 지형 배치 안에 전용 콤보와 그리기를 두기(같은 필드를 쓰는 다음 컴포넌트가 다시 만들어야 하고, 되돌리기와 여러 대상 규칙이 갈라진다) |

### 11.2 UE와 다른 점

| UE | Rocks | 까닭 |
| --- | --- | --- |
| 편집 데이터가 텍스처 객체(`UTexture2D` 하위 객체), heightmap 텍스처 공유(최대 512) | 정점 배열 소스 + 쿠킹 때 텍스처 배치(TND6) | 소스와 렌더 배치를 나눈다 |
| 렌더 proxy(`FLandscapeComponentSceneProxy`) | 인스턴스 종류 `Terrain`과 World interface(TND7) | Rocks 렌더러 규칙 |
| GPU edit layer 병합만(5.7+) | CPU 먼저(TND9) — 식·layer마다 양자화는 같다 | 시험·결정성 |
| 병합 셰이더가 16 bit 높이·weight를 unorm 두 byte에서 float로 다시 만든다(`(r·256 + g)·255` — float 오차는 h ≈ 65535에서 수 × 10⁻³) | 정수 값을 그대로 쓴다(5.3절 2·3, 높이 mip 평균도 — 2.4절 렌더 데이터 규칙 3) | 같은 입력에 늘 같은 결과. 병합은 반올림 경계에서 오차 폭 안의 값만 UE GPU와 1 다를 수 있다. 높이 mip 평균의 소수부는 0·.25·.5·.75뿐이라 Σh / n이 정확히 .5인 texel에서만 1 다를 수 있다(시험이 UE float 경로와 대조한다 — 12.1절) |
| heightmap 텍스처는 1×1까지 mip 사슬을 갖지만 병합은 subsection마다 1 texel인 mip까지만 쓴다(그 아래 mip은 0) | 텍스처 mip 수 = log2(S) + 1(2.4절 렌더 데이터 규칙 2) | 쓰지 않는 mip을 두지 않는다 |
| 편집 중 weightmap channel 재배치가 이력과 `WeightmapUsageMap` 순회 순서를 따른다(`ReallocateWeightmaps` — `L/Private/LandscapeEdit.cpp:7073`) | 묶음 전체를 UE 가져오기 규칙으로 다시 계산(2.4절 렌더 데이터 규칙 6) | 같은 병합 결과에 늘 같은 배치(쿠킹 결정성). 칠 layer 집합이 바뀌면 그 묶음의 weightmap을 다시 올린다 |
| 쓸 삼각형이 없는 정점의 법선이 `normalize(0)`의 NaN → byte 0·0 | (0, 0, 1) → byte 128·128(5.3절 4) | NaN을 데이터에 두지 않는다. 지형 한 변이 정점 하나이거나 둘레 표본이 모두 없는 정점에서만 생긴다 |
| 법선 위치가 병합 batch render target 안 좌표(batch 원점에 따라 float 값이 달라질 수 있다) | 지형 전체 정점 좌표(5.3절 4) | 이웃 component 경계 정점과 지역 편집·전체 쿠킹 결과가 bit까지 같다 |
| `FChange` 사용자 undo | `StructuralStep` 구현(TND10) | Transaction 구조가 다르다 |
| 합성 높이로 계산한 도구가 사각형 전체를 다시 쓴다(alpha가 1이 아닌 layer는 붓 밖 정점도 반올림으로 달라진다) | 높이가 바뀐 정점만 쓴다(8.9.2절) | 붓 밖의 값을 바꾸지 않는다 |
| clay 붓의 면 법선이 아래 줄 대신 같은 줄의 높이를 읽는다(Y쪽 기울기가 빠진다) | 아래 줄을 읽는다(8.9.2절) | UE의 실수로 본다 |
| Smooth의 detail 필터가 폭이나 높이가 한 정점인 사각형에서 평균까지 줄인다(지형 끝이 움푹 파인다) | 평균은 그대로 둔다(8.9.2절) | UE의 실수로 본다 |
| Flatten에서 목표 높이와 적용마다 읽기를 함께 켜면 읽은 높이가 목표를 덮는다 | 목표 높이를 쓴다(8.9.2절) | 켜 둔 목표 높이를 조용히 무시하지 않는다 |
| 음수 scale Z 지형에서 Sculpt가 듣지 않는다 | scale의 절댓값을 쓴다(8.9.2절) | 도구가 조용히 듣지 않는 까닭이 없다 |
| 붓 텍스처의 쌍선형 보간이 X와 Y의 소수부를 서로 바꿔 곱한다(`GetAlphaSample`) | 바르게 섞는다(8.9.4절) | UE의 실수로 본다 |
| 붓 텍스처를 읽지 못하면 기본 텍스처로 바꾼다 | 붓을 쓸 수 없고 까닭을 알린다(8.9.4절) | 고른 것과 다른 모양으로 조용히 칠하지 않는다 |
| Component 붓이 마지막 자리의 칸만 고친다 | 적용 사이에 지나간 칸을 모두 고친다(8.9.4절) | 빨리 끌어도 칸을 건너뛰지 않는다 |
| Alpha 붓이 ±180° 근처에서 먼 쪽으로 돈다 | 가까운 쪽으로 돈다(8.9.4절) | 끄는 방향이 조금 바뀌면 조금 돈다 |
| 침식이 높이를 `uint16`으로 더하고 빼서 0과 65535에서 한 바퀴 돈다 | 0과 65535에서 자른다(8.9.5절) | 골이 봉우리로 바뀌지 않는다 |
| Use Layer Hardness가 고른 edit layer의 weight만 본다 | Combined Layers Operation이 켜졌으면 병합한 weight를 본다(8.9.5절) | 칠을 다른 edit layer에 둬도 듣는다. 높이를 읽는 곳과도 같다 |
| Erosion에 Surface Thickness가 있다 | 두지 않는다(8.9.5절) | UE에서도 결과를 바꾸지 않는다 |
| Mask 도구가 누름마다 선택 영역 전체를 undo에 복사한다 | 건드린 칸의 앞 값만 갖는다(8.9.6절) | 결과는 같고 영역이 커도 누름마다 늘지 않는다 |
| 구멍을 낼 수 없는 자리에서 Visibility 누름이 아무 일도 하지 않는다 | 놓을 때 까닭을 창으로 알린다(8.9.6절) | 다른 도구가 막힌 때와 같다 |
| Ramp의 점이 sprite다 | 선으로 그린 공(8.9.5절) | 편집 표시에 sprite가 없다 |
| 편집 전용 충돌 형상으로 붓 trace | 편집 높이 직접 교차(TND14) | 같은 프레임 값 |
| 충돌 구멍 = Chaos 재질 255 | Jolt patch로 같은 뜻(TND11) | 물리 엔진 차이 |
| 런타임 edge fixup·스트리밍 mip 가장자리 patch | 병합이 맞춤(TND15, TND20) | 병합이 이웃 높이를 읽는다 |
| `bStripGrassWhenCookedServer`, `bStripGrassWhenCookedClient` | 없음(TND31) | 렌더가 없는 서버는 늘 뺀다 |
| 지형을 옮겨도 grass map을 다시 만들지 않는다 | 다시 만든다(TND30) | 머티리얼이 world 위치를 읽으면 옛 값이 남는다 |
| grass map의 생성 해시에 법선이 없다 | 든다(TND29) | 이웃을 고치면 가장자리의 기울기가 바뀐다 |
| 쿠킹 heightmap delta 저장 형식 | 예측 차이 + 공용 무손실 codec(TND17) | 실제 지형으로 재어 고른 전처리 |
| 패치 높이에 edit layer의 높이 alpha를 곱하고 섞기 alpha는 1이다(원 패치는 world 높이에 곱한다) | alpha로 앞 높이와 섞기만 한다(15.6절) | 0.5면 앞 높이와 패치 높이의 가운데다. world 0에서 떨어진 지형에서도 맞는다 |
| 패치가 바뀌면 지형 전체를 다시 병합한다 | 적용한 패치의 행이 달라진 component만(TND37) | 비용 |
| 같은 우선순위의 패치는 이름 해시 순서다 | Actor GUID에서 만든 키의 순서다(15.4절) | 이름과 레벨 이름을 바꿔도 결과가 같다 |
| 패치 layer를 지우면 패치의 layer GUID를 비운다 | 남긴다(15.8절) | undo가 다시 붙인다 |
| 패치 layer를 저절로 만들 때 자리를 창으로 묻는다 | 맨 위에 만든다(15.7절) | Transaction을 닫는 중에는 창을 열 수 없다 |
| 지형 proxy를 로드하면 겹친 패치 Actor도 로드한다 | 빠진 패치를 행에 남기고 쿠킹이 거절한다(15.7절) | 레벨이 저마다의 단위로 오르내린다 |
| Reinitialize Height가 컴포넌트의 scale.Z를 무시한다 | 나눠 담는다(15.9절) | 담은 뒤 땅이 그대로다 |
| 패치를 끄는 내내 지형이 따라온다 | 놓을 때 바뀐다. `updateEditLayersDuringInteractiveChanges`면 끄는 동안에도(15.7절) | 다른 edit layer 값과 같은 규칙 |
| Blueprint brush·Blueprint 사용자 도구 | Sparks 스크립트 brush·사용자 도구(TN15) | Blueprint 없음 |
| spline 메시의 단면 자리를 roll만큼 돌리는 곳에 radian을 도로 넘긴다(`GetRotated` — SP:3447) | 바르게 돌린다(8.13.4절) | UE의 실수로 본다. 가운데 맞춤이 기운 길에서도 맞는다 |
| spline을 끄는 내내 메시가 따라온다 | 놓을 때 바뀐다. 끄는 동안은 선이 따라온다(8.13.6절) | 만든 메시는 기록하지 않는 값이고, 기록 없는 구간은 편집 중에 열지 않는다 |
| "Update Spline Mesh Levels" 단추와 World Partition builder | 없다. 갱신이 늘 맞는 Actor에 둔다(8.13.6절) | 돌리지 않은 옛 결과가 남지 않는다 |
| 메시가 없는 segment에 편집용 메시를 놓는다 | 면을 직접 그리고 고른다(8.12.5절) | 숨긴 컴포넌트가 필요 없다 |
| 하위 레벨 proxy(MoveToLevel), spline Actor | 만들지 않음(TND24) | 지형을 나누는 길은 월드 스트리밍 하나다 |
| World Partition 레벨이면 늘 proxy에 넣고, 크기 상한과 Resize를 끈다 | 지형의 격자 크기로 정하고(TND22), 상한과 Resize를 그대로 둔다(9.8.1절, 9.8.3절) | 에디터가 레벨을 통째로 연다. 격자도 패널에서 바꾼다 |
| 나눠 내보내면 오른쪽과 아래쪽 끝의 한 줄이 빠지고, proxy가 있는 칸만 쓴다 | 끝의 줄까지 쓰고 빈 칸도 쓴다(9.8.6절) | 내보낸 파일을 다시 가져오면 같은 지형이다 |
| `landscape.*`·`grass.*`·`r.Landscape*`·`Landscape.*` CVar | `terrain.*`·`terrain.grass.*` snake_case(같은 기본값 — 3.8절·6.6절) | Rocks CVar 이름 규칙 |
| 편집기 설정 `LandscapeEditorControlType` | `TerrainEditorControlType`(같은 값) | 이름 규칙 |
| 옛 비 edit layer 지형·XYOffset·Retopologize·MeshCollision | 없음 | UE 5.7 폐기 |

머티리얼 사용 마커("지형" = UE `bIsUsedWithLandscape`)는 UE와 같은 뜻이므로 이 테이블에 없다.
