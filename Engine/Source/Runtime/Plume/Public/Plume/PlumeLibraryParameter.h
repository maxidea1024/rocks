#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Localization/Text.h>
#include <Meta/Annotations.h>

namespace rocks {

// 매개변수 라이브러리의 정의 하나다(Docs/Design/Plume/04-AssetModel.ko.md 4.8절, UE
// FScriptVariable·UNiagaraParameterDefinitions). 구독자는 id로 묶이므로 이름을 바꾸면 구독자가 따라
// 바뀐다. defaultValue는 PlumeStoredParameter::value와 같은 형식이다.
ROCKS_STRUCT()
struct PlumeLibraryParameter {
    ROCKS_GENERATED_BODY()

    explicit PlumeLibraryParameter(Allocator& allocator) noexcept : defaultValue(allocator) {
    }

    ROCKS_PROPERTY() Guid id;
    ROCKS_PROPERTY() Name name;
    ROCKS_PROPERTY() Name type;
    ROCKS_PROPERTY() Text description;
    ROCKS_PROPERTY() Array<uint8> defaultValue;
};

} // namespace rocks
