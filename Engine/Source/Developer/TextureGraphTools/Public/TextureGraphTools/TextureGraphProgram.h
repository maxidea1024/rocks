#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Base/Types.h>
#include <TextureGraphTools/TextureImage.h>
#include <TextureGraphTools/TextureShaderKernel.h>

// GPU가 차례로 실행할 계산이다(Docs/Design/TextureGraph.ko.md 6.4절).
// TextureGraphEvaluator::Record가 만들고 TextureGraphGpuRunner가 실행한다. 문서도 노드 표도
// 가리키지 않으므로 다른 스레드로 넘길 수 있다.
namespace rocks::texturegraph {

inline constexpr usize TexturePassInputs = 4;
inline constexpr usize TexturePassWords = 12;

// 그림 하나를 만드는 계산이다.
struct TextureGraphPass {
    TextureShaderKernel kernel = TextureShaderKernel::Upload;
    uint32 width = 1;
    uint32 height = 1;
    // 입력 그림을 만드는 앞 계산의 색인이다. IndexNone이면 colors의 같은 칸이 입력이다.
    usize inputs[TexturePassInputs] = {IndexNone, IndexNone, IndexNone, IndexNone};
    // 색 하나인 입력이나 색 설정이다.
    LinearColor colors[TexturePassInputs];
    // 셰이더의 words0–words2다. float는 비트 그대로다.
    uint32 words[TexturePassWords] = {};
    // Upload가 올릴 TextureGraphProgram::images의 색인이다.
    usize image = IndexNone;
};

struct TextureGraphProgram {
    explicit TextureGraphProgram(Allocator& allocator) noexcept
        : passes(allocator), images(allocator) {
    }

    // 모든 화소가 color라 실행할 것이 없다.
    bool IsConstant() const noexcept {
        return passes.IsEmpty();
    }

    // 입력이 먼저다. 마지막 계산이 결과다.
    Array<TextureGraphPass> passes;
    // CPU가 읽은 텍스처 에셋이다.
    Array<TextureImage> images;
    LinearColor color = LinearColor::Black();
    uint32 width = 1;
    uint32 height = 1;
};

} // namespace rocks::texturegraph
