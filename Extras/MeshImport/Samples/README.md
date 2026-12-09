# Sandbox 메시 임포트 샘플

이 프로젝트에는 원본 파일과 Rocks에서 임포트한 편집용 패키지가 함께 들어 있다. `Content/GLB`와 `Content/USDA`에는 구·계단·캡슐·원뿔·원기둥 등 같은 도형 12종씩이 있다. `/Game/Sphere`와 `/Game/Stairs`는 텍스처 및 재질 확인용이다. Fox, CesiumMan, RiggedFigure, RiggedSimple에는 Skeleton과 AnimationClip이 포함된다.

저장소 루트에서 다음 순서로 Windows 패키지를 쿠킹하고 구를 띄울 수 있다.

```powershell
$project = (Resolve-Path Extras/MeshImport/Samples).Path
$cli = 'out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe'
& $cli asset-cook --profile=Windows "--project=$project"
& $cli asset-list --type=StaticMesh "--project=$project"
$mesh = ((& $cli asset-list --type=StaticMesh "--project=$project" | Select-String '^/Game/Sphere ').Line -split '\s+')[1]
& out/dotnet-windows-sandbox-debug/bin/Sandbox.exe --engine --window --graphics=d3d12 --no-splash "--set=asset.cooked_root=$project/Saved/Cooked/Windows" --preview-mesh $mesh --preview-placement 220 0 0 0 0 0 1
```

이 프로젝트의 기본 쿠킹 목록은 정적 메시와 애니메이션 클립을 지정한다. 스킨 메시의 화면 재생을 검증할 때는 쿠킹 목록에 메시를 추가하고 Sandbox에 메시 ID와 클립 ID를 함께 전달한다. [Sandbox 옵션](../../../Docs/Guides/MeshInterchangeImport.ko.md)

## 외부 모델 크레디트

다음 모델은 배포본을 Rocks 메시·텍스처·재질 및 해당되는 스켈레톤·애니메이션 형식으로 변환했다. 원본 파일에는 수정이 없다. Khronos 모델은 glTF Sample Assets 커밋 `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`에서 가져왔다.

| 모델 | 제작자 및 조건 | 출처 |
| --- | --- | --- |
| Astronaut | Poly by Google, [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) | [model-viewer 크레디트](https://github.com/google/model-viewer/blob/master/packages/modelviewer.dev/examples/list.html) |
| BarramundiFish | © 2018 ctxwing, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | [Khronos 배포본](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/BarramundiFish) |
| Duck | © 2006 Sony, [SCEA Shared Source License 1.0](Licenses/SCEA.txt) | [Khronos 배포본](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Duck) |
| Fox | 원형은 CC0, tomkranis 및 @AsoboStudio·@scurest의 기여는 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | [원작·변환 크레디트](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Fox) |
| CesiumMan, RiggedFigure, RiggedSimple | © 2017 Cesium, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). CesiumMan의 로고에는 [별도 표기](Licenses/LicenseRef-LegalMark-Cesium.txt)가 적용된다. | [CesiumMan](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/CesiumMan) · [RiggedFigure](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/RiggedFigure) · [RiggedSimple](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/RiggedSimple) |

BrainStem과 DamagedHelmet은 로컬 검증에만 사용했다.

## Crytek Sponza와 Mixamo Vanguard

저장소 루트에서 다음 명령을 실행하면 고정 버전의 원본 72개 파일을 Khronos와 three.js에서 받아 SHA-256을 확인한다. Commandlet은 `Extras/MeshImport/LocalSamples` 프로젝트에 스폰자 메시·재질·텍스처와 Vanguard 스킨 메시·스켈레톤·클립을 만든다. 다시 실행하면 같은 에셋을 재임포트한다.

```powershell
python Extras/MeshImport/prepare_external_samples.py out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe
```

Crytek Sponza의 독립적인 재배포 조건은 Khronos에서도 논의 중이다. Mixamo의 안내는 팀 내부 사용을 허용하며, 원본 캐릭터·애니메이션을 일반에 배포하는 엔진 샘플 패키지를 제한한다. 이 두 모델의 원본과 편집 가능한 변환 결과는 로컬 프로젝트에 둔다. [Sponza 배포 조건 논의](https://github.com/KhronosGroup/glTF-Sample-Assets/issues/172) · [Mixamo 배포 안내](https://community.adobe.com/t5/mixamo-discussions/mixamo-faq-licensing-royalties-ownership-eula-and-tos/td-p/13234775) · [Vanguard 원본 예제](https://github.com/mrdoob/three.js/blob/r169/examples/webgl_animation_skinning_blending.html)

## Fab 캐릭터 두 종

`Sources/Fab`에 Fab 원본을 보관한다. Unreal Engine 5.8의 임시 프로젝트에 [RocksExport](../../UnrealExport/RocksExport)와 Python Editor Script Plugin을 설치하고 활성화한다. 저장소 루트에서 다음 명령을 실행하면 Unreal에서 메시와 재질을 준비하고 Rocks로 가져와 Sponza에서 연다.

```powershell
$cli = 'out/dotnet-windows-commandlet-debug/bin/RocksCommandlet.exe'
$editor = 'C:/Program Files/Epic Games/UE_5.8/Engine/Binaries/Win64/UnrealEditor-Cmd.exe'
python Extras/MeshImport/prepare_external_samples.py $cli
python Extras/MeshImport/prepare_external_samples.py $cli --sponza-matte
python Extras/MeshImport/prepare_fab_samples.py $editor 'C:/path/to/Scratch.uproject' $cli
pwsh -File Extras/MeshImport/Open-Fab-Sponza.ps1 -Cook
```

청록색 드레스 원본의 메시 노드에 지정된 X축 위치 오프셋은 쇼케이스용 복사본에서 제거한다. 두 모델의 UV, 양면 표면, 기본색·법선·금속성/거칠기 4K 맵은 단순 PBR 그래프에 연결한다. 무채색 `KHR_materials_specular`는 Unreal의 Specular 스칼라로 옮긴다. 두 원본에는 스킨, 표정 모프 및 애니메이션이 없어 정적 메시로 배치한다.

Sparrow와 기존 시연 캐릭터가 로컬 프로젝트에 준비된 경우 `Open-Fab-Sponza.ps1 -FullCast -Cook`으로 전체 배역을 연다. `-FullCast`는 로컬 에셋 색인에서 메시와 클립을 확인하고, 회랑을 따라 10명을 배치한다.

로컬 시연에 최적화된 Sandbox를 쓰려면 `dotnet msbuild Rocks.proj -t:Build -p:Configuration=Development -p:RocksTarget=Sandbox`로 빌드하고 `-Configuration Development`를 지정한다. Release에서 쿠킹 에셋을 열려면 서명된 매니페스트와 실행 파일에 등록된 신뢰 키가 필요하다. `-FullCast -FocusAnimation`은 현재 컷 주변의 캐릭터를 재생하고 원경에는 마지막 포즈를 표시하는 시연 옵션이다.

| 모델 | 제작자와 라이선스 | 출처 |
| --- | --- | --- |
| Stylized Long Hair Woman In Turquoise Mini Dress 3D Character Model | ZHANG MING YUAN, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | [Fab 원본 GLB](https://www.fab.com/listings/27104ab8-250b-462b-a9c0-ac80a83eee33) |
| scifi female character | Z-TR-ZTR, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | [Fab 추가 파일 ZIP의 GLB](https://www.fab.com/listings/72854143-f7d1-45c9-a9a4-95064e932a2b) |
