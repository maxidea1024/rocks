## 2. 용어 대응

| Rocks | UE 5.8 대응 | 뜻 |
|---|---|---|
| TextureStreaming(모듈) | `Engine/Private/Streaming` | 상주 계획과 mip 전송 |
| 상주 계획 `ResidencyPlanner` | 비동기 mip 계산 task | 필요 mip·예산·요청 목록을 계산한다 |
| 사용 기록 `TextureUse`(장면), `TextureUseDesc`(계획) | texture instance(bounds, texel factor) | 텍스처가 장면에서 쓰이는 한 곳 |
| 관찰 지점 `StreamingViewpoint` | streaming view info | 위치·표본 해상도·boost |
| 상주 꼬리 `ResidentTail` | non-streaming mips | 늘 상주하는 가장 작은 mip들 |
| 상주 고정 `ResidencyPin` | force mip levels resident | owner·목표·기한·예산 승인을 가진 고정 요청(계획 9.5절 pin) |
| mip 전송 `MipTransferRequest`, `MipTransferQueue` | render asset update | 텍스처 하나의 mip 올림·내림 작업 |
| 바인딩 교체 `RenderHandleTable::ExchangeTexture`(계획 9.5의 snapshot) | texture reference + resource state | 논리 handle이 가리키는 장치 텍스처를 바꾼다(5.3·5.6절) |
| 스트리밍 staging pool | 잠긴 텍스처 메모리·IO buffer | IO 목적지 겸 업로드 원천 |
