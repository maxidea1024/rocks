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
| 병합 높이 | 4방식(Additive·LegacyAlphaBlend 올림/내림·AlphaBlend 14 bit alpha(상위)·2 bit 표지(하위)) × layer 수 1–4, 숨김·alpha 0·잠금, **layer마다 양자화**(더하기·빼기가 섞인 layer 묶음에서 마지막 한 번 반올림과 결과가 다름을 확인) |
| 병합 weight | Additive·Subtractive·Passthrough·AlphaBlend, layer마다 16 bit 양자화, layer 사이 FinalWeightBlending(합 0 처리)·PremultipliedAlphaBlending, non-weight-blended layer, 최종 8 bit |
| 법선·mip | 6 삼각형 평균(평지·기울기·가장자리·`neighborEdges` 사용), mip 2×2 평균과 가장자리 규칙(높이·법선·weight, subsection 1·2), 높이 mip을 UE float 경로(`UnpackHeight`·`round`)와 대조해 차이 1 이하·평균이 정확히 .5인 texel에서만, `mipToMipMaxDeltas`·`cachedLocalBox`(평지 ±1) UE 식 대조 |
| 렌더 배치 | heightmap 공유 표 값(component 크기별 K, 마지막 열·행 크기, `heightmapScaleBias`, 빈 자리 0, 열·행이 K의 배수, 배치에서 텍스처 조립까지 잇기 — y 오프셋 포함), texel 배치(경계 texel 중복·byte 순서), weightmap channel 배치(UE 가져오기 규칙 — 4개 이상·남은 수 공유·거리 같음·전부 0 layer 빠짐·입력 순서와 다른 행 우선 순회·UE 가져오기 코드를 옮긴 참조와 무작위 묶음 대조), weightmap 텍스처(channel byte 자리·빈 channel 0·주인이 여럿인 텍스처의 mip이 channel마다 따로 구한 값과 같음) |
| 합성 읽기 | `ReadCombinedHeights`가 고른 layer와 아래 layer의 병합과 같다, 차이 쓰기 뒤 병합 결과가 도구 계산 결과와 같다 |
| 편집 데이터 | `TerrainEditData` 읽기·쓰기 왕복(높이·height alpha·weight, component 경계·모서리를 걸친 사각형, 음수 `sectionBase`, 겹친 정점 모두 같은 값), 건너뛴 정점 수(빈 칸·모서리만 가진 이웃), 무작위 묶음·사각형의 `ComponentsInRect`·읽기를 무차별 참조와 비교(칸마다 찾기·전체 보기 두 경로), 병합 결과 읽기, 합성 읽기(실제 height alpha 평면 — spline layer가 값을 바꿈), sink 기록 값·첫·둘째 기록 실패 시 바뀐 것 없음, 잠긴·도구 불가 layer·Additive layer height alpha 거부, 일부 component에만 있는 height alpha 평면, weight 평면 만들기(0만 쓰는 component는 안 만듦)·전부 0이면 빼기·alpha 평면이 있으면 남기기, `RemoveUnusedPaintLayers`, 입력 오류(null `layerInfo` 읽기, int32 전체 사각형). 할당 실패 롤백은 Terrain allocator에 실패 주입이 없어 시험하지 않는다 |
| 겹침 정점 | component 경계 정점 값 일치 검사가 어긋남을 잡는다(평면마다 Error 로그·행 우선으로 작은 `sectionBase` 값으로 맞춤·없는 평면 만들기·다음 저장에 반영). 무작위 묶음(음수 칸, L·T·TL·TR만 있는 모서리)의 모든 평면(weight alpha 포함)을 정점마다 무차별 참조와 비교하고, 평면 만들기 조건과 맞춘 수를 확인한다 |
| 질의 | `GetHeightAtLocation`(칸 안·대각선 위·구멍 칸·지형 밖·회전한 지형), 법선, 에디터 weight, `RayCast`(스치는 ray·평행 ray·구멍 통과·여러 component) |
| 저장 | 저장·불러오기 byte 일치(component별 bulk — TNR13), 빠진 bulk·잘린 bulk(`CorruptData`), 편집 데이터 형식 판 번호 |
| 충돌 | 칸 표지(물리 머티리얼 번호·구멍 칸 128 → Jolt 재질 255), 우세 layer(최소 weight 문턱, 구멍 layer > 170이면 다른 layer보다 weight가 낮아도 이김, 칸 값 = 왼쪽 위 정점), 단순·복잡 mip과 질의 표지(같은 mip이면 형상 하나·다르면 둘), ray·sweep·overlap이 구멍을 지난다, 캐릭터가 지형 위를 걷는 World 시험 |
| 렌더 기술 | LOD 식(3.1절 2·3)의 표 값, 강제 우선순위(충돌 보기 > view > render system > component), 이웃 LOD max, LOD 그룹 두 지형의 경계 LOD 일치, 조합 머티리얼 키 정렬 |
| grass | 같은 seed·component → 같은 인스턴스, 밀도 0·1, `max_instances_per_component`를 넘으면 component 분할 수(clamp(ceil(N / √Max), 1, 16))와 하위 component별 수, Halton 시작 번호 이어짐, 격자, weight 감쇠 최대 크기 |
| 내비 | heightfield 원소 → 삼각형 수·구멍 빼기, navmesh가 지형 높이를 따른다 |
| CVar | `terrain.*` 이름이 등록 규칙을 지난다(컴파일 시 검사), 기본값이 UE와 같다 |

### 12.2 에디터 시험

| 묶음 | 내용 |
| --- | --- |
| 모드 | 등록·전환·Shift+숫자, 누르기 흐름(카메라 조작 중 무시·Ctrl 규칙 3값·잠긴 layer 이유 글), `,`·`.`, 단축키 |
| 도구 | 도구마다 정상·Invert·경계(붓이 지형 밖으로 걸침)·선택 영역 mask·음수 mask, Sculpt를 멈춘 채 누르고 있으면 계속 쌓인다, Paint는 멈추면 적용하지 않는다(기본), Sculpt·Paint 붓 크기가 따로다 |
| 붓 | 감쇠 4식 표 값, Alpha·Pattern(텍스처 channel·회전), Component |
| undo | 누르기 하나 = Transaction 하나, undo·redo 뒤 병합 결과 일치, `TerrainRectChangeStep`의 `BoxCount`, edit layer 조작(5.5절 표) 전부, commandlet 경로는 기록하지 않는다 |
| 가져오기 | PNG 16·8 bit(`RasterCodec`), r16·r8·raw(+json), 타일 `<x>`·`<y>` 이름, alphamap Additive·Layered, 새 지형 크기 후보, 기존 지형 변환 Original·Expand·Resample·Subregion, 손상 파일 |
| 내보내기 | 왕복 byte 일치(가져오기 → 내보내기), `exportEditLayer` 참·거짓, 한 파일·타일, `flipYAxis` |
| 화면 | 셸 self-test: 실제 UI 경로로 새 지형 → Sculpt 한 번 → Undo → 저장·다시 열기 같음(1.1절 1–4). edit layer 메뉴 항목이 UE와 같다. snapshot은 push 전 직접 본다 |
| commandlet | `terrain-import`·`terrain-export`의 종료 코드 0·1·2 |

### 12.3 UE 식 대조

UE 코드를 실행하지 않는다. 대신 **UE 식을 그대로 옮긴 작은 참조 계산**(시험 안의 단순 구현 — 최적화 없음, 각 줄에 UE 줄 번호 주석)과 `TerrainMerge`·도구 결과를 같은 입력에서 비교한다. 대상:

- 높이·weight 병합 식(5.1절 — `PackHeight`·`PackWeight` layer마다 양자화, 최종 `PackWeightmapPS`), 법선·mip(5.1절).
- spline 래스터 α 식·제어점 삼각형·uint16 잘라내기(6.1절 4).
- 붓 감쇠·세기 규칙(Sculpt dt·Paint gamma·dt 없음)·Sculpt(clay 포함)·Erase·Smooth·Flatten(Terrace 포함)·Noise·Paint target value·exclusive 칠(8장).
- 합성 읽기(`bCombinedLayersOperation` — 5.1절 10)로 Smooth·Flatten·Erosion·Hydro Erosion·Ramp가 쓰는 차이.
- LOD 식·강제 우선순위(3.1절)와 grass 인스턴스 수·component 분할 식(6.5절 3).
- 칠 쓰기(5.6절 — UE `FLandscapeEditDataInterface::SetAlphaData`): TN8에서 UE 줄 번호를 다시 대조하고 참조 계산에 옮긴다.

참조 계산이 UE와 어긋나면 그 자체가 결함이므로 리뷰어가 UE 원본과 줄 단위로 대조한다.

### 12.4 결정성·쿠킹

- 같은 입력 → 같은 병합 결과 byte(스레드 수 1·N).
- 같은 입력 → 같은 쿠킹 byte, 증분 키에 이웃 가장자리 해시(이웃만 바꾸면 그 component가 다시 쿠킹된다 — LOD 그룹 이웃 포함).
- 가장자리 일치: 이웃 둘을 따로 쿠킹해도 공유 가장자리 높이·법선·mip이 같다(9.3절). 같은 LOD 그룹의 두 지형 경계도 같다.
- 저장 압축: 쿠킹 heightmap bulk를 풀면 원본 texel과 같다(무손실 — TND17).
- 서버 대상 쿠킹에 렌더 데이터·grass가 없다.

### 12.5 측정

- `TerrainMerge` 예산(5.3절)은 시험이 아니라 측정 도구가 잰다: 붓 적용 한 번(반경 2048 cm, 영향 component 최대 4개, 합성 읽기·layer마다 양자화 포함) ≤ 4 ms, 505² 정점 × layer 4 × 칠 layer 8 전체 ≤ 200 ms(Development 빌드, 측정 기계 기록). 넘으면 구간별 숫자와 함께 GPU 병합을 그 단계에서 더하는 결정(5.3절)을 이 문서에 적는다.
- weightmap 배치(2.4절 규칙 6) 시간: component 256² 묶음에서 (모두 layer 3개 / layer 1·3개 섞음 / 드문드문 놓인 component) 경우를 재어 이 문서에 적는다(TN1f `TerrainBench`).
- 쿠킹 heightmap 크기(TND17 — TN12): 무압축·공용 codec·중복 행 제거와 delta 전처리 + 공용 codec의 byte 수를 2.8절 지형과 큰 가져오기 지형에서 재어 이 문서에 적는다.
