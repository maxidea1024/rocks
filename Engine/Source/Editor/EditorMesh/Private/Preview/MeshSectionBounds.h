#pragma once

#include "../MeshEditTarget.h"
#include "MeshPreviewState.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

class EditCommands;
class EditDocument;

// 연 스킨 메시의 섹션이 차지하는 자리다(Docs/Design/MeshEditor 13.5절 3 — UE
// ComputeBoundingBoxForSelectedEditorSection). 원본 LOD에서 그 섹션의 정점으로 구하므로 기준 자세의
// 메시 공간(cm)이다. 마지막에 읽은 LOD는 문서가 바뀔 때까지 기억한다. 소유 스레드 전용이다.
//
// 사용 예:
//   MeshSectionBounds bounds(allocator);
//   bounds.Start(document, commands, mesh);
//   if (const auto box = bounds.Find({.lod = 0, .section = 2})) { view.FrameBox(...); }
//   bounds.Release();   // 문서를 닫기 전
class MeshSectionBounds final {
public:
    explicit MeshSectionBounds(Allocator& allocator) noexcept;

    MeshSectionBounds(const MeshSectionBounds&) = delete;
    MeshSectionBounds& operator=(const MeshSectionBounds&) = delete;

    // 문서와 편집 명령은 Release까지 빌린다. mesh는 스킨 메시다.
    void Start(EditDocument& document, EditCommands& commands, ObjectHandle mesh) noexcept;
    void Release() noexcept;

    // 섹션의 경계다. 섹션이 없거나 삼각형이 없으면 빈 값이다. 원본을 읽지 못하면 Warning을 남기고
    // 빈 값이다.
    Optional<Box<double>> Find(MeshSectionRef section) noexcept;

private:
    Result<void> Read(uint32 lod) noexcept;

    MeshEditTarget target_;
    const EditDocument* document_ = nullptr;
    // 섹션마다 경계다(정점이 없으면 Box::Empty).
    Array<Box<double>> boxes_;
    bool read_ = false;
    uint32 lod_ = 0;
    uint64 revision_ = 0;
};

} // namespace rocks::editor
