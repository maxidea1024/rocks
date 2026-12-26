# Rocks 동적 메시 상세 설계

기준일: 2026-12-26, 개정 16. 상태: DM1–DM3·DM5–DM7 구현(빌드 전), DM4·DM8 설계.

이 문서 묶음은 [컴포넌트 도입](../ComponentCatalog/08-OutsideFolder.ko.md) 선행 CR37(동적 메시 자료 구조와 실행 중 메시 갱신)과 묶음 CM20의 상세 설계다. 실행 중에 정점과 삼각형을 만들어 그리고 충돌시키는 컴포넌트 둘을 다룬다.

- `ProceduralMeshComponent`: 게임 코드가 정점 배열을 넣으면 그대로 그리고 충돌시킨다. 예: 갱도를 파면 벽 메시를 다시 만들어 넣는다. 통나무를 칼로 자르면 메시가 둘로 나뉘고 자른 면이 생긴다.
- `DynamicMeshComponent`: 삼각형의 이웃 관계를 아는 메시를 가진다. 삼각형 하나를 나누거나 모서리를 뒤집는 편집을 메시 전체를 다시 만들지 않고 한다.

근거 문서:

- [전체 구현 계획](../EngineImplementationPlan.ko.md)의 메시·컴포넌트 단계, [컴포넌트 도입](../ComponentCatalog/09-Plugins.ko.md) 9.3절(`ProceduralMeshComponent`)·9.7절(CM20, CM28).
- [UI 툴킷](../UiToolkit/53-Ut6Completion/README.ko.md) 53.11.7절(UH6e — 장면 메시 `SceneMesh`, `MeshComponent::RuntimeMesh`). 렌더 단계 DM4는 이 위에 선다.
- [물리 모듈](../PhysicsModule/README.ko.md) 7.1.27절(볼록 원소)·7.1.29절(삼각형 메시)·9.9.1절(정점이 바뀌는 삼각형 메시).
- UE 5.8 원본(로컬 클론). 경로 약어: `PMC/` = `Engine/Plugins/Runtime/ProceduralMeshComponent/Source/ProceduralMeshComponent/`, `GF/` = `Engine/Source/Runtime/GeometryFramework/`, `GC/` = `Engine/Source/Runtime/GeometryCore/`, `GT/` = `Engine/Source/Runtime/Engine/Private/GeomTools.cpp`.

| 장 | 내용 |
|---|---|
| [1. 범위·모듈·단계·결정](01-ScopeStages.ko.md) | 범위, 모듈, 이름 대응, 단계 DM1–DM9, 결정 DMD1– |
| [2. 물리](02-Physics.ko.md) | DM1 — 실행 중 만든 볼록 원소, 정점 교체 조건. DM6a — 미리 만든 형상. 시험 |
| [3. 구간 값과 계산 함수](03-SectionMath.ko.md) | DM2 — 정점·구간 구조체, 상자·격자·접선, 자르기와 자른 면, 시험 |
| [4. ProceduralMeshComponent](04-ProceduralMeshComponent.ko.md) | DM3–DM7 — 데이터와 충돌, 렌더, 라이브러리, 비동기 충돌, 편집기 변환, 시험 |
| [5. 편집할 수 있는 메시](05-EditableMesh.ko.md) | DM8 — 저장, 모서리 연산, 속성, 법선과 접선, 변환, 시험 |

DM9(`DynamicMeshComponent`)의 장은 그 단계에 들어갈 때 쓴다.

## 개정 이력

- 개정 2(2026-12-26): DM2 구현에 맞춰 3장을 고쳤다. 앞면 차례의 설명(반시계 방향), 뒤집은 면의 접선(방향을 두고 `flipBitangent`를 바꾼다), 잇기와 다듬기의 규칙, 볼록 자르기의 2D 껍질을 따로 두는 까닭.
- 개정 1(2026-12-26): 첫 설계(1–4장, DM1–DM7 세부).
- 개정 3(2026-12-26): DM1·DM2 리뷰를 반영했다. 자른 선이 방향을 가지고, 한 점에 모인 선을 각도 차례로 잇는다(3.4·3.5절, DMD12–DMD14). 닿은 자리에서 선을 나눈다. 볼록 자르기는 꺾이는 점만 남긴다(3.6절). 가는 삼각형은 UE처럼 법선이 없다(3.3절). `RuntimeConvex` 원소의 표면을 Release에서도 꺼낸다(navmesh 수집).
- 개정 4(2026-12-26): DM3 구현에 맞춰 4장을 고쳤다. 면 번호 함수는 구간 번호만 준다. 형상이 생기고 없어지는 변경은 `PrimitiveComponent::RefreshBodyGeometry`가 맡는다. 저장하는 구간의 크기 상한과 슬롯 재질 표의 갱신을 적었다.
- 개정 5(2026-12-26): DM5를 셋으로 나누고(DM5a 자르기, DM5b 정적 메시, DM5c 스크립트) 4.5절을 고쳤다. 월드 평면을 행렬로 옮기는 식, 컴포넌트를 한꺼번에 바꾸는 `ReplaceContents`, 새 자른 면의 충돌, 정적 메시의 CPU 사본 조건(DMD15)과 구간의 머티리얼(DMD16).
- 개정 6(2026-12-26): DM3 리뷰를 반영했다. 쓸 수 없는 볼록체와 넓이 없는 구간을 충돌에서 빼고, 물리가 형상을 거부해도 컴포넌트를 지우지 않는다(4.1·4.3절, DMD17). 다각형이 다른 다각형 안에 있는지를 테두리까지 보고 정한다(3.5절). 충돌을 바꾼 뒤에 알린다.
- 개정 7(2026-12-26): DM5b 구현에 맞춰 4.5절을 고쳤다. LOD의 정점 읽기를 Mesh 모듈의 `StaticMeshLodVertices`로 뺐다.
- 개정 8(2026-12-26): DM5c를 구현하고 4.5절을 고쳤다. 구간 함수는 컴포넌트에, 도형·자르기·복사는 `ProceduralMeshSystem`에 둔다(DMD18).
- 개정 9(2026-12-26): DM6을 물리(DM6a)와 컴포넌트(DM6b)로 나누고 4.6절을 다시 썼다. 쿠킹 바이트 대신 미리 만든 형상을 넘기고(2.5절, DMD19), 컴포넌트마다 도는 작업은 하나다(DMD20). DM6a를 구현했다.
- 개정 10(2026-12-26): DM5 리뷰를 반영했다. 닿기만 한 평면은 자르지 않고(DMD21), 자르는 동안 원본이 바뀌면 물린다. 되풀이해 자를 때의 슬롯 한계를 적었다(4.5절).
- 개정 11(2026-12-26): DM6b를 구현하고 4.6·4.8절을 코드에 맞췄다. World의 물리 설정은 Physics의 `WorldPhysicsSettings` 하나로 읽는다(4.6절).
- 개정 12(2026-12-26): DM7을 값 옮기기(DM7a)와 단추(DM7b)로 나누고 4.7절을 상세화했다. 충돌과 UV 채널을 잃지 않는 규칙을 정했다(DMD22–DMD24).
- 개정 13(2026-12-26): DM6 리뷰를 반영했다. 물리 스텝이 쿠킹을 기다리지 않는다. 버린 작업은 취소하고, 자른 조각의 충돌은 바로 만든다(DMD25). `BuildPendingCollision()`을 더했다(4.6절).
- 개정 14(2026-12-26): DM7a를 구현했다. 쓸 수 있는 구간과 볼록체를 가리는 규칙을 컴포넌트의 공개 함수로 낸다(4.7절).
- 개정 15(2026-12-26): DM7b를 구현하고 4.7절을 코드에 맞췄다. 누른 때의 모양을 저장하고, 숫자로만 된 이름은 받지 않는다.
- 개정 16(2026-12-26): DM8을 다섯 단계로 나누고 5장을 썼다. 실패해도 그대로인 편집(DMD26·DMD27)과 속성 이음매의 규칙(DMD28–DMD30)을 정했다.
