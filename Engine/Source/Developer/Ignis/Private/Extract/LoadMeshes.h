#pragma once

#include <Core/Result.h>

namespace rocks::bake_extract {

struct ExtractState;

// 메시마다 굽기 LOD를 빌드하고 슬롯 머티리얼·라이트맵 설정을 읽는다(Docs/Design/Ignis 14.8.4절
// "원본 열기", 14.20.9절 IG-V6a). 메시에서 읽는 일은 창구에서 하고, 원본 읽기와 빌드는
// scheduler에 나눈다. 조립 메시는 부품까지 펼친다(14.8.9절). 쓸 수 없는 메시는 MeshAsset::failure에
// 까닭을 남긴다. 오류: 할당 실패, 취소, 이름이나 지문을 읽지 못함.
Result<void> LoadMeshes(ExtractState& state) noexcept;

} // namespace rocks::bake_extract
