#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <LevelAssetsEditor/LevelScriptHooks.h>
#include <Object/AssetId.h>

// 레벨 cookKey의 Sparks 클래스 입력이다(Docs/Design/ScriptRuntime/38-EI6f3b.ko.md 32.129절 b2-D7 —
// 32.124절 lp8-D4).
namespace rocks {

class ScriptAssetLookup;
class ScriptProgram;

// LevelScriptClassKeySource 구현이다: 클래스를 정의한 모듈과 그 import 닫힘(기반 사슬·필드 struct
// 모듈 — 다른 모듈 선언 참조가 모두 담는다)의 (경로, contentHash)를 경로 순으로 쓴다. 프로그램 전체
// 해시는 쓰지 않으므로 관계없는 모듈을 고쳐도 그 클래스를 쓰는 레벨의 키는 그대로다.
//
// 모듈마다 `Asset("...")` 리터럴이 가리키는 AssetId도 쓴다(51장 ea-D7). contentHash에는 경로 글자만
// 있어서, 같은 경로에 다른 에셋을 두면 클래스 기본값은 바뀌는데 해시는 그대로이기 때문이다.
//
// 사용 예(쿠킹 준비):
//   ScriptClassKeys keys(allocator);
//   if (auto built = keys.Build(*host.CurrentProgram(), &lookup); !built) { return built; }
//   processor.SetScriptClassKeySource(&keys);
//
// 수명: program은 이 객체보다 오래 살고 그동안 바뀌지 않는다(쿠킹 parent는 reload하지 않는다).
// WriteClassKey는 읽기만 하므로 Build 뒤 어느 스레드에서 불러도 된다(호출마다 allocator로 작업
// 목록을 잡는다 — allocator는 동시 사용이 안전해야 한다).
class ROCKS_SCRIPTLEVELHOOKS_API ScriptClassKeys final : public LevelScriptClassKeySource {
public:
    explicit ScriptClassKeys(Allocator& allocator) noexcept;

    // program의 모듈마다 직접 import(같은 프로그램의 다른 모듈을 참조하는지 —
    // ScriptModuleReferencesPath)와 에셋 리터럴의 AssetId를 계산해 둔다. lookup은 이 호출 동안만
    // 쓴다. 찾지 못한 경로와 lookup이 null인 경우는 빈 id다. 다시 부르면 바꾼다. 오류: 할당 실패.
    Result<void> Build(const ScriptProgram& program, const ScriptAssetLookup* lookup) noexcept;

    // type을 정의한 모듈이 있으면 `WriteU32(모듈 수)` 뒤 경로 순으로 모듈마다 `WriteString(경로)`·
    // `WriteBytes(contentHash)`·`WriteU32(에셋 리터럴 수)`·참조 표 순서의 `WriteGuid(AssetId)`를 쓰고
    // 참, 없으면(Sparks 클래스 아님·Build 전) 거짓이다. 오류: 할당 실패.
    Result<bool> WriteClassKey(NuggetKeyWriter& writer, TypeId type) const noexcept override;

private:
    Allocator& allocator_;
    const ScriptProgram* program_ = nullptr;
    // 모듈 i의 직접 import 번호는 imports_[starts_[i] .. starts_[i + 1])이다.
    Array<usize> starts_;
    Array<usize> imports_;
    // 모듈 i의 에셋 리터럴 답은 literals_[literalStarts_[i] .. literalStarts_[i + 1])이다.
    Array<usize> literalStarts_;
    Array<AssetId> literals_;
};

} // namespace rocks
