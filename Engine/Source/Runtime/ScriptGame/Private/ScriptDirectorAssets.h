#pragma once

#include "ScriptHeldAssets.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class ScriptProgram;

// 설정이나 맵 열기 인자가 고른 Sparks GameDirector가 쓰는 하드 에셋을 쥔다(Docs/Design/
// ScriptRuntime/54-EI11.ko.md 54.8절). WorldService·레벨 클래스의 상주(ScriptHeldAssets)와 따로
// 쥐므로 그쪽 에셋이 빠져도 Director를 만드는 데는 상관없다.
//
// 사용 예(ScriptGameSubsystem):
//   if (!director_.Holds(program, type)) {
//       if (auto held = director_.Choose(assets, program, type); !held) { return held; }
//   }
//   (void)director_.Refresh(assets, program);   // reload를 적용한 뒤
class ROCKS_SCRIPTGAME_API ScriptDirectorAssets final {
public:
    explicit ScriptDirectorAssets(Allocator& allocator) noexcept : held_(allocator) {
    }

    // program에서 구한 director의 에셋을 빠짐없이 쥐고 있는지다.
    bool Holds(const ScriptProgram& program, TypeId director) const noexcept {
        return complete_ && director_ == director && program_ == &program;
    }

    // 앞의 Director 것을 놓고 director(program의 Sparks 클래스)가 쓰는 에셋을 동기로 올려 쥔다.
    // 올리지 못한 에셋은 하나씩 Error 로그로 남기고 나머지를 쥐며, 그 첫 오류를 돌려준다. 그때는
    // Holds가 거짓이라 다음에 다시 올린다.
    Result<void> Choose(AssetManager& assets, const ScriptProgram& program,
                        TypeId director) noexcept;

    // program이 바뀌었으면(reload) 고른 Director의 에셋을 다시 구한다. 고른 것이 없거나 같은
    // program이면 아무것도 하지 않는다. 오류는 Choose와 같다.
    Result<void> Refresh(AssetManager& assets, const ScriptProgram& program) noexcept;

    // 다시 구해야 하는지다(Refresh가 에셋을 올릴 것인지).
    bool NeedsRefresh(const ScriptProgram& program) const noexcept {
        return !(director_ == TypeId{}) && program_ != &program;
    }

    // 쥔 것을 놓고 고른 Director를 잊는다(네이티브 Director로 바뀔 때, 엔진 종료).
    void Release() noexcept;

    // 쥔 에셋 수다.
    usize Count() const noexcept {
        return held_.Count();
    }

private:
    ScriptHeldAssets held_;
    TypeId director_{};
    // director_의 에셋을 구한 프로그램이다(견주기만 한다).
    const ScriptProgram* program_ = nullptr;
    bool complete_ = false;
};

} // namespace rocks
