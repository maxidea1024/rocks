#pragma once

#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;
class InspectorDefaultsProvider;

// Inspector가 한 번에 보이는 대상의 상한이다(Docs/Design/RocksStrata 29.4절 1 — 넘으면 앞 이만큼만
// 보이고 Warning 한 번).
inline constexpr uint32 InspectorMaxTargets = 1024;

// Inspector 원본에 넘기는 대상 목록이다(Docs/Design/RocksStrata 29.4절 1 — UE
// SDetailsView::SetObjects). document는 대상을 담은 편집 문서이고(명령 header·Registry·접근
// 문맥을 여기서 얻는다) objects는 선택 순서의 대상 handle이다. commands는 값 쓰기가 가는 편집
// 명령이다(29장 STD110 — null이면 모든 행이 읽기 전용이다). 원본이 받을 때 복사하므로 view는
// 부르는 동안만 유효하면 된다. 중복 handle은 처음 것만 남고, 문서가 담지 않거나 풀리지 않는
// handle은 빠진다. document가 null이거나 남은 대상이 없으면 빈 Inspector다. document·commands는
// 원본이 다음 SetTargets·ClearTargets까지 쓴다(그보다 오래 산다). defaults는 이 대상의
// 다름·되돌리기 기준이다(MaterialEditor 7.3절 4 — 같은 보기가 기준이 다른 대상을 오간다). 주면
// 보기의 기준 (InspectorViewArgs::defaults) 대신 쓰고, null이면 보기의 기준을 쓴다. 수명은
// document와 같다.
//
// 사용 예:
//   const ObjectHandle selected[] = {actor};
//   auto set = source.SetTargets({.document = &document, .commands = &commands,
//                                 .objects = selected});
struct InspectorTargets {
    EditDocument* document = nullptr;
    EditCommands* commands = nullptr;
    Span<const ObjectHandle> objects{};
    InspectorDefaultsProvider* defaults = nullptr;
};

} // namespace rocks::editor
