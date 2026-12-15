#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <PlumeCompiler/PlumeCodeDiagnostic.h>
#include <PlumeCompiler/PlumeCodeForm.h>
#include <PlumeCompiler/PlumeCodeNode.h>

// Plume 코드 구문 나무다(Docs/Design/Plume/06-ScriptGraphAndCompile/06.12.9-OptimizeAndCode.ko.md
// PU4d3). ParsePlumeCode가 만든다.
// - nodes: 평평한 마디 배열이다. root가 뿌리(Body 또는 Expression)다.
// - children: 마디의 자식 번호 구간들을 이어 둔 배열이다(PlumeCodeNode::firstChild·childCount).
// - form: 파싱한 꼴이다.
// - diagnostics: 구문 결함이다(처음 하나만 — 뒤 결함은 앞 결함의 그림자다). 있으면 root는
//   PlumeCodeNoNode이고 nodes·children은 쓰다 만 내용이다(보지 않는다).
//
// 사용 예:
//   auto tree = ParsePlumeCode("float x = a * 2.0;", PlumeCodeForm::Body, allocator);
//   if (tree && tree.Value().diagnostics.IsEmpty()) {
//       const PlumeCodeNode& body = tree.Value().nodes[tree.Value().root];
//   }
//
// 수명: 마디 text·결함 subject가 원문을 빌리므로 원문보다 오래 쓰지 않는다. 옮길 수 있고 복사할
// 수 없다.
namespace rocks {

inline constexpr uint32 PlumeCodeNoNode = NumericLimits<uint32>::Max();

struct PlumeCodeTree {
    explicit PlumeCodeTree(Allocator& allocator) noexcept
        : nodes(allocator), children(allocator), diagnostics(allocator) {
    }

    PlumeCodeTree(PlumeCodeTree&& other) noexcept = default;
    PlumeCodeTree& operator=(PlumeCodeTree&& other) noexcept = default;
    PlumeCodeTree(const PlumeCodeTree&) = delete;
    PlumeCodeTree& operator=(const PlumeCodeTree&) = delete;

    Array<PlumeCodeNode> nodes;
    Array<uint32> children;
    uint32 root = PlumeCodeNoNode;
    // 파싱한 꼴(Body·Expression — Auto면 고른 꼴, 결함이 있어도 남는다).
    PlumeCodeForm form = PlumeCodeForm::Body;
    Array<PlumeCodeDiagnostic> diagnostics;
};

} // namespace rocks
