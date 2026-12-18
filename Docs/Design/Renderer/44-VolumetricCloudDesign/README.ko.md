# 렌더러(Renderer) 설계 — 44. 볼륨 구름 설계

[목차](../README.ko.md)

## 44. 볼륨 구름 설계(2026-12-16, 개정 414·VC1 세부 415·416·기록 417·VC2 세부 418·리뷰 반영 419·VC6 나눔·VC6a·b 세부 437·리뷰 반영 438·UE 요소 빼지 않음 439·VC6b 추적 안 LFV는 CS(VC8)로 443·VC6b 구현·시험 run 444·VC6c 세부 446·VC6b 리뷰 반영 447·VC6c1 구현 449·VC6c2 구현 450·VC6c1 리뷰 반영 451·VC6c2 리뷰 반영 453·VC6d 세부 454·VC6e 세부 455·VC6f 세부 456·VC6g 세부·구현 457·VC6h 나눔·VC6h1 세부·구현 458·VC6h2 세부 459·VC6h3 세부·구현 461·VC8 나눔·VC8a 세부·VC8 먼저 471·VC8b 세부 472)

UE 볼륨 구름(UVolumetricCloudComponent·VolumetricCloudRendering)을 들인다. 40.2절이 "구름(VC)은 설계 장을 따로 둔다"고 정했고, 머티리얼 볼륨 domain(VF5 — 40.5i절)과 `VolumetricAdvancedOutput` 노드가 이미 있어 선행이 갖춰졌다. 이 장은 범위·결정·단계를 정한다. 단계마다 세부(식·시험)는 구현 전에 덧붙인다(40장과 같다).

- 경로 약어: **R/** = `Engine/Source/Runtime/Renderer/Private`, **S/** = `Engine/Shaders/Private`, **E/** = `Engine/Source/Runtime/Engine`(UE 5.8 로컬 클론).

절 목차:

- [44.1 근거(UE 5.8)](44.01-Basis.ko.md)
- [44.2 Rocks 결정(권장안)](44.02-Decisions.ko.md)
- [44.3 단계](44.03-Stages.ko.md)
- [44.4 완료 기준](44.04-Completion.ko.md)
- [44.5a VC1 세부(개정 415·416)](44.05a-VC1.ko.md)
- [44.5b VC2 세부(개정 418)](44.05b-VC2.ko.md)
- [44.5c VC3 세부(개정 422)](44.05c-VC3.ko.md)
- [44.5d VC4 세부(개정 425·리뷰 반영 426·VC4b 결합 427)](44.05d-VC4.ko.md)
- [44.5e VC5 세부(개정 435·VC5b 표본 436)](44.05e-VC5.ko.md)
- [44.5f VC6 세부(개정 437·리뷰 반영 438)](44.05f-VC6.ko.md)
- [44.5g VC8 세부(개정 471·VC8b 472·VC8c 473·VC8d 474·VC8e1 475·VC8e2 477)](44.05g-VC8.ko.md)
- [44.5h VC7 세부(VC7a 479·VC7b 480)](44.05h-VC7.ko.md)
