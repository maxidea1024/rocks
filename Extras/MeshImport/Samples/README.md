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

현재 Windows 셰이더 컴파일러에는 스킨 메시용 정점 입력 타입이 등록되어 있지 않다. 샘플 쿠킹의 시작 에셋에는 정적 메시와 애니메이션 클립을 지정했다. 클립과 그 스켈레톤은 런타임 로더로 검증할 수 있으며, 원본 스킨 메시와 재질 패키지는 Content에 함께 있다.

## 외부 모델 크레디트

다음 모델은 배포본을 Rocks 메시·텍스처·재질 및 해당되는 스켈레톤·애니메이션 형식으로 변환했다. 원본 파일에는 수정이 없다. Khronos 모델은 glTF Sample Assets 커밋 `e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea`에서 가져왔다.

| 모델 | 제작자 및 조건 | 출처 |
| --- | --- | --- |
| Astronaut | Poly by Google, [CC BY 2.0](https://creativecommons.org/licenses/by/2.0/) | [model-viewer 크레디트](https://github.com/google/model-viewer/blob/master/packages/modelviewer.dev/examples/list.html) |
| BarramundiFish | © 2018 ctxwing, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | [Khronos 배포본](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/BarramundiFish) |
| Duck | © 2006 Sony, [SCEA Shared Source License 1.0](Licenses/SCEA.txt) | [Khronos 배포본](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Duck) |
| Fox | 원형은 CC0, tomkranis 및 @AsoboStudio·@scurest의 기여는 [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/) | [원작·변환 크레디트](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Fox) |
| CesiumMan, RiggedFigure, RiggedSimple | © 2017 Cesium, [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/). CesiumMan의 로고에는 [별도 표기](Licenses/LicenseRef-LegalMark-Cesium.txt)가 적용된다. | [CesiumMan](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/CesiumMan) · [RiggedFigure](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/RiggedFigure) · [RiggedSimple](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/RiggedSimple) |

개별 이용 조건이 있는 Sponza, Mixamo Vanguard, BrainStem, DamagedHelmet은 로컬에서 별도로 검증했다. [Sponza 배포본](https://github.com/KhronosGroup/glTF-Sample-Assets/tree/e124e8d8d7330a5372bc2b4d00d39a4a9d7997ea/Models/Sponza) · [Vanguard 배포 예제](https://github.com/mrdoob/three.js/blob/r169/examples/webgl_animation_skinning_blending.html)
