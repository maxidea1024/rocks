# 4. 단계

ID는 이 문서가 부여한다(AR). 단계마다 명세를 해당 장에 먼저 쓰고 구현한다. 각 단계는 시험(규칙마다 양성·음성, UE 값 대조)과 리뷰를 거쳐 push한다.

| 단계 | 내용 | 선행 |
|---|---|---|
| AR1 | 모듈 `AnimationRuntime`, Core `MultiplyDiscardShear`·`RelativeToDiscardShear`, `PoseSkeleton`(메시 본 + 가상 본, 스켈레톤 ↔ 메시 대응, 기준 pose local·component, 본별 리타깃 방식, 소켓 표), `BuildRequiredBones`(LOD 필요 본 + 가상 본 + 소켓 본 + 부모), `Pose`·`ResetToReferencePose`·`FillComponentSpace`(3장) | MA 완료 |
| AR2 | ([5장](05-ClipEvaluation.ko.md)) 클립 평가: 쿠킹 클립(`ClipPlayback`)을 시간 t의 pose로(트랙 → 메시 본, 트랙 없는 본은 기준 pose, 보간 방식), 본별 리타깃 방식 다섯, 애니메이션된 가상 본(평가된 원본·대상 component로 계산 — 3.4절), root lock, 커브 값 평가(이름 → 값) | AR1 |
| AR3 | ([6장](06-RootMotion.ko.md)) root motion: 시간 구간(반복·역재생)의 root 이동 뽑기, 정규화 scale, 여러 조각 누적(root 고정 방식 셋·`forceRootLock`은 AR2 pose 쪽) | AR2 |
| AR4 | ([7장](07-Blend.ko.md) — AR4a 섞기·additive 변환·적용, AR4b additive 클립 평가, AR4c 커브 묶음, AR4d 가중 root motion, AR4e 가지 마스크) 섞기: 두 pose·여러 pose 가중 섞기(회전 최단 경로·정규화), 본별 가중(가지 마스크), additive 만들기·적용(local·mesh 공간 회전), 커브 섞기 | AR2 |
| AR5 | ([8장](08-Events.ko.md) — AR5a 뽑기, AR5b 거르기, AR5c 구간 상태, AR5d 동기 마커) 이벤트: 재생 구간(앞·뒤, 반복 넘김)의 클립 이벤트·구간 이벤트 시작·끝 뽑기, 동기 마커 질의 | AR2 |
| AR6 | ([9장](09-Output.ko.md)) 출력: 소켓·본의 component 공간 변환 질의, skinning 행렬(쿠킹 inverse-bind × component pose, LOD bone map 순 float 3×4), velocity용 이전 프레임 행렬, 커브가 움직이는 morph target 가중치, RS12에 넘길 형식 확정(렌더 세션과 맞춤) | AR1, AR4 |
| AR7 | ([10장](10-Attributes.ko.md) — AR7a 값과 섞기, AR7b 클립, AR7c 지나는 길, AR7d 읽기, AR7e UE 교환) 애니메이션 속성: 본마다 이름이 있는 정수·실수·벡터·회전·변환·글. Control Rig의 CTR9b가 쓴다 | AR4, AR6 |

AR6 뒤 CM7(skinned 컴포넌트 데이터·tick)로 넘어간다.
