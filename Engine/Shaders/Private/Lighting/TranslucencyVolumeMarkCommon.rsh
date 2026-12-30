// 반투명 조명 볼륨 voxel 표지 소비 CS 넷(TranslucencyVolumeMarkDilate·Gather·IndirectArgs·Copy.rsf —
// Docs/Design/Renderer 52.11절 TLV5b3, UE TranslucentLightingShaders.usf DilateMarkedVoxelsCS·
// GatherMarkedVoxelsCS·InitIndirectArgsCS)의 공용 상수다. 표지는 R32Uint 3D(0·255)다. voxel 목록은 raw 버퍼
// 하나(uint 원소 0 개수, 1부터 x | y << 10 | z << 20 — UE 할당자·목록 버퍼 둘을 합친 이름 있는 차이)이고
// 개수 칸은 C++ graph clear가 0으로 둔다. 타입마다 자기 파라미터 헤더만 받으므로 CS는 파일 하나에 하나다.
// C++ 쪽은 Renderer/TranslucencyLightingVolumeGpu.h AddTranslucencyVolumeMarkGatherPasses, CPU 참조는
// Renderer/TranslucencyLightingVolume.h TranslucencyVolumeMarkDilate·TranslucencyVolumeMarkPackVoxel이다.
#pragma once

// 표지 값(UE 255)·묶기 bit 폭(UE 10)·주입 indirect 그룹 스레드 수(주입 CS 4³)다.
static const uint TranslucencyVolumeMarkValue = 255u;
static const uint TranslucencyVolumeMarkCoordBits = 10u;
static const uint TranslucencyVolumeMarkIndirectThreads = 64u;
