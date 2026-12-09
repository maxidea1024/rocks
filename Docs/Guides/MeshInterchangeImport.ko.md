# USD·glTF 메시 임포트

`UsdImporter`와 `GltfImporter`는 에디터 데이터가 있는 타깃에서 기본 활성화되는 Developer 플러그인이다. Commandlet에서 확장자로 선택하면 LOD 0을 가진 StaticMesh를 만든다. 스킨을 가져올 때는 임포터 이름을 지정한다.

```text
RocksCommandlet asset-import /Game/Props/Panel Sources/Panel.usda
RocksCommandlet asset-import /Game/Props/Chair Sources/Chair.glb
RocksCommandlet asset-import /Game/Actors/Rig Sources/Rig.usda --importer=usd_skeletal_mesh
RocksCommandlet asset-import /Game/Actors/Hero Sources/Hero.glb --importer=gltf_skeletal_mesh
RocksCommandlet asset-reimport /Game/Actors/Hero
```

외부 파일은 소스 역할로 지정한다. glTF의 번호는 문서의 buffers와 images 배열 인덱스다. USDA의 image 번호는 지원하는 셰이더에서 처음 등장하는 고유 파일 경로 순서로 0부터 부여한다. 재임포트는 등록한 소스의 파일과 해시를 사용한다.

```text
RocksCommandlet asset-import /Game/Props/Lamp --importer=gltf_static_mesh --source.source=Sources/Lamp.gltf --source.buffer:0=Sources/Lamp.bin --source.image:0=Sources/Albedo.png
RocksCommandlet asset-import /Game/Props/Wall --importer=usd_static_mesh --source.source=Sources/Wall.usda --source.image:0=Sources/Stone.png
```

| 항목 | glTF 2.0 | USD |
| --- | --- | --- |
| 입력 | JSON glTF·GLB, 내장 bufferView·Base64·명시한 외부 버퍼와 이미지 | 단일 USDA 텍스트 레이어와 명시한 외부 이미지. ASCII `.usd`도 가능 |
| 기하 | 정적 메시 한 개의 삼각형 primitive, indexed·non-indexed, 메시 로컬 좌표에서 센티미터로 변환 | Mesh 한 개의 삼각형·사각형, 축·단위·면 방향과 코너 법선. 사각형은 삼각분할 |
| UV·정점 속성 | 최대 8개 UV 채널, 법선·탄젠트와 부호·COLOR_0. 텍스처별 UV 번호 보존 | st 계열 UV와 별도 indices, constant·uniform·vertex·varying·faceVarying 보간. 면 코너 UV와 이미지 상하 방향 변환 |
| 표면과 슬롯 | primitive별 metallic-roughness PBR. 기본색, 금속·거칠기, AO, 법선, 발광, 알파, 양면 속성 | 메시·조상 바인딩과 face GeomSubset. USD Preview Surface 상수와 UVTexture·PrimvarReader 연결, 채널 선택, 색 공간과 래핑 |
| 스킨 | 부모 우선 재배열, 역바인드와 정점당 최대 12개 영향. 동일 부모·로컬 배치이고 동일한 본과 역바인드를 공유하는 부분 스킨은 한 메시로 조합 | Skeleton 한 개. bindTransforms, 절대 skel:skeleton 관계, 선택적 joint 재매핑, geomBindTransform, vertex·constant 가중치 |
| 모션 | 스킨 임포트의 LINEAR 이동·회전·배율을 본별로 60 Hz 표본화. 회전은 구면 보간하며 마지막 표본은 원본 끝 자세를 사용. 기본 가중치가 0인 단일 스킨 노드의 이름 있는 POSITION·NORMAL 모프와 LINEAR·STEP 가중치 커브도 변환 | 바인드 자세만 변환. SkelAnimation 시간 샘플 미지원 |

메시 슬롯은 생성된 Material을 참조하고 그래프는 Texture2D를 참조한다. 색·발광과 선형 마스크·법선이 같은 이미지를 사용하면 용도별 텍스처를 만든다. 스킨 메시는 `_Skeleton`, glTF 클립은 원본 배열 순서로 `_Animation_0` 등의 보조 출력을 갖는다. 각 클립은 같은 임포트의 Skeleton을 참조한다.

## 표현 한계

- 정적 glTF는 장면 인스턴스·노드 배치를 생성하지 않는다. 배치 시 원본 노드 변환을 적용해야 한다. 스킨 메시의 클립은 고정 표본 사이에서 원곡선과 차이가 생길 수 있고, 클립 길이는 최대 한 표본 간격만큼 올림된다. 본 트랙 STEP·CUBICSPLINE, 모프의 CUBICSPLINE·TANGENT와 정적 메시 모프, sparse accessor, 필수 확장, 재질 확장과 UV 변환은 지원 범위 밖이다. 텍스처 필터는 Rocks의 단일 필터 설정으로 변환하므로 별도로 지정한 축소·확대 필터를 정확히 재현하지 못할 수 있다.
- USD는 일반 씬 합성, USDC·USDZ, 다중 메시, 임의 Xform 변환, subdivision 평가, 해석식 Sphere·Cube·Capsule 등의 자동 테셀레이션을 지원하지 않는다. subdivisionScheme을 생략하면 작성된 제어 메시를 쓰고, 명시한 경우 none을 받는다. 기본 도형은 원본에서 Polygon Mesh로 변환해 내보낼 수 있다.
- USD 셰이딩은 지원하는 Preview Surface 연결에 한정한다. MaterialX·MDL·임의 셰이더 그래프, Transform2d, UDIM은 지원하지 않는다. 광원·환경·톤매핑에 따라서도 Sandbox의 외형은 원본 뷰어와 달라질 수 있다.

## 검증

`python Extras/MeshImport/test_import.py <RocksCommandlet>`은 여섯 종류의 원본을 임포트하고 재임포트한다. 스킨과 클립의 Skeleton 참조, 본별 표본 크기, 실패 시 패키지 보존도 확인한다. `python Extras/MeshImport/test_appearance.py <RocksCommandlet> --cook`은 두 포맷의 복수 재질, 텍스처 픽셀 해시, UV 채널 수, 실제 표면 그래프 연결, 재임포트 및 Windows 쿠킹을 검사한다.

Sandbox에서 쿠킹된 StaticMesh는 `--preview-mesh <AssetId>`로 선택한다. 선택적으로 `--preview-placement x y z pitch yaw roll scale`로 배치한다. 쿠킹된 SkeletalMesh와 AnimationClip을 함께 확인할 때는 `--preview-animation <ClipAssetId>`도 지정한다. Sandbox는 단일 클립을 반복 재생하며, 본 행렬로 LOD 0 정점을 CPU에서 변형해 렌더 버퍼에 올린다. CPU 변형은 LOD 0에서 모프의 위치·법선 변화량을 더한 뒤 본 행렬을 적용한다. 다른 렌더 LOD는 지원하지 않는다.

`--preview-scene <AssetId> x y z pitch yaw roll scale`을 지정하면 회랑 같은 정적 메시를 배경으로 둘 수 있다. `--camera-path atrium`은 전경, 인물 트래킹, 역방향 전경, 후퇴를 컷으로 잇는 30초 카메라 루프다. 컷이 바뀌면 이전 프레임의 렌더 이력을 끊는다. 노출을 고정해 조명이 있는 바닥과 어두운 배너 사이를 이동할 때 밝기가 튀지 않게 한다. 카메라 위치와 시선은 캐릭터 배치점 기준이며 구간마다 화각이 변한다. 회랑 프리뷰에서는 캐릭터의 동적 그림자와 전용 스폿 광원을 켜고, 캐릭터를 둘러보는 구간에는 보조 방향광을 부드럽게 올린다. `--preview-walk <ClipAssetId>`를 추가하면 기본 클립으로 대기하다가 Walk 클립에 맞춰 짧게 왕복한다. 클립이 바뀔 때는 이전 클립과 새 클립을 함께 재생하며 0.4초 동안 포즈를 블렌딩한다.

`--camera-path portrait`는 캐릭터를 가까이 잡는 12초 경로다. 배치점은 캐릭터 발밑을 기준으로 한다. 표정 커브를 확인하려면 얼굴이 정면을 향하는 대기 클립을 고른다.

`--camera-path atrium-cast`는 배경과 애니메이션이 있는 주인공에 더해 동행 메시 2~12개를 보여준다. 동행이 4개 이상이면 각 인물의 컷을 4초씩 추가하고 중앙 통로에서 화면을 잡는다. `--preview-focus-animation`을 함께 지정하면 시선이 닿는 인물 주변만 재생하고 먼 인물은 마지막 포즈를 유지한다. `--preview-companion <mesh-id> <clip-id|-> x y z pitch yaw roll scale start-seconds`에서 클립 자리에 `-`를 지정하면 정적 메시를 배치한다. 정적 메시의 시작 시간은 `0`을 넣는다.

glTF 재질의 `extras.rocksToon` 객체를 지정하면 기본색 텍스처에 두 음영 색과 림을 적용하는 Rocks 툰 재질을 생성한다. `shade`, `deepShade`, `rimColor`는 선형 RGB다. `direction`은 월드 축의 조명 방향 벡터다. `bands`는 밝은 단계·어두운 단계 경계와 전이 폭이고, `rim`은 시작점·폭·세기다. 각 항목은 수치 3개다. Unity Toon Shader의 재질 값으로 색과 단계를 옮길 수 있다. 이 경로의 툰 명암은 지정한 방향으로 계산하며 Unity의 외곽선·MatCap·다중 광원 응답과 재질 패스는 지원하지 않는다.
