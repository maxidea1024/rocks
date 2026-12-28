#pragma once

#include <AnimationGraph/AnimationGraphParameter.h>
#include <AnimationGraph/AnimationPoseSpace.h>
#include <AnimationGraph/AnimationReference.h>
#include <AnimationGraph/AnimationNodeAssetField.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/NamePool.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

namespace rocks {

class AnimationGraphCatalog;
struct AnimationGraphSignature;
struct AnimationGraphSourceMap;

// 그래프가 쓸 수 있는 에셋 하나다. 컴파일러는 에셋을 열지 않으므로 부르는 쪽이 알려 준다.
struct AnimationGraphAssetInfo {
    AnimationReference reference;
    // 클립이나 블렌드가 내는 자세다. 커브에는 뜻이 없다.
    AnimationPoseSpace space = AnimationPoseSpace::Pose;
    // 블렌드의 축 수다.
    uint32 axisCount = 0;
    // 클립, 블렌드, 불린 그래프의 스켈레톤이 그래프의 것과 같은지다. 커브에는 뜻이 없다.
    bool sameSkeleton = true;
    // 불린 그래프의 서명이다(ReadAnimationGraphSignature). 불린 그래프에는 꼭 있어야 하고, 나머지는
    // 비운다.
    const AnimationGraphSignature* signature = nullptr;
    // NodeAsset의 타입에 맞는 칸이다(AnimationNodeRegistry::FindAssetField). NodeAsset에는 꼭
    // 있어야 하고, 나머지는 비운다. 노드의 칸과 에셋 타입이 다르면 컴파일이 알린다.
    const AnimationNodeAssetField* nodeAsset = nullptr;
};

// 컴파일 입력이다. 모두 컴파일하는 동안 살아 있어야 한다.
struct AnimationGraphCompileInput {
    const nodegraph::GraphDocument& document;
    // 에셋의 파라미터다. 쓰지 않는 것도 순서대로 프로그램에 들어간다.
    Span<const AnimationGraphParameter> parameters;
    // 에셋의 참조 배열이다: 클립, 블렌드, 커브, 불린 그래프, 다른 모듈의 에셋 순서로 배열을
    // 이어 붙인다. 이 순서대로 프로그램에 들어간다.
    Span<const AnimationGraphAssetInfo> assets;
    // catalog를 등록하고 맞춘 등록표다.
    const nodegraph::NodeTypeRegistry& registry;
    const AnimationGraphCatalog& catalog;
    // 진단에 적는 그래프 에셋의 id다.
    Guid asset;
};

// 문서를 프로그램의 바이트로 컴파일한다(Docs/Design/AnimationGraph 13.7절). out은 먼저 비운다.
//
// 진단은 diagnostics 끝에 더한다. 코드는 AnimationGraphDiagnosticCode이고, 문서의 불변식을 어겼으면
// NodeGraph의 규칙 번호다. 접힌 그래프 안의 노드는 원래 그래프와 노드로 적는다. 파라미터의 진단은
// 핀 칸에 파라미터의 이름을 적는다.
//
// 같은 입력에서는 같은 바이트가 나온다. 노드의 id와 문서 안의 순서가 달라도 이어진 모양과 속성이
// 같으면 같다.
//
// sourceMap을 주면 프로그램의 번호가 어느 노드에서 왔는지 채운다(21.6절). 먼저 비운다. 표를
// 받는지는 프로그램의 바이트를 바꾸지 않는다.
//
// 사용 예:
//   nodegraph::GraphDiagnosticList diagnostics(allocator);
//   Array<uint8> program(allocator);
//   auto compiled = CompileAnimationGraph(input, allocator, diagnostics, program);
//   if (!compiled && compiled.Error() == ErrorCode::InvalidArgument) {
//       // diagnostics.items에 까닭과 위치가 있다
//   }
//
// 오류: 문서가 잘못됨 InvalidArgument(오류 진단이 하나 이상 있다), 불린 그래프의 서명을 주지 않음
// InvalidArgument(진단은 없다), catalog가 등록되지 않았거나 실행
// 등록표보다 낡음 NotReady, 이름과 할당의 오류. 실패하면 out과 sourceMap은 비어 있다.
// 스레드: 어디서나 된다. 입력을 읽기만 한다. 노드의 등록이 바뀌는 동안 부르지 않는다.
ROCKS_ANIMATIONGRAPHTOOLS_API Result<void>
CompileAnimationGraph(const AnimationGraphCompileInput& input, Allocator& allocator,
                      nodegraph::GraphDiagnosticList& diagnostics, Array<uint8>& out,
                      AnimationGraphSourceMap* sourceMap = nullptr) noexcept;

} // namespace rocks
