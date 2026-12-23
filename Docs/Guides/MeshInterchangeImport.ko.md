# USD·glTF 메시 임포트

`UsdImporter`와 `GltfImporter`는 에디터 데이터가 있는 타깃에서 기본 활성화되는 Developer 플러그인이다. 에디터의 Import와 Commandlet이 같은 규칙으로 LOD 0을 가진 메시를 만든다. 임포터 이름을 주지 않으면 파일 내용으로 정한다: 스킨이 있으면 SkeletalMesh, 없으면 StaticMesh다. glTF는 메시를 단 노드의 skin, USD는 Skeleton prim이나 `skel:skeleton` 관계를 본다. `--importer=`로 이름을 주면 그대로 쓴다.

```text
RocksCommandlet asset-import /Game/Props/Panel Sources/Panel.usda
RocksCommandlet asset-import /Game/Props/Chair Sources/Chair.glb
RocksCommandlet asset-import /Game/Actors/Rig Sources/Rig.usda
RocksCommandlet asset-import /Game/Actors/Hero Sources/Hero.glb
RocksCommandlet asset-reimport /Game/Actors/Hero
```

문서가 가리키는 외부 파일(glTF buffer·image, USD 텍스처)은 문서 옆에서 자동으로 찾는다. buffer가 없으면 임포트가 실패하고, 그림이 없으면 텍스처 없는 머티리얼을 만들고 `MissingSourceIgnored` 경고를 남긴다. 다른 자리의 파일을 쓰려면 소스 역할로 지정한다. glTF의 번호는 문서의 buffers와 images 배열 인덱스다. USDA의 image 번호는 지원하는 셰이더에서 처음 등장하는 고유 파일 경로 순서로 0부터 부여한다. 문서가 가리키지 않는 역할을 주면 거부한다. 재임포트는 문서가 지금 가리키는 파일을 먼저 쓰고, 문서 옆에 없으면 기록한 파일을 쓴다. 그 파일의 이름이 문서와 다르면 `RecordedSourceUsed` 경고를 남긴다. 재임포트 때 그림이 잠시 없으면 기록과 텍스처는 그대로 두므로, 파일을 되돌리고 다시 재임포트하면 된다. 새 파일로 바꾸는 재임포트는 새 파일 옆에서만 찾는다.

```text
RocksCommandlet asset-import /Game/Props/Lamp --importer=gltf_static_mesh --source.source=Sources/Lamp.gltf --source.buffer:0=Sources/Lamp.bin --source.image:0=Sources/Albedo.png
RocksCommandlet asset-import /Game/Props/Wall --importer=usd_static_mesh --source.source=Sources/Wall.usda --source.image:0=Sources/Stone.png
```

| 항목 | glTF 2.0 | USD |
| --- | --- | --- |
| 입력 | JSON glTF·GLB, 내장 bufferView·Base64·외부 버퍼와 이미지 | 단일 USDA 텍스트 레이어와 외부 이미지. ASCII `.usd`도 가능 |
| 기하 | 정적 메시 한 개의 삼각형 primitive, indexed·non-indexed. 노드의 전역 변환을 정점에 굽고 센티미터로 변환. 축은 UE와 같은 `(x, z, y)` — 파일의 +X가 엔진 앞 | Mesh 한 개의 삼각형·사각형, 축(UE와 같음: Y 위 `(x, z, y)`, Z 위 `(x, -y, z)`)·단위·면 방향과 코너 법선. 사각형은 삼각분할 |
| UV·정점 속성 | 최대 8개 UV 채널, 법선·탄젠트와 부호·COLOR_0. 법선 없는 primitive는 평면 법선. 노멀 맵은 `flipGreenChannel`을 켬. 텍스처별 UV 번호 보존 | st 계열 UV와 별도 indices, constant·uniform·vertex·varying·faceVarying 보간. 면 코너 UV와 이미지 상하 방향 변환 |
| 표면과 슬롯 | primitive별 metallic-roughness PBR. 기본색, 금속·거칠기, AO, 법선, 발광, 알파, 양면 속성 | 메시·조상 바인딩과 face GeomSubset. USD Preview Surface 상수와 UVTexture·PrimvarReader 연결, 채널 선택, 색 공간과 래핑 |
| 스킨 | 부모 우선 재배열, 역바인드와 정점당 최대 12개 영향. 동일 부모·로컬 배치이고 동일한 본과 역바인드를 공유하는 부분 스킨은 한 메시로 조합. 루트 관절의 부모 전역 변환을 정점과 루트 본에 적용하고 스킨 메시 노드 자신의 변환은 무시 | Skeleton 한 개. bindTransforms, 절대 skel:skeleton 관계, 선택적 joint 재매핑, geomBindTransform, vertex·constant 가중치 |
| 모션 | 스킨 임포트의 LINEAR 이동·회전·배율을 본별로 60 Hz 표본화. 회전은 구면 보간하며 마지막 표본은 원본 끝 자세를 사용. 루트 본은 장면 전역 변환 | 바인드 자세만 변환. SkelAnimation 시간 샘플 미지원 |

메시 슬롯은 생성된 Material을 참조하고 그래프는 Texture2D를 참조한다. 색·발광과 선형 마스크·법선이 같은 이미지를 사용하면 용도별 텍스처를 만든다. 스킨 메시는 `_Skeleton`, glTF 클립은 원본 배열 순서로 `_Animation_0` 등의 보조 출력을 갖는다. 각 클립은 같은 임포트의 Skeleton을 참조한다.

## 표현 한계

- 정적 glTF는 장면 인스턴스를 만들지 않는다. 메시를 참조하는 노드의 변환을 정점에 굽고, 변환이 다른 노드가 여럿이면 첫 노드만 쓰며 경고한다. 버전 2로 들여온 에셋은 재임포트하면 수직축으로 90도 돌아가므로 배치도 함께 확인한다. 원본에 법선 없는 primitive가 있었다면 LOD 빌드 설정의 `recomputeNormals`가 켜진 채 보존되므로 끄거나 새로 임포트한다. 스킨 메시의 클립은 고정 표본 사이에서 원곡선과 차이가 생길 수 있고, 클립 길이는 최대 한 표본 간격만큼 올림된다. STEP·CUBICSPLINE, 모프, sparse accessor, 필수 확장, 재질 확장과 UV 변환은 지원 범위 밖이다. 텍스처 필터는 Rocks의 단일 필터 설정으로 변환하므로 별도로 지정한 축소·확대 필터를 정확히 재현하지 못할 수 있다.
- USD는 일반 씬 합성, USDC·USDZ, 다중 메시, 임의 Xform 변환, subdivision 평가, 해석식 Sphere·Cube·Capsule 등의 자동 테셀레이션을 지원하지 않는다. subdivisionScheme을 생략하면 작성된 제어 메시를 쓰고, 명시한 경우 none을 받는다. 기본 도형은 원본에서 Polygon Mesh로 변환해 내보낼 수 있다.
- USD 셰이딩은 지원하는 Preview Surface 연결에 한정한다. MaterialX·MDL·임의 셰이더 그래프, Transform2d, UDIM은 지원하지 않는다. 광원·환경·톤매핑에 따라서도 Sandbox의 외형은 원본 뷰어와 달라질 수 있다.

## 검증

`python Extras/MeshImport/test_import.py <RocksCommandlet>`은 일곱 종류의 원본을 임포트하고 재임포트한다. 스킨과 클립의 Skeleton 참조, 본별 표본 크기, 실패 시 패키지 보존도 확인한다. `python Extras/MeshImport/test_appearance.py <RocksCommandlet> --cook`은 두 포맷의 복수 재질, 텍스처 픽셀 해시, UV 채널 수, 실제 표면 그래프 연결, 재임포트, 외부 그림 자동 찾기와 없는 그림, Windows 쿠킹을 검사한다.

Sandbox에서 쿠킹된 StaticMesh는 `--preview-mesh <AssetId>`로 선택한다. 선택적으로 `--preview-placement x y z pitch yaw roll scale`로 배치한다. 이 경로는 정적 메시용이다. 스킨 임포트 결과의 AnimationClip 재생은 별도의 런타임 검증이 필요하다.
