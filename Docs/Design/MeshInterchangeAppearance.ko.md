# USD·glTF 메시 외형 변환 명세

## 기준과 구현 전 차이

비교 대상은 C:/github/UnrealEngine의 UE 5.8.4, f45729c0b6f0이다. 아래 경로는 그 체크아웃 기준이다. UE 소스는 동작과 데이터 경계를 확인하는 데 사용한다. Rocks는 자체 MeshSource, Texture2D, Material 그래프와 에셋 서비스로 변환한다.

| 대상 | UE에서 확인한 처리 | Rocks의 구현 전 상태 |
| --- | --- | --- |
| glTF 정점·면 | Engine/Plugins/Interchange/Runtime/Source/Parsers/GLTFCore/Private/GLTFMeshFactory.cpp의 ImportPrimitive 및 MaterialIndexToPolygonGroupID에서 UV 세트, 코너 법선·탄젠트·색, primitive의 재질과 polygon group을 처리한다. | 위치·법선·첫 UV만 읽고 모든 삼각형을 한 그룹에 쓴다. |
| glTF 표면 | Engine/Plugins/Interchange/Runtime/Source/Import/Private/Gltf/InterchangeGLTFMaterial.cpp의 SetMap과 MetallicRoughness 분기에서 텍스처, UV 번호·변환, 계수, normal scale, AO strength, 양면과 알파 모드를 구분한다. | 재질을 경고로 생략한다. 이미지와 재질 출력이 없다. |
| USD 코너 및 재질 배정 | Engine/Plugins/Runtime/USDCore/Source/USDUtilities/Private/USDGeomMeshConversion.cpp의 GetUVSetPrimvars, AssemblePrimvarsIntoUVSets, ComputeFlattened, GetMaterialBindSubsets와 ComputeBoundMaterial에서 primvar 인덱스·보간·면별 바인딩을 해석한다. | 점마다 코너 하나를 공유한다. UV 이음매를 표현할 수 없고 Mesh의 미지원 속성에서 임포트가 실패한다. |
| USD 셰이딩 | 같은 디렉터리의 USDShadeConversion.cpp는 surface에서 연결된 UVTexture, Transform2d 및 PrimvarReader를 추적한다. 파일, 래핑, 색 공간, 각 출력 채널의 의미가 변환에 참여한다. | USDA 단일 레이어의 메시와 스켈레톤만 읽는다. Material, Shader, GeomSubset을 읽지 않는다. |
| 스킨과 모션 | InterchangeGltfAnimation.cpp 및 USDImporter/Source/USDSchemas/Private/USDSkelSkeletonTranslator.cpp에서는 스켈레톤 바인딩과 시간에 따른 애니메이션을 별도로 가져온다. USDSchemasModule.cpp는 해석식 기본 도형에도 별도 translator를 등록한다. | 바인드 자세와 정점 가중치를 가진 SkeletalMesh와 Skeleton을 만든다. AnimationClip, USD 해석식 도형, 모프 대상 변환은 별개의 미구현 기능이다. |

## 변환 계약

1. **메시**. glTF의 indexed·non-indexed 삼각형과 primitive별 material을 보존한다. TEXCOORD_n은 Rocks의 최대 8채널까지 번호를 유지한다. 재질이 사용하는 채널이 빠진 입력은 실패한다. USDA의 st 계열 float2/texCoord2f primvar는 constant·uniform·vertex·varying·faceVarying과 별도 indices를 해석한다. 점을 공유해도 코너 UV는 독립적이다. USD는 이미지 상하 방향을 엔진 표본 좌표로 변환한다.
2. **배정**. 같은 원본 재질을 쓰는 면은 한 슬롯을 공유한다. glTF는 primitive, USD는 메시 바인딩과 face GeomSubset의 indices로 배정한다. 삼각분할 뒤에도 부모 면의 슬롯을 유지한다. 기본 슬롯은 원래 재질이 없는 면에 쓴다. 이름이 같은 서로 다른 재질, 범위 밖 인덱스, 겹치는 부분집합을 구별한다.
3. **이미지**. 내장 GLB bufferView, glTF data URI 및 외부 이미지, USD UVTexture 파일을 디코딩해 Texture2D 원본 픽셀·크기·색 공간·주소 모드를 저장한다. 외부 입력은 에셋 서비스에 소스 역할로 기록해 재임포트한다. 컬러·발광은 sRGB, 금속·거칠기·AO·법선은 선형을 기본으로 한다. 같은 파일이라도 읽기 방식이 다르면 별도 설정을 보존한다.
4. **표면**. glTF metallic-roughness의 base color와 alpha, metallic(B), roughness(G), AO(R), emissive 및 normal을 엔진 그래프 입력에 연결한다. 원본 상수와 텍스처의 곱을 보존한다. USD Preview Surface의 diffuseColor, metallic, roughness, emissiveColor, normal, opacity, opacityThreshold를 상수 또는 UVTexture 출력으로 해석한다. RGB와 r/g/b/a 출력을 구별한다. 양면, alpha mask와 blend를 구분한다.
5. **저장**. 메시·재질·텍스처는 같은 임포트의 출력이다. 메시 슬롯은 실제 Material을, Material 그래프는 실제 Texture2D를 참조한다. 원본 파서의 포인터·뷰는 출력에 남기지 않는다. 재임포트에서 출력 키와 ID의 안정성, 실패 시 이전 패키지 보존을 검증한다.
6. **손실의 표시**. 지원 밖의 셰이더·필수 확장·UV 매핑을 기본 재질로 바꾸고 성공 처리하지 않는다. 미지원 입력은 원인과 지원 범위를 기록한다. 일반적인 USD 레이어 합성·USDC·USDZ, MaterialX·MDL·임의 셰이더, glTF 재질 확장, 여러 메시가 있는 씬, 애니메이션 재생의 지원 여부는 기본 PBR 지원과 별개다.

## 인수 검증

- 비대칭 픽셀 패턴과 UV 이음매로 상하 방향, 인덱스, 채널 선택을 검사한다. 동일 점에 서로 다른 코너 UV가 저장돼야 한다.
- 두 재질·두 면 이상인 원본에서 섹션별 슬롯과 하드 참조를 다시 연다. MASK/BLEND, BaseColor, 금속·거칠기의 서로 다른 채널, UV 세트와 색 공간을 검사한다. 단순 패키지 생성만으로 외형 검증을 통과 처리하지 않는다.
- 원본 재질·이미지가 있는 정적·스킨 모델을 Commandlet으로 저장하고 재임포트한다. 원본 치환, 누락 이미지, 범위 밖 UV·면 인덱스, 읽기 실패 시 출력 보존을 포함한다.
- 빌드, 데이터 대조, 뷰포트 렌더링은 따로 기록한다. 화면을 비교하지 않은 경우 시각적 일치를 보장하지 않는다. 실제 지원·제약과 실행 예는 Docs/Guides/MeshInterchangeImport.ko.md에 기록한다.

## glTF 스켈레탈 클립 변환

스킨 임포터는 같은 파일의 본 이동·회전·배율을 Skeleton을 참조하는 AnimationClip 보조 출력으로 저장한다. glTF 노드의 로컬 기본 TRS와 부모 체인을 평가하고, 루트 본은 메시 인스턴스 기준 공간으로 옮긴다. 원본 초 단위 키는 엔진의 등간격 트랙으로 표본화한다. LINEAR의 회전은 구면 보간한다. 표본 간 원본 곡선과의 차이, 지원하는 보간 형태, USD 시간 샘플의 범위는 가이드에 적는다. 클립 수·트랙·시작과 끝의 자세, 재임포트 후 Skeleton 참조와 실제 쿠킹을 검사한다.

## 실제 에셋 대조 결과

- Crytek Sponza의 Khronos glTF 배포본을 원본 JSON·버퍼 한 개·이미지 69개로 임포트했다. 103개 primitive에서 삼각형 262,267개, 재질 슬롯 25개를 만들었고 Windows 쿠킹 매니페스트에서 엔진 기본 에셋을 포함한 96개 항목을 확인했다. D3D12 Sandbox에서 회랑을 렌더링했다. 해당 캡처에서는 엔진 셰이더 라이브러리에 스크린 공간 AO 셰이더가 없어 그 패스를 생략했다. GI 정확도는 측정하지 않았다.
- Mixamo Vanguard의 원본 Soldier.glb는 본 49개의 몸과 두 본을 공유하는 바이저로 구성된다. 두 부분과 원본 재질 두 개, 스켈레톤 한 개, 클립 네 개를 임포트했다. Idle 26프레임에서 저장된 49개 본의 로컬 행렬을 원본 glTF에서 독립적으로 계산한 값과 대조했다. 행렬 성분의 최대 절대 오차는 0.000214였다. Sandbox의 외형 캡처는 Idle 0.43초에 포즈를 고정한 별도 정적 메시로 촬영했다. 같은 포즈를 GLB와 USDA Mesh로 각각 저장해 임포트한 뒤 같은 카메라에서 확인했다. USDA에는 두 면 그룹의 Preview Surface, 색·법선 텍스처와 7개 UV 세트를 작성했다.
- Fox, CesiumMan, RiggedFigure, RiggedSimple, BrainStem과 Vanguard를 재임포트한 뒤 클립 11개에서 참조하는 스켈레톤, 본별 트랙 수·크기를 검사했다. Windows 쿠킹 후 11개를 각각 `asset-load-cooked`로 열었다. 런타임 스킨 변형·재생의 화면 비교는 후속 검증 항목이다.

[Sponza 원본 및 크레디트](https://github.com/KhronosGroup/glTF-Sample-Assets/blob/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Sponza/README.md) · [Soldier.glb 배포 예제](https://github.com/mrdoob/three.js/blob/r169/examples/webgl_animation_skinning_blending.html)

### 전체 엔진 테스트의 기존 실패

분기 기준 커밋 `2ff5f751d`에서도 다음 다섯 테스트의 실패를 각각 재현했다. 임포터의 인수 검증 결과와 별도로 추적한다.

| 테스트 | 실패한 검사 |
| --- | --- |
| `ClassDefaults_FingerprintGolden` | 리플렉션 클래스 기본값 지문과 기준 파일 대조 |
| `CreationOrigin_RuntimeComponentsNotSaved` | 편집기 설정으로 레벨 본문 직렬화 |
| `Environment_ReflectionAndSaveRoundTrip` | 환경 컴포넌트의 리플렉션 필드 수 |
| `Light_ReflectionAndSaveRoundTrip` | 조명 컴포넌트의 리플렉션 필드 수 |
| `NuggetSettings_Rejects` | 거부된 설정의 필드 진단 |
