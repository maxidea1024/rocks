#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

class NamePool;
struct SkeletalMeshPortInstanceData;
struct SkeletalMeshPortSettings;

// 제외 뼈(excludedBone)와 필터 뼈 목록(filteredAndUnfilteredBones — 앞 필터 뼈, 뒤 나머지)·수를
// 채운다(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절 초기화 6·7).
// 이름은 메시 에셋 이름표 pool(null이면 아무 이름도 찾지 못함)로 찾는다. 찾지 못한 제외 뼈·필터
// 뼈는 Warning이다(system은 그 글의 시스템 이름). state.bones가 있어야 한다. 오류: 할당 실패.
Result<void> SkeletalMeshPortFillBones(SkeletalMeshPortInstanceData& state,
                                       const SkeletalMeshPortSettings& settings, NamePool* pool,
                                       StringView system, Allocator& allocator) noexcept;

// 필터 소켓(filteredSockets — 이름마다 한 칸, 찾지 못하면 단위 변환)과 소켓 뼈 번호 오프셋을
// 채운다(9.21.5절 초기화 8). 컴포넌트가 있으면(state.componentValid) 소켓의 뼈 상대 값, 없으면 기준
// pose component 값(뼈 이름이 먼저)이다. 찾지 못한 이름은 Warning 한 번이다. 오류: 할당 실패.
Result<void> SkeletalMeshPortFillSockets(SkeletalMeshPortInstanceData& state,
                                         const SkeletalMeshPortSettings& settings, NamePool* pool,
                                         StringView system, Allocator& allocator) noexcept;

} // namespace rocks
