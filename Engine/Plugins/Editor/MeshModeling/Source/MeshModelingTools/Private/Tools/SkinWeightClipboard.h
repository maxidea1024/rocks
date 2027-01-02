#pragma once

#include <Base/Types.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <MeshOperations/EditedBoneWeights.h>

namespace rocks {

class Allocator;
class NamePool;
class String;
struct BoneHierarchy;

} // namespace rocks

namespace rocks::editor {

// 클립보드의 글을 읽은 결과다.
enum class SkinWeightPasteState : uint8 {
    Ready,
    // Copy가 쓴 글이 아니다.
    NoHeader,
    BadFormat,
    // 이 메시에 있는 본이 없거나 모두 0이다.
    NothingUsable
};

struct SkinWeightPaste {
    SkinWeightPasteState state = SkinWeightPasteState::NoHeader;
    EditedBoneWeights weights{};
    // 이 메시에 없어 뺀 본의 수다.
    uint32 missingBones = 0;
};

// 가중치 하나를 본 이름으로 적은 글이다(Docs/Design/MeshModeling 7.7절). 메시가 달라도 이름이 같은
// 본끼리 옮겨진다. 오류: 할당 실패, 이름을 읽는 오류.
Result<void> WriteSkinWeights(Allocator& allocator, const EditedBoneWeights& weights,
                              const BoneHierarchy& bones, NamePool& names, String& text) noexcept;
// 오류: 할당 실패. 읽을 수 없는 글은 오류가 아니라 state로 알린다.
Result<SkinWeightPaste> ReadSkinWeights(Allocator& allocator, StringView text,
                                        const BoneHierarchy& bones, const NamePool& names) noexcept;

} // namespace rocks::editor
