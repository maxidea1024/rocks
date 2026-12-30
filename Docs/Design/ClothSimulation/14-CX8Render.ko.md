# 천 시뮬레이션 — 14. CX8 세부: 렌더 연결

[목차](README.ko.md)

## 14. CX8 세부: 렌더 연결

5장 계약(요청 CXR1)을 단계로 나누고, 천 쪽이 먼저 하는 CPU 참조 함수를 정한다.

### 14.1 단계 나눔

| 단계 | 하는 곳 | 내용 | 선행 |
| --- | --- | --- | --- |
| CX8a | 천 | CPU 참조 `ApplyClothToRenderVertices`(Cloth 공개 — 14.2절). UE 정점 셰이더 식을 double로 옮긴다. 렌더 구현(CX8b)은 이 함수와 GPU 결과를 대조한다(5.3절) | CX7 |
| CX8b | 천(렌더 코드 — 렌더 세션 동의) | 정점 입력 `SkinnedMeshCloth`·매핑 stream·장면 API(5.2절 — 요청 CXR1). 설계는 [렌더러 38.5e절](../Renderer/38-RS12Design.ko.md) RS12e(CX8b1 자료 경로·CX8b2 셰이더·렌더러·CX8b3 Sandbox 장면 W) | CX8a, 렌더 RS12d |
| CX8c | 천 | 컴포넌트가 CX8b 장면 API로 천 결과를 넘긴다(`GetUpdateClothSimulationData` 값 — 13.5.4절, 이전 위치·reset 프레임 규칙 — 5.2절). 세부는 14.3절 | CX8b1(장면 API) |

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

### 14.3 CX8c 장면 결과 공급

렌더 장면(`RenderSceneSubsystem`)이 천 메시 인스턴스마다 `SceneChangeList::clothUpdates`(렌더러 38.5e절 결정 4)를 싣는다.

**언제.** 매 packet 싣는다(CXD50). 대상은 Live skinned 프리미티브다. 추가가 갔거나 이번 packet에 실리는 것, 메시 desc에 `clothSections`가 있는 것, 컴포넌트가 SkeletalMeshComponent인 것이어야 한다. UE도 dynamic data마다 `GetUpdateClothSimulationData_AnyThread`를 부른다(`SkeletalRenderGPUSkin.cpp:3095–3105`). 값이 같은 갱신은 렌더러가 움직이지 않음으로 본다(RS12e1 — 이전 = 현재). CX8c는 렌더러도 고친다: 값이 바뀐 갱신만 `ShapeFrame`을 올린다(아래).

**값** (`BuildRenderClothUpdate` — `WorldIntegration/Rendering/RenderClothUpdateBuild.h`, 순수 함수).

```cpp
// cloth(13.5.4절 값)를 렌더 천 갱신으로 옮긴다. id·teleport는 부르는 쪽이 채운다.
Result<usize> BuildRenderClothUpdate(FrameArena& arena, const ClothSimulationUpdate& cloth,
                                     Span<const render::RenderMeshClothSection> sections,
                                     uint32 lod, render::RenderClothUpdate& out) noexcept;
```

- 자료: `cloth.results[i]`(dataIndex = i)마다 넣는다. 조건은 셋이다: 위치가 비지 않음, `lod`가 프리미티브 메시 LOD와 같음, 메시 천 섹션에 그 dataIndex가 있음. 하나라도 아니면 그 섹션은 skin으로 그린다(5.2절 — UE보다 엄격). 섹션에 있는 dataIndex만 넣으므로 렌더러의 "없는 dataIndex" 거부에 걸리지 않는다.
- 렌더러가 거부할 결과는 빼고 그 수를 돌려준다: 법선 길이 다름, 섹션 `requiredSimVertices`보다 짧음, 유한하지 않은 위치·법선·행렬. 그 섹션은 skin으로 그린다. subsystem이 프리미티브마다 한 번 Warning을 낸다(리뷰 반영 — 렌더러 거부면 매 packet Error가 쌓이고 마지막 천이 굳는다).
- positions·normals는 arena 사본이다(packet 수명).
- `clothToLocal` = `componentRelativeTransform.ToMatrix()`(UE `ToMatrixWithScale` — `SkeletalRenderGPUSkin.cpp:1172`)의 열 셋이다(`RenderSkinBone` — 행 벡터 4×3, float).
- `blendWeight` = `cloth.blendWeight`이다.
- `worldScale` = `cloth.componentToWorld.scale`(지금 값 — CXD51)이다. 렌더러가 절댓값을 쓴다.
- 넣을 자료가 없으면 빈 `data`다(렌더러가 천을 끈다 — 섹션은 skin).
- 오류: 할당 실패. out은 성공 때만 채운다. 성공 값은 뺀 결과 수다.

**teleport.** 결과 출처(자기 또는 묶인 leader)의 마지막 되돌림 결과가 앞 결과와 이어지지 않으면 그 결과를 싣는 packet에 `teleport`를 켠다(5.2절 — 이전 = 현재). 출처가 바뀐 경우도 같다. UE는 천 이전 버퍼를 teleport에 따라 바꾸지 않는다(6.3절 — Rocks가 더 엄격).

- `ClothSimulationUpdate`에 셋을 더한다: `revision`(uint64 — 출처 되돌림 수), `teleported`(bool), `source`(`ObjectHandle` — 결과 출처). `GetUpdateClothSimulationData`가 결과 출처(13.5.4절 2 갈래 leader, 3 갈래 자기)의 값을 채운다. 4·5 갈래는 0·false·null이다.
- 이어지지 않는 결과(리뷰 반영): 천 인스턴스가 마커를 세운다. 세우는 곳은 넷이다.
  - 만들기·HardReset(`Create`): 인스턴스를 다시 만들어도 렌더 인스턴스는 남으므로.
  - 진행 frame의 teleport·reset: `PrepareStep`이 frame 모드를 정한 뒤. `resetPending_`으로 올린 reset도 든다.
  - interactor 천 reset·teleport 명령: `SyncInteractor`. 설정 갱신 HardReset은 `Create`를 거친다.
- 진행 없이 되돌리는 경우(진행 멈춤·CVar 꺼짐 — 결과 공간만 맞춤)는 마커를 세우지 않는다. 그래서 대기 teleport가 쌓여 있어도 매 프레임 teleport가 되지 않는다.
- SkeletalMeshComponent는 `WritebackClothingSimulationData`마다 `clothResultRevision_`를 1 올리고, `clothResultTeleported_`에 그 마커를 읽어 지운 값을 둔다(`TakeResultsDiscontinuous`).
- 프리미티브 전송 상태는 다섯이다: `clothSourceSeen`·`clothRevisionSeen`(마지막으로 본 출처·revision), `clothTeleportPending`(받아들여질 때까지 남는 teleport), `clothTeleportInFlight`, `clothInvalidReported`.
  - 새 revision 또는 새 출처를 보면 pending을 켠다. 조건은 `teleported`이거나, 앞 출처와 새 출처가 둘 다 있고 서로 다를 때다(leader 묶기·풀기·교체). 빈 결과를 거쳐 바뀌는 경우는 렌더러가 천을 껐다 새로 받으므로 이전 = 현재가 저절로 된다.
  - `teleport` = pending이다. teleport를 실은 packet이 받아들여지면 pending을 끈다. 거부되면 다음 packet에 다시 싣는다. 그 사이 새 되돌림이 와도 남는다(리뷰 반영).
  - 인스턴스를 다시 만들면(LOD 바뀜) 모두 지운다.

**렌더러 조정** (렌더러 38.5e절 결정 4 개정).

- `RenderScene::ApplyClothUpdate`는 바뀜 여부를 돌려준다. 다음 중 하나면 바뀜이다: 자료 구성(수·dataIndex·정점 수), 직전 현재와 다른 값(위치·법선·행렬), 섞기 무게, world scale.
- 바뀐 갱신만 `MarkShapeDirty`(`ShapeFrame`)다.
- `HasSceneChanges`도 같은 뜻이어야 한다. 매 packet 실리므로 목록이 있다는 것만으로는 참이 아니다. RS12e2에서 `RenderScene::ClothChangeFrame()`(값이 바뀐 천 갱신의 마지막 프레임)으로 했다(렌더러 38.5e절 구현 기록 RS12e2).

**시험.**

- `WorldIntegration/Tests/RenderClothUpdateBuildTests.cpp`의 `BuildRenderClothUpdate`:
  - LOD 다름·섹션에 없는 dataIndex·빈 위치는 뺀다.
  - 행렬 열은 이동·회전·scale로 본다.
  - worldScale(음수 성분 그대로), blendWeight를 본다.
  - 자료가 없으면 빈 data다.
  - 사본은 원본과 다른 메모리다.
- `SkeletalMeshClothSimulationTests`의 렌더 값:
  - 진행마다 revision이 오른다.
  - `ForceClothNextUpdateTeleport` 뒤 진행은 teleported다. 그다음 진행은 아니다.
  - 묶인 follower는 leader의 revision·teleported·출처를 받는다.
  - 결과가 없으면 0·false다.
  - `RecreateClothingActors` 되돌림은 teleported다.
  - 진행 멈춤 중 되돌림은 대기 teleport가 있어도 teleported가 아니다.
- `SkeletalMeshClothInteractor_ClothCommandsAndRecreate`: 천 teleport·reset 명령 뒤 되돌림은 teleported다. 그다음 진행은 아니다.
- `BuildRenderClothUpdate`: 정점 부족·법선 길이 다름·비유한 위치는 빼고 수를 센다.
- `RenderScene_ClothUpdates`(렌더러):
  - 같은 값 갱신은 `ShapeFrame`을 올리지 않는다.
  - 값·섞기 무게·구성이 바뀌면 올린다.
  - teleport로 값이 바뀌면 올린다(이전 = 새 값이어도).
- 렌더 장면 subsystem의 실제 천 메시 전송(쿠킹 천 메시 자산 → 컴포넌트 → 렌더러)은 TestContent에 쿠킹 skeletal 메시 자산이 없어 최종 화면 단계로 미룬다(RS12d3의 컴포넌트 경로 run과 같은 사유 — 개정 83). CX8b3 Sandbox 장면 W는 렌더러 API(`clothSections`·`clothUpdates`)로 GPU 결과를 CPU 참조와 대조한다(렌더러 38.5e절 세부 RS12e3). 컴포넌트 → 갱신 변환은 위 단위 시험이 덮는다.
