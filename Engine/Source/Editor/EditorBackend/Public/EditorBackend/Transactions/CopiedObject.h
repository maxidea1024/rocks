#pragma once

#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 열린 Transaction에서 복제한 객체 하나와 그 원본이다(TransactionHistory::CollectOpenCopies).
struct CopiedObject {
    ObjectHandle source;
    ObjectHandle copy;
};

} // namespace rocks::editor
