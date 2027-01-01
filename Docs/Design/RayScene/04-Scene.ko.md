# 4. 장면

## 4.1 하위 가속 구조(`RayGeometryCache`)

- 열쇠는 렌더 메시 handle이다(RYD15). 메시 내용이 바뀌면 handle이 바뀌므로 revision을 따로 두지 않는다. 장면들이 캐시 하나를 함께 쓴다.
- 인스턴스 선별을 통과한 메시만 요청된다. 요청되지 않은 채 120프레임이 지나면 놓는다. 렌더 메시가 회수되면 바로 놓는다.
- 프레임마다 빌드하는 삼각형 수에 상한이 있다(`render.ray_scene.build_triangles_per_frame`, 기본 2,000,000). 상한을 넘은 것은 다음 프레임으로 미루고, 그동안 그 인스턴스는 장면에 없다. 메시 하나가 상한보다 커도 그 프레임의 첫 빌드면 빌드한다.
- 저장소는 16 MB 덩어리에서 256 byte 단위로 나눠 준다(UE와 같은 크기). 덩어리보다 큰 구조는 자기 버퍼를 갖는다. 빈 덩어리는 놓는다.
- 위치 stream이 Float3이 아니거나 삼각형이 없는 메시, 정점·index 버퍼를 장치가 빌드 입력으로 받지 않는 메시는 장면에 넣지 않고 까닭을 메시마다 한 번 알린다. 버퍼가 아직 올라오지 않은 메시는 기다린다.
- 움직이는 표면(skinned, WPO)은 인스턴스마다 BLAS를 갖고 프레임마다 갱신한다(4.7절). 스플라인 메시도 인스턴스마다 BLAS를 갖고 곡선이 바뀔 때 갱신한다(4.10절). 지형은 view마다 자기 BLAS를 갖고 모양이 바뀔 때 갱신한다(4.8절). 입자는 장면에 없다.

## 4.2 삼각형 테이블과 지오메트리 테이블

- `RayTriangles`: 삼각형마다 uint32 하나. local 공간 면 법선(앞면의 바깥 방향)을 8면체로 16 + 16 bit에 담는다. 넓이가 0인 삼각형은 +Z다. BLAS를 빌드하는 pass 앞에서 compute 셰이더 `RayTriangleBuild.rsf`가 정점·index 버퍼로 채운다. 모든 메시가 버퍼 하나를 나눠 쓰고, 모자라면 두 배로 늘리며 옛 내용을 복사한다.
- `RayGeometries`: 장면마다 하나이고 (인스턴스, 삼각형이 있는 구획)마다 `RayGeometryRecord`(16 byte)다: 첫 삼각형, 구획 flag(마스크 1, 양면 2, 그림자 4, 반투명 8, 뺀 구획 16, 물 32, 데칼 없음 64, 표면 아래 산란 128)와 위 24 bit의 묶음 번호 + 1(8.3.1절, 0은 묶음 없음), 구획 번호, 불투명도 테이블의 자리(8.2절). 인스턴스의 기록은 이어져 있다.
- 셰이더는 히트의 `InstanceContributionToHitGroupIndex`와 `GeometryIndex`를 더해 `RayGeometries`를 읽고, 그 첫 삼각형에 `PrimitiveIndex`를 더해 `RayTriangles`를 읽는다. GPU Scene 행은 `InstanceID`다.
- 기록 자리가 24 bit를 넘으면 그 인스턴스는 장면에 넣지 않고 경고를 한 번 남긴다. GPU Scene 행의 상한은 24 bit보다 작다.

## 4.3 인스턴스 모으기

1. 렌더 장면의 정적 메시와 skinned 메시, 인스턴스 묶음(4.9절), 스플라인 메시(4.10절)를 돈다. view 절두체 밖도 든다. 광선은 화면 밖을 본다.
2. 가려낸다(RYD11). 카메라에서 경계 상자까지의 거리로 판정한다. 최소 그리기 거리와 최대 그리기 거리도 지킨다.
3. BLAS를 요청한다. 이번 프레임까지 빌드된 메시의 인스턴스만 TLAS에 넣는다. 같은 프레임에 빌드한 것도 든다.
4. 마스크와 flag를 정한다(1.4절). 양면 머티리얼이 있으면 면 가리기를 끈다. 앞면은 반시계이고, 거울상으로 휜 스플라인 메시만 시계 방향이다(RYD18).
5. CPU 서술자(16 byte — `RayInstance`의 뒤 네 word와 같다: GPU Scene 행과 마스크, 첫 기록과 flag, BLAS 주소)를 올리고 compute `RayInstanceFill.rsf`가 GPU Scene의 변환을 붙여 `RayInstance`로 채운다. 위치는 카메라에 상대적인 값으로 바꾼다.

TLAS의 저장소·scratch·인스턴스 버퍼는 그래프 풀의 버퍼다. 인스턴스 수를 8192의 배수로 올린 크기로 잡으므로 수가 조금 바뀌어도 같은 버퍼를 다시 쓴다. TLAS는 view마다 프레임마다 처음부터 빌드한다.

## 4.4 프레임 안의 자리

GPU Scene 갱신 → morph와 천 → 움직이는 정점과 지형 → 삼각형 테이블 → BLAS 빌드와 갱신 → 불투명도 테이블 → 인스턴스 채우기 → TLAS 빌드 → 이것을 읽는 첫 pass(Radia의 직접광 그림자) 순서다. 모두 렌더 그래프의 compute pass다. TLAS를 읽는 pass가 없으면 그래프가 인스턴스 채우기와 TLAS 빌드를 잘라낸다. BLAS와 삼각형 테이블은 프레임을 넘어 살므로 자르지 않는다. 거리장·Radia와 같이 장면이 필요한 view가 300프레임 동안 없으면 모두 놓는다.

## 4.5 CVar

| 이름 | 기본 | 뜻 |
| --- | --- | --- |
| `render.ray_scene.enabled` | true | 거짓이면 모든 기능이 거리장 추적으로 간다 |
| `render.ray_scene.culling_radius` | 30000 | 이 거리(cm) 밖은 입체각으로 가린다 |
| `render.ray_scene.culling_angle` | 1.0 | 이 각(도)보다 작게 보이는 인스턴스를 뺀다. 0이면 각으로 가리지 않는다 |
| `render.ray_scene.build_triangles_per_frame` | 2000000 | 프레임마다 빌드하는 삼각형의 상한 |
| `render.ray_scene.fast_build` | false | TLAS를 `PreferFastBuild`로 빌드 |
| `render.ray_scene.skinned_meshes` | true | 거짓이면 skinned 메시를 넣지 않는다 |
| `render.ray_scene.wpo` | 1 | 켜진 WPO가 있는 정적 메시와 스플라인 메시: 0 넣지 않음, 1 변위를 평가, 2 변위 없는 모양 |
| `render.ray_scene.wpo_radius` | 12000 | 카메라에서 이 거리(cm)에 경계 구의 반지름을 더한 것보다 멀면 변위 없는 모양을 쓴다. 0이면 거리로 가르지 않는다 |
| `render.ray_scene.instanced_meshes` | true | 거짓이면 인스턴스 묶음을 넣지 않는다 |
| `render.ray_scene.spline_meshes` | true | 거짓이면 스플라인 메시를 넣지 않는다 |
| `render.ray_scene.terrain` | true | 거짓이면 지형을 넣지 않는다 |
| `render.ray_scene.terrain_lod_bias` | 0 | 화면의 LOD에 더하는 값. 클수록 거칠고 싸다. 마지막 LOD에서 멈춘다 |
| `render.ray_scene.terrain_wpo_lod` | 0 | 이 LOD까지는 WPO가 있는 지형의 정점을 프레임마다 다시 쓴다. −1이면 모양이 바뀔 때만 쓴다 |
| `render.ray_scene.opacity.enabled` | true | 거짓이면 마스크 구획을 구멍 없는 면으로 본다 |
| `render.ray_scene.opacity.memory_megabytes` | 64 | 불투명도 테이블 모두의 상한 |
| `render.ray_scene.opacity.evaluations_per_frame` | 2000000 | 프레임마다 평가하는 작은 삼각형의 상한 |

통계는 `RaySceneStats`(BLAS 수, 저장소 byte, 이번 프레임의 빌드 수와 삼각형 수, 갱신 수와 삼각형 수, 인스턴스 수, 가려낸 수, 미룬 수, 불투명도 테이블의 수와 아직 다 구하지 않은 수, byte)로 낸다.

## 4.6 시각화

`ViewDesc::raySceneVisualization`(에디터 메뉴 "Ray Scene Visualization")이 카메라 광선을 TLAS에 쏘아 맞은 자리의 값으로 장면 색을 덮는다. 켜면 광선 추적 장면을 만든다. 추적은 `RaySceneVisualize.rsf`, 덮기는 거리장 시각화의 셰이더(37.5d절)를 쓴다.

| 값 | 이름 | 색 |
| --- | --- | --- |
| 1 | `Normals` | 맞은 삼각형의 world 법선 × 0.5 + 0.5. 광선 쪽으로 돌리지 않는다 |
| 2 | `Instances` | GPU Scene 행마다의 색 |
| 3 | `Triangles` | 삼각형마다의 색 |
| 4 | `Distance` | 거리 ÷ (거리 + 1000 cm)의 회색 |
| 5 | `Masks` | 구획의 종류: 불투명 회색, 마스크 초록, 반투명 파랑. 뒷면은 빨강을 섞는다 |
| 6–10 | `SurfaceDiffuse`, `SurfaceSpecular`, `SurfaceRoughness`, `SurfaceNormal`, `SurfaceEmissive` | 히트에서 평가한 표면의 값(8.3.5절). 표면이 없으면 자홍색이다 |

못 맞은 자리는 검정이다. 장면 색은 pre-exposure를 곱한 값이므로 색을 그대로 적으면 노출과 상관없이 같은 밝기로 보인다(37.5j절의 조명이 아닌 종류와 같다). 이 그림은 `RayGeometries`와 `RayTriangles`도 함께 읽으므로 장면 테이블의 시험을 겸한다.

## 4.7 움직이는 표면

RT5a의 대상은 skinned 메시(morph와 천을 포함)와 켜진 WPO가 있는 정적 메시다.

1. **고르기.** `RaySceneInstances`가 행마다 정한다. skinned 행은 늘 자기 BLAS를 쓴다. 정적 메시 행은 켜진 WPO(`RenderScene::WorldOffsetActive`)가 있고 `render.ray_scene.wpo`가 1이고 어느 view에서든 `wpo_radius` 안이면 자기 BLAS를 쓰고, 아니면 메시의 BLAS를 쓴다. 구획 기록이 행마다 하나이므로 view마다 다르게 정하지 않는다.
2. **요청.** `RayGeometryCache::RequestDeformed`가 행의 칸을 준다. 메시가 바뀌면(LOD) 옛 칸을 바로 놓고 새 칸을 잡는다. 행이 사라지거나 정적 BLAS로 돌아가면 4.1절처럼 120프레임 뒤에 놓는다. 빌드된 칸은 그 프레임의 갱신 목록에 든다.
3. **정점.** `RendererGpu`가 `RayVertexDeformer`를 구현한다. 구획마다 평가할 머티리얼을 정한다. 구획의 머티리얼이 WPO를 쓰고 셰이더가 있으면 그 머티리얼, 아니면 엔진 기본 머티리얼이다. 엔진 기본 머티리얼의 셰이더는 skin만 계산한다. 같은 머티리얼로 평가하는 구획들은 정점 한 벌을 나눠 쓴다. 천 구획은 자기 정점 구간만 따로 쓴다.
4. **버퍼.** 한 벌은 메시 정점 수 × 12 byte다. 그래프의 임시 버퍼 하나에 64 MB까지 이어 담고, 넘으면 다음 버퍼로 간다. 구획마다의 시작 byte가 BLAS와 삼각형 테이블의 정점 주소가 된다.
5. **삼각형 테이블과 BLAS.** 갱신하는 프레임마다 면 법선도 다시 쓴다. 빌드와 갱신은 같은 명령 묶음에 든다.
6. **TLAS.** 이번 프레임에 정점을 쓴 BLAS만 넣는다(RYD27).

셰이더 `RayVertexDeform.rsf`의 입력은 다음과 같다.

| 입력 | 내용 |
| --- | --- |
| `rayDeformVertices` | 메시의 정점 stream이 든 버퍼(raw). 쿠킹한 메시의 stream은 모두 버퍼 하나에 있다. 그렇지 않은 메시는 광선 추적에 넣지 않고 까닭을 한 번 알린다 |
| `rayDeformRecords` | dispatch마다 `uint4` 일곱(`Shared/RaySceneLayout.h`): GPU Scene 행, 첫 정점, 정점 수, 첫 정점을 쓸 byte. 그 뒤 location 열둘의 시작 byte와 간격·형식 |
| `MeshDraw` | 래스터와 같은 뜻의 `texCoordCount`, `vertexInputRecord`. 인스턴스 목록과 그리기 flag는 이 셰이더에 뜻이 없으므로 `drawFlags`가 기록의 번호다 |
| 장면 자원 | 메시 pass와 같은 `MeshPassParameters`(GPU Scene, skin 자료, morph 변화량, 천 결과) |
| 공유 상수 | 첫 view의 `View`, `Scene`, `SkyLight`. 다른 공유 상수를 읽는 머티리얼은 엔진 기본 머티리얼로 평가하고 한 번 알린다 |

- 메시에 없는 stream은 래스터의 공용 기본 stream과 같은 값이다(색은 흰색, UV와 둘째 영향은 0). UV 쌍이 모자라면 마지막 쌍을 되풀이한다.
- WPO가 유한하지 않으면 그 정점은 변위 없는 위치다(UE `MakeFinite`).
- 맞은 표면의 움직임(5.2절)은 인스턴스 변환만 본다. 뼈대와 WPO의 움직임은 들어 있지 않다(UE와 같다).
- 셰이더 타입은 불투명·반투명과 상관없이 WPO를 쓰는 Surface 머티리얼과 엔진 기본 머티리얼에만 있다. 묶음 필수 pass가 아니다. WPO 머티리얼에 없으면(옛 쿠킹) 엔진 기본 머티리얼로 평가하고 머티리얼마다 한 번 알린다.

## 4.8 지형

대상은 렌더 지형 테이블(`RenderTerrainTable`)의 component다. view마다 다음을 한다.

1. **고르기.** 살아 있고 GPU Scene 행과 LOD 칸이 있는 행을 돈다. view 절두체 밖도 든다. 4.3절과 같은 규칙으로 가려낸다(거리, 크기, 최대 그리기 거리). 지형 프레임 자료가 장치 상한을 넘은 프레임에는 지형이 없다(래스터도 그리지 않는다).
2. **LOD.** 그 view의 LOD 블록에서 읽은 값에 `terrain_lod_bias`를 더하고 마지막 LOD에서 자른 정수다. 정점 셰이더도 자기와 이웃의 LOD에 같은 값을 더하므로 이음매의 섞기가 맞는다.
3. **머티리얼.** 그 LOD의 머티리얼을 래스터와 같은 함수(`ChooseMaterial`)로 고른다. 기다리거나 그리지 않는 것은 장면에 없다. 구획 flag와 마스크의 규칙은 메시와 같다(1.4절). 주 화면에 보이지 않는 component는 그림자 bit만 갖는다. 마스크의 구멍은 8.2.5절이다.
4. **요청.** `RayGeometryCache::RequestTerrain`이 (view, 행)의 칸을 준다. LOD가 바뀌면 삼각형 수가 달라지므로 옛 칸을 바로 놓고 새 칸을 잡는다. 지형을 메시보다 먼저 요청한다. 빌드 상한이 모자랄 때 땅이 먼저 생긴다.
   - view의 상태(행마다의 칸과 구획 기록)는 그 view가 마지막으로 광선을 쏜 프레임부터 120프레임 동안 남는다(4.1절의 BLAS와 같은 길이). 한동안 광선을 쏘지 않은 view가 다시 쏘면 있던 BLAS를 이어 쓰고, 모양의 해시가 다른 것만 갱신한다. UE도 view의 상태가 지워질 때만 놓는다(`LandscapeRender.cpp:640–654`). Rocks는 메시의 BLAS와 같은 길이로 끊어 메모리를 돌려받는다. 사라진 행의 기록은 바로 놓는다.
5. **모양의 해시.** 지형 값의 번호(`Revision`), 높이의 번호(`heightmapRevision`), 자기 LOD, 네 이웃과의 경계 LOD(둘 가운데 큰 값), 머티리얼(WPO를 쓸 때)로 만든다. 같으면 갱신 목록에 들지 않고 있던 BLAS를 그대로 쓴다. WPO가 있고 LOD가 `terrain_wpo_lod` 이하이면 해시가 없는 것으로 보고 프레임마다 쓴다.
6. **정점.** `RayVertexDeform.rsf`를 지형 정점 입력으로 컴파일한 것이 쓴다. 정점 셰이더와 같은 함수로 높이를 읽고 LOD를 섞는다. 머티리얼이 WPO를 쓰면 그 머티리얼, 아니면 엔진 기본 머티리얼로 평가한다.
   - 레코드의 첫 `uint4`는 메시와 같다. 그 다음은 (한 변의 정점 수, subsection 수, LOD bias, 0)이고 나머지는 쓰지 않는다.
   - `MeshDraw.instanceListOffset`은 그 view의 LOD 블록의 시작, `vertexInputRecord`는 지형 레코드의 시작이다. 래스터와 같다.
   - heightmap은 dispatch마다 묶는다. 샘플러는 정점 단계와 같은 point·clamp다. 아직 올라오지 않은 heightmap이면 그 component는 기다리고, 실패한 heightmap이면 래스터처럼 검정 텍스처로 쓴다.
7. **index.** `TerrainRayGridCache`가 (한 변의 정점 수, subsection 수)마다 만든다. 정점 차례는 subsection y → x → y → x이고 삼각형은 래스터와 같은 방향이다.

지형에 맞은 광선이 받는 빛은 surface cache의 지형 카드에서 읽는다(Renderer 37.5s절).

## 4.9 인스턴스 묶음

대상은 종류가 `InstancedStaticMesh`인 렌더 장면 행이다(Renderer 55장). 행 하나에 구획 기록 한 벌과 메시의 BLAS 하나를 쓰고, 자리마다 TLAS 인스턴스를 하나씩 넣는다.

1. **고르기.** `render.ray_scene.instanced_meshes`가 켜져 있어야 한다. 행의 그리기 거리는 묶음의 경계 구로 본다(래스터와 같다). 묶음의 크기로는 가리지 않는다.
2. **chunk.** 자리 64개씩 먼저 가린다. chunk 상자까지의 거리가 `culling_radius`보다 멀거나, chunk에서 가장 큰 인스턴스도 `culling_angle`보다 작게 보이거나, 묶음의 그리기 거리 밖이면 그 chunk를 건너뛴다. 가장 큰 인스턴스의 반지름은 chunk 상자와 함께 구해 둔다(`InstanceChunk::largestRadius`). 이 판정은 자리의 판정이 넣을 것을 빼지 않는다.
3. **자리.** 인스턴스의 상자와 구로 4.3절 2의 판정을 한다. 그리기 거리는 묶음의 끝 거리와 최소 거리다. 최소 거리는 끝 거리가 있을 때만 본다(55.5절). fade로 옅어진 인스턴스도 끝 거리까지 넣는다.
4. **GPU Scene 행.** 자리 `s`의 행은 `GpuScene::GroupRowsOf`의 첫 행 + `s`다. 아직 행이 없는 자리(버퍼가 늘기를 기다림)는 넣지 않는다. 히트는 이 행으로 인스턴스의 변환, random, custom data를 읽는다.
5. **WPO.** 묶음은 늘 변위 없는 모양이다. UE의 기본(`InstancedStaticMeshes.EvaluateWPO` 0)과 같다. 켰을 때 UE가 쓰는 방식(대표 인스턴스 몇 개만 변형해 나머지가 나눠 씀)은 두지 않는다.
6. **불투명도와 히트.** 메시의 테이블과 묶음을 정적 메시와 함께 쓴다. 불투명도 테이블은 이번 적용이 처음 고른 자리의 값으로 평가한다.

경로 추적 view는 그리기 거리 밖의 인스턴스만 뺀다(10.2절).

## 4.10 스플라인 메시

대상은 종류가 `SplineMesh`인 행이다(Renderer 56장). 메시마다 휘어진 모양이 다르므로 행마다 자기 BLAS를 갖는다(4.7절의 길을 쓴다).

1. **고르기.** `render.ray_scene.spline_meshes`가 켜져 있어야 한다. 켜진 WPO가 있으면 정적 메시와 같은 규칙(`render.ray_scene.wpo`, `wpo_radius`)으로 넣지 않거나, 변위를 평가하거나, 변위 없이 휘기만 한다.
2. **모양의 해시.** 셰이더가 읽는 곡선 값(`PackSplineMesh`)으로 만든다. 같으면 정점을 다시 쓰지 않는다(4.8절 5와 같다). WPO를 평가하면 해시가 없고 프레임마다 쓴다. 평가에서 변위 없는 모양으로 바뀌면 한 번 다시 쓴다.
3. **정점.** `RayVertexDeform.rsf`를 스플라인 메시 정점 입력으로 컴파일한 것이 쓴다. 곡선은 GPU Scene 행이 가리키는 값에서 읽는다. WPO를 평가하지 않으면 모든 구획을 엔진 기본 머티리얼로 평가하므로 정점이 한 벌이다.
4. **히트.** 표면은 스플라인 메시 정점 입력으로 평가한다. 곡선은 히트의 GPU Scene 행에서 읽으므로 같은 메시와 머티리얼의 스플라인 메시들이 묶음 하나를 나눠 쓴다. 정적 메시의 묶음과는 나눈다(`RayHitBinKey::splineMesh`).
5. **불투명도.** 메시의 테이블을 정적 메시와 함께 쓴다. 휘어도 UV가 그대로다.
6. **거울상.** 시작 배율의 한 축이 음수이거나 메시의 구간이 거꾸로면(둘 다면 아니다) 휘어진 메시의 앞면이 시계 방향이 된다(`IsSplineMeshStartMirrored`, 래스터의 규칙과 같다). 그런 행은 인스턴스의 `FrontCounterClockwise`를 끄고 삼각형 테이블의 법선을 뒤집는다. UE의 광선 추적은 이 경우를 빠뜨려 안팎이 뒤집힌다.

스플라인 메시는 Radia의 카드가 없다(UE는 Nanite가 아닌 스플라인 메시가 `bVisibleInLumenScene` 거짓이다). 히트의 조명을 쓰지 않는 광선은 스플라인 메시에 맞으면 빛을 더하지 않고 가리기만 한다.

## 4.11 장면에서 빼는 설정

- 컴포넌트의 `visibleInRayTracing`(UE `bVisibleInRayTracing`, 기본 참)을 끄면 그 인스턴스는 광선 추적 장면에 없다. 메시는 렌더 인스턴스의 flag `RenderInstanceNoRayTracing`, 지형은 `TerrainRenderDesc::visibleInRayTracing`으로 온다. 경로 추적에서도 보이지 않는다. 거리장과 Radia 카드, 그림자 맵에는 남는다.
- 메시 섹션의 `castShadow`를 끄면 그 구획은 `RayGeometryCastShadow`가 없어 그림자 광선만 지나간다(UE `MeshBatch.CastRayTracedShadow = CastShadow && Section.bCastShadow`). 경로 추적의 그림자 광선도 같다. 끈 구획과 켠 구획이 섞인 메시는 광선이 구획을 봐야 하므로 non-opaque다.
- 메시 섹션의 `visibleInRayTracing`을 끄거나(UE `Segment.bEnabled`) 섹션을 숨기면 그 구획은 `RayGeometryHidden`이다. 전에는 둘 다 광선에 남았다.
- `RenderInstancePolyteOnly` 행(지형의 Polyte 메시)은 넣지 않는다. 같은 땅을 4.8절이 넣는다. UE도 `ULandscapeNaniteComponent`를 광선 추적에서 뺀다.
- 지형의 풀은 기본으로 뺀다. CVar `terrain.grass.ray_tracing`(UE `r.RayTracing.Geometry.LandscapeGrass`, 기본 0)을 켜면 풀 컴포넌트가 `visibleInRayTracing`을 켠다.
