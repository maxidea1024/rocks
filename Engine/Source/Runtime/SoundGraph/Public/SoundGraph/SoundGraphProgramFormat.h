#pragma once

#include <Core/Containers/Array.h>
#include <SoundGraph/SoundGraphProgram.h>

// SoundGraph 프로그램 byte 형식이다(Docs/Design/AudioSystem 3.57.4절 `SoundGraphProgramFormat` 1).
// 쿠킹 bulk에 싣는다. 모든 정수·float는 little-endian이다.
//
//   magic "RSGP", u16 판, u16 0, u32 그래프 블록 frame, u8 출력 형식, u32 노드·핀 칸·칸·상수·입력·
//   clip 수, u32 OnFinished 칸, u32 출력 칸 × 채널, u64 arena byte,
//   칸 [u8 타입, u32 offset], 핀 칸 [u32], 노드 [u16 id 길이, id, u32 버전, i32 × 4, f32 × 4, u32
//   첫 핀·입력 수·출력 수·원래 번호·공유 묶음], 노드 키 [u64 high, u64 low](편집용 컴파일만 —
//   3.60b절), 상수 [u32 칸, 값], 입력 [u16 이름 길이, 이름, 값,
//   u32 칸]. 값 = u8 타입, Float f32 · Int i32 · Bool u8 · Time f64 · Clip u32(clip 표 번호, 없으면
//   u32 최대).
//
// clip 상수는 번호로 적고, 읽을 때 호출자가 같은 순서의 clip 표를 준다(에셋 의존 — 3.57.7절).
namespace rocks::soundgraph {

// 노드의 핀 목록이 바뀌어도 올린다(프로그램이 핀 칸을 담는다). 11: Clip Player의 Maintain Audio
// Sync(3.65.2절).
inline constexpr uint16 SoundGraphProgramFormatVersion = 11;

// 프로그램을 쓴다. 오류: 할당 실패 OutOfMemory.
ROCKS_SOUNDGRAPH_API Result<void> WriteSoundGraphProgram(const SoundGraphProgram& program,
                                                         Array<uint8>& out) noexcept;

// byte를 프로그램으로 읽는다(clips는 쓴 프로그램의 clip 표와 같은 순서·수). 오류(3.57.4절 표):
// 손상·범위 밖 색인·핀 타입이 노드 설명과 다름·남는 byte CorruptData, 형식 판·블록 frame이
// 다름·모르는 노드 종류·이 빌드보다 새 노드 버전 Unsupported, clip 수가 다름·null clip
// InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_SOUNDGRAPH_API Result<SharedPtr<const SoundGraphProgram>>
ReadSoundGraphProgram(Span<const uint8> bytes, Span<const SharedPtr<const SoundPcm>> clips,
                      Allocator& allocator) noexcept;

// clip 정보(cue)까지 받는 판이다(3.57.33절 — 에셋 clip 표). 오류는 위와 같다(null pcm
// InvalidArgument).
ROCKS_SOUNDGRAPH_API Result<SharedPtr<const SoundGraphProgram>>
ReadSoundGraphProgram(Span<const uint8> bytes, Span<const SoundGraphClip> clips,
                      Allocator& allocator) noexcept;

} // namespace rocks::soundgraph
