#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/ScriptBrush/TerrainBrushCodeSource.h>

namespace rocks {

class ScriptRuntime;
class World;

// 편집 World에 묶인 Sparks 프로그램에서 brush의 코드가 바뀌었는지를 읽는다(Docs/Design/Terrain
// 18.7절, 18.8절). 스크립트 없이 연 World에서는 모든 해시가 0이다. 클래스마다 한 번 내고,
// 프로그램을 다시 불러올 때까지 기억한다.
//
// 사용 예(프레임마다):
//   if (scripts.TakeReload()) {
//       merge.Brushes().NoteReloaded();
//   }
//
// 수명: World를 빌린다. 스레드: World의 게임 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainBrushScripts final : public TerrainBrushCodeSource {
public:
    explicit TerrainBrushScripts(const World& world) noexcept : world_(world) {
    }

    TerrainBrushScripts(const TerrainBrushScripts&) = delete;
    TerrainBrushScripts& operator=(const TerrainBrushScripts&) = delete;

    // ScriptRuntime::ClassCodeHash와 같다.
    Result<ContentHash> CodeHash(const TypeId& type) const noexcept override;

    // 앞 부름 뒤에 프로그램이 묶이거나 풀리거나 다시 불려 왔는지다.
    bool TakeReload() noexcept;

private:
    // 어느 프로그램인지다. runtime의 주소는 견주기만 한다.
    struct Program {
        const ScriptRuntime* runtime = nullptr;
        uint32 reloads = 0;

        bool operator==(const Program&) const noexcept = default;
    };

    Program ReadProgram() const noexcept;

    const World& world_;
    Program taken_;
    // hashes_를 낸 프로그램이다.
    mutable Program hashed_;
    mutable HashMap<TypeId, ContentHash> hashes_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
