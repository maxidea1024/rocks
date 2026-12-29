#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <InputActions/InputBinding.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

// 붙여 넣을 매핑이다.
struct CopiedInputMappings {
    // 매핑은 붙여 넣을 객체의 것이 되므로 bindingAllocator는 그 Registry의 ObjectAllocator다.
    CopiedInputMappings(Allocator& allocator, Allocator& bindingAllocator) noexcept
        : bindings(bindingAllocator), curves(allocator) {
    }

    // 모디파이어의 커브 slot은 curves의 번호다.
    Array<input::InputBinding> bindings;
    Array<AssetId> curves;
};

// 매핑 목록을 클립보드 글로 쓴다(Docs/Design/InputActions 9.4절 — UE
// CreateDefaultPropertyCopyPasteActions). 글은 JSON 객체 {"inputMappings": [...], "curveAssets":
// [...]}다. slot이 컨텍스트마다 다르므로 slot이 가리키는 커브 에셋의 목록을 함께 적는다. curves는
// 컨텍스트의 커브 목록 차례이고 null 원소는 없는 커브다. 오류: 글로 쓸 수 없는 값(객체 경로가 있는
// Soft 메타데이터) Unsupported, 할당 실패.
//
// 사용 예:
//   StringBuilder<> text(allocator);
//   auto written = WriteInputMappings(registry, access, bindings, curves, text);
Result<void> WriteInputMappings(ObjectRegistry& registry, const ObjectAccessContext& access,
                                Span<const input::InputBinding> bindings,
                                Span<const AssetId> curves, StringBuilderBase& out) noexcept;

// text가 WriteInputMappings의 글로 보이는지다. 붙여넣기를 켤지 정한다.
bool IsInputMappingsText(StringView text) noexcept;

// WriteInputMappings의 글을 읽는다. 오류: 그 글이 아니거나 매핑의 값이 맞지 않음 InvalidArgument(첫
// 까닭은 Warning으로 남긴다), 할당 실패. 실패하면 out을 쓰지 않는다.
Result<void> ReadInputMappings(ObjectRegistry& registry, const ObjectAccessContext& access,
                               StringView text, CopiedInputMappings& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
