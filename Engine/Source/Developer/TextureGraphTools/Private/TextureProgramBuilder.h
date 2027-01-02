#pragma once

#include "Nodes/TextureNodeCall.h"

#include <Core/Result.h>
#include <TextureGraphTools/TextureGraphProgram.h>

// 노드의 계산을 셰이더의 계산으로 옮긴다(Docs/Design/TextureGraph.ko.md 6.4절). TextureGraphRun이
// CPU로 계산하는 대신 부른다.
namespace rocks::texturegraph {

class TextureProgramBuilder {
public:
    // program은 비어 있고 이 값보다 오래 산다.
    explicit TextureProgramBuilder(TextureGraphProgram& program) noexcept : program_(program) {
    }

    // 모든 화소가 같은 색이라 CPU가 바로 계산하는 편이 나은 call인지다. 이때 결과는 늘 색 하나다.
    static bool IsConstantResult(const TextureNodeCall& call) noexcept;

    // 둘째 그림이 첫째 그림을 읽는 자리만 정하는 노드인지다. 첫째가 색 하나면 결과가 그 색이다.
    static bool KeepsConstantImage(TextureNodeOp op) noexcept;

    // call의 계산을 더하고 결과마다 그것을 만드는 계산의 색인을 results에 쓴다. sources는 Image
    // 핀마다 앞 계산의 색인이고, IndexNone이면 call.images의 색 하나다. 오류: 할당 실패, 셰이더가
    // 없는 종류 Unsupported.
    Result<void> Add(const TextureNodeCall& call, const usize (&sources)[MaxTextureNodeInputs],
                     usize (&results)[MaxTextureNodeOutputs]) noexcept;
    // CPU가 만든 그림을 올리는 계산을 더하고 그 색인을 돌려준다.
    Result<usize> AddImage(TextureImage&& image) noexcept;

    // result에 쓰지 않는 계산을 버리고 result를 마지막에 둔다.
    Result<void> Finish(usize result) noexcept;

private:
    Result<usize> Push(const TextureGraphPass& pass) noexcept;
    Result<usize> AddBlur(const TextureNodeCall& call, TextureGraphPass pass) noexcept;
    Result<usize> AddDistance(const TextureNodeCall& call, TextureGraphPass pass) noexcept;
    Result<usize> AddAutoLevels(TextureGraphPass pass) noexcept;

    TextureGraphProgram& program_;
};

} // namespace rocks::texturegraph
