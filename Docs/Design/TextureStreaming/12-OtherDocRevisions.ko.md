## 12. 다른 문서 개정

| 문서 | 위치 | 개정 | 상태 |
|---|---|---|---|
| EngineImplementationPlan | 9.5절 | "render resolution"을 표본 해상도로(T1), 이 문서 참조 | 반영(계획 개정 1.14) |
| RenderBase | 4.4절 GX14·GX4·GX5·GX7·GX8 | 6절 요구를 더한다 | 반영(mip 구간 복사는 4.4절 GX4 행, 렌더 기반 개정 117). 장치 할당 크기와 장치 메모리(GX14)는 TS3a |
| RenderBase | 6.5절 상주 꼬리 기본값, 메타 hash | 4.3절 값으로 확정(T8), 덩어리 hash를 메타에 넣는다 | 반영됨(6.5절에 기본값 7·덩어리 hash가 이미 있다) |
| RenderBase | 5.2절 완료 통지 | 없음. 전송의 완료는 `RenderNotices`가 아니라 `MipTransferQueue::Update`가 결과 목록으로 돌려준다. 보임 신호도 뺐다(T3을 바꿈) | 반영(보임 신호를 뺀 것은 렌더 기반 개정 115, 전송 완료를 뺀 것은 개정 116) |
| AssetSystem | A5 플랫폼 데이터 메타, 12.5절 LOD bias | 덩어리 hash, 상주 꼬리 계산 규칙(4.3절), 시네마틱 mip을 쿠킹 편향에 넣지 않는 규칙(4.3절), 메시 UV 밀도(메시 에셋 단계) | 반영(AssetSystem 개정 12, 12.1절 `TexturePlatformData`·12.5.1절, 2026-11-20). 메시 UV 밀도는 메시 에셋 스펙에 반영(MeshAnimationAssets 4.3절 `MeshUvDensity`, 2026-11-20) |
| ShaderSystem | 셰이더 helper | 스트리밍 텍스처의 명시 LOD·Load 변환 helper(T6) | 반영(셰이더 시스템 개정 20, 5.2절). 진단을 뺀 것은 개정 113 |
| Renderer | 22.4절 view | 보이는 영역을 구하는 함수를 RenderData로 옮긴다 | 개정 832 |
| Renderer | 4.2절, 11.2절, 18장 RQ21 | 렌더러가 마지막 그린 프레임 번호와 mip bias를 넘긴다는 요구를 뺀다(T3, 4.1절) | 반영(2026-12-29) |
| Renderer | 33장 `quality.texture` | 같은 묶음이 풀 크기와 `boost`도 정한다(5.7.5절) | 반영(2026-12-29) |
| RenderingGuide | 10장, 12장 | 구현 상태와 전송의 순서(5.1절) | 반영(2026-12-29) |
