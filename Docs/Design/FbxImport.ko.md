# FBX 임포트

## 언리얼 5.8.4 소스 조사

기준 트리는 C:/github/UnrealEngine이다. Engine/Build/Build.version의 버전은 5.8.4다.

| 소스 (Engine 기준) | 확인한 동작 | rocks 적용 |
| --- | --- | --- |
| Plugins/Interchange/Runtime/Source/Import/Private/Fbx/InterchangeFbxTranslator.cpp (Translate, GetMeshPayloadData, GetAnimationPayloadData) | 노드 번역과 메시·애니메이션 페이로드 생성을 나눈다. 설정으로 Autodesk SDK 또는 ufbx 파서를 선택한다. | 파서와 엔진 애셋 생성을 분리한다. |
| Plugins/Interchange/Runtime/Source/Parsers/Fbx/Private/Ufbx/UfbxParser.cpp (LoadFbxFile) | 축 변환과 cm 단위, 미러 축 및 winding 옵션을 지정한다. | ufbx 0.21.2가 축과 단위를 한 번 변환하며 엔진의 시계 방향 삼각형과 대조한다. |
| 같은 디렉터리의 UfbxMesh.cpp | 면을 삼각분할하고 컨트롤 포인트와 코너 속성 인덱스를 따로 읽는다. 스킨은 cluster에서 수집한다. | MeshSource 정점·코너를 구분하며 UV seam, 정점색, 재질 슬롯과 스킨 가중치를 보존한다. |
| 같은 디렉터리의 UfbxAnimation.cpp | animation stack 단위로 변환을 평가하고 트랙을 베이크한다. | 선택한 테이크의 본 변환을 로컬 TRS로 샘플링해 AnimationClip을 만든다. |
| Source/Editor/UnrealEd/Private/Fbx/FbxFactory.cpp | 레거시 팩토리는 출력 타입별로 임포트·재임포트를 전달한다. | AssetImporter가 원본을 읽고 기존 MeshTools·AnimationTools 서비스가 패키지 데이터를 채운다. |

## 입력과 출력

에디터용 개발 모듈에서 ASCII 및 바이너리 FBX를 AssetImportContext의 원본 바이트로 읽는다. FBX 파서는 게임 실행 파일에 필요하지 않다. 외부 파일을 열지 않는다. 텍스처 및 재질 그래프 생성은 이번 출력에 포함하지 않으며 메시에는 재질 슬롯이 남는다.

일반 asset-import의 .fbx 기본 출력은 StaticMesh다. AssetImporterInfo는 주 출력 타입을 등록 시 확정하므로 스킨 메시와 애니메이션은 명시적 importer 이름으로 선택한다. 기본 모드가 스킨을 만나면 데이터 손실을 피하도록 명시적 모드가 필요하다는 진단을 낸다.

- 정적 메시에서는 인스턴스마다 geometry-to-world 변환을 적용하고 한 LOD의 메시로 합친다. 코너별 UV의 V 축, 법선의 역전치 변환, 미러 인스턴스의 winding, 재질 그룹을 처리한다. 누락된 접선은 메시 빌더에서 생성한다.
- 스킨 메시에서는 메시와 같은 공간의 bind pose를 기준으로 부모 우선 본 계층, 본 이름, 로컬 기준 pose와 컨트롤 포인트의 가중치를 만든다. ImportSkeletalMesh가 SkeletalMesh와 Skeleton 보조 출력을 기록한다. 지원할 수 없는 조합은 명시적으로 실패시킨다.
- 애니메이션은 기존 Skeleton을 지정해 별도 AnimationClip으로 임포트한다. 테이크와 샘플 시간, 길이 및 본 이름을 검증하고 기존 ImportAnimationClip 서비스를 사용한다.
- 재임포트는 같은 GUID·버전·원본 경로·옵션을 사용한다. 기존 슬롯 편집 및 엔진의 객체 교체·롤백 규칙은 AssetService와 각 형식별 서비스가 담당한다.
- 모프·카메라·라이트·LOD 선택·충돌·소켓은 별도 애셋으로 생성하지 않는다. 미지원 변형을 정상적인 스킨 결과로 기록하지 않는다.

## 검증 기준

자체 빌드의 Commandlet 타깃을 빌드한다. 실제 asset-import, asset-info 및 asset-reimport 경로를 통과시킨다. ASCII와 이진 파일, 스케일·축·미러, UV seam, 복수 재질, 스킨과 본 애니메이션 및 손상된 입력을 확인한다. 테스트는 출력 타입 외에도 정점·삼각형 또는 본·트랙 값을 검사한다. 독립 리뷰어가 이 문서와 구현을 각각 검토하고 지적 사항 및 검증하지 못한 항목을 기록한다.
