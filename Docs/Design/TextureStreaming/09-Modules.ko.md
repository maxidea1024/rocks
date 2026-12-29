## 9. 모듈과 의존

- `TextureStreaming`(Engine/Source/Runtime)은 상주 계획(CPU 전용, 장치 없음)과 mip 전송(RenderBase 위)을 담는다.
- 의존은 RenderBase(렌더 lane, handle, 장치), RenderData(읽는 소스의 계약), Texture(텍스처 메타·설정), Task, Core다. 에셋 파일을 읽는 소스는 WorldIntegration이 만들어 넘긴다.
- World에 의존하지 않는다. 사용 기록은 WorldIntegration이 넣는다.
- 상주 계획은 장치 없이 시험한다. 사용 기록·관찰 지점·메타를 넣고 요청 목록을 단언한다.
- **실행 중 스트리밍 상태의 위치.** 자산 객체(AssetSystem 12.1절의 `StreamableRenderAsset`)에는 저장 설정만 둔다. 등록 id(UE `StreamingIndex`에 해당)는 텍스처 캐시(`TextureRenderCache`)가 `AssetId`로 찾는 자기 표에 갖는다.
  - 상주 mip 수와 고정 목표, 진행 중 전송은 WorldIntegration의 `TextureStreamer`가 등록 표에 갖는다. 상주 계획(`ResidencyPlanner`)은 계산에 쓸 사본을, 전송 큐(`MipTransferQueue`)는 전송 하나하나의 상태를 갖는다. 모두 게임 lane의 것이다. 렌더 lane은 전송의 결과만 넘기고, 게임 lane의 `Tick`이 거두면서 상주 mip 수를 바꾼다.
  - 게임 쪽은 상주 mip 수를 `TextureStreamer::ResidentMips`로, 바뀐 텍스처의 목록을 `Changes`로 읽는다. 바뀌었다고 알려 주는 구독은 없다. 저장 설정(NeverStream·전 mip 강제 상주·NumCinematicMipLevels)은 자산 필드이고, 상주 계획이 메타로 읽는다(4.4절).
