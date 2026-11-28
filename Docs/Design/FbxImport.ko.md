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

- 정적 메시에서는 인스턴스마다 geometry-to-world 변환을 적용하고 한 LOD의 메시로 합친다. 코너별 UV의 V 축, 법선의 역전치 변환, 미러 인스턴스의 winding, 재질 그룹을 처리한다. 접선은 변환 후 메시 빌더에서 생성한다.
- 스킨 메시에서는 메시와 같은 공간의 bind pose를 기준으로 부모 우선 본 계층, 본 이름, 로컬 기준 pose와 컨트롤 포인트의 가중치를 만든다. ImportSkeletalMesh가 SkeletalMesh와 Skeleton 보조 출력을 기록한다. 지원할 수 없는 조합은 명시적으로 실패시킨다.
- 애니메이션은 기존 Skeleton을 지정해 별도 AnimationClip으로 임포트한다. 테이크와 샘플 시간, 길이 및 본 이름을 검증하고 기존 ImportAnimationClip 서비스를 사용한다.
- 재임포트는 같은 GUID·버전·원본 경로·옵션을 사용한다. 기존 슬롯 편집 및 엔진의 객체 교체·롤백 규칙은 AssetService와 각 형식별 서비스가 담당한다.
- 모프·카메라·라이트·LOD 선택·충돌·소켓은 별도 애셋으로 생성하지 않는다. 미지원 변형을 정상적인 스킨 결과로 기록하지 않는다.

## 검증 기준

자체 빌드의 Commandlet 타깃을 빌드한다. 실제 asset-import, asset-info 및 asset-reimport 경로를 통과시킨다. ASCII와 이진 파일, 스케일·축·미러, UV seam, 복수 재질, 스킨과 본 애니메이션 및 손상된 입력을 확인한다. 테스트는 출력 타입 외에도 정점·삼각형 또는 본·트랙 값을 검사한다. 독립 리뷰어가 이 문서와 구현을 각각 검토하고 지적 사항 및 검증하지 못한 항목을 기록한다.

## 명령과 데이터 계약

| 명령 | 출력 및 규칙 |
| --- | --- |
| `asset-import /Game/Props/Tile Tile.fbx` | `fbx_static_mesh`. 일반 메시 인스턴스를 변환 후 `/Game/Props/SM_Tile`의 LOD0로 합친다. |
| `asset-import /Game/Hero/Body Hero.fbx --importer=fbx_skeletal_mesh` | 같은 리그의 스킨 메시를 합친 `/Game/Hero/SK_Body`와 보조 출력 `/Game/Hero/SKEL_Body`를 만든다. |
| `asset-import /Game/Hero/Walk Hero.fbx --importer=fbx_animation --targetSkeleton=<Skeleton의 AssetId> --take=Walk` | `/Game/Hero/AS_Walk`을 만든다. 테이크 이름은 원본과 정확히 일치해야 한다. 원본에 테이크가 하나면 생략할 수 있다. 부 출력 Skeleton ID는 앞 임포트의 출력 행에서 확인한다. |
| `asset-reimport /Game/Hero/AS_Walk` | 저장된 테이크와 Skeleton으로 원본을 다시 평가한다. `--source=<경로>`로 원본을 교체할 수 있다. |

### 파일 위치

프로젝트의 `.rocksproject`가 있는 디렉터리를 기준으로 `/Game/`은 `Content/`에 대응한다. 지정한 디렉터리는 유지하고 새 FBX 에셋의 파일명에 타입별 접두사를 적용한다. 같은 타입의 접두사를 이미 지정했으면 한 번만 쓴다. 다음 예에서 `Body.fbx`의 스켈레탈 메시와 Skeleton은 한 명령에서 생기며, 걷기 애니메이션은 별도로 임포트한다. [Epic의 권장 애셋 명명 규칙](https://dev.epicgames.com/documentation/en-us/unreal-engine/recommended-asset-naming-conventions-in-unreal-engine-projects)

| 임포트 대상 | 디스크에 저장되는 에셋 |
| --- | --- |
| 정적 메시 `/Game/Props/Tile` | `Content/Props/SM_Tile.rasset` |
| 스켈레탈 메시 `/Game/Characters/Hero/Body` | `Content/Characters/Hero/SK_Body.rasset`, `Content/Characters/Hero/SKEL_Body.rasset` |
| 애니메이션 `/Game/Characters/Hero/Animations/Walk` | `Content/Characters/Hero/Animations/AS_Walk.rasset` |

조회·재임포트·쿠킹은 실제로 만들어진 에셋 경로를 사용한다. 이전 버전에서 임포트한 패키지는 원래 경로에서 재임포트하며 에셋 ID와 참조가 유지된다.

새 임포트는 파일명 맨 앞에 이어진 네 가지 접두사를 대소문자 구분 없이 인식한다. 예를 들어 스킨 모드로 `/Game/Units/sm_SK_Hero`를 지정하면 `/Game/Units/SK_Hero`와 `/Game/Units/SKEL_Hero`가 된다. 접두사를 제외한 이름이 비어 있거나 최종 패키지 경로가 이미 사용 중이면 임포트에 실패한다.

원본 FBX는 원래 위치에서 읽고 재임포트용 원본 경로를 기록한다. 재질 슬롯과 원본 메시 데이터는 메시 패키지 안에 들어간다. `Intermediate/AssetIndex.cache`와 `Intermediate/AssetDatabase.lock`은 에셋 데이터베이스가 관리한다.

Windows 쿠킹 후에는 `Saved/Cooked/Windows/Packages/<AssetId 앞 두 자리>/<AssetId>.rpkg`에 런타임 패키지가, `Saved/Cooked/Windows/`에 `CookedManifest.rman`과 `CookReport.json`이 기록된다. 재사용할 중간 결과는 `Intermediate/AssetNuggets/`에 저장된다.

### 변환 규약

좌표 규약은 +X 전방, +Y 오른쪽, +Z 위, 거리 단위 cm이다. ufbx의 front는 관찰자 방향이므로 목표 축은 right=+Y, up=+Z, front=−X다. 언리얼 Interchange의 기본 ufbx 목표 축은 right=+X, up=+Z, front=+Y여서 같은 원본을 두 엔진의 기본 설정으로 읽으면 수평 방위가 90° 다르다. 면 둘레와 삼각형 코너 순서를 함께 변환한다.

UV는 원본 채널 순서를 유지하고 V를 뒤집는다. 법선이 없는 파일은 ufbx에서 생성한다. 3ds Max 평활 그룹은 이웃 면의 비트 마스크가 겹칠 때 평활하게 연결한다. 명시적인 코너 법선은 변의 양 끝에서 비교한다. Maya에서 hole로 표시한 면을 렌더 형상에서 제외한다. 접선은 변환된 위치·법선·UV에서 MikkTSpace로 재생성한다.

첫 정점색 세트는 렌더용 `Color`에 저장한다. 색이 있는 메시와 없는 메시를 합치면 색이 없는 코너에는 흰색을 쓴다. 추가 세트는 `MeshSource`의 코너 속성 `Fbx.ColorSet.<레이어 번호>.<원본 이름>`에 RGBA로 보존한다. 현재 런타임 정점 형식은 첫 세트만 사용한다.

같은 FBX 재질 객체를 참조하는 섹션은 슬롯을 공유한다. 서로 다른 객체의 이름이 충돌하면 FBX 7.x의 파일 내 객체 ID를 붙인다. 예를 들어 ID 3과 4인 두 Tile 재질은 `Tile__fbx_3`과 `Tile__fbx_4`가 된다. 재임포트는 저장한 중복 슬롯 집합을 대조한다. 연결 순서만 바뀌면 편집한 재질이 같은 면에 남는다. 중복 슬롯의 ID가 재발급되거나 집합이 달라지면 기존 패키지를 유지하고 `UnsupportedSourceLayout`을 반환한다. 이때 대상 애셋을 보존하면서 새 경로에 임포트해 재질을 대응시킬 수 있다. 파일에 안정적인 객체 ID가 없는 동명 재질은 DCC에서 서로 다른 이름으로 구분해야 한다.

스킨은 단일 루트, 선형 또는 rigid 방식이며 정점마다 양의 가중치가 필요하다. 정점당 최대 12개의 가중치를 합계 65535인 정수로 저장한다. 바인드 행렬은 cluster 우선, 비가중 본은 FBX 명시적 바인드 포즈 우선이다. 서로 다른 메시가 같은 본에 제공하는 바인드가 불일치하거나 로컬 변환에 표현할 수 없는 전단이 있으면 실패한다. LOD 그룹, 블렌드셰이프·캐시 변형, 복수 리그, 스킨 메시의 인스턴싱, 정적/스킨 혼합 입력은 명시적으로 거부한다. UCX, UBX, USP, UCP, MCDCX, SOCKET 접두 노드는 렌더 형상에서 제외한다.

대상 본에 영향을 주는 활성 IK·aim·parent 제약은 DCC에서 본의 TRS 키로 베이크하고 제약을 제거하거나 비활성화해야 한다. 클립에 영향을 주지 않는 카메라 제약이나 비활성 제약은 임포트를 막지 않는다. 애니메이션 전용 파일도 대상 Skeleton의 본과 부모 계층에 맞아야 한다.

클립은 원본 시작·끝 시각을 모두 평가한다. `frameCount`는 표본 사이의 구간 수이고 키는 `frameCount + 1`개다. 본 변환 키가 장면 프레임보다 촘촘하면 가장 짧은 키 간격을 반영해 균일 샘플률을 높인다. 표준 NTSC 프레임률과 사용자 정의 프레임률은 유리수로 저장한다. 길이가 한 프레임보다 짧은 테이크도 양 끝을 보존한다. 불규칙한 키 시각, 계단형·베지어 곡선의 표본 사이 모양은 균일 샘플 클립에서 근사된다. 원본 곡선과 접선의 무손실 왕복은 지원 범위 밖이다.

샘플률 상한은 1,000 Hz다. 임시·결과 파서 할당은 각각 512 MiB, 클립당 트랙 표본 수는 8 Mi개, 전체 장면 요소 평가 수는 64 Mi개다. 한도를 넘으면 파일의 일부만 임포트하지 않고 오류를 반환한다.

## 리뷰 반영

독립 리뷰에서 확인한 좌표축, 비가중 본의 명시적 바인드, 동명 재질, MCDCX 헬퍼, 비정수 FPS, 전체 장면 평가량을 위 계약에 반영했다. 회귀 시험은 Y-up·미터 메시의 음수 스케일 및 UV seam, 재질 슬롯, 클러스터의 바인드 이동과 0초 이후 시작하는 테이크의 첫·마지막 이동을 실제 임포터에서 읽어 확인한다.

빈 UV 레이어에 대한 리뷰 의견은 실행 결과와 ufbx 소스를 다시 대조했다. ufbx 0.21.2는 좌표가 없는 선언을 UV 목록에서 제거한다. 회귀 시험은 저장한 메시를 다시 열어 삼각형 하나가 남고 TexCoord 속성이 생기지 않았는지 확인한다. 대상 Skeleton에 범위를 벗어난 부모 번호가 있으면 클립을 쓰기 전에 InvalidSkeletonData를 반환하며 기존 bulk 개수를 유지한다.

Windows의 실제 asset-import·asset-info·asset-reimport 명령에서 ASCII FBX, Maya 바이너리 정적 메시, Blender와 Maya의 바이너리 스킨 메시를 확인했다. Blender의 복수 테이크 중 `Skeleton|Spin`을 선택해 AnimationClip을 만들고 재임포트 후 같은 ID를 확인했다. 손상된 원본으로 기존 메시를 재임포트하면 오류를 반환하고 이전 원본 기록을 유지했다. 손상된 입력을 새 경로에 임포트한 뒤 조회하면 NotFound를 반환했다.

Epic의 UE-40814는 여러 메시를 합칠 때 재질이 잘못된 면에 배정된 UE 4.14.3의 회귀다. rocks에서는 서로 다른 두 엔진 재질을 지정하고 FBX의 슬롯 연결 순서와 면별 재질 인덱스를 함께 바꿔 다시 내보냈다. 저장된 패키지를 다시 열어 각 면이 원래 재질을 참조하는지 검사했다. 동명 재질 ID를 재발급한 재임포트는 거절됐고 패키지의 SHA-256이 그대로였다. [Epic UE-40814](https://issues.unrealengine.com/issue/UE-40814)

저작 도구별 원본 파일, 성공·거부를 판정한 기준, 쿠킹한 패키지 재로드와 재현 명령은 [FBX 실무 사례 검증](FbxImportCases.ko.md)에 정리했다.

최종 스무딩 회귀 시험은 같은 그룹에 속한 두 직교면 중 하나를 숨긴다. 원본 법선이 없을 때도 생성한 세 코너 법선이 표시 면의 기하 법선과 평행한지 검사한다. 수정 전 공유 변의 두 코너에서 실패했고, 숨은 면 경계에서 법선 공유를 끊은 뒤 통과했다.
