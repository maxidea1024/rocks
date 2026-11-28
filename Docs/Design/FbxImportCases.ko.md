# FBX 임포트 실사용 검증

Windows의 `RocksCommandlet`으로 DCC 원본을 임포트하고 저장한 에셋을 다시 열어 검사한다. Maya, 3ds Max, Blender, MotionBuilder, ZBrush 예제는 `ufbx v0.21.2` 공개 시험 자료에서 선택했다. 파일의 원본 버전과 인코딩은 예제 이름에서 확인할 수 있다. [원본 FBX와 참조 OBJ](https://github.com/ufbx/ufbx/tree/v0.21.2/data) · [상류 메시 시험](https://github.com/ufbx/ufbx/blob/v0.21.2/test/test_mesh.h)

## 재현

PowerShell 7과 `tar`, Windows용으로 빌드한 `RocksCommandlet.exe`가 필요하다. 저장소 루트에서 다음 명령을 실행한다. 첫 번째 인수에는 확인하려는 실행 파일을 지정한다.

```powershell
$archive = Join-Path $env:TEMP 'ufbx-0.21.2.tar.gz'
Invoke-WebRequest 'https://codeload.github.com/ufbx/ufbx/tar.gz/refs/tags/v0.21.2' -OutFile $archive

./Tools/FbxImport/VerifyFbxImport.ps1 -Commandlet '<빌드 경로>/RocksCommandlet.exe' -Archive $archive
```

이미 받은 압축 파일은 그대로 재사용할 수 있다. 스크립트가 저장소의 `ThirdParty.json`과 SHA-256을 대조한 뒤 필요한 FBX와 OBJ만 꺼낸다. 실행할 때마다 독립적인 프로젝트 디렉터리를 첫 줄에 출력한다. 그 아래 `Content`에는 편집 패키지, `Saved/Cooked/Windows`에는 쿠킹 보고서와 런타임 패키지가 남는다.

## 원본과 비교한 결과

점·면·삼각형 수는 `asset-info --json`이 저장된 LOD0에서 읽은 값이다. 별도의 OBJ가 있는 항목은 OBJ의 위치 행 수와 각 면의 코너 수에서 구한 삼각형 수를 대조한다. 원본 FBX 다각형 수는 삼각화 후에도 별도로 검사한다.

| 원본과 사용 사례 | 검사 결과 |
| --- | --- |
| Maya 큐브, FBX 6.1 ASCII·바이너리, 7.4 ASCII·바이너리, 7.5 빅엔디언 바이너리 | 다섯 파일 모두 점 8개, 면 6개, 삼각형 12개. 7.4 두 파일과 빅엔디언 파일은 위치·법선·토폴로지의 SHA-256까지 같다. |
| 3ds Max에서 기하 변환을 준 인스턴스, 7.7 ASCII·바이너리 | 두 파일 모두 점 32개, 면 24개, 삼각형 48개. 참조 OBJ와 일치하며 두 인코딩의 위치·토폴로지 해시도 같다. 별도의 인스턴스별 재질 예제는 BlueMat·GreenMat·RedMat 슬롯을 보존한다. |
| Blender 2.93 인스턴스 8개, 3.4 미러 메시 | 인스턴스를 합친 메시의 점 4,056개와 삼각형 7,744개가 참조 OBJ와 일치했다. 미러 예제도 점 549개, 면 500개, 삼각형 968개를 확인했다. |
| Blender 3.0 오목한 E자 면과 불규칙한 다각형 | E자 면은 12개 코너에서 삼각형 10개가 나온다. 불규칙 예제는 원본의 면 4개를 유지하고 삼각형 41개를 만든다. |
| Maya UV 세트 3개, Blender 색 세트 3개, ZBrush 정점 색 | Maya는 TexCoord 3채널이다. Blender의 첫 세트는 Color, 나머지는 Fbx.ColorSet.1.White와 Fbx.ColorSet.2.Black으로 저장되며 세 데이터 해시는 각각 다르다. ZBrush 예제는 삼각형 8개와 색 속성을 보존한다. |
| MotionBuilder smoothing 예제, Maya 스킨 피벗 예제 | MotionBuilder 큐브는 원본 면 6개·삼각형 12개다. Maya 스킨 피벗 예제는 참조 OBJ와 같은 점 20개·삼각형 36개다. |
| Blender Suzanne 재질 순서 변경 | 원본 슬롯의 표시 이름을 StudioOverride로 바꾸고 재질을 재정렬해 내보낸 FBX로 교체했다. 메시 ID, 슬롯 7개, LeftEye에 적용한 편집 이름을 유지했다. |
| Blender 2.79 스킨과 `Skeleton\|Spin` 테이크 | 메시 점 290개, 삼각형 576개. Skeleton·Bottom·Middle·Top·Top_end의 부모 순서와 클립의 본 트랙 5개를 검증했다. 클립 길이는 19/24초이며 Bottom 회전 트랙에 여러 키가 있다. 재임포트 후 메시·부속 Skeleton·클립 ID가 유지됐다. |

## 파일명과 기존 프로젝트 호환성

중첩 폴더 하나에 같은 기본 이름 `Crate`를 지정해 `SM_Crate.rasset`, `SK_Crate.rasset`, `SKEL_Crate.rasset`, `AS_Crate.rasset`가 공존하는지 디스크에서 확인했다. 이미 접두사가 있는 폴더는 그대로 유지됐다. 최종 주 파일이나 Skeleton 경로가 이미 사용 중일 때는 해당 파일의 SHA-256과 ID가 그대로였고 새 주 파일도 남지 않았다.

이전 실행 파일로 만든 실제 프로젝트에서는 `Cube.rasset`, `Rig.rasset`, `Rig_Skeleton.rasset`, `Spin.rasset`을 새 버전으로 재임포트했다. 파일 네 개의 경로와 ID가 모두 유지됐다.

## ASCII와 바이너리 비교

위 사례와 별도로 같은 장면을 ASCII와 바이너리로 내보낸 18쌍을 대조했다. 각 패키지를 다시 열어 정점·폴리곤·삼각형 수, 토폴로지 데이터 해시, 코너 속성 이름과 채널 수, 하드 엣지 데이터 해시가 인코딩에 따라 달라지지 않는지 확인했다. Maya의 FBX 6.1과 7.7 hole 예제는 두 인코딩 모두 점 8개·표시 면 4개·삼각형 8개였다. 스킨 피벗과 3ds Max 인스턴스도 같은 비교에 포함했다.

## 미지원 입력과 복구 방법

| 증상 또는 원본 | 실제 진단 및 작업 방법 |
| --- | --- |
| Maya 블렌드셰이프나 LOD 그룹이 포함된 모델 | `UnsupportedSourceLayout`. 기본 형상이나 필요한 LOD를 개별 메시 파일로 내보낸다. |
| 같은 스킨 메시를 여러 노드가 인스턴싱한 Maya 파일 | `UnsupportedSourceLayout`. 필요한 인스턴스를 독립 스킨 메시로 정리한다. |
| 정적 소도구와 스킨 캐릭터를 함께 내보낸 장면 | 유효한 Maya 스킨 장면에 정적 삼각형을 추가해 재현했다. 정적·스켈레탈 임포터 모두 `UnsupportedSourceLayout`를 반환한다. 두 종류를 별도 FBX로 내보낸다. |
| Blender 스킨의 일부 정점에 본 영향이 없음 | `InvalidMeshData`. DCC에서 해당 정점에 양의 가중치를 지정하고 다시 내보낸다. |
| 작업 중 끊긴 바이너리 FBX | `InvalidSource`. 실패한 새 임포트는 메시와 Skeleton을 남기지 않는다. 기존 리그의 재임포트에서는 두 패키지의 SHA-256과 기록된 원본 정보가 모두 유지된다. |

Epic의 FBX 가이드는 복잡한 면의 대각선 방향이 실루엣이나 셰이딩에 중요할 때 DCC에서 면을 직접 삼각화하도록 안내한다. 양쪽 엔진에서 같은 결과가 필요한 자산이라면 같은 삼각화 결과를 내보내고 미러·UV 경계에서 조명을 확인할 수 있다. Epic의 오류 가이드는 스무딩 변환 실패, 누락된 바인드 포즈와 무가중 정점을 별도 사례로 다룬다. 위 표의 진단 코드는 Rocks에서 직접 확인한 값이다. [Epic FBX Static Mesh Pipeline](https://dev.epicgames.com/documentation/en-us/unreal-engine/fbx-static-mesh-pipeline-in-unreal-engine) · [Epic FBX Import Errors](https://dev.epicgames.com/documentation/en-us/unreal-engine/fbx-import-errors-in-unreal-engine)

## 쿠킹과 런타임 로드

새 프로젝트의 Windows 프로필에서 메시와 애니메이션을 쿠킹한다. 그래픽 백엔드와 셰이더 형식 목록은 비워 둔다. 최초 쿠킹은 큐브, 리그, 부속 Skeleton, 클립 총 네 패키지를 게시한다. 각 에셋을 별도의 `asset-load-cooked` 프로세스에서 열어 의존성까지 읽는지 확인한다.

| 로드한 에셋 | 공개된 패키지 수 |
| --- | ---: |
| 정적 큐브 | 1 |
| 스켈레탈 메시 | 2 |
| 부속 Skeleton | 1 |
| 애니메이션 클립 | 2 |

이 경로를 검사하면서 이름이 있는 객체를 런타임에 만들 때 필요한 NamePool이 검증 명령에서 누락된 문제를 재현했다. 수정 후에는 같은 쿠킹 파일을 다시 생성할 필요 없이 기존 큐브·리그·Skeleton을 열 수 있었다. 새로 임포트하는 스킨 LOD0은 100% 원본 해상도로 쿠킹하며, `UnsupportedSetting` 경고를 회귀 검사한다. 원본을 변경하지 않은 두 번째 쿠킹은 네 패키지를 전부 재사용한다.

검증 범위는 원본 자료, 편집 패키지, 쿠킹·런타임 로드까지다. Unreal Editor와의 픽셀 단위 비교, GPU 셰이딩과 플레이어에서의 최종 동작은 별도 검증 대상이다.
