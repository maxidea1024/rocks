## 1. 결정 요약

| 항목 | 결정 | 근거 |
|---|---|---|
| 두 층 | **상주 계획**(무엇을 몇 mip 상주시킬지. CPU 전용, 결정적)과 **mip 전송**(정해진 목표를 IO·업로드·교체로 실행)을 나눈다. 상주 계획은 기록 장치(fake)로 시험한다 | UE도 비동기 계산 task(`ES/AsyncTextureStreaming.cpp:1046–1104`)와 갱신 객체(`Engine/Public/RenderAssetUpdate.h:42–59`)를 나눈다. 계획 9.5절 "CPU fake" |
| 필요 mip 식 | texel 계수 × 화면 크기 ÷ AABB 표면까지 거리로 크기를 구하고 mip 수로 바꾸는 UE 식을 따른다(4.2절) | `ES/TextureInstanceView.cpp:355–433`, `ES/StreamingTexture.cpp:305–311` |
| 화면 크기 입력 | **표본 해상도** = 렌더 폭 × 2^(−텍스처 mip bias). temporal upscaler는 음수 mip bias를 걸므로 출력 해상도와 같아진다. mip bias가 없는 Native·Spatial 경로는 렌더 해상도가 된다 | UE는 출력 view 폭을 쓴다(`EP/UnrealClient.cpp:1772–1780`). Rocks는 bias가 없는 경로의 과요구를 피한다 |
| 방향 정보 | 크기는 전방위 거리로 정하고 방향을 보지 않는다. 보이는지는 상주 계획이 기록의 bounds와 view의 절두체로 판단한다(5.8.2절). 숨은 것은 한 mip 낮게 둔다 | UE view 입력은 위치·화면 크기·boost뿐이고(`EP/ContentStreaming.cpp:603–661`), 보이는지는 렌더러가 그린 시각으로 안다. 여기서는 렌더러의 답을 기다리지 않는다. 카메라가 돌아도 mip이 하나보다 더 튀지 않는다 |
| 예산 | 상주 풀·pin 예약·전환 여유분·임시 peak·IO·decode staging·업로드 대역(TS3)을 따로 센다. Rocks 자체 할당 회계가 기준이다 | 계획 9.5절. UE는 임시 예산 하나에 RHI 계측을 섞는다(`ES/AsyncTextureStreaming.cpp:656–684, 970–1019`) |
| 실행 전략 | 1차는 **재할당 교체** 하나다(새 mip 수의 텍스처 생성 → 공유 mip GPU 복사 → 새 mip 업로드 → 교체). 모든 backend 공통이다 | UE의 Vulkan·OpenGL 경로가 이것뿐이다(`ES/Texture2DStreamIn_IO_AsyncReallocate.cpp:11–91`, `RHI/Private/RHICommandList.cpp:2067–2125`) |
| 교체 게시 | 렌더 lane이 프레임 경계에서 바인딩 snapshot을 새 generation으로 게시한다. 그리기는 논리 handle을 들고 그래프 구성 때 snapshot으로 해석한다. descriptor를 제자리에서 덮어쓰지 않는다 | 계획 9.5절. UE는 간접 참조를 명령 순서로 바꾸고, D3D12 bindless는 새 heap을 할당한다(`D3D12RHI/Private/D3D12TextureReference.cpp:109`, `D3D12RHI/Private/D3D12BindlessDescriptors.cpp:548–550`) |
| 요청 식별 | 텍스처당 진행 중 전송 1개 + (asset revision, device generation, 요청 generation)으로 늦은 결과를 거른다 | 계획 9.5절. UE는 1개 제한만 둔다(`EP/StreamableRenderAsset.cpp:307–333`) |
| 대기 | 모든 단계는 완료 이벤트로 진행한다. sleep 폴링·시간 초과에 기대지 않는다 | UE 전역 정지는 sleep 폴링이므로(`ES/RenderAssetUpdate.cpp:75`) 따르지 않는다 |
| 대상 종류 | 1차는 2D·2DArray·Volume. Cube·CubeArray는 비스트리밍(UE와 같다) | `Engine/Classes/Engine/StreamableRenderAsset.h:92–108`, `Developer/TextureFormat/Public/Interfaces/ITextureFormat.h:49–63` |
