## 27. Control Rig(UE Control Rig)

UE의 Control Rig 에셋을 Rocks `ControlRig`로 옮긴다([ControlRig](../../ControlRig/README.ko.md) CTR13). UE 경로는 `Engine/Plugins/Animation/ControlRig/Source/`와 `Engine/Plugins/Runtime/RigVM/Source/` 아래다.

- [27.3절 추출](01-Extraction.ko.md)
- [27.4절, 27.5절 계층과 변수, 임포터](02-HierarchyImport.ko.md)
- [27.6–27.10절 그래프: 식, 읽는 때, 노드](03-Graphs.ko.md)
- [27.11절, 27.12절 함수와 접은 그래프, 모듈과 조립 rig](04-FunctionsModules.ko.md)
- [27.13–27.15절 다른 결과, 시험, 결정](05-ResultsTests.ko.md)

### 27.1 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| CTR13a | 추출과 UE 노드 목록(UE 플러그인, 27.3절). 낡은 노드를 사본에서 올리는 것을 먼저 시험한다 | CTR10 |
| CTR13b | 임포터 `unreal_control_rig`, 계층, 컨트롤, 커넥터, 변수(27.4절, 27.5절). 그래프는 비운다 | CTR13a의 형식 |
| CTR13c | 그래프 변환의 뼈대: 식, 읽는 때, 이벤트와 흐름, 변수, 배열, 타입 맞추기(27.6절–27.8절) | CTR13b |
| CTR13d | 노드 표 전부와 목록 시험, 모자란 Rocks 노드(27.8절, 27.10절) | CTR13c |
| CTR13e | 함수, 접은 그래프, 다른 에셋의 함수(27.11절) | CTR13d |
| CTR13f | 모듈과 조립 rig(27.12절) | CTR13e |
| CTR13g | 재임포트 알림, 쓰는 rig의 검사, 보고(27.5절). golden 묶음과 UE 자세 비교(27.14절) | CTR13a–CTR13f |

자세 비교는 CTR13d부터 노드를 더하면서 함께 한다. 컴파일은 되지만 뜻이 다른 변환은 이것으로만 드러난다.

### 27.2 클래스와 의존

- 교환 클래스 `ControlRig`를 더한다. UE의 두 에셋 클래스가 모두 이 이름으로 나간다. 실제 클래스는 `ueClass`에 남는다.

| UE 클래스 | 그래프가 있는 곳 |
|---|---|
| `/Script/ControlRigDeveloper.ControlRigBlueprint`(옛) | 자신 |
| `/Script/ControlRig.ControlRigRuntimeAsset`(5.8의 새 에셋) | 편집기 전용 하위 객체 `UControlRigEditorAsset`. `GetEditorAsset()`으로 얻는다 |

- 둘 다 `IControlRigEditorAssetInterface`와 `IRigVMEditorAssetInterface`로 같은 것을 준다. 참조와 `objectPath`는 언제나 바깥 에셋이다. `…_C`나 하위 객체를 가리키는 함수의 주인은 바깥 에셋으로 바꾼다.
- RocksExport가 UE의 `ControlRig`와 `RigVM` 플러그인에 기댄다(모듈 `ControlRig`, `ControlRigDeveloper`, `RigVM`, `RigVMDeveloper`).
- **함수의 주인과 모듈은 UE에서 soft 경로다.** 닫힘(9.3절)은 hard만 따라가므로, 추출이 이 둘을 hard 의존으로 더한다. 그러지 않으면 함수 라이브러리가 말없이 빠진다. UE의 콘텐츠(`/ControlRig/…`, `/ControlRigModules/…`)도 닫힘이 담는다. Rocks는 이 콘텐츠를 배포하지 않는다. 사용자가 자기 UE에서 내보낸다.

| UE의 참조 | Rocks | 묶음에도 프로젝트에도 없을 때 |
|---|---|---|
| 미리 보기 메시, 본을 가져온 메시나 스켈레톤 | `previewMesh`, `skeletonSource`(편집기 전용) | 비우고 경고 `MissingUnrealDependency` |
| 다른 rig의 함수 | `Rig.CallFunction`의 rig | 옮기지 못한 노드(27.9절) |
| 조립 rig가 끼운 모듈 | `modules[i].rig` | 그 모듈과 자식을 빼고 경고 |

- rig의 의존 가운데 메시, 스켈레톤, 다른 rig만 순서와 누락 판정에 쓴다. 없으면 `MissingUnrealDependency` 경고이고 rig는 임포트된다. 노드가 가리키는 그 밖의 에셋은 옮기지 않으므로 보지 않는다.
- rig를 가리키는 의존은 `ControlRig`에서만 순서와 누락 판정에 쓴다. 애니메이션 블루프린트의 노드가 가리키는 rig 등은 어느 임포터도 옮기지 않는다.
- UE에서는 두 rig가 서로의 함수를 부를 수 있다. Rocks의 함수 참조는 Build 의존이라 이런 묶음은 `UnsupportedCycle`이다. 머티리얼 함수와 같다. 실제로 쓰는 에셋이 나오면 다시 본다.
