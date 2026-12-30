# 53. 후속 묶음 설계(FU1–FU14)

[목차](../README.ko.md)

상태: 렌더러 개정 664(2026-12-23 — FU1–FU10·FU12·FU13 구현. 빌드·시험은 묶음 끝).

앞 장들이 "후속(RS-T번호)"으로 남긴 일을 기능별로 묶어 순서대로 끝낸다. 각 단계의 세부는 구현 직전에 이 장의 절로 적는다. 빌드와 시험은 묶음 끝에 한 번이다.

절 목차:

- [53.0 단계](53.00-Stages.ko.md)
- [53.1 FU1 — 렌더 설정의 호스트 연결](53.01-FU1-HostSettings.ko.md)
- [53.2 FU2 — 하늘 메시와 하늘 capture(개정 649)](53.02-FU2-SkyMesh.ko.md)
- [53.3 FU3 — 그림자 품질·물체별 그림자·capture 분리(개정 650)](53.03-FU3-Shadows.ko.md)
- [53.4 FU4 — 텔레포트 velocity·텍스처 크기·광원 거리 fade·light grid 진단(개정 651)](53.04-FU4-Supplies.ko.md)
- [53.5 FU5 — WPO bounds·머티리얼 velocity·그리기 거리(개정 652)](53.05-FU5-WorldOffset.ko.md)
- [53.6 FU6 — 대기 보정과 재질의 하늘 값(개정 653)](53.06-FU6-Atmosphere.ko.md)
- [53.7 FU7 — decal의 장면 텍스처와 깊이 사본(개정 654)](53.07-FU7-DecalSupply.ko.md)
- [53.8 FU8 — upscale 필터·SMAA·responsive AA(개정 655)](53.08-FU8-UpscaleSmaa.ko.md)
- [53.9 FU9 — 실행 중 반사 capture 갱신(개정 656)](53.09-FU9-CaptureRefresh.ko.md)
- [53.10 FU10 — 거친 굴절과 coverage 합성(개정 657)](53.10-FU10-RoughRefraction.ko.md)
- [53.12 FU12 — 남은 GPU 시험(개정 658)](53.12-FU12-RemainingTests.ko.md)
- [53.13 FU13 — 입자 그리기(개정 659·660, 설계)](53.13-FU13-ParticleDraws.ko.md)
- [53.13b FU13b — ribbon 입자(개정 662)](53.13b-FU13b-RibbonDraws.ko.md)
- [53.13c FU13c — mesh 입자(개정 663)](53.13c-FU13c-MeshDraws.ko.md)
- [53.13d FU13d — 입자의 Volume 머티리얼(개정 664)](53.13d-FU13d-VolumeMaterials.ko.md)
- [53.14 FU14 — 행을 유지하는 메시 교체(개정 837, 설계)](53.14-FU14-InstanceMeshSwap.ko.md)
