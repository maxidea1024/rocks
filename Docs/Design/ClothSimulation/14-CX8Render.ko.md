# 천 시뮬레이션 — 14. CX8 세부: 렌더 연결

[목차](README.ko.md)

## 14. CX8 세부: 렌더 연결

5장 계약(요청 CXR1)을 단계로 나누고, 천 쪽이 먼저 하는 CPU 참조 함수를 정한다.

### 14.1 단계 나눔

| 단계 | 하는 곳 | 내용 | 선행 |
| --- | --- | --- | --- |
| CX8a | 천 | CPU 참조 `ApplyClothToRenderVertices`(Cloth 공개 — 14.2절). UE 정점 셰이더 식을 double로 옮긴다. 렌더 구현(CX8b)은 이 함수와 GPU 결과를 대조한다(5.3절) | CX7 |
| CX8b | 천(렌더 코드 — 렌더 세션 동의) | 정점 입력 `SkinnedMeshCloth`·매핑 stream·장면 API(5.2절 — 요청 CXR1). 설계는 [렌더러 38.5e절](../Renderer/38-RS12Design.ko.md) RS12e(CX8b1 자료 경로·CX8b2 셰이더·렌더러·CX8b3 Sandbox 장면 W) | CX8a, 렌더 RS12d |
| CX8c | 천 | 컴포넌트가 CX8b 장면 API로 천 결과를 넘긴다(`GetUpdateClothSimulationData` 값 — 13.5.4절, 이전 위치·reset 프레임 규칙 — 5.2절). 세부는 CX8b의 API가 정해진 뒤 이 장에 더한다 | CX8b |

- CX8b는 물리 세션이 렌더 코드를 직접 고친다(2026-12-18 — RS12d가 끝나 막힌 것이 CX8b뿐이었고, 렌더 세션이 동의). 렌더 세션의 제약: 새 공유 상수 slot 없이 SceneResources buffer SRV, 현재·이전 위치(R18), GLES 정점 단계 텍스처 단위 수, 캐시 없는 쿠킹·형식 넷, 렌더러 개정 445 이후.

### 14.2 CX8a CPU 참조

UE `GpuSkinVertexFactory.ush`의 천 갈래(`ClothingPosition`·`SkinTangents`·`VertexFactoryGetInstanceSpacePosition`)를 그대로 옮긴다. 셰이더는 float이고 참조는 double이다(렌더 대조는 허용 오차 — RS12 CPU skinning 대조와 같음).

- 기준은 정점 팩토리 경로다. UE skin cache compute(`GpuSkinCacheComputeShader.usf`)의 천 갈래는 셋이 다르다: (a) 영향 0 검사가 없어 영향 0이 고정이어도 다른 천 영향을 섞는다, (b) W ≤ 1e-4면 시뮬레이션 위치만 0으로 두고 섞기 무게는 그대로라 위치가 `ClothToLocal` 원점 쪽으로 끌린다, (c) TangentY를 섞지 않고 X·Z로 다시 만든다. 참조는 이것들을 따르지 않는다. CX8b를 compute로 하더라도 이 참조(정점 팩토리)에 맞춘다.
- skin 결과 기저는 UE skin 기저와 같게 넘긴다: X·Z는 정규화, Y = normalize(Z × X × basisSign). 함수는 받은 기저를 다시 정규화하지 않고 섞는다.

**자료형** (`Cloth/ClothRenderVertex.h`·`Cloth/ClothRenderDeformInput.h` — 형마다 파일, 함수는 `Cloth/ClothRenderDeform.h`·`Private/ClothRenderDeform.cpp`).

```cpp
// 렌더 정점 하나의 skin 결과(컴포넌트 공간)다. 함수 출력도 같은 형이다.
struct ClothRenderVertex {
    Vec3d position;
    Vec3d tangentX;   // UE TangentToLocal[0]
    Vec3d tangentY;   // [1]
    Vec3d tangentZ;   // [2] — 법선
    float basisSign = 1.0f;  // UE LocalTangentZ.w(쿠킹 기저 행렬식 부호)
};

struct ClothRenderDeformInput {
    Span<const ClothRenderMapping> mappings;  // 정점 × influenceCount(정점 순, 정점 안은 영향 순)
    uint32 influenceCount = ClothRenderInfluencesSingle;  // 또는 ClothRenderInfluencesMultiple(5)
    Span<const Vec3> simPositions;            // ClothSimResult::positions(출력 공간)
    Span<const Vec3> simNormals;              // ClothSimResult::normals
    Transform clothToLocal;                   // ClothSimResult::componentRelativeTransform
    Vec3d worldScale = Vec3d(1.0, 1.0, 1.0);  // 컴포넌트 월드 scale(부호는 버린다)
    float blendWeight = 1.0f;                 // ClothSimulationUpdate::blendWeight
    Span<const ClothRenderVertex> skinned;    // 렌더 섹션 정점 skin 결과
};

ROCKS_CLOTH_API Result<void> ApplyClothToRenderVertices(const ClothRenderDeformInput& input,
                                                       Span<ClothRenderVertex> out) noexcept;
```

**식** (정점마다, 영향 i = 0 … n−1, n = `influenceCount`).

1. 영향 0의 `sourceIndices[3]`이 `ClothRenderMappingSkinOnly`(0xFFFF)면 출력 = skin 결과다(UE `IsSimulatedVertex(ClothVertexInfluences[0])`가 거짓 — 위치·기저 모두).
2. 아니면 영향마다(`sourceIndices[3]` < 0xFFFF인 것만 — UE `IsSimulatedVertex`):
   - A·B·C, NA·NB·NC = 앞 세 번호의 시뮬레이션 위치·법선, s = |worldScale|(성분별).
   - simul += 1 − `sourceIndices[3]` / 65535.
   - 가중치 w = n > 1이면 `weight`(합 W에 더함), n = 1이면 1(W = 1).
   - 위치 점 P_i = b.x·(A + NA·d·s.x) + b.y·(B + NB·d·s.y) + (1 − b.x − b.y)·(C + NC·d·s.z)(b·d = `positionBaryCoordsAndDist`).
   - 법선 끝점·tangent 끝점은 `normalBaryCoordsAndDist`·`tangentBaryCoordsAndDist`로 같은 식이다. 단 세 번째 무게중심은 저장된 z를 그대로 쓴다(UE `BaryCoordNormal.z` — 위치만 1 − x − y).
   - 합: P += w·P_i, N += w·N_i, T += w·T_i.
3. n > 1이면 simul /= n(고정 영향도 분모에 든다 — UE 그대로).
4. 쓴 영향이 하나 이상이고 W > 1e-4면 P·N·T를 W로 나눈다. 아니면 simul = 0이다(skin 결과로).
5. 위치 = lerp(skin 위치, `clothToLocal.TransformPoint(P)`, blendWeight·simul).
6. 기저: 4가 나눈 경우(W > 1e-4) 천 기저 X_c = `clothToLocal.TransformVector(normalize(T − P))`, Z_c = `TransformVector(normalize(N − P))`, Y_c = cross(Z_c, X_c)·basisSign이다. 다시 정규화하지 않는다(UE와 같음 — 컴포넌트 scale 역이 길이에 남는다). 4가 0으로 만들면 천 기저는 단위 행렬이다. 출력 기저 = 천 기저·w_t + skin 기저·(1 − w_t), w_t = blendWeight·simul이다(정규화하지 않는다).
7. 길이 0 벡터의 normalize는 0 벡터다(UE GPU는 정해지지 않은 값 — 참조는 0으로 둔다).
8. basisSign은 skin 결과 값을 그대로 넘긴다.

**이전 위치.** UE는 이전 시뮬레이션 버퍼와 이전 `ClothToLocal`로 같은 `ClothingPosition`을 부른다(섞기 무게·worldScale은 지금 값). 참조는 같은 함수를 이전 값으로 한 번 더 부르면 된다. reset·teleport 프레임은 이전 = 현재다(5.2절).

**오류** (`InvalidArgument`, out은 건드리지 않는다).

- `influenceCount`가 `ClothRenderInfluencesSingle`·`ClothRenderInfluencesMultiple`(1·5)이 아니거나, `mappings` 길이 ≠ `skinned` 길이 × `influenceCount`, `out` 길이 ≠ `skinned` 길이.
- `simNormals` 길이 ≠ `simPositions` 길이.
- 2에서 쓰는 영향(영향 0이 시뮬레이션 정점인 정점의, `sourceIndices[3]` < 0xFFFF인 영향)의 앞 세 번호가 시뮬레이션 정점 수 이상(UE GPU는 범위 밖 읽기).
- 이 검사는 계산 전에 모두 한다. 그래서 실패하면 out이 그대로다. `out`은 `skinned`와 같은 배열이어도 된다(정점마다 읽은 뒤 쓴다).

**시험** (`Cloth/Tests/ClothRenderDeformTests.cpp`). 손 계산 golden이다.

- 영향 하나: 평면 삼각형(법선 (0, 0, 1)), 무게중심 (0.25, 0.25)·거리 2(2진 소수라 계산이 정확), `clothToLocal` 회전·이동·scale 2 → 위치 = 변환한 점. blendWeight 1·0.25(선형 섞기), 정적 비율 0x8000(simul = 1 − 32768/65535), `weight`는 보지 않음.
- skin만(영향 0이 0xFFFF): 위치·기저·부호가 skin 그대로.
- 영향 다섯: 가중 평균, 가중치 합이 1이 아니어도 W로 나눔, 영향마다 다른 정적 비율의 합, 고정 영향이 섞여도 simul은 5로 나눔, W ≤ 1e-4면 skin 그대로.
- 셋째 무게중심: 위치는 1 − x − y, 법선·tangent 끝점은 저장된 z(z ≠ 1 − x − y인 매핑). 꼭짓점마다 다른 법선과 |s| 성분(A·B·C에 s.x·s.y·s.z).
- 길이 0 기저(끝점 = 위치 점): 그 축은 0 벡터.
- 기저: 법선·tangent 끝점 → 정규화 → `TransformVector`(scale 반영, 다시 정규화 안 함), Y = cross·부호(−1 포함), 부분 섞기는 정규화하지 않은 선형 합.
- worldScale 음수 성분은 절댓값으로 쓴다(mirrored).
- 제자리(out = skinned).
- 오류: 영향 수 3(길이는 맞음), 길이 불일치 셋, 범위 밖 번호(쓰는 영향만 — 0xFFFF 영향의 번호는 보지 않음), 실패 뒤 out 그대로(앞 정점이 맞아도).
