## 10. 단계와 완료 기준

착수는 화면 마일스톤 뒤다. 시험은 sleep 없이 IO·fence 완료를 gate로 막아 순서를 만들고 결정적으로 단언한다.

| 단계 | 내용 | 선행 | 완료 기준(계획 TX) |
|---|---|---|---|
| TS1 | 상주 계획(4절 1차 범위: 사용 기록·관찰 지점·보이는지의 판단(TS2d2)·식·허용 범위·비스트리밍·예산 배분·hysteresis·요청 목록·실패 상한), 진단 통계 | 화면 마일스톤, A5 메타 | TX02: 다중 지점·이동·해상도·UV 변경·비정방형 텍스처·크기 기반 UV의 이상적 mip 기준값. 고정 snapshot에서 한 프레임 계산과 N프레임 분할 계산의 결과 동일, 호스트 사이 같은 결과, 정렬 전순서 |
| TS2 | mip 전송(재할당, 2D·2DArray·Volume), staging pool, hash 검증, 바인딩 snapshot·논리 handle 해석, 셰이더 helper | TS1, GX4(TS2a), 이미 있는 GX5·GX7·GX8, `StreamedBulkIo`(시험은 완료를 gate로 막는 구현을 끼운다) | 단계 나누기는 5.6절. TX01(손상 mip의 `CorruptData`), TX04(IO·업로드 취소·revision·device 교체의 stale 게시 0, 부분 성공 조건), TX05(늦은 제출·작은 staging에서 fence 전 재사용 0), mip별 색 텍스처로 올림·내림 픽셀 대조(D3D12·Vulkan·GLES 미리보기), 명시 LOD·Load 변환 시험, 게시 전후 그래프 import lease |
| TS3 | 예산 항목 분리, 임시 peak 승인·상한 검증, 프레임당 업로드 바이트·새 전송 수 상한, UE 품질 등급의 나머지 세 값과 그룹의 등급별 최대 크기·bias(5.7.5절), 실패를 지우는 콘솔 명령, 전환 여유분, pin 승인·철회, 포화 시 builtin 교체, 장치 할당 실패, fallback·`TargetReady` 구분, 장치 손실 복구 | TS2 | TX03(pin·요청 포화에서 상주·임시 peak 준수, 예산 강제 감소 뒤 진척·pin 철회 통지), TX06(cold·누락·폭주에서 fallback 유지, `TargetReady` 오표시 0), TX08(이동·언로드 누수 0, mip 진동·IO·CPU·GPU 비용 계측) |
| TS4 | 시네마틱 look-ahead·기한 pin·준비 gate·job residency 기록, capture·split-screen·World 가중, 보이는 mip 먼저 분할 요청, 텍스처별 예산 bias, 진단 보기 | TS3 | TX07(Forward+·Deferred·upscale·컷씬·offscreen 준비 gate 회귀) |
| TS5 | 메시 LOD 스트리밍(4.9절): LOD 덩어리 메타·상주 LOD·요청 LOD·LOD별 버퍼 생성·반납·메시 전용 풀 설정 | TS3, 메시 에셋 MA2(정적)·MA5(skinned), Renderer RS0 | 텍스처와 같은 시험 틀: IO 완료 gate, 상주 하한보다 자세한 LOD를 그리지 않음, 풀 공유·분리 두 경우의 예산 회계, 결정성 |
| TS-OP | 선택 mip(4.3절): 스트리밍하지 않는 경로가 위 mip O개를 건너뜀(완료 2026-12-02), 가용 상태에 따른 `maxMips` 상한과 선택 mip 올림·선택 mip을 못 쓰는 두 경우의 구분(5.4절)(완료, TS2c5) | AssetSystem OP1·OP2 | 처음 업로드: O = 0은 그대로, O = 1은 mip 1 크기로 바뀌고 선택 entry를 읽지 않음, O > 스트리밍 수는 `CorruptData`(PlatformTextureSourceTests). TS2c5: Absent와 Corrupt에서 `maxMips` = N − O·읽기 0, Available인데 읽지 못하면 실패 상한 기록 |
| 후속 | copy queue 비동기 생성, Cube·CubeArray 스트리밍, 레벨 정적 빌드 데이터, bindless descriptor 버전, 부분 상주, 가상 텍스처 | — | — |
