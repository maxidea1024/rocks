# 렌더러(Renderer) 설계 — 28. RS5 설계(투명·하늘·안개)

[목차](../README.ko.md)

## 28. RS5 설계 — 투명·하늘·안개

17절 RS5 행(투명 3종·정렬·블렌드 모드, distortion, sky atmosphere LUT·pass, height fog)의 구현 설계다. 10장의 결정(투명 pass 셋, 뒤 → 앞 정렬, 투명은 자기 셰이더에서 안개, 하늘·안개는 불투명 조명 뒤 전체 화면 pass — 결정 RN8)을 구현 단위로 내린다. 결정은 권장안으로 확정했다(개정 77).

절 목차:

- [28.1 나눔](28.01-Split.ko.md)
- [28.2 RS5a height fog](28.02-HeightFog.ko.md)
- [28.3 RS5b 투명](28.03-Translucency.ko.md)
- [28.4 RS5c distortion](28.04-Distortion.ko.md)
- [28.5 RS5d sky atmosphere](28.05-SkyAtmosphere.ko.md)
- [28.6 RS5e](28.06-Rs5e.ko.md)
- [28.7 RS5f 반투명 scene depth·color 공급(개정 224)](28.07-SceneSupply.ko.md)
- [28.8 RS5g 안개의 대기 기여(개정 237)](28.08-FogSkyContribution.ko.md)
- [28.9 RS5g2 대기 광원 1 산란(개정 240)](28.09-SecondLight.ko.md)
- [28.10 RS5h HDRI 하늘(개정 246)](28.10-HdriSky.ko.md)
