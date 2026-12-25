# 54. temporal super resolution 설계(TS1–TS5)

[목차](../README.ko.md)

상태: 렌더러 개정 675(2026-12-24 — TS1–TS5 구현. 빌드·시험 전).

내장 temporal 업스케일러의 상위 방식이다(UE 5.8 Temporal Super Resolution — `r.AntiAliasingMethod` 4). 낮은 해상도의 장면 색을 여러 프레임 모아 출력 해상도로 만든다. 내장 TAA(29.9절)보다 잔상과 깜박임이 적고, 화면 비율 50%에서도 가는 선과 텍스처를 유지한다. 단계 코드 TS1–TS5는 이 장 안에서만 쓴다(TextureStreaming·RocksStrata의 TS 번호와 다르다).

절 목차:

- [54.0 근거·결정·단계](54.00-Overview.ko.md)
- [54.1 TS1 — 방식 고르기·계수·velocity 확장](54.01-TS1-Foundation.ko.md)
- [54.2 TS2 — 핵심 pass·깜박임 판정·이력 수명](54.02-TS2-Core.ko.md)
- [54.3 TS3 — 별도 반투명](54.03-TS3-SeparateTranslucency.ko.md)
- [54.4 TS4a — 재투영 field·이력 되살리기](54.04-TS4a-ReprojectionField.ko.md)
- [54.5 TS4b — 가는 물체 판정](54.05-TS4b-ThinGeometry.ko.md)
- [54.6 TS5a — 반투명 velocity와 머티리얼 temporal 반응성](54.06-TS5a-MaterialVelocity.ko.md)
- [54.7 TS5b — 머티리얼 motion vector offset](54.07-TS5b-MotionVectorOffset.ko.md)
- [54.8 TS5c — 렌즈 왜곡을 이력 갱신에서](54.08-TS5c-LensDistortion.ko.md)
- [54.9 TS5d — 가시화](54.09-TS5d-Visualization.ko.md)
- [54.10 TS5e — 기본 방식과 품질 묶음](54.10-TS5e-Defaults.ko.md)
