## 7. 계획 9.5절 요구 대조

| 9.5절 요구 | 이 문서 | UE와의 차이 |
|---|---|---|
| UV density·material scale·bounds·view 거리/투영·render resolution으로 desired mip | 4.1–4.2절. 표본 해상도(결정 T1), 투영은 FOV boost로만 | UE는 출력 폭 |
| 동적 UV의 명시 scale/bias·보수적 상한 | 4.1절 | UE에는 없다 |
| editor/game/capture/split-screen 수요의 priority·hysteresis | 4.1절 여러 World, 4.5절 hysteresis. capture·split-screen·World 가중 세부는 TS4 | UE는 scene capture를 관찰 지점으로 등록하지 않는다 |
| GPU 상주·pin·IO/decode staging·upload·temporary peak 각각 제한 | 4.5절 | UE는 임시 예산 하나 |
| sampler LOD clamp를 메모리 회수로 집계하지 않음 | 4.5절 | — |
| reduced-mip allocation 교체 | 5.1절 재할당 교체 | 같다 |
| minLOD/SRV·descriptor snapshot을 frame 경계에서 갱신 | 5.3절 | UE는 명령 순서 |
| IO 완료만으로 resident 선언 금지 | 5.1절 | 같은 방향 |
| 요청 generation·취소·늦은 결과 대조·staging 보존 | 5.2절 | UE는 세대 번호 없음 |
| lease·fence 뒤 회수 | 5.1절 7단계, GX7 | 같다 |
| 최소 tail pin, 실패 fallback, `TargetReady` 구분 | 4.6절 | UE는 fallback 없음 |
| 시네마틱 look-ahead·GPU 준비 대기·job에 실제 residency 기록 | 4.6절(TS4) | UE는 preroll 위치·기한 강제 |
| binding snapshot 논리 크기·명시 LOD·Load 변환 | 5.3·5.8.1절. 명시 LOD는 상주 mip으로 바꾸고, `Load`를 쓰는 텍스처는 전체 상주로 둔다 | UE는 바꾸지 않는다 |
| 포화 시 전환 여유분·builtin 교체·무한 retry 금지 | 4.5절 포화와 실패, 5.10.5절(builtin 교체 대신 꼬리로 내림, 결정 T12) | UE는 1건 예외 |
| 디버그(desired/budgeted/resident·UV 오류·대기·evict 사유·peak·fallback) | 8절 | UE에는 evict 사유·fallback·peak 표시가 없다 |
