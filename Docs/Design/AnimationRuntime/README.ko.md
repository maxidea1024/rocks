# 애니메이션 런타임

기준일: 2026-12-29, 개정 28(10.7절 — CTR9b 구현: rig가 속성을 읽고 쓰는 두 노드). 개정 27(10.6절 — AR7e 구현: UE 교환으로 속성을 가져온다. 10.3·10.4절 — AR7c 리뷰 반영: 이름의 풀, 준 자세의 섞는 방식). 개정 26(10.5절 — AR7d 구현: 보이는 자세의 속성을 읽는 함수, Sparks, 부모를 거슬러 찾기. 개정 25: 10.1·10.3·10.4절 — AR7c 구현: 커브와 속성을 함께 나르는 `PoseChannels`, 섞는 방식의 프로젝트 설정, LOD와 본 번호. 개정 24: 10.1절, 10.9절 — AR7b 리뷰 반영: 보간은 거르지 않는 선형, 가산을 내는 시각. 개정 23: 10.2절 — AR7b 구현: 클립의 속성, 쿠킹, 메시에 묶기, 평가, 가산. 개정 22: 10장 — AR7a 리뷰 반영: 아주 작은 가중은 합에서도 뺌, 차이가 돌아오지 않는 경우. 개정 21: AR7a 구현 — 속성의 값, 묶음, 섞기. 개정 20: 10장 — 애니메이션 속성 AR7의 설계. 개정 19: 6.1절 — 한 순간의 root 변환 `ExtractRootTransform`). 개정 18(3.4절 — component 변환만 채울 본 `componentBones`. 개정 17: 3.3절 — 가상 본의 스켈레톤 기준 local. 개정 16: 3.3절 — 스켈레톤만으로 만드는 `PoseSkeleton`. 개정 15: 8.5절 — 순서가 맞는 부분 찾기. 개정 14: 8.5절 — 자리 찾기와 순서 비교. 개정 13: 8.1절 — `MoveClipTime`. 개정 12: 8.5절 — 마커 좌표. 개정 11: 6.2·8.1절 — 지나간 구간 `ClipTravel`을 받는 이벤트와 root motion 뽑기. 개정 10: AR6 명세 — 9장 소켓 변환·skinning 행렬·이전 프레임·morph 가중치. 개정 9: AR5 명세 — 8장 이벤트 뽑기·거르기·구간 상태·동기 마커. 개정 8: AR4e 명세 — 7.9절 가지 마스크·본별 섞기·커브 방식. 개정 7: AR4d 명세 — 7.8절 가중 root motion 누적. 개정 6: AR4c 명세 — 7.7절 커브 묶음·연산·additive 커브. 개정 5: AR4b 명세 — 7.6절 additive 클립 평가·additive root motion. 개정 4: AR4a 명세 — 7장 섞기·additive, AR4 하위 단계 a–e. 개정 3: AR3 명세 — 6장 root motion. 개정 2: AR2 명세 — 5장 클립 평가. 개정 1: 첫 설계 — 범위·단계 AR1–AR6, AR1 명세).

컴포넌트 카탈로그 CR19(애니메이션 런타임)의 설계다. 쿠킹된 스켈레톤·스킨 메시·클립([메시·스켈레톤·애니메이션 에셋](../MeshAnimationAssets/README.ko.md) 6·7절)을 받아 본 pose를 평가하고, 섞고, root motion·이벤트를 뽑고, 소켓·skinning 행렬을 낸다. 쓰는 쪽은 skinned 컴포넌트(카탈로그 CM7)와 렌더러(RS12 — skinned 메시 그리기)다.

- 배경: 사용자 결정(2026-12-08 "진행하자"). CM7·RS12·PhysicalAnimationComponent가 모두 이 런타임을 기다린다. 렌더에 기대지 않으므로 RS12보다 먼저 한다.
- UE 근거: UE 5.8.4 로컬 클론 `C:\github\UnrealEngine`(읽기 전용). 경로 약어 `E/` = `Engine/Source/Runtime/Engine`, `C/` = `Engine/Source/Runtime/Core`. UE 이름은 대응표와 근거에만 쓴다.
- 좌표·단위·회전은 UE 5.8과 같다(왼손, +Z 위, cm). 본 pose는 `Transform3f`다(Core `Transform.h`의 대량 경로 계약 — UE `FTransform3f` 본 변환).

## 목차

- [1. 범위와 결정](01-Summary.ko.md)
- [2. UE 5.8 대응](02-UeMapping.ko.md)
- [3. AR1 — 뼈대 연결·pose·필요 본](03-PoseSkeleton.ko.md)
- [4. 단계](04-Stages.ko.md)
- [5. AR2 — 클립 평가](05-ClipEvaluation.ko.md)
- [6. AR3 — root motion](06-RootMotion.ko.md)
- [7. AR4 — 섞기와 additive](07-Blend.ko.md)
- [8. AR5 — 이벤트와 동기 마커](08-Events.ko.md)
- [9. AR6 — 출력](09-Output.ko.md)
- [10. AR7 — 애니메이션 속성](10-Attributes.ko.md)
