# 8. 스킨 메시

스킨 메시도 정적 메시와 같은 cluster 계층으로 쿠킹하고 같은 pass로 그린다. 달라지는 것은 셋이다: 정점이 뼈의 영향을 갖고, 셰이더가 정점을 푼 바로 뒤에 skin하며, culling이 상자를 뼈로 움직인다. 근거는 UE 5.8의 `NB/Encode/NaniteEncodeSkinning.cpp`, `NS/NaniteVertexDeformation.ush`, `NS/NaniteClusterCulling.usf`, `ER/NaniteResourcesSkinned.cpp`다.

## 8.1 대상

아래가 모두 참인 `SkeletalMesh`만 쿠킹한다.

1. 대상 프로필의 `polyte`와 메시의 `virtualGeometry.enabled`가 켜져 있다(3.1절과 같다).
2. morph target이 없다.
3. LOD 0에 천 섹션이 없다.

2와 3은 이름 붙인 차이다(PYD50). UE는 그런 메시도 Nanite로 만들고 morph와 천을 말없이 무시한다. Rocks는 보통 경로로 그리고 쿠킹할 때 이유를 Info 로그로 낸다.

계층은 LOD 0에서만 만든다. LOD 0을 줄이거나 본을 빼는 메시면 그렇게 만든 결과를 쓴다(MeshAnimationAssets 6.8.3절). LOD 너겟이 적중해 LOD 0을 다시 만들 때도 같은 순서를 따르고, Polyte 너겟 키에 축소 설정과 뺄 본이 든다. 대체 메시는 따로 만들지 않는다: 메시의 LOD 목록이 그대로 대체 경로다(UE도 조립 메시가 아니면 같다). 컴포넌트가 LOD 0이 아닌 LOD를 강제하면 그 LOD를 보통 경로로 그린다. 화면 크기로 스킨 LOD를 고르는 기능(EngineRuntime 30.9절 ML3)은 아직 Polyte를 보지 않는다. 그래서 멀어진 스킨 메시는 Polyte를 켰어도 고른 LOD의 보통 메시로 바뀐다(그림은 맞고 Polyte의 이득만 없다). PY12g에서 고친다: Polyte로 그리는 스킨 메시는 LOD 0에 두고, 고른 LOD에서 평가하지 않는 본은 기준 pose로 부모를 따르게 한다(PYD57, UE `UpdateBonesRemovedByLOD`).

실행 조건은 1.3절과 같고 3번의 "메시"에 스킨 메시가 든다. 라이트맵(6번)은 스킨 메시에 없다. `r.SkinnedMesh.RenderNanite`에 해당하는 `render.polyte.skinned`(기본 켬)를 끄면 스킨 메시만 보통 경로로 돌아간다.

## 8.2 빌드

정점마다 (본 번호, 가중치) 쌍을 `influencesPerVertex`개 갖는다. 본 번호는 LOD 0 `boneMap` 안의 자리다. 렌더러의 skin 레코드가 이 차례로 행렬을 두므로 번호를 다시 매기지 않는다.

영향은 속성 배열에서 단순화가 보는 값 뒤에 이어 둔다(`PolyteVertexFormat::influences`). `AttributeCount()`는 단순화가 보는 값의 수, `Stride()`는 영향까지 더한 정점 간격이다. 값은 정수 float다.

- 영향까지 같아야 같은 정점으로 합친다.
- 단순화는 영향을 비용으로 세지 않고 섞지도 않는다. 남은 정점이 자기 영향을 그대로 갖는다. UE도 비용에 넣지 않고 합칠 때 우세한 쪽의 영향을 가져온다.
- 오차와 LOD 구는 bind pose로 잰다(UE와 같다). 심하게 늘어나는 pose에서는 실제 오차가 더 클 수 있다.

축소기는 정점 간격과 가중치 수를 따로 받는다(`MeshSimplifyInput::attributeStride`, 0이면 가중치 수).

## 8.3 인코딩

배치가 바뀌므로 `PolyteLayoutVersion`은 2가 된다. `PolyteBuildVersion`도 2다: 구를 넓힐 때 새 구가 지금 구를 다 감싸면 가운데가 지나치게 옮겨 가던 것을 함께 고친다(결과는 전에도 맞았고 구가 조금 컸다). 정적 메시도 다시 쿠킹한다.

**가중치.** 정밀도 `p`는 `virtualGeometry.boneWeightPrecision`이다(음수면 8, 아니면 4–16). 정점마다 합이 꼭 `2^p − 1`이 되게 정수로 바꾼다: 내림한 뒤 남은 몫을 버린 소수가 큰 영향부터 1씩 준다(같으면 앞의 것). 가중치가 큰 것부터 놓고(같으면 본 번호 차례), 0이면 본 번호도 0이다.

**cluster 머리.** 3번 word의 남는 자리를 쓴다.

| 자리 | 내용 |
|---|---|
| word 3 bit 2–16 | 스킨 자료의 자리(word) |
| word 3 bit 17–20 | 정점당 영향 수(0이면 스킨 자료가 없다, 1–8) |
| word 3 bit 21–25 | 본 번호의 bit 수(0–16) |
| word 3 bit 26–30 | 가중치의 bit 수(영향이 하나뿐이면 0) |
| word 1 bit 27–31 | cluster가 쓰는 본의 수(1–16). 넘치면 0 |

**스킨 자료.** 속성 뒤에 cluster마다 놓는다. 먼저 cluster가 쓰는 본 번호(word마다 둘, 오름차순), 그다음 정점의 영향(본 번호, 가중치)이 이어진다. 영향 수는 cluster에서 실제로 쓰는 최대이고, 정점마다의 bit 수가 같아 바로 찾아간다.

**계층 노드.** 칸마다의 정보를 uint2에서 uint4로 넓힌다. 노드는 64 word(uint4 열여섯)가 된다. 셋째 word가 본 목록이다: 자리(27 bit) | 수(27, 5 bit). 넷째는 0이다. 정적 메시의 노드도 14% 커지지만, 노드는 page에 비해 매우 작다.

본 목록은 아래 cluster들의 본을 합친 오름차순 목록이고 16개를 넘으면 수가 0이다. 부모는 자식의 목록을 합치며, 자식 하나라도 0이면 0이다. 목록은 노드 배열 바로 뒤의 새 표(`PolyteTableCounts::nodeBoneWords`)에 word마다 본 둘로 놓는다. GPU에서는 같은 버퍼의 노드 자리에 이어 올리고(노드 크기로 올림) 자리를 버퍼 전체의 word 번호로 바꾼다. 새 자원이 없다.

읽기(`PolytePageView`, `PolyteTablesView`)는 본 번호가 메시의 본 수보다 작은지, 합이 `2^p − 1`인지, 목록이 오름차순인지, 자리가 표 안인지 본다.

## 8.4 쿠킹

`SkeletalMesh::polyte`는 정적 메시와 같은 타입이다. `StaticMeshPolyte`를 `MeshPolyte`로 옮기고(예전 이름은 별칭으로 읽는다) `boneCount`를 더한다(정적은 0). 검증, 너겟 머리, page 저장도 함께 쓴다. 스킨 메시의 너겟 키는 LOD 0 소스 키, 스킨 빌드 설정, `virtualGeometry`, 섹션 정보, 두 버전이다.

`cooked.renderData.lods`는 바뀌지 않는다. 진단은 정적 메시와 같은 이름을 쓴다(`PolyteTooManyMaterials`, `PolyteTooLarge`, `PolyteUnreducible`).

머티리얼은 바꿀 것이 없다. usage에 `SkinnedMesh`가 있으면 이미 `StaticMesh` 입력을 함께 쿠킹하고, `StaticMesh`가 있으면 `Polyte`도 쿠킹한다(6.2.5절). skin은 정점을 푸는 자리에서 끝나므로 순열도 늘지 않는다.

## 8.5 skin 레코드 찾기

셰이더는 GPU Scene 행만 안다. skin 레코드(Renderer 38.5a절)는 프레임마다 다시 쓰고 자리도 달라진다.

레코드의 머리만 앞에 모은다. `RenderScene`이 스킨 행마다 고정된 자리(`SkinSlot`)를 주고, `BuildSkinRecords`는 버퍼 앞의 `SkinSlotCount()`칸에 머리를, 그 뒤에 본을 쓴다. 그래서 머리 번호는 행이 사는 동안 같고, GPU Scene 항목의 `BoundsExtent.w`에 `자리 + 1`을 한 번만 적는다. 이 칸은 라이트맵 행이 쓰지만 스킨 메시에는 라이트맵이 없다. 지형과 ISM은 그대로다. 빈 자리의 머리는 0이고, 본 수가 0이면 bind pose로 그린다. 레코드가 장치의 버퍼 한도를 넘으면 머리를 모두 0으로 올린다: 보통 경로의 스킨 메시는 그리지 않고(Renderer 38.5a절) Polyte는 bind pose로 남으며, 오류 로그를 한 번 낸다.

보통 경로는 지금처럼 `records[행]`에서 머리 번호를 받는다. 값이 자리 번호로 바뀔 뿐이다.

## 8.6 culling

뼈 목록이 있는 칸과 cluster는 본마다 상자를 옮겨(가운데는 행렬로, 반 크기는 행렬의 절댓값으로) 합친 상자를 쓴다. 이어서 정적 메시와 똑같이 본다. 목록이 없으면 인스턴스의 상자를 쓴다. 인스턴스 상자는 보통 경로와 같이 메시의 확장 상자 하나다(`SkeletalMeshExtendedBounds`, PYD55). pose가 그 상자를 벗어나는 메시는 보통 경로에서도 잘리므로 에셋의 상자를 넓혀야 한다.

소프트웨어와 하드웨어를 가르는 모서리 길이는 pose를 따라 늘려 잡는다: `모서리 × 늘어남 + 벌어짐`이다. 늘어남은 본 축의 가장 큰 배율이고, 벌어짐은 본마다 옮긴 상자 가운데가 첫 본의 것에서 떨어진 가장 먼 거리다. 본 목록이 없는 cluster는 길이를 알 수 없어 늘 하드웨어로 그린다. UE는 bind pose의 길이만 보는데, 그러면 크게 늘어난 삼각형이 소프트웨어 래스터의 한도(64픽셀)를 넘을 수 있다. 이름 있는 차이다(PYD56).

지난 프레임의 가림을 볼 때도 이번 pose의 상자에 지난 변환을 쓴다(UE와 같다). 잘못 버린 것은 뒤 pass가 이번 깊이로 다시 보므로 화면에서 빠지지 않는다.

LOD 판정은 bind pose의 구와 오차 그대로다. 구의 가운데가 pose를 따라가지 않으므로, 크게 뻗은 팔의 LOD는 몸통 기준으로 정해진다(UE와 같다).

## 8.7 정점

정점을 푸는 모든 곳이 함수 하나(`PolyteSkin.rsh`)를 부른다: 하드웨어와 소프트웨어 래스터, 목록 그리기, velocity 내보내기, 셰이딩, 머티리얼 래스터, 시각화의 다시 그리기.

이웃한 cluster는 같은 정점을 따로 갖는다. 위치와 영향이 같으면 skin한 위치도 bit까지 같아야 틈이 없다. 그래서 다음을 지킨다.

- 더하는 차례는 저장한 차례다. 영향 수가 많은 cluster의 남는 칸(가중치 0)은 더하지 않는다.
- 가중치가 `2^p − 1`이면 꼭 1이고, 가중치 bit 수가 0이면 1이다. 그 밖에는 `가중치 × 1/(2^p − 1)`이다.
- 계산은 `precise`다.

법선과 저장한 tangent는 행렬로 옮긴 뒤 정규화하고, 정적 메시와 같은 함수가 둘을 직교로 맞춘다. tangent를 저장하지 않은 메시는 skin한 세 정점의 위치와 UV로 만든다.

지난 위치는 지난 본으로 한 번 더 skin한다. velocity는 보통 경로의 스킨 메시와 같은 조건으로 쓴다: 변환이 움직였거나 이번 본이 지난 본과 다를 때다(`IsSkinMoving`). UE는 `bPerBoneMotionBlur`면 늘 쓰지만 멈춘 메시의 값은 카메라 움직임과 같으므로 화면은 같다.

## 8.8 그림자와 목록

스킨 행은 움직이는 시전 물체다. 그림자 캐시의 정적 몫에 넣지 않는다. custom depth, 집기, 선택은 5.8.3절의 목록을 그대로 쓴다. 스킨 메시에는 Radia 카드와 거리장이 없다.

## 8.9 시험

- 단순화와 빌드(CPU): 영향이 다른 정점은 합치지 않는다. 남은 정점의 영향은 원래 정점 가운데 하나의 것이다. 축소기는 간격을 넓혀도 결과가 같고 뒤의 값을 건드리지 않는다.
- 인코딩(CPU): 가중치 합이 꼭 `2^p − 1`이다. 쓴 것을 다시 읽으면 원래 영향이다(정밀도 4, 8, 16, 영향 1–8). cluster 본 목록은 정점이 쓰는 본과 같고 17개부터 0이다. 노드 목록은 아래 cluster의 합집합이다. 정적 메시의 page는 버전 word만 달라진다. 본 번호, 합, 자리를 망가뜨린 자료는 `CorruptData`다.
- culling(CPU 참조): 임의의 pose에서 skin한 정점은 모두 cluster 상자 안이고, 상자는 부모 칸의 상자 안이다.
- 쿠킹: morph나 천이 있으면 Polyte가 없고 패키지는 정상이다. 설정을 바꾸면 Polyte만 다시 만들고 LOD 너겟은 적중한다. 두 번 쿠킹하면 bit까지 같다.
- 화면(장면 PY의 스킨 그림): 장면 PY의 두 구를 본 여덟, 정점당 영향 넷인 스킨 메시로 바꿔 Polyte와 보통 경로로 그리고 같은 규칙으로 견준다. GBuffer, velocity, 그림자, custom depth, 집기, 선택을 본다. pose는 bind pose(서 있는 그림의 왼쪽 구), 위쪽 절반을 굽히고 들어 올린 것, 프레임마다 다른 것 셋이다. 가중치는 합이 꼭 255인 8 bit 값이라 두 경로가 같은 수를 읽는다. `minPixelsPerEdgeHardware`로 소프트웨어와 하드웨어 래스터를 각각 강제하고, 스킨이 아닌 그림에도 하드웨어를 강제한 것을 더한다. 화면이 요청한 page만 올리는 그림도 있어 굽힌 메시의 노드 상자가 page 요청을 놓치지 않는지 본다. 스킨 메시에는 카드가 없으므로 카드 그림은 없다. `M_Polyte*` 넷의 usage에 `SkinnedMesh`를 더한다.
