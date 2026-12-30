## 6. Graphics 요구(RenderBase 4.4절에 더할 것)

| GX | 요구 | UE 대응 |
|---|---|---|
| GX14(TS3) | 장치 할당 크기 조회(텍스처 desc → 정렬 포함 바이트), 장치가 만든 메모리의 합과 운영체제의 예산(5.10.1절) | RHI 메모리 통계, `GRHISupportsAsyncTextureCreation` |
| GX4 | mip 구간 복사(원본 mip a → 대상 mip b, 모든 slice·face, mip마다 한 호출). OpenGL ES는 `glCopyImageSubData`(OpenGL ES 3.2 core, mip 지정·압축 형식 호환 복사 지원) | `CopySharedMips`(`RHI/Private/RHI.cpp:2146–2186`) |
| GX5 | 복사 원본·대상과 SRV 사이 전이 | 재할당 시 CopySrc·CopyDest 전이(`RHI/Private/RHICommandList.cpp:2086–2100`) |
| GX8 | 스트리밍 staging pool(프레임 ring과 별도, IO 목적지 가능, fence 뒤 회수) | 잠긴 텍스처 메모리·upload allocator |
| GX7 | 텍스처·descriptor·staging의 모든 queue fence 뒤 회수, 장치 손실 시 오류 완료(이미 계획됨) | 지연 삭제 queue |
| 후속 | 능력 표시(다른 스레드 자원 생성, 부분 상주), 부분 초기화 생성(copy queue 비동기 생성용), 다른 스레드 생성·cross-queue 대기, bindless descriptor index 버전, 부분 상주(reserved/sparse) 자원 | D3D12 비동기 생성, bindless heap, virtual 텍스처 |
