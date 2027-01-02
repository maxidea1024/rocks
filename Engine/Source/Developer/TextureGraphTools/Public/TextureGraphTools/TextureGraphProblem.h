#pragma once

#include <Base/Guid.h>
#include <Localization/Loc.h>

// 텍스처 그래프를 계산할 수 없는 까닭이다(Docs/Design/TextureGraph.ko.md 6.3절).
namespace rocks::texturegraph {

enum class TextureGraphProblemKind : uint8 {
    None,
    // 문서에 주 그래프가 없거나 도메인이 다르다.
    BadDocument,
    // 접힌 노드를 펼 수 없다.
    BadCollapsedNode,
    // 등록하지 않은 노드 종류다.
    UnknownNode,
    // 노드가 자기 자신에게 돌아온다.
    Cycle,
    // 저장한 핀 값을 읽을 수 없다.
    BadPinValue,
    // 값 하나를 받는 핀에 그림을 이었다.
    NeedsSingleValue,
    // 설정 핀에 이었다.
    NotConnectable,
    // 이은 출력 핀이 없다.
    MissingPin,
    // Texture 노드의 에셋을 읽을 수 없다.
    TextureNotLoaded,
    // Material이나 Material Function 노드의 에셋을 구울 수 없다.
    MaterialNotLoaded,
    // 머티리얼을 굽는 중이다. 끝나면 다시 계산한다.
    MaterialNotReady,
    // 부르는 그래프를 읽을 수 없다.
    GraphNotLoaded,
    // 그래프가 자기 자신을 부른다.
    GraphCallsItself,
    // 부르는 그래프를 모두 편 노드 수가 너무 많다.
    TooManyNodes,
    // 출력 이름이 비었거나 에셋 이름에 쓸 수 없는 글자가 있다.
    BadOutputName,
    // 두 출력의 이름이 같다.
    DuplicateOutputName
};

struct TextureGraphProblem {
    TextureGraphProblemKind kind = TextureGraphProblemKind::None;
    // 문제의 노드다. 문서 전체의 문제면 0이다.
    Guid node{};
};

// kind를 사람에게 보이는 문구다. 화면에는 Text로 만들어 언어를 따르게 하고, 로그에는 영어
// 원문(Source)을 쓴다. None은 번역하지 않는 "None"이라, 화면에 보이기 전에 kind를 본다. 원문은
// 정적 data다. 실패하지 않는다.
//
// 사용 예:
//   info.subText = Text(TextureGraphProblemText(problem.kind));
//   Log::Error(LogEditorTextureGraph, "The export failed ({Problem})",
//              TextureGraphProblemText(problem.kind).Source());
ROCKS_TEXTUREGRAPHTOOLS_API TextLiteral
TextureGraphProblemText(TextureGraphProblemKind kind) noexcept;

} // namespace rocks::texturegraph
