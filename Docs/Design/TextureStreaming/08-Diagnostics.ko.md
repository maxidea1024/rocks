## 8. 진단

- 텍스처별: 이상적·예산·상주 mip, 진행 중 전송 단계, 마지막 evict 사유(예산·숨음·취소·포화), 실패 상한, pin owner, fallback 여부.
- 풀별: 상주·고정분·pin 예약·전환 여유분·임시 peak 최대값·IO·decode staging·업로드 바이트.
- 사용 기록별: texel 계수, 거리, 화면 크기 기여.
- 진단 보기(TS4): UV 밀도 정확도, 요구 해상도 시각화.
- 명령: 텍스처 목록, 한 텍스처 추적, 일시 정지, 강제 내림, 실패 상한 해제(명시 재시도 — TS3에서 콘솔 명령으로 낸다. 부르는 함수는 `TextureStreamer::ClearFailures`), stress 모드.
  - stress 모드는 seed를 둔 결정적 순서 주입이다. IO 완료·fence 완료 gate의 순서를 바꾸고 취소를 끼워 넣는다. 시간 지연을 쓰지 않는다.
