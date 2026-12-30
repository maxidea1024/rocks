#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class TerrainSplineEdit;
class World;

// TerrainSplineEdit::Apply 한 번이다(Docs/Design/Terrain 8.12.4절). 순서는 검사 → component →
// 새 객체 → 있던 객체의 값 → 목록 → 지운 객체다. 실패하면 만든 객체를 없앤다.
class TerrainSplineEditWriter {
public:
    TerrainSplineEditWriter(TerrainSplineEdit& edit, TerrainChangeSink& sink) noexcept;

    // Apply의 결과다.
    Result<bool> Run() noexcept;

private:
    // 목록이 달라졌는지다(새 객체나 지운 객체).
    bool ChangesLists() const noexcept;

    // 쓸 것이 있는지다.
    bool HasChanges() const noexcept;

    // 새 것과 달라진 것의 값이 유한하고, 새 segment의 두 점이 있는지 본다.
    Result<void> CheckValues() noexcept;

    // 연 뒤에 World의 spline이 바뀌지 않았는지 본다.
    Result<void> CheckUnchanged() noexcept;

    // 검사 뒤의 쓰기다.
    Result<void> Write() noexcept;

    Result<void> MakeComponent() noexcept;
    Result<void> MakePoints() noexcept;
    Result<void> MakeSegments() noexcept;
    Result<void> WritePoints() noexcept;
    Result<void> WriteSegments() noexcept;
    Result<void> WriteLists() noexcept;

    // 만든 객체와 component를 없앤다(실패는 Error 로그).
    void DiscardMade() noexcept;

    // 원인을 적은 Error를 남기고 그 오류를 돌려준다.
    Result<void> Failed(StringView what, ErrorCode error) const noexcept;

    TerrainSplineEdit& edit_;
    TerrainChangeSink& sink_;
    World& world_;
    Guid terrainGuid_{};
    // 이번에 만든 점과 segment다.
    Array<ObjectHandle> made_;
    bool madeComponent_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
