## 9. 모듈과 의존

- `TextureStreaming`(Engine/Source/Runtime)은 상주 계획(CPU 전용, 장치 없음)과 mip 전송(RenderBase 위)을 담는다.
- 의존은 RenderBase(렌더 lane, handle, 장치), RenderData(읽는 소스의 계약), Texture(텍스처 메타·설정), Task, Core다. 에셋 파일을 읽는 소스는 WorldIntegration이 만들어 넘긴다.
- World에 의존하지 않는다. 사용 기록은 WorldIntegration이 넣는다.
- 상주 계획은 장치 없이 시험한다. 사용 기록·관찰 지점·메타를 넣고 요청 목록을 단언한다.
- **실행 중 스트리밍 상태의 위치.** 자산 객체(AssetSystem 12.1절의 `StreamableRenderAsset`)에는 저장 설정만 둔다. 등록 id(UE `StreamingIndex`에 해당)는 텍스처 캐시(`TextureRenderCache`)가 `AssetId`로 찾는 자기 표에 갖는다.
  - 다음 상태는 이 모듈의 표에 둔다: 상주 mip 수(렌더 lane이 교체를 게시할 때 바뀐다), 진행 중 전송과 요청 세대(5.2절), 갱신 대기, 강제 상주·시네마틱 mip 사용 같은 실행 중 판정, mip 변경 통지 구독. 렌더 lane이 바꾸는 값을 게임 lane 객체에 직접 쓰지 않기 위해서다(RenderBase 5절 lane 소유).
  - 게임 쪽이 상주 mip 수를 읽어야 하면 sync 지점에서 표의 값을 복사한 snapshot으로 읽는다. 저장 설정(NeverStream·전 mip 강제 상주·NumCinematicMipLevels)은 자산 필드이고, 상주 계획이 메타로 읽는다(4.4절).
