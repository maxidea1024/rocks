# 천 시뮬레이션 — 5. 렌더 연결

[목차](README.ko.md)

## 5. 렌더 연결

렌더 구현은 렌더 세션의 일이다. 이 장은 천 쪽이 넘기는 값과 렌더가 해야 할 계산의 계약이고, 렌더 문서(렌더러 38장 RS12 뒤)에 행을 더해 달라는 요청 CXR1의 내용이다.

### 5.1 UE 방식

- UE는 천 섹션을 별도 정점 공장(`GPUSkinAPEXCloth` 계열)으로 그린다. 정점마다 매핑(`FMeshToMeshVertData` — 2.6절)을 정점 stream으로 두고, 프레임마다 시뮬레이션 위치·법선 버퍼를 올린다.
- 정점 셰이더: 매핑 플래그가 0xFFFF가 아니면 위치 = 시뮬레이션 삼각형 세 정점 위치의 무게중심 보간 + 보간 법선 × 거리, 법선·tangent는 끝점 둘을 같은 식으로 구해 뺀다. 여러 영향(`useMultipleInfluences`)이면 가중 평균. 그 결과를 `ComponentRelativeTransform`(ClothToLocal — 기준 본 → 컴포넌트, 컴포넌트 scale의 역 포함)으로 옮기고, skin 결과와 `ClothBlendWeight`로 선형 섞는다(1 = 천만). 렌더는 늘 이 값을 쓴다(`E/Private/SkeletalRenderGPUSkin.cpp:1172`). `FClothSimData::Transform`(기준 본 → 월드, scale 1)은 쓰지 않는다.
- transform만 바뀐 프레임은 `RefreshClothingTransforms`(`:2142`)가 같은 상대 transform을 다시 넣는다.
- LOD: 시뮬레이션 결과 LOD가 그리는 LOD보다 **클 때만** 천 결과를 버린다(`:1158–1165`). 작을 때는 그대로 쓴다. skin cache 경로는 LOD bias 매핑을 쓰고, 매핑이 없으면 0번으로 대체한다(`E/Private/GPUSkinCache.cpp:2215–2229`).

### 5.2 Rocks 계약(요청 CXR1)

- **정점 입력 타입** `SkinnedMeshCloth`(MaterialSchema 정점 입력 이름 — 렌더가 정한다): `SkinnedMesh`(RS12a) + 매핑 stream(정점마다 `influenceCount`개 — `Vec4f` 셋·`uint16` 넷·가중치). 머티리얼 쿠킹은 사용 대상에 이 입력이 있는 머티리얼만 퍼뮤테이션을 만든다(RS12 규칙과 같음).
- **장면 API**: `SceneChangeList`에 천 결과 묶음 — 인스턴스, 섹션별(천 데이터 번호) 위치·법선 `Span<const Vec3f>`(출력 공간 — 기준 본, 3.2절), 기준 본 → 컴포넌트 상대 행렬(컴포넌트 scale의 역 포함), 섞기 무게, 결과 LOD. leader pose에 묶였으면 leader의 결과다(기준 본은 leader bone map으로 찾은 것 — 3.2절). 결과 LOD가 그리는 LOD와 다르면 그 프레임은 skin으로 그린다. UE보다 엄격하다(UE는 클 때만 버린다 — 5.1절, 6.3절 차이). Rocks는 LOD bias 매핑이 0번뿐이라(CXD9) 다른 LOD 결과를 얹을 매핑이 없다.
- **법선 규약**: 결과 법선 방향은 매핑 쿠킹이 쓴 시뮬레이션 메시 법선 규약을 따른다. solver가 UE barycentric 규약대로 뒤집어 내고 mirrored 컴포넌트면 한 번 더 뒤집으므로(3.2절) 렌더는 받은 법선을 그대로 매핑 식에 넣는다.
- **이전 위치**: velocity를 위해 이전 프레임 위치 버퍼를 둔다(RS12의 현재·이전 pose 규칙과 같은 생각). 천이 reset·teleport된 프레임은 이전 = 현재(번짐 없음).
- **그림자·투명·두 경로**: 정적·skinned와 같은 범위(RS12a 행과 같음).
- **bounds**: 컴포넌트가 천 bounds를 더한 값(4.7절)을 넘긴다.

### 5.3 렌더 전 단계의 확인 방법

렌더 구현 전에는 천 결과를 CPU로 렌더 정점에 얹는 참조 함수 `ApplyClothToRenderVertices`(Cloth 모듈 — 5.1절 식, double)를 둔다. 천 시험(6.4절)이 그 값으로 매핑 식을 검증하고, 렌더 구현은 이 함수와 GPU 결과를 대조한다(RS12의 CPU skinning 대조 방식).
