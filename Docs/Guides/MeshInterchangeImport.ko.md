# USD·glTF 메시 임포트

Commandlet 타깃은 Developer 플러그인 `UsdImporter`와 `GltfImporter`를 사용한다. 확장자로 선택하면 LOD 0을 가진 `StaticMesh`를 만든다. 스킨 메시를 가져올 때는 임포터 이름을 지정한다. 그 경우 주 출력은 `SkeletalMesh`, 보조 출력은 `<에셋 경로>_Skeleton`이며 두 출력은 하나의 재임포트 기록을 공유한다.

```text
RocksCommandlet asset-import /Game/Props/Panel Sources/Panel.usda
RocksCommandlet asset-import /Game/Props/Chair Sources/Chair.glb
RocksCommandlet asset-import /Game/Actors/Rig Sources/Rig.usda --importer=usd_skeletal_mesh
RocksCommandlet asset-import /Game/Actors/Hero Sources/Hero.glb --importer=gltf_skeletal_mesh
RocksCommandlet asset-reimport /Game/Actors/Hero
```

외부 버퍼가 있는 glTF는 문서의 버퍼 번호별로 파일을 지정한다. 에셋 서비스가 각 파일과 해시를 기록하므로 재임포트에도 같은 입력을 쓴다.

```text
RocksCommandlet asset-import /Game/Props/Lamp --importer=gltf_static_mesh --source.source=Sources/Lamp.gltf --source.buffer:0=Sources/Lamp.bin
```

| 항목 | glTF 2.0 | USD |
| --- | --- | --- |
| 입력 | JSON glTF, GLB, Base64 데이터 URI, 명시한 외부 버퍼 | USDA 1.0 텍스트 레이어(`.usda` 또는 ASCII `.usd`) |
| 기하 | 메시 한 개의 삼각형 primitive들. 인덱스 유무, 정점 간격, 위치·법선·첫 UV를 처리한다. | 메시 한 개의 점·삼각형·사각형. 축·단위와 면 방향을 적용한다. |
| 스킨 | 스킨 한 개. joint 배열 순서를 부모 우선으로 재배열하고 역바인드 행렬을 변환한다. 정점당 최대 12개 영향까지 읽는다. | Skeleton 한 개의 부모 우선 joint 경로와 bindTransforms. 메시 또는 가장 가까운 조상의 절대 skel:skeleton 관계, 선택적 skel:joints 재매핑, geomBindTransform, vertex·constant 가중치를 읽는다. |
| 출력 공간 | 메시 로컬 좌표, 센티미터. 장면 노드 배치는 출력 대상 밖이다. | 변환 없는 Scope·Xform·SkelRoot 아래의 메시. 스킨 메시는 바인드 공간을 기준으로 한다. |

재질은 기본 슬롯 한 개를 만들며 glTF의 원본 재질·추가 속성·애니메이션 생략은 경고로 표시한다. 애니메이션 클립, 모프, glTF sparse accessor·필수 확장, USD 외부 레이어 합성·USDC·USDZ·세분 곡면 평가·시간 샘플은 이번 구현 범위 밖이다. USD의 명시적 subdivisionScheme은 none만 받으며 생략된 경우 작성된 제어 메시를 사용한다. USD의 미지원 속성은 변환을 거부한다.

`Extras/MeshImport/test_import.py <RocksCommandlet 실행 파일>`은 임시 프로젝트에서 정적·스킨 에셋의 저장과 재임포트, 손상된 원본에서 기존 패키지 보존을 확인한다.
