# 4. 장면

## 4.1 하위 가속 구조(`RayGeometryCache`)

- 열쇠는 (렌더 메시 handle, LOD, 구획 opaque 표시)다. 메시 내용이 바뀌면 handle이 바뀌므로 revision을 따로 두지 않는다.
- 인스턴스 선별을 통과한 메시만 요청된다. 요청되지 않은 채 120프레임이 지나면 놓는다. 렌더 메시가 회수되면 바로 놓는다.
- 프레임마다 빌드하는 삼각형 수에 상한이 있다(`render.ray_scene.build_triangles_per_frame`, 기본 2,000,000). 상한을 넘은 것은 다음 프레임으로 미루고, 그동안 그 인스턴스는 장면에 없다. 메시 하나가 상한보다 커도 그 프레임의 첫 빌드면 빌드한다.
- 저장소는 16 MB 덩어리에서 나눠 준다(UE와 같은 크기). 큰 구조는 자기 버퍼를 갖는다.
- 움직이는 표면(skinned, WPO)은 인스턴스마다 BLAS를 갖고 프레임마다 갱신한다(RT5). 그 전 단계에서는 skinned 인스턴스가 장면에 없고, WPO 인스턴스는 변위 없는 모양으로 들어간다. 이 한계는 단계 테이블에 적는다.

## 4.2 삼각형 테이블과 지오메트리 테이블

- `RayTriangles`: 삼각형마다 uint32 하나. local 공간 면 법선을 8면체로 16 + 16 bit에 담는다. 넓이가 0인 삼각형은 +Z다. BLAS를 빌드하는 pass 앞에서 compute 셰이더 `RayTriangleBuild.rsf`가 정점·index 버퍼로 채운다.
- `RayGeometries`: 구획마다 `RayGeometryRecord`(16 byte): 첫 삼각형, 구획 flag(마스크, 양면, 그림자, 반투명), 예약 둘.
- 셰이더는 히트의 `InstanceContributionToHitGroupIndex`와 `GeometryIndex`를 더해 `RayGeometries`를 읽고, 그 첫 삼각형에 `PrimitiveIndex`를 더해 `RayTriangles`를 읽는다. GPU Scene 행은 `InstanceID`다.
- 구획 번호가 24 bit를 넘으면 그 메시는 장면에 넣지 않고 경고를 한 번 남긴다.

## 4.3 인스턴스 모으기

1. 렌더 장면의 보이는(숨기지 않은) 메시 인스턴스를 돈다. view 절두체 밖도 든다. 광선은 화면 밖을 본다.
2. 가려낸다(RYD11). 카메라에서 경계 상자까지의 거리로 판정한다. 최소 그리기 거리와 최대 그리기 거리도 지킨다.
3. LOD를 고르고(RYD12) BLAS를 요청한다. 준비되지 않았으면 이번 프레임에서 뺀다.
4. 마스크와 flag를 정한다(1.4절). 양면 머티리얼이 있으면 면 가리기를 끈다. 변환의 행렬식이 음수면 앞면 방향을 뒤집는다.
5. CPU 서술자(GPU Scene 행, BLAS 주소, 마스크, flag, 첫 구획)를 올리고 compute가 `RayInstance`로 채운다.

인스턴스 수는 8192의 배수로 올려 버퍼를 잡는다. 필요한 크기가 절반 아래로 내려가면 줄인다.

## 4.4 프레임 안의 자리

GPU Scene 갱신 → 삼각형 테이블 → BLAS 빌드 → 인스턴스 채우기 → TLAS 빌드 → 이것을 읽는 첫 pass(Radia의 직접광 그림자) 순서다. 모두 렌더 그래프의 compute pass다. 읽는 pass가 없으면 그래프가 잘라내고, 그 프레임은 비용이 없다.

## 4.5 CVar

| 이름 | 기본 | 뜻 |
| --- | --- | --- |
| `render.ray_scene.enabled` | true | 거짓이면 모든 기능이 거리장 추적으로 간다 |
| `render.ray_scene.culling_radius` | 30000 | 이 거리(cm) 밖은 입체각으로 가린다 |
| `render.ray_scene.culling_angle` | 1.0 | 입체각의 한계(도) |
| `render.ray_scene.build_triangles_per_frame` | 2000000 | 프레임마다 빌드하는 삼각형의 상한 |
| `render.ray_scene.fast_build` | false | TLAS를 `PreferFastBuild`로 빌드 |

통계는 `RaySceneStats`(BLAS 수, 저장소 byte, 이번 프레임의 빌드 수와 삼각형 수, 인스턴스 수, 가려낸 수, 미룬 수)로 낸다.
