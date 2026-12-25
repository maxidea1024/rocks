# 렌더러(Renderer) 설계 — 47. 이종 볼륨 설계

[목차](../README.ko.md)

## 47. 이종 볼륨 설계(2026-12-19, 개정 482 — 장 신설·HV1 세부, 개정 483 — HV2 세부, 개정 486 — HV3 세부, 개정 487 — HV4를 Radia RD9 뒤로, 개정 488 — HV5 세부, 개정 489 — HV6 세부(HV6a·b·c로 나눔), 개정 490 — HV6b AVSM 세부·기록 머리 둘, 개정 492 — HV6c1 반투명 합성 세부·HV2 합성 자리 정정, 개정 493 — HV6c2 AVSM 카메라 맵·겹친 볼륨 세부, 개정 495 — HV7 세부(HV7a preshading·HV7b voxel 격자로 나눔, HV2 표본 자르기 정정), 개정 496 — HV7b voxel 격자 세부(HV7b1 격자·맵, HV7b2 majorant·디버그 보기 — 구현 정정: 만들기 테이블 dispatch, 넘침 알림 보류, HV7b2 바인딩·DDA 멈춤 조건·디버그 격자 만들기), 개정 497 — SVT 장 48장 신설·HV8 선행을 SVT3·SVT4로, 개정 501 — HV8 세부(HV8a·HV8b로 나눔), 개정 644 — HV8b 구현, 개정 713 — HV4 세부·구현)

UE 이종 볼륨(Heterogeneous Volumes — `UHeterogeneousVolumeComponent`·R/HeterogeneousVolumes/)을 들인다. 40.2절(A25)이 "구름(VC)과 이종 볼륨(HV)은 설계 장을 따로 둔다"고 정했다. 선행인 머티리얼 Volume 영역(VF5 — 40.5i절)과 머티리얼 compute 문맥(VC8a — 44.5g절)이 이미 있다. 이 장은 범위·결정·단계를 정한다. 단계마다 세부(식·시험)는 구현 전에 덧붙인다(40·44장과 같다).

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **E/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

절 목차:

- [47.1 근거(UE 5.8)](47.01-Basis.ko.md)
- [47.2 Rocks 결정(권장안)](47.02-Decisions.ko.md)
- [47.3 단계](47.03-Stages.ko.md)
- [47.4 완료 기준](47.04-Completion.ko.md)
- [47.5a HV1 세부(개정 482)](47.05a-HV1.ko.md)
- [47.5b HV2 세부(개정 483)](47.05b-HV2.ko.md)
- [47.5c HV3 세부(개정 486)](47.05c-HV3.ko.md)
- [47.5d HV5 세부(개정 488)](47.05d-HV5.ko.md)
- [47.5e HV6 세부(개정 489·490·492)](47.05e-HV6.ko.md)
- [47.5f HV7 세부(개정 495·496)](47.05f-HV7.ko.md)
- [47.5g HV8 세부(개정 501·644)](47.05g-HV8.ko.md)
- [47.5h HV4 세부(개정 713)](47.05h-HV4.ko.md)
